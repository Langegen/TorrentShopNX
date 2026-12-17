#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace catalog::search {

constexpr size_t kMaxSimilarResults = 24;
constexpr int kStrongFuzzyThreshold = 350;
constexpr int kWeakPartialCutoff = 260;

enum class SearchMatchTier : uint8_t {
    None = 0,
    Exact = 1,
    Similar = 2,
};

struct SearchMatchResult {
    SearchMatchTier tier = SearchMatchTier::None;
    int score = 0;
};

struct SearchToken {
    uint16_t offset = 0;
    uint16_t length = 0;
    uint64_t charMask = 0;
    bool isStopword = false;
    uint8_t numericAlias = 0; // 1..15; 5/10 ('v'/'x') gated by multiToken in effectiveNumericAlias()
};

struct NormalizedText {
    std::u32string spaced;
    std::u32string joined;
    std::vector<SearchToken> tokens;

    void clear() {
        spaced.clear();
        joined.clear();
        tokens.clear();
    }
};

struct PreparedSearchQuery {
    std::string raw;
    std::string lowerCompact; // ASCII-lowered trimmed string without spaces for title_id checks
    NormalizedText norm;
    bool isHexLike = false;
    bool valid = false;
};

namespace detail {

inline int popcount64(uint64_t v) {
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_popcountll(v);
#else
    int c = 0;
    while (v) {
        v &= (v - 1);
        ++c;
    }
    return c;
#endif
}

inline uint32_t decodeUtf8Next(std::string_view s, size_t& i) {
    unsigned char b0 = static_cast<unsigned char>(s[i]);
    if (b0 < 0x80) {
        ++i;
        return b0;
    }
    if ((b0 & 0xE0) == 0xC0 && i + 1 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        if ((b1 & 0xC0) == 0x80) {
            i += 2;
            uint32_t cp = ((b0 & 0x1F) << 6) | (b1 & 0x3F);
            return cp >= 0x80 ? cp : 0xFFFD;
        }
    } else if ((b0 & 0xF0) == 0xE0 && i + 2 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
            i += 3;
            uint32_t cp = ((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
            return cp >= 0x800 ? cp : 0xFFFD;
        }
    } else if ((b0 & 0xF8) == 0xF0 && i + 3 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
        unsigned char b3 = static_cast<unsigned char>(s[i + 3]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
            i += 4;
            uint32_t cp = ((b0 & 0x07) << 18) | ((b1 & 0x3F) << 12) | ((b2 & 0x3F) << 6) | (b3 & 0x3F);
            return (cp >= 0x10000 && cp <= 0x10FFFF) ? cp : 0xFFFD;
        }
    }
    ++i;
    return 0xFFFD;
}

inline bool isCombiningMark(char32_t cp) {
    return (cp >= 0x0300 && cp <= 0x036F) ||
           (cp >= 0x1AB0 && cp <= 0x1AFF) ||
           (cp >= 0x1DC0 && cp <= 0x1DFF) ||
           (cp >= 0xFE20 && cp <= 0xFE2F);
}

inline bool isApostrophe(char32_t cp) {
    return cp == U'\'' || cp == 0x2019 || cp == 0x2018 || cp == U'`' || cp == 0x02BC;
}

inline bool isPunctOrSpace(char32_t cp) {
    if (cp <= 0x20) return true;
    if (cp < 0x80) {
        return !((cp >= U'a' && cp <= U'z') || (cp >= U'A' && cp <= U'Z') || (cp >= U'0' && cp <= U'9'));
    }
    if (cp == 0x00A0 || cp == 0x00AB || cp == 0x00BB || cp == 0x00B7 || cp == 0x00D7 || cp == 0x00F7) return true;
    if (cp >= 0x2000 && cp <= 0x206F) return true; // General punctuation (dashes, quotes, bullets)
    if (cp >= 0x2190 && cp <= 0x2BFF) return true; // Arrows, math, symbols
    if (cp >= 0x3000 && cp <= 0x303F) return true; // CJK symbols and punctuation
    if ((cp >= 0xFF00 && cp <= 0xFF0F) || (cp >= 0xFF1A && cp <= 0xFF20) ||
        (cp >= 0xFF3B && cp <= 0xFF40) || (cp >= 0xFF5B && cp <= 0xFF65)) {
        return true; // Fullwidth punctuation
    }
    return cp == 0xFFFD;
}

// Folds Latin-1 Supplement and Latin Extended-A into ASCII base letters; returns 0 if not mapped.
inline char32_t foldLatinExtended(char32_t cp) {
    // Latin-1 Supplement (0x00C0..0x00FF)
    if (cp >= 0x00C0 && cp <= 0x00DF) {
        if (cp <= 0x00C5) return U'a';
        if (cp == 0x00C7) return U'c';
        if (cp >= 0x00C8 && cp <= 0x00CB) return U'e';
        if (cp >= 0x00CC && cp <= 0x00CF) return U'i';
        if (cp == 0x00D0) return U'd';
        if (cp == 0x00D1) return U'n';
        if ((cp >= 0x00D2 && cp <= 0x00D6) || cp == 0x00D8) return U'o';
        if (cp >= 0x00D9 && cp <= 0x00DC) return U'u';
        if (cp == 0x00DD) return U'y';
        return 0;
    }
    if (cp >= 0x00E0 && cp <= 0x00FF) {
        if (cp <= 0x00E5) return U'a';
        if (cp == 0x00E7) return U'c';
        if (cp >= 0x00E8 && cp <= 0x00EB) return U'e';
        if (cp >= 0x00EC && cp <= 0x00EF) return U'i';
        if (cp == 0x00F0) return U'd';
        if (cp == 0x00F1) return U'n';
        if ((cp >= 0x00F2 && cp <= 0x00F6) || cp == 0x00F8) return U'o';
        if (cp >= 0x00F9 && cp <= 0x00FC) return U'u';
        if (cp == 0x00FD || cp == 0x00FF) return U'y';
        return 0;
    }
    // Latin Extended-A (0x0100..0x017F)
    if (cp >= 0x0100 && cp <= 0x017F) {
        if (cp <= 0x0105) return U'a';
        if (cp <= 0x010D) return U'c';
        if (cp <= 0x0111) return U'd';
        if (cp <= 0x011B) return U'e';
        if (cp <= 0x0123) return U'g';
        if (cp <= 0x0127) return U'h';
        if (cp <= 0x0131) return U'i';
        if (cp == 0x0134 || cp == 0x0135) return U'j';
        if (cp <= 0x0138) return U'k';
        if (cp <= 0x0142) return U'l';
        if (cp <= 0x014B) return U'n';
        if (cp <= 0x0151) return U'o';
        if (cp >= 0x0154 && cp <= 0x0159) return U'r';
        if (cp >= 0x015A && cp <= 0x0161) return U's';
        if (cp >= 0x0162 && cp <= 0x0167) return U't';
        if (cp >= 0x0168 && cp <= 0x0173) return U'u';
        if (cp == 0x0174 || cp == 0x0175) return U'w';
        if (cp >= 0x0176 && cp <= 0x0178) return U'y';
        if (cp >= 0x0179 && cp <= 0x017E) return U'z';
    }
    // Common Latin Extended-B / Macrons (Ō/ō etc. are in Ext-A, ǟ/etc. optional)
    if (cp == 0x1E9E) return U's'; // Capital sharp S handled below if needed
    return 0;
}

inline char32_t foldCodepointSingle(char32_t cp) {
    if (cp >= U'A' && cp <= U'Z') return cp + (U'a' - U'A');
    if (cp < 0x80) return cp;

    // Cyrillic А..Я -> а..я, Ё/ё -> е
    if (cp == 0x0401 || cp == 0x0451) return 0x0435;
    if (cp >= 0x0410 && cp <= 0x042F) return cp + 0x20;
    if (cp >= 0x0430 && cp <= 0x044F) return cp;
    // Ukrainian
    if (cp == 0x0406) return 0x0456; // І -> і
    if (cp == 0x0407) return 0x0457; // Ї -> ї
    if (cp == 0x0404) return 0x0454; // Є -> є
    if (cp == 0x0490) return 0x0491; // Ґ -> ґ
    if (cp == 0x0456 || cp == 0x0457 || cp == 0x0454 || cp == 0x0491) return cp;

    // Fullwidth ASCII A-Z / a-z / 0-9
    if (cp >= 0xFF21 && cp <= 0xFF3A) return U'a' + (cp - 0xFF21);
    if (cp >= 0xFF41 && cp <= 0xFF5A) return U'a' + (cp - 0xFF41);
    if (cp >= 0xFF10 && cp <= 0xFF19) return U'0' + (cp - 0xFF10);

    if (char32_t lat = foldLatinExtended(cp)) return lat;
    return cp;
}

inline uint64_t codepointMaskBit(char32_t cp) {
    if (cp >= U'a' && cp <= U'z') {
        return 1ULL << static_cast<unsigned>(cp - U'a');
    }
    if (cp >= U'0' && cp <= U'9') {
        return 1ULL << static_cast<unsigned>(26 + (cp - U'0'));
    }
    if (cp >= 0x0430 && cp <= 0x044F) {
        return 1ULL << static_cast<unsigned>(36 + ((cp - 0x0430) % 28));
    }
    return 1ULL << static_cast<unsigned>(36 + (static_cast<uint32_t>(cp) % 28));
}

inline bool tokenEqualsAscii(const std::u32string& spaced, const SearchToken& tok, const char* ascii) {
    size_t i = 0;
    while (i < tok.length && ascii[i] != '\0') {
        if (spaced[tok.offset + i] != static_cast<char32_t>(static_cast<unsigned char>(ascii[i]))) {
            return false;
        }
        ++i;
    }
    return i == tok.length && ascii[i] == '\0';
}

inline bool tokenEqualsCodepoints(const std::u32string& spaced, const SearchToken& tok, const char32_t* cps, size_t n) {
    if (tok.length != n) return false;
    for (size_t i = 0; i < n; ++i) {
        if (spaced[tok.offset + i] != cps[i]) return false;
    }
    return true;
}

inline bool isStopwordToken(const std::u32string& spaced, const SearchToken& tok) {
    if (tok.length == 0 || tok.length > 10) return false;
    static const char* const kEnStops[] = {
        "the", "a", "an", "of", "in", "on", "at", "to", "for", "and",
        "or", "by", "with", "from", "is", "edition", "deluxe", "complete",
        "definitive", "collection", "remastered", "ultimate", "game", "switch"
    };
    for (const char* w : kEnStops) {
        if (tokenEqualsAscii(spaced, tok, w)) return true;
    }
    // Russian stopwords: и, в, на, с, по, из, к, о, от, для, издание, полное, игра
    static const char32_t kRuI[]      = {0x0438};
    static const char32_t kRuV[]      = {0x0432};
    static const char32_t kRuNa[]     = {0x043D, 0x0430};
    static const char32_t kRuS[]      = {0x0441};
    static const char32_t kRuPo[]     = {0x043F, 0x043E};
    static const char32_t kRuIz[]     = {0x0438, 0x0437};
    static const char32_t kRuK[]      = {0x043A};
    static const char32_t kRuO[]      = {0x043E};
    static const char32_t kRuOt[]     = {0x043E, 0x0442};
    static const char32_t kRuDlya[]   = {0x0434, 0x043B, 0x044F};
    static const char32_t kRuIzd[]    = {0x0438, 0x0437, 0x0434, 0x0430, 0x043D, 0x0438, 0x0435};
    static const char32_t kRuPoln[]   = {0x043F, 0x043E, 0x043B, 0x043D, 0x043E, 0x0435};
    static const char32_t kRuIgra[]   = {0x0438, 0x0433, 0x0440, 0x0430};
    return tokenEqualsCodepoints(spaced, tok, kRuI, 1) ||
           tokenEqualsCodepoints(spaced, tok, kRuV, 1) ||
           tokenEqualsCodepoints(spaced, tok, kRuNa, 2) ||
           tokenEqualsCodepoints(spaced, tok, kRuS, 1) ||
           tokenEqualsCodepoints(spaced, tok, kRuPo, 2) ||
           tokenEqualsCodepoints(spaced, tok, kRuIz, 2) ||
           tokenEqualsCodepoints(spaced, tok, kRuK, 1) ||
           tokenEqualsCodepoints(spaced, tok, kRuO, 1) ||
           tokenEqualsCodepoints(spaced, tok, kRuOt, 2) ||
           tokenEqualsCodepoints(spaced, tok, kRuDlya, 3) ||
           tokenEqualsCodepoints(spaced, tok, kRuIzd, 7) ||
           tokenEqualsCodepoints(spaced, tok, kRuPoln, 6) ||
           tokenEqualsCodepoints(spaced, tok, kRuIgra, 4);
}

// Returns 1..15 for Arabic numerals and Roman numerals (II..XV, plus 'v'=5/'x'=10).
// Note: 'i' is intentionally excluded because it collides with English 'I' / Russian 'и'.
inline uint8_t parseNumericAlias(const std::u32string& spaced, const SearchToken& tok) {
    if (tok.length == 0 || tok.length > 4) return 0;
    bool allDigits = true;
    int val = 0;
    for (uint16_t k = 0; k < tok.length; ++k) {
        char32_t ch = spaced[tok.offset + k];
        if (ch >= U'0' && ch <= U'9') {
            val = val * 10 + static_cast<int>(ch - U'0');
        } else {
            allDigits = false;
            break;
        }
    }
    if (allDigits) {
        return (val >= 1 && val <= 15) ? static_cast<uint8_t>(val) : 0;
    }

    struct RomanMap { const char* s; uint8_t n; };
    static const RomanMap kRomans[] = {
        {"ii", 2}, {"iii", 3}, {"iv", 4}, {"v", 5},
        {"vi", 6}, {"vii", 7}, {"viii", 8}, {"ix", 9},
        {"x", 10}, {"xi", 11}, {"xii", 12}, {"xiii", 13},
        {"xiv", 14}, {"xv", 15}
    };
    for (const auto& rm : kRomans) {
        if (tokenEqualsAscii(spaced, tok, rm.s)) return rm.n;
    }
    return 0;
}

inline uint8_t effectiveNumericAlias(const std::u32string& spaced, const SearchToken& tok, bool multiToken) {
    if (tok.numericAlias == 0) return 0;
    if (!multiToken && tok.length == 1 && (spaced[tok.offset] == U'v' || spaced[tok.offset] == U'x')) {
        return 0;
    }
    return tok.numericAlias;
}

inline bool tokenExactMatch(const std::u32string& a, size_t aOff, size_t aLen,
                            const std::u32string& b, size_t bOff, size_t bLen) {
    if (aLen != bLen) return false;
    return std::equal(a.begin() + aOff, a.begin() + aOff + aLen, b.begin() + bOff);
}

inline bool tokenStartsWith(const std::u32string& text, const SearchToken& tt,
                            const std::u32string& query, const SearchToken& qt) {
    if (tt.length < qt.length) return false;
    return std::equal(query.begin() + qt.offset, query.begin() + qt.offset + qt.length,
                      text.begin() + tt.offset);
}

inline bool tokenContains(const std::u32string& text, const SearchToken& tt,
                          const std::u32string& query, const SearchToken& qt) {
    if (tt.length < qt.length) return false;
    auto it = std::search(text.begin() + tt.offset, text.begin() + tt.offset + tt.length,
                          query.begin() + qt.offset, query.begin() + qt.offset + qt.length);
    return it != (text.begin() + tt.offset + tt.length);
}

} // namespace detail

inline void normalizeForSearch(std::string_view utf8, NormalizedText& out) {
    out.clear();
    if (utf8.empty()) return;

    out.spaced.reserve(utf8.size());
    bool lastWasSpace = true;

    for (size_t i = 0; i < utf8.size();) {
        char32_t cp = static_cast<char32_t>(detail::decodeUtf8Next(utf8, i));
        if (detail::isCombiningMark(cp) || detail::isApostrophe(cp)) {
            continue;
        }
        if (cp == 0x00DF) { // 'ß' -> "ss"
            out.spaced.push_back(U's');
            out.spaced.push_back(U's');
            lastWasSpace = false;
            continue;
        }
        if (detail::isPunctOrSpace(cp)) {
            if (!lastWasSpace) {
                out.spaced.push_back(U' ');
                lastWasSpace = true;
            }
            continue;
        }
        char32_t folded = detail::foldCodepointSingle(cp);
        if (detail::isPunctOrSpace(folded)) {
            if (!lastWasSpace) {
                out.spaced.push_back(U' ');
                lastWasSpace = true;
            }
            continue;
        }
        out.spaced.push_back(folded);
        lastWasSpace = false;
    }

    if (!out.spaced.empty() && out.spaced.back() == U' ') {
        out.spaced.pop_back();
    }
    if (out.spaced.empty()) return;

    out.joined.reserve(out.spaced.size());
    size_t tokStart = 0;
    uint64_t tokMask = 0;
    for (size_t i = 0; i <= out.spaced.size(); ++i) {
        const bool isEnd = (i == out.spaced.size());
        const bool isSpace = (!isEnd && out.spaced[i] == U' ');
        if (!isEnd && !isSpace) {
            char32_t cp = out.spaced[i];
            out.joined.push_back(cp);
            tokMask |= detail::codepointMaskBit(cp);
        } else if (i > tokStart) {
            SearchToken tok;
            tok.offset = static_cast<uint16_t>(tokStart);
            tok.length = static_cast<uint16_t>(i - tokStart);
            tok.charMask = tokMask;
            tok.isStopword = detail::isStopwordToken(out.spaced, tok);
            tok.numericAlias = detail::parseNumericAlias(out.spaced, tok);
            out.tokens.push_back(tok);
            tokStart = i + 1;
            tokMask = 0;
        } else {
            tokStart = i + 1;
            tokMask = 0;
        }
    }
}

// Bounded Optimal String Alignment (Damerau-Levenshtein) distance.
// Returns maxD + 1 immediately when distance is guaranteed to exceed maxD.
inline int damerauLevenshteinBounded(const char32_t* a, size_t la,
                                     const char32_t* b, size_t lb,
                                     int maxD,
                                     uint64_t maskA = 0,
                                     uint64_t maskB = 0) {
    if (maxD < 0) return 1;
    size_t diff = (la > lb) ? (la - lb) : (lb - la);
    if (diff > static_cast<size_t>(maxD)) return maxD + 1;
    if (la == lb && std::equal(a, a + la, b)) return 0;
    if (maxD == 0) return 1;

    if (maskA != 0 && maskB != 0) {
        if (detail::popcount64(maskA & ~maskB) > maxD ||
            detail::popcount64(maskB & ~maskA) > maxD) {
            return maxD + 1;
        }
    }

    constexpr size_t kStackCap = 64;
    uint8_t stackPrev2[kStackCap + 1];
    uint8_t stackPrev1[kStackCap + 1];
    uint8_t stackCurr[kStackCap + 1];
    std::vector<uint8_t> heapBuf;

    uint8_t* prev2 = stackPrev2;
    uint8_t* prev1 = stackPrev1;
    uint8_t* curr = stackCurr;
    if (lb > kStackCap) {
        heapBuf.resize((lb + 1) * 3);
        prev2 = heapBuf.data();
        prev1 = prev2 + (lb + 1);
        curr = prev1 + (lb + 1);
    }

    const uint8_t inf = static_cast<uint8_t>(std::min(254, maxD + 1));
    for (size_t j = 0; j <= lb; ++j) {
        prev1[j] = static_cast<uint8_t>(std::min<size_t>(j, inf));
        prev2[j] = inf;
    }

    for (size_t i = 1; i <= la; ++i) {
        curr[0] = static_cast<uint8_t>(std::min<size_t>(i, inf));
        const size_t jLo = (i > static_cast<size_t>(maxD)) ? (i - static_cast<size_t>(maxD)) : 1;
        const size_t jHi = std::min(lb, i + static_cast<size_t>(maxD));
        if (jLo > 1) curr[jLo - 1] = inf;
        if (jHi < lb) curr[jHi + 1] = inf;

        int rowMin = curr[0];
        for (size_t j = jLo; j <= jHi; ++j) {
            const int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int v = std::min({static_cast<int>(prev1[j]) + 1,
                              static_cast<int>(curr[j - 1]) + 1,
                              static_cast<int>(prev1[j - 1]) + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                v = std::min(v, static_cast<int>(prev2[j - 2]) + 1);
            }
            curr[j] = static_cast<uint8_t>(std::min(v, static_cast<int>(inf)));
            if (v < rowMin) rowMin = v;
        }
        if (rowMin > maxD) return maxD + 1;
        std::swap(prev2, prev1);
        std::swap(prev1, curr);
    }
    return prev1[lb];
}

inline const PreparedSearchQuery& preparedSearchQuery(const std::string& rawQuery) {
    thread_local PreparedSearchQuery pq;
    if (!pq.valid || pq.raw != rawQuery) {
        pq.raw = rawQuery;
        pq.lowerCompact.clear();
        pq.isHexLike = false;
        size_t hexCount = 0;
        bool allHex = true;
        for (unsigned char c : rawQuery) {
            if (c <= ' ' || c == '-' || c == '_') continue;
            char lc = static_cast<char>(std::tolower(c));
            pq.lowerCompact.push_back(lc);
            if ((lc >= '0' && lc <= '9') || (lc >= 'a' && lc <= 'f')) {
                ++hexCount;
            } else {
                allHex = false;
            }
        }
        pq.isHexLike = allHex && hexCount >= 4;
        normalizeForSearch(rawQuery, pq.norm);
        pq.valid = true;
    }
    return pq;
}

inline SearchMatchResult evaluateTitleMatch(const NormalizedText& title, const PreparedSearchQuery& pq) {
    const auto& fq = pq.norm.spaced;
    const auto& qjoin = pq.norm.joined;
    const auto& qtoks = pq.norm.tokens;
    const auto& fl = title.spaced;
    const auto& tjoin = title.joined;
    const auto& ttoks = title.tokens;

    if (fq.empty() || fl.empty()) {
        return {};
    }

    const bool multi = qtoks.size() >= 2;
    const int lenDiff = static_cast<int>(fl.size() > fq.size() ? (fl.size() - fq.size()) : 0);
    const int exactLenPen = std::min(8, lenDiff / 8);
    const int similarLenPen = std::min(3, lenDiff / 32);

    // --- Tier 1: Exact matches ---
    if (fl == fq || (qjoin.size() >= 3 && tjoin == qjoin)) {
        return {SearchMatchTier::Exact, 1000};
    }

    if (fl.size() >= fq.size() && fl.compare(0, fq.size(), fq) == 0) {
        const bool wb = (fl.size() == fq.size() || fl[fq.size()] == U' ');
        return {SearchMatchTier::Exact, (wb ? 960 : 910) - exactLenPen};
    }

    int bestSub = 0;
    size_t pos = 0;
    while ((pos = fl.find(fq, pos)) != std::u32string::npos) {
        const bool wbL = (pos == 0 || fl[pos - 1] == U' ');
        const bool wbR = (pos + fq.size() == fl.size() || fl[pos + fq.size()] == U' ');
        if (wbL && wbR) {
            bestSub = std::max(bestSub, 870);
            break;
        } else if (wbL) {
            bestSub = std::max(bestSub, 820);
        } else if (fq.size() >= 3) {
            bestSub = std::max(bestSub, 680);
        }
        ++pos;
    }
    if (bestSub > 0) {
        return {SearchMatchTier::Exact, bestSub - exactLenPen / 2};
    }

    if (qjoin.size() >= 4 && tjoin.find(qjoin) != std::u32string::npos) {
        return {SearchMatchTier::Exact, 780 - exactLenPen / 2};
    }

    if (multi) {
        bool allExact = true;
        int lastPos = -1;
        bool inOrder = true;
        bool allWhole = true;
        for (const auto& qt : qtoks) {
            const uint8_t qn = detail::effectiveNumericAlias(fq, qt, true);
            int foundIdx = -1;
            bool foundWhole = false;
            for (size_t idx = 0; idx < ttoks.size(); ++idx) {
                const auto& tt = ttoks[idx];
                const uint8_t tn = detail::effectiveNumericAlias(fl, tt, true);
                if (detail::tokenExactMatch(fl, tt.offset, tt.length, fq, qt.offset, qt.length) ||
                    (qn > 0 && qn == tn)) {
                    foundIdx = static_cast<int>(idx);
                    foundWhole = true;
                    break;
                }
                if (qt.length >= 3 && foundIdx == -1 && detail::tokenStartsWith(fl, tt, fq, qt)) {
                    foundIdx = static_cast<int>(idx);
                }
            }
            if (foundIdx == -1) {
                allExact = false;
                break;
            }
            if (foundIdx < lastPos) inOrder = false;
            lastPos = foundIdx;
            if (!foundWhole) allWhole = false;
        }
        if (allExact) {
            const int score = 740 + (inOrder ? 20 : 0) + (allWhole ? 15 : 0) - exactLenPen / 2;
            return {SearchMatchTier::Exact, score};
        }
    }

    // --- Tier 2: Similar / Typo-tolerant matches ---
    if (qjoin.size() < 3) {
        return {};
    }

    bool allFuzzy = true;
    float wSum = 0.0f;
    float wTot = 0.0f;
    int matchedNonStop = 0;
    int totalNonStop = 0;
    bool matchedStrongLong = false;
    int lastPos = -1;
    bool inOrder = true;
    bool boostedFirstNonStop = false;

    for (const auto& qt : qtoks) {
        float weight = qt.isStopword ? 0.25f : static_cast<float>(std::max<int>(2, qt.length));
        if (!qt.isStopword && qt.length >= 2) {
            ++totalNonStop;
            if (!boostedFirstNonStop) {
                weight *= 1.35f;
                boostedFirstNonStop = true;
            }
        }
        wTot += weight;

        const uint8_t qn = detail::effectiveNumericAlias(fq, qt, multi);
        const int maxD = (qt.length <= 3) ? 0 : (qt.length <= 6 ? 1 : 2);
        float best = 0.0f;
        int bestIdx = -1;

        for (size_t idx = 0; idx < ttoks.size(); ++idx) {
            const auto& tt = ttoks[idx];
            const uint8_t tn = detail::effectiveNumericAlias(fl, tt, multi);
            if (detail::tokenExactMatch(fl, tt.offset, tt.length, fq, qt.offset, qt.length) ||
                (qn > 0 && qn == tn)) {
                best = 1.0f;
                bestIdx = static_cast<int>(idx);
                break;
            }
            if (qt.length >= 3 && detail::tokenStartsWith(fl, tt, fq, qt)) {
                if (0.93f > best) {
                    best = 0.93f;
                    bestIdx = static_cast<int>(idx);
                }
            } else if (qt.length >= 4 && detail::tokenContains(fl, tt, fq, qt)) {
                if (0.85f > best) {
                    best = 0.85f;
                    bestIdx = static_cast<int>(idx);
                }
            } else if (maxD > 0) {
                const int d1 = damerauLevenshteinBounded(
                    fq.data() + qt.offset, qt.length,
                    fl.data() + tt.offset, tt.length,
                    maxD, qt.charMask, tt.charMask);
                if (d1 <= maxD) {
                    float sim = 1.0f - static_cast<float>(d1) / static_cast<float>(std::max(qt.length, tt.length));
                    if (qt.length == 4 && d1 == 1 && tt.length >= 2 && qt.length >= 2) {
                        const char32_t q0 = fq[qt.offset];
                        const char32_t q1 = fq[qt.offset + 1];
                        const char32_t t0 = fl[tt.offset];
                        const char32_t t1 = fl[tt.offset + 1];
                        if (q0 != t0 && !(q0 == t1 && q1 == t0)) {
                            sim *= 0.80f;
                        }
                    }
                    const float cand = sim * 0.90f;
                    if (cand > best) {
                        best = cand;
                        bestIdx = static_cast<int>(idx);
                    }
                } else if (qt.length >= 5 && tt.length > qt.length + maxD) {
                    const int d2 = damerauLevenshteinBounded(
                        fq.data() + qt.offset, qt.length,
                        fl.data() + tt.offset, qt.length,
                        1);
                    if (d2 <= 1 && 0.72f > best) {
                        best = 0.72f;
                        bestIdx = static_cast<int>(idx);
                    }
                }
            }
        }

        if (best >= 0.58f) {
            wSum += weight * best;
            if (!qt.isStopword && qt.length >= 2) {
                ++matchedNonStop;
                if (qt.length >= 4 && best >= 0.85f) {
                    matchedStrongLong = true;
                }
            }
            if (bestIdx < lastPos) inOrder = false;
            lastPos = bestIdx;
        } else {
            allFuzzy = false;
        }
    }

    // Class B: single-token query that missed a space between two words with a typo (e.g. "hollowknght")
    float joinScore = 0.0f;
    if (qtoks.size() == 1 && qjoin.size() >= 6 && !allFuzzy && ttoks.size() >= 2) {
        const uint64_t qMask = qtoks[0].charMask;
        std::u32string pairBuf;
        for (size_t k = 0; k + 1 < ttoks.size(); ++k) {
            const size_t pairLen = static_cast<size_t>(ttoks[k].length) + static_cast<size_t>(ttoks[k + 1].length);
            const int md = (qjoin.size() <= 8) ? 1 : 2;
            const size_t lenDiff = (qjoin.size() > pairLen) ? (qjoin.size() - pairLen) : (pairLen - qjoin.size());
            if (lenDiff > static_cast<size_t>(md)) continue;

            const uint64_t pairMask = ttoks[k].charMask | ttoks[k + 1].charMask;
            if (detail::popcount64(qMask & ~pairMask) > md ||
                detail::popcount64(pairMask & ~qMask) > md) {
                continue;
            }

            pairBuf.clear();
            pairBuf.append(fl, ttoks[k].offset, ttoks[k].length);
            pairBuf.append(fl, ttoks[k + 1].offset, ttoks[k + 1].length);
            const int d1 = damerauLevenshteinBounded(qjoin.data(), qjoin.size(),
                                                     pairBuf.data(), pairBuf.size(),
                                                     md, qMask, pairMask);
            if (d1 <= md) {
                const float sim = 1.0f - static_cast<float>(d1) / static_cast<float>(std::max(qjoin.size(), pairLen));
                joinScore = std::max(joinScore, sim * 0.88f);
            }
        }
    }

    const float wAvg = (wTot > 0.0f) ? (wSum / wTot) : 0.0f;
    if (joinScore >= 0.62f) {
        return {SearchMatchTier::Similar, 350 + static_cast<int>(joinScore * 160.0f)};
    }
    if (allFuzzy && wAvg >= 0.65f && (totalNonStop == 0 || matchedNonStop >= 1)) {
        const int score = 350 + static_cast<int>(wAvg * 170.0f) + (multi && inOrder ? 15 : 0) - similarLenPen;
        return {SearchMatchTier::Similar, score};
    }
    if (multi && totalNonStop >= 2 && matchedNonStop >= 1 && matchedStrongLong) {
        const float ratio = static_cast<float>(matchedNonStop) / static_cast<float>(totalNonStop);
        if (ratio >= 0.5f && wAvg >= 0.38f) {
            const int score = 140 + static_cast<int>(wAvg * 170.0f) - similarLenPen;
            return {SearchMatchTier::Similar, score};
        }
    }

    return {};
}

inline SearchMatchResult evaluateTextMatch(std::string_view text, const PreparedSearchQuery& pq) {
    if (pq.norm.spaced.empty() || text.empty()) return {};
    thread_local NormalizedText scratch;
    normalizeForSearch(text, scratch);
    return evaluateTitleMatch(scratch, pq);
}

inline bool matchesExactSubstringOnly(std::string_view field, const PreparedSearchQuery& pq) {
    if (pq.norm.spaced.size() < 3 || field.empty()) return false;
    thread_local NormalizedText scratch;
    normalizeForSearch(field, scratch);
    if (scratch.spaced.empty()) return false;
    if (scratch.spaced.find(pq.norm.spaced) != std::u32string::npos) return true;
    return pq.norm.joined.size() >= 4 && scratch.joined.find(pq.norm.joined) != std::u32string::npos;
}

template <typename Item, typename GetScore, typename GetTieKey>
inline void finalizeSimilarMatches(std::vector<Item>& items,
                                   GetScore getScore,
                                   GetTieKey getTieKey,
                                   size_t maxCount = kMaxSimilarResults) {
    if (items.empty()) return;
    std::stable_sort(items.begin(), items.end(), [&](const Item& a, const Item& b) {
        const int sa = getScore(a);
        const int sb = getScore(b);
        if (sa != sb) return sa > sb;
        return getTieKey(a) < getTieKey(b);
    });
    if (getScore(items.front()) >= kStrongFuzzyThreshold) {
        items.erase(std::remove_if(items.begin(), items.end(), [&](const Item& it) {
            return getScore(it) < kWeakPartialCutoff;
        }), items.end());
    }
    if (items.size() > maxCount) {
        items.resize(maxCount);
    }
}

} // namespace catalog::search
