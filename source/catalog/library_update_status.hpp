#pragma once

#include "game_version.hpp"
#include "port_version.hpp"

#include <cstddef>
#include <vector>

namespace ui {

enum class GameUpdateStatus {
    UpToDate,
    UpdateAvailable,
    UpdateIgnored,
    NotInstalled,
    Unknown,
    CatalogUnavailable,
    NotInCatalog,
    NameMatchOnly,
    VersionUnavailable
};

inline GameUpdateStatus classifyLibraryUpdate(bool catalogAvailable, bool hasRelease,
                                            bool matchedByTitleId, catalog::VersionCmp version) {
    if (!catalogAvailable) return GameUpdateStatus::CatalogUnavailable;
    if (!hasRelease) return GameUpdateStatus::NotInCatalog;
    if (!matchedByTitleId) return GameUpdateStatus::NameMatchOnly;
    switch (version) {
        case catalog::VersionCmp::Newer: return GameUpdateStatus::UpdateAvailable;
        case catalog::VersionCmp::Same:
        case catalog::VersionCmp::Older: return GameUpdateStatus::UpToDate;
        case catalog::VersionCmp::Unknown: return GameUpdateStatus::VersionUnavailable;
    }
    return GameUpdateStatus::Unknown;
}

inline bool isUnverifiedLibraryUpdate(GameUpdateStatus status) {
    switch (status) {
        case GameUpdateStatus::Unknown:
        case GameUpdateStatus::CatalogUnavailable:
        case GameUpdateStatus::NotInCatalog:
        case GameUpdateStatus::NameMatchOnly:
        case GameUpdateStatus::VersionUnavailable: return true;
        default: return false;
    }
}

// Pick up to `maxCandidates` release indices worth probing in Update All.
// Releases without a valid torrent magnet (e.g. metadata-only or HTTPS-only
// entries) and releases not newer than the installed game are skipped without
// consuming a candidate slot.
template <class ReleaseT>
inline std::vector<size_t> selectUpdateProbeCandidates(const std::vector<ReleaseT>& releases,
                                                       uint64_t baseAppId,
                                                       const std::string& installedDisplayVersion,
                                                       uint32_t installedPatchVersion,
                                                       size_t maxCandidates = 2) {
    std::vector<size_t> indices;
    if (maxCandidates == 0) return indices;
    indices.reserve(maxCandidates);
    for (size_t i = 0; i < releases.size() && indices.size() < maxCandidates; ++i) {
        const auto& rel = releases[i];
        if (catalog::portReleaseHash(rel.magnet).empty()) continue;
        const auto cmp = catalog::compareRelease(
            catalog::titleVersionOf(rel, baseAppId),
            installedDisplayVersion, installedPatchVersion);
        if (cmp == catalog::VersionCmp::Same || cmp == catalog::VersionCmp::Older) continue;
        indices.push_back(i);
    }
    return indices;
}

} // namespace ui
