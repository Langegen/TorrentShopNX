#include "../source/installer/shared_settings_ownership.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>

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
    const auto manifest = "switch/appstore/.get/packages/ounce2nx/manifest.install";
    const std::string nro = "./switch/ounce2nx/Ounce2NX.nro";
    assert(isOunceSettingsPath("sdmc:/SWITCH/Ounce2NX/OUNCE2NX.NRO"));
    assert(isOunceSettingsPath(nro));
    assert(!isOunceSettingsPath("switch/other/ounce2nx.nro"));
    assert(!isOunceSettingsPath("switch/ounce2nx/games/ounce2nx.nro"));
    assert(!homebrewOwnsOunceSettings(nro, "./"));  // fresh install
    std::ofstream(manifest) << "U: switch/ounce2nx/Ounce2NX.nro\r\n";
    assert(!homebrewOwnsOunceSettings(nro, "./"));  // stale receipt alone
    std::ofstream(nro, std::ios::binary) << "too short";
    assert(!homebrewOwnsOunceSettings(nro, "./"));
    std::ofstream(nro, std::ios::binary) << std::string(16, '\0') << "NRO0";
    assert(homebrewOwnsOunceSettings(nro, "./"));  // preserve independently managed copy
    assert(!homebrewOwnsOunceSettings("switch/other/ounce2nx.nro", "./"));
    std::ofstream(manifest) << "U: switch/something-else/Ounce2NX.nro\n";
    assert(!homebrewOwnsOunceSettings(nro, "./"));
    fs::current_path(previous);
    fs::remove_all(root);
}
