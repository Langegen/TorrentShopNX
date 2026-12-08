#pragma once

#include "homebrew_fs.hpp"
#include "homebrew_package.hpp"
#include "local_port_identity.hpp"

#include <fstream>

namespace homebrew {

inline constexpr const char* kHbmenuRoot = "hbmenu.nro";
inline constexpr const char* kHbmenuSwitch = "switch/hbmenu.nro";

inline bool isNxHbmenu(const Package& p) {
    return fsx::lower(p.name) == "hbmenu" &&
           fsx::lower(p.repo) == "switchbrew/nx-hbmenu" &&
           fsx::lower(normalizeRelPath(p.binary)) == kHbmenuRoot;
}

inline std::string nxHbmenuVersion(const std::string& sdRoot, const char* path) {
    std::ifstream file(sdRoot + path, std::ios::binary);
    return file ? catalog::localNroVersion(file, "nx-hbmenu") : std::string{};
}

// Protect the root hbmenu.nro slot when nx-hbmenu lives in switch/hbmenu.nro
// or when another launcher (e.g. sphaira) occupies sdmc:/hbmenu.nro.
inline bool nxHbmenuRootIsProtected(const std::string& sdRoot) {
    return !nxHbmenuVersion(sdRoot, kHbmenuSwitch).empty() ||
           (fsx::fileExists(sdRoot + kHbmenuRoot) && nxHbmenuVersion(sdRoot, kHbmenuRoot).empty());
}

} // namespace homebrew
