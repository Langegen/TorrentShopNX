#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace util::kbd {

constexpr int kRows = 4;
constexpr int kCols = 12;

enum class Layout : int {
    EN = 0,
    RU = 1,
    UA = 2,
    ES = 3,
    FR = 4,
    DE = 5,
    IT = 6,
    PT = 7,
    HU = 8,
    VI = 9,
    AR = 10,
    JA = 11,
    SYM = 12,
};

inline constexpr const char* kJaKanaModifierToken = "゛゜";

enum class ShiftMode : int {
    OFF = 0,
    ONCE = 1,
    LOCK = 2,
};

// Mirror brls::KeyboardKeyDisableBitmask values without requiring Borealis headers.
constexpr int kDisableNone         = 0;
constexpr int kDisableSpace        = 1 << 0;
constexpr int kDisableAt           = 1 << 1;
constexpr int kDisablePercent      = 1 << 2;
constexpr int kDisableForwSlash    = 1 << 3;
constexpr int kDisableBackSlash    = 1 << 4;
constexpr int kDisableNumbers      = 1 << 5;
constexpr int kDisableDownloadCode = 1 << 6;
constexpr int kDisableUsername     = 1 << 7;

inline Layout layoutForLocale(std::string_view locale) {
    while (!locale.empty() && (locale.front() == ' ' || locale.front() == '\t' || locale.front() == '\r' || locale.front() == '\n')) {
        locale.remove_prefix(1);
    }
    while (!locale.empty() && (locale.back() == ' ' || locale.back() == '\t' || locale.back() == '\r' || locale.back() == '\n')) {
        locale.remove_suffix(1);
    }
    if (locale.empty()) return Layout::EN;

    const size_t sep = locale.find_first_of("-_");
    const std::string_view primaryTag = (sep == std::string_view::npos) ? locale : locale.substr(0, sep);
    std::string lower;
    lower.reserve(primaryTag.size());
    for (unsigned char c : primaryTag) {
        if (c >= 'A' && c <= 'Z') {
            lower.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            lower.push_back(static_cast<char>(c));
        }
    }

    if (lower == "ru") return Layout::RU;
    if (lower == "ua" || lower == "uk") return Layout::UA;
    if (lower == "es") return Layout::ES;
    if (lower == "fr") return Layout::FR;
    if (lower == "de") return Layout::DE;
    if (lower == "it") return Layout::IT;
    if (lower == "pt") return Layout::PT;
    if (lower == "hu") return Layout::HU;
    if (lower == "vi") return Layout::VI;
    if (lower == "ar") return Layout::AR;
    if (lower == "ja") return Layout::JA;
    return Layout::EN;
}

inline const char* layoutCode(Layout layout) {
    switch (layout) {
        case Layout::RU:  return "RU";
        case Layout::UA:  return "UA";
        case Layout::ES:  return "ES";
        case Layout::FR:  return "FR";
        case Layout::DE:  return "DE";
        case Layout::IT:  return "IT";
        case Layout::PT:  return "PT";
        case Layout::HU:  return "HU";
        case Layout::VI:  return "VI";
        case Layout::AR:  return "AR";
        case Layout::JA:  return "JA";
        case Layout::SYM: return "#+=";
        case Layout::EN:
        default:          return "EN";
    }
}

inline std::string langToggleLabel(Layout primary) {
    if (primary == Layout::EN || primary == Layout::SYM) {
        return "EN";
    }
    return std::string(layoutCode(primary)) + " / EN";
}

