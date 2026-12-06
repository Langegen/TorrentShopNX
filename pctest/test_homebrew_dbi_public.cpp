#include "catalog/homebrew_catalog.hpp"
#include "catalog/homebrew_dbi.hpp"
#include "catalog/homebrew_installer.hpp"
#include "catalog/homebrew_library_status.hpp"
#include <cassert>
#include <iostream>

using namespace homebrew;
namespace fs = std::filesystem;
std::string read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
int main(int argc,char** argv){
    assert(argc == 5);
    const fs::path t=argv[1], assets=argv[2], old=argv[3];
    const auto alternate = t / "sd/switch/Tools/DBI";
    const auto launched = alternate / "DBI.nro";
    fs::create_directories(alternate);
    fs::create_directories(t/"cache");
    fs::copy_file(argv[4], t/"cache/homebrew.json");
    fs::copy_file(old/"switch-repo.json", t/"cache/repo.json");
    fs::copy_file(old/"old-DBI.nro", launched);
    fs::copy_file(old/"old-translation.bin", alternate/"translation.bin");
    std::ofstream(alternate/"dbi.config") << "keep configuration";
    std::ofstream(alternate/"dbi.locations") << "keep locations";
    const auto sd = (t/"sd").string()+"/", reg=(t/"registry").string();
    Catalog cat({(t/"cache").string(),reg,sd,"none","none"}, {}, []{return 1LL;});
    assert(cat.loadCached());
    Package p; assert(cat.find("dbipatcher",p) && isPublishedDbi921(p));
    const auto before=cat.installed(p.name);
    assert(before.version=="898" && before.detected_nro=="switch/Tools/DBI/DBI.nro");
    assert(libraryStatus(&p,before)==LibraryStatus::Update && cat.libraryUpdatesAvailable()==1);
    bool corruptLanguage=true;
    int downloads=0;
    Installer inst({sd,reg,(t/"tmp").string()}, {}, [&](const auto& url, const auto& dst, const auto&, const auto*, auto&){
        ++downloads;
        if (url==kDbi921Program) return fs::copy_file(assets/"DBI.nro",dst);
        assert(url==kDbi921Chinese);
        if(corruptLanguage) { std::ofstream(dst)<<"corrupt";return true; }
        return fs::copy_file(assets/"translation.bin",dst);
    },[](auto&){return 100000000LL;});
    const auto failed=inst.install(p,before,{},{},true);
    assert(!failed.ok && failed.error==InstallError::Checksum);
    assert(read(launched)==read(old/"old-DBI.nro"));
    assert(read(alternate/"translation.bin")==read(old/"old-translation.bin"));
    fs::create_directories(t/"sd/switch/other");
    fs::copy_file(old/"old-DBI.nro",t/"sd/switch/other/DBI.nro");
    cat.rescanInstalled();
    assert(cat.installed(p.name).catalog_target_conflict);
    const auto duplicate=inst.install(p,before,{},{},true);
    assert(!duplicate.ok && duplicate.error==InstallError::Forbidden && downloads==2);
    fs::remove(t/"sd/switch/other/DBI.nro");
    cat.rescanInstalled();
    corruptLanguage=false;
    const auto ok=inst.install(p,cat.installed(p.name),{},{},true);
    if(!ok.ok) std::cerr<<ok.message<<"\n";
    assert(ok.ok && ok.written.size()==2 && ok.removed.empty());
    assert(!fs::exists(t/"sd/switch/dbipatcher/dbipatcher.nro"));
    assert(read(launched)==read(assets/"DBI.nro"));
    assert(read(alternate/"translation.bin")==read(assets/"translation.bin"));
    assert(read(alternate/"dbi.config")=="keep configuration");
    assert(read(alternate/"dbi.locations")=="keep locations");
    cat.rescanInstalled();
    assert(cat.installed(p.name).version=="921" && cat.libraryUpdatesAvailable()==0);
    std::cout<<"PASS: authentic DBI 898->921 at non-default location; duplicate and tampered language blocked; settings kept\n";
}
