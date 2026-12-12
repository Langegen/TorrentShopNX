#pragma once

#include <cctype>
#include <fstream>
#include <string>

namespace installer {

inline bool isOunceSettingsPath(std::string path) {
    for (char& c : path) {
        c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (path.rfind("sdmc:/", 0) == 0) path.erase(0, 6);
    else if (path.rfind("./", 0) == 0) path.erase(0, 2);
    return path == "switch/ounce2nx/ounce2nx.nro";
}

// A live NRO without a Homebrew receipt is not known to be independently
// managed. Preserve a registered copy even when an old port receipt owns
// the same path, but allow a port to supply a missing helper on first install.
inline bool homebrewOwnsOunceSettings(const std::string& path, const std::string& sdRoot) {
    if (!isOunceSettingsPath(path)) return false;
    std::ifstream manifest(sdRoot + "switch/appstore/.get/packages/ounce2nx/manifest.install");
    std::string line;
    while (std::getline(manifest, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("U: ", 0) != 0 || !isOunceSettingsPath(line.substr(3))) continue;
        // Require the NRO header in the live file as well as the receipt.
        std::ifstream nro(path, std::ios::binary);
        nro.seekg(0x10);
        char magic[4]{};
        return static_cast<bool>(nro.read(magic, sizeof(magic))) && std::string(magic, sizeof(magic)) == "NRO0";
    }
    return false;
}

} // namespace installer