inline const char* keyText(Layout layout, bool shifted, int row, int col) {
    if (row < 0 || row >= kRows || col < 0 || col >= kCols) return "";

    static constexpr const char* kEnLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_" },
        { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "[", "]" },
        { "a", "s", "d", "f", "g", "h", "j", "k", "l", ":", ";", "'" },
        { "z", "x", "c", "v", "b", "n", "m", ".", ",", "/", "?", "@" },
    };

    static constexpr const char* kEnUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=" },
        { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "{", "}" },
        { "A", "S", "D", "F", "G", "H", "J", "K", "L", "\"", "~", "`" },
        { "Z", "X", "C", "V", "B", "N", "M", "<", ">", "\\", "|", "#" },
    };

    static constexpr const char* kRuLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_" },
        { "й", "ц", "у", "к", "е", "н", "г", "ш", "щ", "з", "х", "ъ" },
        { "ф", "ы", "в", "а", "п", "р", "о", "л", "д", "ж", "э", "ё" },
        { "я", "ч", "с", "м", "и", "т", "ь", "б", "ю", ".", ",", "?" },
    };

    static constexpr const char* kRuUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=" },
        { "Й", "Ц", "У", "К", "Е", "Н", "Г", "Ш", "Щ", "З", "Х", "Ъ" },
        { "Ф", "Ы", "В", "А", "П", "Р", "О", "Л", "Д", "Ж", "Э", "Ё" },
        { "Я", "Ч", "С", "М", "И", "Т", "Ь", "Б", "Ю", "!", ":", "/" },
    };

    static constexpr const char* kUaLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_" },
        { "й", "ц", "у", "к", "е", "н", "г", "ш", "щ", "з", "х", "ї" },
        { "ф", "і", "в", "а", "п", "р", "о", "л", "д", "ж", "є", "ґ" },
        { "я", "ч", "с", "м", "и", "т", "ь", "б", "ю", ".", ",", "?" },
    };

    static constexpr const char* kUaUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=" },
        { "Й", "Ц", "У", "К", "Е", "Н", "Г", "Ш", "Щ", "З", "Х", "Ї" },
        { "Ф", "І", "В", "А", "П", "Р", "О", "Л", "Д", "Ж", "Є", "Ґ" },
        { "Я", "Ч", "С", "М", "И", "Т", "Ь", "Б", "Ю", "!", ":", "/" },
    };

    static constexpr const char* kEsLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "¡", "¿" },
        { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "á", "é" },
        { "a", "s", "d", "f", "g", "h", "j", "k", "l", "ñ", "í", "ó" },
        { "z", "x", "c", "v", "b", "n", "m", "ú", "ü", ".", ",", "?" },
    };

    static constexpr const char* kEsUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "-", "_" },
        { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "Á", "É" },
        { "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ñ", "Í", "Ó" },
        { "Z", "X", "C", "V", "B", "N", "M", "Ú", "Ü", "!", ":", "/" },
    };

    static constexpr const char* kFrLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_" },
        { "a", "z", "e", "r", "t", "y", "u", "i", "o", "p", "é", "è" },
        { "q", "s", "d", "f", "g", "h", "j", "k", "l", "m", "ù", "à" },
        { "w", "x", "c", "v", "b", "n", "ç", "ê", "ô", ".", ",", "'" },
    };

    static constexpr const char* kFrUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=" },
        { "A", "Z", "E", "R", "T", "Y", "U", "I", "O", "P", "É", "È" },
        { "Q", "S", "D", "F", "G", "H", "J", "K", "L", "M", "À", "Â" },
        { "W", "X", "C", "V", "B", "N", "Ç", "Î", "Œ", "?", ":", "/" },
    };

    static constexpr const char* kDeLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "ß", "-" },
        { "q", "w", "e", "r", "t", "z", "u", "i", "o", "p", "ü", "+" },
        { "a", "s", "d", "f", "g", "h", "j", "k", "l", "ö", "ä", "'" },
        { "y", "x", "c", "v", "b", "n", "m", ".", ",", "/", "?", "@" },
    };

    static constexpr const char* kDeUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "?", "=" },
        { "Q", "W", "E", "R", "T", "Z", "U", "I", "O", "P", "Ü", "*" },
        { "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ö", "Ä", "\"" },
        { "Y", "X", "C", "V", "B", "N", "M", "<", ">", "\\", ":", "_" },
    };

    static constexpr const char* kItLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_" },
        { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "è", "é" },
        { "a", "s", "d", "f", "g", "h", "j", "k", "l", "ò", "à", "ù" },
        { "z", "x", "c", "v", "b", "n", "m", "ì", ".", ",", "?", "'" },
    };

    static constexpr const char* kItUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=" },
        { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "È", "É" },
        { "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ò", "À", "Ù" },
        { "Z", "X", "C", "V", "B", "N", "M", "Ì", "!", ":", "/", "\"" },
    };

    static constexpr const char* kPtLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "á", "â" },
        { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "ã", "é" },
        { "a", "s", "d", "f", "g", "h", "j", "k", "l", "ç", "ê", "í" },
        { "z", "x", "c", "v", "b", "n", "m", "ó", "ô", "õ", "ú", "." },
    };

    static constexpr const char* kPtUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "Á", "Â" },
        { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "Ã", "É" },
        { "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ç", "Ê", "Í" },
        { "Z", "X", "C", "V", "B", "N", "M", "Ó", "Ô", "Õ", "Ú", "," },
    };

    static constexpr const char* kHuLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "ö", "ü" },
        { "q", "w", "e", "r", "t", "z", "u", "i", "o", "p", "ő", "ú" },
        { "a", "s", "d", "f", "g", "h", "j", "k", "l", "é", "á", "ű" },
        { "y", "x", "c", "v", "b", "n", "m", "ó", "í", ".", ",", "?" },
    };

    static constexpr const char* kHuUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "Ö", "Ü" },
        { "Q", "W", "E", "R", "T", "Z", "U", "I", "O", "P", "Ő", "Ú" },
        { "A", "S", "D", "F", "G", "H", "J", "K", "L", "É", "Á", "Ű" },
        { "Y", "X", "C", "V", "B", "N", "M", "Ó", "Í", "!", ":", "/" },
    };

    static constexpr const char* kViLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "ă", "â" },
        { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "ê", "ô" },
        { "a", "s", "d", "f", "g", "h", "j", "k", "l", "đ", "ơ", "ư" },
        { "z", "x", "c", "v", "b", "n", "m", ".", ",", "/", "?", "-" },
    };

    static constexpr const char* kViUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "Ă", "Â" },
        { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "Ê", "Ô" },
        { "A", "S", "D", "F", "G", "H", "J", "K", "L", "Đ", "Ơ", "Ư" },
        { "Z", "X", "C", "V", "B", "N", "M", "!", ":", ";", "_", "@" },
    };

    static constexpr const char* kArLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_" },
        { "ض", "ص", "ث", "ق", "ف", "غ", "ع", "ه", "خ", "ح", "ج", "د" },
        { "ش", "س", "ي", "ب", "ل", "ا", "ت", "ن", "م", "ك", "ط", "ذ" },
        { "ئ", "ء", "ؤ", "ر", "لا", "ى", "ة", "و", "ز", "ظ", "،", "؟" },
    };

    static constexpr const char* kArUpper[kRows][kCols] = {
        { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=" },
        { "أ", "إ", "آ", "لأ", "لإ", "لآ", "ـ", "؛", ":", ".", ",", "/" },
        { "ش", "س", "ي", "ب", "ل", "أ", "إ", "آ", "ة", "ى", "«", "»" },
        { "ئ", "ء", "ؤ", "ر", "لا", "\"", "'", "[", "]", "\\", "?", "!" },
    };

    static constexpr const char* kJaLower[kRows][kCols] = {
        { "あ", "い", "う", "え", "お", "か", "き", "く", "け", "こ", "さ", "し" },
        { "す", "せ", "そ", "た", "ち", "つ", "て", "と", "な", "に", "ぬ", "ね" },
        { "の", "は", "ひ", "ふ", "へ", "ほ", "ま", "み", "む", "め", "も", "や" },
        { "ゆ", "よ", "ら", "り", "る", "れ", "ろ", "わ", "を", "ん", "ー", kJaKanaModifierToken },
    };

    static constexpr const char* kJaUpper[kRows][kCols] = {
        { "ア", "イ", "ウ", "エ", "オ", "カ", "キ", "ク", "ケ", "コ", "サ", "シ" },
        { "ス", "セ", "ソ", "タ", "チ", "ツ", "テ", "ト", "ナ", "ニ", "ヌ", "ネ" },
        { "ノ", "ハ", "ヒ", "フ", "ヘ", "ホ", "マ", "ミ", "ム", "メ", "モ", "ヤ" },
        { "ユ", "ヨ", "ラ", "リ", "ル", "レ", "ロ", "ワ", "ヲ", "ン", "ー", kJaKanaModifierToken },
    };

    static constexpr const char* kSymLower[kRows][kCols] = {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", ".", ":" },
        { "/", "\\", "-", "_", "=", "+", "*", "&", "%", "$", "#", "@" },
        { "!", "?", "~", "`", "'", "\"", ";", ",", "(", ")", "[", "]" },
        { "{", "}", "<", ">", "|", "^", "http://", "https://", "sdmc:/", "192.168.", ".zip", ".json" },
    };

    static constexpr const char* kSymUpper[kRows][kCols] = {
        { "á", "à", "â", "ä", "ã", "å", "é", "è", "ê", "ë", "í", "ì" },
        { "î", "ï", "ó", "ò", "ô", "ö", "õ", "ú", "ù", "û", "ü", "ñ" },
        { "ç", "ß", "ý", "ő", "ű", "Á", "É", "Í", "Ó", "Ú", "Ö", "Ü" },
        { "Ñ", "Ç", "Ä", "Ő", "Ű", "€", "£", "¥", "№", "—", "«", "»" },
    };

    switch (layout) {
        case Layout::RU:
            return shifted ? kRuUpper[row][col] : kRuLower[row][col];
        case Layout::UA:
            return shifted ? kUaUpper[row][col] : kUaLower[row][col];
        case Layout::ES:
            return shifted ? kEsUpper[row][col] : kEsLower[row][col];
        case Layout::FR:
            return shifted ? kFrUpper[row][col] : kFrLower[row][col];
        case Layout::DE:
            return shifted ? kDeUpper[row][col] : kDeLower[row][col];
        case Layout::IT:
            return shifted ? kItUpper[row][col] : kItLower[row][col];
        case Layout::PT:
            return shifted ? kPtUpper[row][col] : kPtLower[row][col];
        case Layout::HU:
            return shifted ? kHuUpper[row][col] : kHuLower[row][col];
        case Layout::VI:
            return shifted ? kViUpper[row][col] : kViLower[row][col];
        case Layout::AR:
            return shifted ? kArUpper[row][col] : kArLower[row][col];
        case Layout::JA:
            return shifted ? kJaUpper[row][col] : kJaLower[row][col];
        case Layout::SYM:
            return shifted ? kSymUpper[row][col] : kSymLower[row][col];
        case Layout::EN:
        default:
            return shifted ? kEnUpper[row][col] : kEnLower[row][col];
    }
}

