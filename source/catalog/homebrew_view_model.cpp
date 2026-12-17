#include "homebrew_view_model.hpp"
#include "search_matcher.hpp"
#include "../utils/metadata_locale.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace homebrew {

namespace {

std::string lower(std::string s) {
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string lowerUtf8(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char>(std::tolower(c)));
            ++i;
        } else if (c == 0xD0 && i + 1 < s.size()) {
            unsigned char c2 = static_cast<unsigned char>(s[i + 1]);
            if (c2 == 0x81) {
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(0x91));
            } else if (c2 >= 0x90 && c2 <= 0x9F) {
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(c2 + 0x20));
            } else if (c2 >= 0xA0 && c2 <= 0xAF) {
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(c2 - 0x20));
            } else {
                out.push_back(s[i]);
                out.push_back(s[i + 1]);
            }
            i += 2;
        } else {
            out.push_back(s[i]);
            ++i;
        }
    }
    return out;
}

const Installed* lookup(const InstalledMap& m, const std::string& name) {
    auto it = m.find(lower(name));
    return it == m.end() ? nullptr : &it->second;
}

catalog::search::SearchMatchResult evaluatePackageMatch(const Package& p,
                                                        const catalog::search::PreparedSearchQuery& pq,
                                                        const std::string& lowerUtf8Query) {
    using namespace catalog::search;
    if (pq.norm.spaced.empty() && lowerUtf8Query.empty()) {
        return {SearchMatchTier::Exact, 1000};
    }

    SearchMatchResult best;
    auto takeBetter = [&](const SearchMatchResult& cand) {
        if (cand.tier == SearchMatchTier::None) return;
        if (best.tier == SearchMatchTier::None ||
            (cand.tier == SearchMatchTier::Exact && best.tier != SearchMatchTier::Exact) ||
            (cand.tier == best.tier && cand.score > best.score)) {
            best = cand;
        }
    };

    if (!pq.norm.spaced.empty()) {
        takeBetter(evaluateTextMatch(p.title, pq));
        takeBetter(evaluateTextMatch(p.name, pq));
    }

    if (best.tier == SearchMatchTier::Exact) {
        return best;
    }

    auto hasFieldMatch = [&](const std::string& s) {
        if (s.empty()) return false;
        if (!lowerUtf8Query.empty() && lowerUtf8(s).find(lowerUtf8Query) != std::string::npos) {
            return true;
        }
        return !pq.norm.spaced.empty() && matchesExactSubstringOnly(s, pq);
    };

    if (hasFieldMatch(p.author) || hasFieldMatch(p.description)) {
        return {SearchMatchTier::Exact, 600};
    }
    for (const auto& d : p.description_i18n) {
        if (hasFieldMatch(d.second)) {
            return {SearchMatchTier::Exact, 600};
        }
    }

    return best;
}

}  // namespace

bool inCategory(const Package& pkg, Category c, Status status) {
    const std::string cat = lower(pkg.category);
    switch (c) {
        case Category::All: return true;
        case Category::Games: return cat == "game";
        case Category::Emulators: return cat == "emu";
        case Category::Themes: return cat == "theme";
        case Category::Overlays: return (pkg.kinds & KindOverlay) != 0;
        case Category::Sysmodules: return (pkg.kinds & KindSysmodule) != 0;
        case Category::Installed: return status != Status::NotInstalled;
        case Category::Apps:
            // Tools: not a game, emulator or theme, and something to launch (or kinds unknown).
            return cat != "game" && cat != "emu" && cat != "theme" && ((pkg.kinds & KindApp) != 0 || pkg.kinds == 0);
        case Category::Count: break;
    }
    return false;
}

