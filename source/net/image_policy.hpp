#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace net {

inline int parseRetryAfterSeconds(const std::string& rawHeaders) {
    size_t pos = 0;
    while (pos < rawHeaders.size()) {
        size_t lineEnd = rawHeaders.find('\n', pos);
        if (lineEnd == std::string::npos) lineEnd = rawHeaders.size();

        std::string line = rawHeaders.substr(pos, lineEnd - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        static constexpr char kHeader[] = "retry-after:";
        if (line.size() >= sizeof(kHeader) - 1) {
            bool match = true;
            for (size_t i = 0; i < sizeof(kHeader) - 1; ++i) {
                if (std::tolower(static_cast<unsigned char>(line[i])) != kHeader[i]) {
                    match = false;
                    break;
                }
            }
            if (match) {
                size_t valStart = sizeof(kHeader) - 1;
                while (valStart < line.size() &&
                       (line[valStart] == ' ' || line[valStart] == '\t')) {
                    ++valStart;
                }
                if (valStart < line.size() &&
                    std::isdigit(static_cast<unsigned char>(line[valStart]))) {
                    char* endp = nullptr;
                    long val = std::strtol(line.c_str() + valStart, &endp, 10);
                    if (endp && (*endp == '\0' || std::isspace(static_cast<unsigned char>(*endp))) &&
                        val > 0) {
                        return (val > 86400L) ? 86400 : static_cast<int>(val);
                    }
                }
            }
        }
        pos = lineEnd + 1;
    }
    return 0;
}

inline int computeRateLimitCooldownSec(int consecutiveRateLimits, int retryAfterSec) {
    int base = 15;
    if (consecutiveRateLimits == 2) {
        base = 30;
    } else if (consecutiveRateLimits >= 3) {
        base = 60;
    }
    if (retryAfterSec > 0) {
        int clamped = std::clamp(retryAfterSec, 5, 120);
        return std::max(base, clamped);
    }
    return base;
}

inline std::string urlEncodeForQuery(std::string_view value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            encoded.push_back(static_cast<char>(c));
        } else {
            encoded.push_back('%');
            encoded.push_back(kHex[(c >> 4) & 0xF]);
            encoded.push_back(kHex[c & 0xF]);
        }
    }
    return encoded;
}

enum class CoverMirrorOrder {
    Default = 0,
    JsDelivr = 1,
    GitHub = 2,
    GitLab = 3,
};

