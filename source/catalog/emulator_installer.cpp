#include "emulator_installer.h"
#include "catalog_fallback.hpp"

#include "../net/http_client.h"
#include "../utils/app_paths.h"
#include "../utils/archive_utils.h"
#include "../utils/file_ops.h"
#include "../utils/log.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <unordered_map>
#ifndef _WIN32
#include <strings.h>
#endif

namespace fs = std::filesystem;

namespace catalog {

namespace {

bool sameNameIgnoreCase(const std::string& a, const std::string& b) {
#ifdef _WIN32
    return _stricmp(a.c_str(), b.c_str()) == 0;
#else
    return strcasecmp(a.c_str(), b.c_str()) == 0;
#endif
}

bool cancelled(const std::shared_ptr<std::atomic<bool>>& cancel) {
    return cancel && cancel->load();
}

// Downloads url to dest through a temp file in cache/tmp, falling back to jsDelivr CDN mirrors for GitHub raw URLs.
bool downloadFile(const std::string& url, const std::string& dest, int64_t expected_size,
                  const std::shared_ptr<std::atomic<bool>>& cancel,
                  const std::function<void(int64_t done, int64_t total)>& on_progress,
                  std::string* out_detail = nullptr) {
    static std::atomic<uint64_t> s_dlSeq{0};
    std::string tmp = std::string(TSNX_CACHE_TMP) + "/" + fs::path(dest).filename().string() +
                      "." + std::to_string(++s_dlSeq) + ".part";
    tsnx_ensure_parent_dirs(tmp.c_str());
    std::error_code ec;

    std::vector<std::string> urls;
    std::vector<std::string> cdnUrls = toJsDelivrUrls(url);
    if (!cdnUrls.empty() && shouldPreferJsDelivr()) {
        urls = std::move(cdnUrls);
        urls.push_back(url);
    } else {
        urls.push_back(url);
        urls.insert(urls.end(), cdnUrls.begin(), cdnUrls.end());
    }

    int lastHttp = 0;
    int lastCurlCode = 0;
    for (const auto& candidate : urls) {
        if (cancelled(cancel)) break;
        fs::remove(tmp, ec);
        ec.clear();

        net::HttpClient client;
        client.setTimeout(600);
        client.setCancelFlag(cancel.get());
        client.setProgressCallback([&](int64_t dltotal, int64_t dlnow) {
            if (on_progress) on_progress(dlnow, dltotal > 0 ? dltotal : expected_size);
        });

        auto res = client.downloadToFileEx(candidate, tmp, {}, cancel.get(), 600);
        if (res.success && !cancelled(cancel)) {
            tsnx_ensure_parent_dirs(dest.c_str());
            fs::remove(dest, ec);
            ec.clear();
            fs::rename(tmp, dest, ec);
            if (ec) {
                std::string copy_err;
                const bool copied = util::copyFile(tmp, dest, copy_err);
                std::error_code ec2;
                fs::remove(tmp, ec2);
                if (!copied) {
                    if (out_detail) *out_detail = "copy failed: " + copy_err;
                    util::logLine("EmulatorInstall: failed to write " + dest + ": " + copy_err);
                    return false;
                }
            }
            if (!cdnUrls.empty() && candidate != url) {
                recordMirrorSuccess(candidate);
            }
            return true;
        }

        if (res.file_open_failed) {
            if (out_detail) *out_detail = "cannot write file (" + res.error + ")";
            util::logLine("EmulatorInstall: cannot open temp file " + tmp + ": " + res.error);
            return false;
        }

        lastHttp = res.http_code;
        lastCurlCode = res.curl_code;
        util::logLine("EmulatorInstall: download failed url=" + candidate +
                      " http=" + std::to_string(res.http_code) +
                      " curl=" + std::to_string(res.curl_code) +
                      " bytes=" + std::to_string(res.bytes_written));
        fs::remove(tmp, ec);
        ec.clear();
        if (cancelled(cancel)) break;
    }

    if (out_detail) {
        if (cancelled(cancel)) *out_detail = "cancelled";
        else if (lastHttp > 0) *out_detail = "HTTP " + std::to_string(lastHttp);
        else if (lastCurlCode == 35) *out_detail = "SSL error (35)";
        else *out_detail = "network error";
    }
    return false;
}

// Emulator archives often wrap the .nro in extra folders: bring the folder
// that holds the main executable up to destDir and give the .nro its expected name.
void normalizeExtractedNro(const EmulatorPackage& pkg, const std::string& destDir) {
    std::string targetFile = RetroEmulatorManager::resolvePlatformPath(pkg.install_path);
    fs::path destP(destDir);
    std::string targetName = fs::path(targetFile).filename().string();
    std::error_code ec;

    fs::path found;
    for (const auto& e : fs::recursive_directory_iterator(destDir, ec)) {
        if (e.is_regular_file() && sameNameIgnoreCase(e.path().filename().string(), targetName)) {
            found = e.path();
            break;
        }
    }
    if (found.empty()) {
        for (const auto& e : fs::recursive_directory_iterator(destDir, ec)) {
            if (e.is_regular_file() && e.path().extension() == ".nro") {
                found = e.path();
                break;
            }
        }
    }

    if (!found.empty() && found.parent_path() != destP) {
        fs::path nroDir = found.parent_path();
        std::string moveErr;
        if (!util::movePath(nroDir.string(), destDir, moveErr)) {
            util::logLine("EmulatorInstall: warning moving nested folder: " + moveErr);
        }
        fs::path top = nroDir;
        while (top.has_parent_path() && top.parent_path() != destP && top.parent_path() != top) {
            top = top.parent_path();
        }
        if (top != destP && fs::exists(top, ec)) fs::remove_all(top, ec);
    }

    if (!fs::exists(targetFile, ec)) {
        for (const auto& e : fs::directory_iterator(destDir, ec)) {
            if (!e.is_regular_file()) continue;
            std::string fn = e.path().filename().string();
            if (sameNameIgnoreCase(fn, targetName) || e.path().extension() == ".nro") {
                std::error_code ecRen;
                fs::rename(e.path(), targetFile, ecRen);
                util::logLine("EmulatorInstall: renamed " + e.path().string() + " -> " + targetFile);
                break;
            }
        }
    }
}

struct ActiveInstall {
    bool done = false;
    bool ok = false;
    std::string error;
    uint64_t progressSeq = 0;
    InstallProgress lastProgress;
};

std::mutex g_activeInstallsMutex;
std::condition_variable g_activeInstallsCv;
std::unordered_map<std::string, std::shared_ptr<ActiveInstall>> g_activeInstalls;

bool installEmulatorPackageImpl(const EmulatorPackage& pkg,
                                const InstallProgressFn& progress,
                                const std::shared_ptr<std::atomic<bool>>& cancel,
                                std::string& out_error) {
    auto report = [&](const InstallProgress& p) {
        if (progress) progress(p);
    };
    std::error_code ec;
    util::logLine("EmulatorInstall: installing " + pkg.id + " (" + pkg.version + ")");

    // Several files (BIOS sets and the like).
    if (!pkg.companion_downloads.empty()) {
        int count = static_cast<int>(pkg.companion_downloads.size());
        for (int i = 0; i < count; ++i) {
            const auto& comp = pkg.companion_downloads[i];
            std::string target = RetroEmulatorManager::resolvePlatformPath(comp.install_path);
            std::string name = fs::path(target).filename().string();

            // Optimization: if this identical URL was already downloaded in an earlier companion file, copy it locally
            bool copied = false;
            for (int prev = 0; prev < i; ++prev) {
                if (pkg.companion_downloads[prev].download_url == comp.download_url) {
                    std::string prevTarget = RetroEmulatorManager::resolvePlatformPath(pkg.companion_downloads[prev].install_path);
                    if (fs::is_regular_file(prevTarget, ec) && fs::file_size(prevTarget, ec) > 0) {
                        tsnx_ensure_parent_dirs(target.c_str());
                        fs::remove(target, ec);
                        ec.clear();
                        std::string copy_err;
                        if (util::copyFile(prevTarget, target, copy_err)) {
                            copied = true;
                            break;
                        }
                    }
                }
            }

            if (copied) {
                InstallProgress p;
                p.stage = InstallProgress::Stage::Downloading;
                p.file = name;
                p.file_index = i;
                p.file_count = count;
                p.done = comp.file_size;
                p.total = comp.file_size;
                p.fraction = static_cast<float>(i + 1) / count;
                report(p);
                continue;
            }

            std::string compDetail;
            bool ok = downloadFile(comp.download_url, target, comp.file_size, cancel,
                [&](int64_t done, int64_t total) {
                    InstallProgress p;
                    p.stage = InstallProgress::Stage::Downloading;
                    p.file = name;
                    p.file_index = i;
                    p.file_count = count;
                    p.done = done;
                    p.total = total;
                    float f = total > 0 ? std::min(1.0f, static_cast<float>(done) / total) : 0.0f;
                    p.fraction = (i + f) / count;
                    report(p);
                }, &compDetail);
            if (!ok) {
                out_error = cancelled(cancel) ? "cancelled" : (name + ": " + compDetail);
                return false;
            }
        }
        RetroEmulatorManager::instance().recordInstalledVersion(pkg.id, pkg.version);
        return true;
    }

    std::string fileName = pkg.filename.empty() ? fs::path(pkg.download_url).filename().string() : pkg.filename;
    std::string tmpFile = std::string(TSNX_CACHE_TMP) + "/" + fileName;
    std::string dlDetail;
    bool dlOk = downloadFile(pkg.download_url, tmpFile, pkg.file_size, cancel,
        [&](int64_t done, int64_t total) {
            InstallProgress p;
            p.stage = InstallProgress::Stage::Downloading;
            p.file = fileName;
            p.done = done;
            p.total = total;
            p.fraction = total > 0 ? std::min(1.0f, static_cast<float>(done) / total) : 0.0f;
            report(p);
        }, &dlDetail);
    if (!dlOk) {
        out_error = cancelled(cancel) ? "cancelled" : dlDetail;
        return false;
    }

    if (pkg.is_archive) {
        std::string destDir = RetroEmulatorManager::resolvePlatformPath(
            pkg.extract_dir.empty() ? "sdmc:/switch" : pkg.extract_dir);
        tsnx_ensure_dir(destDir.c_str());

        // A Tico module is replaced as a whole folder (its settings, saves and
        // BIOS live elsewhere under sdmc:/tico).
        bool isTicoModule = pkg.category == "tico_module";
        if (isTicoModule) {
            fs::path moduleDir = fs::path(RetroEmulatorManager::resolvePlatformPath(pkg.install_path)).parent_path();
            if (fs::exists(moduleDir, ec)) fs::remove_all(moduleDir, ec);
        }

        std::string extractErr;
        bool ok = util::extractArchive(tmpFile, destDir,
            [&](const util::ArchiveProgress& ap) {
                InstallProgress p;
                p.stage = InstallProgress::Stage::Extracting;
                p.file = ap.currentFileName;
                p.done = static_cast<int64_t>(ap.percentage);
                p.total = 100;
                p.fraction = std::min(1.0f, ap.percentage / 100.0f);
                report(p);
            },
            cancel, extractErr);
        fs::remove(tmpFile, ec);
        if (!ok || cancelled(cancel)) {
            out_error = cancelled(cancel) ? "cancelled" : ("extract failed: " + extractErr);
            return false;
        }

        if (isTicoModule) {
            std::string marker = RetroEmulatorManager::resolvePlatformPath(pkg.install_path);
            if (!fs::exists(marker, ec)) {
                out_error = "module.json not found after unpacking";
                return false;
            }
        } else if (pkg.id == "autorun" || pkg.category == "pc" || pkg.extract_dir == "sdmc:/") {
            std::string marker = RetroEmulatorManager::resolvePlatformPath(pkg.install_path);
            if (!fs::exists(marker, ec)) {
                out_error = fs::path(pkg.install_path).filename().string() + " not found after unpacking";
                return false;
            }
        } else {
            normalizeExtractedNro(pkg, destDir);
            RetroEmulatorManager::instance().healInstalledEmulators();
        }
    } else {
        InstallProgress p;
        p.stage = InstallProgress::Stage::Finishing;
        p.fraction = 1.0f;
        report(p);
        std::string targetSdmc = RetroEmulatorManager::instance().getTargetInstallPath(pkg.id);
        if (targetSdmc.empty()) targetSdmc = pkg.install_path;
        std::string target = RetroEmulatorManager::resolvePlatformPath(targetSdmc);
        tsnx_ensure_parent_dirs(target.c_str());
        fs::remove(target, ec);
        ec.clear();
        fs::rename(tmpFile, target, ec);
        if (ec) {
            std::string copy_err;
            const bool copied = util::copyFile(tmpFile, target, copy_err);
            std::error_code ec2;
            fs::remove(tmpFile, ec2);
            if (!copied) {
                out_error = "cannot write " + target;
                return false;
            }
        }
    }

    RetroEmulatorManager::instance().recordInstalledVersion(pkg.id, pkg.version);
    util::logLine("EmulatorInstall: installed " + pkg.id + " (" + pkg.version + ")");
    return true;
}

} // namespace

bool installEmulatorPackage(const EmulatorPackage& pkg,
                            const InstallProgressFn& progress,
                            const std::shared_ptr<std::atomic<bool>>& cancel,
                            std::string& out_error) {
    if (pkg.id.empty()) {
        return installEmulatorPackageImpl(pkg, progress, cancel, out_error);
    }

    std::shared_ptr<ActiveInstall> state;
    bool isPrimary = false;
    {
        std::lock_guard<std::mutex> lock(g_activeInstallsMutex);
        auto it = g_activeInstalls.find(pkg.id);
        if (it != g_activeInstalls.end()) {
            state = it->second;
        } else {
            state = std::make_shared<ActiveInstall>();
            g_activeInstalls[pkg.id] = state;
            isPrimary = true;
        }
    }

    if (!isPrimary) {
        util::logLine("EmulatorInstall: joining in-progress install for " + pkg.id);
        uint64_t seenSeq = 0;
        std::unique_lock<std::mutex> lock(g_activeInstallsMutex);
        while (!state->done) {
            if (cancelled(cancel)) {
                out_error = "cancelled";
                return false;
            }
            g_activeInstallsCv.wait_for(lock, std::chrono::milliseconds(100), [&]() {
                return state->done || state->progressSeq != seenSeq;
            });
            if (state->progressSeq != seenSeq) {
                seenSeq = state->progressSeq;
                InstallProgress p = state->lastProgress;
                lock.unlock();
                if (progress) progress(p);
                lock.lock();
            }
        }
        out_error = state->error;
        return state->ok;
    }

    bool ok = false;
    std::string err;
    struct ActiveGuard {
        std::string id;
        std::shared_ptr<ActiveInstall> state;
        bool* ok;
        std::string* err;
        ~ActiveGuard() {
            {
                std::lock_guard<std::mutex> lock(g_activeInstallsMutex);
                state->ok = *ok;
                state->error = *err;
                state->done = true;
                auto it = g_activeInstalls.find(id);
                if (it != g_activeInstalls.end() && it->second == state) {
                    g_activeInstalls.erase(it);
                }
            }
            g_activeInstallsCv.notify_all();
        }
    } guard{pkg.id, state, &ok, &err};

    auto wrappedProgress = [&](const InstallProgress& p) {
        {
            std::lock_guard<std::mutex> lock(g_activeInstallsMutex);
            state->lastProgress = p;
            ++state->progressSeq;
        }
        g_activeInstallsCv.notify_all();
        if (progress) progress(p);
    };

    ok = installEmulatorPackageImpl(pkg, wrappedProgress, cancel, err);
    out_error = err;
    return ok;
}

} // namespace catalog
