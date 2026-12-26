#include "LibraryView.hpp"
#include "../utils/i18n_plural.h"
#include "ThemeManager.hpp"
#include "CatalogView.hpp"
#include "GameDetailView.hpp"
#include "homebrew/HomebrewDetailView.hpp"
#include "../catalog/homebrew_catalog.hpp"
#include "../catalog/homebrew_library_status.hpp"
#include "ReleaseChooser.hpp"
#include "FileSelectView.hpp"
#include "DownloadUiManager.hpp"
#include "PortInstallFlow.hpp"
#include "../utils/log.h"
#include "../utils/switch_utils.h"
#include "../utils/thread_utils.h"
#include "../utils/app_paths.h"
#include "../utils/mod_utils.h"
#include "../utils/storage_utils.h"
#include "../utils/file_ops.h"
#include "../utils/nacp_text.h"
#include "../catalog/IgnoredUpdatesManager.hpp"
#include "../catalog/game_stats_manager.h"
#include "../catalog/release_picker.hpp"
#include "../catalog/game_version.hpp"
#include "../catalog/release_finder.h"
#include "../installer/installed_ports.h"
#include "../installer/ns_ext.h"
#include <borealis/extern/nlohmann/json.hpp>
#include <cstdlib>
#include "../installer/ncz_parser.h"
#include <exception>
#include <thread>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <fstream>
#include <unordered_map>
#include <unordered_set>
#include <sys/stat.h>
#include <ctime>
#include <algorithm>
#include "../net/http_client.h"

#ifdef __SWITCH__
#include <switch.h>
#include <borealis/core/cache_helper.hpp>
#include <borealis/extern/nanovg/stb_image.h>

std::recursive_mutex g_switch_service_mutex;

// Shows an icon cached on the SD card without stalling the UI thread while
// scrolling: the file is read and decoded on a worker, only the texture
// upload runs on the UI thread. onMissing (UI thread) runs when the file is
// absent or cannot be decoded.
static void setImageFromLocalFileAsync(brls::Image* img, const std::string& path,
                                       std::shared_ptr<bool> token, const std::string& placeholder,
                                       std::function<void()> onMissing) {
    if (!img || !token || !*token) return;
    auto& cache = brls::TextureCache::instance();
    if (int tex = cache.getCache(path); tex > 0) {
        img->setImageFromFile(path);
        cache.removeCache(tex);   // balance the lookup above
        return;
    }

    img->setImageFromFile(placeholder);
    brls::async([img, path, token, onMissing]() {
        if (!token || !*token) return;
        int w = 0, h = 0, comp = 0;
        stbi_uc* rgba = nullptr;
        struct stat st;
        if (stat(path.c_str(), &st) == 0 && st.st_size > 0)
            rgba = stbi_load(path.c_str(), &w, &h, &comp, 4);

        brls::sync([img, path, token, onMissing, rgba, w, h]() {
            if (g_appExiting.load() || !token || !*token) {
                if (rgba) stbi_image_free(rgba);
                return;
            }
            auto& cache = brls::TextureCache::instance();
            int tex = cache.getCache(path);
            if (tex <= 0 && rgba) {
                tex = nvgCreateImageRGBA(brls::Application::getNVGContext(), w, h, NVG_IMAGE_GENERATE_MIPMAPS, rgba);
                if (tex > 0) cache.addCache(path, tex);
            }
            if (rgba) stbi_image_free(rgba);

            if (!token || !*token) {
                if (tex > 0) cache.removeCache(tex);
                return;
            }

            if (tex > 0) {
                img->setImageFromFile(path);
                cache.removeCache(tex);   // the image now holds the only reference
            } else if (onMissing) {
                onMissing();
            }
        });
    });
}

// Queries both patch version and running SDK version for installed titles in one NCM session.
static void getInstalledTitleMetadata(
    const std::vector<uint64_t>& baseTids,
    std::unordered_map<uint64_t, uint32_t>& out_patch_versions,
    std::unordered_map<uint64_t, std::string>& out_sdk_versions,
    const std::function<bool()>& shouldCancel = nullptr) {
    if (baseTids.empty()) return;
    if (shouldCancel && shouldCancel()) return;

    std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
    Result rc = ncmInitialize();
    if (R_FAILED(rc)) return;

    NcmContentMetaDatabase dbSd = {}, dbNand = {};
    bool hasSdDb = R_SUCCEEDED(ncmOpenContentMetaDatabase(&dbSd, NcmStorageId_SdCard));
    bool hasNandDb = R_SUCCEEDED(ncmOpenContentMetaDatabase(&dbNand, NcmStorageId_BuiltInUser));

    NcmContentStorage csSd = {}, csNand = {};
    bool hasSdCs = R_SUCCEEDED(ncmOpenContentStorage(&csSd, NcmStorageId_SdCard));
    bool hasNandCs = R_SUCCEEDED(ncmOpenContentStorage(&csNand, NcmStorageId_BuiltInUser));

    uint8_t header_key[0x20] = {};
    bool have_key = installer::deriveNcaHeaderKey(header_key);

    auto queryTidKey = [&](uint64_t tid, NcmContentMetaKey& out_key, NcmStorageId& out_storage) -> bool {
        if (hasSdDb && R_SUCCEEDED(ncmContentMetaDatabaseGetLatestContentMetaKey(&dbSd, &out_key, tid))) {
            out_storage = NcmStorageId_SdCard;
            return true;
        }
        if (hasNandDb && R_SUCCEEDED(ncmContentMetaDatabaseGetLatestContentMetaKey(&dbNand, &out_key, tid))) {
            out_storage = NcmStorageId_BuiltInUser;
            return true;
        }
        return false;
    };

    auto readSdkForMetaKey = [&](const NcmContentMetaKey& metaKey, NcmStorageId storageId) -> std::string {
        if (!have_key) return "";
        NcmContentMetaDatabase* db = (storageId == NcmStorageId_SdCard) ? &dbSd : &dbNand;
        NcmContentId cid = {};
        if (R_FAILED(ncmContentMetaDatabaseGetContentIdByType(db, &cid, &metaKey, NcmContentType_Program))) {
            return "";
        }

        NcmContentStorage* primaryCs = (storageId == NcmStorageId_SdCard) ? &csSd : &csNand;
        NcmContentStorage* secondaryCs = (storageId == NcmStorageId_SdCard) ? &csNand : &csSd;

        bool has = false;
        NcmContentStorage* targetCs = nullptr;
        if (primaryCs && R_SUCCEEDED(ncmContentStorageHas(primaryCs, &has, &cid)) && has) {
            targetCs = primaryCs;
        } else if (secondaryCs && R_SUCCEEDED(ncmContentStorageHas(secondaryCs, &has, &cid)) && has) {
            targetCs = secondaryCs;
        }
        if (!targetCs) return "";

        uint8_t header_buf[0x4000] = {};
        if (R_FAILED(ncmContentStorageReadContentIdFile(targetCs, header_buf, sizeof(header_buf), &cid, 0))) {
            return "";
        }

        installer::NcaHeader header = {};
        if (installer::decryptNcaHeader(header_buf, header_key, header)) {
            util::SdkVersion sdk = util::SdkVersion::parse(header.sdk_addon_version);
            if (sdk.valid) {
                return sdk.toString();
            }
        }
        return "";
    };

    for (uint64_t baseTid : baseTids) {
        if (shouldCancel && shouldCancel()) break;
        uint64_t patchTid = baseTid | 0x800ULL;
        NcmContentMetaKey patchKey = {};
        NcmStorageId patchStorage = NcmStorageId_SdCard;
        bool hasPatch = queryTidKey(patchTid, patchKey, patchStorage);

        if (hasPatch) {
            out_patch_versions[baseTid] = patchKey.version;
            std::string sdkStr = readSdkForMetaKey(patchKey, patchStorage);
            if (!sdkStr.empty()) {
                out_sdk_versions[baseTid] = sdkStr;
                continue;
            }
        }

        NcmContentMetaKey baseKey = {};
        NcmStorageId baseStorage = NcmStorageId_SdCard;
        if (queryTidKey(baseTid, baseKey, baseStorage)) {
            std::string sdkStr = readSdkForMetaKey(baseKey, baseStorage);
            if (!sdkStr.empty()) {
                out_sdk_versions[baseTid] = sdkStr;
            }
        }
    }

    if (hasSdCs) ncmContentStorageClose(&csSd);
    if (hasNandCs) ncmContentStorageClose(&csNand);
    if (hasSdDb) ncmContentMetaDatabaseClose(&dbSd);
    if (hasNandDb) ncmContentMetaDatabaseClose(&dbNand);
    ncmExit();
}

static std::string iconCachePathFor(uint64_t tid) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%016llX", (unsigned long long)tid);
    return std::string(TSNX_CACHE_ICONS) + "/" + buf + ".jpg";
}

// Extracts the system icon (JPEG embedded in the NACP control data, the same
// icon the Switch home menu shows) and caches it to the SD card.
static void saveInstalledIcon(uint64_t tid, const NsApplicationControlData& ctrl, size_t ctrlSize) {
    std::string path = iconCachePathFor(tid);
    struct stat st;
    if (stat(path.c_str(), &st) == 0 && st.st_size > 0) return; // already cached

    size_t nacpSize = sizeof(NacpStruct);
    if (ctrlSize <= nacpSize + 4) return;

    const u8* icon = ctrl.icon;
    size_t iconAvail = sizeof(ctrl.icon);
    if (iconAvail > ctrlSize - nacpSize) iconAvail = ctrlSize - nacpSize;

    // Locate the JPEG SOI marker (FF D8)
    size_t start = 0;
    bool foundStart = false;
    for (size_t i = 0; i + 1 < iconAvail; ++i) {
        if (icon[i] == 0xFF && icon[i + 1] == 0xD8) { start = i; foundStart = true; break; }
    }
    if (!foundStart) return;

    // Locate the JPEG EOI marker (FF D9)
    size_t end = start;
    for (size_t i = start; i + 1 < iconAvail; ++i) {
        if (icon[i] == 0xFF && icon[i + 1] == 0xD9) { end = i + 2; }
    }
    if (end <= start + 4) return;

    std::error_code ec;
    std::filesystem::create_directories(TSNX_CACHE_ICONS, ec);
    std::ofstream out(path, std::ios::binary);
    if (out) {
        out.write(reinterpret_cast<const char*>(&icon[start]), static_cast<std::streamsize>(end - start));
        util::logLine("library: cached system icon for " + path);
    }
}
#endif

extern std::vector<Game> g_games;