inline std::vector<std::string> catalogCoverFallbacks(const std::string& url, CoverMirrorOrder order) {
    struct CoverMirrors {
        const char* gitlabPrefix;
        const char* githubPrefix;
        const char* fastlyPrefix;
        const char* cdnPrefix;
    };
    static constexpr CoverMirrors kGroups[] = {
        {
            "https://gitlab.com/i3sey/catalog-data/-/raw/main/covers/switch/",
            "https://raw.githubusercontent.com/Langegen/switch-game-collection/main/covers/",
            "https://fastly.jsdelivr.net/gh/Langegen/switch-game-collection@main/covers/",
            "https://cdn.jsdelivr.net/gh/Langegen/switch-game-collection@main/covers/"
        },
        {
            "https://gitlab.com/i3sey/catalog-data/-/raw/main/retro/covers/",
            "https://raw.githubusercontent.com/Langegen/console-games/main/covers/",
            "https://fastly.jsdelivr.net/gh/Langegen/console-games@main/covers/",
            "https://cdn.jsdelivr.net/gh/Langegen/console-games@main/covers/"
        },
    };

    auto appendUnique = [](std::vector<std::string>& out, const std::string& candidate) {
        if (!candidate.empty() && std::find(out.begin(), out.end(), candidate) == out.end()) {
            out.push_back(candidate);
        }
    };

    std::vector<std::string> out;
    for (const auto& g : kGroups) {
        const std::string gl(g.gitlabPrefix);
        const std::string gh(g.githubPrefix);
        const std::string fj(g.fastlyPrefix);
        const std::string cj(g.cdnPrefix);
        std::string rel;
        if (url.rfind(gl, 0) == 0 && url.size() > gl.size()) rel = url.substr(gl.size());
        else if (url.rfind(gh, 0) == 0 && url.size() > gh.size()) rel = url.substr(gh.size());
        else if (url.rfind(fj, 0) == 0 && url.size() > fj.size()) rel = url.substr(fj.size());
        else if (url.rfind(cj, 0) == 0 && url.size() > cj.size()) rel = url.substr(cj.size());
        if (rel.empty()) continue;

        if (order == CoverMirrorOrder::JsDelivr) {
            appendUnique(out, fj + rel);
            appendUnique(out, cj + rel);
            appendUnique(out, gh + rel);
            appendUnique(out, gl + rel);
        } else if (order == CoverMirrorOrder::GitLab) {
            appendUnique(out, gl + rel);
            appendUnique(out, gh + rel);
            appendUnique(out, fj + rel);
            appendUnique(out, cj + rel);
        } else if (order == CoverMirrorOrder::GitHub) {
            appendUnique(out, gh + rel);
            appendUnique(out, gl + rel);
            appendUnique(out, fj + rel);
            appendUnique(out, cj + rel);
        } else {
            appendUnique(out, url);
            if (url.rfind(gl, 0) == 0) {
                appendUnique(out, gh + rel);
                appendUnique(out, fj + rel);
                appendUnique(out, cj + rel);
            } else {
                appendUnique(out, gl + rel);
                appendUnique(out, fj + rel);
                appendUnique(out, cj + rel);
                appendUnique(out, gh + rel);
            }
        }
        return out;
    }

    // Generic raw.githubusercontent.com image fallback via jsDelivr
    constexpr std::string_view kRawPrefix = "https://raw.githubusercontent.com/";
    if (url.rfind(kRawPrefix, 0) == 0) {
        std::string rest = url.substr(kRawPrefix.size());
        const size_t s1 = rest.find('/');
        const size_t s2 = (s1 != std::string::npos) ? rest.find('/', s1 + 1) : std::string::npos;
        if (s2 != std::string::npos) {
            const std::string owner = rest.substr(0, s1);
            const std::string repo = rest.substr(s1 + 1, s2 - (s1 + 1));
            std::string tail = rest.substr(s2 + 1);
            constexpr std::string_view kRefsHeads = "refs/heads/";
            if (tail.rfind(kRefsHeads, 0) == 0) tail = tail.substr(kRefsHeads.size());
            const size_t s3 = tail.find('/');
            if (s3 != std::string::npos && s3 > 0 && s3 + 1 < tail.size()) {
                const std::string slug = owner + "/" + repo + "@" + tail.substr(0, s3) + "/" + tail.substr(s3 + 1);
                const std::string fj = "https://fastly.jsdelivr.net/gh/" + slug;
                const std::string cj = "https://cdn.jsdelivr.net/gh/" + slug;
                if (order == CoverMirrorOrder::JsDelivr) {
                    appendUnique(out, fj);
                    appendUnique(out, cj);
                    appendUnique(out, url);
                } else {
                    appendUnique(out, url);
                    appendUnique(out, fj);
                    appendUnique(out, cj);
                }
            }
        }
    }

    constexpr std::string_view kFortheusersPrefix = "https://switch.cdn.fortheusers.org/";
    if (url.rfind(kFortheusersPrefix, 0) == 0 && url.size() > kFortheusersPrefix.size()) {
        const std::string rel = url.substr(kFortheusersPrefix.size());
        const std::string encoded = urlEncodeForQuery(url);
        appendUnique(out, url);
        appendUnique(out, "https://external-content.duckduckgo.com/iu/?u=" + encoded);
        appendUnique(out, "http://wsrv.nl/?url=" + encoded + "&output=png");
        appendUnique(out, "https://switchbru.com/appstore/" + rel);
    }

    return out;
}

inline std::vector<std::string> catalogCoverFallbacks(const std::string& url, bool preferJsDelivr = false) {
    return catalogCoverFallbacks(url, preferJsDelivr ? CoverMirrorOrder::JsDelivr : CoverMirrorOrder::Default);
}

