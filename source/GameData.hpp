#pragma once

#include "catalog/switch_port_format.hpp"
#include <string>
#include <unordered_map>
#include <vector>
#include <memory>
#include <mutex>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <thread>
#include <chrono>
#include <filesystem>
#include <sys/stat.h>
#include <borealis.hpp>
#include <borealis/core/cache_helper.hpp>
#include "net/http_client.h"
#include "net/image_downloader.h"
#include "net/image_policy.hpp"
#include "catalog/catalog_fallback.hpp"
#include "config/config.h"
#include "utils/atomic_file.h"
#include "utils/log.h"
#include "utils/app_paths.h"
#include "utils/string_utils.h"
#include "utils/language_metadata.h"
#include <borealis/extern/nlohmann/json.hpp>

struct Game;
extern std::vector<Game> g_games;

inline std::shared_ptr<const std::vector<Game>> g_catalogSnapshot = std::make_shared<const std::vector<Game>>();
inline std::mutex g_catalogMutex;

inline std::shared_ptr<const std::vector<Game>> getCatalogSnapshot() {
    std::lock_guard<std::mutex> lock(g_catalogMutex);
    return g_catalogSnapshot;
}

inline void setCatalogSnapshot(std::shared_ptr<const std::vector<Game>> snapshot) {
    std::lock_guard<std::mutex> lock(g_catalogMutex);
    g_catalogSnapshot = snapshot ? snapshot : std::make_shared<const std::vector<Game>>();
}

inline void setCatalogSnapshot(std::vector<Game> games) {
    auto newSnapshot = std::make_shared<const std::vector<Game>>(std::move(games));
    std::lock_guard<std::mutex> lock(g_catalogMutex);
    g_catalogSnapshot = newSnapshot;
}

// Cleans retro game titles by preserving leading compilation tags like [2 in 1] or [3 in 1],
// stripping leading NDS/3DS release numbers ("1627 - ", "XXXX - "),
// and stripping trailing release metadata like [SLUS-00123], [NTSC], [RUS], [ENG], etc.
inline std::string cleanRetroTitle(const std::string& title) {
    if (title.empty()) return "";
    
    std::string s = title;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.erase(s.begin());
    }

    // Strip leading NDS/3DS scene release number ("1627 - Title" or "XXXX - Title")
    {
        size_t dash = s.find(" - ");
        if (dash >= 3 && dash <= 5) {
            bool allReleasePrefix = true;
            for (size_t i = 0; i < dash; ++i) {
                unsigned char ch = static_cast<unsigned char>(s[i]);
                if (!(std::isdigit(ch) || ch == 'X' || ch == 'x')) {
                    allReleasePrefix = false;
                    break;
                }
            }
            if (allReleasePrefix) {
                s = s.substr(dash + 3);
                while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
                    s.erase(s.begin());
                }
            }
        }
    }

    // Strip leading corrupted / empty brackets like [?] or [ ]
    if (s.size() >= 3 && s.front() == '[') {
        size_t close = s.find(']');
        if (close != std::string::npos && close <= 4) {
            bool hasLetters = false;
            for (size_t i = 1; i < close; ++i) {
                unsigned char ch = static_cast<unsigned char>(s[i]);
                if (std::isalnum(ch)) hasLetters = true;
            }
            if (!hasLetters) {
                s = s.substr(close + 1);
                while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
                    s.erase(s.begin());
                }
            }
        }
    }

    // Strip trailing bracketed tags from right to left
    while (!s.empty()) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
            s.pop_back();
        }
        if (s.empty()) break;

        if (s.back() == ']') {
            size_t open = s.rfind('[');
            if (open == 0 || open == std::string::npos) break;
            s = s.substr(0, open);
        } else if (s.back() == ')') {
            size_t open = s.rfind('(');
            if (open == 0 || open == std::string::npos) break;
            std::string inside = s.substr(open + 1, s.size() - open - 2);
            if (inside.find("compilation") != std::string::npos ||
                inside.find("ENG") != std::string::npos ||
                inside.find("RUS") != std::string::npos) {
                s = s.substr(0, open);
            } else {
                break;
            }
        } else {
            break;
        }
    }

    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }

    if (s.empty()) return title;
    return s;
}

// Clean title: removes everything from the first '[' to the end of string, and trims trailing spaces
inline std::string cleanTitle(const std::string& title) {
    size_t pos = title.find('[');
    if (pos == std::string::npos) return title;
    if (pos == 0) return cleanRetroTitle(title);
    std::string cleaned = title.substr(0, pos);
    while (!cleaned.empty() && std::isspace(static_cast<unsigned char>(cleaned.back()))) {
        cleaned.pop_back();
    }
    return cleaned.empty() ? cleanRetroTitle(title) : cleaned;
}

// Normalize title for sorting by skipping leading punctuation and symbols
inline std::string_view normalizeTitleForSortView(std::string_view title) {
    std::string_view s = title;
    size_t pos = title.find('[');
    if (pos != std::string_view::npos && pos > 0) {
        s = title.substr(0, pos);
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
            s.remove_suffix(1);
        }
        if (s.empty()) s = title;
    }
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c <= 32 || c == '[' || c == '(' || c == '"' || c == '\'' ||
            c == '-' || c == '.' || c == '_' || c == '#' || c == '!' ||
            c == '?' || c == '~' || c == ':' || c == '/' || c == '\\' ||
            c == '+' || c == '=' || c == '*' || c == '@' || c == '$' ||
            c == '%' || c == '^' || c == '&') {
            i++;
        } else {
            break;
        }
    }
    return (i > 0) ? s.substr(i) : s;
}

inline std::string normalizeTitleForSort(const std::string& title) {
    return std::string(normalizeTitleForSortView(title));
}

inline std::string computeSortKey(const std::string& title) {
    return util::toLowerUtf8(normalizeTitleForSortView(title));
}

// One game inside a release, from the torrent's file names. A release can hold
// several games (Coffee Talk / Episode 2 / Tokyo), each with its own ID and
// update; the single title_id of the release names only one of them.
struct ReleaseTitle {
    uint64_t app_id = 0;            // application ID (low 13 bits clear)
    uint32_t update_version = 0;    // newest update in the release, N << 16
    bool update_known = false;      // the files carry [vN]: 0 = base game only
    std::string version;            // "1.2" from the file names, "" = unknown
};

// One playable variant of a retro game (original region dump, translation, or hack).
struct RetroVariant {
    std::string id;        // stable variant key (e.g. "rv_<topic>_<hash>" or "rv_<topic>")
    std::string kind;      // "original" | "translation" | "hack"
    std::string label;     // human-readable label for variant picker
    std::string region;    // "USA", "EUR", "JPN", "RUS", "World"
    std::string lang;      // "ru", "en", "ja", ...
    std::string voice;     // "ru", "en", "ja", ""
    std::string author;    // translation team or hack author
    std::string format;    // "CHD", "BIN/CUE", "ISO", "NES", "GBA", ...
    std::string size;      // "1.37 GB", "128 KB"
    std::string topic_id;  // tracker topic id (for stats lookup)
    std::string magnet;    // magnet link (or resolved from sources.romsets)
    std::string url;       // topic url (for QR)
    std::string file_path; // empty = full torrent; non-empty = file/folder path(s) inside romset
    std::string notes;     // short differentiator (voiceover, 60fps, MSU-1, undub...)

    bool isOriginal() const { return kind.empty() || kind == "original"; }
    bool isTranslation() const { return kind == "translation"; }
    bool isHack() const { return kind == "hack"; }
};

struct Game {
    std::string title;
    std::string title_id;
    std::string size;
    std::string magnet;
    std::string topic_id;
    std::string url;
    std::string year;
    std::string genre;
    std::string developer;
    std::string publisher;
    std::string image_format;
    std::string interface_lang;
    std::string voice_lang;
    std::string languages;
    std::string cover;
    std::vector<std::string> screenshots;
    std::string description;
    std::string multiplayer;
    bool is_romset = false;
    std::string content_type;
    std::string sort_key;
    // Newest update package in the release (Nintendo's number, N << 16), 0 = unknown.
    // Filled by the catalog builder from the torrent file list.
    uint32_t update_version = 0;
    // Game version shipped in the release ("1.0.3"), "" = unknown. Filled by
    // the catalog builder from the topic ("Версия игры: ...") or file names.
    std::string version;
    // Every game in the release (catalog field "titles"), empty in older
    // catalogs. See catalog::releaseAppIds / catalog::titleVersion.
    std::vector<ReleaseTitle> titles;
    // Retro catalog v2 fields (empty for Switch/PC releases).
    std::vector<RetroVariant> variants;
    uint8_t rating = 0;
    std::string alt_titles;
};

inline bool isRetroGame(const Game& g) {
    return g.content_type.rfind("retro:", 0) == 0 ||
           g.content_type.rfind("retro_romset:", 0) == 0 ||
           !g.variants.empty();
}

inline std::string getRetroConsoleId(const Game& g) {
    if (g.content_type.rfind("retro:", 0) == 0) {
        return g.content_type.substr(6);
    }
    if (g.content_type.rfind("retro_romset:", 0) == 0) {
        return g.content_type.substr(13);
    }
    return "";
}

// Catalog field "titles": "ID:update:version;ID:update:version", e.g.
// "010066200E1E6000:524288:;01004670193D6000:196608:1.2". The update is
// empty when the files carry no [vN]. A string, not an array: the streaming
// parser before 2.21 ends the whole game list at a nested array's end.
inline std::vector<ReleaseTitle> parseReleaseTitles(const std::string& s) {
    std::vector<ReleaseTitle> out;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t semi = s.find(';', pos);
        if (semi == std::string::npos) semi = s.size();
        std::string entry = s.substr(pos, semi - pos);
        pos = semi + 1;
        size_t c1 = entry.find(':');
        std::string id = entry.substr(0, c1);
        if (id.size() != 16) continue;
        char* endp = nullptr;
        unsigned long long v = std::strtoull(id.c_str(), &endp, 16);
        if (!endp || *endp != '\0' || v == 0) continue;
        ReleaseTitle t;
        t.app_id = static_cast<uint64_t>(v) & ~0x1FFFULL;
        if (c1 != std::string::npos) {
            size_t c2 = entry.find(':', c1 + 1);
            std::string upd = entry.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1);
            if (!upd.empty()) {
                char* uend = nullptr;
                unsigned long long u = std::strtoull(upd.c_str(), &uend, 10);
                if (uend && *uend == '\0' && u <= 0xFFFFFFFFULL) {
                    t.update_version = static_cast<uint32_t>(u);
                    t.update_known = true;
                }
            }
            if (c2 != std::string::npos) t.version = entry.substr(c2 + 1);
        }
        out.push_back(std::move(t));
    }
    return out;
}

inline std::string releaseTitlesToString(const std::vector<ReleaseTitle>& titles) {
    std::string out;
    for (const auto& t : titles) {
        char hex[24];
        std::snprintf(hex, sizeof(hex), "%016llX", static_cast<unsigned long long>(t.app_id));
        if (!out.empty()) out += ';';
        out += hex;
        out += ':';
        if (t.update_known) out += std::to_string(t.update_version);
        out += ':';
        out += t.version;
    }
    return out;
}

// Heuristic and flag checker for romsets / multi-game collections
inline bool isRomsetGame(const Game& g) {
    if (g.is_romset) return true;
    if (g.content_type == "romset") return true;

    // Fast keyword check in lowercase title using UTF-8 case folding
    std::string lower = util::toLowerUtf8(g.title);

    if (lower.find("сборник") != std::string::npos ||
        lower.find("ромсет") != std::string::npos ||
        lower.find("антология") != std::string::npos ||
        lower.find("коллекция") != std::string::npos ||
        lower.find("полный комплект") != std::string::npos ||
        lower.find("romset") != std::string::npos ||
        lower.find("collection") != std::string::npos ||
        lower.find("anthology") != std::string::npos ||
        lower.find("complete set") != std::string::npos ||
        lower.find("in 1") != std::string::npos ||
        lower.find("in-1") != std::string::npos ||
        lower.find("в 1") != std::string::npos) {
        return true;
    }
    return false;
}

