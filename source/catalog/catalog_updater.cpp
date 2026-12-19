#include "../utils/atomic_file.h"
#include "catalog_updater.h"
#include "catalog_fallback.hpp"
#include "catalog_manager.h"
#include "collections_manager.h"
#include "game_stats_manager.h"
#include "config/config.h"
#include "utils/log.h"
#include "utils/app_paths.h"
#include "net/http_client.h"
#include "installer/PortInstallPlanner.hpp"
#include "homebrew_catalog.hpp"
#include "modcd_index.hpp"
#include "ui/CatalogProgressNotification.hpp"
#include "ui/CatalogView.hpp"
#include "ui/FavoritesManager.hpp"
#include <borealis.hpp>
#include <unordered_set>
#include <unordered_map>
#include <filesystem>
#include <chrono>

namespace catalog {

CatalogUpdater& CatalogUpdater::instance() {
    static CatalogUpdater inst;
    return inst;
}

static bool isCatalogUpdateAborted() {
    return g_appExiting.load() || g_catalogUpdateCancel.load() || g_appUpdateRunning.load();
}

static void updateNewReleasesCollectionInBackground() {
    if (isCatalogUpdateAborted()) return;
    std::string cachePath = std::string(TSNX_CACHE_COLLECTIONS) + "/new_release.json";
    std::string url = std::string(kCollectionsBaseUrl) + "new_release.json";

    struct stat st;
    if (stat(cachePath.c_str(), &st) == 0) {
        std::time_t now = std::time(nullptr);
        if (now > 0 && (now - st.st_mtime) < (4 * 3600)) {
            util::logLine("catalog_updater: new_release.json cache is already fresh");
            return;
        }
    }

    auto urls = catalog::getFallbackUrls(url);
    for (const auto& u : urls) {
        if (isCatalogUpdateAborted()) break;
        util::logLine("catalog_updater: updating new_release.json from " + u);
        net::HttpClient http;
        http.setTimeout(20);
        http.setCancelFlag(&g_catalogUpdateCancel);
        auto res = http.httpGet(u);
        if (res.status_code == 200 && !res.body.empty()) {
            catalog::recordMirrorSuccess(u);
            writeTextFile(cachePath, res.body);
            util::logLine("catalog_updater: successfully updated new_release.json (" + std::to_string(res.body.size()) + " bytes)");
            break;
        } else {
            util::logLine("catalog_updater: failed to update new_release.json from " + u + ", status=" + std::to_string(res.status_code));
        }
    }
}

// Install recipes for homebrew ports (port_recipes.json next to the collections),
// at most every 12 hours. Only a file that parses replaces the saved one.
static void updatePortRecipesInBackground() {
    if (isCatalogUpdateAborted()) return;
    const std::string path = installer::onlinePortRecipesPath();
    const std::string failStampPath = path + ".fail_stamp";
    const std::string url = std::string(kCollectionsBaseUrl) + "port_recipes.json";

    struct stat st;
    const std::time_t now = std::time(nullptr);
    if (stat(path.c_str(), &st) == 0) {
        if (now > 0 && (now - st.st_mtime) < (12 * 3600)) return;
    }
    if (stat(failStampPath.c_str(), &st) == 0) {
        if (now > 0 && (now - st.st_mtime) < (12 * 3600)) return;
    }

    bool updated = false;
    auto urls = catalog::getFallbackUrls(url);
    for (const auto& u : urls) {
        if (isCatalogUpdateAborted()) break;
        net::HttpClient http;
        http.setTimeout(20);
        http.setCancelFlag(&g_catalogUpdateCancel);
        auto res = http.httpGet(u);
        if (res.status_code != 200 || res.body.empty()) {
            util::logLine("catalog_updater: port_recipes.json not updated from " + u + ", status=" + std::to_string(res.status_code));
            continue;
        }
        std::vector<installer::PortRecipe> recipes;
        std::string err;
        if (!installer::parsePortRecipes(res.body, recipes, err)) {
            util::logLine("catalog_updater: port_recipes.json from " + u + " rejected: " + err);
            continue;
        }
        writeTextFile(path, res.body);
        std::error_code ec;
        std::filesystem::remove(failStampPath, ec);
        installer::PortRecipeStore::instance().reload();
        util::logLine("catalog_updater: port_recipes.json updated from " + u + ", " + std::to_string(recipes.size()) + " recipes");
        updated = true;
        break;
    }
    if (!updated && !isCatalogUpdateAborted()) {
        writeTextFile(failStampPath, std::to_string(static_cast<long long>(now)));
    }
}

// Homebrew store data: read the cache, then download changes at most every
// 6 hours. Runs on every start, apart from the game catalog schedule.
static void refreshHomebrewInBackground() {
    brls::async([] {
        try {
            auto& hb = homebrew::Catalog::instance();
            if (!hb.loaded()) hb.loadCached();
            if (isCatalogUpdateAborted()) return;
            const homebrew::RefreshResult r = hb.refresh(false);
            if (r.attempted) {
                const auto pkgs = hb.snapshot();
                util::logLine("homebrew: refresh " + std::string(r.ok ? "ok" : "failed") + " (repo.json " +
                              std::to_string(r.fortheusers_status) + ", homebrew.json " +
                              std::to_string(r.index_status) + "), " + std::to_string(pkgs->size()) +
                              " packages, updates " + std::to_string(hb.updatesAvailable()) +
                              (r.error.empty() ? "" : ", " + r.error));
            }
        } catch (const std::exception& e) {
            util::logLine(std::string("homebrew: refresh exception: ") + e.what());
        }

        try {
            auto& modIndex = modcd::Index::instance();
            if (!modIndex.loaded()) modIndex.loadCached();
            if (isCatalogUpdateAborted()) return;
            const bool ok = modIndex.refresh(false);
            util::logLine("modcd: refresh " + std::string(ok ? "ok" : "failed") + ", " +
                          std::to_string(modIndex.size()) + " titles with mods");
        } catch (const std::exception& e) {
            util::logLine(std::string("modcd: refresh exception: ") + e.what());
        }
    });
}

bool CatalogUpdater::isUpdateRunning() const {
    return g_catalogUpdateRunning.load();
}

void CatalogUpdater::checkAndRunScheduledUpdate() {
    if (g_appExiting.load() || g_appUpdateRunning.load() || g_appUpdatePendingRestart.load()) {
        util::logLine("catalog_updater: skipping scheduled update (app update in progress or pending restart)");
        return;
    }

    refreshHomebrewInBackground();

    auto initialCatalog = getCatalogSnapshot();
    bool was_empty = !initialCatalog || initialCatalog->empty();
    auto& cfg = config::ConfigManager::instance();

    const std::string appVersion = config::ConfigManager::APP_VERSION;
    const bool versionChanged = cfg.getCatalogAppVersion() != appVersion;
    // Remember the version once a full download succeeds, so an app update
    // triggers exactly one full catalog refresh.
    auto rememberVersion = [appVersion](const CatalogUpdateResult& r) {
        if (r.success) config::ConfigManager::instance().setCatalogAppVersion(appVersion);
    };

    if (was_empty) {
        util::logLine("catalog_updater: catalog is empty, running initial full update");
        startUpdate(CatalogUpdateMode::ForceFull, rememberVersion, true);
    } else if (versionChanged) {
        util::logLine("catalog_updater: app version changed (" + cfg.getCatalogAppVersion() + " -> " +
                      appVersion + "), re-downloading full catalog");
        // Drop the ETag so the server sends the whole catalog instead of 304.
        std::error_code ec;
        std::filesystem::remove(getCatalogEtagPath(), ec);
        startUpdate(CatalogUpdateMode::ForceFull, rememberVersion, true);
    } else if (cfg.shouldUpdateCatalogFull()) {
        util::logLine("catalog_updater: scheduled 48h full update is due");
        startUpdate(CatalogUpdateMode::ForceFull, nullptr, true);
    } else if (cfg.shouldUpdateCatalogDiff()) {
        util::logLine("catalog_updater: scheduled 4h diff update is due");
        startUpdate(CatalogUpdateMode::ForceDiff, nullptr, true);
    } else {
        util::logLine("catalog_updater: catalog is up-to-date, skipping update");
    }
}

void CatalogUpdater::startUpdate(CatalogUpdateMode mode,
                                 std::function<void(const CatalogUpdateResult&)> onDone,
                                 bool showNotification) {
    if (g_appExiting.load() || g_appUpdateRunning.load()) {
        util::logLine("catalog_updater: app update download is in progress, skipping catalog update");
        if (onDone) {
            CatalogUpdateResult res;
            res.success = false;
            res.message = "App update in progress";
            onDone(res);
        }
        return;
    }

    bool expected = false;
    if (!g_catalogUpdateRunning.compare_exchange_strong(expected, true)) {
        util::logLine("catalog_updater: update already running, skipping request");
        if (onDone) {
            CatalogUpdateResult res;
            res.success = false;
            res.message = "Already running";
            onDone(res);
        }
        return;
    }
    g_catalogUpdateCancel.store(false);

    ui::CatalogProgressNotification* notif = nullptr;
    std::shared_ptr<bool> notifToken = nullptr;
    if (showNotification) {
        notif = new ui::CatalogProgressNotification();
        if (brls::Application::getNotificationManager()) {
            brls::Application::getNotificationManager()->addView(notif);
        }
        notifToken = notif->getAliveToken();
    }

    brls::async([this, mode, onDone, notif, notifToken]() {
        auto& cfg = config::ConfigManager::instance();
        std::string diffUrl = cfg.getEffectiveCatalogDiffUrl();
        std::string fullUrl = cfg.getEffectiveCatalogSourceUrl();
        std::string langKey = cfg.getActiveCatalogLangKey();
        auto initialCatalog = getCatalogSnapshot();
        bool was_empty = !initialCatalog || initialCatalog->empty();

        CatalogUpdateResult res;

        if (mode == CatalogUpdateMode::ForceFull || was_empty) {
            res = performFullUpdate(fullUrl, notifToken, notif);
        } else if (mode == CatalogUpdateMode::ForceDiff) {
            res = performDiffUpdate(diffUrl, langKey, notifToken, notif);
        } else { // CatalogUpdateMode::Auto
            if (cfg.shouldUpdateCatalogFull()) {
                res = performFullUpdate(fullUrl, notifToken, notif);
            } else {
                res = performDiffUpdate(diffUrl, langKey, notifToken, notif);
                // If diff returned error (e.g. 404 on server), fallback to full update
                if (!res.success && !res.already_up_to_date && !isCatalogUpdateAborted()) {
                    util::logLine("catalog_updater: diff update failed, falling back to full catalog check");
                    res = performFullUpdate(fullUrl, notifToken, notif);
                }
            }
        }

        if (!isCatalogUpdateAborted()) {
            // Also refresh new_release.json collection if due (every 4 hours)
            updateNewReleasesCollectionInBackground();

            // Port install recipes (every 12 hours)
            updatePortRecipesInBackground();

            // Refresh game stats (seeds, leeches, downloads, timestamps)
            GameStatsManager::instance().updateStatsInBackground();
        }

        const bool cancelledByAppUpdate = g_catalogUpdateCancel.load() || g_appUpdateRunning.load();

        // Update notification UI
        if (notifToken && *notifToken && notif) {
            brls::sync([notif, notifToken, res, cancelledByAppUpdate]() {
                if (!notifToken || !*notifToken || !notif) return;
                if (cancelledByAppUpdate || g_appExiting.load()) {
                    notif->dismissNow();
                    return;
                }
                if (res.already_up_to_date) {
                    notif->setCompleted("app/catalog/db_updated"_i18n);
                } else if (res.success) {
                    if (res.was_full) {
                        notif->setCompleted(brls::getStr("app/catalog/loaded_games", std::to_string(getCatalogSnapshot()->size())));
                    } else {
                        std::string msg = brls::getStr("app/settings/update_catalog_diff_success",
                                                        std::to_string(res.added_count),
                                                        std::to_string(res.updated_count));
                        notif->setCompleted(msg);
                    }
                } else {
                    notif->setFailed("app/catalog/update_failed"_i18n);
                }
            });
        }

        if (onDone) {
            brls::sync([onDone, res]() {
                onDone(res);
            });
        }

        g_catalogUpdateRunning = false;
        if (pending_reload_.exchange(false) && !g_appExiting.load() && !g_appUpdateRunning.load()) {
            brls::sync([this]() {
                reloadForActiveLanguage();
            });
        }
    });
}

void CatalogUpdater::reloadForActiveLanguage() {
    if (g_appExiting.load() || g_appUpdateRunning.load() || g_appUpdatePendingRestart.load()) {
        return;
    }

    auto& cfg = config::ConfigManager::instance();
    cfg.setLastCatalogUpdateDate("");
    cfg.setLastCatalogDiffTime(0);
    cfg.setLastCatalogFullTime(0);

    const std::string targetUrl = cfg.getEffectiveCatalogSourceUrl();
    const std::string jsonPath = getCatalogPath();
    const std::string binPath = getCatalogBinPath();

    if (g_catalogUpdateRunning.load()) {
        pending_reload_.store(true);
        g_catalogUpdateCancel.store(true);
    }

    brls::async([this, targetUrl, jsonPath, binPath]() {
        if (g_appExiting.load() || config::ConfigManager::instance().getEffectiveCatalogSourceUrl() != targetUrl) {
            return;
        }

        auto cached = loadGamesCached(jsonPath, binPath);
        if (!cached.empty() && !g_appExiting.load() &&
            config::ConfigManager::instance().getEffectiveCatalogSourceUrl() == targetUrl) {
            auto snap = std::make_shared<const std::vector<Game>>(std::move(cached));
            catalog::FavoritesManager::instance().syncLegacyFavorites(*snap);
            auto viewToken = ui::g_catalogViewAliveToken;
            brls::sync([snap, viewToken, targetUrl]() {
                if (g_appExiting.load() ||
                    config::ConfigManager::instance().getEffectiveCatalogSourceUrl() != targetUrl) {
                    return;
                }
                setCatalogSnapshot(snap);
                if (viewToken && *viewToken && ui::g_activeCatalogView) {
                    const auto& stack = brls::Application::getActivitiesStack();
                    if (!stack.empty() && stack.back() == ui::g_activeCatalogView) {
                        ui::g_activeCatalogView->filterCatalog();
                    }
                }
            });
        }

        brls::sync([this, targetUrl]() {
            if (g_appExiting.load() || g_appUpdateRunning.load() || g_appUpdatePendingRestart.load()) {
                return;
            }
            if (config::ConfigManager::instance().getEffectiveCatalogSourceUrl() != targetUrl) {
                return;
            }
            if (g_catalogUpdateRunning.load()) {
                pending_reload_.store(true);
                g_catalogUpdateCancel.store(true);
            } else {
                startUpdate(CatalogUpdateMode::ForceFull, nullptr, true);
            }
        });
    });
}

bool CatalogUpdater::applyDiffToGames(std::vector<Game>& currentGames,
                                     const nlohmann::json& diffJson,
                                     const std::string& langKey,
                                     int& outAdded,
                                     int& outUpdated,
                                     int& outDeleted) {
    outAdded = 0;
    outUpdated = 0;
    outDeleted = 0;

    if (!diffJson.is_object() && !diffJson.is_array()) {
        util::logLine("catalog_updater: invalid diff JSON root type");
        return false;
    }

    // 1. Process deletions
    std::unordered_set<std::string> deletedSet;
    if (diffJson.is_object() && diffJson.contains("deleted_topic_ids") && diffJson["deleted_topic_ids"].is_array()) {
        for (const auto& item : diffJson["deleted_topic_ids"]) {
            if (item.is_string()) {
                deletedSet.insert(item.get<std::string>());
            } else if (item.is_number()) {
                deletedSet.insert(std::to_string(item.get<int64_t>()));
            }
        }
    }

    // 2. Locate the array of games for the requested language
    const nlohmann::json* gamesArr = nullptr;
    if (diffJson.is_object()) {
        if (diffJson.contains("added_or_updated")) {
            const auto& aou = diffJson["added_or_updated"];
            if (aou.is_object()) {
                if (aou.contains(langKey) && aou[langKey].is_array()) {
                    gamesArr = &aou[langKey];
                } else if (aou.contains("en") && aou["en"].is_array()) {
                    gamesArr = &aou["en"];
                } else if (aou.contains("ru") && aou["ru"].is_array()) {
                    gamesArr = &aou["ru"];
                } else if (!aou.empty() && aou.begin()->is_array()) {
                    gamesArr = &(*aou.begin());
                }
            } else if (aou.is_array()) {
                gamesArr = &aou;
            }
        }
    } else if (diffJson.is_array()) {
        gamesArr = &diffJson;
    }

    if (!gamesArr || !gamesArr->is_array()) {
        util::logLine("catalog_updater: no game entries found in diff for lang '" + langKey + "'");
        return false;
    }

    // Index existing games by topic_id
    std::unordered_map<std::string, size_t> topicIndex;
    topicIndex.reserve(currentGames.size());
    for (size_t i = 0; i < currentGames.size(); ++i) {
        if (!currentGames[i].topic_id.empty()) {
            topicIndex[currentGames[i].topic_id] = i;
        }
    }

    std::vector<Game> newGames;
    for (const auto& item : *gamesArr) {
        if (!item.is_object()) continue;
        Game g;
        from_json(item, g);
        if (g.topic_id.empty()) continue;

        auto it = topicIndex.find(g.topic_id);
        if (isUnsupportedRelease(g)) {
            // A release re-uploaded as Switch 2 leaves the catalog.
            if (it != topicIndex.end()) deletedSet.insert(g.topic_id);
            continue;
        }
        if (it != topicIndex.end()) {
            currentGames[it->second] = std::move(g);
            outUpdated++;
        } else {
            newGames.push_back(std::move(g));
            outAdded++;
        }
    }

    // Prepend new games to the top of catalog so new releases appear first.
    // Use move-append instead of insert(begin,...) to avoid O(N) shifting of all existing games.
    if (!newGames.empty()) {
        newGames.reserve(newGames.size() + currentGames.size());
        std::move(currentGames.begin(), currentGames.end(), std::back_inserter(newGames));
        currentGames = std::move(newGames);
    }

    // Apply deletions if any
    if (!deletedSet.empty()) {
        auto it = std::remove_if(currentGames.begin(), currentGames.end(), [&](const Game& g) {
            if (deletedSet.count(g.topic_id)) {
                outDeleted++;
                return true;
            }
            return false;
        });
        currentGames.erase(it, currentGames.end());
    }

    util::logLine("catalog_updater: applied diff successfully: added=" + std::to_string(outAdded) +
                  " updated=" + std::to_string(outUpdated) + " deleted=" + std::to_string(outDeleted));
    return true;
}

CatalogUpdateResult CatalogUpdater::performDiffUpdate(const std::string& diffUrl,
                                                      const std::string& langKey,
                                                      const std::shared_ptr<bool>& aliveToken,
                                                      ui::CatalogProgressNotification* notif) {
    CatalogUpdateResult res;
    res.was_full = false;

    const std::string targetUrl = config::ConfigManager::instance().getEffectiveCatalogSourceUrl();
    const std::string catalogJsonPath = getCatalogPath();
    const std::string catalogBinPath = getCatalogBinPath();
    const std::string catalogDiffEtagPath = getCatalogDiffEtagPath();
    auto isTargetStillActive = [&targetUrl]() {
        return config::ConfigManager::instance().getEffectiveCatalogSourceUrl() == targetUrl;
    };

    util::logLine("catalog_updater: starting diff update from " + diffUrl + " for lang " + langKey);
    if (aliveToken && *aliveToken && notif) {
        brls::sync([notif, aliveToken]() {
            if (aliveToken && *aliveToken && notif) {
                notif->updateProgress(10.0f, "app/settings/update_catalog_downloading_diff"_i18n);
            }
        });
    }

    std::string savedEtag;
    if (std::filesystem::exists(catalogBinPath)) {
        savedEtag = readTextFile(catalogDiffEtagPath);
        while (!savedEtag.empty() && (savedEtag.back() == '\r' || savedEtag.back() == '\n' || savedEtag.back() == ' '))
            savedEtag.pop_back();
    }

    std::vector<std::string> extra_headers;
    if (!savedEtag.empty()) {
        extra_headers.push_back("If-None-Match: " + savedEtag);
        util::logLine("catalog_updater: checking diff with ETag: " + savedEtag);
    }

    net::HttpClient http;
    std::string tempDiffPath = catalogJsonPath + ".diff.tmp";
    net::HttpClient::DownloadResult dl_res;
    auto diffCandidates = catalog::getFallbackUrls(diffUrl);
    for (const auto& u : diffCandidates) {
        if (isCatalogUpdateAborted() || !isTargetStillActive()) break;
        util::logLine("catalog_updater: trying diff download from: " + u);
        dl_res = http.downloadToFileEx(u, tempDiffPath, extra_headers, &g_catalogUpdateCancel, 60);
        if (dl_res.success || dl_res.not_modified) {
            catalog::recordMirrorSuccess(u);
            break;
        }
        util::logLine("catalog_updater: diff download failed from " + u + " with HTTP " + std::to_string(dl_res.http_code));
    }

    if (dl_res.not_modified && !isCatalogUpdateAborted() && isTargetStillActive()) {
        util::logLine("catalog_updater: diff HTTP 304 Not Modified - catalog is already up to date");
        res.success = true;
        res.already_up_to_date = true;
        auto& cfg = config::ConfigManager::instance();
        cfg.setLastCatalogDiffTime(std::time(nullptr));
        return res;
    }

    if (!dl_res.success || isCatalogUpdateAborted() || !isTargetStillActive()) {
        util::logLine("catalog_updater: diff download failed or aborted with HTTP " + std::to_string(dl_res.http_code));
        std::error_code ec;
        std::filesystem::remove(tempDiffPath, ec);
        res.success = false;
        res.message = "HTTP " + std::to_string(dl_res.http_code);
        return res;
    }

    if (aliveToken && *aliveToken && notif) {
        brls::sync([notif, aliveToken]() {
            if (aliveToken && *aliveToken && notif) {
                notif->updateProgress(60.0f, "app/settings/update_catalog_applying_diff"_i18n);
            }
        });
    }

    std::string body;
    if (!readFileFast(tempDiffPath, body)) {
        util::logLine("catalog_updater: failed to read downloaded diff file");
        std::error_code ec;
        std::filesystem::remove(tempDiffPath, ec);
        res.success = false;
        return res;
    }

    nlohmann::json diffJson = nlohmann::json::parse(body, nullptr, false);
    if (diffJson.is_discarded()) {
        util::logLine("catalog_updater: failed to parse diff JSON");
        std::error_code ec;
        std::filesystem::remove(tempDiffPath, ec);
        res.success = false;
        return res;
    }

    auto currentSnapshot = getCatalogSnapshot();
    std::vector<Game> gamesCopy = currentSnapshot ? *currentSnapshot : std::vector<Game>();
    if (gamesCopy.empty()) {
        util::logLine("catalog_updater: local catalog is empty, diff cannot be applied");
        std::error_code ec;
        std::filesystem::remove(tempDiffPath, ec);
        res.success = false;
        return res;
    }

    int added = 0, updated = 0, deleted = 0;
    if (!applyDiffToGames(gamesCopy, diffJson, langKey, added, updated, deleted) ||
        isCatalogUpdateAborted() || !isTargetStillActive()) {
        if (!isCatalogUpdateAborted()) util::logLine("catalog_updater: applyDiffToGames failed");
        std::error_code ec;
        std::filesystem::remove(tempDiffPath, ec);
        res.success = false;
        return res;
    }

    // Save updated catalog to binary cache
    std::string tempBin = catalogBinPath + ".tmp";
    if (!saveGamesToBinaryFile(tempBin, gamesCopy) ||
        isCatalogUpdateAborted() || !isTargetStillActive()) {
        if (!isCatalogUpdateAborted()) util::logLine("catalog_updater: failed to save updated binary cache");
        std::error_code ec;
        std::filesystem::remove(tempBin, ec);
        std::filesystem::remove(tempDiffPath, ec);
        res.success = false;
        return res;
    }

    std::error_code ec;
    if (!util::atomicReplaceFile(tempBin, catalogBinPath)) {
        util::logLine("catalog_updater: rename bin failed");
        std::filesystem::remove(tempDiffPath, ec);
        res.success = false;
        return res;
    }

    if (!dl_res.etag.empty()) {
        writeTextFile(catalogDiffEtagPath, dl_res.etag);
    }
    std::filesystem::remove(tempDiffPath, ec);

    // Update in-memory snapshot and refresh views.
    // IMPORTANT: capture viewToken HERE, in the background thread, before brls::sync.
    // If the user navigated away from CatalogView between now and when the lambda runs,
    // *viewToken will be false and we skip filterCatalog() on a potentially-dead object.
    auto newSnapshot = std::make_shared<const std::vector<Game>>(std::move(gamesCopy));
    catalog::FavoritesManager::instance().syncLegacyFavorites(*newSnapshot);
    auto viewToken = ui::g_catalogViewAliveToken;
    brls::sync([newSnapshot, viewToken, targetUrl]() {
        if (config::ConfigManager::instance().getEffectiveCatalogSourceUrl() != targetUrl) {
            return;
        }
        setCatalogSnapshot(newSnapshot);
        if (viewToken && *viewToken && ui::g_activeCatalogView) {
            const auto& stack = brls::Application::getActivitiesStack();
            if (!stack.empty() && stack.back() == ui::g_activeCatalogView) {
                ui::g_activeCatalogView->filterCatalog();
            }
        }
    });

    auto& cfg = config::ConfigManager::instance();
    cfg.setLastCatalogDiffTime(std::time(nullptr));

    res.success = true;
    res.added_count = added;
    res.updated_count = updated;
    res.deleted_count = deleted;
    return res;
}

CatalogUpdateResult CatalogUpdater::performFullUpdate(const std::string& catalogUrl,
                                                      const std::shared_ptr<bool>& aliveToken,
                                                      ui::CatalogProgressNotification* notif) {
    CatalogUpdateResult res;
    res.was_full = true;

    const std::string targetUrl = catalogUrl;
    const std::string catalogJsonPath = getCatalogPath();
    const std::string catalogBinPath = getCatalogBinPath();
    const std::string catalogEtagPath = getCatalogEtagPath();
    auto isTargetStillActive = [&targetUrl]() {
        return config::ConfigManager::instance().getEffectiveCatalogSourceUrl() == targetUrl;
    };

    auto initialCatalog = getCatalogSnapshot();
    bool was_empty = !initialCatalog || initialCatalog->empty();

    util::logLine("catalog_updater: starting full catalog download from " + catalogUrl);
    net::HttpClient http;
    std::string tempJsonPath = catalogJsonPath + ".tmp";
    auto lastProgressUpdate = std::make_shared<std::chrono::steady_clock::time_point>(std::chrono::steady_clock::now());

    http.setProgressCallback([notif, aliveToken, lastProgressUpdate](int64_t dltotal, int64_t dlnow) {
        if (isCatalogUpdateAborted()) return;
        if (!aliveToken || !*aliveToken || !notif) return;
        if (dltotal <= 0) return;

        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - *lastProgressUpdate).count();
        if (elapsed < 150 && dlnow < dltotal) {
            return;
        }
        *lastProgressUpdate = now;

        float percent = (static_cast<float>(dlnow) * 75.0f) / static_cast<float>(dltotal);
        float dlMB = static_cast<float>(dlnow) / (1024.0f * 1024.0f);
        float totMB = static_cast<float>(dltotal) / (1024.0f * 1024.0f);
        char bufDl[32], bufTot[32], bufPct[32];
        std::snprintf(bufDl, sizeof(bufDl), "%.1f", dlMB);
        std::snprintf(bufTot, sizeof(bufTot), "%.1f", totMB);
        std::snprintf(bufPct, sizeof(bufPct), "%.0f", (static_cast<float>(dlnow) * 100.0f) / static_cast<float>(dltotal));
        std::string status = brls::getStr("app/catalog/downloading_progress", std::string(bufDl), std::string(bufTot), std::string(bufPct));

        brls::sync([notif, aliveToken, percent, status]() {
            if (aliveToken && *aliveToken && notif) {
                notif->updateProgress(percent, status);
            }
        });
    });

