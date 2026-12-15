#include <list>
#include <string>
#include <unordered_map>

struct NVGcontext {};
inline void nvgDeleteImage(NVGcontext*, int) {}

namespace brls {
struct FakeEvent {
    template <typename F>
    void subscribe(F) {}
};
struct Application {
    static NVGcontext* getNVGContext() { return nullptr; }
    static FakeEvent* getWindowSizeChangedEvent() { static FakeEvent e; return &e; }
    static FakeEvent* getExitEvent() { static FakeEvent e; return &e; }
};
} // namespace brls

#include "../_external/borealis/library/include/borealis/core/cache_helper.hpp"
#include "catalog/catalog_fallback.hpp"
#include "net/image_policy.hpp"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <iostream>
#include <sstream>

namespace util {
void logLine(const std::string&) {}
}

namespace {

bool versionLess(const std::string& a, const std::string& b) {
    std::istringstream sa(a), sb(b);
    std::string pa, pb;
    while (true) {
        bool ha = static_cast<bool>(std::getline(sa, pa, '.'));
        bool hb = static_cast<bool>(std::getline(sb, pb, '.'));
        if (!ha && !hb) return false;
        if (!ha) return true;
        if (!hb) return false;
        bool na = !pa.empty() && std::all_of(pa.begin(), pa.end(), ::isdigit);
        bool nb = !pb.empty() && std::all_of(pb.begin(), pb.end(), ::isdigit);
        if (na && nb) {
            long va = std::stol(pa), vb = std::stol(pb);
            if (va != vb) return va < vb;
        } else if (pa != pb) {
            return pa < pb;
        }
    }
}

std::string normalizeReleaseTag(const std::string& id, std::string tag) {
    if (tag.empty()) return tag;
    if (id == "autorun") {
        size_t start = 0;
        for (size_t i = 0; i + 1 < tag.size(); ++i) {
            if ((tag[i] == 'v' || tag[i] == 'V') && std::isdigit(static_cast<unsigned char>(tag[i + 1]))) {
                start = i + 1;
                break;
            }
        }
        std::string out, num;
        for (size_t i = start; i <= tag.size(); ++i) {
            if (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) {
                num += tag[i];
            } else if (!num.empty()) {
                if (!out.empty()) out += '.';
                out += num;
                num.clear();
            }
        }
        if (!out.empty()) return out;
    }
    if (tag[0] == 'v' || tag[0] == 'V') tag = tag.substr(1);
    return tag;
}

} // namespace

int main() {
    // 1. LRUCache::remove underflow regression test:
    // Calling remove() more times than get() must clamp count at 0 so the entry can still be evicted.
    {
        brls::LRUCache<std::string, int> cache(2, 0);
        cache.set("k1", 101); // count = 1
        cache.remove(101);    // count = 0
        cache.remove(101);    // must stay 0 (previously underflowed size_t to SIZE_MAX)
        cache.remove(101);    // must stay 0

        cache.set("k2", 102); // size becomes 2
        cache.set("k3", 103); // size becomes 3 (deleteCache(0) runs first)
        cache.set("k4", 104); // deleteCache(1) evicts backmost count==0 entry -> k1

        assert(cache.get("k1") == 0);
        assert(cache.get("k2") == 102);
        assert(cache.get("k3") == 103);
        assert(cache.get("k4") == 104);
    }

    // 2. Autorun release tag normalization & version comparison:
    {
        std::string v3 = normalizeReleaseTag("autorun", "autorun_release_V3_2026-10-16");
        std::string v4 = normalizeReleaseTag("autorun", "autorun_release_V4_2026-11-01");
        assert(v3 == "3.2026.10.16");
        assert(v4 == "4.2026.11.01");
        assert(versionLess(v3, v4));
        assert(!versionLess(v4, v3));
        assert(!versionLess(v3, v3));
    }

    // 3. Updated emulator version checks:
    {
        assert(versionLess("0.8.0", "0.8.2"));
        assert(versionLess("1.2.0", "1.5.1"));
        assert(versionLess("1.1.3", "1.3.4"));
    }

    // 4. Fortheusers catalog/package/manifest fallback URLs:
    {
        auto repoUrls = catalog::getFortheusersFallbackUrls("https://switch.cdn.fortheusers.org/repo.json");
        assert(repoUrls.size() == 4);
        assert(repoUrls[0] == "https://switch.cdn.fortheusers.org/repo.json");
        assert(repoUrls[1] == "https://switchbru.com/appstore/repo.json");
        assert(repoUrls[2] == "https://fastly.jsdelivr.net/gh/Langegen/switch-game-collection@main/homebrew/repo.json");
        assert(repoUrls[3] == "https://raw.githubusercontent.com/Langegen/switch-game-collection/main/homebrew/repo.json");

        auto zipUrls = catalog::getFortheusersFallbackUrls("https://switch.cdn.fortheusers.org/packages/jksv/jksv.zip");
        assert(zipUrls.size() == 2);
        assert(zipUrls[0] == "https://switch.cdn.fortheusers.org/packages/jksv/jksv.zip");
        assert(zipUrls[1] == "https://switchbru.com/appstore/packages/jksv/jksv.zip");

        auto sbUrls = catalog::getFortheusersFallbackUrls("https://switchbru.com/appstore/repo.json");
        assert(sbUrls.size() == 2);
        assert(sbUrls[0] == "https://switchbru.com/appstore/repo.json");
        assert(sbUrls[1] == "https://switch.cdn.fortheusers.org/repo.json");

        auto otherUrls = catalog::getFortheusersFallbackUrls("https://example.org/file.bin");
        assert(otherUrls.size() == 1 && otherUrls[0] == "https://example.org/file.bin");
    }

    // 5. Fortheusers cover fallback chain (DDG -> http wsrv.nl -> switchbru):
    {
        const std::string iconUrl = "https://switch.cdn.fortheusers.org/packages/DBI/icon.png";
        auto covers = net::catalogCoverFallbacks(iconUrl);
        assert(covers.size() == 4);
        assert(covers[0] == iconUrl);
        assert(covers[1] == "https://external-content.duckduckgo.com/iu/?u=https%3A%2F%2Fswitch.cdn.fortheusers.org%2Fpackages%2FDBI%2Ficon.png");
        assert(covers[2] == "http://wsrv.nl/?url=https%3A%2F%2Fswitch.cdn.fortheusers.org%2Fpackages%2FDBI%2Ficon.png&output=png");
        assert(covers[3] == "https://switchbru.com/appstore/packages/DBI/icon.png");
    }

    std::cout << "test_fixes_v231: ALL PASSED\n";
    return 0;
}