// True when `text` holds `word` as a whole ASCII word ("nup" in "NUP, repack"
// but not in "Nupi").
inline bool containsAsciiWord(const std::string& text, const char* word) {
    const size_t n = std::strlen(word);
    auto isWordChar = [](unsigned char c) { return std::isalnum(c) != 0; };
    for (size_t pos = text.find(word); pos != std::string::npos; pos = text.find(word, pos + 1)) {
        bool startOk = pos == 0 || !isWordChar(static_cast<unsigned char>(text[pos - 1]));
        bool endOk = pos + n >= text.size() || !isWordChar(static_cast<unsigned char>(text[pos + n]));
        if (startOk && endOk) return true;
    }
    return false;
}

// Nintendo Switch 2 releases (NUP image format, "[Nintendo Switch 2]" in the
// title) cannot be installed on a Switch: they never enter the catalog.
inline bool isUnsupportedRelease(const Game& g) {
    std::string title = util::toLowerUtf8(g.title);
    if (title.find("[nintendo switch 2]") != std::string::npos) return true;
    if (containsAsciiWord(util::toLowerUtf8(g.image_format), "nup")) return true;
    // Format tags in the title: "[NUP]", "[NUP][RUS]".
    for (size_t open = title.find('['); open != std::string::npos; open = title.find('[', open + 1)) {
        size_t close = title.find(']', open + 1);
        if (close == std::string::npos) break;
        if (containsAsciiWord(title.substr(open + 1, close - open - 1), "nup")) return true;
    }
    return false;
}

inline void dropUnsupportedReleases(std::vector<Game>& games) {
    size_t before = games.size();
    games.erase(std::remove_if(games.begin(), games.end(), isUnsupportedRelease), games.end());
    if (games.size() != before) {
        util::logLine("GameData: skipped " + std::to_string(before - games.size()) +
                      " Switch 2 (NUP) releases");
    }
}

inline std::string safeGetStr(const nlohmann::json& j, const std::string& key) {
    if (!j.contains(key) || j[key].is_null()) return "";
    try {
        if (j[key].is_string()) return j[key].get<std::string>();
        if (j[key].is_number()) return std::to_string(j[key].get<double>());
        if (j[key].is_boolean()) return j[key].get<bool>() ? "true" : "false";
    } catch (...) {}
    return "";
}

// nlohmann::json deserialization
inline void from_json(const nlohmann::json& j, RetroVariant& v) {
    v.id = safeGetStr(j, "id");
    v.kind = safeGetStr(j, "kind");
    v.label = safeGetStr(j, "label");
    v.region = safeGetStr(j, "region");
    v.lang = safeGetStr(j, "lang");
    v.voice = safeGetStr(j, "voice");
    v.author = safeGetStr(j, "author");
    v.format = safeGetStr(j, "format");
    v.size = safeGetStr(j, "size");
    v.topic_id = safeGetStr(j, "topic_id");
    v.magnet = safeGetStr(j, "magnet");
    v.url = safeGetStr(j, "url");
    v.file_path = safeGetStr(j, "file_path");
    v.notes = safeGetStr(j, "notes");
}

inline void to_json(nlohmann::json& j, const RetroVariant& v) {
    j = nlohmann::json{
        {"id", v.id},
        {"kind", v.kind},
        {"label", v.label},
        {"region", v.region},
        {"lang", v.lang},
        {"voice", v.voice},
        {"author", v.author},
        {"format", v.format},
        {"size", v.size},
        {"topic_id", v.topic_id},
        {"magnet", v.magnet},
        {"url", v.url},
        {"file_path", v.file_path},
        {"notes", v.notes}
    };
}

inline void from_json(const nlohmann::json& j, Game& g) {
    g.title = safeGetStr(j, "title");
    g.title_id = safeGetStr(j, "title_id");
    g.size = safeGetStr(j, "size");
    g.magnet = safeGetStr(j, "magnet");
    g.topic_id = safeGetStr(j, "topic_id");
    if (g.topic_id.empty()) g.topic_id = safeGetStr(j, "id");
    g.url = safeGetStr(j, "url");
    g.year = safeGetStr(j, "year");
    g.genre = safeGetStr(j, "genre");
    g.developer = safeGetStr(j, "developer");
    g.publisher = safeGetStr(j, "publisher");
    g.image_format = safeGetStr(j, "image_format");
    g.interface_lang = safeGetStr(j, "interface_lang");
    g.voice_lang = safeGetStr(j, "voice_lang");
    g.languages = safeGetStr(j, "languages");
    g.cover = safeGetStr(j, "cover");
    
    g.screenshots.clear();
    if (j.contains("screenshots") && j["screenshots"].is_array()) {
        for (const auto& item : j["screenshots"]) {
            if (item.is_string()) {
                g.screenshots.push_back(item.get<std::string>());
            }
        }
    }
    
    g.description = safeGetStr(j, "description");
    g.multiplayer = safeGetStr(j, "multiplayer");
    {
        std::string uv = safeGetStr(j, "update_version");
        g.update_version = uv.empty() ? 0 : static_cast<uint32_t>(std::strtoul(uv.c_str(), nullptr, 10));
    }
    g.version = safeGetStr(j, "version");
    g.titles = parseReleaseTitles(safeGetStr(j, "titles"));

    g.variants.clear();
    if (j.contains("variants") && j["variants"].is_array()) {
        for (const auto& item : j["variants"]) {
            if (item.is_object()) {
                g.variants.push_back(item.get<RetroVariant>());
            }
        }
    }
    g.rating = 0;
    if (j.contains("rating")) {
        try {
            int r = 0;
            if (j["rating"].is_number()) r = static_cast<int>(j["rating"].get<double>());
            else if (j["rating"].is_string()) r = std::atoi(j["rating"].get<std::string>().c_str());
            g.rating = static_cast<uint8_t>(std::clamp(r, 0, 100));
        } catch (...) {}
    }
    g.alt_titles = safeGetStr(j, "alt_titles");

    g.is_romset = false;
    if (j.contains("is_romset")) {
        try {
            if (j["is_romset"].is_boolean()) g.is_romset = j["is_romset"].get<bool>();
            else if (j["is_romset"].is_number()) g.is_romset = (j["is_romset"].get<int>() != 0);
            else if (j["is_romset"].is_string()) g.is_romset = (j["is_romset"].get<std::string>() == "true" || j["is_romset"].get<std::string>() == "1");
        } catch (...) {}
    }
    g.content_type = safeGetStr(j, "content_type");
    if (!g.is_romset && isRomsetGame(g)) {
        g.is_romset = true;
    }
    g.sort_key = computeSortKey(g.title);
}

// nlohmann::json serialization
inline void to_json(nlohmann::json& j, const Game& g) {
    j = nlohmann::json{
        {"title", g.title},
        {"title_id", g.title_id},
        {"size", g.size},
        {"magnet", g.magnet},
        {"topic_id", g.topic_id},
        {"url", g.url},
        {"year", g.year},
        {"genre", g.genre},
        {"developer", g.developer},
        {"publisher", g.publisher},
        {"image_format", g.image_format},
        {"interface_lang", g.interface_lang},
        {"voice_lang", g.voice_lang},
        {"cover", g.cover},
        {"screenshots", g.screenshots},
        {"description", g.description},
        {"multiplayer", g.multiplayer},
        {"is_romset", g.is_romset},
        {"content_type", g.content_type},
        {"update_version", g.update_version},
        {"version", g.version}
    };
    if (!g.titles.empty()) j["titles"] = releaseTitlesToString(g.titles);
    if (!g.languages.empty()) j["languages"] = g.languages;
    if (!g.variants.empty()) j["variants"] = g.variants;
    if (g.rating > 0) j["rating"] = g.rating;
    if (!g.alt_titles.empty()) j["alt_titles"] = g.alt_titles;
}


// Truncate a UTF-8 string to at most maxCodepoints Unicode codepoints,
// appending an ellipsis if the string was longer.
// This is used for catalog card titles to guarantee text never overflows
// the fixed-width 150px label box regardless of Yoga layout quirks.
inline std::string truncateCatalogTitle(const std::string& s, size_t maxCodepoints = 16) {
    size_t count = 0;
    size_t i = 0;
    while (i < s.size() && count < maxCodepoints) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if      (c < 0x80)  i += 1;
        else if (c < 0xE0)  i += 2;
        else if (c < 0xF0)  i += 3;
        else                 i += 4;
        ++count;
    }
    if (i >= s.size()) return s;          // fits — return as-is
    // Find byte boundary to cut cleanly
    return s.substr(0, i) + "\u2026";    // U+2026 HORIZONTAL ELLIPSIS
}

struct GameLangBadge {
    std::string text;
    NVGcolor color;
};

inline std::string resolveEffectiveBadgeLocale(const std::string& catalogLang,
                                               const std::string& activeCatalogLangKey,
                                               const std::string& uiLocale) {
    if (!catalogLang.empty() && catalogLang != "auto") {
        if (catalogLang.rfind("zh", 0) == 0) {
            const std::string uiLow = util::toLowerUtf8(uiLocale);
            if (uiLow == "zh-hant" || uiLow == "zh-tw" || uiLow == "zh-hk" || uiLow == "zh-mo") {
                return uiLocale;
            }
        }
        return catalogLang;
    }
    if (!uiLocale.empty()) return uiLocale;
    return activeCatalogLangKey;
}

inline std::string getActiveBadgeLocale() {
    const auto& cfg = config::ConfigManager::instance();
    return resolveEffectiveBadgeLocale(
        cfg.getCatalogLanguage(),
        cfg.getActiveCatalogLangKey(),
        brls::Application::getLocale());
}

inline util::LanguageMask badgeLanguageMask(const std::string& interface_lang,
                                            const std::string& languages = "") {
    util::LanguageMask mask = 0;
    if (!util::isPlaceholderValue(interface_lang)) {
        mask |= util::metadataLanguageMask(util::toLowerUtf8(interface_lang));
    }
    if (!util::isPlaceholderValue(languages)) {
        mask |= util::metadataLanguageMask(util::toLowerUtf8(languages));
    }
    return mask;
}

inline GameLangBadge getGameLangBadgeForMask(util::LanguageMask mask,
                                             const std::string& preferredLocale,
                                             const std::string& uiLocale = "") {
    const std::string effectiveUi = uiLocale.empty() ? preferredLocale : uiLocale;
    const std::string locale = util::toLowerUtf8(effectiveUi);
    const bool chineseUi = locale.rfind("zh", 0) == 0;
    const bool traditionalUi = (locale == "zh-hant" || locale == "zh-tw" || locale == "zh-hk" || locale == "zh-mo");
    const char* multiText = chineseUi ? (traditionalUi ? "多語" : "多语") : "MULTI";
    const auto colorPreferred = nvgRGBA(229, 57, 53, 225);
    const auto colorEng = nvgRGBA(30, 136, 229, 225);
    const auto colorMulti = nvgRGBA(123, 31, 162, 225);
    const auto colorDefault = nvgRGBA(55, 71, 79, 225);

    if (!mask) return {multiText, colorDefault};

    const bool multi = util::metadataIsMulti(mask);
    auto labelForBit = [mask, chineseUi, traditionalUi](util::LanguageMask bit) -> std::string {
        if (bit & util::LangChinese) return util::chineseLanguageLabel(mask, chineseUi, traditionalUi);
        if (bit & util::LangRus) return "RUS";
        if (bit & util::LangEng) return "ENG";
        if (bit & util::LangSpa) return "SPA";
        if (bit & util::LangFra) return "FRA";
        if (bit & util::LangGer) return "GER";
        if (bit & util::LangIta) return "ITA";
        if (bit & util::LangJpn) return "JPN";
        if (bit & util::LangPor) return "POR";
        if (bit & util::LangAra) return "ARA";
        if (bit & util::LangKor) return "KOR";
        if (bit & util::LangHun) return "HUN";
        if (bit & util::LangUkr) return "UKR";
        return "";
    };

    const auto prefMask = util::localeToPreferredLanguageMask(preferredLocale);
    if (prefMask != 0 && (mask & prefMask) != 0) {
        if (prefMask == util::LangEng) {
            return {multi ? (std::string("ENG • ") + multiText) : std::string("ENG"), colorEng};
        }
        const std::string label = labelForBit(prefMask);
        if (!label.empty()) {
            const auto other = mask & ~prefMask;
            if (other == util::LangEng) {
                return {label + " • ENG", colorPreferred};
            }
            return {multi ? (label + std::string(" • ") + multiText) : label, colorPreferred};
        }
    }

    if (mask & util::LangEng) {
        return {multi ? (std::string("ENG • ") + multiText) : std::string("ENG"), colorEng};
    }

    static constexpr util::LanguageMask kFallbackOrder[] = {
        util::LangChinese, util::LangJpn, util::LangRus, util::LangSpa,
        util::LangFra, util::LangGer, util::LangIta, util::LangPor,
        util::LangAra, util::LangKor, util::LangHun, util::LangUkr
    };
    for (util::LanguageMask bit : kFallbackOrder) {
        if (mask & bit) {
            const std::string label = labelForBit(bit);
            if (!label.empty()) {
                return {label + (multi ? std::string(" • ") + multiText : ""), multi ? colorMulti : colorDefault};
            }
        }
    }
    return {multiText, colorMulti};
}