namespace ui {

struct GameComponentData {
    uint64_t totalSize = 0;
    uint64_t appSize = 0;
    uint64_t patchSize = 0;
    uint64_t dlcSize = 0;
    int dlcCount = 0;
    std::vector<InstalledComponent> components;
};

static bool deleteGameMods(uint64_t titleId, const std::string& modPath) {
    bool deletedAny = false;
    std::string err;
    if (!modPath.empty() && std::filesystem::exists(modPath)) {
        if (util::deletePathRecursive(modPath, err)) {
            deletedAny = true;
        }
    }
    char tidUpper[32], tidLower[32];
    std::snprintf(tidUpper, sizeof(tidUpper), "%016llX", (unsigned long long)titleId);
    std::snprintf(tidLower, sizeof(tidLower), "%016llx", (unsigned long long)titleId);
    std::vector<std::string> candidateDirs = {
#ifdef __SWITCH__
        std::string("sdmc:/atmosphere/contents/") + tidLower,
        std::string("sdmc:/atmosphere/contents/") + tidUpper,
        std::string("sdmc:/atmosphere/titles/") + tidLower,
        std::string("sdmc:/atmosphere/titles/") + tidUpper,
#else
        std::string("atmosphere/contents/") + tidUpper,
        std::string("atmosphere/contents/") + tidLower,
        std::string("sdmc/atmosphere/contents/") + tidUpper,
        std::string("sdmc/atmosphere/contents/") + tidLower,
#endif
    };
    for (const auto& d : candidateDirs) {
        if (std::filesystem::exists(d)) {
            if (util::deletePathRecursive(d, err)) deletedAny = true;
        }
    }
    return deletedAny;
}

// Version columns and update status of a game from its best catalog release
// (releases[0]). Only releases found by title ID count. "Ignored" and "not
// installed" are applied on top by the caller.
static void applyCatalogVersion(LibraryItem& item, bool catalogAvailable) {
    std::string cur = catalog::versionLabel(item.installedDisplayVersion, item.installedPatchVersion);
    item.currentVersion = cur.empty() ? "—" : cur;
    item.latestVersion = "—";
    if (!catalogAvailable || !item.matchedByTitleId || item.releases.empty()) {
        item.status = classifyLibraryUpdate(catalogAvailable, !item.releases.empty(),
                                            item.matchedByTitleId, catalog::VersionCmp::Unknown);
        return;
    }
    // The version of this game in the release: a multi-game release has one
    // per game (Coffee Talk 1.47, Episode 2 1.2).
    const catalog::TitleVersion best =
        catalog::withInstalledVersion(catalog::titleVersion(item.releases.front(), item.titleId & ~0x1FFFULL),
                                      item.installedDisplayVersion, item.installedPatchVersion);
    std::string latest = catalog::versionLabel(best);
    if (!latest.empty()) item.latestVersion = latest;
    item.status = classifyLibraryUpdate(true, true, true,
        catalog::compareRelease(best, item.installedDisplayVersion, item.installedPatchVersion));
}

#ifdef __SWITCH__
static bool deleteNcmComponent(uint8_t storageId, const NcmContentMetaKey& metaKey) {
    std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
    const u64 base_tid = metaKey.id & ~0x1FFFULL;

    Result rc = ncmInitialize();
    if (R_FAILED(rc)) return false;

    auto tryDeleteFromDb = [&](NcmStorageId stId) -> bool {
        NcmContentMetaDatabase db = {};
        if (R_FAILED(ncmOpenContentMetaDatabase(&db, stId))) return false;

        bool hasMeta = false;
        if (R_FAILED(ncmContentMetaDatabaseHas(&db, &hasMeta, &metaKey)) || !hasMeta) {
            ncmContentMetaDatabaseClose(&db);
            return false;
        }

        // 1. Read every NcmContentInfo for this meta key (no fixed [32] cap).
        std::vector<NcmContentInfo> contentInfos;
        s32 startIdx = 0;
        for (;;) {
            NcmContentInfo chunk[32] = {};
            s32 entriesWritten = 0;
            Result listRc = ncmContentMetaDatabaseListContentInfo(
                &db, &entriesWritten, chunk, 32, &metaKey, startIdx);
            if (R_FAILED(listRc) || entriesWritten <= 0) break;
            contentInfos.insert(contentInfos.end(), chunk, chunk + entriesWritten);
            startIdx += entriesWritten;
            if (entriesWritten < 32) break;
        }

        // 2. Remove the meta key FIRST so LookupOrphanContent sees what remains referenced.
        Result remRc = ncmContentMetaDatabaseRemove(&db, &metaKey);
        if (R_FAILED(remRc)) {
            ncmContentMetaDatabaseClose(&db);
            return false;
        }
        ncmContentMetaDatabaseCommit(&db);

        // 3. Delete only orphaned NCAs so shared NCAs with base/patch are preserved.
        if (!contentInfos.empty()) {
            std::vector<NcmContentId> cids;
            cids.reserve(contentInfos.size());
            for (const auto& ci : contentInfos) cids.push_back(ci.content_id);
            std::vector<uint8_t> orphaned(cids.size(), 0);
            Result orphRc = ncmContentMetaDatabaseLookupOrphanContent(
                &db, reinterpret_cast<bool*>(orphaned.data()),
                cids.data(), static_cast<s32>(cids.size()));
            if (R_FAILED(orphRc)) {
                std::fill(orphaned.begin(), orphaned.end(), 1);
                std::vector<NcmContentMetaKey> remKeys(64);
                s32 total = 0, written = 0;
                Result lrc = ncmContentMetaDatabaseList(
                    &db, &total, &written, remKeys.data(), static_cast<s32>(remKeys.size()),
                    static_cast<NcmContentMetaType>(0), 0,
                    base_tid, base_tid + 0x1FFFULL, static_cast<NcmContentInstallType>(0));
                if (R_SUCCEEDED(lrc) && total > written) {
                    remKeys.resize(static_cast<size_t>(total));
                    lrc = ncmContentMetaDatabaseList(
                        &db, &total, &written, remKeys.data(), static_cast<s32>(remKeys.size()),
                        static_cast<NcmContentMetaType>(0), 0,
                        base_tid, base_tid + 0x1FFFULL, static_cast<NcmContentInstallType>(0));
                }
                if (R_SUCCEEDED(lrc) && written > 0) {
                    for (s32 k = 0; k < written; ++k) {
                        for (size_t idx = 0; idx < cids.size(); ++idx) {
                            if (!orphaned[idx]) continue;
                            bool has = false;
                            if (R_SUCCEEDED(ncmContentMetaDatabaseHasContent(
                                    &db, &has, &remKeys[static_cast<size_t>(k)], &cids[idx])) && has) {
                                orphaned[idx] = 0;
                            }
                        }
                    }
                }
            }

            NcmContentStorage cs = {};
            if (R_SUCCEEDED(ncmOpenContentStorage(&cs, stId))) {
                for (size_t idx = 0; idx < cids.size(); ++idx) {
                    if (orphaned[idx]) {
                        ncmContentStorageDelete(&cs, &cids[idx]);
                    }
                }
                ncmContentStorageClose(&cs);
            }
        }

        ncmContentMetaDatabaseClose(&db);
        return true;
    };

    bool ok = tryDeleteFromDb(static_cast<NcmStorageId>(storageId));
    if (!ok) {
        NcmStorageId altStorage = (storageId == NcmStorageId_SdCard)
            ? NcmStorageId_BuiltInUser : NcmStorageId_SdCard;
        ok = tryDeleteFromDb(altStorage);
    }

    // Collect remaining NCM records for base_tid in case NS listing needs a fallback
    std::vector<installer::ContentStorageRecord> ncmFallback;
    if (ok) {
        const NcmStorageId storages[] = {
            NcmStorageId_SdCard,
            NcmStorageId_BuiltInUser,
            NcmStorageId_GameCard
        };
        for (NcmStorageId sid : storages) {
            NcmContentMetaDatabase db = {};
            if (R_FAILED(ncmOpenContentMetaDatabase(&db, sid))) continue;
            std::vector<NcmContentMetaKey> keys(64);
            s32 total = 0, written = 0;
            Result lrc = ncmContentMetaDatabaseList(
                &db, &total, &written, keys.data(), static_cast<s32>(keys.size()),
                static_cast<NcmContentMetaType>(0), 0,
                base_tid, base_tid + 0x1FFFULL, static_cast<NcmContentInstallType>(0));
            if (R_SUCCEEDED(lrc) && total > written) {
                keys.resize(static_cast<size_t>(total));
                lrc = ncmContentMetaDatabaseList(
                    &db, &total, &written, keys.data(), static_cast<s32>(keys.size()),
                    static_cast<NcmContentMetaType>(0), 0,
                    base_tid, base_tid + 0x1FFFULL, static_cast<NcmContentInstallType>(0));
            }
            if (R_SUCCEEDED(lrc) && written > 0) {
                for (s32 i = 0; i < written; ++i) {
                    installer::ContentStorageRecord rec = {};
                    rec.key = keys[static_cast<size_t>(i)];
                    rec.storage_id = static_cast<u64>(sid);
                    ncmFallback.push_back(rec);
                }
            }
            ncmContentMetaDatabaseClose(&db);
        }
        ncmInvalidateRightsIdCache(); // FW 9.0.0+, safely ignored on older FW
    }
    ncmExit();

    if (ok && R_SUCCEEDED(nsInitialize())) {
        std::vector<installer::ContentStorageRecord> records;
        Result listRc = installer::nsListApplicationRecordContentMetaCustom(base_tid, records);
        if (R_FAILED(listRc) || records.empty()) {
            records = std::move(ncmFallback);
        }
        std::vector<installer::ContentStorageRecord> filtered;
        filtered.reserve(records.size());
        for (const auto& rec : records) {
            if (rec.key.id == metaKey.id &&
                rec.key.version == metaKey.version &&
                rec.key.type == metaKey.type) {
                continue;
            }
            filtered.push_back(rec);
        }
        installer::nsDeleteApplicationRecordCustom(base_tid);
        if (!filtered.empty()) {
            installer::nsPushApplicationRecordCustom(
                base_tid, installer::NsApplicationRecordType_Installed,
                filtered.data(), static_cast<s32>(filtered.size()));
        }
        if (metaKey.type == NcmContentMetaType_Patch) {
            u32 maxPatchVer = 0;
            for (const auto& rec : filtered) {
                if (rec.key.type == NcmContentMetaType_Patch && rec.key.version > maxPatchVer) {
                    maxPatchVer = rec.key.version;
                }
            }
            installer::nsSyncLaunchVersion(base_tid, maxPatchVer);
        }
        nsDeleteRedundantApplicationEntity();
        nsExit();
    }
    return ok;
}

static void getInstalledComponentsAndSizes(
    const std::vector<uint64_t>& baseTids,
    std::unordered_map<uint64_t, GameComponentData>& out_data,
    const std::function<bool()>& shouldCancel = nullptr) {
    if (baseTids.empty()) return;
    if (shouldCancel && shouldCancel()) return;

    std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
    Result nsRc = nsInitialize();
    Result ncmRc = ncmInitialize();

    NcmContentMetaDatabase dbSd = {}, dbNand = {};
    bool hasSdDb = R_SUCCEEDED(ncmOpenContentMetaDatabase(&dbSd, NcmStorageId_SdCard));
    bool hasNandDb = R_SUCCEEDED(ncmOpenContentMetaDatabase(&dbNand, NcmStorageId_BuiltInUser));

    struct ApplicationOccupiedSizeEntity {
        uint8_t storage_id;
        uint8_t reserved[7];
        uint64_t app_size;
        uint64_t patch_size;
        uint64_t aoc_size;
    };

    for (uint64_t tid : baseTids) {
        if (shouldCancel && shouldCancel()) break;
        GameComponentData gcd;
        if (R_SUCCEEDED(nsRc)) {
            NsApplicationOccupiedSize occSize = {};
            if (R_SUCCEEDED(nsCalculateApplicationOccupiedSize(tid, &occSize))) {
                const auto* entities = reinterpret_cast<const ApplicationOccupiedSizeEntity*>(&occSize);
                for (int e = 0; e < 4; ++e) {
                    gcd.appSize += entities[e].app_size;
                    gcd.patchSize += entities[e].patch_size;
                    gcd.dlcSize += entities[e].aoc_size;
                }
                gcd.totalSize = gcd.appSize + gcd.patchSize + gcd.dlcSize;
            }

            s32 metaCount = 0;
            if (R_SUCCEEDED(nsCountApplicationContentMeta(tid, &metaCount)) && metaCount > 0) {
                std::vector<NsApplicationContentMetaStatus> metaList(metaCount);
                s32 outCount = 0;
                if (R_SUCCEEDED(nsListApplicationContentMetaStatus(tid, 0, metaList.data(), metaCount, &outCount))) {
                    metaList.resize(outCount);
                    int dlcIdx = 1;
                    for (const auto& cms : metaList) {
                        InstalledComponent comp;
                        comp.titleId = cms.application_id;
                        comp.version = cms.version;
                        comp.storageId = cms.storageID;

                        NcmContentMetaDatabase* db = (cms.storageID == NcmStorageId_SdCard) ? &dbSd : &dbNand;
                        bool dbValid = (cms.storageID == NcmStorageId_SdCard) ? hasSdDb : hasNandDb;
                        if (dbValid) {
                            NcmContentMetaKey key = {};
                            key.id = cms.application_id;
                            key.version = cms.version;
                            key.type = static_cast<NcmContentMetaType>(cms.meta_type);
                            key.install_type = NcmContentInstallType_Full;
                            u64 cSize = 0;
                            if (R_SUCCEEDED(ncmContentMetaDatabaseGetSize(db, &cSize, &key))) {
                                comp.sizeBytes = cSize;
                            }
                        }

                        if (cms.meta_type == NcmContentMetaType_Application) {
                            comp.type = InstalledComponent::Type::BaseGame;
                            comp.displayName = "app/library/comp_base_game"_i18n;
                            if (comp.sizeBytes == 0) comp.sizeBytes = gcd.appSize;
                            gcd.components.push_back(comp);
                        } else if (cms.meta_type == NcmContentMetaType_Patch) {
                            comp.type = InstalledComponent::Type::Patch;
                            comp.displayName = brls::getStr("app/library/comp_patch", "#" + std::to_string(catalog::updateOrdinal(cms.version)));
                            if (comp.sizeBytes == 0) comp.sizeBytes = gcd.patchSize;
                            gcd.components.push_back(comp);
                        } else if (cms.meta_type == NcmContentMetaType_AddOnContent) {
                            comp.type = InstalledComponent::Type::Dlc;
                            comp.displayName = brls::getStr("app/library/comp_dlc", std::to_string(dlcIdx++));
                            gcd.dlcCount++;
                            gcd.components.push_back(comp);
                        }
                    }
                }
            }
        }
        out_data[tid] = std::move(gcd);
    }

    if (hasSdDb) ncmContentMetaDatabaseClose(&dbSd);
    if (hasNandDb) ncmContentMetaDatabaseClose(&dbNand);
    if (R_SUCCEEDED(ncmRc)) ncmExit();
    if (R_SUCCEEDED(nsRc)) nsExit();
}

// Everything installed, from a handful of batch ncm List calls (3 content
// types x SD/NAND) instead of per-game queries:
//   out_sigs     application id -> signature of its installed base, patch and
//                DLC keys; it changes whenever anything of the game is
//                installed, updated or removed;
//   out_patches  application id -> highest installed patch version.
// out_present: games with their base or update on the SD card, in system
// memory or on an inserted game card. A game without either is only a record
// left behind by an SD card that is not in the console (or an archived game).
// Returns false when the content databases could not be read at all.
static bool collectInstalledContent(std::unordered_map<uint64_t, std::string>& out_sigs,
                                    std::unordered_map<uint64_t, uint32_t>& out_patches,
                                    std::unordered_set<uint64_t>& out_present) {
    struct Key { uint64_t app; uint8_t type; uint64_t id; uint32_t version; uint8_t storage; };
    std::vector<Key> keys;

    std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
    if (R_FAILED(ncmInitialize())) return false;
    bool anyDb = false;

    // The game card only answers "is the game here"; it stays out of the
    // content signatures so inserting a card does not invalidate the cache.
    {
        NcmContentMetaDatabase db;
        if (R_SUCCEEDED(ncmOpenContentMetaDatabase(&db, NcmStorageId_GameCard))) {
            std::vector<NcmContentMetaKey> buf(16);
            s32 total = 0, written = 0;
            if (R_SUCCEEDED(ncmContentMetaDatabaseList(&db, &total, &written, buf.data(), static_cast<s32>(buf.size()),
                                                       NcmContentMetaType_Application, 0, 0, UINT64_MAX,
                                                       NcmContentInstallType_Full))) {
                for (s32 i = 0; i < written; ++i) out_present.insert(buf[static_cast<size_t>(i)].id & ~0x1FFFULL);
            }
            ncmContentMetaDatabaseClose(&db);
        }
    }

    for (NcmStorageId sid : {NcmStorageId_SdCard, NcmStorageId_BuiltInUser}) {
        NcmContentMetaDatabase db;
        if (R_FAILED(ncmOpenContentMetaDatabase(&db, sid))) continue;
        anyDb = true;
        for (NcmContentMetaType type : {NcmContentMetaType_Application, NcmContentMetaType_Patch,
                                        NcmContentMetaType_AddOnContent}) {
            std::vector<NcmContentMetaKey> buf(512);
            s32 total = 0, written = 0;
            Result rc = ncmContentMetaDatabaseList(&db, &total, &written, buf.data(), static_cast<s32>(buf.size()),
                                                   type, 0, 0, UINT64_MAX, NcmContentInstallType_Full);
            if (R_SUCCEEDED(rc) && total > written) {
                buf.resize(static_cast<size_t>(total));
                rc = ncmContentMetaDatabaseList(&db, &total, &written, buf.data(), static_cast<s32>(buf.size()),
                                                type, 0, 0, UINT64_MAX, NcmContentInstallType_Full);
            }
            if (R_FAILED(rc)) continue;
            for (s32 i = 0; i < written; ++i) {
                const NcmContentMetaKey& k = buf[static_cast<size_t>(i)];
                keys.push_back({k.id & ~0x1FFFULL, static_cast<uint8_t>(type), k.id, k.version, static_cast<uint8_t>(sid)});
                if (type != NcmContentMetaType_AddOnContent) out_present.insert(k.id & ~0x1FFFULL);
                if (type == NcmContentMetaType_Patch) {
                    uint32_t& v = out_patches[k.id & ~0x1FFFULL];
                    if (k.version > v) v = k.version;
                }
            }
        }
        ncmContentMetaDatabaseClose(&db);
    }
    ncmExit();

    std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
        if (a.app != b.app) return a.app < b.app;
        if (a.id != b.id) return a.id < b.id;
        if (a.version != b.version) return a.version < b.version;
        return a.storage < b.storage;
    });
    char buf[64];
    for (const Key& k : keys) {
        std::snprintf(buf, sizeof(buf), "%u:%llx:%u:%u;", k.type, (unsigned long long)k.id, k.version, k.storage);
        out_sigs[k.app] += buf;
    }
    return anyDb;
}

// Per-game results of the expensive scan steps (NACP name/version, SDK,
// occupied sizes, component list), kept on the SD card and reused while the
// game's content signature is unchanged. Without it every library open ran
// several ns/ncm calls and an NCA header read per installed game.
struct ScanCacheEntry {
    std::string sig;
    std::string name;
    std::string displayVersion;
    std::string sdk;
    GameComponentData gcd;
};

static std::string scanCachePath() { return std::string(TSNX_CACHE_DIR) + "/library_scan.json"; }

static std::string componentLabel(InstalledComponent::Type type, uint32_t version, int dlcIndex) {
    switch (type) {
        case InstalledComponent::Type::BaseGame: return "app/library/comp_base_game"_i18n;
        case InstalledComponent::Type::Patch:
            return brls::getStr("app/library/comp_patch", "#" + std::to_string(catalog::updateOrdinal(version)));
        case InstalledComponent::Type::Dlc: return brls::getStr("app/library/comp_dlc", std::to_string(dlcIndex));
        default: return "";
    }
}

static std::unordered_map<uint64_t, ScanCacheEntry> loadScanCache() {
    std::unordered_map<uint64_t, ScanCacheEntry> out;
    std::ifstream in(scanCachePath());
    if (!in) return out;
    // A damaged cache only means a full rescan, never a crash
    try {
    nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("v", 0) != 1 || !j.contains("titles")) return out;
    for (auto it = j["titles"].begin(); it != j["titles"].end(); ++it) {
        const auto& t = it.value();
        if (!t.is_object()) continue;
        uint64_t tid = std::strtoull(it.key().c_str(), nullptr, 16);
        ScanCacheEntry e;
        e.sig = t.value("sig", "");
        e.name = util::sanitizeUtf8(t.value("name", ""));
        e.displayVersion = util::sanitizeUtf8(t.value("ver", ""));
        e.sdk = t.value("sdk", "");
        e.gcd.totalSize = t.value("total", 0ULL);
        e.gcd.appSize = t.value("app", 0ULL);
        e.gcd.patchSize = t.value("patch", 0ULL);
        e.gcd.dlcSize = t.value("dlc", 0ULL);
        e.gcd.dlcCount = t.value("dlcCount", 0);
        int dlcIdx = 1;
        if (t.contains("comps") && t["comps"].is_array()) {
            for (const auto& c : t["comps"]) {
                InstalledComponent comp;
                comp.type = static_cast<InstalledComponent::Type>(c.value("t", 0));
                comp.titleId = std::strtoull(c.value("id", "0").c_str(), nullptr, 16);
                comp.version = c.value("v", 0u);
                comp.sizeBytes = c.value("sz", 0ULL);
                comp.storageId = static_cast<uint8_t>(c.value("s", 0));
                comp.displayName = componentLabel(comp.type, comp.version,
                                                  comp.type == InstalledComponent::Type::Dlc ? dlcIdx++ : 0);
                e.gcd.components.push_back(std::move(comp));
            }
        }
        out[tid] = std::move(e);
    }
    } catch (const std::exception& ex) {
        util::logLine(std::string("library: scan cache ignored: ") + ex.what());
        out.clear();
    }
    return out;
}

std::unordered_map<uint64_t, CachedInstalledGame> cachedInstalledGames() {
    std::unordered_map<uint64_t, CachedInstalledGame> out;
    for (auto& kv : loadScanCache()) {
        CachedInstalledGame g;
        g.name = std::move(kv.second.name);
        g.displayVersion = std::move(kv.second.displayVersion);
        for (const auto& c : kv.second.gcd.components) {
            if (c.type == InstalledComponent::Type::Patch && c.version > g.patchVersion) g.patchVersion = c.version;
        }
        out[kv.first] = std::move(g);
    }
    return out;
}

bool catalogHasNewerVersion(uint64_t appId, const std::string& installedName,
                            const std::string& displayVersion, uint32_t patchVersion) {
    const uint64_t app = appId & ~0x1FFFULL;
    auto idx = catalog::releaseIndex();
    auto it = idx->byApp.find(app);
    if (it == idx->byApp.end() || it->second.empty()) return false;
    const Game* best = catalog::rankReleasePtrs(it->second, installedName, app).front();
    return catalog::compareRelease(catalog::titleVersion(*best, app), displayVersion, patchVersion) ==
           catalog::VersionCmp::Newer;
}

