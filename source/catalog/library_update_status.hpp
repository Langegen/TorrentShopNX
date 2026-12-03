#pragma once

#include "game_version.hpp"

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

} // namespace ui