inline GameLangBadge getGameLangBadge(const Game& game,
                                      const std::string& preferredLocale,
                                      const std::string& uiLocale = "") {
    const bool hasIface = !util::isPlaceholderValue(game.interface_lang);
    const bool hasLangs = !util::isPlaceholderValue(game.languages);
    if (!hasIface && !hasLangs) return {"", nvgRGBA(0, 0, 0, 0)};
    return getGameLangBadgeForMask(badgeLanguageMask(game.interface_lang, game.languages),
                                   preferredLocale, uiLocale);
}

inline GameLangBadge getGameLangBadge(const std::string& interface_lang, const std::string& appLocale = "") {
    if (util::isPlaceholderValue(interface_lang)) return {"", nvgRGBA(0, 0, 0, 0)};
    const auto mask = util::metadataLanguageMask(util::toLowerUtf8(interface_lang));
    return getGameLangBadgeForMask(mask, appLocale, appLocale);
}

// Extract language badge: gets the portion inside the brackets of interface_lang (e.g. "[RUS / ENG]" -> "RUS / ENG")
inline std::string extractLangBadge(const std::string& interface_lang) {
    return getGameLangBadge(interface_lang).text;
}

// Fast file reading into a preallocated std::string buffer
inline bool readFileFast(const std::string& path, std::string& out) {
    FILE* f = fopen(path.c_str(), "rb");
    // A crash between the two renames of util::atomicWriteFile leaves only
    // the .bak copy.
    if (!f) f = fopen((path + ".bak").c_str(), "rb");
    if (!f) return false;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long size = ftell(f);
    if (size < 0) {
        fclose(f);
        return false;
    }
    fseek(f, 0, SEEK_SET);

    out.resize(static_cast<size_t>(size));
    if (size > 0) {
        // One fread of the whole file: a stdio buffer would only add a copy.
        size_t readBytes = fread(&out[0], 1, static_cast<size_t>(size), f);
        if (readBytes != static_cast<size_t>(size)) {
            out.resize(readBytes);
        }
    }
    fclose(f);
    return true;
}

// SAX Consumer for streaming JSON directly into Game structs (zero DOM/AST allocations)
class GameSaxConsumer {
public:
    struct RomsetSource {
        std::string id;
        std::string topic_id;
        std::string magnet;
        std::string url;
    };

    std::vector<Game>& games;
    Game currentGame;
    RetroVariant currentVariant;
    std::string currentVariantSourceId;
    RomsetSource currentRomset;
    std::unordered_map<std::string, RomsetSource> romsetSources;

    std::string currentKey;
    int arrayDepth = 0;
    int objectDepth = 0;
    int gameObjectDepth = -1;
    int gamesArrayDepth = -1;
    int screenshotsArrayDepth = -1;
    int variantsArrayDepth = -1;
    int variantObjectDepth = -1;
    int sourcesObjectDepth = -1;
    int romsetsArrayDepth = -1;
    int romsetObjectDepth = -1;

    bool inGamesArray = false;
    bool inGameObject = false;
    bool inScreenshots = false;
    bool inVariants = false;
    bool inVariantObject = false;
    bool inSources = false;
    bool inRomsets = false;
    bool inRomsetObject = false;

    explicit GameSaxConsumer(std::vector<Game>& out_games) : games(out_games) {}

    bool null() { return true; }

    bool boolean(bool val) {
        if (inGameObject && objectDepth == gameObjectDepth && !inScreenshots && !inVariants) {
            if (currentKey == "is_romset") {
                currentGame.is_romset = val;
            } else {
                assignGameValue(val ? "true" : "false");
            }
        }
        return true;
    }

    bool number_integer(int64_t val) {
        if (inVariantObject && objectDepth == variantObjectDepth) {
            assignVariantValue(std::to_string(val));
        } else if (inRomsetObject && objectDepth == romsetObjectDepth) {
            assignRomsetValue(std::to_string(val));
        } else if (inGameObject && objectDepth == gameObjectDepth && !inScreenshots && !inVariants) {
            if (currentKey == "is_romset") {
                currentGame.is_romset = (val != 0);
            } else if (currentKey == "rating") {
                currentGame.rating = static_cast<uint8_t>(std::clamp<int64_t>(val, 0, 100));
            } else {
                assignGameValue(std::to_string(val));
            }
        }
        return true;
    }

    bool number_unsigned(uint64_t val) {
        if (inVariantObject && objectDepth == variantObjectDepth) {
            assignVariantValue(std::to_string(val));
        } else if (inRomsetObject && objectDepth == romsetObjectDepth) {
            assignRomsetValue(std::to_string(val));
        } else if (inGameObject && objectDepth == gameObjectDepth && !inScreenshots && !inVariants) {
            if (currentKey == "is_romset") {
                currentGame.is_romset = (val != 0);
            } else if (currentKey == "rating") {
                currentGame.rating = static_cast<uint8_t>(std::min<uint64_t>(val, 100));
            } else {
                assignGameValue(std::to_string(val));
            }
        }
        return true;
    }

    bool number_float(double val, const std::string& s) {
        if (inVariantObject && objectDepth == variantObjectDepth) {
            assignVariantValue(s.empty() ? std::to_string(val) : s);
        } else if (inRomsetObject && objectDepth == romsetObjectDepth) {
            assignRomsetValue(s.empty() ? std::to_string(val) : s);
        } else if (inGameObject && objectDepth == gameObjectDepth && !inScreenshots && !inVariants) {
            if (currentKey == "rating") {
                int r = static_cast<int>(val + 0.5);
                currentGame.rating = static_cast<uint8_t>(std::clamp(r, 0, 100));
            } else {
                assignGameValue(s.empty() ? std::to_string(val) : s);
            }
        }
        return true;
    }

    bool string(std::string& val) {
        if (inScreenshots && arrayDepth == screenshotsArrayDepth) {
            currentGame.screenshots.push_back(std::move(val));
        } else if (inVariantObject && objectDepth == variantObjectDepth) {
            assignVariantValue(std::move(val));
        } else if (inRomsetObject && objectDepth == romsetObjectDepth) {
            assignRomsetValue(std::move(val));
        } else if (inGameObject && objectDepth == gameObjectDepth && !inVariants) {
            assignGameValue(std::move(val));
        }
        return true;
    }

    bool binary(nlohmann::json::binary_t& /*val*/) { return true; }

    bool start_object(std::size_t /*elements*/) {
        objectDepth++;
        if (inRomsets && !inRomsetObject && arrayDepth == romsetsArrayDepth) {
            inRomsetObject = true;
            romsetObjectDepth = objectDepth;
            currentRomset = RomsetSource{};
        } else if (!inGamesArray && objectDepth == 2 && currentKey == "sources") {
            inSources = true;
            sourcesObjectDepth = objectDepth;
        } else if (inVariants && !inVariantObject && arrayDepth == variantsArrayDepth) {
            inVariantObject = true;
            variantObjectDepth = objectDepth;
            currentVariant = RetroVariant{};
            currentVariantSourceId.clear();
        } else if (inGamesArray && !inGameObject && !inScreenshots && !inVariants && arrayDepth == gamesArrayDepth) {
            inGameObject = true;
            gameObjectDepth = objectDepth;
            currentGame = Game{};
        }
        return true;
    }

    bool key(std::string& val) {
        currentKey = std::move(val);
        return true;
    }

    bool end_object() {
        if (inRomsetObject && objectDepth == romsetObjectDepth) {
            if (!currentRomset.id.empty()) {
                romsetSources[currentRomset.id] = std::move(currentRomset);
            }
            inRomsetObject = false;
            romsetObjectDepth = -1;
        } else if (inSources && objectDepth == sourcesObjectDepth) {
            inSources = false;
            sourcesObjectDepth = -1;
        } else if (inVariantObject && objectDepth == variantObjectDepth) {
            if (!currentVariantSourceId.empty()) {
                auto it = romsetSources.find(currentVariantSourceId);
                if (it != romsetSources.end()) {
                    if (currentVariant.magnet.empty()) currentVariant.magnet = it->second.magnet;
                    if (currentVariant.topic_id.empty()) currentVariant.topic_id = it->second.topic_id;
                    if (currentVariant.url.empty()) currentVariant.url = it->second.url;
                }
            }
            if (!currentVariant.magnet.empty() || !currentVariant.topic_id.empty() || !currentVariant.label.empty()) {
                currentGame.variants.push_back(std::move(currentVariant));
            }
            inVariantObject = false;
            variantObjectDepth = -1;
        } else if (inGameObject && objectDepth == gameObjectDepth) {
            if (!currentGame.title.empty()) {
                if (!currentGame.is_romset && isRomsetGame(currentGame)) {
                    currentGame.is_romset = true;
                }
                currentGame.sort_key = computeSortKey(currentGame.title);
                games.push_back(std::move(currentGame));
            }
            inGameObject = false;
            gameObjectDepth = -1;
        }
        objectDepth--;
        return true;
    }

    bool start_array(std::size_t /*elements*/) {
        arrayDepth++;
        if (inSources && !inRomsets && objectDepth == sourcesObjectDepth && currentKey == "romsets") {
            inRomsets = true;
            romsetsArrayDepth = arrayDepth;
        } else if (!inGamesArray && !inSources) {
            if (arrayDepth == 1 && objectDepth == 0) {
                // Root is an array of games: [ { ... }, { ... } ]
                inGamesArray = true;
                gamesArrayDepth = arrayDepth;
            } else if (objectDepth == 1 && (currentKey == "games" || currentKey == "entries")) {
                // Root is an object containing "games" or "entries": { "games": [ ... ] }
                inGamesArray = true;
                gamesArrayDepth = arrayDepth;
            }
        } else if (inGameObject && objectDepth == gameObjectDepth) {
            if (currentKey == "screenshots") {
                inScreenshots = true;
                screenshotsArrayDepth = arrayDepth;
            } else if (currentKey == "variants") {
                inVariants = true;
                variantsArrayDepth = arrayDepth;
            }
        }
        return true;
    }

    bool end_array() {
        if (inScreenshots && arrayDepth == screenshotsArrayDepth) {
            inScreenshots = false;
            screenshotsArrayDepth = -1;
        } else if (inVariants && arrayDepth == variantsArrayDepth) {
            inVariants = false;
            variantsArrayDepth = -1;
        } else if (inRomsets && arrayDepth == romsetsArrayDepth) {
            inRomsets = false;
            romsetsArrayDepth = -1;
        } else if (inGamesArray && arrayDepth == gamesArrayDepth) {
            inGamesArray = false;
            gamesArrayDepth = -1;
        }
        arrayDepth--;
        return true;
    }

