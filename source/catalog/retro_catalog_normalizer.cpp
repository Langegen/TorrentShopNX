#include "retro_catalog_normalizer.hpp"
#include "filter_manager.hpp"
#include "genre_taxonomy.hpp"
#include "../utils/language_metadata.h"
#include "../utils/string_utils.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace catalog {
namespace retro {

namespace {

std::string trimCopy(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool containsAny(const std::string& hay, std::initializer_list<const char*> needles) {
    for (const char* n : needles) {
        if (hay.find(n) != std::string::npos) return true;
    }
    return false;
}

std::string hexFnv1a64(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

std::string sanitizeAlnum(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isalnum(c)) out.push_back(static_cast<char>(c));
    }
    return out;
}

// Removes leading scene numbers like "1627 - " or "XXXX - "
std::string stripLeadingReleaseIndex(std::string s) {
    s = trimCopy(s);
    size_t dash = s.find(" - ");
    if (dash >= 3 && dash <= 5) {
        bool ok = true;
        for (size_t i = 0; i < dash; ++i) {
            unsigned char c = static_cast<unsigned char>(s[i]);
            if (!(std::isdigit(c) || c == 'X' || c == 'x')) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return trimCopy(s.substr(dash + 3));
        }
    }
    return s;
}

bool isReleaseParenContent(const std::string& lowInner) {
    if (lowInner.empty()) return false;
    static constexpr const char* kTokens[] = {
        "usa", "eur", "europe", "pal", "ntsc", "jpn", "jap", "japan",
        "rus", "eng", "fre", "fra", "ger", "deu", "spa", "ita", "kor",
        "world", "region free", "multi", "full", "iso", "cso", "chd",
        "cia", "3ds", "nds", "pbp", "rip", "undub", "plus", "compilation",
        "disc", "disk", "cd", "dvd", "rev", "beta", "proto", "demo",
        "unl", "alt", "hack", "перевод", "озвучк", "текст", "раздача",
        "обновлен", "фикс", "патч", "decrypted"
    };
    for (const char* t : kTokens) {
        if (lowInner.find(t) != std::string::npos) return true;
    }
    // "(1998)" or "(v1.1)"
    if (lowInner.size() == 4 && std::all_of(lowInner.begin(), lowInner.end(), [](unsigned char c) { return std::isdigit(c); })) {
        int y = std::atoi(lowInner.c_str());
        if (y >= 1975 && y <= 2035) return true;
    }
    if (lowInner.size() >= 2 && lowInner[0] == 'v' && std::isdigit(static_cast<unsigned char>(lowInner[1]))) {
        return true;
    }
    // "(2 CD)", "(3 DVD)"
    if (std::isdigit(static_cast<unsigned char>(lowInner[0])) &&
        (lowInner.find("cd") != std::string::npos || lowInner.find("dvd") != std::string::npos)) {
        return true;
    }
    return false;
}

std::string stripAllBracketTagsAndReleaseParens(std::string s) {
    s = stripLeadingReleaseIndex(std::move(s));

    // Remove all [...] segments anywhere except special standalone edition markers
    // like [Pilot Disc], [Demo], [VR Mission], [Bonus Disc].
    std::string noBrackets;
    noBrackets.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '[') {
            size_t closePos = s.find(']', i + 1);
            if (closePos == std::string::npos) {
                break;
            }
            std::string innerLower = util::toLowerUtf8(s.substr(i + 1, closePos - i - 1));
            if (innerLower.find("pilot") != std::string::npos ||
                innerLower.find("demo") != std::string::npos ||
                innerLower.find("vr mission") != std::string::npos ||
                innerLower.find("bonus disc") != std::string::npos) {
                noBrackets.append(s, i, closePos - i + 1);
            }
            i = closePos + 1;
        } else {
            noBrackets.push_back(s[i]);
            ++i;
        }
    }
    s = trimCopy(noBrackets);

    // Iteratively strip trailing release parens like "(USA)", "(2 CD)", "(RUS)"
    while (!s.empty() && s.back() == ')') {
        size_t open = s.rfind('(');
        if (open == std::string::npos || open == 0) break;
        std::string inner = util::toLowerUtf8(trimCopy(s.substr(open + 1, s.size() - open - 2)));
        if (isReleaseParenContent(inner)) {
            s = trimCopy(s.substr(0, open));
        } else {
            break;
        }
    }
    return s;
}