    std::string savedEtag;
    if (!was_empty && std::filesystem::exists(catalogBinPath)) {
        savedEtag = readTextFile(catalogEtagPath);
        while (!savedEtag.empty() && (savedEtag.back() == '\r' || savedEtag.back() == '\n' || savedEtag.back() == ' '))
            savedEtag.pop_back();
    }

    std::vector<std::string> extra_headers;
    if (!savedEtag.empty()) {
        extra_headers.push_back("If-None-Match: " + savedEtag);
        util::logLine("catalog_updater: checking full catalog with ETag: " + savedEtag);
    }

    net::HttpClient::DownloadResult dl_res;
    auto catalogCandidates = catalog::getFallbackUrls(catalogUrl);
    for (const auto& u : catalogCandidates) {
        if (isCatalogUpdateAborted() || !isTargetStillActive()) break;
        util::logLine("catalog_updater: trying full catalog download from: " + u);
        dl_res = http.downloadToFileEx(u, tempJsonPath, extra_headers, &g_catalogUpdateCancel, 300);
        if (dl_res.success || dl_res.not_modified) {
            catalog::recordMirrorSuccess(u);
            break;
        }
        util::logLine("catalog_updater: full catalog download failed from " + u + " with HTTP " + std::to_string(dl_res.http_code));
    }