inline std::string catalogCoverFallback(const std::string& url) {
    struct MirrorPair {
        const char* a;
        const char* b;
    };
    static constexpr MirrorPair kPairs[] = {
        {
            "https://gitlab.com/i3sey/catalog-data/-/raw/main/covers/switch/",
            "https://raw.githubusercontent.com/Langegen/switch-game-collection/main/covers/"
        },
        {
            "https://gitlab.com/i3sey/catalog-data/-/raw/main/retro/covers/",
            "https://raw.githubusercontent.com/Langegen/console-games/main/covers/"
        },
    };

    for (const auto& pair : kPairs) {
        const std::string a(pair.a);
        const std::string b(pair.b);
        if (url.rfind(a, 0) == 0 && url.size() > a.size()) {
            return b + url.substr(a.size());
        }
        if (url.rfind(b, 0) == 0 && url.size() > b.size()) {
            return a + url.substr(b.size());
        }
    }
    return "";
}

class NotFoundUrlCache {
public:
    static constexpr size_t kMaxEntries = 512;

    bool contains(const std::string& url) const {
        if (url.empty()) return false;
        std::lock_guard<std::mutex> lock(mtx_);
        return set_.find(url) != set_.end();
    }

    void insert(const std::string& url) {
        if (url.empty()) return;
        std::lock_guard<std::mutex> lock(mtx_);
        if (set_.find(url) != set_.end()) return;
        while (order_.size() >= kMaxEntries) {
            set_.erase(order_.front());
            order_.pop_front();
        }
        order_.push_back(url);
        set_.insert(order_.back());
    }

    size_t size() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return set_.size();
    }

private:
    mutable std::mutex mtx_;
    std::unordered_set<std::string> set_;
    std::deque<std::string> order_;
};

// Matches CURLE_COULDNT_RESOLVE_HOST (6), CURLE_SSL_CONNECT_ERROR (35),
// CURLE_PEER_FAILED_VERIFICATION (60), CURLE_FILESIZE_EXCEEDED (63),
// CURLE_SSL_CACERT_BADFILE (77).
inline bool isNonTransientImageCurlError(int curlCode) {
    return curlCode == 6 || curlCode == 35 || curlCode == 60 || curlCode == 63 || curlCode == 77;
}

static constexpr size_t kMaxImagePayloadBytes = 12ULL * 1024ULL * 1024ULL;
static constexpr int kMaxImageDecodeDimension = 8192;
static constexpr uint64_t kMaxImageDecodePixels = 20000000ULL;

struct ImageTargetSize {
    int width = 0;
    int height = 0;
    bool needsResize = false;
};

inline bool isImageDimensionsSafeToDecode(int w, int h) {
    return w > 0 && h > 0 &&
           w <= kMaxImageDecodeDimension && h <= kMaxImageDecodeDimension &&
           static_cast<uint64_t>(w) * static_cast<uint64_t>(h) <= kMaxImageDecodePixels;
}

inline ImageTargetSize computeImageTargetSize(int srcW, int srcH, bool fullSize) {
    if (srcW <= 0 || srcH <= 0) return {0, 0, false};
    const int maxW = fullSize ? 1920 : 256;
    const int maxH = fullSize ? 1080 : 256;
    if (srcW <= maxW && srcH <= maxH) {
        return {srcW, srcH, false};
    }
    const float scale = std::min(static_cast<float>(maxW) / static_cast<float>(srcW),
                                 static_cast<float>(maxH) / static_cast<float>(srcH));
    const int dstW = std::max(1, static_cast<int>(srcW * scale + 0.5f));
    const int dstH = std::max(1, static_cast<int>(srcH * scale + 0.5f));
    return {dstW, dstH, dstW < srcW || dstH < srcH};
}

inline bool isImageProxyUrl(std::string_view url) {
    return url.find("://wsrv.nl/") != std::string_view::npos ||
           url.find("://images.weserv.nl/") != std::string_view::npos ||
           url.find("://external-content.duckduckgo.com/iu/") != std::string_view::npos;
}