    bool parse_error(std::size_t position, const std::string& /*last_token*/, const nlohmann::detail::exception& ex) {
        util::logLine("GameData: SAX parse error at position " + std::to_string(position) + ": " + ex.what());
        return false;
    }

private:
    void assignGameValue(std::string val) {
        if (currentKey == "title") currentGame.title = std::move(val);
        else if (currentKey == "title_id") currentGame.title_id = std::move(val);
        else if (currentKey == "size") currentGame.size = std::move(val);
        else if (currentKey == "magnet") currentGame.magnet = std::move(val);
        else if (currentKey == "topic_id") currentGame.topic_id = std::move(val);
        else if (currentKey == "id" && currentGame.topic_id.empty()) currentGame.topic_id = std::move(val);
        else if (currentKey == "url") currentGame.url = std::move(val);
        else if (currentKey == "year") currentGame.year = std::move(val);
        else if (currentKey == "genre") currentGame.genre = std::move(val);
        else if (currentKey == "developer") currentGame.developer = std::move(val);
        else if (currentKey == "publisher") currentGame.publisher = std::move(val);
        else if (currentKey == "image_format") currentGame.image_format = std::move(val);
        else if (currentKey == "interface_lang") currentGame.interface_lang = std::move(val);
        else if (currentKey == "voice_lang") currentGame.voice_lang = std::move(val);
        else if (currentKey == "languages") currentGame.languages = std::move(val);
        else if (currentKey == "cover") currentGame.cover = std::move(val);
        else if (currentKey == "description") currentGame.description = std::move(val);
        else if (currentKey == "multiplayer") currentGame.multiplayer = std::move(val);
        else if (currentKey == "is_romset") currentGame.is_romset = (val == "true" || val == "1");
        else if (currentKey == "content_type") currentGame.content_type = std::move(val);
        else if (currentKey == "update_version") currentGame.update_version = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        else if (currentKey == "version") currentGame.version = std::move(val);
        else if (currentKey == "titles") currentGame.titles = parseReleaseTitles(val);
        else if (currentKey == "alt_titles") currentGame.alt_titles = std::move(val);
        else if (currentKey == "rating") {
            int r = std::atoi(val.c_str());
            currentGame.rating = static_cast<uint8_t>(std::clamp(r, 0, 100));
        }
    }

    void assignVariantValue(std::string val) {
        if (currentKey == "id") currentVariant.id = std::move(val);
        else if (currentKey == "kind") currentVariant.kind = std::move(val);
        else if (currentKey == "label") currentVariant.label = std::move(val);
        else if (currentKey == "region") currentVariant.region = std::move(val);
        else if (currentKey == "lang") currentVariant.lang = std::move(val);
        else if (currentKey == "voice") currentVariant.voice = std::move(val);
        else if (currentKey == "author") currentVariant.author = std::move(val);
        else if (currentKey == "format") currentVariant.format = std::move(val);
        else if (currentKey == "size") currentVariant.size = std::move(val);
        else if (currentKey == "topic_id") currentVariant.topic_id = std::move(val);
        else if (currentKey == "magnet") currentVariant.magnet = std::move(val);
        else if (currentKey == "url") currentVariant.url = std::move(val);
        else if (currentKey == "file_path") currentVariant.file_path = std::move(val);
        else if (currentKey == "notes") currentVariant.notes = std::move(val);
        else if (currentKey == "source_id") currentVariantSourceId = std::move(val);
    }

    void assignRomsetValue(std::string val) {
        if (currentKey == "id") currentRomset.id = std::move(val);
        else if (currentKey == "topic_id") currentRomset.topic_id = std::move(val);
        else if (currentKey == "magnet") currentRomset.magnet = std::move(val);
        else if (currentKey == "url") currentRomset.url = std::move(val);
    }
};

inline std::vector<Game> parseGamesFromJsonString(const std::string& jsonContent);

// Fast streaming JSON parser directly from file (avoids buffering 25MB string & 250MB AST in RAM)
inline std::vector<Game> parseGamesFromFileStream(const std::string& filePath) {
    util::logLine("GameData: parsing games from file: " + filePath);
    std::string content;
    if (!readFileFast(filePath, content) || content.empty()) {
        util::logLine("GameData: failed to read file for parsing: " + filePath);
        return {};
    }

    auto games = parseGamesFromJsonString(content);
    std::string().swap(content); // Release 25MB file buffer immediately
    return games;
}

// Parse games directly from a JSON string in memory using lightweight SAX
inline std::vector<Game> parseGamesFromJsonString(const std::string& jsonContent) {
    util::logLine("GameData: parsing games from JSON string (size=" + std::to_string(jsonContent.size()) + ")");
    std::vector<Game> games;
    if (jsonContent.empty()) return games;

    games.reserve(8000);
    GameSaxConsumer consumer(games);
    bool ok = nlohmann::json::sax_parse(jsonContent, &consumer);
    if (ok && !games.empty()) {
        util::logLine("GameData: SAX parsed from string, count=" + std::to_string(games.size()));
        dropUnsupportedReleases(games);
        return games;
    }
    if (!ok) {
        // Malformed or truncated JSON: whatever was parsed so far is a partial
        // catalog that callers would save over the good one. The DOM parser
        // below would fail on the same input (and needs ~10x the RAM).
        util::logLine("GameData: JSON is malformed, discarding " + std::to_string(games.size()) + " partially parsed games");
        games.clear();
        return games;
    }
    games.clear();

    // Fallback to DOM parse if needed
    try {
        nlohmann::json j = nlohmann::json::parse(jsonContent);
        if (j.is_array()) {
            games = j.get<std::vector<Game>>();
            util::logLine("GameData: fallback loaded array, count=" + std::to_string(games.size()));
        } else if (j.is_object()) {
            if (j.contains("games") && j["games"].is_array()) {
                games = j["games"].get<std::vector<Game>>();
            } else if (j.contains("entries") && j["entries"].is_array()) {
                games = j["entries"].get<std::vector<Game>>();
            }
        }
    } catch (const std::exception& e) {
        util::logLine(std::string("GameData: JSON parsing exception: ") + e.what());
    } catch (...) {
        util::logLine("GameData: JSON parsing unknown exception");
    }
    dropUnsupportedReleases(games);
    return games;
}

// Save games vector to high-speed binary cache directly streamed via 256KB I/O buffer (avoids 21MB RAM spike)
inline bool saveGamesToBinaryFile(const std::string& binPath, const std::vector<Game>& games) {
    if (games.empty()) return false;
    std::filesystem::path p(binPath);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    const std::string tmpPath = binPath + ".part";
    FILE* f = fopen(tmpPath.c_str(), "wb");
    if (!f) {
        util::logLine("GameData: failed to open bin file for writing: " + tmpPath);
        return false;
    }

    // 256 KB file buffer to eliminate small SD card writes without 20MB RAM allocation
    std::vector<char> ioBuf(256 * 1024);
    setvbuf(f, ioBuf.data(), _IOFBF, ioBuf.size());

    size_t totalWritten = 0;
    bool writeError = false;

    auto writeRaw = [&f, &totalWritten, &writeError](const void* ptr, size_t size) {
        if (writeError) return;
        if (fwrite(ptr, 1, size, f) != size) {
            writeError = true;
        } else {
            totalWritten += size;
        }
    };

    const char magic[8] = {'T', 'S', 'N', 'X', 'B', 'I', 'N', '2'};
    writeRaw(magic, 8);
    uint32_t version = 9;
    writeRaw(&version, sizeof(version));
    uint32_t count = static_cast<uint32_t>(games.size());
    writeRaw(&count, sizeof(count));

    auto writeStr = [&writeRaw](const std::string& s) {
        uint16_t len = static_cast<uint16_t>(std::min<size_t>(s.size(), 65535));
        writeRaw(&len, sizeof(len));
        if (len > 0) {
            writeRaw(s.data(), len);
        }
    };

    for (const auto& g : games) {
        if (writeError) break;
        writeStr(g.title);
        writeStr(g.title_id);
        writeStr(g.size);
        writeStr(g.magnet);
        writeStr(g.topic_id);
        writeStr(g.url);
        writeStr(g.year);
        writeStr(g.genre);
        writeStr(g.developer);
        writeStr(g.publisher);
        writeStr(g.image_format);
        writeStr(g.interface_lang);
        writeStr(g.voice_lang);
        writeStr(g.cover);

        uint16_t scCount = static_cast<uint16_t>(std::min<size_t>(g.screenshots.size(), 65535));
        writeRaw(&scCount, sizeof(scCount));
        for (size_t i = 0; i < scCount; ++i) {
            writeStr(g.screenshots[i]);
        }

        writeStr(g.description);
        writeStr(g.multiplayer);

        uint8_t is_rom = g.is_romset ? 1 : 0;
        writeRaw(&is_rom, sizeof(is_rom));
        writeStr(g.content_type);
        writeStr(g.sort_key.empty() ? computeSortKey(g.title) : g.sort_key);
        writeRaw(&g.update_version, sizeof(g.update_version));
        writeStr(g.version);
        // v7: games of the release
        uint16_t tCount = static_cast<uint16_t>(std::min<size_t>(g.titles.size(), 65535));
        writeRaw(&tCount, sizeof(tCount));
        for (size_t i = 0; i < tCount; ++i) {
            const ReleaseTitle& t = g.titles[i];
            writeRaw(&t.app_id, sizeof(t.app_id));
            writeRaw(&t.update_version, sizeof(t.update_version));
            uint8_t known = t.update_known ? 1 : 0;
            writeRaw(&known, sizeof(known));
            writeStr(t.version);
        }
        // v8: normalized TitleDB languages string
        writeStr(g.languages);
        // v9: retro rating, alt_titles, and variants
        writeRaw(&g.rating, sizeof(g.rating));
        writeStr(g.alt_titles);
        uint16_t vCount = static_cast<uint16_t>(std::min<size_t>(g.variants.size(), 65535));
        writeRaw(&vCount, sizeof(vCount));
        for (size_t i = 0; i < vCount; ++i) {
            const RetroVariant& rv = g.variants[i];
            writeStr(rv.id);
            writeStr(rv.kind);
            writeStr(rv.label);
            writeStr(rv.region);
            writeStr(rv.lang);
            writeStr(rv.voice);
            writeStr(rv.author);
            writeStr(rv.format);
            writeStr(rv.size);
            writeStr(rv.topic_id);
            writeStr(rv.magnet);
            writeStr(rv.url);
            writeStr(rv.file_path);
            writeStr(rv.notes);
        }
    }

    if (fflush(f) != 0) writeError = true;
    if (fclose(f) != 0) writeError = true;  // the final flush can fail on a full card

    bool ok = !writeError;
    if (ok) {
        ok = util::atomicReplaceFile(tmpPath, binPath);
    } else {
        std::remove(tmpPath.c_str());
    }
    util::logLine("GameData: saved binary cache to " + binPath + " count=" + std::to_string(games.size()) +
                  " size=" + std::to_string(totalWritten) + " bytes ok=" + std::to_string(ok));
    return ok;
}

