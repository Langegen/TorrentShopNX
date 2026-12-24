#include "../source/catalog/port_version.hpp"
#include "../source/catalog/switch_port_format.hpp"
#include "../source/catalog/local_port_identity.hpp"
#include "../source/catalog/homebrew_hbmenu.hpp"
#include "../source/catalog/homebrew_library_status.hpp"
#include "../source/installer/PortInstallPlanner.hpp"
#include "../source/installer/installed_ports.h"
#include "../source/utils/app_paths.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

namespace util { void logLine(const std::string&) {} }

namespace fs = std::filesystem;

namespace {

struct FakeRelease {
    std::string topic_id;
    std::string version;
    std::string magnet;
};

struct FakeInstalled {
    std::string topic_id;
    std::string version;
    std::string release_hash;
};

std::string buildFakeNro(const std::string& name, const std::string& version) {
    // Minimal valid NRO0 -> ASET -> NACP layout for localNroVersion tests.
    const uint32_t asetOff = 0x100;
    const uint32_t nacpRelOff = 0x40;
    const uint32_t nacpSize = 0x4000;
    std::string buf(asetOff + nacpRelOff + nacpSize, '\0');

    auto putLe32 = [&](size_t off, uint32_t v) {
        buf[off + 0] = static_cast<char>(v & 0xff);
        buf[off + 1] = static_cast<char>((v >> 8) & 0xff);
        buf[off + 2] = static_cast<char>((v >> 16) & 0xff);
        buf[off + 3] = static_cast<char>((v >> 24) & 0xff);
    };
    auto putLe64 = [&](size_t off, uint64_t v) {
        for (int i = 0; i < 8; ++i) buf[off + i] = static_cast<char>((v >> (i * 8)) & 0xff);
    };

    std::memcpy(&buf[16], "NRO0", 4);
    putLe32(24, asetOff);

    std::memcpy(&buf[asetOff], "ASET", 4);
    putLe64(asetOff + 24, nacpRelOff);
    putLe64(asetOff + 32, nacpSize);

    const size_t nacp = asetOff + nacpRelOff;
    std::memcpy(&buf[nacp], name.data(), std::min<size_t>(name.size(), 0x1ff));
    std::memcpy(&buf[nacp + 0x3060], version.data(), std::min<size_t>(version.size(), 15));
    return buf;
}

} // namespace

