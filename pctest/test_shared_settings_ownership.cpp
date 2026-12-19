#include "../source/installer/shared_settings_ownership.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

int main() {
    namespace fs = std::filesystem;
    using installer::homebrewOwnsOunceSettings;
    using installer::isOunceSettingsPath;

    auto root = fs::temp_directory_path()
        / ("tsnx-settings-owner-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    auto previous = fs::current_path();
    fs::create_directories(root / "switch/ounce2nx");
    fs::create_directories(root / "switch/appstore/.get/packages/ounce2nx");
    fs::current_path(root);

    const auto manifest = root / "switch/appstore/.get/packages/ounce2nx/manifest.install";
    const std::string nroRel = "./switch/ounce2nx/Ounce2NX.nro";
    const auto nroFile = root / "switch/ounce2nx/Ounce2NX.nro";

    // Path matching checks
    assert(isOunceSettingsPath("sdmc:/SWITCH/Ounce2NX/OUNCE2NX.NRO"));
    assert(isOunceSettingsPath("/switch/ounce2nx/Ounce2NX.nro"));
    assert(isOunceSettingsPath(nroRel));
    assert(!isOunceSettingsPath("switch/other/ounce2nx.nro"));
    assert(!isOunceSettingsPath("switch/ounce2nx/games/ounce2nx.nro"));

    // Fresh install (no manifest)
    assert(!homebrewOwnsOunceSettings(nroRel, "./"));
    assert(!homebrewOwnsOunceSettings("sdmc:/switch/ounce2nx/Ounce2NX.nro", root.string()));

    // Stale receipt alone without live NRO
    std::ofstream(manifest) << "U: switch/ounce2nx/Ounce2NX.nro\r\n";
    assert(!homebrewOwnsOunceSettings(nroRel, "./"));

    // Short / invalid NRO file
    std::ofstream(nroFile, std::ios::binary) << "too short";
    assert(!homebrewOwnsOunceSettings(nroRel, "./"));

    // Valid NRO0 header + U: receipt
    std::ofstream(nroFile, std::ios::binary) << std::string(16, '\0') << "NRO0";
    assert(homebrewOwnsOunceSettings(nroRel, "./"));
    assert(homebrewOwnsOunceSettings("sdmc:/switch/ounce2nx/Ounce2NX.nro", root.string()));
    assert(homebrewOwnsOunceSettings("switch/ounce2nx/Ounce2NX.nro", root.string()));
    assert(!homebrewOwnsOunceSettings("switch/other/ounce2nx.nro", "./"));

    // Leading slash and non-U manifest ops (E:, G:)
    std::ofstream(manifest) << "E: /switch/ounce2nx/Ounce2NX.nro\n";
    assert(homebrewOwnsOunceSettings("sdmc:/switch/ounce2nx/Ounce2NX.nro", root.string()));
    std::ofstream(manifest) << "G: switch/ounce2nx/Ounce2NX.nro\n";
    assert(homebrewOwnsOunceSettings("sdmc:/switch/ounce2nx/Ounce2NX.nro", root.string()));

    // Manifest pointing to unrelated path
    std::ofstream(manifest) << "U: switch/something-else/Ounce2NX.nro\n";
    assert(!homebrewOwnsOunceSettings(nroRel, "./"));

    // Case-insensitive package directory (Ounce2NX)
    fs::remove_all(root / "switch/appstore/.get/packages/ounce2nx");
    fs::create_directories(root / "switch/appstore/.get/packages/Ounce2NX");
    const auto upperManifest = root / "switch/appstore/.get/packages/Ounce2NX/manifest.install";
    std::ofstream(upperManifest) << "U: switch/ounce2nx/Ounce2NX.nro\n";
    assert(homebrewOwnsOunceSettings("sdmc:/switch/ounce2nx/Ounce2NX.nro", root.string()));

    fs::current_path(previous);
    fs::remove_all(root);
    std::cout << "test_shared_settings_ownership: all checks passed\n";
    return 0;
}
