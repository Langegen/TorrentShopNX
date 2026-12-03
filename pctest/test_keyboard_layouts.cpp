#include "utils/keyboard_layouts.h"

#include <cassert>
#include <iostream>
#include <string>

static void expect(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        std::exit(1);
    }
}

int main() {
    using namespace util::kbd;

    // 1. All 13 layouts x 2 shift states x 4x12 keys are non-empty & valid UTF-8
    const Layout allLayouts[] = {
        Layout::EN, Layout::RU, Layout::UA, Layout::ES, Layout::FR,
        Layout::DE, Layout::IT, Layout::PT, Layout::HU, Layout::VI,
        Layout::AR, Layout::JA, Layout::SYM
    };
    for (Layout l : allLayouts) {
        for (bool s : {false, true}) {
            for (int r = 0; r < kRows; ++r) {
                for (int c = 0; c < kCols; ++c) {
                    const char* tok = keyText(l, s, r, c);
                    expect(tok != nullptr && tok[0] != '\0', "every grid cell must be non-empty");
                    expect(utf8CodepointCount(tok) >= 1, "every grid cell must contain at least one UTF-8 codepoint");
                }
            }
        }
    }
    expect(std::string(keyText(Layout::EN, false, -1, 0)).empty(), "out of bounds row returns empty");
    expect(std::string(keyText(Layout::EN, false, 0, 12)).empty(), "out of bounds col returns empty");

    // 2. UTF-8 codepoint counting & popping without breaking multibyte sequences
    expect(utf8CodepointCount("") == 0, "empty codepoint count");
    expect(utf8CodepointCount("Mario 64") == 8, "ascii codepoint count");
    expect(utf8CodepointCount("Привет!") == 7, "cyrillic + ascii codepoint count");

    std::string word = "Игр";
    utf8PopBack(word);
    expect(word == "Иг", "utf8PopBack removes whole 2-byte char");
    utf8PopBack(word);
    expect(word == "И", "utf8PopBack leaves 1 cyrillic char");
    utf8PopBack(word);
    expect(word.empty(), "utf8PopBack empties string");
    utf8PopBack(word);
    expect(word.empty(), "utf8PopBack on empty string is safe");

    // 3. Multibyte clamping
    expect(clampUtf8Codepoints("АБВГД", 3) == "АБВ", "clamp stops on UTF-8 boundary");
    expect(clampUtf8Codepoints("abc", 0) == "abc", "clamp max<=0 falls back cleanly");

    // 4. Disable bitmask & max length enforcement
    expect(isTokenDisabled(" ", kDisableSpace), "space disabled when flag set");
    expect(!isTokenDisabled("a", kDisableSpace), "letters allowed when space disabled");
    expect(isTokenDisabled("@", kDisableAt), "@ disabled");
    expect(isTokenDisabled("https://", kDisableForwSlash), "http prefix rejected when / disabled");
    expect(isTokenDisabled("7", kDisableNumbers), "digit rejected when numbers disabled");
    expect(isTokenDisabled("%", kDisableUsername), "% rejected for username preset");

    std::string buf = "ab";
    expect(appendToken(buf, "cd", 4, kDisableNone), "append fits within max");
    expect(buf == "abcd", "buf equals abcd");
    expect(!appendToken(buf, "e", 4, kDisableNone), "append blocked at max length");
    expect(buf == "abcd", "buf unchanged when rejected");

    std::string ru = "Ми";
    expect(appendToken(ru, "р", 3, kDisableNone), "cyrillic append fits by codepoints");
    expect(!appendToken(ru, "!", 3, kDisableNone), "cyrillic max codepoint limit enforced");

    // 5. Tail display slicing preserves UTF-8 and prepends ellipsis
    expect(tailDisplaySlice("short", 10) == "short", "short string untouched");
    std::string sliced = tailDisplaySlice("АБВГДЕЖЗ", 5);
    expect(utf8CodepointCount(sliced) == 5, "sliced UTF-8 length matches budget");
    expect(sliced.find("\xE2\x80\xA6") == 0, "sliced starts with UTF-8 ellipsis");
    expect(sliced == "\xE2\x80\xA6" "ДЕЖЗ", "sliced keeps tail cyrillic chars intact");

    // 6. Initial layout heuristic
    expect(prefersLatinLayout("http://192.168.1.100:8090"), "URL prefers EN");
    expect(prefersLatinLayout("sdmc:/roms/"), "path prefers EN");
    expect(prefersLatinLayout("@langegen"), "contact prefers EN");
    expect(!prefersLatinLayout(""), "empty does not force EN");
    expect(!prefersLatinLayout("Марио"), "cyrillic does not force EN");

    // 7. Locale resolution for all supported app locales & variants
    expect(layoutForLocale("ru") == Layout::RU, "ru -> RU");
    expect(layoutForLocale("ru-RU") == Layout::RU, "ru-RU -> RU");
    expect(layoutForLocale("ua") == Layout::UA, "ua -> UA");
    expect(layoutForLocale("uk") == Layout::UA, "uk -> UA");
    expect(layoutForLocale("uk-UA") == Layout::UA, "uk-UA -> UA");
    expect(layoutForLocale("es") == Layout::ES, "es -> ES");
    expect(layoutForLocale("es-419") == Layout::ES, "es-419 -> ES");
    expect(layoutForLocale("fr") == Layout::FR, "fr -> FR");
    expect(layoutForLocale("fr-CA") == Layout::FR, "fr-CA -> FR");
    expect(layoutForLocale("de") == Layout::DE, "de -> DE");
    expect(layoutForLocale("it") == Layout::IT, "it -> IT");
    expect(layoutForLocale("pt") == Layout::PT, "pt -> PT");
    expect(layoutForLocale("pt-BR") == Layout::PT, "pt-BR -> PT");
    expect(layoutForLocale("hu") == Layout::HU, "hu -> HU");
    expect(layoutForLocale("vi") == Layout::VI, "vi -> VI");
    expect(layoutForLocale("ar") == Layout::AR, "ar -> AR");
    expect(layoutForLocale("ja") == Layout::JA, "ja -> JA");
    expect(layoutForLocale("ja-RYU") == Layout::JA, "ja-RYU -> JA");
    expect(layoutForLocale("en") == Layout::EN, "en -> EN");
    expect(layoutForLocale("en-US") == Layout::EN, "en-US -> EN");
    expect(layoutForLocale("en-GB") == Layout::EN, "en-GB -> EN");
    expect(layoutForLocale("zh-Hans") == Layout::EN, "zh-Hans -> EN");
    expect(layoutForLocale("zh-Hant") == Layout::EN, "zh-Hant -> EN");
    expect(layoutForLocale("zh-CN") == Layout::EN, "zh-CN -> EN");
    expect(layoutForLocale("zh-TW") == Layout::EN, "zh-TW -> EN");
    expect(layoutForLocale("") == Layout::EN, "empty -> EN");
    expect(layoutForLocale("unknown") == Layout::EN, "unknown -> EN");
    expect(layoutForLocale("RU") == Layout::RU, "uppercase RU -> RU");
    expect(layoutForLocale("PT-BR") == Layout::PT, "uppercase PT-BR -> PT");

    // 8. layoutCode & langToggleLabel
    expect(std::string(layoutCode(Layout::EN)) == "EN", "EN code");
    expect(std::string(layoutCode(Layout::RU)) == "RU", "RU code");
    expect(std::string(layoutCode(Layout::UA)) == "UA", "UA code");
    expect(std::string(layoutCode(Layout::ES)) == "ES", "ES code");
    expect(std::string(layoutCode(Layout::FR)) == "FR", "FR code");
    expect(std::string(layoutCode(Layout::DE)) == "DE", "DE code");
    expect(std::string(layoutCode(Layout::IT)) == "IT", "IT code");
    expect(std::string(layoutCode(Layout::PT)) == "PT", "PT code");
    expect(std::string(layoutCode(Layout::HU)) == "HU", "HU code");
    expect(std::string(layoutCode(Layout::VI)) == "VI", "VI code");
    expect(std::string(layoutCode(Layout::AR)) == "AR", "AR code");
    expect(std::string(layoutCode(Layout::JA)) == "JA", "JA code");
    expect(std::string(layoutCode(Layout::SYM)) == "#+=", "SYM code");

    expect(langToggleLabel(Layout::EN) == "EN", "EN toggle label");
    expect(langToggleLabel(Layout::RU) == "RU / EN", "RU toggle label");
    expect(langToggleLabel(Layout::UA) == "UA / EN", "UA toggle label");
    expect(langToggleLabel(Layout::DE) == "DE / EN", "DE toggle label");

    // 9. initialLayoutFor (EN default, stale state fallback, URL override)
    expect(initialLayoutFor(Layout::RU, "", Layout::EN) == Layout::EN, "RU app defaults to EN");
    expect(initialLayoutFor(Layout::UA, "", Layout::EN) == Layout::EN, "UA app defaults to EN");
    expect(initialLayoutFor(Layout::UA, "", Layout::RU) == Layout::EN, "stale lastAlpha from RU falls back to EN in UA");
    expect(initialLayoutFor(Layout::RU, "", Layout::RU) == Layout::RU, "remembers RU when switched in current locale");
    expect(initialLayoutFor(Layout::RU, "http://127.0.0.1", Layout::RU) == Layout::EN, "URL forces EN even if lastAlpha is RU");
    expect(initialLayoutFor(Layout::RU, "Марио", Layout::RU) == Layout::RU, "non-URL keeps lastAlpha RU");

    // 10. toggleAlphaLayout & nextCycleLayout (strictly 2-language + SYM)
    Layout lastAlpha = Layout::EN;
    Layout cur = toggleAlphaLayout(Layout::EN, Layout::RU, lastAlpha);
    expect(cur == Layout::RU && lastAlpha == Layout::RU, "RU toggle EN -> RU");
    cur = toggleAlphaLayout(cur, Layout::RU, lastAlpha);
    expect(cur == Layout::EN && lastAlpha == Layout::EN, "RU toggle RU -> EN (never UA)");
    cur = toggleAlphaLayout(Layout::SYM, Layout::RU, lastAlpha);
    expect(cur == Layout::EN, "RU toggle from SYM returns to lastAlpha EN");

    lastAlpha = Layout::RU;
    expect(toggleAlphaLayout(Layout::SYM, Layout::RU, lastAlpha) == Layout::RU, "RU toggle from SYM returns to lastAlpha RU");

    lastAlpha = Layout::EN;
    cur = nextCycleLayout(Layout::EN, Layout::RU, lastAlpha);
    expect(cur == Layout::RU && lastAlpha == Layout::RU, "RU cycle EN -> RU");
    cur = nextCycleLayout(cur, Layout::RU, lastAlpha);
    expect(cur == Layout::SYM && lastAlpha == Layout::RU, "RU cycle RU -> SYM (lastAlpha preserved)");
    cur = nextCycleLayout(cur, Layout::RU, lastAlpha);
    expect(cur == Layout::EN && lastAlpha == Layout::EN, "RU cycle SYM -> EN");

    lastAlpha = Layout::EN;
    cur = nextCycleLayout(Layout::EN, Layout::UA, lastAlpha);
    expect(cur == Layout::UA, "UA cycle EN -> UA");
    cur = nextCycleLayout(cur, Layout::UA, lastAlpha);
    expect(cur == Layout::SYM, "UA cycle UA -> SYM");
    cur = nextCycleLayout(cur, Layout::UA, lastAlpha);
    expect(cur == Layout::EN, "UA cycle SYM -> EN (never RU)");

    lastAlpha = Layout::EN;
    expect(toggleAlphaLayout(Layout::EN, Layout::EN, lastAlpha) == Layout::EN, "EN toggle stays EN");
    cur = nextCycleLayout(Layout::EN, Layout::EN, lastAlpha);
    expect(cur == Layout::SYM, "EN cycle EN -> SYM");
    cur = nextCycleLayout(cur, Layout::EN, lastAlpha);
    expect(cur == Layout::EN, "EN cycle SYM -> EN");

    // 11. Japanese kana modifier (dakuten / handakuten / small kana)
    std::string ja = "か";
    expect(appendToken(ja, kJaKanaModifierToken, 1, kDisableNone) && ja == "が", "か -> が at maxCodepoints=1");
    expect(appendToken(ja, kJaKanaModifierToken, 1, kDisableNone) && ja == "か", "が -> か");

    ja = "は";
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "ば", "は -> ば");
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "ぱ", "ば -> ぱ");
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "は", "ぱ -> は");

    ja = "つ";
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "づ", "つ -> づ");
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "っ", "づ -> っ");
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "つ", "っ -> つ");

    ja = "ハ";
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "バ", "ハ -> バ");
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "パ", "バ -> パ");
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "ハ", "パ -> ハ");

    ja = "ウ";
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "ゥ", "ウ -> ゥ");
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "ヴ", "ゥ -> ヴ");
    expect(appendToken(ja, kJaKanaModifierToken, 4, kDisableNone) && ja == "ウ", "ヴ -> ウ");

    std::string emptyJa;
    expect(!appendToken(emptyJa, kJaKanaModifierToken, 4, kDisableNone) && emptyJa.empty(), "modifier fails on empty string");
    std::string asciiJa = "a";
    expect(!appendToken(asciiJa, kJaKanaModifierToken, 4, kDisableNone) && asciiJa == "a", "modifier fails on ascii letter");

    std::cout << "ALL test_keyboard_layouts assertions passed.\n";
    return 0;
}
