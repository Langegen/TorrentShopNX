#include "catalog/homebrew_catalog.hpp"
#include "catalog/homebrew_installer.hpp"
#include "catalog/homebrew_library_status.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    using namespace homebrew;
    namespace fs = std::filesystem;
    assert(argc == 4);
    const std::string base = std::string(argv[1]) + "/";
    const std::string sd = base + "sd/", cache = base + "cache/", reg = base + "registry/";
    fs::create_directories(sd + "switch");
    fs::create_directories(reg + "hbmenu");
    std::ofstream(reg + "hbmenu/manifest.install") << "U: hbmenu.nro\n";
    std::ofstream(reg + "hbmenu/info.json") << "{\"version\":\"99.9.9\"}";
    fs::copy_file(argv[2], sd + "hbmenu.nro");
    fs::copy_file(argv[3], sd + "switch/hbmenu.nro");
    CatalogConfig cfg;
    cfg.sd_root = sd; cfg.cache_dir = cache; cfg.registry_dir = reg;
    int requests = 0;
    Fetcher fetch = [&](const std::string&, const std::string&) { ++requests; return FetchResult{}; };
    Catalog cat(cfg, fetch, [] { return 0; });
    assert(cat.loadCached());
    Package pkg; assert(cat.find("hbmenu", pkg));
    auto local = cat.installed("hbmenu");
    assert(local.present && local.version == "3.6.1" && local.detected_nro == "switch/hbmenu.nro");
    assert(libraryStatus(&pkg, local) == LibraryStatus::Current);
    auto future = pkg; future.version = "3.6.2";
    assert(libraryStatus(&future, local) == LibraryStatus::NoDownload);
    assert(!libraryCanApplyStorePackage(future, local));
    Installer inst({sd, reg, base + "tmp/"}, fetch, {}, {});
    for (bool replace : {false, true}) {
        auto result = inst.install(future, local, {}, nullptr, replace);
        assert(!result.ok && result.error == InstallError::Forbidden && requests == 0);
    }
    fs::remove(sd + "switch/hbmenu.nro");
    cat.rescanInstalled();
    local = cat.installed("hbmenu");
    assert(!local.present && local.catalog_target_conflict);
    assert(!inst.install(future, local, {}, nullptr).ok && requests == 0);
    fs::copy_file(argv[3], sd + "hbmenu.nro", fs::copy_options::overwrite_existing);
    cat.rescanInstalled();
    local = cat.installed("hbmenu");
    assert(local.present && local.version == "3.6.1" && local.detected_nro == "hbmenu.nro");
    assert(libraryCanApplyStorePackage(future, local));
    std::cout << "PASS: real catalog; installed version 3.6.1; protected launchers; stale registry ignored\n";
}