inline bool shouldSkipFallbackForHttpStatus(std::string_view failedUrl, int statusCode,
                                            std::string_view candidateUrl) {
    return (statusCode == 404 || statusCode == 410) &&
           !isImageProxyUrl(failedUrl) &&
           isImageProxyUrl(candidateUrl);
}

inline std::string normalizeImageUrl(const std::string& url) {
    if (url.empty()) return "";
    size_t start = url.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = url.find_last_not_of(" \t\r\n");
    std::string norm = url.substr(start, end - start + 1);

    if (norm.find("fastpic.") != std::string::npos) {
        if (norm.rfind("https://", 0) == 0) {
            norm.replace(0, 5, "http");
        }
        size_t ruPos = norm.find("fastpic.ru");
        if (ruPos != std::string::npos) {
            norm.replace(ruPos, 10, "fastpic.org");
        }
    }
    if (norm.rfind("https://", 0) == 0 &&
        (norm.find("imagebam.com") != std::string::npos ||
         norm.find("vfl.ru") != std::string::npos ||
         norm.find("vfl.photos") != std::string::npos)) {
        norm.replace(0, 5, "http");
    }
    // wsrv.nl (eShop screenshot proxy) serves an ECDSA-only certificate that the
    // Switch ssl service fails to handshake with ("SSL connect error" on every
    // fetch). The same images are served over plain HTTP without a redirect.
    if (norm.rfind("https://wsrv.nl/", 0) == 0 || norm.rfind("https://images.weserv.nl/", 0) == 0) {
        norm.replace(0, 5, "http");
    }
    // Steam CDN subdomains: rewrite shared.cloudflare/akamai/fastly directly to shared.steamstatic.com
    // to eliminate 301 redirects and duplicate TLS handshakes for ~2,700 PC game covers!
    if (norm.find(".steamstatic.com") != std::string::npos) {
        size_t proto = norm.find("://");
        size_t p = norm.find(".steamstatic.com");
        if (proto != std::string::npos && p != std::string::npos) {
            norm = norm.substr(0, proto + 3) + "shared.steamstatic.com" + norm.substr(p + 16);
        }
    }
    return norm;
}

inline std::string imageProxyFallback(const std::string& url) {
    if (url.find("://wsrv.nl/") == std::string::npos &&
        url.find("://images.weserv.nl/") == std::string::npos) return "";
    size_t p = url.find("url=");
    if (p == std::string::npos) return "";
    p += 4;
    size_t e = url.find('&', p);
    std::string inner = url.substr(p, e == std::string::npos ? std::string::npos : e - p);
    if (inner.empty()) return "";
    if (inner.rfind("http://", 0) != 0 && inner.rfind("https://", 0) != 0 && inner.rfind("http%3A", 0) != 0 &&
        inner.rfind("https%3A", 0) != 0) {
        inner = "https://" + inner;   // weserv accepts scheme-less url=
    }
    return "https://external-content.duckduckgo.com/iu/?u=" + inner;
}

