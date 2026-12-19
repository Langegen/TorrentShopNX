#pragma once

#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>

namespace installer {

inline std::string stripSdPrefixes(std::string path) {
    for (char& c : path) {
        if (c == '\\') c = '/';
    }
    if (path.size() >= 6) {
        std::string prefix = path.substr(0, 6);
        for (char& c : prefix) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (prefix == "sdmc:/") path.erase(0, 6);
    }
    while (path.rfind("./", 0) == 0) path.erase(0, 2);
    while (!path.empty() && path.front() == '/') path.erase(0, 1);
    return path;
}

inline bool isOunceSettingsPath(std::string path) {
    path = stripSdPrefixes(std::move(path));
    for (char& c : path) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return path == "switch/ounce2nx/ounce2nx.nro";
}

inline std::string joinSdPath(const std::string& sdRoot, const std::string& relPath) {
    if (sdRoot.empty()) return relPath;
    if (sdRoot.back() == '/' || sdRoot.back() == '\\') return sdRoot + relPath;
    return sdRoot + "/" + relPath;
}

inline std::string findPackageManifestCaseInsensitive(const std::string& sdRoot, const std::string& pkgLower) {
    std::error_code ec;
    const std::filesystem::path pkgRoot(joinSdPath(sdRoot, "switch/appstore/.get/packages"));
    for (const auto& entry : std::filesystem::directory_iterator(pkgRoot, ec)) {
        if (ec) break;
        if (!entry.is_directory(ec) || ec) continue;
        std::string name = entry.path().filename().string();
        for (char& c : name) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (name == pkgLower) {
            return (entry.path() / "manifest.install").string();
        }
    }
    return {};
}

// A live NRO without a Homebrew receipt is not known to be independently
// managed. Preserve a registered copy even when an old port receipt owns
// the same path, but allow a port to supply a missing helper on first install.
inline bool homebrewOwnsOunceSettings(const std::string& path, const std::string& sdRoot) {
    const std::string relPath = stripSdPrefixes(path);
    if (!isOunceSettingsPath(relPath)) return false;

    const std::string manifestPath = findPackageManifestCaseInsensitive(sdRoot, "ounce2nx");
    if (manifestPath.empty()) return false;

    std::ifstream manifest(manifestPath);
    std::string line;
    while (std::getline(manifest, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 4 || line[1] != ':' || line[2] != ' ') continue;
        const char op = static_cast<char>(std::toupper(static_cast<unsigned char>(line[0])));
        if (op != 'U' && op != 'E' && op != 'G' && op != 'L') continue;
        if (!isOunceSettingsPath(line.substr(3))) continue;

        // Require the NRO header in the live file as well as the receipt.
        const std::string livePath = joinSdPath(sdRoot, relPath);
        std::ifstream nro(livePath, std::ios::binary);
        nro.seekg(0x10);
        char magic[4]{};
        return static_cast<bool>(nro.read(magic, sizeof(magic))) &&
               std::string(magic, sizeof(magic)) == "NRO0";
    }
    return false;
}

} // namespace installer
