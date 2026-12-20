#pragma once

#include <algorithm>
#include <atomic>
#include <string>
#include <string_view>
#include <vector>
#include "../utils/log.h"

namespace catalog {

constexpr const char* kGitLabCatalogBaseUrl = "https://gitlab.com/i3sey/catalog-data/-/raw/main/";
constexpr const char* kGitVerseCatalogBaseUrl = "https://gitverse.ru/api/repos/i3sey/catalog-data/raw/branch/main/";

enum class MirrorPreference {
    Auto = 0,
    GitHub = 1,
    JsDelivr = 2,
    GitLabMirror = 3,
};

namespace detail {

enum class MirrorHostKind : int {
    None = 0,
    GitHub = 1,
    JsDelivr = 2,
    GitLab = 3,
    GitVerse = 4,
};

inline std::atomic<int>& mirrorPreferenceStorage() {
    static std::atomic<int> pref{static_cast<int>(MirrorPreference::Auto)};
    return pref;
}

inline std::atomic<bool>& preferChinaMirrorsStorage() {
    static std::atomic<bool> prefer{false};
    return prefer;
}

inline std::atomic<int>& sessionWinnerStorage() {
    static std::atomic<int> winner{static_cast<int>(MirrorHostKind::None)};
    return winner;
}

inline MirrorHostKind classifyUrlHost(std::string_view url) {
    if (url.rfind("https://raw.githubusercontent.com/", 0) == 0) return MirrorHostKind::GitHub;
    if (url.rfind("https://fastly.jsdelivr.net/", 0) == 0 ||
        url.rfind("https://cdn.jsdelivr.net/", 0) == 0) return MirrorHostKind::JsDelivr;
    if (url.rfind("https://gitlab.com/", 0) == 0) return MirrorHostKind::GitLab;
    if (url.rfind("https://gitverse.ru/", 0) == 0) return MirrorHostKind::GitVerse;
    return MirrorHostKind::None;
}

inline void appendUnique(std::vector<std::string>& out, const std::string& url) {
    if (url.empty()) return;
    if (std::find(out.begin(), out.end(), url) == out.end()) {
        out.push_back(url);
    }
}

inline void appendUniqueAll(std::vector<std::string>& out, const std::vector<std::string>& urls) {
    for (const auto& u : urls) appendUnique(out, u);
}

} // namespace detail

inline MirrorPreference parseMirrorPreference(std::string_view raw) {
    if (raw == "github") return MirrorPreference::GitHub;
    if (raw == "jsdelivr") return MirrorPreference::JsDelivr;
    if (raw == "gitlab") return MirrorPreference::GitLabMirror;
    return MirrorPreference::Auto;
}

inline const char* mirrorPreferenceToString(MirrorPreference pref) {
    switch (pref) {
        case MirrorPreference::GitHub: return "github";
        case MirrorPreference::JsDelivr: return "jsdelivr";
        case MirrorPreference::GitLabMirror: return "gitlab";
        case MirrorPreference::Auto: return "auto";
    }
    return "auto";
}

inline void setMirrorPreference(MirrorPreference pref) {
    detail::mirrorPreferenceStorage().store(static_cast<int>(pref), std::memory_order_relaxed);
}

inline MirrorPreference getMirrorPreference() {
    return static_cast<MirrorPreference>(detail::mirrorPreferenceStorage().load(std::memory_order_relaxed));
}

inline void setPreferChinaMirrors(bool prefer) {
    detail::preferChinaMirrorsStorage().store(prefer, std::memory_order_relaxed);
}

inline bool getPreferChinaMirrors() {
    return detail::preferChinaMirrorsStorage().load(std::memory_order_relaxed);
}

inline void recordMirrorSuccess(std::string_view url) {
    const auto kind = detail::classifyUrlHost(url);
    if (kind != detail::MirrorHostKind::None) {
        detail::sessionWinnerStorage().store(static_cast<int>(kind), std::memory_order_relaxed);
    }
}

inline void resetMirrorSessionState() {
    detail::sessionWinnerStorage().store(static_cast<int>(detail::MirrorHostKind::None), std::memory_order_relaxed);
}

inline bool shouldPreferJsDelivr() {
    const auto pref = getMirrorPreference();
    if (pref == MirrorPreference::JsDelivr) return true;
    if (pref != MirrorPreference::Auto) return false;
    const auto winner = static_cast<detail::MirrorHostKind>(
        detail::sessionWinnerStorage().load(std::memory_order_relaxed));
    if (winner == detail::MirrorHostKind::JsDelivr) return true;
    return winner == detail::MirrorHostKind::None && getPreferChinaMirrors();
}

inline MirrorPreference effectiveCoverMirrorOrder() {
    const auto pref = getMirrorPreference();
    if (pref != MirrorPreference::Auto) return pref;
    const auto winner = static_cast<detail::MirrorHostKind>(
        detail::sessionWinnerStorage().load(std::memory_order_relaxed));
    switch (winner) {
        case detail::MirrorHostKind::JsDelivr: return MirrorPreference::JsDelivr;
        case detail::MirrorHostKind::GitHub:   return MirrorPreference::GitHub;
        case detail::MirrorHostKind::GitLab:
        case detail::MirrorHostKind::GitVerse: return MirrorPreference::GitLabMirror;
        case detail::MirrorHostKind::None:     break;
    }
    return getPreferChinaMirrors() ? MirrorPreference::JsDelivr : MirrorPreference::Auto;
}

inline std::vector<std::string> toJsDelivrUrls(const std::string& rawGithubUrl) {
    constexpr std::string_view kPrefix = "https://raw.githubusercontent.com/";
    if (rawGithubUrl.rfind(kPrefix, 0) != 0) return {};

    std::string rest = rawGithubUrl.substr(kPrefix.size());
    const size_t qpos = rest.find('?');
    if (qpos != std::string::npos) rest = rest.substr(0, qpos);

    const size_t s1 = rest.find('/');
    if (s1 == std::string::npos || s1 == 0) return {};
    const std::string owner = rest.substr(0, s1);

    const size_t s2 = rest.find('/', s1 + 1);
    if (s2 == std::string::npos || s2 == s1 + 1) return {};
    const std::string repo = rest.substr(s1 + 1, s2 - (s1 + 1));

    std::string branchAndPath = rest.substr(s2 + 1);
    constexpr std::string_view kRefsHeads = "refs/heads/";
    if (branchAndPath.rfind(kRefsHeads, 0) == 0) {
        branchAndPath = branchAndPath.substr(kRefsHeads.size());
    }
    const size_t s3 = branchAndPath.find('/');
    if (s3 == std::string::npos || s3 == 0 || s3 + 1 >= branchAndPath.size()) return {};

    const std::string branch = branchAndPath.substr(0, s3);
    const std::string filePath = branchAndPath.substr(s3 + 1);
    const std::string ghSlug = owner + "/" + repo + "@" + branch + "/" + filePath;
    return {
        "https://fastly.jsdelivr.net/gh/" + ghSlug,
        "https://cdn.jsdelivr.net/gh/" + ghSlug,
    };
}

namespace detail {

inline std::vector<std::string> buildMirrorUrls(const std::string& originalUrl,
                                                const char* mirrorSubdir,
                                                bool includeCatalogMirrors = true) {
    std::vector<std::string> urls;
    if (originalUrl.empty()) return urls;

    const std::vector<std::string> jsDelivr = toJsDelivrUrls(originalUrl);
    std::string gitlabUrl;
    std::string gitverseUrl;

    if (includeCatalogMirrors) {
        const size_t lastSlash = originalUrl.find_last_of("/\\");
        std::string filename = (lastSlash != std::string::npos) ? originalUrl.substr(lastSlash + 1) : originalUrl;
        const size_t queryPos = filename.find('?');
        if (queryPos != std::string::npos) filename = filename.substr(0, queryPos);

        if (!filename.empty() && filename.find(".json") != std::string::npos) {
            const std::string rel = std::string(mirrorSubdir) + filename;
            gitlabUrl = std::string(kGitLabCatalogBaseUrl) + rel;
            gitverseUrl = std::string(kGitVerseCatalogBaseUrl) + rel;
        }
    }

    const auto pref = getMirrorPreference();
    const auto winner = static_cast<MirrorHostKind>(sessionWinnerStorage().load(std::memory_order_relaxed));

    if (pref == MirrorPreference::JsDelivr) {
        appendUniqueAll(urls, jsDelivr);
        appendUnique(urls, originalUrl);
        appendUnique(urls, gitlabUrl);
        appendUnique(urls, gitverseUrl);
    } else if (pref == MirrorPreference::GitLabMirror) {
        appendUnique(urls, gitlabUrl);
        appendUnique(urls, gitverseUrl);
        appendUnique(urls, originalUrl);
        appendUniqueAll(urls, jsDelivr);
    } else if (pref == MirrorPreference::GitHub) {
        appendUnique(urls, originalUrl);
        appendUniqueAll(urls, jsDelivr);
        appendUnique(urls, gitlabUrl);
        appendUnique(urls, gitverseUrl);
    } else {
        // MirrorPreference::Auto
        if (winner == MirrorHostKind::JsDelivr ||
            (winner == MirrorHostKind::None && getPreferChinaMirrors())) {
            appendUniqueAll(urls, jsDelivr);
            appendUnique(urls, originalUrl);
            appendUnique(urls, gitlabUrl);
            appendUnique(urls, gitverseUrl);
        } else if (winner == MirrorHostKind::GitLab) {
            appendUnique(urls, gitlabUrl);
            appendUnique(urls, gitverseUrl);
            appendUniqueAll(urls, jsDelivr);
            appendUnique(urls, originalUrl);
        } else if (winner == MirrorHostKind::GitVerse) {
            appendUnique(urls, gitverseUrl);
            appendUnique(urls, gitlabUrl);
            appendUniqueAll(urls, jsDelivr);
            appendUnique(urls, originalUrl);
        } else {
            appendUnique(urls, originalUrl);
            appendUniqueAll(urls, jsDelivr);
            appendUnique(urls, gitlabUrl);
            appendUnique(urls, gitverseUrl);
        }
    }

    return urls;
}

} // namespace detail

// Returns ordered fallback URLs for a given catalog / collection file URL:
// GitHub primary, jsDelivr CDN (fastly + cdn), GitLab mirror, GitVerse mirror.
inline std::vector<std::string> getFallbackUrls(const std::string& originalUrl) {
    return detail::buildMirrorUrls(originalUrl, "", true);
}

// Same mirror order for files stored under retro/data/ on i3sey/catalog-data
// (console_games_stats.json, emulators.json, and <console>_games.json).
inline std::vector<std::string> getRetroDataFallbackUrls(const std::string& originalUrl) {
    return detail::buildMirrorUrls(originalUrl, "retro/data/", true);
}

// Mirror order for Retro Catalog v2 schemas stored under retro/data/v2/
inline std::vector<std::string> getRetroV2DataFallbackUrls(const std::string& originalUrl) {
    return detail::buildMirrorUrls(originalUrl, "retro/data/v2/", true);
}

// Mirror list for GitHub-hosted files that are NOT mirrored on i3sey/catalog-data
// (e.g. PC catalog JSONs, subforums.json, pc_games_stats.json).
inline std::vector<std::string> getGithubMirrorFallbackUrls(const std::string& originalUrl) {
    return detail::buildMirrorUrls(originalUrl, "", false);
}

// Mirror list for large (>20 MB) raw GitHub files such as pc_games.json that exceed
// jsDelivr's 20 MB per-file limit (HTTP 403). Uses GitHub proxies instead, keeping
// jsDelivr only when explicitly forced via MirrorPreference::JsDelivr.
inline std::vector<std::string> getLargeGithubFileFallbackUrls(const std::string& originalUrl) {
    std::vector<std::string> urls;
    if (originalUrl.empty()) return urls;

    std::string ghProxy1;
    std::string ghProxy2;
    if (originalUrl.rfind("https://raw.githubusercontent.com/", 0) == 0 ||
        originalUrl.rfind("https://github.com/", 0) == 0) {
        ghProxy1 = "https://gh-proxy.com/" + originalUrl;
        ghProxy2 = "https://ghfast.top/" + originalUrl;
    }

    const auto pref = getMirrorPreference();
    if (pref == MirrorPreference::JsDelivr) {
        detail::appendUniqueAll(urls, toJsDelivrUrls(originalUrl));
        detail::appendUnique(urls, originalUrl);
        detail::appendUnique(urls, ghProxy1);
        detail::appendUnique(urls, ghProxy2);
    } else if (getPreferChinaMirrors() || pref == MirrorPreference::GitLabMirror) {
        detail::appendUnique(urls, ghProxy1);
        detail::appendUnique(urls, ghProxy2);
        detail::appendUnique(urls, originalUrl);
    } else {
        detail::appendUnique(urls, originalUrl);
        detail::appendUnique(urls, ghProxy1);
        detail::appendUnique(urls, ghProxy2);
    }
    return urls;
}

// Mirror list for fortheusers / HB App Store assets (repo.json, packages/, manifests).
inline std::vector<std::string> getFortheusersFallbackUrls(const std::string& originalUrl) {
    std::vector<std::string> urls;
    constexpr std::string_view kFtPrefix = "https://switch.cdn.fortheusers.org/";
    constexpr std::string_view kSbPrefix = "https://switchbru.com/appstore/";

    if (originalUrl.rfind(kFtPrefix, 0) == 0 && originalUrl.size() > kFtPrefix.size()) {
        const std::string rel = originalUrl.substr(kFtPrefix.size());
        detail::appendUnique(urls, originalUrl);
        detail::appendUnique(urls, std::string(kSbPrefix) + rel);
        if (rel == "repo.json") {
            detail::appendUnique(urls, "https://fastly.jsdelivr.net/gh/Langegen/switch-game-collection@main/homebrew/repo.json");
            detail::appendUnique(urls, "https://raw.githubusercontent.com/Langegen/switch-game-collection/main/homebrew/repo.json");
        }
        return urls;
    }

    if (originalUrl.rfind(kSbPrefix, 0) == 0 && originalUrl.size() > kSbPrefix.size()) {
        const std::string rel = originalUrl.substr(kSbPrefix.size());
        detail::appendUnique(urls, originalUrl);
        detail::appendUnique(urls, std::string(kFtPrefix) + rel);
        return urls;
    }

    detail::appendUnique(urls, originalUrl);
    return urls;
}

// Mirror list for app release metadata check (GitHub Releases API vs catalog-data mirror).
inline std::vector<std::string> getAppReleaseMetadataUrls(const std::string& primaryUrl) {
    std::vector<std::string> urls;
    if (primaryUrl.empty()) return urls;

    const bool isDefaultRepo =
        (primaryUrl.find("api.github.com/repos/Langegen/TorrentShopNX/releases/latest") != std::string::npos);
    if (!isDefaultRepo) {
        detail::appendUnique(urls, primaryUrl);
        return urls;
    }

    const std::string gitlabMeta = std::string(kGitLabCatalogBaseUrl) + "app_release.json";
    const std::string gitverseMeta = std::string(kGitVerseCatalogBaseUrl) + "app_release.json";

    const auto pref = getMirrorPreference();
    if (pref == MirrorPreference::GitLabMirror ||
        (pref == MirrorPreference::Auto && getPreferChinaMirrors())) {
        detail::appendUnique(urls, gitlabMeta);
        detail::appendUnique(urls, gitverseMeta);
        detail::appendUnique(urls, primaryUrl);
    } else {
        detail::appendUnique(urls, primaryUrl);
        detail::appendUnique(urls, gitlabMeta);
        detail::appendUnique(urls, gitverseMeta);
    }
    return urls;
}

// Mirror list for app update .nro binary download (direct GitHub, release proxies, GitLab/GitVerse mirrors).
inline std::vector<std::string> getAppReleaseDownloadUrls(const std::string& primaryUrl) {
    std::vector<std::string> urls;
    if (primaryUrl.empty()) return urls;

    const size_t lastSlash = primaryUrl.find_last_of("/\\");
    std::string filename = (lastSlash != std::string::npos) ? primaryUrl.substr(lastSlash + 1) : primaryUrl;
    const size_t qpos = filename.find('?');
    if (qpos != std::string::npos) filename = filename.substr(0, qpos);

    std::string ghProxy1;
    std::string ghProxy2;
    if (primaryUrl.rfind("https://github.com/", 0) == 0) {
        ghProxy1 = "https://gh-proxy.com/" + primaryUrl;
        ghProxy2 = "https://ghfast.top/" + primaryUrl;
    }

    std::string gitlabNro;
    std::string gitverseNro;
    if (primaryUrl.find("/Langegen/TorrentShopNX/") != std::string::npos &&
        filename.size() >= 4 &&
        filename.compare(filename.size() - 4, 4, ".nro") == 0) {
        gitlabNro = std::string(kGitLabCatalogBaseUrl) + "releases/" + filename;
        gitverseNro = std::string(kGitVerseCatalogBaseUrl) + "releases/" + filename;
    }

    const auto pref = getMirrorPreference();
    const bool preferMirrorsFirst =
        (pref == MirrorPreference::GitLabMirror) ||
        (pref == MirrorPreference::Auto && getPreferChinaMirrors());

    if (preferMirrorsFirst) {
        detail::appendUnique(urls, gitlabNro);
        detail::appendUnique(urls, gitverseNro);
        detail::appendUnique(urls, ghProxy1);
        detail::appendUnique(urls, ghProxy2);
        detail::appendUnique(urls, primaryUrl);
    } else {
        detail::appendUnique(urls, primaryUrl);
        detail::appendUnique(urls, ghProxy1);
        detail::appendUnique(urls, ghProxy2);
        detail::appendUnique(urls, gitlabNro);
        detail::appendUnique(urls, gitverseNro);
    }
    return urls;
}

} // namespace catalog