static void saveScanCache(const std::unordered_map<uint64_t, ScanCacheEntry>& cache) {
    nlohmann::json titles = nlohmann::json::object();
    char key[32];
    for (const auto& kv : cache) {
        const ScanCacheEntry& e = kv.second;
        nlohmann::json comps = nlohmann::json::array();
        for (const auto& c : e.gcd.components) {
            char id[32];
            std::snprintf(id, sizeof(id), "%016llX", (unsigned long long)c.titleId);
            comps.push_back({{"t", static_cast<int>(c.type)}, {"id", id}, {"v", c.version},
                             {"sz", c.sizeBytes}, {"s", c.storageId}});
        }
        std::snprintf(key, sizeof(key), "%016llX", (unsigned long long)kv.first);
        titles[key] = {{"sig", e.sig}, {"name", e.name}, {"ver", e.displayVersion}, {"sdk", e.sdk},
                       {"total", e.gcd.totalSize}, {"app", e.gcd.appSize}, {"patch", e.gcd.patchSize},
                       {"dlc", e.gcd.dlcSize}, {"dlcCount", e.gcd.dlcCount}, {"comps", comps}};
    }
    nlohmann::json root = {{"v", 1}, {"titles", titles}};
    std::string text;
    try {
        // Bad UTF-8 is replaced instead of throwing (it used to kill the app)
        text = root.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    } catch (const std::exception& ex) {
        util::logLine(std::string("library: scan cache not saved: ") + ex.what());
        return;
    }
    std::string tmp = scanCachePath() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return;
        out << text;
        if (!out) return;
    }
    std::remove(scanCachePath().c_str());
    std::rename(tmp.c_str(), scanCachePath().c_str());
}
#endif


LibraryRowCell::LibraryRowCell() {
    this->inflateFromXMLRes("xml/library_row_cell.xml");
}

LibraryRowCell::~LibraryRowCell() {
    if (imageToken) *imageToken = false;
}

LibraryRowCell* LibraryRowCell::create() {
    return new LibraryRowCell();
}

static void replaceAll(std::string& str, const std::string& from, const std::string& to) {
    size_t start_pos = 0;
    while ((start_pos = str.find(from, start_pos)) != std::string::npos) {
        str.replace(start_pos, from.length(), to);
        start_pos += to.length();
    }
}

static std::string cleanNameForMatching(const std::string& name) {
    std::string lower;
    lower.reserve(name.size());
    for (char c : name) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    
    // Replace common variants
    replaceAll(lower, "&", "and");
    replaceAll(lower, "+", "plus");
    replaceAll(lower, "part 1", "1");
    replaceAll(lower, "part i", "1");
    replaceAll(lower, "part 2", "2");
    replaceAll(lower, "part ii", "2");
    replaceAll(lower, "part 3", "3");
    replaceAll(lower, "part iii", "3");
    replaceAll(lower, "part 4", "4");
    replaceAll(lower, "part iv", "4");
    replaceAll(lower, "part 5", "5");
    replaceAll(lower, "part v", "5");
    
    // Replace roman numerals at word boundaries or ends of string
    replaceAll(lower, " iii", " 3");
    replaceAll(lower, " ii", " 2");
    replaceAll(lower, " iv", " 4");
    replaceAll(lower, " ix", " 9");
    replaceAll(lower, " viii", " 8");
    replaceAll(lower, " vii", " 7");
    replaceAll(lower, " vi", " 6");
    replaceAll(lower, " v", " 5");
    replaceAll(lower, " x", " 10");
    
    std::string result;
    bool inBrackets = false;
    int parenDepth = 0;
    
    for (size_t i = 0; i < lower.size(); ++i) {
        unsigned char c = lower[i];
        
        // Handle common UTF-8 chars (2-byte sequences starting with 0xC3)
        if (c == 0xC3 && i + 1 < lower.size()) {
            unsigned char next = lower[i+1];
            char replacement = 0;
            if (next >= 0xA8 && next <= 0xAB) replacement = 'e';
            else if (next >= 0xA0 && next <= 0xA4) replacement = 'a';
            else if (next >= 0xB2 && next <= 0xB6) replacement = 'o';
            else if (next >= 0xB9 && next <= 0xBC) replacement = 'u';
            else if (next >= 0xAC && next <= 0xAF) replacement = 'i';
            else if (next == 0xB1) replacement = 'n';
            
            if (replacement != 0 && !inBrackets && parenDepth == 0) {
                result.push_back(replacement);
            }
            i++; // skip next byte
            continue;
        }
        
        if (c == '[' || c == '{') {
            inBrackets = true;
        } else if (c == ']' || c == '}') {
            inBrackets = false;
        } else if (c == '(') {
            parenDepth++;
        } else if (c == ')') {
            if (parenDepth > 0) parenDepth--;
        } else if (!inBrackets && parenDepth == 0) {
            if (std::isalnum(c)) {
                result.push_back(static_cast<char>(c));
            }
        }
    }
    
    if (result.empty()) {
        for (char c : lower) {
            if (std::isalnum(static_cast<unsigned char>(c))) {
                result.push_back(c);
            }
        }
    }
    return result;
}

static std::string getFirstTwoWords(const std::string& str) {
    std::string clean;
    for (char c : str) {
        if (c == ':' || c == '-' || c == ',' || c == '.' || c == '!' || c == '?' || c == '\'' || c == '\"') {
            clean.push_back(' ');
        } else {
            clean.push_back(c);
        }
    }
    std::stringstream ss(clean);
    std::string word1, word2;
    if (ss >> word1) {
        if (ss >> word2) {
            return word1 + " " + word2;
        }
        return word1;
    }
    return "";
}

static std::vector<std::string> tokenizeNameForMatching(const std::string& name) {
    std::string lower;
    lower.reserve(name.size());
    for (char c : name) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    replaceAll(lower, "&", "and");
    replaceAll(lower, "+", "plus");

    std::string noTags;
    noTags.reserve(lower.size());
    bool inBracket = false;
    for (char c : lower) {
        if (c == '[' || c == '{') inBracket = true;
        else if (c == ']' || c == '}') inBracket = false;
        else if (!inBracket) noTags.push_back(c);
    }

    std::vector<std::string> tokens;
    std::string current;
    for (char c : noTags) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            current.push_back(c);
        } else {
            if (!current.empty()) {
                if (current != "repack" && current != "nsz" && current != "nsp" &&
                    current != "xci" && current != "xcz" && current != "rus" &&
                    current != "eng" && current != "multi" && current != "mod") {
                    tokens.push_back(current);
                }
                current.clear();
            }
        }
    }
    if (!current.empty()) {
        if (current != "repack" && current != "nsz" && current != "nsp" &&
            current != "xci" && current != "xcz" && current != "rus" &&
            current != "eng" && current != "multi" && current != "mod") {
            tokens.push_back(current);
        }
    }
    return tokens;
}

static std::vector<std::string> significantTokens(const std::vector<std::string>& instTokens) {
    std::vector<std::string> sigInst;
    sigInst.reserve(instTokens.size());
    for (const auto& t : instTokens) {
        if (t.length() > 1) sigInst.push_back(t);
    }
    if (sigInst.empty()) sigInst = instTokens;
    return sigInst;
}

static bool tokensMatchGamePrecomputed(const std::vector<std::string>& instTokens,
                                       const std::vector<std::string>& sigInst,
                                       const std::vector<std::string>& catTokens) {
    if (instTokens.empty() || catTokens.empty()) return false;
    if (instTokens == catTokens) return true;
    if (instTokens.size() == 1) {
        const std::string& t = instTokens[0];
        bool inCat = false;
        for (const auto& ct : catTokens) {
            if (ct == t) { inCat = true; break; }
        }
        return inCat && (catTokens.size() <= 3 || t.length() >= 5);
    }
    for (const auto& t : sigInst) {
        bool found = false;
        for (const auto& ct : catTokens) {
            if (ct == t) { found = true; break; }
        }
        if (!found) return false;
    }
    return true;
}

struct CatalogNameIndex {
    std::shared_ptr<const std::vector<Game>> snapshot;
    std::unordered_map<std::string, std::vector<const Game*>> exactByCleanName;
    std::vector<std::pair<std::string, const Game*>> byCleanName;
    std::vector<std::pair<std::vector<std::string>, const Game*>> byTokens;
};

static std::shared_ptr<const CatalogNameIndex> getCatalogNameIndex(
    const std::shared_ptr<const std::vector<Game>>& snapshot,
    const std::function<bool()>& shouldCancel) {
    static std::mutex mtx;
    static std::shared_ptr<const CatalogNameIndex> cached;
    if (!snapshot) return nullptr;
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (cached && cached->snapshot == snapshot) return cached;
    }
    auto idx = std::make_shared<CatalogNameIndex>();
    idx->snapshot = snapshot;
    idx->exactByCleanName.reserve(snapshot->size());
    idx->byCleanName.reserve(snapshot->size());
    idx->byTokens.reserve(snapshot->size());
    for (size_t i = 0; i < snapshot->size(); ++i) {
        if ((i & 255) == 0 && shouldCancel && shouldCancel()) return nullptr;
        const Game& g = (*snapshot)[i];
        std::string cn = cleanNameForMatching(g.title);
        if (!cn.empty()) {
            idx->exactByCleanName[cn].push_back(&g);
            idx->byCleanName.emplace_back(std::move(cn), &g);
        }
        auto tokens = tokenizeNameForMatching(g.title);
        if (!tokens.empty()) {
            idx->byTokens.emplace_back(std::move(tokens), &g);
        }
    }
    std::lock_guard<std::mutex> lock(mtx);
    if (cached && cached->snapshot == snapshot) return cached;
    cached = idx;
    return idx;
}

static std::string formatLibrarySubtitle(const LibraryItem& item) {
    if (item.isPort) {
        std::string line = brls::getStr("app/ports/library_line", std::to_string(item.portFiles));
        if (item.totalSizeBytes > 0) line += " • " + util::formatFileSize(item.totalSizeBytes, 1);
        if (!item.portVariant.empty()) line += " • " + item.portVariant;
        return line;
    }
    char tidBuf[32];
    std::snprintf(tidBuf, sizeof(tidBuf), "%016llX", (unsigned long long)item.titleId);
    std::string tidLine = std::string("ID: ") + tidBuf;
    if (item.totalSizeBytes > 0) {
        tidLine += " • " + util::formatFileSize(item.totalSizeBytes, 1);
    }
    if (!item.sdkVersion.empty()) {
        tidLine += " • SDK " + item.sdkVersion;
    }
    return tidLine;
}


LibraryView::LibraryView() {
    cancelToken_ = std::make_shared<std::atomic<bool>>(false);
}

LibraryView::~LibraryView() {
    if (cancelToken_) {
        cancelToken_->store(true);
    }
}

void LibraryView::onContentAvailable() {
    if (recycler) {
        recycler->registerCell("Row", []() { return LibraryRowCell::create(); });
        recycler->setDataSource(new LibraryDataSource(this));
    }

    this->registerAction("app/library/update_all"_i18n, brls::ControllerButton::BUTTON_START, [this](brls::View*) {
        if (isScanning_) {
            brls::Application::notify("app/library/scanning_games"_i18n);
            return true;
        }
        updateAllGames();
        return true;
    });

    updateSpaceHint();
    scanForUpdates();
}

void LibraryView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    if (resetState && recycler && !sections_.empty()) {
        brls::Application::giveFocus(recycler);
    }
}

namespace {
std::string libraryRowKey(const LibraryItem& item) {
    if (!item.homebrewPackage.empty()) return "homebrew:" + item.homebrewPackage;
    if (!item.portKey.empty()) return "port:" + item.portKey;
    if (item.titleId) return "title:" + std::to_string(item.titleId);
    if (!item.game.topic_id.empty()) return "topic:" + item.game.topic_id;
    return {};
}
} // namespace

std::optional<LibraryView::ListPosition> LibraryView::currentListPosition() {
    if (!recycler || !recycler->getContentBox()) return std::nullopt;
    for (auto* view = brls::Application::getCurrentFocus(); view && view != recycler; view = view->getParent()) {
        auto* cell = dynamic_cast<LibraryRowCell*>(view);
        if (!cell || cell->getParent() != recycler->getContentBox()) continue;
        const auto path = cell->getIndexPath();
        if (path.section < sections_.size() && path.row >= 0 &&
                static_cast<size_t>(path.row) < sections_[path.section].items.size()) {
            return ListPosition{path, libraryRowKey(sections_[path.section].items[path.row]),
                                cell->getY() - recycler->getY()};
        }
        break;
    }
    return std::nullopt;
}

void LibraryView::onPause() {
    brls::Activity::onPause();
    returnPosition_ = currentListPosition();
    needsRefreshOnReturn_ = true;
}

void LibraryView::onResume() {
    brls::Activity::onResume();
    if (needsRefreshOnReturn_) {
        needsRefreshOnReturn_ = false;
        refreshAfterReturn(32);
    }
}

void LibraryView::refreshAfterReturn(unsigned attempts) {
    if (!attempts) return;
    auto token = cancelToken_;
    // Borealis resumes the parent before it removes the detail view and
    // restores the saved focus. Reloading earlier can invalidate that focus.
    brls::delay(32, [this, token, attempts] {
        if (!token || token->load() || g_appExiting.load()) return;
        const auto stack = brls::Application::getActivitiesStack();
        if (stack.empty()) return;
        if (stack.back() != this) {
            if (stack.size() > 1 && stack[stack.size() - 2] == this)
                refreshAfterReturn(attempts - 1);
            return;
        }
        if (!getContentView()) return;
        if (!rawItems_.empty() || !sections_.empty()) rebuildSections();
        returnPosition_.reset();
        util::logLine("library: refreshed after returning from details; homebrew updates=" +
                      std::to_string(homebrew::Catalog::instance().libraryUpdatesAvailable()));
        scanForUpdates();
    });
}