inline size_t utf8CodepointCount(const std::string& s) {
    size_t count = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++count;
    }
    return count;
}

inline void utf8PopBack(std::string& s) {
    if (s.empty()) return;
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) {
        s.pop_back();
    }
    if (!s.empty()) {
        s.pop_back();
    }
}

inline std::string clampUtf8Codepoints(const std::string& s, int maxCodepoints) {
    const size_t limit = static_cast<size_t>(maxCodepoints > 0 ? maxCodepoints : 256);
    size_t cp = 0;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t charLen = 1;
        if ((c & 0x80) == 0) charLen = 1;
        else if ((c & 0xE0) == 0xC0) charLen = 2;
        else if ((c & 0xF0) == 0xE0) charLen = 3;
        else if ((c & 0xF8) == 0xF0) charLen = 4;
        if (i + charLen > s.size()) break;
        if (cp >= limit) break;
        i += charLen;
        ++cp;
    }
    return s.substr(0, i);
}

inline bool isTokenDisabled(const std::string& token, int bitmask) {
    if (bitmask == kDisableNone || token.empty()) return false;
    for (unsigned char ch : token) {
        if ((bitmask & kDisableSpace) && ch == ' ') return true;
        if ((bitmask & kDisableAt) && ch == '@') return true;
        if ((bitmask & kDisablePercent) && ch == '%') return true;
        if ((bitmask & kDisableForwSlash) && ch == '/') return true;
        if ((bitmask & kDisableBackSlash) && ch == '\\') return true;
        if ((bitmask & kDisableNumbers) && ch >= '0' && ch <= '9') return true;
        if ((bitmask & kDisableUsername) && (ch == '@' || ch == '%' || ch == '\\')) return true;
    }
    return false;
}

