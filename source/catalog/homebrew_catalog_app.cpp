// The app's homebrew catalog: real HttpClient and SD paths. Kept apart from
// homebrew_catalog.cpp so the tests build without the network code.

#include "homebrew_catalog.hpp"

#include "collections_manager.h"
#include "catalog_fallback.hpp"
#include "net/http_client.h"
#include "utils/app_paths.h"
#include "utils/log.h"

#include <atomic>
#include <cstdio>
#include <ctime>
#include <string_view>

namespace homebrew {

FetchResult appHttpFetch(const std::string& url, const std::string& etag) {
    // Download into a temp file (downloadToFileEx reports 304 and the ETag),
    // then hand the body to the catalog, which validates and saves it.
    static std::atomic<unsigned> counter{0};
    const std::string tmp = std::string(TSNX_CACHE_TMP) + "/homebrew_" + std::to_string(counter.fetch_add(1)) + ".part";
    TSNX_MKDIR(TSNX_CACHE_DIR);
    TSNX_MKDIR(TSNX_CACHE_TMP);

    net::HttpClient http;
    FetchResult out;
    out.status = 0;

    constexpr std::string_view kFtPrefix = "https://switch.cdn.fortheusers.org/";
    constexpr std::string_view kSbPrefix = "https://switchbru.com/appstore/";
    const bool is_ft = (url.rfind(kFtPrefix, 0) == 0 || url.rfind(kSbPrefix, 0) == 0);
    auto candidateUrls = is_ft
        ? catalog::getFortheusersFallbackUrls(url)
        : catalog::getFallbackUrls(url);

    for (size_t i = 0; i < candidateUrls.size(); ++i) {
        const auto& candidateUrl = candidateUrls[i];
        if (g_appExiting.load()) break;
        std::vector<std::string> reqHeaders;
        if (i == 0 && !etag.empty()) reqHeaders.push_back("If-None-Match: " + etag);

        out.status = 0;
        out.etag.clear();
        out.body.clear();
        const auto res = http.downloadToFileEx(candidateUrl, tmp, reqHeaders, &g_appExiting, 60);
        out.status = res.not_modified ? 304 : res.http_code;
        out.etag = res.etag;
        if (res.success && !res.not_modified) {
            if (FILE* f = std::fopen(tmp.c_str(), "rb")) {
                char buf[64 * 1024];
                size_t n;
                while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out.body.append(buf, n);
                std::fclose(f);
            } else {
                out.status = 0;
            }
        }
        std::remove(tmp.c_str());
        util::logLine("homebrew: GET " + candidateUrl + " -> " + std::to_string(out.status) + ", " +
                      std::to_string(out.body.size()) + " bytes");
        if (res.success || res.not_modified) {
            catalog::recordMirrorSuccess(candidateUrl);
            break;
        }
    }
    return out;
}

Catalog& Catalog::instance() {
    static Catalog catalog(
        CatalogConfig{
            TSNX_CACHE_HOMEBREW,
            std::string(TSNX_SD_ROOT) + "switch/appstore/.get/packages",
            TSNX_SD_ROOT,
            std::string(kFortheusersCdn) + "/repo.json",
            std::string(catalog::kCollectionsBaseUrl) + "homebrew.json",
            6 * 3600,
            300,
        },
        appHttpFetch, [] { return static_cast<long long>(std::time(nullptr)); });
    return catalog;
}

}  // namespace homebrew
