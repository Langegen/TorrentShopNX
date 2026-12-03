#pragma once

#include <string>
#include <vector>
#include <algorithm>
#include "../utils/log.h"

namespace catalog {

constexpr const char* kGitLabCatalogBaseUrl = "https://gitlab.com/i3sey/catalog-data/-/raw/main/";
constexpr const char* kGitVerseCatalogBaseUrl = "https://gitverse.ru/api/repos/i3sey/catalog-data/raw/branch/main/";

namespace detail {

inline std::vector<std::string> buildMirrorUrls(const std::string& originalUrl, const char* mirrorSubdir) {
    std::vector<std::string> urls;
    if (originalUrl.empty()) return urls;

    urls.push_back(originalUrl);

    size_t lastSlash = originalUrl.find_last_of("/\\");
    std::string filename = (lastSlash != std::string::npos) ? originalUrl.substr(lastSlash + 1) : originalUrl;

    size_t queryPos = filename.find('?');
    if (queryPos != std::string::npos) {
        filename = filename.substr(0, queryPos);
    }

    if (!filename.empty() && filename.find(".json") != std::string::npos) {
        const std::string rel = std::string(mirrorSubdir) + filename;
        std::string gitlabUrl = std::string(kGitLabCatalogBaseUrl) + rel;
        if (std::find(urls.begin(), urls.end(), gitlabUrl) == urls.end()) {
            urls.push_back(gitlabUrl);
        }

        std::string gitverseUrl = std::string(kGitVerseCatalogBaseUrl) + rel;
        if (std::find(urls.begin(), urls.end(), gitverseUrl) == urls.end()) {
            urls.push_back(gitverseUrl);
        }
    }

    return urls;
}

} // namespace detail

// Returns ordered fallback URLs for a given catalog file / URL:
// 1. Primary URL (GitHub / custom user URL)
// 2. GitLab mirror (https://gitlab.com/i3sey/catalog-data/)
// 3. GitVerse mirror (https://gitverse.ru/i3sey/catalog-data)
inline std::vector<std::string> getFallbackUrls(const std::string& originalUrl) {
    return detail::buildMirrorUrls(originalUrl, "");
}

// Same mirror order for files stored under retro/data/ on i3sey/catalog-data
// (console_games_stats.json, emulators.json, and <console>_games.json).
inline std::vector<std::string> getRetroDataFallbackUrls(const std::string& originalUrl) {
    return detail::buildMirrorUrls(originalUrl, "retro/data/");
}

} // namespace catalog