inline std::vector<std::string> getOriginalImageUrls(const std::string& url) {
    std::string original = normalizeImageUrl(url);
    if (original.empty()) return {};

    auto appendUnique = [](std::vector<std::string>& out, const std::string& candidate) {
        if (!candidate.empty() && std::find(out.begin(), out.end(), candidate) == out.end()) {
            out.push_back(candidate);
        }
    };
    auto endsWithCi = [](std::string_view s, std::string_view suffix) {
        if (s.size() < suffix.size()) return false;
        const size_t offset = s.size() - suffix.size();
        for (size_t i = 0; i < suffix.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(s[offset + i])) !=
                std::tolower(static_cast<unsigned char>(suffix[i]))) {
                return false;
            }
        }
        return true;
    };

    std::vector<std::string> out;

    // FastPic
    size_t fpThumb = original.find("/thumb/");
    if (fpThumb != std::string::npos && (original.find("fastpic.") != std::string::npos)) {
        original.replace(fpThumb, 7, "/big/");
        if (endsWithCi(original, ".jpeg")) {
            const std::string base = original.substr(0, original.size() - 5);
            appendUnique(out, base + ".jpg");
            appendUnique(out, base + ".png");
            appendUnique(out, base + ".jpeg");
        } else if (endsWithCi(original, ".jpg")) {
            const std::string base = original.substr(0, original.size() - 4);
            appendUnique(out, original);
            appendUnique(out, base + ".png");
            appendUnique(out, base + ".jpeg");
        } else {
            appendUnique(out, original);
        }
        return out;
    }

    // ImageBan
    size_t ibThumb = original.find("/thumbs/");
    if (ibThumb != std::string::npos && (original.find("imageban.ru") != std::string::npos ||
                                         original.find("imageban.co") != std::string::npos ||
                                         original.find("imageban.net") != std::string::npos)) {
        original.replace(ibThumb, 8, "/out/");
        const size_t datePos = ibThumb + 5;
        auto isDigitAt = [&original](size_t idx) {
            return std::isdigit(static_cast<unsigned char>(original[idx])) != 0;
        };
        if (datePos + 10 < original.size() &&
            isDigitAt(datePos + 0) && isDigitAt(datePos + 1) && isDigitAt(datePos + 2) && isDigitAt(datePos + 3) &&
            original[datePos + 4] == '.' &&
            isDigitAt(datePos + 5) && isDigitAt(datePos + 6) &&
            original[datePos + 7] == '.' &&
            isDigitAt(datePos + 8) && isDigitAt(datePos + 9) &&
            original[datePos + 10] == '/') {
            original[datePos + 4] = '/';
            original[datePos + 7] = '/';
        }
        appendUnique(out, original);
        if (endsWithCi(original, ".jpg")) {
            const std::string base = original.substr(0, original.size() - 4);
            appendUnique(out, base + ".png");
        } else if (endsWithCi(original, ".jpeg")) {
            const std::string base = original.substr(0, original.size() - 5);
            appendUnique(out, base + ".jpg");
            appendUnique(out, base + ".png");
        }
        return out;
    }

    // VFL
    if (original.find("vfl.ru") != std::string::npos || original.find("vfl.photos") != std::string::npos) {
        const size_t qPos = original.find_first_of("?#");
        const size_t pathEnd = (qPos == std::string::npos) ? original.size() : qPos;
        if (pathEnd > 0) {
            const size_t slashPos = original.rfind('/', pathEnd - 1);
            const size_t dotPos = original.rfind('.', pathEnd - 1);
            const size_t nameStart = (slashPos == std::string::npos) ? 0 : slashPos + 1;
            if (dotPos != std::string::npos && dotPos >= nameStart + 2) {
                if (original.compare(dotPos - 2, 2, "_s") == 0 ||
                    original.compare(dotPos - 2, 2, "_m") == 0) {
                    original.erase(dotPos - 2, 2);
                }
            }
        }
        appendUnique(out, original);
        return out;
    }

    // ImgBox
    if (original.find("thumbs.imgbox.com") != std::string::npos) {
        size_t hostPos = original.find("thumbs.imgbox.com");
        original.replace(hostPos, 17, "images.imgbox.com");
        size_t tPos = original.rfind("_t.");
        if (tPos != std::string::npos) {
            original.replace(tPos, 3, "_o.");
        }
        appendUnique(out, original);
        return out;
    }
    if (original.find("://t") != std::string::npos && original.find(".imgbox.com") != std::string::npos) {
        size_t tPos = original.find("://t");
        if (tPos != std::string::npos) {
            original.replace(tPos + 3, 1, "images");
        }
        size_t sPos = original.rfind("_t.");
        if (sPos != std::string::npos) {
            original.replace(sPos, 3, "_o.");
        }
        appendUnique(out, original);
        return out;
    }

    // LostPic
    size_t lpThumb = original.find("/thumbs/");
    if (lpThumb != std::string::npos && original.find("lostpic.net") != std::string::npos) {
        original.replace(lpThumb, 8, "/orig/");
        appendUnique(out, original);
        return out;
    }

    // PostImages
    if (original.find("thumbs.postimg.cc") != std::string::npos) {
        size_t hostPos = original.find("thumbs.postimg.cc");
        original.replace(hostPos, 17, "i.postimg.cc");
        appendUnique(out, original);
        return out;
    }
    if (original.find("thumbs.postimg.org") != std::string::npos) {
        size_t hostPos = original.find("thumbs.postimg.org");
        original.replace(hostPos, 18, "i.postimg.org");
        appendUnique(out, original);
        return out;
    }
    if (original.find("://t") != std::string::npos && original.find(".postimg.cc") != std::string::npos) {
        size_t tPos = original.find("://t");
        if (tPos != std::string::npos) {
            original.replace(tPos + 3, 1, "i");
        }
        appendUnique(out, original);
        return out;
    }

    // PixHost
    if (original.find("pixhost.to/thumbs/") != std::string::npos) {
        size_t tPos = original.find("://t");
        if (tPos != std::string::npos) {
            original.replace(tPos + 3, 1, "img");
        }
        size_t thumbsPos = original.find("/thumbs/");
        if (thumbsPos != std::string::npos) {
            original.replace(thumbsPos, 8, "/images/");
        }
        appendUnique(out, original);
        return out;
    }

    // Radikal
    if (original.find("radikal.host/t/") != std::string::npos) {
        size_t rPos = original.find("radikal.host/t/");
        original.replace(rPos, 15, "radikal.host/i/");
        appendUnique(out, original);
        return out;
    }
    if (original.find("radikal.cloud/t/") != std::string::npos) {
        size_t rPos = original.find("radikal.cloud/t/");
        original.replace(rPos, 16, "radikal.cloud/i/");
        appendUnique(out, original);
        return out;
    }

    appendUnique(out, original);
    return out;
}