void LibraryView::rebuildSections(int targetSection, int targetRow) {
    const bool explicitTarget = targetSection >= 0 && targetRow >= 0;
    const auto position = explicitTarget ? std::nullopt :
                          (returnPosition_ ? returnPosition_ : currentListPosition());
    sections_.clear();

    // A completed install may overtake a scan already in flight. Use the
    // current in-memory install records before constructing rows and badges.
    auto& hb = homebrew::Catalog::instance();
    const auto installed = hb.installedSnapshot();
    std::unordered_map<std::string, const homebrew::Package*> byKey;
    const auto packages = hb.snapshot();
    for (const auto& p : *packages) byKey.emplace(catalog::port_detail::lowerAscii(p.name), &p);
    for (auto& item : rawItems_) {
        if (item.homebrewPackage.empty()) continue;
        const auto i = installed->find(item.homebrewPackage);
        const auto p = byKey.find(item.homebrewPackage);
        if (i == installed->end() || !i->second.present || p == byKey.end()) continue;
        const auto& local = i->second;
        item.currentVersion = local.version.empty() ? "—" : local.version;
        item.latestVersion = p->second->version.empty() ? "—" : p->second->version;
        item.portUpdateStatus = catalog::PortUpdateStatus::UpToDate;
        switch (homebrew::libraryStatus(p->second, local)) {
            case homebrew::LibraryStatus::Update: item.status = GameUpdateStatus::UpdateAvailable; break;
            case homebrew::LibraryStatus::CatalogOlder:
                item.portUpdateStatus = catalog::PortUpdateStatus::Older;
                [[fallthrough]];
            case homebrew::LibraryStatus::Current: item.status = GameUpdateStatus::UpToDate; break;
            case homebrew::LibraryStatus::CannotCompare: item.status = GameUpdateStatus::VersionUnavailable; break;
            case homebrew::LibraryStatus::NoDownload: item.status = GameUpdateStatus::NotInCatalog; break;
        }
    }

    std::vector<LibraryItem> homebrewItems;
    std::vector<LibraryItem> modsUpdates;
    std::vector<LibraryItem> normalUpdates;
    std::vector<LibraryItem> ignoredItems;
    std::vector<LibraryItem> upToDateItems;
    std::vector<LibraryItem> otherItems;
    std::vector<LibraryItem> portItems;
    std::vector<LibraryItem> untrackedPortItems;
    std::vector<LibraryItem> notInstalledItems;

    auto& ignoredMgr = catalog::IgnoredUpdatesManager::instance();

    for (const auto& src : rawItems_) {
        LibraryItem item = src;   // one copy per item (it was copied twice)
        if (!item.homebrewPackage.empty()) {
            homebrewItems.push_back(std::move(item));
            continue;
        }
        if (item.isPort) {
            (item.portKey.empty() ? untrackedPortItems : portItems).push_back(std::move(item));
            continue;
        }
        if (item.status == GameUpdateStatus::NotInstalled) {
            notInstalledItems.push_back(std::move(item));
            continue;
        }
        item.updateIgnored = ignoredMgr.isIgnored(item.titleId);
        if (item.updateIgnored) {
            item.status = GameUpdateStatus::UpdateIgnored;
            ignoredItems.push_back(std::move(item));
        } else if (item.status == GameUpdateStatus::UpdateAvailable) {
            if (item.hasMods) {
                modsUpdates.push_back(std::move(item));
            } else {
                normalUpdates.push_back(std::move(item));
            }
        } else if (item.status == GameUpdateStatus::UpToDate) {
            upToDateItems.push_back(std::move(item));
        } else {
            otherItems.push_back(std::move(item));
        }
    }

    auto sortAlpha = [](std::vector<LibraryItem>& list) {
        // cleanTitle() builds a new string: compute each key once instead of
        // twice per comparison.
        std::vector<std::pair<std::string, size_t>> keys;
        keys.reserve(list.size());
        for (size_t i = 0; i < list.size(); ++i) {
            keys.emplace_back(cleanTitle(list[i].game.title), i);
        }
        std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) {
            return a.first < b.first;
        });
        std::vector<LibraryItem> sorted;
        sorted.reserve(list.size());
        for (const auto& k : keys) sorted.push_back(std::move(list[k.second]));
        list = std::move(sorted);
    };

    sortAlpha(homebrewItems);
    std::stable_partition(homebrewItems.begin(), homebrewItems.end(), [](const LibraryItem& item) {
        return item.status == GameUpdateStatus::UpdateAvailable;
    });
    sortAlpha(modsUpdates);
    sortAlpha(normalUpdates);
    sortAlpha(upToDateItems);
    sortAlpha(otherItems);
    sortAlpha(ignoredItems);
    sortAlpha(portItems);
    sortAlpha(untrackedPortItems);
    std::stable_sort(portItems.begin(), portItems.end(), [](const LibraryItem& a, const LibraryItem& b) {
        auto priority = [](catalog::PortUpdateStatus status) {
            if (status == catalog::PortUpdateStatus::UpdateAvailable) return 0;
            if (status == catalog::PortUpdateStatus::ReleaseChanged) return 1;
            return 2;
        };
        return priority(a.portUpdateStatus) < priority(b.portUpdateStatus);
    });
    sortAlpha(notInstalledItems);

    if (!modsUpdates.empty()) {
        std::string title = brls::getStr("app/library/section_mods_updates", std::to_string(modsUpdates.size()));
        sections_.push_back({title, std::move(modsUpdates)});
    }
    if (!normalUpdates.empty()) {
        std::string title = brls::getStr("app/library/section_updates", std::to_string(normalUpdates.size()));
        sections_.push_back({title, std::move(normalUpdates)});
    }
    if (!upToDateItems.empty()) {
        std::string title = brls::getStr("app/library/section_uptodate", std::to_string(upToDateItems.size()));
        sections_.push_back({title, std::move(upToDateItems)});
    }
    if (!homebrewItems.empty()) {
        const auto pending = std::count_if(homebrewItems.begin(), homebrewItems.end(), [](const LibraryItem& item) {
            return item.status == GameUpdateStatus::UpdateAvailable;
        });
        std::string title = "app/homebrew/title"_i18n;
        if (pending) title += " • " + brls::getStr("app/homebrew/stats_updates", std::to_string(pending));
        sections_.push_back({std::move(title), std::move(homebrewItems)});
    }
    if (!portItems.empty()) {
        std::string title = brls::getStr("app/ports/library_section", std::to_string(portItems.size()));
        sections_.push_back({title, std::move(portItems)});
    }
    if (!untrackedPortItems.empty()) {
        std::string title = brls::getStr("app/ports/untracked_section", std::to_string(untrackedPortItems.size()));
        sections_.push_back({title, std::move(untrackedPortItems)});
    }
    if (!otherItems.empty()) {
        std::string title = brls::getStr("app/library/section_other", std::to_string(otherItems.size()));
        sections_.push_back({title, std::move(otherItems)});
    }
    if (!ignoredItems.empty()) {
        std::string title = brls::getStr("app/library/section_ignored", std::to_string(ignoredItems.size()));
        sections_.push_back({title, std::move(ignoredItems)});
    }
    if (!notInstalledItems.empty()) {
        std::string title = brls::getStr("app/library/section_not_installed", std::to_string(notInstalledItems.size()));
        sections_.push_back({title, std::move(notInstalledItems)});
    }

    if (recycler) {
        brls::IndexPath focusPath(0, 0);
        bool sameRow = false;
        if (position && !sections_.empty()) {
            const size_t section = std::min(position->path.section, sections_.size() - 1);
            const size_t row = std::min(static_cast<size_t>(position->path.row), sections_[section].items.size() - 1);
            focusPath = brls::IndexPath(section, row);
            // Sections may change when an update finishes; find the actual title
            // rather than focusing whatever now occupies the old row.
            for (size_t sec = 0; !position->key.empty() && sec < sections_.size() && !sameRow; ++sec) {
                const auto& items = sections_[sec].items;
                const auto it = std::find_if(items.begin(), items.end(), [&](const LibraryItem& item) {
                    return libraryRowKey(item) == position->key;
                });
                if (it != items.end()) {
                    focusPath = brls::IndexPath(sec, static_cast<size_t>(it - items.begin()));
                    sameRow = true;
                }
            }
        } else if (explicitTarget && !sections_.empty()) {
            size_t sec = static_cast<size_t>(targetSection);
            if (sec >= sections_.size()) sec = sections_.size() - 1;
            int maxRow = static_cast<int>(sections_[sec].items.size()) - 1;
            int r = targetRow;
            if (r > maxRow) r = maxRow;
            if (r < 0) r = 0;
            focusPath = brls::IndexPath(sec, static_cast<size_t>(r));
        }
        recycler->setDefaultCellFocus(focusPath);
        recycler->reloadData();
        if (!sections_.empty()) {
            recycler->setDefaultCellFocus(focusPath);
            recycler->selectRowAt(focusPath, false);
            brls::Application::giveFocus(recycler);
            if (sameRow && position->viewportY >= 0.0f && position->viewportY < recycler->getHeight() &&
                recycler->getContentBox()) {
                for (auto* child : recycler->getContentBox()->getChildren()) {
                    auto* cell = dynamic_cast<LibraryRowCell*>(child);
                    if (!cell) continue;
                    const auto path = cell->getIndexPath();
                    if (path.section != focusPath.section || path.row != focusPath.row) continue;
                    const float cellH = cell->getHeight();
                    if (cellH <= 0.0f || position->viewportY + cellH <= 0.0f) break;
                    const float rowY = recycler->getContentOffsetY() + cell->getY() - recycler->getY();
                    const float targetOffset = std::max(0.0f, rowY - position->viewportY);
                    recycler->setContentOffsetY(targetOffset, false);
                    break;
                }
            }
        }
    }
    updateStatsAndSpace();
}

void LibraryView::toggleUpdateIgnored(uint64_t titleId, const std::string& displayName, int currentSection, int currentRow) {
    bool nowIgnored = catalog::IgnoredUpdatesManager::instance().toggleIgnored(titleId);
    rebuildSections(currentSection, currentRow);
    if (recycler && !sections_.empty()) {
        brls::Application::giveFocus(recycler);
    }
    std::string name = displayName.empty() ? "?" : displayName;
    if (nowIgnored) {
        brls::Application::notify(brls::getStr("app/library/notify_update_disabled", name));
    } else {
        brls::Application::notify(brls::getStr("app/library/notify_update_enabled", name));
    }
}

void LibraryView::openRelease(const LibraryItem& item) {
    std::string rawName = item.rawName;
    uint64_t tid = item.titleId;
    const uint64_t handoffContext = item.matchedByTitleId ? (tid & ~0x1FFFULL) : 0;
    auto openGame = [rawName, tid, handoffContext](const Game& game) {
        if (!game.magnet.empty()) {
            brls::Application::pushActivity(new GameDetailView(game, "", handoffContext));
            return;
        }
        std::string query;
        if (tid != 0) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%016llX", (unsigned long long)tid);
            query = buf;
        } else {
            query = getFirstTwoWords(rawName);
            if (query.empty()) query = rawName;
        }
        brls::Application::pushActivity(new CatalogView(query));
    };

    if (item.releases.size() <= 1) {
        openGame(item.releases.empty() ? item.game : item.releases.front());
        return;
    }

    // Several releases: let the user pick, best one on top
    showReleaseChooser(item.releases, openGame, item.matchedByTitleId ? (item.titleId & ~0x1FFFULL) : 0);
}

namespace {
std::atomic<bool> g_updateAllRunning{false};
}

void LibraryView::updateAllGames() {
    if (g_updateAllRunning.load()) {
        brls::Application::notify("app/library/update_all_running"_i18n);
        return;
    }

    std::vector<LibraryItem> targets;
    int withMods = 0;
    bool hasPortUpdates = false;
    for (const auto& it : rawItems_) {
        if (!it.homebrewPackage.empty()) continue;  // Never queue a homebrew update as NSP.
        // Ports require their own installer and a confirmed language/mod/engine
        // variant. Never pass a forwarder Title ID to the native NSP updater.
        if (it.isPort) {
            hasPortUpdates = hasPortUpdates || portUpdateNeedsReview(it.portUpdateStatus);
            continue;
        }
        bool ignored = catalog::IgnoredUpdatesManager::instance().isIgnored(it.titleId);
        if (it.status == GameUpdateStatus::UpdateAvailable && !ignored && !it.releases.empty()) {
            targets.push_back(it);
            if (it.hasMods) ++withMods;
        }
    }
    if (targets.empty()) {
        brls::Application::notify(hasPortUpdates ? "app/ports/update_separately"_i18n
                                                 : "app/library/update_all_none"_i18n);
        return;
    }

    std::string msg = brls::getStr("app/library/update_all_confirm", util::pluralize("app/plural/games", static_cast<long long>(targets.size())));
    if (hasPortUpdates) msg += "\n\n" + "app/ports/update_separately"_i18n;
    if (withMods > 0) msg += "\n\n" + brls::getStr("app/library/update_all_mods_note", std::to_string(withMods));
    auto* dialog = new brls::Dialog(msg);
    dialog->addButton("app/common/yes"_i18n, [targets]() {
        if (g_updateAllRunning.exchange(true)) return;
        // Own thread, not a borealis pool worker: each game waits for its
        // torrent's metadata (seconds to a minute), and the pool has 3 workers.
        bool started = util::runInBackground([targets]() {
            int queued = 0;
            std::vector<std::string> failed;
            const size_t total = targets.size();
            for (size_t n = 0; n < total && !g_appExiting.load(); ++n) {
                const LibraryItem& item = targets[n];
                std::string name = item.rawName.empty() ? cleanTitle(item.game.title) : item.rawName;
                brls::sync([n, total, name]() {
                    brls::Application::notify(brls::getStr("app/library/update_all_progress",
                                                           std::to_string(n + 1), std::to_string(total), name));
                });

                // Newest update package in up to two usable torrent releases; skip
                // magnetless/metadata-only or non-newer entries without consuming slots.
                const uint64_t baseAppId = item.titleId & ~0x1FFFULL;
                const uint64_t patchId = baseAppId | 0x800ULL;
                bool done = false;
                const auto candidates = ui::selectUpdateProbeCandidates(
                    item.releases, baseAppId, item.installedDisplayVersion, item.installedPatchVersion, 2);
                for (size_t r : candidates) {
                    if (done || g_appExiting.load()) break;
                    const Game& rel = item.releases[r];
                    // A file name without an ID belongs to the release's game only
                    // when the release holds one game.
                    const std::string fallbackTid = rel.titles.size() > 1 ? std::string() : rel.title_id;
                    std::vector<torrent::TorrentFileInfo> files;
                    std::string err;
                    if (!ui::DownloadManager::instance().getImpl().probeTorrentFiles(rel.magnet, files, &err)) {
                        util::logLine("update_all: probe failed for " + rel.topic_id + ": " + err);
                        continue;
                    }
                    const torrent::TorrentFileInfo* best = nullptr;
                    uint32_t bestVer = 0;
                    for (const auto& f : files) {
                        if (!isSwitchPackageFile(f.name)) continue;
                        if (torrentFileTitleId(f.name, fallbackTid) != patchId) continue;
                        uint32_t v = util::parseVersionFromFileName(f.name);
                        if (v > item.installedPatchVersion && v >= bestVer) {
                            best = &f;
                            bestVer = v;
                        }
                    }
                    if (best) {
                        util::logLine("update_all: " + name + " -> topic " + rel.topic_id + " file '" + best->name +
                                      "' v" + std::to_string(bestVer));
                        Game g = rel;
                        torrent::TorrentFileInfo f = *best;
                        brls::sync([g, f]() { queueSwitchPackage(g, f); });
                        done = true;
                    } else {
                        util::logLine("update_all: topic " + rel.topic_id + " has no update newer than installed v" +
                                      std::to_string(item.installedPatchVersion));
                    }
                }
                if (done) ++queued;
                else failed.push_back(name);
            }

            brls::sync([queued, failed]() {
                std::string text = brls::getStr("app/library/update_all_done", std::to_string(queued));
                if (!failed.empty()) {
                    text += "\n\n" + "app/library/update_all_failed"_i18n;
                    for (size_t i = 0; i < failed.size() && i < 6; ++i) text += "\n• " + failed[i];
                    if (failed.size() > 6) text += "\n…";
                }
                auto* done = new brls::Dialog(text);
                done->addButton("app/common/ok"_i18n, []() {});
                done->open();
            });
            g_updateAllRunning.store(false);
        }, "update-all");
        if (!started) g_updateAllRunning.store(false);
    });
    dialog->addButton("app/common/no"_i18n, []() {});
    dialog->open();
}

void LibraryView::showModWarningDialog(const LibraryItem& item) {
    std::string displayName = item.rawName.empty() ? cleanTitle(item.game.title) : item.rawName;
    std::string modStr = item.modDetails.empty() ? "RomFS" : item.modDetails;
    std::string msg = brls::getStr("app/library/mod_warn_dialog_msg", displayName, modStr);

    brls::Dialog* dialog = new brls::Dialog(msg);
    uint64_t tid = item.titleId;

    dialog->addButton("app/library/mod_warn_btn_proceed"_i18n, [this, item]() {
        openRelease(item);
    });

    dialog->addButton("app/library/mod_warn_btn_freeze"_i18n, [this, tid, displayName]() {
        toggleUpdateIgnored(tid, displayName);
    });

    dialog->addButton("app/common/cancel"_i18n, []() {});
    dialog->open();
}

void LibraryView::updateStatsAndSpace() {
    int updateCount = 0;
    int changedPorts = 0;
    int modsCount = 0;
    int ignoredCount = 0;
    int totalCount = 0;
    int notInstalledCount = 0;

    for (const auto& item : rawItems_) {
        if (item.status == GameUpdateStatus::NotInstalled) {
            notInstalledCount++;
            continue;
        }
        totalCount++;
        if (item.isPort && item.portUpdateStatus == catalog::PortUpdateStatus::ReleaseChanged) ++changedPorts;
        if (item.hasMods) modsCount++;
        if (item.updateIgnored) {
            ignoredCount++;
        } else if (item.status == GameUpdateStatus::UpdateAvailable) {
            updateCount++;
        }
    }

    if (statsHint) {
        std::string s = brls::getStr("app/library/stats", std::to_string(updateCount), std::to_string(totalCount));
        if (changedPorts > 0) {
            s += " • " + brls::getStr("app/ports/release_changes", std::to_string(changedPorts));
        }
        if (modsCount > 0) {
            s += " • " + brls::getStr("app/library/stats_mods", std::to_string(modsCount));
        }
        if (ignoredCount > 0) {
            s += " • " + brls::getStr("app/library/stats_ignored", std::to_string(ignoredCount));
        }
        if (notInstalledCount > 0) {
            s += " • " + brls::getStr("app/library/stats_not_installed", std::to_string(notInstalledCount));
        }
        statsHint->setText(s);
    }
    updateSpaceHint();
}

void LibraryView::updateSpaceHint() {
    if (!spaceHint && !consoleSdkHint) return;
    // Space queries (ncm under g_switch_service_mutex) and SDK lookup
    // (setsysInitialize + logLine) run in the worker pool, never on the UI thread.
    auto cancelToken = cancelToken_;
    brls::async([this, cancelToken]() {
        auto isCancelled = [&cancelToken]() {
            return (cancelToken && cancelToken->load()) || g_appExiting.load();
        };
        if (isCancelled()) return;
        int64_t sdFree = 0;
        int64_t nandFree = 0;
        bool sdOk = util::getStorageFreeSpace(1, sdFree);
        if (isCancelled()) return;
        bool nandOk = util::getStorageFreeSpace(0, nandFree);
        if (isCancelled()) return;
        auto cSdk = util::getConsoleSdkVersion();
        if (isCancelled()) return;
        brls::sync([this, cancelToken, sdOk, nandOk, sdFree, nandFree, cSdk]() {
            if ((cancelToken && cancelToken->load()) || g_appExiting.load()) return;
            if (spaceHint) {
                std::string sdStr = sdOk ? util::formatFileSize(static_cast<unsigned long long>(sdFree), 1) : "app/library/space_unknown"_i18n;
                std::string nandStr = nandOk ? util::formatFileSize(static_cast<unsigned long long>(nandFree), 1) : "app/library/space_unknown"_i18n;
                spaceHint->setText(brls::getStr("app/library/space", sdStr, nandStr));
                spaceHint->setTextColor(ThemeManager::instance().getAccentColor());
            }
            if (consoleSdkHint) {
                if (cSdk.valid) {
                    consoleSdkHint->setText(brls::getStr("app/library/console_sdk", cSdk.toString()));
                } else {
                    consoleSdkHint->setText("");
                }
            }
        });
    });
}