std::vector<ViewItem> buildView(const PackageList& pkgs, const InstalledMap& installed, Category c, SortMode sort,
                                const std::string& query, const std::string& today) {
    std::string trimmed = query;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.pop_back();
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) trimmed.erase(trimmed.begin());

    const auto& pq = catalog::search::preparedSearchQuery(trimmed);
    const std::string lowerUtf8Query = lowerUtf8(trimmed);
    const bool hasQuery = !trimmed.empty() && (!pq.norm.spaced.empty() || !lowerUtf8Query.empty());

    struct ScoredItem {
        ViewItem item;
        int score = 0;
        std::string tieKey;
    };
    std::vector<ScoredItem> exactItems;
    std::vector<ScoredItem> similarItems;

    for (const Package& p : pkgs) {
        const Installed* in = lookup(installed, p.name);
        const Status st = in ? statusFor(p, *in) : Status::NotInstalled;
        if (!inCategory(p, c, st)) continue;

        catalog::search::SearchMatchResult match;
        if (hasQuery) {
            match = evaluatePackageMatch(p, pq, lowerUtf8Query);
            if (match.tier == catalog::search::SearchMatchTier::None) continue;
        }

        ViewItem it;
        it.pkg = &p;
        it.status = st;
        it.untracked = in && in->untracked;
        it.is_new = isNew(p, today);
        it.is_similar = (match.tier == catalog::search::SearchMatchTier::Similar);

        if (it.is_similar) {
            similarItems.push_back({it, match.score, lower(p.title)});
        } else {
            exactItems.push_back({it, match.score, lower(p.title)});
        }
    }

    auto cmpItems = [&](const ViewItem& a, const ViewItem& b) {
        auto by_name = [](const ViewItem& x, const ViewItem& y) { return lower(x.pkg->title) < lower(y.pkg->title); };
        auto by_updated = [&](const ViewItem& x, const ViewItem& y) {
            if (x.pkg->updated != y.pkg->updated) return x.pkg->updated > y.pkg->updated;
            return by_name(x, y);
        };
        if (c == Category::Installed) {
            const bool ua = a.status == Status::UpdateAvailable, ub = b.status == Status::UpdateAvailable;
            if (ua != ub) return ua;
            return by_name(a, b);
        }
        switch (sort) {
            case SortMode::Popular:
                if (a.pkg->downloads != b.pkg->downloads) return a.pkg->downloads > b.pkg->downloads;
                return by_updated(a, b);
            case SortMode::Updated: return by_updated(a, b);
            case SortMode::Size:
                if (a.pkg->download_bytes != b.pkg->download_bytes) return a.pkg->download_bytes > b.pkg->download_bytes;
                return by_name(a, b);
            case SortMode::Name:
            case SortMode::Count: break;
        }
        return by_name(a, b);
    };

    if (hasQuery) {
        std::stable_sort(exactItems.begin(), exactItems.end(), [&](const ScoredItem& a, const ScoredItem& b) {
            if (c == Category::Installed) {
                const bool ua = a.item.status == Status::UpdateAvailable;
                const bool ub = b.item.status == Status::UpdateAvailable;
                if (ua != ub) return ua;
            }
            if (a.score != b.score) return a.score > b.score;
            return cmpItems(a.item, b.item);
        });
        catalog::search::finalizeSimilarMatches(
            similarItems,
            [](const ScoredItem& s) { return s.score; },
            [](const ScoredItem& s) -> const std::string& { return s.tieKey; });
    } else {
        std::stable_sort(exactItems.begin(), exactItems.end(), [&](const ScoredItem& a, const ScoredItem& b) {
            return cmpItems(a.item, b.item);
        });
    }

    std::vector<ViewItem> out;
    out.reserve(exactItems.size() + similarItems.size());
    for (auto& e : exactItems) out.push_back(std::move(e.item));
    for (auto& s : similarItems) out.push_back(std::move(s.item));
    return out;
}

std::array<int, kCategoryCount> countByCategory(const PackageList& pkgs, const InstalledMap& installed) {
    std::array<int, kCategoryCount> n{};
    for (const Package& p : pkgs) {
        const Installed* in = lookup(installed, p.name);
        const Status st = in ? statusFor(p, *in) : Status::NotInstalled;
        for (size_t i = 0; i < kCategoryCount; ++i)
            if (inCategory(p, static_cast<Category>(i), st)) ++n[i];
    }
    return n;
}

std::string displayDescription(const Package& pkg, const std::string& locale) {
    return util::localizedMetadataText(pkg.description_i18n, locale, pkg.description);
}

std::string formatSize(int64_t bytes, const std::array<std::string, 4>& units) {
    if (bytes <= 0) return "";
    double v = static_cast<double>(bytes);
    size_t u = 0;
    while (v >= 1024.0 && u < 3) {
        v /= 1024.0;
        ++u;
    }
    char buf[48];
    if (u == 0 || v >= 100.0) std::snprintf(buf, sizeof(buf), "%.0f", v);
    else std::snprintf(buf, sizeof(buf), "%.1f", v);
    return std::string(buf) + " " + units[u];
}

std::string plainText(const std::string& md) {
    std::string out;
    size_t pos = 0;
    while (pos <= md.size()) {
        size_t end = md.find('\n', pos);
        if (end == std::string::npos) end = md.size();
        std::string line = md.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        // Leading spaces kept as they are; the mark after them is what counts.
        size_t lead = 0;
        while (lead < line.size() && line[lead] == ' ') ++lead;
        std::string body = line.substr(lead);
        if (!body.empty() && body[0] == '#') {
            size_t h = 0;
            while (h < body.size() && body[h] == '#') ++h;
            body = body.substr(h);
            while (!body.empty() && body[0] == ' ') body.erase(0, 1);
        } else if (body.size() > 1 && (body[0] == '-' || body[0] == '*' || body[0] == '+') && body[1] == ' ') {
            body = "• " + body.substr(2);
        }

        std::string clean;
        for (size_t i = 0; i < body.size(); ++i) {
            const char c = body[i];
            if ((c == '*' || c == '_') && i + 1 < body.size() && body[i + 1] == c) {  // **bold**, __bold__
                ++i;
                continue;
            }
            if (c == '`') continue;
            if (c == '[') {  // [text](url) -> text
                const size_t close = body.find("](", i);
                const size_t paren = close == std::string::npos ? std::string::npos : body.find(')', close);
                if (close != std::string::npos && paren != std::string::npos) {
                    clean += body.substr(i + 1, close - i - 1);
                    i = paren;
                    continue;
                }
            }
            clean += c;
        }
        out += std::string(lead, ' ') + clean;
        if (end == md.size()) break;
        out += '\n';
        pos = end + 1;
    }
    // At most one empty line in a row.
    std::string squeezed;
    int newlines = 0;
    for (char c : out) {
        newlines = c == '\n' ? newlines + 1 : 0;
        if (newlines <= 2) squeezed += c;
    }
    while (!squeezed.empty() && (squeezed.back() == '\n' || squeezed.back() == ' ')) squeezed.pop_back();
    return squeezed;
}

bool isKnownLicense(const std::string& license) {
    const std::string l = lower(license);
    return !l.empty() && l != "n/a" && l != "na" && l != "none" && l != "unknown" && l != "noassertion";
}

std::string displayDate(const std::string& iso, const std::string& locale) {
    return util::formatMetadataDate(util::metadataDateFromTimestamp(iso), locale);
}

}  // namespace homebrew