// Load games vector from high-speed binary cache (<50ms for 7000+ games)
inline bool loadGamesFromBinaryFile(const std::string& binPath, std::vector<Game>& games, bool* out_needs_upgrade = nullptr) {
    std::string buffer;
    if (!readFileFast(binPath, buffer)) {
        return false;
    }
    if (buffer.size() < 16) {
        util::logLine("GameData: bin cache file too small (" + std::to_string(buffer.size()) + " bytes)");
        return false;
    }

    const char* ptr = buffer.data();
    const char* end = buffer.data() + buffer.size();

    const char magic[8] = {'T', 'S', 'N', 'X', 'B', 'I', 'N', '2'};
    if (std::memcmp(ptr, magic, 8) != 0) {
        util::logLine("GameData: bin cache magic mismatch");
        return false;
    }
    ptr += 8;

    uint32_t version = 0;
    std::memcpy(&version, ptr, sizeof(version));
    ptr += sizeof(version);
    if (version < 1 || version > 9) {
        util::logLine("GameData: bin cache unsupported version " + std::to_string(version));
        return false;
    }
    if (out_needs_upgrade) {
        *out_needs_upgrade = (version < 9);
    }

    uint32_t count = 0;
    std::memcpy(&count, ptr, sizeof(count));
    ptr += sizeof(count);

    auto readStr = [&ptr, end](std::string& s) -> bool {
        if (ptr + sizeof(uint16_t) > end) return false;
        uint16_t len = 0;
        std::memcpy(&len, ptr, sizeof(len));
        ptr += sizeof(len);
        if (ptr + len > end) return false;
        s.assign(ptr, len);
        ptr += len;
        return true;
    };

    games.clear();
    // Every record has at least five 2-byte string lengths: a count larger
    // than the file allows is corruption, not a reason to reserve gigabytes.
    if (count > static_cast<size_t>(end - ptr) / 10) {
        util::logLine("GameData: bin cache count too large " + std::to_string(count));
        return false;
    }
    games.reserve(count);

    for (uint32_t i = 0; i < count; ++i) {
        Game g;
        if (!readStr(g.title)) return false;
        if (!readStr(g.title_id)) return false;
        if (!readStr(g.size)) return false;
        if (!readStr(g.magnet)) return false;
        if (!readStr(g.topic_id)) return false;
        if (!readStr(g.url)) return false;
        if (!readStr(g.year)) return false;
        if (!readStr(g.genre)) return false;
        if (!readStr(g.developer)) return false;
        if (!readStr(g.publisher)) return false;
        if (!readStr(g.image_format)) return false;
        if (!readStr(g.interface_lang)) return false;
        if (!readStr(g.voice_lang)) return false;
        if (!readStr(g.cover)) return false;

        if (ptr + sizeof(uint16_t) > end) return false;
        uint16_t scCount = 0;
        std::memcpy(&scCount, ptr, sizeof(scCount));
        ptr += sizeof(scCount);

        g.screenshots.reserve(scCount);
        for (uint16_t s = 0; s < scCount; ++s) {
            std::string sc;
            if (!readStr(sc)) return false;
            g.screenshots.push_back(std::move(sc));
        }

        if (version >= 2) {
            if (!readStr(g.description)) return false;
            if (!readStr(g.multiplayer)) return false;
        }

        if (version >= 3) {
            if (ptr + sizeof(uint8_t) > end) return false;
            uint8_t is_rom = 0;
            std::memcpy(&is_rom, ptr, sizeof(is_rom));
            ptr += sizeof(is_rom);
            g.is_romset = (is_rom != 0);
            if (!readStr(g.content_type)) return false;
        } else {
            g.is_romset = isRomsetGame(g);
        }

        if (version >= 4) {
            if (!readStr(g.sort_key)) return false;
        }
        if (version >= 5) {
            if (ptr + sizeof(uint32_t) > end) return false;
            std::memcpy(&g.update_version, ptr, sizeof(uint32_t));
            ptr += sizeof(uint32_t);
        }
        if (version >= 6) {
            if (!readStr(g.version)) return false;
        }
        if (version >= 7) {
            if (ptr + sizeof(uint16_t) > end) return false;
            uint16_t tCount = 0;
            std::memcpy(&tCount, ptr, sizeof(tCount));
            ptr += sizeof(tCount);
            g.titles.reserve(tCount);
            for (uint16_t t = 0; t < tCount; ++t) {
                ReleaseTitle rt;
                if (ptr + sizeof(uint64_t) + sizeof(uint32_t) + sizeof(uint8_t) > end) return false;
                std::memcpy(&rt.app_id, ptr, sizeof(uint64_t));
                ptr += sizeof(uint64_t);
                std::memcpy(&rt.update_version, ptr, sizeof(uint32_t));
                ptr += sizeof(uint32_t);
                rt.update_known = (*ptr != 0);
                ptr += sizeof(uint8_t);
                if (!readStr(rt.version)) return false;
                g.titles.push_back(std::move(rt));
            }
        }
        if (version >= 8) {
            if (!readStr(g.languages)) return false;
        }
        if (version >= 9) {
            if (ptr + sizeof(uint8_t) > end) return false;
            std::memcpy(&g.rating, ptr, sizeof(uint8_t));
            ptr += sizeof(uint8_t);
            if (!readStr(g.alt_titles)) return false;
            if (ptr + sizeof(uint16_t) > end) return false;
            uint16_t vCount = 0;
            std::memcpy(&vCount, ptr, sizeof(vCount));
            ptr += sizeof(vCount);
            g.variants.reserve(vCount);
            for (uint16_t v = 0; v < vCount; ++v) {
                RetroVariant rv;
                if (!readStr(rv.id)) return false;
                if (!readStr(rv.kind)) return false;
                if (!readStr(rv.label)) return false;
                if (!readStr(rv.region)) return false;
                if (!readStr(rv.lang)) return false;
                if (!readStr(rv.voice)) return false;
                if (!readStr(rv.author)) return false;
                if (!readStr(rv.format)) return false;
                if (!readStr(rv.size)) return false;
                if (!readStr(rv.topic_id)) return false;
                if (!readStr(rv.magnet)) return false;
                if (!readStr(rv.url)) return false;
                if (!readStr(rv.file_path)) return false;
                if (!readStr(rv.notes)) return false;
                g.variants.push_back(std::move(rv));
            }
        }
        if (g.sort_key.empty()) {
            g.sort_key = computeSortKey(g.title);
        }

        games.push_back(std::move(g));
    }

    util::logLine("GameData: loaded " + std::to_string(games.size()) + " games from binary cache " + binPath);
    // Caches saved before the filter existed may still hold them.
    dropUnsupportedReleases(games);
    return true;
}

// Load games from JSON file using streaming SAX parser directly from file
inline std::vector<Game> loadGamesFromFile(const std::string& path) {
    util::logLine("GameData: loading games from " + path);
    auto games = parseGamesFromFileStream(path);
    if (!games.empty()) return games;

    std::string content;
    if (!readFileFast(path, content)) {
        util::logLine("GameData: failed to open file " + path);
        return {};
    }
    return parseGamesFromJsonString(content);
}

#include <unordered_set>
#include <dirent.h>
#include <atomic>

inline std::string getCatalogPath() {
    auto& cfg = config::ConfigManager::instance();
    std::string effUrl = cfg.getEffectiveCatalogSourceUrl();
    if (effUrl.find("EN_catalog") != std::string::npos) return TSNX_CATALOG_JSON_EN;
    if (effUrl.find("ES_catalog") != std::string::npos) return TSNX_CATALOG_JSON_ES;
    if (effUrl.find("FR_catalog") != std::string::npos) return TSNX_CATALOG_JSON_FR;
    if (effUrl.find("DE_catalog") != std::string::npos) return TSNX_CATALOG_JSON_DE;
    if (effUrl.find("IT_catalog") != std::string::npos) return TSNX_CATALOG_JSON_IT;
    if (effUrl.find("PT_BR_catalog") != std::string::npos) return TSNX_CATALOG_JSON_PT_BR;
    if (effUrl.find("ZH_Hans_catalog") != std::string::npos) return TSNX_CATALOG_JSON_ZH_HANS;
    if (effUrl.find("RU_catalog") != std::string::npos) return TSNX_CATALOG_JSON_RU;
    if (effUrl.find("switch_games.json") != std::string::npos) return TSNX_CATALOG_JSON_RU;
    return TSNX_CATALOG_JSON_CUSTOM;
}

inline std::string getCatalogBinPath() {
    auto& cfg = config::ConfigManager::instance();
    std::string effUrl = cfg.getEffectiveCatalogSourceUrl();
    if (effUrl.find("EN_catalog") != std::string::npos) return TSNX_CATALOG_BIN_EN;
    if (effUrl.find("ES_catalog") != std::string::npos) return TSNX_CATALOG_BIN_ES;
    if (effUrl.find("FR_catalog") != std::string::npos) return TSNX_CATALOG_BIN_FR;
    if (effUrl.find("DE_catalog") != std::string::npos) return TSNX_CATALOG_BIN_DE;
    if (effUrl.find("IT_catalog") != std::string::npos) return TSNX_CATALOG_BIN_IT;
    if (effUrl.find("PT_BR_catalog") != std::string::npos) return TSNX_CATALOG_BIN_PT_BR;
    if (effUrl.find("ZH_Hans_catalog") != std::string::npos) return TSNX_CATALOG_BIN_ZH_HANS;
    if (effUrl.find("RU_catalog") != std::string::npos) return TSNX_CATALOG_BIN_RU;
    if (effUrl.find("switch_games.json") != std::string::npos) return TSNX_CATALOG_BIN_RU;
    return TSNX_CATALOG_BIN_CUSTOM;
}

inline std::string getCatalogEtagPath() {
    return getCatalogPath() + ".etag";
}

inline std::string getCatalogDiffEtagPath() {
    return getCatalogPath() + ".diff.etag";
}

inline const char* kCatalogPath = TSNX_CATALOG_JSON_RU;
inline const char* kCatalogBinPath = TSNX_CATALOG_BIN_RU;

// Cached loader: prefers instant binary cache if up-to-date, falls back to JSON + generates binary cache
inline std::vector<Game> loadGamesCached(const std::string& jsonPath, const std::string& binPath) {
    struct stat stBin, stJson;
    bool hasBin = (stat(binPath.c_str(), &stBin) == 0);
    bool hasJson = (stat(jsonPath.c_str(), &stJson) == 0);

    // Fallback to legacy switch_games.bin / switch_games.json for Russian catalog if new lang files don't exist yet
    if (!hasBin && !hasJson && binPath.find("switch_games_ru.bin") != std::string::npos) {
        std::string legacyBin = TSNX_OLD_CATALOG_BIN;
        std::string legacyJson = TSNX_OLD_CATALOG_JSON;
        if (stat(legacyBin.c_str(), &stBin) == 0) {
            std::vector<Game> games;
            if (loadGamesFromBinaryFile(legacyBin, games) && !games.empty()) {
                return games;
            }
        }
        if (stat(legacyJson.c_str(), &stJson) == 0) {
            std::vector<Game> games = loadGamesFromFile(legacyJson);
            if (!games.empty()) {
                saveGamesToBinaryFile(binPath, games);
                return games;
            }
        }
    }

    if (hasBin && (!hasJson || stBin.st_mtime >= stJson.st_mtime)) {
        std::vector<Game> games;
        bool needsUpgrade = false;
        if (loadGamesFromBinaryFile(binPath, games, &needsUpgrade) && !games.empty()) {
            if (!needsUpgrade) return games;
            if (!hasJson) {
                util::logLine("GameData: upgrading binary cache to version 7");
                saveGamesToBinaryFile(binPath, games);
                return games;
            }
            // Older caches lack fields (update_version, version, titles) that
            // only the JSON has: rebuild from it. Diffs applied since live only
            // in the old .bin, so drop the diff ETag to have the next diff re-applied.
            util::logLine("GameData: binary cache predates version 7, rebuilding from JSON");
            std::remove(getCatalogDiffEtagPath().c_str());
        }
        util::logLine("GameData: binary cache invalid or empty, falling back to JSON");
    }

    if (hasJson) {
        std::vector<Game> games = loadGamesFromFile(jsonPath);
        if (!games.empty()) {
            saveGamesToBinaryFile(binPath, games);
        }
        return games;
    }

    return {};
}
inline std::vector<std::string> g_pathsToDelete;
inline std::atomic<bool> g_appExiting{false};
inline std::atomic<bool> g_cleanupCancelled{false};
inline std::atomic<bool> g_cleanupRunning{false};
inline std::atomic<bool> g_catalogUpdateRunning{false};
inline std::atomic<bool> g_appUpdateRunning{false};
inline std::atomic<bool> g_appUpdatePendingRestart{false};
inline std::atomic<bool> g_relaunchAfterUpdate{false};
// Written by the UI thread, used by main only after worker shutdown.
inline std::string g_hbpNextLoadToken;
inline std::atomic<bool> g_catalogUpdateCancel{false};

inline void deleteDirectoryIterative(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return;

    try {
        std::vector<std::filesystem::path> paths;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(path, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (g_cleanupCancelled.load()) return;
            paths.push_back(entry.path());
        }

        // Delete files first, then directories (reverse order)
        std::reverse(paths.begin(), paths.end());
        for (const auto& p : paths) {
            if (g_cleanupCancelled.load()) return;
            std::filesystem::remove(p, ec);
        }
        // Finally, delete the root folder
        std::filesystem::remove(path, ec);
    } catch (...) {
        if (!g_cleanupCancelled.load()) {
            std::filesystem::remove_all(path, ec);
        }
    }
}

