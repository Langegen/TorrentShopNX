// Port release tracking and old-manifest compatibility (no Switch SDK needed).
// From the repository root:
// g++ -std=c++17 -Wall -Wextra -pthread -Isource -I_external/borealis/library/include
//     pctest/test_port_version.cpp source/installer/installed_ports.cpp source/utils/log.cpp
//     -o /tmp/test_port_version
// /tmp/test_port_version

#include "catalog/switch_port_format.hpp"
#include "catalog/port_version.hpp"
#include "installer/PortInstallPlanner.hpp"
#include "installer/installed_ports.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using catalog::PortUpdateStatus;

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char* message) {
    ++checks;
    if (!ok) ++failures;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", message);
}

// Manifests use ./data on the desktop. Keep the test's files and log away
// from an existing checkout's application data, including on failure.
struct TempWorkingDirectory {
    fs::path previous = fs::current_path();
    fs::path root = fs::temp_directory_path() /
        ("tsnx_port_version_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempWorkingDirectory() {
        fs::create_directories(root);
        fs::current_path(root);
    }
    ~TempWorkingDirectory() {
        std::error_code ec;
        fs::current_path(previous, ec);
        fs::remove_all(root, ec);
    }
};

int main() {
    check(catalog::hasSwitchNroFormat("Mini Ninjas (移植版 ) [NRO][RUS]", "NRO") &&
          catalog::hasLocalizedSwitchPortTag("Mini Ninjas (移植版 ) [NRO][RUS]", ""),
          "localized Switch catalog port matches structured format");
    check(catalog::hasSwitchNroFormat("Time Shift (移植版 ) [NRO][RUS]", "NSP"),
          "explicit NRO package tag survives misleading summary format");
    check(!catalog::hasSwitchNroFormat("Windows game [Portable]", "Portable") &&
          !catalog::hasSwitchNroFormat("UNRO demo", "UNRO") &&
          !catalog::hasSwitchNroFormat("regular Switch game", "NSP"),
          "Windows portable, lookalikes and NSP alone do not prove a Switch port");

    const std::string hash = "0123456789abcdef0123456789abcdef01234567";
    const std::string upperHash = "0123456789ABCDEF0123456789ABCDEF01234567";
    const std::string base32 = "AERUKZ4JVPG66AJDIVTYTK6N54ASGRLH";
    const std::string otherHash(40, 'a');
    const std::string magnet = "magnet:?xt=urn:btih:" + hash;
    const std::string changedMagnet = "magnet:?xt=urn:btih:" + otherHash;

    check(catalog::portReleaseHash(upperHash) == hash, "raw hexadecimal identity is case independent");
    check(catalog::portReleaseHash(base32) == hash, "base32 and hexadecimal identify the same torrent");
    check(catalog::portReleaseHash("magnet:?xt=urn:btih:" + base32) == hash,
          "base32 BTIH is accepted in a magnet");
    check(catalog::portReleaseHash("magnet:?dn=Port&tr=https%3A%2F%2Ftracker&xt=urn%3Abtih%3A" + upperHash) == hash,
          "tracker, display name, query ordering and escaped URN do not change identity");
    check(catalog::portReleaseHash("  MAGNET:?xt=URN:BTIH:" + upperHash + "#fragment\n") == hash,
          "magnet scheme, URN case, outer whitespace and fragment are handled");
    check(catalog::portReleaseHash(magnet + "&xt=urn:btih:" + base32) == hash,
          "equivalent duplicate exact topics keep a single identity");
    check(catalog::portReleaseHash(magnet + "&xt=urn:btih:" + otherHash).empty(),
          "conflicting duplicate BTIH values cannot establish identity");
    check(catalog::portReleaseHash("magnet:?xt=urn:btih:" + hash + "g").empty(),
          "a malformed hash is not accepted as a matching prefix");
    check(catalog::portReleaseHash("magnet:?xt=urn%3Abtih%3A%ZZ").empty(),
          "malformed URI escapes leave identity unknown");
    check(catalog::portReleaseHash("magnet:?dn=xt=urn:btih:" + hash).empty(),
          "a display name containing xt is not a release identity");
    check(catalog::portReleaseHash("https://example.invalid/?xt=urn:btih:" + hash).empty(),
          "unrelated URLs are not mistaken for magnets");
    check(catalog::portReleaseHash("magnet:?xt=urn:btmh:1220abcd").empty(),
          "unsupported hash types do not become v1 infohashes");
    check(catalog::installedPortReleaseHash(upperHash, magnet) == hash,
          "installed release identity comes from the backend's real infohash");
    check(catalog::installedPortReleaseHash("42", magnet) == hash,
          "remote numeric torrent IDs fall back to the resolved queued magnet");
    check(catalog::installedPortReleaseHash("opaque-id", "magnet:?xt=urn:btih:" + base32) == hash,
          "remote opaque IDs preserve a known queued base32 content identity");
    check(catalog::installedPortReleaseHash(otherHash, magnet) == otherHash,
          "a mismatching actual hash never adopts stale queued release identity");
    check(catalog::installedPortReleaseHash("42", "not-a-magnet").empty(),
          "neither an opaque ID nor an invalid queued value creates an identity");

    check(catalog::comparePortVersions("v1.0.10", "Ver.1.0.9") == 1,
          "plain versions are compared numerically, including common prefixes");
    check(catalog::comparePortVersions("1.0", "1.0.0") == 0,
          "missing numeric version components count as zero");
    check(catalog::comparePortVersions("2.10.0.1", "2.10.0.2") == -1,
          "four-part release versions retain their final component");
    for (const char* version : {"", "01.11.2026", "2026.11.01", "20261101", "Beta 3.4",
                                "RC1 1d12337", "1.2-beta1", "1.2.3b", "1.2+build1",
                                "1.0 / 2.0", "1.2 (3)", "NES: 9.1 / SNES: 6.0",
                                "1..2", "1.2.", "1234567890", "1.1234567890"}) {
        check(catalog::comparePortVersions(version, "1.0") == 2,
              (std::string("ambiguous, malformed or non-version text is not ordered: ") + version).c_str());
    }

    auto compare = [&](const std::string& installedVersion, const std::string& installedHash,
                       const std::string& latestVersion, const std::string& latestMagnet) {
        return catalog::comparePortRelease("1234", installedVersion, installedHash,
                                           "1234", latestVersion, latestMagnet);
    };
    check(compare("1.0", hash, "1.1", changedMagnet) == PortUpdateStatus::UpdateAvailable,
          "same topic with a newer numeric release offers an update");
    check(compare("1.1", hash, "1.0", changedMagnet) == PortUpdateStatus::Older,
          "an older catalog release is not offered as an update");
    check(compare("1.0", hash, "1.0", changedMagnet) == PortUpdateStatus::ReleaseChanged,
          "same version with a changed torrent is a release change, not a proven upgrade");
    check(compare("Beta 1", hash, "Beta 2", changedMagnet) == PortUpdateStatus::ReleaseChanged,
          "non-numeric releases still report a changed installed torrent");
    check(compare("", hash, "", changedMagnet) == PortUpdateStatus::ReleaseChanged,
          "known fingerprints detect a changed release without version strings");
    check(compare("", hash, "1.2", magnet) == PortUpdateStatus::UpToDate,
          "same installed torrent stays current when catalog version metadata is added");
    check(compare("1.0", hash, "2.0", magnet) == PortUpdateStatus::UpToDate,
          "metadata corrections alone never cause an update notification");
    check(compare("1.0", hash, "1.0", "magnet:?dn=renamed&xt=urn:btih:" + base32) == PortUpdateStatus::UpToDate,
          "equivalent release identities suppress tracker and encoding false positives");
    check(compare("", "", "1.2", changedMagnet) == PortUpdateStatus::VersionUnavailable,
          "legacy installations do not adopt the catalog version as their installed version");
    check(compare("", "invalid", "1.2", changedMagnet) == PortUpdateStatus::VersionUnavailable,
          "malformed saved identity does not create an update notification");
    check(compare("1.0", "", "1.1", changedMagnet) == PortUpdateStatus::UpdateAvailable,
          "a saved version baseline can be compared when the fingerprint is unavailable");
    check(compare("1.1", "", "1.1", "") == PortUpdateStatus::UpToDate,
          "equal known versions can be compared without a fingerprint");
    check(compare("Beta 1", "", "Beta 2", changedMagnet) == PortUpdateStatus::VersionUnavailable,
          "unorderable versions without an installed fingerprint stay unknown");
    check(catalog::comparePortRelease("1234", "1.0", hash, "5678", "9.0", magnet) == PortUpdateStatus::NotInCatalog,
          "another topic is never matched even if its hash or title would match");
    check(catalog::comparePortRelease("", "1.0", hash, "", "9.0", magnet) == PortUpdateStatus::NotInCatalog,
          "two missing topics are not a reliable release match");
    check(catalog::comparePortRelease("1234", "1.0", hash, "", "9.0", magnet) == PortUpdateStatus::NotInCatalog,
          "missing catalog entry is distinct from missing installed version");
    check(catalog::comparePortRelease("1234", "1.0", hash, "1234", "9.0", magnet, false) == PortUpdateStatus::CatalogUnavailable,
          "an unavailable catalog does not report up to date");

    installer::InstalledPort installedForDownload;
    installedForDownload.topic_id = "1234";
    installedForDownload.version = "1.0";
    installedForDownload.release_hash = hash;
    struct CatalogPort { std::string topic_id, version, magnet; };
    check(catalog::compareInstallablePortRelease(installedForDownload, CatalogPort{"1234", "1.1", ""}) ==
              PortUpdateStatus::NoDownload, "newer version with no source is not actionable");
    check(catalog::compareInstallablePortRelease(installedForDownload, CatalogPort{"1234", "1.1", "magnet:?dn=no-infohash"}) ==
              PortUpdateStatus::NoDownload, "invalid source also cannot start the update");
    check(catalog::compareInstallablePortRelease(installedForDownload, CatalogPort{"1234", "1.1", changedMagnet}) ==
              PortUpdateStatus::UpdateAvailable, "known newer version with source remains actionable");
    check(catalog::compareInstallablePortRelease(installedForDownload, CatalogPort{"1234", "1.0", changedMagnet}) ==
              PortUpdateStatus::ReleaseChanged, "same-version changed source remains reviewable");
    check(catalog::compareInstallablePortRelease(installedForDownload, CatalogPort{"1234", "1.0", ""}) ==
              PortUpdateStatus::UpToDate, "current versions do not need a source or an update button");
    check(catalog::compareInstallablePortRelease(installedForDownload, CatalogPort{"2345", "1.1", ""}) ==
              PortUpdateStatus::NotInCatalog, "missing source does not mask an unrelated topic");

    installer::PortInstallPlan plan;
    installer::PortVariant en;
    en.id = "en";
    installer::PortVariant ru;
    ru.id = "ru";
    plan.variants = {en, ru};
    check(plan.variantIndexForId("ru") == 1, "a saved language variant is found by its stable ID");
    plan.variants = {ru, en};
    check(plan.variantIndexForId("ru") == 0,
          "recipe reordering resolves the same variant instead of reusing its old index");
    check(plan.variantIndexForId("vanilla") == -1,
          "a missing saved variant is not replaced by the default");
    check(plan.variantIndexForId("") == -1,
          "an absent saved variant ID does not match a guessed selection");
    plan.variants.push_back(ru);
    check(plan.variantIndexForId("ru") == -1,
          "duplicate variant IDs are ambiguous and cannot silently select a build");
    check(plan.variantIndexForId("en") == 1,
          "unrelated duplicate IDs do not prevent resolving a unique variant");
    check(plan.variantIndexForId("EN") == -1,
          "variant identities use exact matching without title or case heuristics");
    plan.variants.clear();
    check(plan.variantIndexForId("ru") == -1,
          "an empty reconstructed plan has no valid saved variant");

    TempWorkingDirectory temp;
    fs::create_directories("data/ports");
    std::ofstream("data/ports/legacy.json") << R"({
        "topic_id": "1234", "title": "Legacy Port", "variant": "ru", "variant_title": "Russian",
        "installed_at": 123456, "files": ["switch/game/main.nro"], "forwarders": [360287970189639680]
    })";
    auto& manifests = installer::InstalledPorts::instance();
    installer::InstalledPort legacy;
    legacy.version = "sentinel";
    legacy.release_hash = "sentinel";
    check(manifests.load("legacy", legacy), "pre-feature manifest remains readable");
    check(legacy.version.empty() && legacy.release_hash.empty(),
          "old manifests retain an unknown version and fingerprint");
    check(legacy.variant_id == "ru" && legacy.installed_at == 123456 && legacy.files.size() == 1 &&
          legacy.forwarder_tids.size() == 1,
          "legacy variant, installation time, file inventory and forwarders survive");

    struct Release {
        std::string topic_id;
        std::string version;
        std::string magnet;
    };
    const Release release{"1234", "1.2", changedMagnet};
    check(catalog::comparePortRelease(legacy, release) == PortUpdateStatus::VersionUnavailable,
          "the shared object-based rule keeps a legacy installation unknown");

    std::ofstream("data/ports/invalid_optional.json") << R"({"version": null, "release_hash": 123})";
    installer::InstalledPort invalid;
    check(manifests.load("invalid_optional", invalid) && invalid.version.empty() && invalid.release_hash.empty(),
          "non-string optional metadata cannot break scanning existing manifests");

    fs::create_directories("switch/port");
    std::ofstream("switch/port/main.nro") << "test program";
    std::ofstream("switch/port/save.dat") << "user data";
    installer::InstalledPort port;
    port.key = "1234";
    port.topic_id = "1234";
    port.title = "Tracked Port";
    port.variant_id = "vanilla";
    port.variant_title = "Original";
    port.game = "port";
    port.recipe_id = "1234";
    port.version = "1.0.9";
    port.release_hash = hash;
    port.installed_at = 123456;
    port.files = {fs::absolute("switch/port/main.nro").generic_string()};
    port.forwarder_tids = {0x0500000000000000ULL};
    manifests.saveReplacing(port);
    installer::InstalledPort loaded;
    check(manifests.load(port.key, loaded) && loaded.version == port.version && loaded.release_hash == hash,
          "successful install metadata round-trips through the persisted manifest");
    check(loaded.variant_id == port.variant_id && loaded.variant_title == port.variant_title &&
          loaded.recipe_id == port.recipe_id && loaded.game == port.game &&
          loaded.files == port.files && loaded.forwarder_tids == port.forwarder_tids,
          "release tracking preserves the selected variant and existing inventory");
    check(catalog::comparePortRelease(loaded, release) == PortUpdateStatus::UpdateAvailable,
          "a persisted older installation is recognized when the catalog changes");

    port.version = release.version;
    port.release_hash = otherHash;
    const size_t removed = manifests.saveReplacing(port);
    check(manifests.load(port.key, loaded) && catalog::comparePortRelease(loaded, release) == PortUpdateStatus::UpToDate,
          "saving the completed updated release clears the update notification");
    check(removed == 0 && fs::exists("switch/port/main.nro") && fs::exists("switch/port/save.dat"),
          "updating release metadata preserves installed files and untracked user data");

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