std::string extractRegionTag(const std::string& lowerTitle) {
    if (containsAny(lowerTitle, {"[usa", "(usa", "[u]", "(u)", "ntsc-u", "slus-", "scus-", "slus_", "scus_"})) return "USA";
    if (containsAny(lowerTitle, {"[eur", "(eur", "(europe", "[e]", "(e)", "[pal", "(pal", "pal/", "/pal", "sces-", "sles-", "sces_", "sles_"})) return "EUR";
    if (containsAny(lowerTitle, {"[jpn", "(jpn", "[jap", "(jap", "(japan", "[j]", "(j)", "ntsc-j", "slpm-", "slps-", "scps-"})) return "JPN";
    if (containsAny(lowerTitle, {"(world", "[world", "region free"})) return "World";
    if (containsAny(lowerTitle, {"ntsc"})) return "NTSC";
    return "";
}

std::string extractTranslatorAuthor(const std::string& rawTitle, const std::string& lowerTitle) {
    static constexpr struct {
        const char* needle;
        const char* label;
    } kTeams[] = {
        {"freedomhellvoice", "FreedomHellVOICE"},
        {"freedomhell", "FreedomHellVOICE"},
        {"cetygamer", "Cetygamer & Webcoll"},
        {"rgr", "RGR"},
        {"кудос", "Kudos"},
        {"kudos", "Kudos"},
        {"вектор", "Vector"},
        {"vector", "Vector"},
        {"vit company", "ViT Company"},
        {"vit co", "ViT Company"},
        {"golden leon", "Golden Leon"},
        {"enterity", "Enterity"},
        {"firecross", "FireCross"},
        {"акелла", "Акелла"},
        {"фаргус", "Фаргус"},
        {"лис", "ЛИС"},
        {"norg", "NoRG"},
        {"megera", "Megera"},
        {"chief-net", "Chief-Net"},
        {"шедевр", "Шедевр"},
        {"magic team", "Magic Team"},
        {"medusa", "Medusa"},
        {"retrogaming", "RetroGaming"},
        {"cobra", "Cobra"},
        {"sru", "SRU"},
        {"paradox", "Paradox"},
        {"русские версии", "Русские версии"},
        {"фанат", "Фанаты"},
        {"exclusive", "Exclusive"},
        {"dendy", "Dendy"},
        {"newgame", "NewGame"}
    };

    for (const auto& t : kTeams) {
        if (lowerTitle.find(t.needle) != std::string::npos) {
            return t.label;
        }
    }

    // Fallback: look for "[T+Rus <Author>]" or "[T-Rus <Author>]"
    size_t pos = lowerTitle.find("[t+rus");
    if (pos == std::string::npos) pos = lowerTitle.find("[t-rus");
    if (pos != std::string::npos) {
        size_t close = rawTitle.find(']', pos);
        if (close != std::string::npos && close > pos + 6) {
            std::string author = trimCopy(rawTitle.substr(pos + 6, close - (pos + 6)));
            if (!author.empty()) return author;
        }
    }
    return "";
}

std::string buildCompactLangCodes(util::LanguageMask mask) {
    struct Entry { util::LanguageMask bit; const char* code; };
    static constexpr Entry kMap[] = {
        {util::LangRus, "ru"},
        {util::LangEng, "en"},
        {util::LangJpn, "ja"},
        {util::LangSpa, "es"},
        {util::LangFra, "fr"},
        {util::LangGer, "de"},
        {util::LangIta, "it"},
        {util::LangPor, "pt"},
        {util::LangChs, "zh-Hans"},
        {util::LangCht, "zh-Hant"},
        {util::LangKor, "ko"},
        {util::LangUkr, "uk"}
    };
    std::string out;
    for (const auto& e : kMap) {
        if (mask & e.bit) {
            if (!out.empty()) out += ", ";
            out += e.code;
        }
    }
    if (out.empty() && (mask & util::LangMulti)) return "multi";
    return out;
}