    if (dl_res.not_modified && !isCatalogUpdateAborted() && isTargetStillActive()) {
        util::logLine("catalog_updater: full catalog HTTP 304 Not Modified");
        res.success = true;
        res.already_up_to_date = true;
        auto& cfg = config::ConfigManager::instance();
        std::time_t now = std::time(nullptr);
        {
            config::ConfigManager::ScopedSaveBatch batch(cfg);
            cfg.setLastCatalogFullTime(now);
            cfg.setLastCatalogDiffTime(now);
            cfg.setLastCatalogUpdateDate(config::ConfigManager::currentDateString());
        }
        return res;
    }

    std::vector<Game> online_games;
    bool updated = false;

    if (dl_res.success && !isCatalogUpdateAborted() && isTargetStillActive()) {
        if (aliveToken && *aliveToken && notif) {
            brls::sync([notif, aliveToken]() {
                if (aliveToken && *aliveToken && notif) {
                    notif->updateProgress(80.0f, "app/catalog/processing"_i18n);
                }
            });
        }

        online_games = parseGamesFromFileStream(tempJsonPath);
        if (aliveToken && *aliveToken && notif && !isCatalogUpdateAborted() && isTargetStillActive()) {
            brls::sync([notif, aliveToken]() {
                if (aliveToken && *aliveToken && notif) {
                    notif->updateProgress(92.0f, "app/catalog/processing"_i18n);
                }
            });
        }
        if (!online_games.empty() && !isCatalogUpdateAborted() && isTargetStillActive()) {
            util::logLine("catalog_updater: parsed " + std::to_string(online_games.size()) + " games from stream");

            std::string tempBinPath = catalogBinPath + ".tmp";
            bool binSaved = saveGamesToBinaryFile(tempBinPath, online_games);

            std::error_code ec;
            bool jsonOk = false;
            bool binOk  = false;

            if (!binSaved || isCatalogUpdateAborted() || !isTargetStillActive()) {
                // Write failed (e.g. SD card full) or aborted. Keep old .bin intact — do NOT remove it.
                if (!isCatalogUpdateAborted()) util::logLine("catalog_updater: saveGamesToBinaryFile failed, keeping existing cache");
                std::filesystem::remove(tempBinPath, ec);
                std::filesystem::remove(tempJsonPath, ec);
            } else {
                // Old files go to .bak first: a crash between remove and
                // rename used to leave no catalog at all.
                binOk = util::atomicReplaceFile(tempBinPath, catalogBinPath);
                if (!binOk) {
                    util::logLine("catalog_updater: rename bin failed");
                }

                jsonOk = util::atomicReplaceFile(tempJsonPath, catalogJsonPath);
            }

            updated = jsonOk && binOk;
            if (updated && !dl_res.etag.empty()) {
                writeTextFile(catalogEtagPath, dl_res.etag);
            }
        } else {
            std::error_code ec;
            std::filesystem::remove(tempJsonPath, ec);
        }
    } else {
        std::error_code ec;
        std::filesystem::remove(tempJsonPath, ec);
    }