void LibraryView::scanForUpdates() {
    if (isScanning_) {
        util::logLine("library: scan already in progress");
        return;
    }
    isScanning_ = true;
    
    if (statsHint) {
        // Versions come from the catalog already in memory: no network wait
        statsHint->setText("app/library/scanning_games"_i18n);
    }
    
    auto cancelToken = cancelToken_;
    bool started = util::runInBackground([this, cancelToken]() {
        auto isCancelled = [&cancelToken]() {
            return (cancelToken && cancelToken->load()) || g_appExiting.load();
        };
        bool phase1Done = false;
        // An exception escaping a worker thread terminates the whole app:
        // report it on screen instead.
        try {
        const auto scanStart = std::chrono::steady_clock::now();
        if (isCancelled()) return;

        struct InstalledItem {
            uint64_t titleId;
            std::string name;
            std::string displayVersion;   // NACP display version, "" if unknown
            bool notInstalled = false;   // only a record: no base game or update anywhere
        };
        std::vector<InstalledItem> installedList;
        std::vector<uint64_t> baseTids;

#ifdef __SWITCH__
        // g_switch_service_mutex is taken per step below, never across the
        // whole scan: the installer and the dashboard need it too.

        // 1. Installed applications
        std::vector<uint64_t> recordTids;
        {
            std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
            if (R_SUCCEEDED(nsInitialize())) {
                s32 offset = 0;
                s32 entry_count = 0;
                do {
                    std::vector<NsApplicationRecord> batch(50);
                    if (R_FAILED(nsListApplicationRecord(batch.data(), 50, offset, &entry_count))) break;
                    for (s32 i = 0; i < entry_count; ++i) recordTids.push_back(batch[i].application_id);
                    offset += entry_count;
                } while (entry_count == 50);
                nsExit();
            }
        }
        if (isCancelled()) return;

        // 2. Installed content of every game: a few batch ncm calls
        std::unordered_map<uint64_t, std::string> contentSigs;
        std::unordered_map<uint64_t, uint32_t> installedPatchVersions;
        std::unordered_set<uint64_t> presentTids;
        bool contentScanned = collectInstalledContent(contentSigs, installedPatchVersions, presentTids);
        if (isCancelled()) return;

        // 3. Per-game data from the SD cache; only games whose installed
        //    content changed (or that are new) go through the slow queries.
        auto scanCache = loadScanCache();
        std::vector<uint64_t> dirty;
        for (uint64_t tid : recordTids) {
            auto cit = scanCache.find(tid);
            if (cit == scanCache.end() || cit->second.sig != contentSigs[tid] || cit->second.name.empty()) {
                dirty.push_back(tid);
            }
        }
        util::logLine("library: " + std::to_string(recordTids.size()) + " games, " +
                      std::to_string(dirty.size()) + " rescanned, the rest from cache");

        if (!dirty.empty()) {
            bool nsOk = false;
            {
                std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
                nsOk = R_SUCCEEDED(nsInitialize());
            }
            for (uint64_t tid : dirty) {
                if (!nsOk || isCancelled()) break;
                ScanCacheEntry& e = scanCache[tid];
                auto ctrl = std::make_unique<NsApplicationControlData>();
                size_t ctrl_size = 0;
                Result rc;
                {
                    std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
                    rc = nsGetApplicationControlData(NsApplicationControlSource_Storage, tid, ctrl.get(),
                                                     sizeof(NsApplicationControlData), &ctrl_size);
                }
                if (R_SUCCEEDED(rc) && ctrl_size >= sizeof(ctrl->nacp)) {
                    // SDK 20+ games keep the title table compressed
                    if (util::unpackNacpTitles(ctrl->nacp.lang, sizeof(ctrl->nacp.lang))) {
                        char tidHex[24];
                        std::snprintf(tidHex, sizeof(tidHex), "%016llX", (unsigned long long)tid);
                        util::logLine(std::string("library: unpacked compressed NACP titles of ") + tidHex);
                    }
                    e.displayVersion = util::sanitizeUtf8(ctrl->nacp.display_version, sizeof(ctrl->nacp.display_version));
                    // English name first (index 1 in the NACP language array),
                    // then the system language
                    e.name.clear();
                    const NacpLanguageEntry& en = ctrl->nacp.lang[1];
                    if (en.name[0] != '\0') e.name = util::nacpText(en.name, sizeof(en.name));
                    if (e.name.empty()) {
                        NacpLanguageEntry* lang = nullptr;
                        if (R_SUCCEEDED(nacpGetLanguageEntry(&ctrl->nacp, &lang)) && lang)
                            e.name = util::nacpText(lang->name, sizeof(lang->name));
                    }
                    saveInstalledIcon(tid, *ctrl, ctrl_size);   // the icon the home menu shows
                }
            }
            if (nsOk) {
                std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
                nsExit();
            }
            if (isCancelled()) return;

            std::unordered_map<uint64_t, uint32_t> unusedPatch;
            std::unordered_map<uint64_t, std::string> sdks;
            getInstalledTitleMetadata(dirty, unusedPatch, sdks, isCancelled);
            if (isCancelled()) return;
            std::unordered_map<uint64_t, GameComponentData> comps;
            getInstalledComponentsAndSizes(dirty, comps, isCancelled);
            if (isCancelled()) return;
            for (uint64_t tid : dirty) {
                ScanCacheEntry& e = scanCache[tid];
                e.sig = contentSigs[tid];
                e.sdk = sdks[tid];
                e.gcd = comps[tid];
            }
        }
        if (isCancelled()) return;

        // Forget uninstalled games, then persist
        {
            std::unordered_set<uint64_t> live(recordTids.begin(), recordTids.end());
            size_t before = scanCache.size();
            for (auto it = scanCache.begin(); it != scanCache.end();) {
                it = live.count(it->first) ? std::next(it) : scanCache.erase(it);
            }
            if (!dirty.empty() || scanCache.size() != before) saveScanCache(scanCache);
        }

        std::unordered_map<uint64_t, std::string> installedSdkVersions;
        std::unordered_map<uint64_t, GameComponentData> installedCompData;
        for (uint64_t tid : recordTids) {
            const ScanCacheEntry& e = scanCache[tid];
            installedList.push_back({tid, e.name, e.displayVersion,
                                     contentScanned && presentTids.count(tid) == 0});
            baseTids.push_back(tid);
            if (!e.sdk.empty()) installedSdkVersions[tid] = e.sdk;
            installedCompData[tid] = e.gcd;
        }
#else
        // Mock data for PC testing
        installedList.push_back({0x0100000000010000ULL, "Super Mario Odyssey", "1.0.0"});
        installedList.push_back({0x01007ef00011e000ULL, "The Legend of Zelda: Breath of the Wild", "1.0.0"});
        installedList.push_back({0x0100000000020000ULL, "Unmatched Dummy Game", "1.1.0"});
        installedList.push_back({0x0100000000030000ULL, "Game On Another SD Card", "1.2.3", true});
        // Games of a multi-game release (Coffee Talk / Episode 2 / Tokyo) and
        // a single-game release whose topic names another region's ID
        // (Rhythm Heaven Groove): found through the release's "titles".
        installedList.push_back({0x010066200E1E6000ULL, "Coffee Talk", "1.47"});
        installedList.push_back({0x01004670193D6000ULL, "Coffee Talk Episode 2: Hibiscus & Butterfly", "1.1"});
        installedList.push_back({0x0100D9F01D474000ULL, "Rhythm Paradise Groove", "1.0.0"});
        std::unordered_map<uint64_t, uint32_t> installedPatchVersions;
        std::unordered_map<uint64_t, std::string> installedSdkVersions;
        installedPatchVersions[0x010066200E1E6000ULL] = 524288;
        installedPatchVersions[0x01004670193D6000ULL] = 131072;
        installedSdkVersions[0x0100000000010000ULL] = "17.0.0";
        installedSdkVersions[0x01007ef00011e000ULL] = "18.1.0";
        installedSdkVersions[0x0100000000020000ULL] = "16.0.3";
        installedPatchVersions[0x0100000000010000ULL] = 131072;
        installedPatchVersions[0x01007ef00011e000ULL] = 655360;

        std::unordered_map<uint64_t, GameComponentData> installedCompData;
        {
            // Mario
            GameComponentData marioGcd;
            marioGcd.appSize = 5700000000ULL;
            marioGcd.patchSize = 350000000ULL;
            marioGcd.dlcSize = 520000000ULL;
            marioGcd.totalSize = marioGcd.appSize + marioGcd.patchSize + marioGcd.dlcSize;
            marioGcd.dlcCount = 2;
            marioGcd.components.push_back({InstalledComponent::Type::BaseGame, 0x0100000000010000ULL, 0, marioGcd.appSize, "app/library/comp_base_game"_i18n, 1, ""});
            marioGcd.components.push_back({InstalledComponent::Type::Patch, 0x0100000000010800ULL, 131072, marioGcd.patchSize, "Обновление v131072", 1, ""});
            marioGcd.components.push_back({InstalledComponent::Type::Dlc, 0x0100000000010001ULL, 0, 320000000ULL, "DLC #1", 1, ""});
            marioGcd.components.push_back({InstalledComponent::Type::Dlc, 0x0100000000010002ULL, 0, 200000000ULL, "DLC #2", 1, ""});
            installedCompData[0x0100000000010000ULL] = std::move(marioGcd);

            // Zelda
            GameComponentData zeldaGcd;
            zeldaGcd.appSize = 14400000000ULL;
            zeldaGcd.patchSize = 2500000000ULL;
            zeldaGcd.dlcSize = 2300000000ULL;
            zeldaGcd.totalSize = zeldaGcd.appSize + zeldaGcd.patchSize + zeldaGcd.dlcSize;
            zeldaGcd.dlcCount = 2;
            zeldaGcd.components.push_back({InstalledComponent::Type::BaseGame, 0x01007ef00011e000ULL, 0, zeldaGcd.appSize, "app/library/comp_base_game"_i18n, 1, ""});
            zeldaGcd.components.push_back({InstalledComponent::Type::Patch, 0x01007ef00011e800ULL, 655360, zeldaGcd.patchSize, "Обновление v655360", 1, ""});
            zeldaGcd.components.push_back({InstalledComponent::Type::Dlc, 0x01007ef00011e001ULL, 0, 800000000ULL, "DLC #1", 1, ""});
            zeldaGcd.components.push_back({InstalledComponent::Type::Dlc, 0x01007ef00011e002ULL, 0, 1500000000ULL, "DLC #2", 1, ""});
            installedCompData[0x01007ef00011e000ULL] = std::move(zeldaGcd);

            // Dummy
            GameComponentData dummyGcd;
            dummyGcd.appSize = 1200000000ULL;
            dummyGcd.totalSize = dummyGcd.appSize;
            dummyGcd.components.push_back({InstalledComponent::Type::BaseGame, 0x0100000000020000ULL, 0, dummyGcd.appSize, "app/library/comp_base_game"_i18n, 1, ""});
            installedCompData[0x0100000000020000ULL] = std::move(dummyGcd);
        }
#endif

        if (isCancelled()) return;

        // Releases by title ID come from the shared index (built once per
        // catalog snapshot); fallback name index is built lazily only if needed.
        auto relIndex = catalog::releaseIndex();
        const auto& catalog = relIndex->snapshot;
        std::shared_ptr<const CatalogNameIndex> nameIndex;
        auto ensureNameIndex = [&]() -> const CatalogNameIndex* {
            if (!nameIndex) {
                nameIndex = getCatalogNameIndex(catalog, isCancelled);
            }
            return nameIndex.get();
        };

        // Best release among several of the same game (see
        // catalog/release_picker.hpp): plain game over mods/ports, then the
        // newest version, then the most recently re-registered torrent.
        auto rankReleases = [](const std::vector<const Game*>& cands, const std::string& installedName,
                               uint64_t appId) -> std::vector<const Game*> {
            if (cands.size() <= 1) return cands;
            auto ranked = catalog::rankReleasePtrs(cands, installedName, appId);
            std::string log = "library: " + std::to_string(cands.size()) + " releases for '" + ranked.front()->title +
                              "', picked topic " + ranked.front()->topic_id + " v'" +
                              catalog::titleVersion(*ranked.front(), appId).version + "' (others:";
            for (size_t i = 1; i < ranked.size(); ++i) log += " " + ranked[i]->topic_id;
            util::logLine(log + ")");
            return ranked;
        };
        // Adds the item for the best release and remembers all of them.
        auto pushMatched = [&](std::vector<LibraryItem>& out, const std::vector<const Game*>& ranked,
                               LibraryItem&& item) {
            for (const Game* g : ranked) item.releases.push_back(*g);
            out.push_back(std::move(item));
        };

        auto makeItem = [](const Game& g, uint64_t baseTid, const std::string& rawName,
                           bool hasMods, bool updateIgnored, const std::string& modDetails,
                           const std::string& modPath,
                           const std::string& sdkVersion,
                           const GameComponentData& gcd,
                           uint32_t installedPatchVer, const std::string& installedVer) {
            LibraryItem item;
            item.game = g;
            item.installedDisplayVersion = installedVer;
            item.titleId = baseTid;
            item.rawName = rawName;
            item.hasMods = hasMods;
            item.updateIgnored = updateIgnored;
            item.modDetails = modDetails;
            item.modPath = modPath;
            item.sdkVersion = sdkVersion;

            item.totalSizeBytes = gcd.totalSize;
            item.appSizeBytes = gcd.appSize;
            item.patchSizeBytes = gcd.patchSize;
            item.dlcSizeBytes = gcd.dlcSize;
            item.dlcCount = gcd.dlcCount;
            item.hasPatch = (installedPatchVer > 0 || gcd.patchSize > 0);
            item.installedPatchVersion = installedPatchVer;
            item.components = gcd.components;

            if (item.hasMods) {
                // Phase 2 computes actual folder size asynchronously after the list is shown.
                item.modsSizeBytes = 0;
                InstalledComponent modComp;
                modComp.type = InstalledComponent::Type::Mods;
                modComp.titleId = baseTid;
                modComp.sizeBytes = 0;
                modComp.displayName = brls::getStr("app/library/comp_mods", item.modDetails.empty() ? "RomFS" : item.modDetails);
                modComp.extraInfo = item.modPath;
                item.components.push_back(modComp);
            }

            return item;
        };

        util::ModFolderIndex modIndex = util::scanModRoots();
        std::vector<std::pair<uint64_t, std::string>> pendingModSizes;
        std::vector<LibraryItem> displayItems;

        // Match installed items with the catalog: versions and update status come from it
        for (const auto& inst : installedList) {
            if (isCancelled()) return;

            uint64_t baseTid = inst.titleId;
            GameComponentData gcd;
            {
                auto gcit = installedCompData.find(baseTid);
                if (gcit != installedCompData.end()) gcd = gcit->second;
            }
            std::string sdkVersion;
            auto sit = installedSdkVersions.find(baseTid);
            if (sit != installedSdkVersions.end()) {
                sdkVersion = sit->second;
            }

            uint32_t currentPatch = 0;
            auto iv = installedPatchVersions.find(baseTid);
            if (iv != installedPatchVersions.end()) {
                currentPatch = iv->second;
            }

            auto modInfo = util::detectGameMods(baseTid, modIndex);
            if (modInfo.hasMods && !modInfo.modPath.empty()) {
                pendingModSizes.emplace_back(baseTid, modInfo.modPath);
            }
            bool isIgnored = catalog::IgnoredUpdatesManager::instance().isIgnored(baseTid);
            auto newItem = [&](const Game& g) {
                return makeItem(g, baseTid, inst.name, modInfo.hasMods, isIgnored, modInfo.summary, modInfo.modPath,
                                sdkVersion, gcd, currentPatch, inst.displayVersion);
            };
            const size_t before = displayItems.size();

            // Match by Title ID (indexed): the explicit title_id field from the
            // catalog JSON, or the [0100...] bracket in the title. Only these
            // releases decide the update status.
            bool foundInCatalog = false;
            {
                auto mit = relIndex->byApp.find(baseTid & ~0x1FFFULL);
                if (mit != relIndex->byApp.end() && !mit->second.empty()) {
                    auto ranked = rankReleases(mit->second, inst.name, baseTid & ~0x1FFFULL);
                    pushMatched(displayItems, ranked, newItem(*ranked.front()));
                    displayItems.back().matchedByTitleId = true;
                    foundInCatalog = true;
                }
            }

            // Fallback to name matching if Title ID match failed
            if (!foundInCatalog) {
                std::string instClean = cleanNameForMatching(inst.name);
                auto instTokens = tokenizeNameForMatching(inst.name);
                if (!instClean.empty()) {
                    const CatalogNameIndex* catIndex = ensureNameIndex();
                    if (isCancelled()) return;
                    if (catIndex) {
                        // 1. Exact clean name match: all releases with that name, best one wins
                        auto eit = catIndex->exactByCleanName.find(instClean);
                        if (eit != catIndex->exactByCleanName.end() && !eit->second.empty()) {
                            auto ranked = rankReleases(eit->second, inst.name, baseTid & ~0x1FFFULL);
                            pushMatched(displayItems, ranked, newItem(*ranked.front()));
                            foundInCatalog = true;
                        }
                        // 2. Try token-based matching (e.g. multi-packs like Shovel Knight: Treasure Trove)
                        if (!foundInCatalog && !instTokens.empty()) {
                            auto sigInst = significantTokens(instTokens);
                            for (const auto& entry : catIndex->byTokens) {
                                if (tokensMatchGamePrecomputed(instTokens, sigInst, entry.first)) {
                                    pushMatched(displayItems, {entry.second}, newItem(*entry.second));
                                    foundInCatalog = true;
                                    break;
                                }
                            }
                        }
                        // 3. Fallback to substring matching ONLY if strings are >= 4 characters
                        if (!foundInCatalog && instClean.length() >= 4) {
                            for (const auto& entry : catIndex->byCleanName) {
                                const std::string& catClean = entry.first;
                                if (catClean.length() >= 4 && (catClean.find(instClean) != std::string::npos || (catClean.length() >= 8 && instClean.find(catClean) != std::string::npos))) {
                                    pushMatched(displayItems, {entry.second}, newItem(*entry.second));
                                    foundInCatalog = true;
                                    break;
                                }
                            }
                        }
                    }
                }
            }

            // If not found in catalog, create a dummy item
            if (!foundInCatalog) {
                Game dummy;
                dummy.title = inst.name.empty() ? ("Unknown Game") : inst.name;
                dummy.cover = "";
                dummy.size = "";
                displayItems.push_back(newItem(dummy));
            }

            // Versions and status from the catalog, then the overrides
            for (size_t k = before; k < displayItems.size(); ++k) {
                LibraryItem& item = displayItems[k];
                applyCatalogVersion(item, !catalog->empty());
                if (isIgnored) item.status = GameUpdateStatus::UpdateIgnored;
                // Only a record is left (e.g. installed to another SD card):
                // the NACP version is from the missing install and there is
                // nothing to update.
                if (inst.notInstalled) {
                    item.status = GameUpdateStatus::NotInstalled;
                    item.currentVersion = "\u2014";
                }
            }
        }

        if (isCancelled()) return;

        // Ports installed by the auto-installer get their own section. Their
        // shortcuts (forwarder NSPs) are installed apps too: not listed twice.
        std::vector<installer::InstalledPort> pendingPorts = installer::InstalledPorts::instance().list();
        {
            std::unordered_set<uint64_t> forwarderTids;
            for (const auto& p : pendingPorts) {
                if (isCancelled()) return;
                LibraryItem it;
                it.isPort = true;
                it.portKey = p.key;
                it.portVariant = p.variant_title;
                it.portInstalledAt = p.installed_at;
                it.portForwarders = p.forwarder_tids;
                it.titleId = p.forwarder_tids.empty() ? 0 : p.forwarder_tids.front();
                const Game* g = nullptr;
                if (catalog && !p.topic_id.empty()) {
                    for (const auto& c : *catalog) {
                        if (c.topic_id == p.topic_id) { g = &c; break; }
                    }
                }
                if (g) {
                    it.game = *g;
                } else {
                    it.game.title = p.title;
                    it.game.topic_id = p.topic_id;
                }
                it.currentVersion = p.version.empty() ? "—" : p.version;
                it.latestVersion = g && !g->version.empty() ? g->version : "—";
                it.portUpdateStatus = catalog::compareInstallablePortRelease(p, g ? *g : Game{}, catalog && !catalog->empty());
                it.portMissingDownload = it.portUpdateStatus == catalog::PortUpdateStatus::NoDownload;
                switch (it.portUpdateStatus) {
                    case catalog::PortUpdateStatus::UpdateAvailable:
                        it.status = GameUpdateStatus::UpdateAvailable; break;
                    case catalog::PortUpdateStatus::UpToDate:
                    case catalog::PortUpdateStatus::Older:
                        it.status = GameUpdateStatus::UpToDate; break;
                    case catalog::PortUpdateStatus::CatalogUnavailable:
                        it.status = GameUpdateStatus::CatalogUnavailable; break;
                    case catalog::PortUpdateStatus::NotInCatalog:
                        it.status = GameUpdateStatus::NotInCatalog; break;
                    default:
                        it.status = GameUpdateStatus::VersionUnavailable; break;
                }
                it.totalSizeBytes = 0;
                it.portFiles = p.files.size();
                for (uint64_t tid : p.forwarder_tids) forwarderTids.insert(tid);
                displayItems.push_back(std::move(it));
            }
            displayItems.erase(std::remove_if(displayItems.begin(), displayItems.end(), [&](const LibraryItem& it) {
                return !it.isPort && forwarderTids.count(it.titleId) > 0;
            }), displayItems.end());
        }

        // Project the full installed homebrew registry (and exact-path detections).
        // No guessing from HOME shortcut versions or similarly named titles.
        auto& homebrewCatalog = homebrew::Catalog::instance();
        const bool cacheOk = !isCancelled() && homebrewCatalog.loadCached();
        if (!cacheOk && !isCancelled()) homebrewCatalog.rescanInstalled();
        const auto installedHomebrew = homebrewCatalog.installedSnapshot();
        const auto homebrewPackages = homebrewCatalog.snapshot();
        std::unordered_map<std::string, const homebrew::Package*> packagesByName;
        if (cacheOk) for (const auto& package : *homebrewPackages) {
            packagesByName.emplace(catalog::port_detail::lowerAscii(package.name), &package);
        }
        size_t homebrewCount = 0, homebrewUpdates = 0, homebrewUnknown = 0, homebrewNoDownload = 0;
        for (const auto& [key, local] : *installedHomebrew) {
            if (isCancelled()) return;
            if (!local.present) continue;
            const auto entry = packagesByName.find(key);
            const auto* package = entry == packagesByName.end() ? nullptr : entry->second;
            const auto state = homebrew::libraryStatus(package, local);
            LibraryItem row;
            row.game.title = package && !package->title.empty() ? package->title : key;
            row.rawName = row.game.title;
            if (package) row.game.cover = package->icon_url;
            row.homebrewPackage = key;
            row.currentVersion = local.version.empty() ? "—" : local.version;
            row.latestVersion = package && !package->version.empty() ? package->version : "—";
            switch (state) {
                case homebrew::LibraryStatus::Update: row.status = GameUpdateStatus::UpdateAvailable; ++homebrewUpdates; break;
                case homebrew::LibraryStatus::Current: row.status = GameUpdateStatus::UpToDate; break;
                case homebrew::LibraryStatus::CatalogOlder: row.status = GameUpdateStatus::UpToDate; row.portUpdateStatus = catalog::PortUpdateStatus::Older; break;
                case homebrew::LibraryStatus::CannotCompare: row.status = GameUpdateStatus::VersionUnavailable; ++homebrewUnknown; break;
                case homebrew::LibraryStatus::NoDownload:
                    row.status = cacheOk ? GameUpdateStatus::NotInCatalog : GameUpdateStatus::CatalogUnavailable;
                    ++homebrewNoDownload; break;
            }
            ++homebrewCount;
            displayItems.push_back(std::move(row));
        }
        util::logLine("library: homebrew=" + std::to_string(homebrewCount) +
                      " updates=" + std::to_string(homebrewUpdates) + " unknown=" + std::to_string(homebrewUnknown) +
                      " no_download=" + std::to_string(homebrewNoDownload));

        // Heuristic: identify manually installed forwarders / ports (Title ID starts with 0x05)
        for (auto& it : displayItems) {
            if (isCancelled()) return;
            if (!it.isPort && ((it.titleId >> 56) == 0x05)) {
                if (isUnverifiedLibraryUpdate(it.status) || it.game.title_id.empty()) {
                    it.isPort = true;
                    // A forwarder's NACP describes the launcher, not the port.
                    // Name-only catalog matches cannot establish a release baseline.
                    it.currentVersion = "—";
                    it.latestVersion = "—";
                    it.status = GameUpdateStatus::VersionUnavailable;
                    it.updateIgnored = false;
                    if (it.portVariant.empty()) {
                        it.portVariant = "Port / Homebrew";
                    }
                    if (it.game.title.empty()) {
                        it.game.title = it.rawName;
                    }
                    // Do not associate an unmanaged shortcut with a similarly named download.
                }
            }
        }

        if (isCancelled()) return;
        const auto phase1Ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - scanStart).count();
        util::logLine("library: scan ready in " + std::to_string(phase1Ms) + "ms (" +
                      std::to_string(displayItems.size()) + " items, deferred_mods=" +
                      std::to_string(pendingModSizes.size()) + ", deferred_ports=" +
                      std::to_string(pendingPorts.size()) + ")");

        // Phase 1: show the list on the UI thread immediately
        brls::sync([this, cancelToken, items = std::move(displayItems)]() mutable {
            if ((cancelToken && cancelToken->load()) || g_appExiting.load()) return;

            isScanning_ = false;
            if (!this->getContentView()) return;
            
            rawItems_ = std::move(items);
            // A dropdown or details activity still holds the list cell on
            // Borealis' focus stack. Leave that cell alive until we resume.
            const auto stack = brls::Application::getActivitiesStack();
            if (!stack.empty() && stack.back() == this) {
                rebuildSections();
            }
        });
        phase1Done = true;

        // Phase 2: enrich deferred mod and port sizes in the background
        if (!isCancelled() && (!pendingModSizes.empty() || !pendingPorts.empty())) {
            const auto phase2Start = std::chrono::steady_clock::now();
            std::unordered_map<uint64_t, uint64_t> modSizes;
            for (const auto& entry : pendingModSizes) {
                if (isCancelled()) return;
                uint64_t sz = util::dirSizeRecursive(entry.second, isCancelled);
                if (isCancelled()) return;
                modSizes[entry.first] = sz;
            }

            std::unordered_map<std::string, std::pair<uint64_t, size_t>> portSizes;
            for (const auto& port : pendingPorts) {
                if (isCancelled()) return;
                size_t existing = 0;
                uint64_t sz = installer::InstalledPorts::sizeOnDisk(port, &existing, isCancelled);
                if (isCancelled()) return;
                portSizes[port.key] = {sz, existing};
            }

            const auto phase2Ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - phase2Start).count();
            util::logLine("library: background sizes ready in " + std::to_string(phase2Ms) + "ms");

            brls::sync([this, cancelToken, modSizes = std::move(modSizes), portSizes = std::move(portSizes)]() {
                if ((cancelToken && cancelToken->load()) || g_appExiting.load()) return;
                if (!this->getContentView()) return;

                auto applySizeUpdates = [&](LibraryItem& item) {
                    if (item.isPort) {
                        auto pit = portSizes.find(item.portKey);
                        if (pit != portSizes.end()) {
                            item.totalSizeBytes = pit->second.first;
                            item.portFiles = pit->second.second;
                        }
                        return;
                    }
                    auto mit = modSizes.find(item.titleId);
                    if (mit != modSizes.end() && item.hasMods) {
                        uint64_t sz = mit->second;
                        if (item.modsSizeBytes != sz) {
                            if (item.totalSizeBytes >= item.modsSizeBytes) {
                                item.totalSizeBytes -= item.modsSizeBytes;
                            } else {
                                item.totalSizeBytes = item.appSizeBytes + item.patchSizeBytes + item.dlcSizeBytes;
                            }
                            item.modsSizeBytes = sz;
                            item.totalSizeBytes += sz;
                            for (auto& comp : item.components) {
                                if (comp.type == InstalledComponent::Type::Mods) {
                                    comp.sizeBytes = sz;
                                    break;
                                }
                            }
                        }
                    }
                };

                for (auto& item : rawItems_) applySizeUpdates(item);
                for (auto& sec : sections_) {
                    for (auto& item : sec.items) applySizeUpdates(item);
                }

                if (recycler && recycler->getContentBox()) {
                    for (brls::View* child : recycler->getContentBox()->getChildren()) {
                        LibraryRowCell* cell = dynamic_cast<LibraryRowCell*>(child);
                        if (!cell || !cell->titleId) continue;
                        brls::IndexPath ip = cell->getIndexPath();
                        if (ip.row >= 0 && ip.section < sections_.size() &&
                            static_cast<size_t>(ip.row) < sections_[ip.section].items.size()) {
                            cell->titleId->setText(formatLibrarySubtitle(sections_[ip.section].items[ip.row]));
                        }
                    }
                }
            });
        }
        } catch (const std::exception& ex) {
            util::logLine(std::string("library: scan failed: ") + ex.what());
            brls::sync([this, cancelToken, phase1Done]() {
                if ((cancelToken && cancelToken->load()) || g_appExiting.load()) return;
                isScanning_ = false;
                if (!phase1Done && statsHint) statsHint->setText("app/library/scan_failed"_i18n);
            });
        } catch (...) {
            util::logLine("library: scan failed: unknown exception");
            brls::sync([this, cancelToken, phase1Done]() {
                if ((cancelToken && cancelToken->load()) || g_appExiting.load()) return;
                isScanning_ = false;
                if (!phase1Done && statsHint) statsHint->setText("app/library/scan_failed"_i18n);
            });
        }
    }, "library-scan");
    if (!started) {
        isScanning_ = false;
        if (statsHint) statsHint->setText("app/library/scan_failed"_i18n);
    }
}