std::string cleanFormatLabel(const std::string& rawFmt, const std::string& lowerTitle) {
    std::string fmt = trimCopy(rawFmt);
    if (!util::isPlaceholderValue(fmt)) {
        // Trim verbose notes after '(' if long
        if (fmt.size() > 24) {
            size_t p = fmt.find('(');
            if (p != std::string::npos && p > 1) {
                fmt = trimCopy(fmt.substr(0, p));
            }
        }
        return fmt;
    }
    if (lowerTitle.find(".chd") != std::string::npos || lowerTitle.find("[chd]") != std::string::npos) return "CHD";
    if (lowerTitle.find(".cso") != std::string::npos || lowerTitle.find("[cso]") != std::string::npos) return "CSO";
    if (lowerTitle.find(".pbp") != std::string::npos || lowerTitle.find("[pbp]") != std::string::npos) return "PBP";
    if (lowerTitle.find("(cia)") != std::string::npos || lowerTitle.find("[cia]") != std::string::npos) return "CIA";
    if (lowerTitle.find(".iso") != std::string::npos || lowerTitle.find("[iso]") != std::string::npos) return "ISO";
    if (lowerTitle.find(".wbfs") != std::string::npos || lowerTitle.find("[wbfs]") != std::string::npos) return "WBFS";
    if (lowerTitle.find(".rvz") != std::string::npos || lowerTitle.find("[rvz]") != std::string::npos) return "RVZ";
    return "";
}

std::string mergeCanonicalGenreString(const std::vector<const Game*>& group) {
    std::vector<std::string> ids;
    std::unordered_set<std::string> seen;
    std::string fallbackRaw;
    for (const Game* g : group) {
        if (!g || util::isPlaceholderValue(g->genre)) continue;
        if (fallbackRaw.empty()) fallbackRaw = g->genre;
        auto canon = extractGameCanonicalGenres(g->genre);
        for (const auto& id : canon) {
            if (seen.insert(id).second) ids.push_back(id);
        }
    }
    if (ids.empty()) return fallbackRaw;
    std::string out;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i > 0) out += ", ";
        out += ids[i];
    }
    return out;
}

std::string sanitizeCoverUrl(const std::string& url) {
    return url;
}

} // namespace

bool isRetroNoiseRelease(const Game& g) {
    const std::string lower = util::toLowerUtf8(g.title);
    const std::string lowerGenre = util::toLowerUtf8(g.genre);

    // Explicit noise markers in genre
    if (lowerGenre.find("эмулятор") != std::string::npos ||
        lowerGenre == "emulator" ||
        lowerGenre == "firmware") {
        return true;
    }

    // Multi-system emulator bundles & PC emulators uploaded to game sections
    if (containsAny(lower, {
            "kingstation", "retroarch", "dolphin-master", "project64",
            "epsxe", "duckstation portable", "snes-station", "imbnes",
            "3dsen pc", "эмулятор для ", "эмулятор playstation",
            "эмулятор денди", "эмулятор wii", "эмулятор nintendo",
            "эмулятор dendy", "citra - эмулятор", "citra nightly", "citra canary",
            "cemu - эмулятор", "psx v1.", "pcsx2", "xebra", "no$gba", "desmume",
            "visualboyadvance", "famicontest - эмулятор", "эмулятор mac os"
        })) {
        return true;
    }
    if (lower.rfind("эмулятор ", 0) == 0 ||
        lower.find("[emulator]") != std::string::npos ||
        lower.find("(emulator)") != std::string::npos ||
        lower.find("[soft]") != std::string::npos) {
        return true;
    }

    // BIOS packs, flashcart firmwares, encyclopedias/magazines
    if (containsAny(lower, {
            "bios архив", "ps2 bios", "ps1 bios", "прошивка карт",
            "wood r4", "super card dsone", "энциклопедия игровых консолей"
        })) {
        return true;
    }

    return false;
}