inline std::string getOriginalImageUrl(const std::string& url) {
    auto urls = getOriginalImageUrls(url);
    return urls.empty() ? std::string() : urls.front();
}

inline bool isPermanentImageHttpFailure(int statusCode) {
    return statusCode == 400 || statusCode == 404 || statusCode == 410;
}

inline bool isHostLevelImageHttpFailure(int statusCode) {
    return statusCode == 403 || statusCode == 502 || statusCode == 504;
}

inline bool shouldSuppressImageErrorBody(int statusCode) {
    return statusCode == 400 || statusCode == 404 || statusCode == 410;
}

inline bool shouldImmediatelyFallbackImageHttp(int statusCode) {
    return statusCode == 0 || statusCode == 400 || statusCode == 404 ||
           statusCode == 410 || statusCode == 429 || statusCode == 503;
}

class HostCooldownTracker {
public:
    using Clock = std::chrono::steady_clock;

    static constexpr int kHardCooldownThreshold = 3;
    static constexpr int kHardCooldownSec = 3600;
    static constexpr int kSoftDecayMinutes = 5;

    struct HostCooldownEntry {
        Clock::time_point until{};
        Clock::time_point lastFailAt{};
        int consecutiveFails = 0;
        int rateLimitFails = 0;
        bool rateLimited = false;
    };

    struct FailResult {
        int cooldownSec = 0;
        int consecutiveFails = 0;
    };

    bool isInCooldown(const std::string& host,
                      Clock::time_point now,
                      bool& isHardCooldown,
                      Clock::time_point& until) {
        isHardCooldown = false;
        if (host.empty()) return false;
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = hosts_.find(host);
        if (it == hosts_.end()) return false;
        if (now < it->second.until) {
            isHardCooldown = (!it->second.rateLimited && it->second.consecutiveFails >= kHardCooldownThreshold);
            until = it->second.until;
            return true;
        }
        // Keep soft-failed entries across their 2-3s cooldown so subsequent failures
        // escalate to the 1h hard ban; erase only after rate-limit, expired hard ban,
        // or >= 5 minutes of no further failures.
        if (it->second.rateLimited ||
            it->second.consecutiveFails >= kHardCooldownThreshold ||
            (now - it->second.lastFailAt) >= std::chrono::minutes(kSoftDecayMinutes)) {
            hosts_.erase(it);
        }
        return false;
    }