int main() {
    using namespace catalog;

    // 1. Canonical BTIH extraction (hex, base32, urn:btih, magnet with percent-encoding, conflicting xt)
    const std::string hexHash = "0123456789abcdef0123456789abcdef01234567";
    const std::string upperHex = "0123456789ABCDEF0123456789ABCDEF01234567";
    assert(portReleaseHash(upperHex) == hexHash);
    assert(portReleaseHash("urn:btih:" + upperHex) == hexHash);

    const std::string magnetA = "magnet:?xt=urn:btih:" + upperHex + "&dn=Test%20Port&tr=http%3A%2F%2Fa.example";
    const std::string magnetB = "magnet:?dn=Renamed&xt=urn%3Abtih%3A" + hexHash + "&tr=udp%3A%2F%2Fb.example";
    assert(portReleaseHash(magnetA) == hexHash);
    assert(portReleaseHash(magnetB) == hexHash);

    // 32-char base32 representation of 20-byte all-0x00..0x13 or all-0xab
    const std::string base32AllZero(32, 'A');
    assert(portReleaseHash("magnet:?xt=urn:btih:" + base32AllZero) == std::string(40, '0'));

    // Conflicting xt hashes must be rejected
    const std::string conflict = "magnet:?xt=urn:btih:" + hexHash + "&xt=urn:btih:" + std::string(40, 'f');
    assert(portReleaseHash(conflict).empty());
    assert(portReleaseHash("not-a-magnet").empty());

    // Remote backend opaque ID fallback
    assert(installedPortReleaseHash("opaque-server-id-123", magnetA) == hexHash);
    assert(installedPortReleaseHash(std::string(40, 'b'), magnetA) == std::string(40, 'b'));

    // 2. Comparable port versions vs unorderable dates/prereleases/multi-engine strings
    assert(isComparablePortVersion("v1.0.10"));
    assert(isComparablePortVersion("Version 2.1"));
    assert(!isComparablePortVersion("1.0.10-beta"));
    assert(!isComparablePortVersion("2026.09.09"));
    assert(!isComparablePortVersion("09.09.2026"));
    assert(!isComparablePortVersion("NES: 9.1.0 / SNES: 6.0.0"));
    assert(comparePortVersions("1.0.10", "1.0.9") == 1);
    assert(comparePortVersions("1.0", "1.0.0") == 0);
    assert(comparePortVersions("1.0.10-beta", "1.0.9") == 2);

    // 3. Port release comparisons
    FakeInstalled inst{"12345", "1.0.0", hexHash};
    FakeRelease relSame{"12345", "1.0.1", magnetB}; // same canonical BTIH -> UpToDate even if text changed
    assert(comparePortRelease(inst, relSame) == PortUpdateStatus::UpToDate);

    const std::string newHash(40, 'c');
    FakeRelease relNewer{"12345", "1.1.0", "magnet:?xt=urn:btih:" + newHash};
    assert(comparePortRelease(inst, relNewer) == PortUpdateStatus::UpdateAvailable);
    assert(compareInstallablePortRelease(inst, relNewer) == PortUpdateStatus::UpdateAvailable);

    // Newer version without valid torrent -> NoDownload
    FakeRelease relNoDl{"12345", "1.2.0", ""};
    assert(comparePortRelease(inst, relNoDl) == PortUpdateStatus::UpdateAvailable);
    assert(compareInstallablePortRelease(inst, relNoDl) == PortUpdateStatus::NoDownload);

    // Changed BTIH with unorderable version -> ReleaseChanged
    FakeRelease relOpaque{"12345", "2026-12-01", "magnet:?xt=urn:btih:" + newHash};
    assert(comparePortRelease(inst, relOpaque) == PortUpdateStatus::ReleaseChanged);

    // Older catalog version -> Older (no downgrade suggested)
    FakeRelease relOlder{"12345", "0.9.0", "magnet:?xt=urn:btih:" + newHash};
    assert(comparePortRelease(inst, relOlder) == PortUpdateStatus::Older);

    // Legacy manifest (no version, no hash) -> VersionUnavailable
    FakeInstalled legacy{"12345", "", ""};
    assert(comparePortRelease(legacy, relNewer) == PortUpdateStatus::VersionUnavailable);

    // Missing topic / unavailable catalog
    assert(comparePortRelease(inst, FakeRelease{"99999", "2.0.0", magnetA}) == PortUpdateStatus::NotInCatalog);
    assert(comparePortRelease(inst, relNewer, false) == PortUpdateStatus::CatalogUnavailable);

    // 4. Switch port format & localized tags
    assert(hasSwitchNroFormat("Portal [NRO]", ""));
    assert(hasSwitchNroFormat("Test", "NRO, NSP"));
    assert(!hasSwitchNroFormat("Aero Game", "EXE"));
    assert(hasLocalizedSwitchPortTag("Half-Life 移植版", ""));
    assert(hasLocalizedSwitchPortTag("Test", "移植"));

    // 5. PortInstallPlanner::variantIndexForId
    installer::PortInstallPlan plan;
    installer::PortVariant v1;
    v1.id = "rus";
    installer::PortVariant v2;
    v2.id = "eng";
    plan.variants = {v1, v2};
    assert(plan.variantIndexForId("eng") == 1);
    assert(plan.variantIndexForId("missing") == -1);
    assert(plan.variantIndexForId("") == -1);
    installer::PortVariant vDup;
    vDup.id = "eng";
    plan.variants.push_back(vDup);
    assert(plan.variantIndexForId("eng") == -1); // ambiguous ID rejected

    // 6. localNroVersion & nxHbmenuRootIsProtected
    {
        const std::string nro = buildFakeNro("nx-hbmenu", "3.6.1");
        std::istringstream iss(nro);
        assert(localNroVersion(iss, "nx-hbmenu") == "3.6.1");
        iss.clear();
        assert(localNroVersion(iss, "other-app").empty());
        iss.clear();
        assert(localNroVersion(iss, "") == "3.6.1");
    }

    const fs::path tmpRoot = fs::temp_directory_path() / "tsnx_port_ver_test";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);
    fs::create_directories(tmpRoot / "switch", ec);
    {
        const std::string sd = tmpRoot.string() + "/";
        {
            std::ofstream out(sd + "hbmenu.nro", std::ios::binary);
            out << buildFakeNro("sphaira", "0.10.0");
        }
        assert(homebrew::nxHbmenuRootIsProtected(sd)); // sphaira sits at root hbmenu.nro!

        {
            std::ofstream out(sd + "hbmenu.nro", std::ios::binary | std::ios::trunc);
            out << buildFakeNro("nx-hbmenu", "3.6.0");
        }
        assert(!homebrew::nxHbmenuRootIsProtected(sd)); // genuine nx-hbmenu at root, not in switch/

        {
            std::ofstream out(sd + "switch/hbmenu.nro", std::ios::binary | std::ios::trunc);
            out << buildFakeNro("nx-hbmenu", "3.6.1");
        }
        assert(homebrew::nxHbmenuRootIsProtected(sd)); // nx-hbmenu also exists in switch/
    }

    // 7. homebrew_library_status (strict HTTPS only!)
    {
        homebrew::Package pkg;
        pkg.name = "testapp";
        pkg.version = "2.0.0";
        pkg.files = {{homebrew::ManifestOp::Update, "switch/testapp/testapp.nro"}};
        pkg.download_url = "http://192.168.1.50/testapp.zip";
        assert(!homebrew::libraryHasDownload(pkg)); // HTTP must be rejected!
        pkg.download_url = "https://github.com/example/testapp/releases/download/2.0.0/testapp.zip";
        assert(homebrew::libraryHasDownload(pkg));

        homebrew::Installed local;
        local.present = true;
        local.untracked = true;
        local.detected_nro = "switch/testapp/testapp.nro";
        local.version = "1.5.0";
        assert(homebrew::libraryStatus(&pkg, local) == homebrew::LibraryStatus::Update);
        assert(homebrew::libraryCanApplyStorePackage(pkg, local));

        local.version = "2.0.0";
        assert(homebrew::libraryStatus(&pkg, local) == homebrew::LibraryStatus::Current);
        local.version = "2.1.0";
        assert(homebrew::libraryStatus(&pkg, local) == homebrew::LibraryStatus::CatalogOlder);
        assert(!homebrew::libraryCanApplyStorePackage(pkg, local));

        // Dates compare only for equality
        pkg.version = "15.10.2026";
        local.version = "15/10/2026";
        assert(homebrew::libraryStatus(&pkg, local) == homebrew::LibraryStatus::Current);
        local.version = "14.10.2026";
        assert(homebrew::libraryStatus(&pkg, local) == homebrew::LibraryStatus::CannotCompare);
    }

    // 8. InstalledPorts version/release_hash persistence & legacy manifest loading
    {
        // Note: InstalledPorts writes under TSNX_DATA_DIR; we test JSON load/save behavior
        // using a temporary directory only if not interfering with real data, or clean up key.
        const std::string testKey = "__pctest_port_ver__";
        installer::InstalledPort p;
        p.key = testKey;
        p.topic_id = "9999999";
        p.title = "Test Port";
        p.variant_id = "rus";
        p.variant_title = "Russian";
        p.version = "1.2.3";
        p.release_hash = hexHash;
        installer::InstalledPorts::instance().saveReplacing(p);

        installer::InstalledPort loaded;
        assert(installer::InstalledPorts::instance().load(testKey, loaded));
        assert(loaded.version == "1.2.3");
        assert(loaded.release_hash == hexHash);

        // Simulate legacy manifest without version/release_hash
        const std::string mpath = std::string(TSNX_DATA_DIR) + "/ports/" + testKey + ".json";
        {
            std::ofstream out(mpath, std::ios::binary | std::ios::trunc);
            out << R"({"topic_id":"9999999","title":"Test Port","variant":"rus","files":[]})";
        }
        installer::InstalledPort legacyLoaded;
        assert(installer::InstalledPorts::instance().load(testKey, legacyLoaded));
        assert(legacyLoaded.version.empty());
        assert(legacyLoaded.release_hash.empty());

        fs::remove(mpath, ec);
    }

    // Exercise the file/manifest transaction only inside this temporary tree.
    {
        auto previous = fs::current_path();
        fs::current_path(tmpRoot);
        auto& db = installer::InstalledPorts::instance();
        installer::InstalledPort p;
        p.key = p.topic_id = "123";
        p.release_hash = hexHash;
        p.variant_id = "default";
        p.files = {"old/a", "old/b", "untouched"};
        fs::create_directories("old");
        std::ofstream("old/a") << "a";
        std::ofstream("old/b") << "bb";
        std::ofstream("untouched") << "keep";
        db.saveReplacing(p);
        installer::PortLayoutRepair r;
        r.original = p.files;
        r.release = hexHash;
        r.moves = {{"old/a","new/a"}, {"old/b","new/b"}};
        r.expected = {{"new/a",1}, {"new/b",2}, {"missing",3}};
        assert(db.repairLayout(p.key, r, false));
        assert(!fs::exists("new/a") && !fs::exists("missing")); // cancel at preview
        assert(!db.repairLayout(p.key, r, true)); // not downloaded
        auto other = p;
        other.key = other.topic_id = "456";
        db.saveReplacing(other);
        assert(!db.repairLayout(p.key, r, false)); // shared ownership
        fs::remove(std::string(TSNX_DATA_DIR) + "/ports/456.json");
        fs::create_directories("new");
        std::ofstream("new/b") << "foreign";
        assert(!db.repairLayout(p.key, r, false));
        assert(fs::file_size("new/b") == 7);
        fs::remove("new/b");
        std::ofstream("missing") << "123";
        assert(db.repairLayout(p.key, r, true));
        assert(!db.repairLayout(p.key, r, true)); // no replay
        assert(fs::file_size("new/a") == 1 && fs::file_size("new/b") == 2 && !fs::exists("old/a"));
        assert(fs::file_size("untouched") == 4 && fs::exists(std::string(TSNX_DATA_DIR) + "/ports/123.json.before-layout"));
        installer::InstalledPort after;
        assert(db.load("123", after) && after.files == std::vector<std::string>({"new/a","new/b","untouched","missing"}));
        assert(after.release_hash == hexHash && after.forwarder_tids.empty());
        fs::current_path(previous);
    }
    fs::remove_all(tmpRoot, ec);
    std::cout << "test_port_version: ALL PASSED\n";
    return 0;
}