    // Fallback parser if online fetch failed and catalog was completely empty
    if (was_empty && !updated && !isCatalogUpdateAborted() && isTargetStillActive()) {
        util::logLine("catalog_updater: running fallback sources parser");
        catalog::CatalogManager catalog_mgr;
        bool sources_loaded = catalog_mgr.loadSourcesWithFallback(TSNX_SOURCES_PATH, "romfs:/sources.json");
        if (sources_loaded) {
            catalog_mgr.updateCatalogs();
            catalog_mgr.mergeCatalogEntries();

            for (const auto& entry : catalog_mgr.entries()) {
                Game g;
                g.title = entry.title;
                g.size = entry.size;
                g.magnet = entry.magnet;
                g.description = entry.description;
                g.cover = entry.icon;
                g.topic_id = extractBtihHashLocal(entry.magnet);
                online_games.push_back(g);
            }

            if (!online_games.empty() && !isCatalogUpdateAborted() && isTargetStillActive()) {
                nlohmann::json jg = online_games;
                bool jsonSaved = writeTextFile(catalogJsonPath, jg.dump(2));
                bool binSaved = saveGamesToBinaryFile(catalogBinPath, online_games);
                updated = jsonSaved && binSaved;
                if (!updated) {
                    util::logLine("catalog_updater: failed to save fallback catalog");
                }
            }
        }
    }