    FailResult markFailed(const std::string& host, Clock::time_point now = Clock::now()) {
        if (host.empty()) return {};
        std::lock_guard<std::mutex> lock(mtx_);
        auto& entry = hosts_[host];
        // Coalesce concurrent worker failures from the same wave while an active
        // non-rate-limited cooldown is still running so 4 simultaneous fetches
        // cannot jump straight to a 1-hour hard ban on a single network blip.
        if (!entry.rateLimited && entry.consecutiveFails > 0 && now < entry.until) {
            const int remainingSec = std::max(
                1, static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(entry.until - now).count()));
            return { remainingSec, entry.consecutiveFails };
        }
        entry.rateLimited = false;
        entry.lastFailAt = now;
        entry.consecutiveFails++;
        int cooldownSec = 2;
        if (entry.consecutiveFails == 2) {
            cooldownSec = 3;
        } else if (entry.consecutiveFails >= kHardCooldownThreshold) {
            cooldownSec = kHardCooldownSec;
        }
        entry.until = now + std::chrono::seconds(cooldownSec);
        return { cooldownSec, entry.consecutiveFails };
    }

    std::pair<int, int> markRateLimited(const std::string& host, int retryAfterSec,
                                        Clock::time_point now = Clock::now()) {
        if (host.empty()) return { 0, 0 };
        std::lock_guard<std::mutex> lock(mtx_);
        auto& entry = hosts_[host];
        entry.rateLimited = true;
        entry.lastFailAt = now;
        entry.rateLimitFails++;
        int cooldownSec = computeRateLimitCooldownSec(entry.rateLimitFails, retryAfterSec);
        entry.until = now + std::chrono::seconds(cooldownSec);
        return { cooldownSec, entry.rateLimitFails };
    }

    void markSuccess(const std::string& host) {
        if (host.empty()) return;
        std::lock_guard<std::mutex> lock(mtx_);
        hosts_.erase(host);
    }

    void clear() {
        std::lock_guard<std::mutex> lock(mtx_);
        hosts_.clear();
    }

private:
    std::mutex mtx_;
    std::unordered_map<std::string, HostCooldownEntry> hosts_;
};

inline bool containsCaseInsensitive(std::string_view hay, std::string_view needle) {
    if (needle.empty() || hay.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(hay[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

inline bool endsWithCaseInsensitive(std::string_view s, std::string_view suffix) {
    if (s.size() < suffix.size()) return false;
    const size_t off = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

inline bool shouldCooldownHostOnInvalidImagePayload(std::string_view body) {
    size_t start = 0;
    while (start < body.size() && std::isspace(static_cast<unsigned char>(body[start]))) {
        ++start;
    }
    if (start < body.size() && body[start] == '<') {
        return true;
    }
    const std::string_view sample = body.substr(0, std::min<size_t>(body.size(), 4096));
    return containsCaseInsensitive(sample, "<html") ||
           containsCaseInsensitive(sample, "<!doctype") ||
           containsCaseInsensitive(sample, "<title") ||
           containsCaseInsensitive(sample, "cloudflare") ||
           containsCaseInsensitive(sample, "just a moment") ||
           containsCaseInsensitive(sample, "attention required") ||
           containsCaseInsensitive(sample, "access denied");
}

inline bool isLikelyGitSymlinkPayload(std::string_view body) {
    if (body.empty() || body.size() > 256) return false;
    if (body.find('\0') != std::string_view::npos) return false;
    if (body.find('<') != std::string_view::npos) return false;
    size_t b = 0;
    size_t e = body.size();
    while (b < e && std::isspace(static_cast<unsigned char>(body[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(body[e - 1]))) --e;
    if (b >= e) return false;
    const std::string_view trimmed = body.substr(b, e - b);
    return endsWithCaseInsensitive(trimmed, ".png") ||
           endsWithCaseInsensitive(trimmed, ".jpg") ||
           endsWithCaseInsensitive(trimmed, ".jpeg") ||
           endsWithCaseInsensitive(trimmed, ".webp");
}

} // namespace net