inline bool writeTextFile(const std::string& path, const std::string& body) {
    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    // Port recipes, ETags, collections and the catalog JSON go through here:
    // write a temp file and rename it so a crash never leaves a truncated one.
    std::string err;
    if (!util::atomicWriteFile(path, body, &err)) {
        util::logLine("GameData: writeTextFile failed: " + err);
        return false;
    }
    return true;
}

inline std::string readTextFile(const std::string& path) {
    std::ifstream in(util::existingOrBackup(path), std::ios::binary);
    if (!in.is_open()) return {};
    std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return s;
}

inline std::string extractBtihHashLocal(std::string magnet) {
    std::transform(magnet.begin(), magnet.end(), magnet.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    const std::string marker = "xt=urn:btih:";
    size_t pos = magnet.find(marker);
    if (pos == std::string::npos) return {};
    pos += marker.size();
    size_t end = magnet.find('&', pos);
    if (end == std::string::npos) end = magnet.size();
    if (end <= pos) return {};
    return magnet.substr(pos, end - pos);
}

inline void clearCaches() {
    struct stat st;
    if (stat(TSNX_BASE_DIR, &st) != 0) {
        std::filesystem::create_directories(TSNX_BASE_DIR);
    }

    std::error_code ec;
    std::filesystem::path localEngineCache = TSNX_CACHE_LOCALENGINE;
    std::filesystem::path tempDeletePath = TSNX_CACHE_LOCALENGINE_OLD;

    // Safely and instantly rename the directory to prevent any race conditions with TorrentEngine.
    // The directory will be deleted asynchronously later on the main loop.
    if (std::filesystem::exists(localEngineCache, ec)) {
        int suffix = 0;
        std::filesystem::path targetDelete = tempDeletePath;
        while (std::filesystem::exists(targetDelete, ec)) {
            targetDelete = tempDeletePath.string() + "_" + std::to_string(++suffix);
        }
        std::filesystem::rename(localEngineCache, targetDelete, ec);
        if (!ec) {
            g_pathsToDelete.push_back(targetDelete.string());
        } else {
            // Fallback to synchronous delete if rename failed
            std::filesystem::remove_all(localEngineCache, ec);
            util::logLine("GameData: cleared local_engine cache synchronously (rename failed)");
        }
    }

#ifdef __SWITCH__
    // Move duplicate TorrentShopNX folder cleanup to queue as well (Switch SD card unzipping fix)
    std::filesystem::path duplicateFolder = std::string(TSNX_BASE_DIR) + "/TorrentShopNX";
    if (std::filesystem::is_directory(duplicateFolder, ec)) {
        std::filesystem::path tempDuplicateDelete = std::string(TSNX_BASE_DIR) + "/TorrentShopNX_old";
        int suffix = 0;
        std::filesystem::path targetDelete = tempDuplicateDelete;
        while (std::filesystem::exists(targetDelete, ec)) {
            targetDelete = tempDuplicateDelete.string() + "_" + std::to_string(++suffix);
        }
        std::filesystem::rename(duplicateFolder, targetDelete, ec);
        if (!ec) {
            g_pathsToDelete.push_back(targetDelete.string());
        } else {
            std::filesystem::remove_all(duplicateFolder, ec);
            util::logLine("GameData: removed duplicated TorrentShopNX folder synchronously (rename failed)");
        }
    }
#endif
}

// Creates every cache/ and data/ subfolder the app uses. Idempotent.
inline void ensureAppDirs() {
    const char* dirs[] = {
        TSNX_BASE_DIR,
        TSNX_DATA_DIR,
        TSNX_DOWNLOADS_DIR,
        TSNX_CACHE_DIR,
        TSNX_CACHE_CATALOG,
        TSNX_CACHE_THUMBNAILS,
        TSNX_CACHE_COLLECTIONS,
        TSNX_CACHE_META,
        TSNX_CACHE_LOCALENGINE,
        TSNX_CACHE_TORRENTFS,
        TSNX_CACHE_DHT,
        TSNX_CACHE_ICONS,
        TSNX_CACHE_STREAM,
        TSNX_CACHE_TMP,
    };
    for (const char* d : dirs) {
        tsnx_ensure_dir(d);
    }
}

// Moves a single file to its new location. If both exist, keeps the newer one
// (by mtime) and drops the other, so a partially-migrated SD card stays sane.
inline void migrateFile(const std::string& oldPath, const std::string& newPath) {
    std::error_code ec;
    if (!std::filesystem::exists(oldPath, ec)) return;
    std::filesystem::path np(newPath);
    if (np.has_parent_path()) {
        std::filesystem::create_directories(np.parent_path(), ec);
    }
    if (std::filesystem::exists(newPath, ec)) {
        struct stat sOld, sNew;
        bool o = stat(oldPath.c_str(), &sOld) == 0;
        bool n = stat(newPath.c_str(), &sNew) == 0;
        if (o && n && sOld.st_mtime > sNew.st_mtime) {
            // The legacy copy is newer: replace the new one with it below.
            std::filesystem::remove(newPath, ec);
        } else {
            std::filesystem::remove(oldPath, ec);
            return;
        }
    }
    std::filesystem::rename(oldPath, newPath, ec);
    if (ec) {
        std::error_code ec2;
        std::filesystem::copy(oldPath, newPath, std::filesystem::copy_options::overwrite_existing, ec2);
        if (!ec2) {
            std::filesystem::remove(oldPath, ec2);
        } else {
            util::logLine("GameData: migrate copy failed " + oldPath + " -> " + newPath);
        }
    }
}

// Moves the contents of an old directory into a new one (files win on conflict
// by mtime), then removes the now-empty old directory.
inline void migrateDirContents(const std::string& oldDir, const std::string& newDir) {
    std::error_code ec;
    if (!std::filesystem::exists(oldDir, ec)) return;
    std::filesystem::create_directories(newDir, ec);
    for (const auto& entry : std::filesystem::directory_iterator(
             oldDir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        std::error_code ec2;
        std::filesystem::path dest = std::filesystem::path(newDir) / entry.path().filename();
        if (std::filesystem::exists(dest, ec2)) {
            if (entry.is_directory(ec2)) continue; // keep existing subfolder
            struct stat sOld, sNew;
            bool o = stat(entry.path().string().c_str(), &sOld) == 0;
            bool n = stat(dest.string().c_str(), &sNew) == 0;
            if (o && n && sOld.st_mtime > sNew.st_mtime) {
                std::filesystem::remove(dest, ec2);
            } else {
                continue;
            }
        }
        std::filesystem::rename(entry.path(), dest, ec2);
        if (ec2) {
            std::error_code ec3;
            std::filesystem::copy(entry.path(), dest,
                                  std::filesystem::copy_options::recursive |
                                      std::filesystem::copy_options::overwrite_existing,
                                  ec3);
            if (!ec3) std::filesystem::remove_all(entry.path(), ec3);
        }
    }
    std::filesystem::remove(oldDir, ec);
}

// Old catalog HTTP caches lived as *.cache files directly in cache/ next to the
// per-type subfolders; move only those flat files into cache/catalog/.
inline void migrateFlatCatalogCache() {
    std::error_code ec;
    if (!std::filesystem::exists(TSNX_CACHE_DIR, ec)) return;
    std::filesystem::create_directories(TSNX_CACHE_CATALOG, ec);
    for (const auto& entry : std::filesystem::directory_iterator(
             TSNX_CACHE_DIR, std::filesystem::directory_options::skip_permission_denied, ec)) {
        std::error_code ec2;
        if (entry.is_directory(ec2)) continue; // thumbnails/, local_engine/ ... stay
        std::string name = entry.path().filename().string();
        if (name.size() < 6 || name.compare(name.size() - 6, 6, ".cache") != 0) continue;
        std::filesystem::path dest = std::filesystem::path(TSNX_CACHE_CATALOG) / entry.path().filename();
        if (std::filesystem::exists(dest, ec2)) {
            std::filesystem::remove(entry.path(), ec2);
            continue;
        }
        std::filesystem::rename(entry.path(), dest, ec2);
        if (ec2) {
            std::error_code ec3;
            std::filesystem::copy(entry.path(), dest, std::filesystem::copy_options::overwrite_existing, ec3);
            if (!ec3) std::filesystem::remove(entry.path(), ec3);
        }
    }
}

// Deletes regular files in `dir` older than max_age_seconds (stale cache sweep).
inline void sweepExpiredFiles(const std::string& dir, std::time_t max_age_seconds) {
    try {
        std::error_code ec;
        std::time_t now = std::time(nullptr);
        if (now <= 0 || !std::filesystem::exists(dir, ec)) return;
        int removed = 0;
        for (const auto& entry : std::filesystem::directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (g_cleanupCancelled.load()) break;
            std::error_code ec2;
            // One stat per file (is_regular_file() was a second one). Every
            // call is an fs IPC; fs, vi and bsd share the system core, and a
            // burst of them stalls the UI's frame present ([uistall] in
            // eglSwapBuffers: 100-250 ms frames for the whole sweep even at
            // 5 ms per 32 files). A pause after every file keeps it to
            // ~200 IPCs/s: slower, but this runs in the background once a day.
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            struct stat st;
            if (stat(entry.path().string().c_str(), &st) != 0) continue;
            if (!S_ISREG(st.st_mode)) continue;
            if ((now - st.st_mtime) > max_age_seconds) {
                std::filesystem::remove(entry.path(), ec2);
                if (!ec2) ++removed;
            }
        }
        if (removed > 0) {
            util::logLine("GameData: swept " + dir + ": removed " + std::to_string(removed) +
                          " stale cache file(s)");
        }
    } catch (const std::exception& e) {
        util::logLine("GameData: exception in sweepExpiredFiles(" + dir + "): " + e.what());
    } catch (...) {
        util::logLine("GameData: unknown exception in sweepExpiredFiles(" + dir + ")");
    }
}

// One-time startup re-layout: moves everything written by older versions into
// the cache/<type> + data/ layout and prunes stale cache entries by age.
inline void migrateStorageLayout() {
    ensureAppDirs();

    // Version databases of the game manager up to 2.19 (titledb): versions
    // now come from the catalog.
    for (const char* obsolete : {TSNX_DATA_DIR "/versions.txt", TSNX_DATA_DIR "/versions.txt.tmp",
                                 TSNX_DATA_DIR "/versions.json", TSNX_DATA_DIR "/versions.json.tmp",
                                 TSNX_BASE_DIR "/versions.txt"}) {
        std::error_code ec;
        if (std::filesystem::remove(obsolete, ec)) util::logLine(std::string("GameData: removed ") + obsolete);
    }
    const std::string marker = std::string(TSNX_DATA_DIR) + "/.migrated_v2";
    std::error_code ecMarker;
    if (std::filesystem::exists(marker, ecMarker)) {
        return;
    }
    util::logLine("GameData: storage layout migration start");

    // Files -> data/
    migrateFile(TSNX_OLD_CATALOG_JSON_RU, TSNX_CATALOG_JSON_RU);
    migrateFile(TSNX_OLD_CATALOG_BIN_RU,  TSNX_CATALOG_BIN_RU);
    migrateFile(TSNX_OLD_CATALOG_JSON_EN, TSNX_CATALOG_JSON_EN);
    migrateFile(TSNX_OLD_CATALOG_BIN_EN,  TSNX_CATALOG_BIN_EN);
    migrateFile(TSNX_OLD_CATALOG_JSON,    TSNX_CATALOG_JSON_RU); // legacy single-lang
    migrateFile(TSNX_OLD_CATALOG_BIN,     TSNX_CATALOG_BIN_RU);
    migrateFile(TSNX_OLD_FAVORITES,       TSNX_FAVORITES_PATH);
    migrateFile(TSNX_OLD_SOURCES,         TSNX_SOURCES_PATH);

    // Standalone cache files
    migrateFile(TSNX_OLD_DHT_CACHE, TSNX_DHT_CACHE_FILE);
    migrateFile(TSNX_OLD_TEMP_UPLOAD, TSNX_TEMP_UPLOAD);

    // Cache directories (move contents, then drop the empty old dir)
    migrateDirContents(TSNX_OLD_COLLECTIONS, TSNX_CACHE_COLLECTIONS);
    migrateDirContents(TSNX_OLD_META,        TSNX_CACHE_META);
    migrateDirContents(TSNX_OLD_ICONS,       TSNX_CACHE_ICONS);
    migrateDirContents(TSNX_OLD_STREAM_INSTALL, TSNX_CACHE_STREAM);

    // Old flat catalog caches in cache/ root
    migrateFlatCatalogCache();

    // Old torrentfs scratch chunks (cache.bin.*) are per-session dead weight
    {
        std::error_code ec;
        for (int i = 0; i < 64; ++i) {
            char p[300];
            std::snprintf(p, sizeof(p), TSNX_OLD_TORRENTFS_CACHE ".%03d", i);
            std::filesystem::remove(p, ec);
        }
        std::filesystem::remove(TSNX_OLD_TORRENTFS_CACHE, ec);
    }
    // Obsolete download-state file
    std::error_code ecObsolete;
    std::filesystem::remove(TSNX_BASE_DIR "/downloads.json", ecObsolete);

    FILE* mf = fopen(marker.c_str(), "wb");
    if (mf) fclose(mf);

    util::logLine("GameData: storage layout migration done");
}

// Age-based stale-cache sweep executed asynchronously in background to ensure instant startup
inline void enforceDirSizeCap(const std::string& dirPath, uint64_t maxBytes) {
    if (maxBytes == 0 || g_cleanupCancelled.load()) return;
    std::error_code ec;
    if (!std::filesystem::is_directory(dirPath, ec)) return;

    struct FileEntry {
        std::filesystem::path path;
        uint64_t size = 0;
        std::filesystem::file_time_type mtime{};
    };
    std::vector<FileEntry> entries;
    uint64_t total = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec)) {
        if (g_cleanupCancelled.load()) return;
        std::error_code sec;
        if (!entry.is_regular_file(sec) || sec) continue;
        const uint64_t sz = entry.file_size(sec);
        if (sec) continue;
        const auto mt = entry.last_write_time(sec);
        total += sz;
        entries.push_back({entry.path(), sz, sec ? std::filesystem::file_time_type{} : mt});
    }
    if (total <= maxBytes) return;

    std::sort(entries.begin(), entries.end(), [](const FileEntry& a, const FileEntry& b) {
        return a.mtime < b.mtime;
    });
    const uint64_t target = (maxBytes * 85ULL) / 100ULL;
    size_t deleted = 0;
    for (const auto& fe : entries) {
        if (g_cleanupCancelled.load() || total <= target) break;
        std::error_code rec;
        if (std::filesystem::remove(fe.path, rec) && !rec) {
            total = (total >= fe.size) ? (total - fe.size) : 0;
            ++deleted;
        }
    }
    if (deleted > 0) {
        util::logLine("GameData: thumbnail cache cap trimmed " + std::to_string(deleted) +
                      " oldest files under " + dirPath);
    }
}

