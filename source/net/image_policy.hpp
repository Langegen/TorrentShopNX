#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_set>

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

} // namespace net
