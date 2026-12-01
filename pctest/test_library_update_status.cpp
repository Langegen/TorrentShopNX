#include "../source/catalog/library_update_status.hpp"

#include <cassert>

int main() {
    using catalog::VersionCmp;
    using ui::GameUpdateStatus;
    using ui::classifyLibraryUpdate;
    using ui::isUnverifiedLibraryUpdate;

    assert(classifyLibraryUpdate(false, false, false, VersionCmp::Unknown) == GameUpdateStatus::CatalogUnavailable);
    assert(classifyLibraryUpdate(true, false, false, VersionCmp::Unknown) == GameUpdateStatus::NotInCatalog);
    // A fuzzy name must not advertise an update even if a newer version is visible.
    assert(classifyLibraryUpdate(true, true, false, VersionCmp::Newer) == GameUpdateStatus::NameMatchOnly);
    assert(classifyLibraryUpdate(true, true, true, VersionCmp::Unknown) == GameUpdateStatus::VersionUnavailable);
    assert(classifyLibraryUpdate(true, true, true, VersionCmp::Newer) == GameUpdateStatus::UpdateAvailable);
    assert(classifyLibraryUpdate(true, true, true, VersionCmp::Same) == GameUpdateStatus::UpToDate);
    assert(classifyLibraryUpdate(true, true, true, VersionCmp::Older) == GameUpdateStatus::UpToDate);

    assert(isUnverifiedLibraryUpdate(GameUpdateStatus::Unknown));
    assert(isUnverifiedLibraryUpdate(GameUpdateStatus::CatalogUnavailable));
    assert(isUnverifiedLibraryUpdate(GameUpdateStatus::NotInCatalog));
    assert(isUnverifiedLibraryUpdate(GameUpdateStatus::NameMatchOnly));
    assert(isUnverifiedLibraryUpdate(GameUpdateStatus::VersionUnavailable));
    assert(!isUnverifiedLibraryUpdate(GameUpdateStatus::UpdateAvailable));
    assert(!isUnverifiedLibraryUpdate(GameUpdateStatus::UpToDate));
    assert(!isUnverifiedLibraryUpdate(GameUpdateStatus::UpdateIgnored));
    assert(!isUnverifiedLibraryUpdate(GameUpdateStatus::NotInstalled));
}
