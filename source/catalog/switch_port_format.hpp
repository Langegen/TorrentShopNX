#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace catalog {

// Catalog source is not the target platform: a Windows portable executable
// must stay download-only. Require structured NRO evidence, not just a title word.
inline bool hasSwitchNroFormat(std::string title, std::string format) {
    for (auto& c : title) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (auto& c : format) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    auto tagged = [](const std::string& s) {
        return s.find("[nro]") != std::string::npos || s.find("(nro)") != std::string::npos;
    };
    if (tagged(title)) return true;
    for (size_t i = 0; (i = format.find("nro", i)) != std::string::npos; i += 3) {
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        if ((i == 0 || !word(format[i - 1])) &&
            (i + 3 == format.size() || !word(format[i + 3]))) {
            return true;
        }
    }
    return false;
}

inline bool hasLocalizedSwitchPortTag(std::string_view title, std::string_view genre) {
    return title.find("移植版") != std::string_view::npos ||
           title.find("（移植）") != std::string_view::npos ||
           title.find("(移植)") != std::string_view::npos ||
           title.find("[移植]") != std::string_view::npos ||
           genre == "移植" || genre == "移植版";
}

} // namespace catalog
