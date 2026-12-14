// The app's homebrew installer: real HttpClient, SD paths and free space.
// Kept apart from homebrew_installer.cpp so the tests build without them.

#include "homebrew_installer.hpp"

#include "catalog_fallback.hpp"
#include "net/http_client.h"
#include "utils/app_paths.h"
#include "utils/file_ops.h"
#include "utils/log.h"

#include <atomic>
#include <cstdio>

namespace homebrew {

namespace {

bool httpDownload(const std::string& url, const std::string& dest,
                  const std::function<void(int64_t, int64_t)>& progress, const std::atomic<bool>* cancel,
                  std::string& err) {
    net::HttpClient http;
    if (progress) http.setProgressCallback([&](int64_t total, int64_t now) { progress(now, total); });
    const auto candidates = catalog::getFortheusersFallbackUrls(url);
    for (const auto& candidateUrl : candidates) {
        if (cancel && cancel->load()) break;
        // Packages go up to ~200 MB: allow a slow connection.
        const bool ok = http.downloadToFile(candidateUrl, dest, cancel, 30 * 60);
        util::logLine("homebrew: download " + candidateUrl + (ok ? " ok" : " failed"));
        if (ok) return true;
        std::remove(dest.c_str());
    }
    err = "HTTP download failed";
    return false;
}

int64_t freeSpace(const std::string& path) {
    uint64_t free_bytes = 0, total = 0;
    return util::getStorageSpace(path, free_bytes, total) ? static_cast<int64_t>(free_bytes) : -1;
}

}  // namespace

Installer& Installer::instance() {
    static Installer installer(
        InstallerConfig{
            TSNX_SD_ROOT,
            std::string(TSNX_SD_ROOT) + "switch/appstore/.get/packages",
            TSNX_CACHE_TMP,
        },
        [](const std::string& url, const std::string&) {
            // Manifests are small: try primary CDN and mirrors, no ETag.
            net::HttpClient http;
            http.setTimeout(20);
            FetchResult last{0, "", ""};
            for (const auto& candidateUrl : catalog::getFortheusersFallbackUrls(url)) {
                const auto r = http.httpGet(candidateUrl);
                last = FetchResult{r.status_code, r.body, ""};
                if ((r.status_code == 200 && !r.body.empty()) || r.status_code == 304) {
                    return last;
                }
            }
            return last;
        },
        httpDownload, freeSpace);
    return installer;
}

}  // namespace homebrew