bool isRetroCompilation(const Game& g) {
    if (g.is_romset) return true;
    if (g.content_type == "romset" || g.content_type.rfind("retro_romset:", 0) == 0) return true;

    const std::string lower = util::toLowerUtf8(g.title);
    if (containsAny(lower, {
            "сборник", "ромсет", "антология", "коллекция", "полный комплект",
            "romset", "collection", "anthology", "complete set", "fullset", "full set",
            "no-intro", "goodnes", "goodsnes", "goodgba", "goodgbx", "nongood",
            "emuelec", "batocera", "retrobat", "recalbox", "launchbox",
            "in 1", "in-1", "в 1"
        })) {
        return true;
    }

    // Multi-game release titles joined by " + " (e.g. "Dino Crisis [ENG] + Dino Crisis 2 [RUS]"),
    // ignoring "+ DLC", "+ патч", "+ [ViT Co.]" (same-game disc/translation notes).
    size_t plusPos = lower.find(" + ");
    if (plusPos != std::string::npos) {
        std::string rhs = trimCopy(lower.substr(plusPos + 3));
        if (!rhs.empty() && rhs[0] != '[' && rhs[0] != '(') {
            if (!containsAny(rhs, {
                    "dlc", "патч", "patch", "бонус", "bonus", "ost",
                    "soundtrack", "саундтрек", "русификатор", "читы", "cheats",
                    "manual", "мануал", "гайд", "guide", "обновлен", "update",
                    "fix", "фикс", "артбук", "artbook"
                })) {
                // Verify LHS and RHS both have enough alphabetic length to represent separate titles
                std::string lhs = stripAllBracketTagsAndReleaseParens(g.title.substr(0, plusPos));
                if (lhs.size() >= 4 && rhs.size() >= 4) {
                    return true;
                }
            }
        }
    }

    return false;
}