inline void sweepStaleCaches() {
    // Ages are counted in days: once a day is enough. The sweep walks every
    // cached cover and icon and used to run on every start.
    const std::string marker = std::string(TSNX_CACHE_DIR) + "/.last_sweep";
    {
        struct stat mst;
        std::time_t now = std::time(nullptr);
        if (now > 0 && stat(marker.c_str(), &mst) == 0 && now - mst.st_mtime < 86400) {
            util::logLine("GameData: stale cache sweep skipped (last run < 24h ago)");
            return;
        }
    }
    util::logLine("GameData: background stale cache sweep start");
    sweepExpiredFiles(TSNX_CACHE_CATALOG, 1800);           // catalog bodies (match read TTL: 30 min)
    if (g_cleanupCancelled.load()) return;
    sweepExpiredFiles(TSNX_CACHE_COLLECTIONS, 7 * 86400);  // collections: 7 days
    if (g_cleanupCancelled.load()) return;
    sweepExpiredFiles(TSNX_CACHE_META, 30 * 86400);        // torrent metadata: 30 days
    if (g_cleanupCancelled.load()) return;
    sweepExpiredFiles(TSNX_CACHE_ICONS, 90 * 86400);       // NACP icons: 90 days
    if (g_cleanupCancelled.load()) return;
    sweepExpiredFiles(TSNX_CACHE_THUMBNAILS, 30 * 86400);  // cover thumbnails: 30 days
    if (g_cleanupCancelled.load()) return;
    enforceDirSizeCap(TSNX_CACHE_THUMBNAILS, 150ULL * 1024 * 1024); // cap thumbnails at 150 MB
    if (g_cleanupCancelled.load()) return;
    if (FILE* mf = fopen(marker.c_str(), "wb")) fclose(mf);   // mtime = this run
    util::logLine("GameData: background stale cache sweep done");
}

// Helper to normalize image URLs (delegates to net::normalizeImageUrl in image_policy.hpp)
inline std::string normalizeImageUrl(const std::string& url) {
    return net::normalizeImageUrl(url);
}

// Second route for images served through the wsrv.nl / images.weserv.nl proxy
// (delegates to net::imageProxyFallback in image_policy.hpp).
inline std::string imageProxyFallback(const std::string& url) {
    return net::imageProxyFallback(url);
}

// Helpers to convert thumbnail URLs from popular image hostings to their original/full-size versions
inline std::vector<std::string> getOriginalImageUrls(const std::string& url) {
    return net::getOriginalImageUrls(url);
}

inline std::string getOriginalImageUrl(const std::string& url) {
    return net::getOriginalImageUrl(url);
}