inline bool applyJapaneseKanaModifier(std::string& text) {
    if (text.empty()) return false;
    size_t start = text.size() - 1;
    while (start > 0 && (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) {
        --start;
    }
    const std::string_view lastCp(text.data() + start, text.size() - start);

    struct KanaMap {
        const char* from;
        const char* to;
    };
    static constexpr KanaMap kTransitions[] = {
        // Hiragana vowels & small variants
        { "あ", "ぁ" }, { "ぁ", "あ" },
        { "い", "ぃ" }, { "ぃ", "い" },
        { "う", "ぅ" }, { "ぅ", "ゔ" }, { "ゔ", "う" },
        { "え", "ぇ" }, { "ぇ", "え" },
        { "お", "ぉ" }, { "ぉ", "お" },
        { "や", "ゃ" }, { "ゃ", "や" },
        { "ゆ", "ゅ" }, { "ゅ", "ゆ" },
        { "よ", "ょ" }, { "ょ", "よ" },
        { "わ", "ゎ" }, { "ゎ", "わ" },
        // Hiragana dakuten / handakuten / sokuon
        { "か", "が" }, { "が", "か" },
        { "き", "ぎ" }, { "ぎ", "き" },
        { "く", "ぐ" }, { "ぐ", "く" },
        { "け", "げ" }, { "げ", "け" },
        { "こ", "ご" }, { "ご", "こ" },
        { "さ", "ざ" }, { "ざ", "さ" },
        { "し", "じ" }, { "じ", "し" },
        { "す", "ず" }, { "ず", "す" },
        { "せ", "ぜ" }, { "ぜ", "せ" },
        { "そ", "ぞ" }, { "ぞ", "そ" },
        { "た", "だ" }, { "だ", "た" },
        { "ち", "ぢ" }, { "ぢ", "ち" },
        { "つ", "づ" }, { "づ", "っ" }, { "っ", "つ" },
        { "て", "で" }, { "で", "て" },
        { "と", "ど" }, { "ど", "と" },
        { "は", "ば" }, { "ば", "ぱ" }, { "ぱ", "は" },
        { "ひ", "び" }, { "び", "ぴ" }, { "ぴ", "ひ" },
        { "ふ", "ぶ" }, { "ぶ", "ぷ" }, { "ぷ", "ふ" },
        { "へ", "べ" }, { "べ", "ぺ" }, { "ぺ", "へ" },
        { "ほ", "ぼ" }, { "ぼ", "ぽ" }, { "ぽ", "ほ" },
        // Katakana vowels & small variants
        { "ア", "ァ" }, { "ァ", "ア" },
        { "イ", "ィ" }, { "ィ", "イ" },
        { "ウ", "ゥ" }, { "ゥ", "ヴ" }, { "ヴ", "ウ" },
        { "エ", "ェ" }, { "ェ", "エ" },
        { "オ", "ォ" }, { "ォ", "オ" },
        { "ヤ", "ャ" }, { "ャ", "ヤ" },
        { "ユ", "ュ" }, { "ュ", "ユ" },
        { "ヨ", "ョ" }, { "ョ", "ヨ" },
        { "ワ", "ヮ" }, { "ヮ", "ワ" },
        // Katakana dakuten / handakuten / sokuon
        { "カ", "ガ" }, { "ガ", "カ" },
        { "キ", "ギ" }, { "ギ", "キ" },
        { "ク", "グ" }, { "グ", "ク" },
        { "ケ", "ゲ" }, { "ゲ", "ケ" },
        { "コ", "ゴ" }, { "ゴ", "コ" },
        { "サ", "ザ" }, { "ザ", "サ" },
        { "シ", "ジ" }, { "ジ", "シ" },
        { "ス", "ズ" }, { "ズ", "ス" },
        { "セ", "ゼ" }, { "ゼ", "セ" },
        { "ソ", "ゾ" }, { "ゾ", "ソ" },
        { "タ", "ダ" }, { "ダ", "タ" },
        { "チ", "ヂ" }, { "ヂ", "チ" },
        { "ツ", "ヅ" }, { "ヅ", "ッ" }, { "ッ", "ツ" },
        { "テ", "デ" }, { "デ", "テ" },
        { "ト", "ド" }, { "ド", "ト" },
        { "ハ", "バ" }, { "バ", "パ" }, { "パ", "ハ" },
        { "ヒ", "ビ" }, { "ビ", "ピ" }, { "ピ", "ヒ" },
        { "フ", "ブ" }, { "ブ", "プ" }, { "プ", "フ" },
        { "ヘ", "ベ" }, { "ベ", "ペ" }, { "ペ", "ヘ" },
        { "ホ", "ボ" }, { "ボ", "ポ" }, { "ポ", "ホ" },
    };

    for (const auto& entry : kTransitions) {
        if (lastCp == entry.from) {
            text.replace(start, text.size() - start, entry.to);
            return true;
        }
    }
    return false;
}

inline bool appendToken(std::string& text, const std::string& token, int maxCodepoints, int bitmask = kDisableNone) {
    if (token.empty() || isTokenDisabled(token, bitmask)) return false;
    if (token == kJaKanaModifierToken) {
        return applyJapaneseKanaModifier(text);
    }
    const size_t limit = static_cast<size_t>(maxCodepoints > 0 ? maxCodepoints : 256);
    const size_t curLen = utf8CodepointCount(text);
    const size_t addLen = utf8CodepointCount(token);
    if (curLen + addLen > limit) return false;
    text += token;
    return true;
}

inline std::string tailDisplaySlice(const std::string& text, size_t maxVisibleCodepoints) {
    if (maxVisibleCodepoints <= 1) return text;
    const size_t total = utf8CodepointCount(text);
    if (total <= maxVisibleCodepoints) return text;

    const size_t skip = total - maxVisibleCodepoints + 1;
    size_t cp = 0;
    size_t i = 0;
    while (i < text.size() && cp < skip) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        size_t charLen = 1;
        if ((c & 0x80) == 0) charLen = 1;
        else if ((c & 0xE0) == 0xC0) charLen = 2;
        else if ((c & 0xF0) == 0xE0) charLen = 3;
        else if ((c & 0xF8) == 0xF0) charLen = 4;
        i += (i + charLen <= text.size()) ? charLen : (text.size() - i);
        ++cp;
    }
    return std::string("\xE2\x80\xA6") + text.substr(i);
}