    if (updated && !online_games.empty() && !isCatalogUpdateAborted() && isTargetStillActive()) {
        auto& cfg = config::ConfigManager::instance();
        std::time_t now = std::time(nullptr);
        {
            config::ConfigManager::ScopedSaveBatch batch(cfg);
            cfg.setLastCatalogFullTime(now);
            cfg.setLastCatalogDiffTime(now);
            cfg.setLastCatalogUpdateDate(config::ConfigManager::currentDateString());
        }

        auto newSnapshot = std::make_shared<const std::vector<Game>>(std::move(online_games));
        catalog::FavoritesManager::instance().syncLegacyFavorites(*newSnapshot);
        // Capture viewToken in the background thread before scheduling on main thread.
        auto viewToken = ui::g_catalogViewAliveToken;
        brls::sync([newSnapshot, viewToken, targetUrl]() {
            if (config::ConfigManager::instance().getEffectiveCatalogSourceUrl() != targetUrl) {
                return;
            }
            setCatalogSnapshot(newSnapshot);
            if (viewToken && *viewToken && ui::g_activeCatalogView) {
                const auto& stack = brls::Application::getActivitiesStack();
                if (!stack.empty() && stack.back() == ui::g_activeCatalogView) {
                    ui::g_activeCatalogView->filterCatalog();
                }
            }
        });

        res.success = true;
        return res;
    }

    res.success = false;
    return res;
}

} // namespace catalog
