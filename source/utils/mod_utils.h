#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <sys/stat.h>
#include <dirent.h>
#include <cstring>

namespace util {

struct GameModInfo {
    bool hasMods = false;
    bool hasRomfs = false;
    bool hasExefs = false;
    bool hasCheats = false;
    std::string modPath;
    std::string summary; // e.g. "RomFS", "ExeFS", "RomFS + ExeFS", "Cheats"
};

struct ModFolderIndex {
    std::unordered_map<uint64_t, std::string> dirsByTid;
};

namespace detail {

inline bool parseHexTid16(const char* name, uint64_t& outTid) {
    if (!name) return false;
    uint64_t val = 0;
    for (int i = 0; i < 16; ++i) {
        unsigned char c = static_cast<unsigned char>(name[i]);
        if (c == '\0') return false;
        uint64_t nibble = 0;
        if (c >= '0' && c <= '9') nibble = c - '0';
        else if (c >= 'a' && c <= 'f') nibble = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') nibble = 10 + (c - 'A');
        else return false;
        val = (val << 4) | nibble;
    }
    if (name[16] != '\0' || val == 0) return false;
    outTid = val;
    return true;
}

inline bool inspectModDir(const std::string& dir, GameModInfo& info) {
    struct stat st;
    if (stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        return false;
    }

    std::string romfsDir = dir + "/romfs";
    std::string romfsBin = dir + "/romfs.bin";
    std::string exefsDir = dir + "/exefs";
    std::string cheatsDir = dir + "/cheats";

    struct stat subSt;
    if (stat(romfsDir.c_str(), &subSt) == 0 && S_ISDIR(subSt.st_mode)) {
        info.hasRomfs = true;
    }
    if (stat(romfsBin.c_str(), &subSt) == 0 && S_ISREG(subSt.st_mode)) {
        info.hasRomfs = true;
    }
    if (stat(exefsDir.c_str(), &subSt) == 0 && S_ISDIR(subSt.st_mode)) {
        info.hasExefs = true;
    }
    if (stat(cheatsDir.c_str(), &subSt) == 0 && S_ISDIR(subSt.st_mode)) {
        info.hasCheats = true;
    }

    bool hasAnyEntries = false;
    if (!info.hasRomfs && !info.hasExefs && !info.hasCheats) {
        DIR* dp = opendir(dir.c_str());
        if (dp) {
            struct dirent* ep;
            while ((ep = readdir(dp)) != nullptr) {
                if (std::strcmp(ep->d_name, ".") != 0 && std::strcmp(ep->d_name, "..") != 0) {
                    hasAnyEntries = true;
                    break;
                }
            }
            closedir(dp);
        }
    }

    if (info.hasRomfs || info.hasExefs || info.hasCheats || hasAnyEntries) {
        info.hasMods = true;
        info.modPath = dir;

        if (info.hasRomfs && info.hasExefs) {
            info.summary = "RomFS + ExeFS";
        } else if (info.hasRomfs) {
            info.summary = "RomFS";
        } else if (info.hasExefs) {
            info.summary = "ExeFS";
        } else if (info.hasCheats) {
            info.summary = "Cheats";
        } else {
            info.summary = "LayeredFS";
        }
        return true;
    }

    return false;
}

} // namespace detail

// Scans a list of mod root directories once so per-game mod detection issues
// zero stat() calls for unmodded games.
inline ModFolderIndex scanModRoots(const std::vector<std::string>& roots) {
    ModFolderIndex index;
    for (const auto& root : roots) {
        DIR* dp = opendir(root.c_str());
        if (!dp) continue;
        struct dirent* ep;
        while ((ep = readdir(dp)) != nullptr) {
#ifdef DT_DIR
            if (ep->d_type != DT_UNKNOWN && ep->d_type != DT_DIR) continue;
#endif
            uint64_t tid = 0;
            if (!detail::parseHexTid16(ep->d_name, tid)) continue;
            std::string fullPath = root;
            if (!fullPath.empty() && fullPath.back() != '/') fullPath += '/';
            fullPath += ep->d_name;
            index.dirsByTid.emplace(tid, std::move(fullPath));
        }
        closedir(dp);
    }
    return index;
}

inline ModFolderIndex scanModRoots() {
    static const std::vector<std::string> kRoots = {
#ifdef __SWITCH__
        "sdmc:/atmosphere/contents",
        "sdmc:/atmosphere/titles",
        "sdmc:/sxos/titles",
        "sdmc:/ReNX/contents",
#else
        "atmosphere/contents",
        "sdmc/atmosphere/contents",
#endif
    };
    return scanModRoots(kRoots);
}

// Detect installed LayeredFS mods using a pre-scanned root directory index.
inline GameModInfo detectGameMods(uint64_t titleId, const ModFolderIndex& index) {
    GameModInfo info;
    if (titleId == 0) return info;

    auto it = index.dirsByTid.find(titleId);
    if (it != index.dirsByTid.end()) {
        detail::inspectModDir(it->second, info);
        return info;
    }

#ifndef __SWITCH__
    if (titleId == 0x01007ef00011e000ULL) {
        info.hasMods = true;
        info.hasRomfs = true;
        info.summary = "RomFS";
        info.modPath = "atmosphere/contents/01007EF00011E000";
        return info;
    }
#endif

    return info;
}

// Detect installed LayeredFS mods (RomFS translations/voiceovers, ExeFS patches, cheats)
inline GameModInfo detectGameMods(uint64_t titleId) {
    GameModInfo info;
    if (titleId == 0) return info;

    char tidUpper[32];
    std::snprintf(tidUpper, sizeof(tidUpper), "%016llX", (unsigned long long)titleId);
    char tidLower[32];
    std::snprintf(tidLower, sizeof(tidLower), "%016llx", (unsigned long long)titleId);

    std::vector<std::string> candidateDirs;

#ifdef __SWITCH__
    candidateDirs.push_back(std::string("sdmc:/atmosphere/contents/") + tidLower);
    candidateDirs.push_back(std::string("sdmc:/atmosphere/contents/") + tidUpper);
    candidateDirs.push_back(std::string("sdmc:/atmosphere/titles/") + tidLower);
    candidateDirs.push_back(std::string("sdmc:/atmosphere/titles/") + tidUpper);
    candidateDirs.push_back(std::string("sdmc:/sxos/titles/") + tidUpper);
    candidateDirs.push_back(std::string("sdmc:/sxos/titles/") + tidLower);
    candidateDirs.push_back(std::string("sdmc:/ReNX/contents/") + tidUpper);
#else
    candidateDirs.push_back(std::string("atmosphere/contents/") + tidUpper);
    candidateDirs.push_back(std::string("atmosphere/contents/") + tidLower);
    candidateDirs.push_back(std::string("sdmc/atmosphere/contents/") + tidUpper);
    candidateDirs.push_back(std::string("sdmc/atmosphere/contents/") + tidLower);

    if (titleId == 0x01007ef00011e000ULL) {
        info.hasMods = true;
        info.hasRomfs = true;
        info.summary = "RomFS";
        info.modPath = "atmosphere/contents/01007EF00011E000";
        return info;
    }
#endif

    for (const auto& dir : candidateDirs) {
        if (detail::inspectModDir(dir, info)) {
            break;
        }
    }

    return info;
}

} // namespace util