inline bool prefersLatinLayout(const std::string& initialText) {
    return initialText.find("://") != std::string::npos ||
           initialText.find("sdmc:") != std::string::npos ||
           initialText.find('/') != std::string::npos ||
           initialText.find('@') != std::string::npos;
}

inline Layout initialLayoutFor(Layout primary, const std::string& initialText, Layout lastAlpha) {
    if (primary == Layout::SYM) {
        primary = Layout::EN;
    }
    if (prefersLatinLayout(initialText)) {
        return Layout::EN;
    }
    if (lastAlpha == primary || lastAlpha == Layout::EN) {
        return lastAlpha;
    }
    return Layout::EN;
}

inline Layout toggleAlphaLayout(Layout current, Layout primary, Layout& lastAlpha) {
    if (primary == Layout::SYM) {
        primary = Layout::EN;
    }
    if (lastAlpha != primary && lastAlpha != Layout::EN) {
        lastAlpha = Layout::EN;
    }
    if (current == Layout::SYM) {
        return lastAlpha;
    }
    if (primary == Layout::EN) {
        lastAlpha = Layout::EN;
        return Layout::EN;
    }
    const Layout next = (current == Layout::EN) ? primary : Layout::EN;
    lastAlpha = next;
    return next;
}

inline Layout nextCycleLayout(Layout current, Layout primary, Layout& lastAlpha) {
    if (primary == Layout::SYM) {
        primary = Layout::EN;
    }
    if (primary == Layout::EN) {
        lastAlpha = Layout::EN;
        return (current == Layout::EN) ? Layout::SYM : Layout::EN;
    }
    if (current == Layout::EN) {
        lastAlpha = primary;
        return primary;
    }
    if (current == primary) {
        return Layout::SYM;
    }
    lastAlpha = Layout::EN;
    return Layout::EN;
}

} // namespace util::kbd
