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

#include <algorithm>
#include <cassert>
#include <cctype>
#include <iostream>
#include <sstream>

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

    std::cout << "test_fixes_v231: ALL PASSED\n";
    return 0;
}