void LibraryView::showGameActionMenu(const LibraryItem& item, int currentSection, int currentRow) {
    std::string displayName = item.rawName.empty() ? cleanTitle(item.game.title) : item.rawName;
    
    brls::Dialog* dialog = new brls::Dialog(brls::getStr("app/library/action_menu_title") + "\n«" + displayName + "»");

    // 1. Manage Components
    dialog->addButton("app/library/action_manage_components"_i18n, [this, item, currentSection, currentRow]() {
        showComponentManager(item, currentSection, currentRow);
    });

    // 2. Delete completely
    dialog->addButton("app/library/action_uninstall_all"_i18n, [this, item, displayName, currentSection, currentRow]() {
        if (ui::DownloadManager::instance().getImpl().hasActiveTransfers()) {
            util::logLine("library: uninstall blocked while transfers are active");
            auto* busyDlg = new brls::Dialog("app/settings/storage_placeholder_busy"_i18n);
            busyDlg->addButton("app/common/ok"_i18n, []() {});
            busyDlg->open();
            return;
        }
        if (item.hasMods) {
            std::string modMsg = brls::getStr("app/library/uninstall_with_mods_prompt", displayName, item.modDetails.empty() ? "RomFS" : item.modDetails);
            brls::Dialog* modDialog = new brls::Dialog(modMsg);
            
            modDialog->addButton("app/library/uninstall_both_game_and_mods"_i18n, [this, item, displayName, currentSection, currentRow]() {
                uninstallGame(item.titleId, displayName, currentSection, currentRow, true);
            });

            modDialog->addButton("app/library/uninstall_game_only"_i18n, [this, item, displayName, currentSection, currentRow]() {
                uninstallGame(item.titleId, displayName, currentSection, currentRow, false);
            });

            modDialog->addButton("app/common/cancel"_i18n, []() {});
            modDialog->open();
        } else {
            std::string msg = brls::getStr("app/library/uninstall_confirm", displayName);
            brls::Dialog* confirmDialog = new brls::Dialog(msg);
            confirmDialog->addButton("app/common/yes"_i18n, [this, item, displayName, currentSection, currentRow]() {
                uninstallGame(item.titleId, displayName, currentSection, currentRow, false);
            });
            confirmDialog->addButton("app/common/no"_i18n, []() {});
            confirmDialog->open();
        }
    });

    dialog->addButton("app/common/cancel"_i18n, []() {});
    dialog->open();
}