// Check if a game belongs to Homebrew category:
// Both conditions must be met:
// 1. Format is NRO (image_format contains "nro" or title contains "[nro]")
// 2. Genre is Homebrew (genre contains "homebrew"/"хомбрю", or if genre is empty, title contains "[homebrew]"/"[хомбрю]")
inline bool isHomebrewGame(const Game& g) {
    // 1. Check format NRO
    bool hasNroFormat = false;
    if (!g.image_format.empty()) {
        std::string lowerFormat = g.image_format;
        std::transform(lowerFormat.begin(), lowerFormat.end(), lowerFormat.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (lowerFormat.find("nro") != std::string::npos) {
            hasNroFormat = true;
        }
    }
    if (!hasNroFormat && !g.title.empty()) {
        std::string lowerTitle = g.title;
        std::transform(lowerTitle.begin(), lowerTitle.end(), lowerTitle.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (lowerTitle.find("[nro]") != std::string::npos) {
            hasNroFormat = true;
        }
    }

    if (!hasNroFormat) {
        return false;
    }

    // 2. Check genre Homebrew
    bool hasHomebrewGenre = false;
    if (!g.genre.empty()) {
        std::string lowerGenre = g.genre;
        std::transform(lowerGenre.begin(), lowerGenre.end(), lowerGenre.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (lowerGenre.find("homebrew") != std::string::npos ||
            lowerGenre.find("хомбрю") != std::string::npos ||
            lowerGenre.find("Хомбрю") != std::string::npos ||
            lowerGenre.find("хоумбрю") != std::string::npos ||
            lowerGenre.find("Хоумбрю") != std::string::npos) {
            hasHomebrewGenre = true;
        }
    } else if (!g.title.empty()) {
        // Fallback: if genre is empty, check title for [homebrew] tag
        std::string lowerTitle = g.title;
        std::transform(lowerTitle.begin(), lowerTitle.end(), lowerTitle.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (lowerTitle.find("[homebrew]") != std::string::npos ||
            lowerTitle.find("[хомбрю]") != std::string::npos ||
            lowerTitle.find("[Хомбрю]") != std::string::npos ||
            lowerTitle.find("[хоумбрю]") != std::string::npos ||
            lowerTitle.find("[Хоумбрю]") != std::string::npos) {
            hasHomebrewGenre = true;
        }
    }

    return hasHomebrewGenre;
}

// Helper: Checks if text contains word bounded by non-alphanumeric chars or brackets,
// preventing false positives like "sport", "transport", "airport" when searching for "port".
inline bool containsWordOrTag(const std::string& text, const std::string& word) {
    if (text.empty() || word.empty()) return false;
    size_t pos = 0;
    while ((pos = text.find(word, pos)) != std::string::npos) {
        bool beforeOk = (pos == 0) || !std::isalnum(static_cast<unsigned char>(text[pos - 1]));
        size_t afterIdx = pos + word.size();
        bool afterOk = (afterIdx >= text.size()) || !std::isalnum(static_cast<unsigned char>(text[afterIdx]));

        if (beforeOk && afterOk) {
            return true;
        }
        pos += word.size();
    }
    return false;
}

// Check if a game is a homebrew port (catalog topic 5799905, port tags, or homebrew)
inline bool isHomebrewPort(const Game& g) {
    if (isHomebrewGame(g)) return true;

    // Homebrew ports ALWAYS have NRO components (image_format contains "nro" or title contains "[nro]"/"(nro)")
    // or come from the known Rutracker ports catalog topic (5799905).
    // Official Switch games are strictly NSP/XCI/NSZ and do NOT have NRO.
    const bool hasNroFormat = catalog::hasSwitchNroFormat(g.title, g.image_format);

    if (!hasNroFormat && g.topic_id != "5799905") {
        return false;
    }

    if (hasNroFormat && catalog::hasLocalizedSwitchPortTag(g.title, g.genre)) return true;

    // Must have port or homebrew tags/words (bounded, not part of "sport", "transport", etc.)
    std::string lowerTitle = util::toLowerUtf8(g.title);
    if (containsWordOrTag(lowerTitle, "port") ||
        containsWordOrTag(lowerTitle, "порт") ||
        containsWordOrTag(lowerTitle, "homebrew") ||
        containsWordOrTag(lowerTitle, "хоумбрю") ||
        containsWordOrTag(lowerTitle, "хомбрю")) {
        return true;
    }

    std::string lowerGenre = util::toLowerUtf8(g.genre);
    if (containsWordOrTag(lowerGenre, "homebrew") ||
        containsWordOrTag(lowerGenre, "хоумбрю") ||
        containsWordOrTag(lowerGenre, "хомбрю") ||
        (containsWordOrTag(lowerGenre, "port") && lowerGenre.find("sport") == std::string::npos) ||
        (containsWordOrTag(lowerGenre, "порт") && lowerGenre.find("спорт") == std::string::npos)) {
        return true;
    }

    if (g.topic_id == "5799905") {
        return true;
    }

    return false;
}

// Check if a game belongs to the PC games catalog
inline bool isPcGame(const Game& g) {
    return g.content_type == "pc" || g.content_type.rfind("pc:", 0) == 0;
}

inline bool isPortablePcGame(const Game& g) {
    return g.image_format == "Portable" || g.title.find("[Portable]") != std::string::npos;
}

// Extract Rutracker subforum ID from PC game's content_type ("pc:<subforum_id>")
inline std::string getPcSubforumId(const Game& g) {
    if (g.content_type.rfind("pc:", 0) == 0) {
        return g.content_type.substr(3);
    }
    return "";
}

// Asynchronously download and cache images from URLs, showing placeholder during download
inline void setImageFromHTTPSWithFallbacks(brls::Image* img, const std::string& url, std::shared_ptr<bool> token = nullptr, const std::string& placeholder = "romfs:/img/cover_blank.png", bool bypassCache = false, std::vector<std::string> fallbackUrls = {}, int row = -1, int col = -1, int priorityOverride = 0, bool fullSize = false) {
#ifndef __SWITCH__
    std::string actualPlaceholder = placeholder;
    if (actualPlaceholder.rfind("romfs:/", 0) == 0) {
        actualPlaceholder = std::string(BRLS_RESOURCES) + actualPlaceholder.substr(7);
    }
#else
    const std::string& actualPlaceholder = placeholder;
#endif

    if (url.empty() || !img || !token || !*token) {
        if (img && token && *token) {
            if (actualPlaceholder.empty()) {
                img->clear();
            } else {
                img->setImageFromFile(actualPlaceholder);
            }
        }
        return;
    }

    std::string normUrl = normalizeImageUrl(url);
    std::string safeName = normUrl;
    for (char& c : safeName) {
        if (!std::isalnum(static_cast<unsigned char>(c))) {
            c = '_';
        }
    }
    std::string fileName = safeName + ".png";
    // Full-size and thumbnail versions of one URL must not share a texture.
    std::string cacheKey = std::string(fullSize ? "memory_cache:/full_" : "memory_cache:/") + fileName;

    std::string primaryUrl = normUrl;
    std::vector<std::string> fallbackChain;
    auto appendUniqueFallback = [&](const std::string& candidate) {
        std::string normCand = normalizeImageUrl(candidate);
        if (!normCand.empty() && normCand != primaryUrl &&
            std::find(fallbackChain.begin(), fallbackChain.end(), normCand) == fallbackChain.end()) {
            fallbackChain.push_back(std::move(normCand));
        }
    };

    const bool callerProvidedFallbacks = !fallbackUrls.empty();
    for (const auto& fb : fallbackUrls) {
        appendUniqueFallback(fb);
    }

    if (!callerProvidedFallbacks) {
        for (const auto& orig : getOriginalImageUrls(normUrl)) {
            appendUniqueFallback(orig);
        }
        // Steam library covers: if library_600x900.jpg 404s, fall back to header.jpg
        if (fallbackChain.empty() &&
            normUrl.find("shared.steamstatic.com/store_item_assets/steam/apps/") != std::string::npos &&
            normUrl.find("library_600x900.jpg") != std::string::npos) {
            size_t appsPos = normUrl.find("/apps/");
            if (appsPos != std::string::npos) {
                size_t slash = normUrl.find('/', appsPos + 6);
                if (slash != std::string::npos) {
                    std::string appId = normUrl.substr(appsPos + 6, slash - (appsPos + 6));
                    appendUniqueFallback("https://cdn.akamai.steamstatic.com/steam/apps/" + appId + "/header.jpg");
                }
            }
        }
    }

    // weserv proxy: the fallback must leave that host (the caller's fallback is
    // usually the same weserv URL), or a failing wsrv.nl leaves a placeholder.
    {
        std::string proxyFb = imageProxyFallback(normUrl);
        if (!proxyFb.empty()) {
            fallbackChain.erase(
                std::remove_if(fallbackChain.begin(), fallbackChain.end(),
                               [&](const std::string& fb) {
                                   return fb == normUrl || !imageProxyFallback(fb).empty();
                               }),
                fallbackChain.end());
            appendUniqueFallback(proxyFb);
        }
    }

    // Catalog covers: mirror chain between GitHub, jsDelivr CDN, and GitLab
    net::CoverMirrorOrder coverOrder = net::CoverMirrorOrder::Default;
    switch (catalog::effectiveCoverMirrorOrder()) {
        case catalog::MirrorPreference::JsDelivr:     coverOrder = net::CoverMirrorOrder::JsDelivr; break;
        case catalog::MirrorPreference::GitHub:       coverOrder = net::CoverMirrorOrder::GitHub; break;
        case catalog::MirrorPreference::GitLabMirror: coverOrder = net::CoverMirrorOrder::GitLab; break;
        case catalog::MirrorPreference::Auto:         coverOrder = net::CoverMirrorOrder::Default; break;
    }
    auto coverMirrors = net::catalogCoverFallbacks(normUrl, coverOrder);
    if (!coverMirrors.empty()) {
        if (fallbackChain.empty()) {
            primaryUrl = normalizeImageUrl(coverMirrors.front());
            for (size_t i = 1; i < coverMirrors.size(); ++i) {
                appendUniqueFallback(coverMirrors[i]);
            }
        } else {
            for (const auto& m : coverMirrors) {
                appendUniqueFallback(m);
            }
        }
    }

    net::ImageDownloader::instance().enqueueWithFallbacks(
        img, primaryUrl, cacheKey, normUrl, token, actualPlaceholder, bypassCache,
        std::move(fallbackChain), row, col, priorityOverride, fullSize);
}

inline void setImageFromHTTPS(brls::Image* img, const std::string& url, std::shared_ptr<bool> token = nullptr, const std::string& placeholder = "romfs:/img/cover_blank.png", bool bypassCache = false, const std::string& fallbackUrl = "", int row = -1, int col = -1, int priorityOverride = 0, bool fullSize = false) {
    std::vector<std::string> fallbacks;
    if (!fallbackUrl.empty()) {
        fallbacks.push_back(fallbackUrl);
    }
    setImageFromHTTPSWithFallbacks(img, url, std::move(token), placeholder, bypassCache,
                                   std::move(fallbacks), row, col, priorityOverride, fullSize);
}

#include <sstream>

inline uint64_t parseTitleIdFromString(const std::string& text) {
    size_t start = text.find('[');
    while (start != std::string::npos) {
        size_t end = text.find(']', start);
        if (end == std::string::npos) break;
        std::string inner = text.substr(start + 1, end - start - 1);
        if (inner.size() == 16) {
            bool isHex = true;
            for (char c : inner) {
                if (!std::isxdigit(static_cast<unsigned char>(c))) {
                    isHex = false;
                    break;
                }
            }
            if (isHex) {
                try {
                    return std::stoull(inner, nullptr, 16);
                } catch (...) {}
            }
        }
        start = text.find('[', end);
    }
    return 0;
}

// Resolve a game's title ID: prefer the explicit `title_id` field from the
// catalog JSON (16-hex or 0x... form), fall back to parsing the [0100...]
// bracket from the title.
inline uint64_t parseTitleIdFromGame(const Game& g) {
    std::string gid = g.title_id;
    if (!gid.empty()) {
        size_t start = 0;
        if (gid.size() >= 2 && gid[0] == '0' && (gid[1] == 'x' || gid[1] == 'X')) start = 2;
        std::string hex = gid.substr(start);
        if (hex.size() == 16) {
            bool isHex = true;
            for (char c : hex) {
                if (!std::isxdigit(static_cast<unsigned char>(c))) { isHex = false; break; }
            }
            if (isHex) {
                try { return std::stoull(hex, nullptr, 16); } catch (...) {}
            }
        }
    }
    return parseTitleIdFromString(g.title);
}

inline std::string parseVersionFromTitle(const std::string& text) {
    size_t start = text.find('[');
    while (start != std::string::npos) {
        size_t end = text.find(']', start);
        if (end == std::string::npos) break;
        std::string inner = text.substr(start + 1, end - start - 1);
        if (!inner.empty() && inner[0] == 'v') {
            return inner.substr(1);
        }
        start = text.find('[', end);
    }
    return "";
}

inline uint32_t convertVersionStringToNumber(const std::string& versionStr) {
    if (versionStr.empty()) return 0;
    
    // Check if it's already a single integer (e.g. "65536")
    bool isNumeric = true;
    for (char c : versionStr) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            isNumeric = false;
            break;
        }
    }
    if (isNumeric) {
        try {
            return static_cast<uint32_t>(std::stoul(versionStr));
        } catch (...) {}
    }
    
    // Parse semver (e.g. "1.3.0")
    std::stringstream ss(versionStr);
    std::string item;
    uint32_t parts[3] = {0, 0, 0};
    int i = 0;
    while (std::getline(ss, item, '.') && i < 3) {
        try {
            parts[i] = static_cast<uint32_t>(std::stoul(item));
        } catch (...) {}
        i++;
    }
    return (parts[0] << 16) | (parts[1] << 8) | parts[2];
}

inline bool compareVersions(const std::string& current, const std::string& available) {
    uint32_t curNum = convertVersionStringToNumber(current);
    uint32_t availNum = convertVersionStringToNumber(available);
    return availNum > curNum;
}

#include "download/download_manager.h"

extern std::vector<Game> g_games;

inline std::string findCoverForDownloadUncached(const download::DownloadItem& item, const std::vector<Game>& fallbackSample) {
    if (!item.cover_url.empty()) {
        return item.cover_url;
    }

    auto catalog = getCatalogSnapshot();
    const auto& catalogGames = *catalog;

    // 1. Match by topic_id (strip _fileIndex if present, e.g. "12345_0" -> "12345")
    std::string origTopicId = item.topic_id;
    size_t underscorePos = origTopicId.find('_');
    if (underscorePos != std::string::npos) {
        origTopicId = origTopicId.substr(0, underscorePos);
    }
    if (!origTopicId.empty()) {
        for (const auto& g : catalogGames) {
            if (g.topic_id == origTopicId && !g.cover.empty()) {
                return g.cover;
            }
        }
        for (const auto& g : fallbackSample) {
            if (g.topic_id == origTopicId && !g.cover.empty()) {
                return g.cover;
            }
        }
    }

    // 2. Match by parsed Title ID from item title / stream name
    uint64_t tid = parseTitleIdFromString(item.title);
    if (tid == 0 && !item.forced_stream_name.empty()) {
        tid = parseTitleIdFromString(item.forced_stream_name);
    }
    if (tid != 0) {
        for (const auto& g : catalogGames) {
            if (g.cover.empty()) continue;
            uint64_t gTid = parseTitleIdFromGame(g);
            if (gTid == tid) {
                return g.cover;
            }
        }
        for (const auto& g : fallbackSample) {
            if (g.cover.empty()) continue;
            uint64_t gTid = parseTitleIdFromGame(g);
            if (gTid == tid) {
                return g.cover;
            }
        }
    }

    // 3. Match by cleaned title
    std::string cTitle = cleanTitle(item.title);
    size_t parenPos = cTitle.rfind(" (");
    if (parenPos != std::string::npos) {
        cTitle = cTitle.substr(0, parenPos);
    }
    while (!cTitle.empty() && (cTitle.back() == ' ' || cTitle.back() == '\t')) {
        cTitle.pop_back();
    }

    if (!cTitle.empty()) {
        for (const auto& g : catalogGames) {
            if (g.cover.empty()) continue;
            std::string gClean = cleanTitle(g.title);
            if (gClean == cTitle ||
                (gClean.size() > 3 && cTitle.find(gClean) != std::string::npos) ||
                (cTitle.size() > 3 && gClean.find(cTitle) != std::string::npos)) {
                return g.cover;
            }
        }
        for (const auto& g : fallbackSample) {
            if (g.cover.empty()) continue;
            std::string gClean = cleanTitle(g.title);
            if (gClean == cTitle ||
                (gClean.size() > 3 && cTitle.find(gClean) != std::string::npos) ||
                (cTitle.size() > 3 && gClean.find(cTitle) != std::string::npos)) {
                return g.cover;
            }
        }
    }

    return "";
}

// The lookup above scans the whole catalog (~7000 games, up to three passes)
// and the downloads screen and the dashboard ask on every progress tick, the
// first one while holding the queue lock. Remember each answer, "not found"
// included, until the catalog snapshot changes.
inline std::string findCoverForDownload(const download::DownloadItem& item, const std::vector<Game>& fallbackSample = {}) {
    if (!item.cover_url.empty()) {
        return item.cover_url;
    }
    struct CoverCache {
        std::mutex m;
        const void* catalog = nullptr;
        std::unordered_map<std::string, std::string> map;
    };
    static CoverCache cc;
    auto catalog = getCatalogSnapshot();
    const std::string key = item.topic_id + '\x1f' + item.title + '\x1f' + item.forced_stream_name +
                            '\x1f' + std::to_string(fallbackSample.size());
    {
        std::lock_guard<std::mutex> lock(cc.m);
        if (cc.catalog != catalog.get()) {
            cc.map.clear();
            cc.catalog = catalog.get();
        }
        auto it = cc.map.find(key);
        if (it != cc.map.end()) return it->second;
    }
    std::string cover = findCoverForDownloadUncached(item, fallbackSample);
    {
        std::lock_guard<std::mutex> lock(cc.m);
        if (cc.catalog == catalog.get()) {
            if (cc.map.size() > 1024) cc.map.clear();
            cc.map[key] = cover;
        }
    }
    return cover;
}