std::string canonicalRetroGroupKey(const std::string& rawTitle) {
    std::string cleaned = stripAllBracketTagsAndReleaseParens(rawTitle);
    // Strip trailing "(Plus)" only when not part of core title? Keep alphanumeric + spaces normalized.
    std::string low = util::toLowerUtf8(cleaned);

    // Strip common edition noise that shouldn't split variants? Keep sequels/subtitles intact,
    // only normalize punctuation/separators and whitespace.
    std::string out;
    out.reserve(low.size());
    bool prevSpace = false;
    for (size_t i = 0; i < low.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(low[i]);
        // Normalize '&' -> "and" or space? Just strip punctuation like : - ' . , ! ? / &
        if (c < 0x80) {
            if (std::isalnum(c)) {
                out.push_back(static_cast<char>(c));
                prevSpace = false;
            } else {
                if (!prevSpace && !out.empty()) {
                    out.push_back(' ');
                    prevSpace = true;
                }
            }
        } else {
            // Keep UTF-8 multibyte letters (Cyrillic etc.), skip typographic dashes/quotes if any
            // Em-dash U+2014 (E2 80 94), en-dash U+2013 (E2 80 93), curly apostrophe U+2019 (E2 80 99)
            if (c == 0xE2 && i + 2 < low.size() && static_cast<unsigned char>(low[i + 1]) == 0x80) {
                if (!prevSpace && !out.empty()) {
                    out.push_back(' ');
                    prevSpace = true;
                }
                i += 2;
                continue;
            }
            out.push_back(static_cast<char>(c));
            prevSpace = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

RetroVariant classifyReleaseAsVariant(const Game& g) {
    RetroVariant v;
    const std::string lower = util::toLowerUtf8(g.title);
    const std::string lowerIface = util::toLowerUtf8(g.interface_lang);
    const std::string lowerVoice = util::toLowerUtf8(g.voice_lang);

    v.region = extractRegionTag(lower);
    v.author = extractTranslatorAuthor(g.title, lower);
    v.format = cleanFormatLabel(g.image_format, lower);
    v.size = g.size;
    v.topic_id = g.topic_id;
    v.magnet = g.magnet;
    v.url = g.url;

    // Language masks
    util::LanguageMask ifaceMask = util::metadataLanguageMask(lowerIface) |
                                   util::metadataLanguageMask(util::toLowerUtf8(g.languages)) |
                                   util::titleLanguageTags(lower);
    util::LanguageMask voiceMask = util::metadataLanguageMask(lowerVoice);
    if (!voiceMask && containsAny(lower, {"full rus", "fullrus", "озвуч", "дубляж"})) {
        voiceMask |= util::LangRus;
    }
    if (!ifaceMask && !v.author.empty()) {
        ifaceMask |= util::LangRus;
    }
    if (!ifaceMask && (v.region == "USA" || v.region == "EUR")) {
        ifaceMask |= util::LangEng;
    } else if (!ifaceMask && v.region == "JPN") {
        ifaceMask |= util::LangJpn;
    }

    v.lang = buildCompactLangCodes(ifaceMask);
    v.voice = buildCompactLangCodes(voiceMask);

    // Kind classification: hack vs translation vs original
    const bool isHack = containsAny(lower, {
        "[hack", "(hack", "hack]", "хак", "undub", "msu-1", "msu1",
        "mod all new", "(mod", "[mod", "мод", "60fps", "60 fps",
        "randomizer", "redux", "widescreen", "(plus)"
    });
    const bool hasRus = (ifaceMask & util::LangRus) != 0 || (voiceMask & util::LangRus) != 0;
    const bool hasUkr = (ifaceMask & util::LangUkr) != 0;
    const bool isTransTag = containsAny(lower, {"[t+rus", "[t-rus", "перевод", "русификатор", "фанатский"});

    if (isHack) {
        v.kind = "hack";
    } else if (hasRus || hasUkr || isTransTag || !v.author.empty()) {
        v.kind = "translation";
    } else {
        v.kind = "original";
    }

    // Notes
    std::vector<std::string> notesParts;
    if (containsAny(lower, {"undub"})) notesParts.push_back("Undub");
    if (containsAny(lower, {"msu-1", "msu1"})) notesParts.push_back("MSU-1");
    if (containsAny(lower, {"60fps", "60 fps"})) notesParts.push_back("60 FPS");
    if (containsAny(lower, {"brill fix"})) notesParts.push_back("Brill Fix");
    if (voiceMask & util::LangRus) notesParts.push_back("Полная озвучка");
    else if (v.kind == "translation" && !util::isPlaceholderValue(g.voice_lang) && (voiceMask & util::LangEng)) {
        notesParts.push_back("Текст + англ. звук");
    }
    if (!notesParts.empty()) {
        for (size_t i = 0; i < notesParts.size(); ++i) {
            if (i > 0) v.notes += " · ";
            v.notes += notesParts[i];
        }
    }

    // Human-readable label
    if (v.kind == "hack") {
        if (containsAny(lower, {"undub"})) v.label = "Undub";
        else if (containsAny(lower, {"msu-1", "msu1"})) v.label = "MSU-1";
        else v.label = "Хак / Мод";
        if (hasRus) v.label += " · RUS";
        else if (!v.region.empty()) v.label += " · " + v.region;
        if (!v.author.empty()) v.label += " · " + v.author;
    } else if (v.kind == "translation") {
        v.label = hasUkr && !hasRus ? "Украинский" : "Русский";
        if (!v.author.empty()) v.label += " · " + v.author;
        if (voiceMask & util::LangRus) v.label += " (озвучка)";
        else if (!v.region.empty()) v.label += " (" + v.region + ")";
    } else {
        v.label = "Оригинал";
        if (!v.region.empty()) v.label += " · " + v.region;
        if (!v.lang.empty()) {
            std::string up = v.lang;
            for (char& ch : up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            if (up.size() <= 8) v.label += " (" + up + ")";
        }
    }

    v.id = variantInstallKey(g, v);
    return v;
}

std::string variantInstallKey(const Game& g, const RetroVariant& v) {
    if (!v.id.empty() && v.id.rfind("rv_", 0) == 0) {
        return v.id;
    }
    std::string tid = sanitizeAlnum(v.topic_id.empty() ? g.topic_id : v.topic_id);
    if (!v.file_path.empty()) {
        return "rv_" + (tid.empty() ? std::string("0") : tid) + "_" + hexFnv1a64(v.file_path);
    }
    if (!tid.empty()) {
        return "rv_" + tid;
    }
    return "rv_" + hexFnv1a64(g.title + "|" + v.label + "|" + v.magnet);
}

size_t pickDefaultVariantIndex(const Game& g, const std::string& uiLocale) {
    if (g.variants.empty()) return 0;

    const std::string lowLoc = util::toLowerUtf8(uiLocale);
    const bool preferRus = (lowLoc.rfind("ru", 0) == 0 || lowLoc.rfind("uk", 0) == 0 || lowLoc.rfind("ua", 0) == 0);
    const util::LanguageMask prefMask = util::localeToPreferredLanguageMask(uiLocale);

    auto& statsMgr = GameStatsManager::instance();
    statsMgr.ensureLoaded();

    size_t bestIdx = 0;
    int64_t bestScore = INT64_MIN;

    for (size_t i = 0; i < g.variants.size(); ++i) {
        const auto& v = g.variants[i];
        int64_t score = 0;

        // Never pick a hack by default if a non-hack exists
        if (v.isHack()) score -= 1000000;

        util::LanguageMask lMask = util::metadataLanguageMask(util::toLowerUtf8(v.lang));
        util::LanguageMask vMask = util::metadataLanguageMask(util::toLowerUtf8(v.voice));

        if (preferRus) {
            if ((lMask & util::LangRus) || (vMask & util::LangRus) || v.isTranslation()) {
                score += 50000;
            }
            if (vMask & util::LangRus) {
                score += 10000; // Full Russian voiceover bonus
            }
        } else {
            if (v.isOriginal()) {
                score += 50000;
            }
            if (prefMask != 0 && ((lMask & prefMask) || (vMask & prefMask))) {
                score += 20000;
            }
            if (v.region == "USA" || v.region == "EUR" || v.region == "World") {
                score += 5000;
            }
        }

        // Prefer English original over Japanese original when no preferred translation matched
        if (lMask & util::LangEng) score += 2000;

        // Live torrent stats tie-breaker (prefer well-seeded releases)
        if (!v.topic_id.empty()) {
            if (auto st = statsMgr.getAnyStats(v.topic_id)) {
                if (st->seeds > 0) score += 3000 + std::min<int64_t>(st->seeds, 1000);
                score += std::min<int64_t>(st->downloads / 10, 500);
            }
        }

        if (score > bestScore) {
            bestScore = score;
            bestIdx = i;
        }
    }

    return bestIdx;
}

std::optional<GameStats> aggregateRetroGameStats(const Game& g) {
    auto& statsMgr = GameStatsManager::instance();
    if (g.variants.empty()) {
        return statsMgr.getAnyStats(g.topic_id);
    }

    bool anyFound = false;
    GameStats agg;
    agg.seeds = -1;
    agg.leeches = 0;
    agg.downloads = 0;
    agg.latest_timestamp = 0;

    std::unordered_set<std::string> seenTopics;
    auto mergeTopic = [&](const std::string& tid) {
        if (tid.empty() || !seenTopics.insert(tid).second) return;
        auto st = statsMgr.getAnyStats(tid);
        if (!st) return;
        anyFound = true;
        if (st->seeds > agg.seeds) {
            agg.seeds = st->seeds;
            agg.leeches = st->leeches;
        } else if (st->seeds == agg.seeds && st->leeches > agg.leeches) {
            agg.leeches = st->leeches;
        }
        if (st->downloads > 0) agg.downloads += st->downloads;
        if (st->latest_timestamp > agg.latest_timestamp) {
            agg.latest_timestamp = st->latest_timestamp;
            agg.registered_at = st->registered_at;
            agg.updated_at = st->updated_at;
        }
    };

    for (const auto& v : g.variants) {
        mergeTopic(v.topic_id);
    }
    if (!anyFound) {
        mergeTopic(g.topic_id);
    }
    if (!anyFound) return std::nullopt;
    if (agg.seeds < 0) agg.seeds = 0;
    return agg;
}

bool hasHackVariant(const Game& g) {
    for (const auto& v : g.variants) {
        if (v.isHack()) return true;
    }
    return false;
}

bool hasRussianVariant(const Game& g) {
    if (!g.variants.empty()) {
        for (const auto& v : g.variants) {
            auto m = util::metadataLanguageMask(util::toLowerUtf8(v.lang)) |
                     util::metadataLanguageMask(util::toLowerUtf8(v.voice));
            if (m & util::LangRus) return true;
        }
    }
    return checkLanguageMask(gameLanguageMask(g), LanguageFilter::RUSSIAN_ONLY);
}

Game buildGameForVariant(const Game& base, const RetroVariant& v, const std::string& console_id) {
    Game out = base;
    out.variants.clear();
    out.topic_id = variantInstallKey(base, v);
    if (!v.magnet.empty()) out.magnet = v.magnet;
    if (!v.size.empty()) out.size = v.size;
    if (!v.url.empty()) out.url = v.url;
    if (!v.format.empty()) out.image_format = v.format;
    if (!v.lang.empty()) out.interface_lang = v.lang;
    if (!v.voice.empty()) out.voice_lang = v.voice;
    if (out.content_type.empty() && !console_id.empty()) {
        out.content_type = base.is_romset ? ("retro_romset:" + console_id) : ("retro:" + console_id);
    }

    std::string cleanBase = cleanRetroTitle(base.title);
    if (!v.label.empty()) {
        out.title = cleanBase + " [" + v.label + "]";
    } else {
        out.title = cleanBase;
    }
    out.sort_key = computeSortKey(out.title);
    return out;
}

void normalizeLegacyRetroGames(const std::string& console_id, std::vector<Game>& games) {
    if (games.empty()) return;

    // 1. Remove non-game uploads (PC emulators, BIOS, firmware, magazines)
    games.erase(std::remove_if(games.begin(), games.end(), [](const Game& g) {
        return isRetroNoiseRelease(g);
    }), games.end());

    if (games.empty()) return;

    const std::string gameContentType = "retro:" + console_id;
    const std::string romsetContentType = "retro_romset:" + console_id;

    // Check if this catalog is already in v2 grouped format
    bool alreadyV2 = false;
    for (const auto& g : games) {
        if (!g.variants.empty()) {
            alreadyV2 = true;
            break;
        }
    }

    if (alreadyV2) {
        for (auto& g : games) {
            if (!g.is_romset && isRetroCompilation(g)) {
                g.is_romset = true;
            }
            if (g.content_type.empty() || g.content_type == "romset") {
                g.content_type = g.is_romset ? romsetContentType : gameContentType;
            }
            if (!g.is_romset && g.variants.empty() && !g.magnet.empty()) {
                g.variants.push_back(classifyReleaseAsVariant(g));
            }
            for (auto& v : g.variants) {
                if (v.id.empty() || v.id.rfind("rv_", 0) != 0) {
                    v.id = variantInstallKey(g, v);
                }
            }
            if (g.sort_key.empty()) {
                g.sort_key = computeSortKey(g.title);
            }
        }
        return;
    }

    // 2. Legacy v1 catalog: separate compilations vs standalone, group duplicates by canonical key
    std::vector<Game> compilations;
    std::vector<std::string> groupOrder;
    std::unordered_map<std::string, std::vector<Game>> groups;

    for (auto& g : games) {
        if (isRetroCompilation(g)) {
            g.is_romset = true;
            g.content_type = romsetContentType;
            if (g.sort_key.empty()) g.sort_key = computeSortKey(g.title);
            compilations.push_back(std::move(g));
            continue;
        }

        g.is_romset = false;
        g.content_type = gameContentType;

        std::string key = canonicalRetroGroupKey(g.title);
        if (key.empty()) key = "raw_" + g.topic_id + "_" + g.title;

        auto it = groups.find(key);
        if (it == groups.end()) {
            groupOrder.push_back(key);
        }
        groups[key].push_back(std::move(g));
    }

    std::vector<Game> normalized;
    normalized.reserve(groupOrder.size() + compilations.size());

    for (const auto& key : groupOrder) {
        auto& members = groups[key];
        if (members.empty()) continue;

        std::vector<const Game*> ptrs;
        ptrs.reserve(members.size());
        for (const auto& m : members) ptrs.push_back(&m);

        Game merged;
        merged.is_romset = false;
        merged.content_type = gameContentType;

        // Pick cleanest title, best cover, longest description, most screenshots, best metadata
        size_t bestTitleScore = 0;
        size_t bestDescLen = 0;
        for (const auto& m : members) {
            std::string cleanT = cleanRetroTitle(m.title);
            if (!cleanT.empty()) {
                // Prefer titles without leading Cyrillic wrapper or excessive length
                size_t score = 100;
                if (!m.cover.empty()) score += 20;
                if (cleanT.size() > 60) score -= 20;
                if (score > bestTitleScore) {
                    bestTitleScore = score;
                    merged.title = cleanT;
                }
            }
            if (merged.cover.empty() && !m.cover.empty()) merged.cover = sanitizeCoverUrl(m.cover);
            if (!util::isPlaceholderValue(m.description) && m.description.size() > bestDescLen) {
                bestDescLen = m.description.size();
                merged.description = m.description;
            }
            if (m.screenshots.size() > merged.screenshots.size()) {
                merged.screenshots = m.screenshots;
            }
            if (util::isPlaceholderValue(merged.year) && !util::isPlaceholderValue(m.year)) merged.year = m.year;
            if (util::isPlaceholderValue(merged.developer) && !util::isPlaceholderValue(m.developer)) merged.developer = m.developer;
            if (util::isPlaceholderValue(merged.publisher) && !util::isPlaceholderValue(m.publisher)) merged.publisher = m.publisher;
            if (util::isPlaceholderValue(merged.multiplayer) && !util::isPlaceholderValue(m.multiplayer)) merged.multiplayer = m.multiplayer;
            if (m.rating > merged.rating) merged.rating = m.rating;
        }
        if (merged.title.empty()) merged.title = cleanRetroTitle(members.front().title);
        merged.genre = mergeCanonicalGenreString(ptrs);

        // Build variants and combine language mask
        util::LanguageMask combinedMask = 0;
        merged.variants.reserve(members.size());
        for (const auto& m : members) {
            RetroVariant v = classifyReleaseAsVariant(m);
            combinedMask |= util::metadataLanguageMask(util::toLowerUtf8(v.lang)) |
                            util::metadataLanguageMask(util::toLowerUtf8(v.voice));
            merged.variants.push_back(std::move(v));
        }

        // Order variants cleanly: translations first, then originals, then hacks
        std::stable_sort(merged.variants.begin(), merged.variants.end(), [](const RetroVariant& a, const RetroVariant& b) {
            auto rank = [](const RetroVariant& x) {
                if (x.isTranslation()) return 0;
                if (x.isOriginal()) return 1;
                return 2;
            };
            int ra = rank(a), rb = rank(b);
            if (ra != rb) return ra < rb;
            // Inside translations, Russian voiceover first
            bool av = !a.voice.empty();
            bool bv = !b.voice.empty();
            if (av != bv) return av > bv;
            return a.label < b.label;
        });

        // Collect distinct raw release titles into alt_titles for search matching
        std::vector<std::string> altParts;
        std::unordered_set<std::string> seenAlts;
        for (const auto& m : members) {
            if (!m.title.empty() && m.title != merged.title && seenAlts.insert(m.title).second) {
                altParts.push_back(m.title);
                if (altParts.size() >= 6) break;
            }
            if (!m.alt_titles.empty() && seenAlts.insert(m.alt_titles).second) {
                altParts.push_back(m.alt_titles);
                if (altParts.size() >= 6) break;
            }
        }
        for (size_t ai = 0; ai < altParts.size(); ++ai) {
            if (ai > 0) merged.alt_titles += " | ";
            merged.alt_titles += altParts[ai];
        }

        // Populate top-level fallback fields from best variant
        size_t defIdx = pickDefaultVariantIndex(merged, "ru");
        const RetroVariant& defVar = merged.variants[defIdx];
        merged.topic_id = defVar.topic_id.empty() ? members.front().topic_id : defVar.topic_id;
        merged.magnet = defVar.magnet;
        merged.url = defVar.url;
        merged.size = defVar.size;
        merged.image_format = defVar.format;
        merged.interface_lang = defVar.lang;
        merged.voice_lang = defVar.voice;
        merged.languages = buildCompactLangCodes(combinedMask);
        merged.sort_key = computeSortKey(merged.title);

        normalized.push_back(std::move(merged));
    }

    for (auto& comp : compilations) {
        normalized.push_back(std::move(comp));
    }

    games = std::move(normalized);
}

} // namespace retro
} // namespace catalog