void LibraryView::showPortActionMenu(const LibraryItem& item, int currentSection, int currentRow) {
    const std::string displayName = cleanTitle(item.game.title);
    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setWidth(720.0f);   // full brls::Dialog width, otherwise the box sits off-center
    box->setPadding(30, 36, 24, 36);
    auto* label = new brls::Label();
    label->setAutoAnimate(false);
    label->setSingleLine(false);
    label->setIsWrapping(true);
    label->setFontSize(20);
    label->setText(brls::getStr("app/ports/uninstall_confirm", displayName, std::to_string(item.portFiles)));
    box->addView(label);
    brls::Dialog* dialog = new brls::Dialog(box);
    dialog->setCancelable(true);
    dialog->addButton("app/ports/uninstall_btn"_i18n, [this, item, currentSection, currentRow]() {
        uninstallPort(item, currentSection, currentRow);
    });
    dialog->addButton("app/common/cancel"_i18n, []() {});
    dialog->open();
}

static bool blockIfTransfersActive() {
    if (ui::DownloadManager::instance().getImpl().hasActiveTransfers()) {
        util::logLine("library: uninstall blocked while transfers are active");
        auto* dlg = new brls::Dialog("app/settings/storage_placeholder_busy"_i18n);
        dlg->addButton("app/common/ok"_i18n, []() {});
        dlg->open();
        return true;
    }
    return false;
}

void LibraryView::uninstallPort(const LibraryItem& item, int currentSection, int currentRow) {
    if (blockIfTransfersActive()) return;
    auto cancelToken = cancelToken_;
    const std::string key = item.portKey;
    const std::string displayName = cleanTitle(item.game.title);
    ui::uninstallPortWithProgress(
        key, displayName,
        [this, key, displayName, currentSection, currentRow, cancelToken](bool ok, size_t removed, const std::string& err) {
            if ((cancelToken && cancelToken->load()) || g_appExiting.load()) return;
            if (!ok) {
                brls::Application::notify(err);
                return;
            }
            rawItems_.erase(std::remove_if(rawItems_.begin(), rawItems_.end(), [&](const LibraryItem& it) {
                return it.isPort && it.portKey == key;
            }), rawItems_.end());
            rebuildSections(currentSection, currentRow);
            brls::Application::notify(displayName + ": " + brls::getStr("app/ports/uninstall_done", std::to_string(removed)));
        });
}

void LibraryView::uninstallGame(uint64_t titleId, const std::string& displayName, int currentSection, int currentRow, bool deleteMods) {
    if (blockIfTransfersActive()) return;
    auto cancelToken = cancelToken_;
    // Read the view's data here, on the main thread: the worker below runs for
    // seconds and the list may be rescanned (or the view closed) meanwhile.
    std::string modPath;
    for (const auto& itm : rawItems_) {
        if (itm.titleId == titleId) {
            modPath = itm.modPath;
            break;
        }
    }
    brls::async([this, titleId, displayName, currentSection, currentRow, deleteMods, cancelToken, modPath]() {
        try {
            if ((cancelToken && cancelToken->load()) || g_appExiting.load()) return;

            bool ok = false;
#ifdef __SWITCH__
            {
                std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
                Result rc = nsInitialize();
                if (R_SUCCEEDED(rc)) {
                    rc = nsDeleteApplicationCompletely(titleId);
                    nsExit();
                    ok = R_SUCCEEDED(rc);
                    util::logLine("library: nsDeleteApplicationCompletely tid=" + std::to_string(titleId) + " rc=" + std::to_string(rc));
                } else {
                    util::logLine("library: nsInitialize failed rc=" + std::to_string(rc));
                }
            }
#else
            ok = true; // PC mock: allow uninstall
#endif
            if (ok && deleteMods) {
                deleteGameMods(titleId, modPath);
            }

            brls::sync([this, titleId, displayName, currentSection, currentRow, ok, cancelToken]() {
                if ((cancelToken && cancelToken->load()) || g_appExiting.load()) return;

                if (ok) {
                    try {
                        for (auto it = rawItems_.begin(); it != rawItems_.end(); ++it) {
                            if (it->titleId == titleId) {
                                rawItems_.erase(it);
                                break;
                            }
                        }
                        rebuildSections(currentSection, currentRow);
                    } catch (const std::exception& e) {
                        util::logLine(std::string("library: uninstall UI update exception: ") + e.what());
                    }
                    brls::Application::notify(brls::getStr("app/library/uninstall_success", displayName));
                } else {
                    brls::Dialog* errDialog = new brls::Dialog("app/library/uninstall_failed"_i18n);
                    errDialog->addButton("app/common/ok"_i18n, []() {});
                    errDialog->open();
                }
            });
        } catch (const std::exception& e) {
            util::logLine(std::string("library: uninstall async exception: ") + e.what());
        } catch (...) {
            util::logLine("library: uninstall async unknown exception");
        }
    });
}

void LibraryView::showComponentManager(const LibraryItem& item, int currentSection, int currentRow) {
    std::string displayName = item.rawName.empty() ? cleanTitle(item.game.title) : item.rawName;

    LibraryItem currentItem = item;
    for (const auto& itm : rawItems_) {
        if (itm.titleId == item.titleId) {
            currentItem = itm;
            break;
        }
    }

    auto* rootBox = new brls::Box();
    rootBox->setAxis(brls::Axis::COLUMN);
    rootBox->setWidth(680.0f);
    rootBox->setPadding(20.0f);

    auto* titleLabel = new brls::Label();
    titleLabel->setText(brls::getStr("app/library/comp_mgr_title", displayName));
    titleLabel->setFontSize(20.0f);
    titleLabel->setTextColor(ThemeManager::instance().getTextPrimaryColor());
    titleLabel->setMarginBottom(4.0f);
    rootBox->addView(titleLabel);

    auto* subtitleLabel = new brls::Label();
    std::string subText = brls::getStr("app/library/comp_total_size", util::formatFileSize(currentItem.totalSizeBytes, 1));
    if (currentItem.dlcCount > 0) {
        subText += " • DLC: " + std::to_string(currentItem.dlcCount);
    }
    if (currentItem.hasMods) {
        subText += " • " + "app/library/comp_mods_label"_i18n + ": " + (currentItem.modDetails.empty() ? "RomFS" : currentItem.modDetails);
    }
    subtitleLabel->setText(subText);
    subtitleLabel->setFontSize(14.0f);
    subtitleLabel->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    subtitleLabel->setMarginBottom(16.0f);
    rootBox->addView(subtitleLabel);

    auto* scroll = new brls::ScrollingFrame();
    scroll->setWidth(brls::View::AUTO);
    scroll->setHeight(360.0f);
    scroll->setFocusable(true);

    auto* compListBox = new brls::Box();
    compListBox->setAxis(brls::Axis::COLUMN);
    compListBox->setWidth(brls::View::AUTO);

    brls::Dialog* compDialog = new brls::Dialog(rootBox);

    auto refreshOrClose = [this, compDialog, currentItem, currentSection, currentRow]() {
        compDialog->close();
        for (const auto& itm : rawItems_) {
            if (itm.titleId == currentItem.titleId) {
                showComponentManager(itm, currentSection, currentRow);
                break;
            }
        }
    };

    if (currentItem.components.empty()) {
        auto* emptyLabel = new brls::Label();
        emptyLabel->setText("app/library/comp_none"_i18n);
        emptyLabel->setFontSize(15.0f);
        emptyLabel->setTextColor(ThemeManager::instance().getTextSecondaryColor());
        emptyLabel->setMarginTop(20.0f);
        compListBox->addView(emptyLabel);
    } else {
        for (size_t i = 0; i < currentItem.components.size(); ++i) {
            const auto& comp = currentItem.components[i];
            
            auto* rowBox = new brls::Box();
            rowBox->setAxis(brls::Axis::ROW);
            rowBox->setAlignItems(brls::AlignItems::CENTER);
            rowBox->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
            rowBox->setWidth(brls::View::AUTO);
            rowBox->setHeight(52.0f);
            rowBox->setPaddingLeft(12.0f);
            rowBox->setPaddingRight(12.0f);
            rowBox->setCornerRadius(6.0f);
            rowBox->setMarginBottom(8.0f);
            rowBox->setBackgroundColor(nvgRGBA(128, 128, 128, 25));

            auto* leftBox = new brls::Box();
            leftBox->setAxis(brls::Axis::ROW);
            leftBox->setAlignItems(brls::AlignItems::CENTER);
            leftBox->setGrow(1.0f);

            auto* badgeBox = new brls::Box();
            badgeBox->setPadding(2.0f, 6.0f, 2.0f, 6.0f);
            badgeBox->setCornerRadius(4.0f);
            badgeBox->setMarginRight(12.0f);

            auto* badgeText = new brls::Label();
            badgeText->setFontSize(13.0f);
            badgeText->setTextColor(nvgRGB(255, 255, 255));

            if (comp.type == InstalledComponent::Type::BaseGame) {
                badgeBox->setBackgroundColor(nvgRGB(75, 85, 99)); // Slate
                badgeText->setText("BASE");
            } else if (comp.type == InstalledComponent::Type::Patch) {
                badgeBox->setBackgroundColor(nvgRGB(2, 136, 209)); // Blue
                badgeText->setText("UPD");
            } else if (comp.type == InstalledComponent::Type::Dlc) {
                badgeBox->setBackgroundColor(nvgRGB(245, 124, 0)); // Orange
                badgeText->setText("DLC");
            } else if (comp.type == InstalledComponent::Type::Mods) {
                badgeBox->setBackgroundColor(nvgRGB(124, 77, 255)); // Purple
                badgeText->setText("MODS");
            }
            badgeBox->addView(badgeText);
            leftBox->addView(badgeBox);

            auto* nameLabel = new brls::Label();
            std::string nameStr = comp.displayName;
            if (comp.sizeBytes > 0) {
                nameStr += " • " + util::formatFileSize(comp.sizeBytes, 1);
            }
            nameLabel->setText(nameStr);
            nameLabel->setFontSize(14.0f);
            nameLabel->setTextColor(ThemeManager::instance().getTextPrimaryColor());
            leftBox->addView(nameLabel);

            rowBox->addView(leftBox);

            auto* delBtn = new brls::Button();
            delBtn->setText("app/library/comp_delete_btn"_i18n);
            delBtn->setFontSize(14.0f);
            delBtn->setWidth(120.0f);
            delBtn->setHeight(34.0f);
            delBtn->setTextColor(nvgRGB(255, 255, 255));
            delBtn->setBackgroundColor(nvgRGB(211, 47, 47));

            delBtn->registerClickAction([this, comp, currentItem, displayName, currentSection, currentRow, compDialog, refreshOrClose](brls::View* v) {
                if (blockIfTransfersActive()) return true;
                std::string confirmMsg;
                if (comp.type == InstalledComponent::Type::BaseGame) {
                    confirmMsg = "app/library/comp_confirm_delete_base"_i18n;
                } else {
                    confirmMsg = brls::getStr("app/library/comp_confirm_delete", comp.displayName);
                }

                brls::Dialog* confirmDlg = new brls::Dialog(confirmMsg);
                confirmDlg->addButton("app/common/yes"_i18n, [this, comp, currentItem, displayName, currentSection, currentRow, compDialog, refreshOrClose]() {
                    if (comp.type == InstalledComponent::Type::BaseGame) {
                        compDialog->close();
                        uninstallGame(currentItem.titleId, displayName, currentSection, currentRow, false);
                    } else if (comp.type == InstalledComponent::Type::Patch) {
                        bool ok = false;
#ifdef __SWITCH__
                        NcmContentMetaKey key = {};
                        key.id = comp.titleId;
                        key.version = comp.version;
                        key.type = NcmContentMetaType_Patch;
                        key.install_type = NcmContentInstallType_Full;
                        ok = deleteNcmComponent(comp.storageId, key);
#else
                        ok = true;
#endif
                        if (ok) {
                            for (auto& itm : rawItems_) {
                                if (itm.titleId == currentItem.titleId) {
                                    // The NACP version was the update's; the base
                                    // game's is read on the next scan.
                                    itm.installedDisplayVersion.clear();
                                    for (auto it = itm.components.begin(); it != itm.components.end(); ++it) {
                                        if (it->type == InstalledComponent::Type::Patch &&
                                            it->titleId == comp.titleId &&
                                            it->version == comp.version) {
                                            itm.components.erase(it);
                                            break;
                                        }
                                    }
                                    itm.hasPatch = false;
                                    itm.installedPatchVersion = 0;
                                    itm.patchSizeBytes = 0;
                                    for (const auto& c : itm.components) {
                                        if (c.type == InstalledComponent::Type::Patch) {
                                            itm.hasPatch = true;
                                            if (c.version > itm.installedPatchVersion) {
                                                itm.installedPatchVersion = c.version;
                                            }
                                            itm.patchSizeBytes += c.sizeBytes;
                                        }
                                    }
                                    if (itm.totalSizeBytes >= comp.sizeBytes) itm.totalSizeBytes -= comp.sizeBytes;
                                    else itm.totalSizeBytes = itm.appSizeBytes + itm.patchSizeBytes + itm.dlcSizeBytes + itm.modsSizeBytes;
                                    applyCatalogVersion(itm, !getCatalogSnapshot()->empty());
                                    break;
                                }
                            }
                            rebuildSections(currentSection, currentRow);
                            brls::Application::notify(brls::getStr("app/library/comp_delete_success", comp.displayName));
                            refreshOrClose();
                        } else {
                            brls::Application::notify(brls::getStr("app/library/comp_delete_failed", comp.displayName));
                        }
                    } else if (comp.type == InstalledComponent::Type::Dlc) {
                        bool ok = false;
#ifdef __SWITCH__
                        NcmContentMetaKey key = {};
                        key.id = comp.titleId;
                        key.version = comp.version;
                        key.type = NcmContentMetaType_AddOnContent;
                        key.install_type = NcmContentInstallType_Full;
                        ok = deleteNcmComponent(comp.storageId, key);
#else
                        ok = true;
#endif
                        if (ok) {
                            for (auto& itm : rawItems_) {
                                if (itm.titleId == currentItem.titleId) {
                                    if (itm.dlcCount > 0) itm.dlcCount--;
                                    if (itm.dlcSizeBytes >= comp.sizeBytes) itm.dlcSizeBytes -= comp.sizeBytes;
                                    else itm.dlcSizeBytes = 0;
                                    if (itm.totalSizeBytes >= comp.sizeBytes) itm.totalSizeBytes -= comp.sizeBytes;
                                    for (auto it = itm.components.begin(); it != itm.components.end(); ++it) {
                                        if (it->type == InstalledComponent::Type::Dlc && it->titleId == comp.titleId) {
                                            itm.components.erase(it);
                                            break;
                                        }
                                    }
                                    break;
                                }
                            }
                            rebuildSections(currentSection, currentRow);
                            brls::Application::notify(brls::getStr("app/library/comp_delete_success", comp.displayName));
                            refreshOrClose();
                        } else {
                            brls::Application::notify(brls::getStr("app/library/comp_delete_failed", comp.displayName));
                        }
                    } else if (comp.type == InstalledComponent::Type::Mods) {
                        deleteGameMods(currentItem.titleId, comp.extraInfo);
                        for (auto& itm : rawItems_) {
                            if (itm.titleId == currentItem.titleId) {
                                itm.hasMods = false;
                                itm.modDetails = "";
                                if (itm.totalSizeBytes >= itm.modsSizeBytes) itm.totalSizeBytes -= itm.modsSizeBytes;
                                itm.modsSizeBytes = 0;
                                for (auto it = itm.components.begin(); it != itm.components.end(); ++it) {
                                    if (it->type == InstalledComponent::Type::Mods) {
                                        itm.components.erase(it);
                                        break;
                                    }
                                }
                                break;
                            }
                        }
                        rebuildSections(currentSection, currentRow);
                        brls::Application::notify(brls::getStr("app/library/comp_delete_mods_success", displayName));
                        refreshOrClose();
                    }
                });
                confirmDlg->addButton("app/common/no"_i18n, []() {});
                confirmDlg->open();
                return true;
            });

            rowBox->addView(delBtn);
            compListBox->addView(rowBox);
        }
    }

    scroll->setContentView(compListBox);
    rootBox->addView(scroll);

    if (currentItem.dlcCount > 1) {
        compDialog->addButton("app/library/comp_delete_all_dlc"_i18n, [this, currentItem, displayName, currentSection, currentRow, compDialog, refreshOrClose]() {
            if (blockIfTransfersActive()) return;
            std::string confirmMsg = brls::getStr("app/library/comp_delete_all_dlc_confirm", std::to_string(currentItem.dlcCount), displayName);
            brls::Dialog* confirmDlg = new brls::Dialog(confirmMsg);
            confirmDlg->addButton("app/common/yes"_i18n, [this, currentItem, displayName, currentSection, currentRow, compDialog, refreshOrClose]() {
#ifdef __SWITCH__
                for (const auto& comp : currentItem.components) {
                    if (comp.type == InstalledComponent::Type::Dlc) {
                        NcmContentMetaKey key = {};
                        key.id = comp.titleId;
                        key.version = comp.version;
                        key.type = NcmContentMetaType_AddOnContent;
                        key.install_type = NcmContentInstallType_Full;
                        deleteNcmComponent(comp.storageId, key);
                    }
                }
#endif
                for (auto& itm : rawItems_) {
                    if (itm.titleId == currentItem.titleId) {
                        if (itm.totalSizeBytes >= itm.dlcSizeBytes) itm.totalSizeBytes -= itm.dlcSizeBytes;
                        itm.dlcSizeBytes = 0;
                        itm.dlcCount = 0;
                        auto it = itm.components.begin();
                        while (it != itm.components.end()) {
                            if (it->type == InstalledComponent::Type::Dlc) {
                                it = itm.components.erase(it);
                            } else {
                                ++it;
                            }
                        }
                        break;
                    }
                }
                rebuildSections(currentSection, currentRow);
                brls::Application::notify(brls::getStr("app/library/comp_delete_all_dlc_success", displayName));
                refreshOrClose();
            });
            confirmDlg->addButton("app/common/no"_i18n, []() {});
            confirmDlg->open();
        });
    }

    compDialog->addButton("app/common/cancel"_i18n, []() {});
    compDialog->open();
}

