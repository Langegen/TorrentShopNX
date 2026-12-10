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

    // Issue #82 regression: two magnetless/metadata-only higher releases ahead
    // of a usable torrent release must not consume the probe slots.
    struct MockTitle {
        uint64_t app_id = 0;
        std::string version;
        uint32_t update_version = 0;
        bool update_known = false;
    };
    struct MockRelease {
        std::string version;
        uint32_t update_version = 0;
        std::string magnet;
        std::vector<MockTitle> titles;
    };
    const uint64_t app = 0x0100000000010000ULL;
    const std::string goodMagnet = "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567";
    const std::string goodMagnet2 = "magnet:?xt=urn:btih:fedcba9876543210fedcba9876543210fedcba98";
    std::vector<MockRelease> releases = {
        {"3.0.0", 196608, "", {}},                                        // metadata-only (no magnet)
        {"2.5.0", 131072, "https://example.invalid/update.nsp", {}},      // non-torrent URI
        {"2.0.0", 131072, goodMagnet, {}},                                // 1st usable torrent!
        {"1.0.0", 65536, goodMagnet2, {}},                                // same as installed (skipped)
        {"2.1.0", 131072, goodMagnet2, {}},                               // 2nd usable torrent!
    };
    auto picks = ui::selectUpdateProbeCandidates(releases, app, "1.0.0", 65536, 2);
    assert(picks.size() == 2);
    assert(picks[0] == 2);
    assert(picks[1] == 4);
}