int LibraryView::LibraryDataSource::numberOfSections(brls::RecyclerFrame* recycler) {
    return parent_->sections_.size();
}

int LibraryView::LibraryDataSource::numberOfRows(brls::RecyclerFrame* recycler, int section) {
    if (section >= 0 && section < static_cast<int>(parent_->sections_.size())) {
        return parent_->sections_[section].items.size();
    }
    return 0;
}

float LibraryView::LibraryDataSource::heightForHeader(brls::RecyclerFrame* recycler, int section) {
    if (section >= 0 && section < static_cast<int>(parent_->sections_.size())) {
        return parent_->sections_[section].title.empty() ? 0.0f : 42.0f;
    }
    return 0.0f;
}

std::string LibraryView::LibraryDataSource::titleForHeader(brls::RecyclerFrame* recycler, int section) {
    if (section >= 0 && section < static_cast<int>(parent_->sections_.size())) {
        return parent_->sections_[section].title;
    }
    return "";
}

brls::RecyclerCell* LibraryView::LibraryDataSource::cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) {
    LibraryRowCell* cell = dynamic_cast<LibraryRowCell*>(recycler->dequeueReusableCell("Row"));
    if (index.section >= parent_->sections_.size() || index.row < 0 ||
        static_cast<size_t>(index.row) >= parent_->sections_[index.section].items.size()) {
        return cell;
    }

    if (cell->imageToken) *(cell->imageToken) = false;
    cell->imageToken = std::make_shared<bool>(true);

    const auto& item = parent_->sections_[index.section].items[index.row];

    if (!cell->title || !cell->titleId || !cell->currentVersion || !cell->latestVersion || !cell->statusBadge || !cell->statusBox || !cell->cover) {
        brls::Logger::error("LibraryDataSource: one or more cell child views are NULL!");
        return cell;
    }

    try {
        std::string displayName = item.rawName.empty() ? cleanTitle(item.game.title) : item.rawName;
        cell->title->setText(displayName);

        if (!item.homebrewPackage.empty()) {
            if (cell->patchBadgeBox) cell->patchBadgeBox->setVisibility(brls::Visibility::GONE);
            if (cell->dlcBadgeBox) cell->dlcBadgeBox->setVisibility(brls::Visibility::GONE);
            if (cell->modBadgeBox) cell->modBadgeBox->setVisibility(brls::Visibility::GONE);
            std::string subtitle = "app/homebrew/title"_i18n;
            // The install scan already identified this package. Show comparison
            // limits as a separate note, not as the primary installation badge.
            if (item.status == GameUpdateStatus::VersionUnavailable)
                subtitle += " · " + "app/library/badge_version_unavailable"_i18n;
            else if (item.status == GameUpdateStatus::CatalogUnavailable)
                subtitle += " · " + "app/library/badge_catalog_unavailable"_i18n;
            else if (item.status == GameUpdateStatus::NotInCatalog)
                subtitle += " · " + "app/library/badge_no_update_download"_i18n;
            else if (item.portUpdateStatus == catalog::PortUpdateStatus::Older)
                subtitle += " · " + "app/ports/catalog_older_badge"_i18n;
            cell->titleId->setText(subtitle);
            cell->currentVersion->setText(item.currentVersion);
            cell->latestVersion->setText(item.latestVersion);
            const bool update = item.status == GameUpdateStatus::UpdateAvailable;
            const bool current = item.status == GameUpdateStatus::UpToDate &&
                                 item.portUpdateStatus != catalog::PortUpdateStatus::Older;
            std::string badge;
            if (update) badge = "app/homebrew/badge_update"_i18n;
            else if (current) badge = "app/library/badge_uptodate"_i18n;
            else badge = "app/homebrew/badge_installed"_i18n;
            cell->statusBadge->setText(badge);
            cell->statusBadge->setTextColor(nvgRGB(255, 255, 255));
            cell->statusBox->setBackgroundColor(update ? nvgRGB(255, 87, 34) : nvgRGB(30, 140, 80));
            if (item.game.cover.empty()) cell->cover->setImageFromRes("img/demo_icon.jpg");
            else setImageFromHTTPS(cell->cover, item.game.cover, cell->imageToken, "romfs:/img/demo_icon.jpg", false, "");
            cell->registerClickAction([key = item.homebrewPackage, parent = parent_, token = parent_->cancelToken_, index](brls::View*) {
                homebrew::Package current;
                auto& cat = homebrew::Catalog::instance();
                if (cat.find(key, current) && cat.installed(key).present) {
                    brls::Application::pushActivity(new HomebrewDetailView(std::move(current), true, [parent, token, index]() {
                        if (!token || token->load()) return;
                        const auto& stack = brls::Application::getActivitiesStack();
                        if (!stack.empty() && stack.back() == parent && parent->getContentView())
                            parent->rebuildSections(index.section, index.row);
                    }));
                } else {
                    brls::Application::notify("app/library/badge_no_update_download"_i18n);
                }
                return true;
            });
            cell->registerAction("", brls::ControllerButton::BUTTON_X, [](brls::View*) { return false; }, true);
            cell->registerAction("", brls::ControllerButton::BUTTON_Y, [](brls::View*) { return false; }, true);
            return cell;
        }

        if (item.isPort) {
            // Homebrew port: files on the SD card plus its shortcuts.
            cell->titleId->setText(formatLibrarySubtitle(item));
            if (cell->patchBadgeBox) cell->patchBadgeBox->setVisibility(brls::Visibility::GONE);
            if (cell->dlcBadgeBox) cell->dlcBadgeBox->setVisibility(brls::Visibility::GONE);
            if (cell->modBadgeBox) cell->modBadgeBox->setVisibility(brls::Visibility::GONE);
            cell->currentVersion->setText(item.currentVersion);
            cell->latestVersion->setText(item.latestVersion);
            cell->statusBadge->setText(item.portMissingDownload ? "app/library/badge_no_update_download"_i18n :
                                      item.portKey.empty() ? "app/ports/untracked_badge"_i18n
                                                               : portUpdateStatusText(item.portUpdateStatus));
            cell->statusBadge->setTextColor(nvgRGB(255, 255, 255));
            switch (item.portUpdateStatus) {
                case catalog::PortUpdateStatus::UpdateAvailable:
                    cell->statusBox->setBackgroundColor(nvgRGB(255, 87, 34)); break;
                case catalog::PortUpdateStatus::ReleaseChanged:
                    cell->statusBox->setBackgroundColor(nvgRGB(230, 128, 0)); break;
                case catalog::PortUpdateStatus::UpToDate:
                    cell->statusBox->setBackgroundColor(nvgRGB(76, 175, 80)); break;
                default:
                    cell->statusBox->setBackgroundColor(nvgRGB(120, 120, 120)); break;
            }

            // Without a cached system icon: the catalog cover, else the stock icon
            auto setRemoteCover = [cover = static_cast<brls::Image*>(cell->cover), token = cell->imageToken, gameCover = item.game.cover]() {
                if (!gameCover.empty()) {
                    setImageFromHTTPS(cover, gameCover, token, "romfs:/img/demo_icon.jpg", false, "");
                } else {
                    cover->setImageFromRes("img/demo_icon.jpg");
                }
            };
#ifdef __SWITCH__
            if (item.titleId != 0) {
                char iconPath[128];
                std::snprintf(iconPath, sizeof(iconPath), TSNX_CACHE_ICONS "/%016llX.jpg", (unsigned long long)item.titleId);
                setImageFromLocalFileAsync(cell->cover, iconPath, cell->imageToken, "romfs:/img/demo_icon.jpg", setRemoteCover);
            } else {
                setRemoteCover();
            }
#else
            setRemoteCover();
#endif

            const int currentSection = static_cast<int>(index.section);
            const int currentRow = index.row;
            cell->registerClickAction([item](brls::View*) {
                if (!item.portKey.empty() && (item.portMissingDownload || !item.game.magnet.empty()))
                    brls::Application::pushActivity(new GameDetailView(item.game));
                return true;
            });
            if (!item.portKey.empty() && !item.game.magnet.empty() && portUpdateNeedsReview(item.portUpdateStatus)) {
                cell->registerAction("app/ports/review_update_btn"_i18n, brls::ControllerButton::BUTTON_X,
                    [item](brls::View*) {
                        brls::Application::pushActivity(new GameDetailView(item.game));
                        return true;
                    });
            } else {
                cell->registerAction("", brls::ControllerButton::BUTTON_X, [](brls::View*) { return false; }, true);
            }
            cell->registerAction("app/ports/uninstall_btn"_i18n, brls::ControllerButton::BUTTON_Y,
                [parent = parent_, item, currentSection, currentRow](brls::View*) {
                    parent->showPortActionMenu(item, currentSection, currentRow);
                    return true;
                });
            return cell;
        }

        char tidBufLower[32];
        sprintf(tidBufLower, "%016llx", (unsigned long long)item.titleId);
        std::string tidStrLower(tidBufLower);

        cell->titleId->setText(formatLibrarySubtitle(item));

        // Patch badge
        if (cell->patchBadgeBox && cell->patchBadge) {
            if (item.hasPatch) {
                cell->patchBadgeBox->setVisibility(brls::Visibility::VISIBLE);
                cell->patchBadge->setText("app/library/badge_patch"_i18n);
            } else {
                cell->patchBadgeBox->setVisibility(brls::Visibility::GONE);
            }
        }

        // DLC badge
        if (cell->dlcBadgeBox && cell->dlcBadge) {
            if (item.dlcCount > 0) {
                cell->dlcBadgeBox->setVisibility(brls::Visibility::VISIBLE);
                if (item.dlcCount > 1) {
                    cell->dlcBadge->setText(brls::getStr("app/library/badge_dlc_count", std::to_string(item.dlcCount)));
                } else {
                    cell->dlcBadge->setText("app/library/badge_dlc"_i18n);
                }
            } else {
                cell->dlcBadgeBox->setVisibility(brls::Visibility::GONE);
            }
        }

        // Mod badge
        if (cell->modBadgeBox && cell->modBadge) {
            if (item.hasMods) {
                cell->modBadgeBox->setVisibility(brls::Visibility::VISIBLE);
                cell->modBadge->setText(item.modDetails.empty() ? "app/library/badge_mods"_i18n : item.modDetails);
            } else {
                cell->modBadgeBox->setVisibility(brls::Visibility::GONE);
            }
        }

        cell->currentVersion->setText(item.currentVersion);
        cell->latestVersion->setText(item.latestVersion);

        // Configure status badge dynamically
        if (item.status == GameUpdateStatus::NotInstalled) {
            cell->statusBadge->setText("app/library/badge_not_installed"_i18n);
            cell->statusBadge->setTextColor(nvgRGB(220, 220, 220));
            cell->statusBox->setBackgroundColor(nvgRGB(75, 85, 99)); // Slate, like ignored
        } else if (item.updateIgnored) {
            cell->statusBadge->setText("app/library/badge_ignored"_i18n);
            cell->statusBadge->setTextColor(nvgRGB(220, 220, 220));
            cell->statusBox->setBackgroundColor(nvgRGB(75, 85, 99)); // Slate
        } else if (item.status == GameUpdateStatus::UpdateAvailable) {
            if (item.hasMods) {
                cell->statusBadge->setText("app/library/badge_update_mod_warn"_i18n);
                cell->statusBadge->setTextColor(nvgRGB(255, 255, 255));
                cell->statusBox->setBackgroundColor(nvgRGB(230, 81, 0)); // Dark warning orange
            } else {
                cell->statusBadge->setText("app/library/badge_update"_i18n);
                cell->statusBadge->setTextColor(nvgRGB(255, 255, 255));
                cell->statusBox->setBackgroundColor(nvgRGB(255, 87, 34)); // Orange/red
            }
        } else if (item.status == GameUpdateStatus::UpToDate) {
            cell->statusBadge->setText("app/library/badge_uptodate"_i18n);
            cell->statusBadge->setTextColor(nvgRGB(255, 255, 255));
            cell->statusBox->setBackgroundColor(nvgRGB(76, 175, 80)); // Green
        } else {
            switch (item.status) {
                case GameUpdateStatus::CatalogUnavailable:
                    cell->statusBadge->setText("app/library/badge_catalog_unavailable"_i18n); break;
                case GameUpdateStatus::NotInCatalog:
                    cell->statusBadge->setText("app/library/badge_not_in_catalog"_i18n); break;
                case GameUpdateStatus::NameMatchOnly:
                    cell->statusBadge->setText("app/library/badge_name_match_only"_i18n); break;
                case GameUpdateStatus::VersionUnavailable:
                    cell->statusBadge->setText("app/library/badge_version_unavailable"_i18n); break;
                default:
                    cell->statusBadge->setText("app/library/badge_unknown"_i18n); break;
            }
            cell->statusBadge->setTextColor(nvgRGB(255, 255, 255));
            cell->statusBox->setBackgroundColor(nvgRGB(120, 120, 120)); // Gray: no version data
        }

        // Prefer the system icon cached from the installed game's NACP
        {
            std::string coverUrl = item.game.cover;
            std::string fallbackUrl = "https://tinfoil.io/resources/images/icon/" + tidStrLower + ".png";
            if (coverUrl.empty()) {
                coverUrl = "https://tinfoil.io/resources/images/icon/" + tidStrLower + ".png";
                fallbackUrl = "https://tinfoil.media/resources/images/icon/" + tidStrLower + ".png";
            }
            auto setRemoteCover = [cover = static_cast<brls::Image*>(cell->cover), token = cell->imageToken, coverUrl, fallbackUrl]() {
                setImageFromHTTPS(cover, coverUrl, token, "romfs:/img/demo_icon.jpg", false, fallbackUrl);
            };
#ifdef __SWITCH__
            char iconPath[128];
            std::snprintf(iconPath, sizeof(iconPath), TSNX_CACHE_ICONS "/%016llX.jpg", (unsigned long long)item.titleId);
            setImageFromLocalFileAsync(cell->cover, iconPath, cell->imageToken, "romfs:/img/demo_icon.jpg", setRemoteCover);
#else
            setRemoteCover();
#endif
        }

        uint64_t tid = item.titleId;

        // Click action (A button)
        if (item.hasMods && !item.updateIgnored && item.status == GameUpdateStatus::UpdateAvailable) {
            cell->registerClickAction([parent = parent_, item](brls::View* view) {
                parent->showModWarningDialog(item);
                return true;
            });
        } else {
            cell->registerClickAction([parent = parent_, item](brls::View* view) {
                parent->openRelease(item);
                return true;
            });
        }

        // Toggle update ignore action (X button)
        int currentSection = static_cast<int>(index.section);
        int currentRow = index.row;
        if (item.updateIgnored) {
            cell->registerAction("app/library/action_enable_update"_i18n, brls::ControllerButton::BUTTON_X,
                [parent = parent_, tid, displayName, currentSection, currentRow](brls::View* view) {
                    parent->toggleUpdateIgnored(tid, displayName, currentSection, currentRow);
                    return true;
                });
        } else {
            cell->registerAction("app/library/action_disable_update"_i18n, brls::ControllerButton::BUTTON_X,
                [parent = parent_, tid, displayName, currentSection, currentRow](brls::View* view) {
                    parent->toggleUpdateIgnored(tid, displayName, currentSection, currentRow);
                    return true;
                });
        }

        // Action menu (Y button)
        cell->registerAction("app/library/uninstall"_i18n, brls::ControllerButton::BUTTON_Y,
            [parent = parent_, item, currentSection, currentRow](brls::View* view) {
                parent->showGameActionMenu(item, currentSection, currentRow);
                return true;
            });

    } catch (const std::exception& e) {
        brls::Logger::error("LibraryDataSource: EXCEPTION in card setup [{}, {}]: {}", index.section, index.row, e.what());
    } catch (...) {
        brls::Logger::error("LibraryDataSource: UNKNOWN EXCEPTION in card setup [{}, {}]", index.section, index.row);
    }
    
    return cell;
}

} // namespace ui
