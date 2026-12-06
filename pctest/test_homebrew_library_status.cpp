#include "catalog/homebrew_library_status.hpp"

#include <cassert>
#include <fstream>
#include <iterator>
#include <iostream>

int main(int argc, char** argv) {
    using namespace homebrew;
    const auto state = libraryStatus;
    Package p;
    p.name = "some-app";
    p.version = "1.2.10";
    p.download_url = "https://example.com/app.zip";
    p.manifest_url = "https://example.com/manifest";
    Installed local;
    local.present = true;
    local.version = "1.2.9";
    assert(state(&p, local) == LibraryStatus::Update);
    auto current = local;
    current.version = "v1.2.10";
    assert(state(&p, current) == LibraryStatus::Current);
    auto newer = local;
    newer.version = "1.3";
    assert(state(&p, newer) == LibraryStatus::CatalogOlder);
    auto unknown = local;
    unknown.version = "";
    assert(state(&p, unknown) == LibraryStatus::CannotCompare);
    unknown.version = "1.0.0-f0cd06402";
    assert(state(&p, unknown) == LibraryStatus::CannotCompare);
    auto manual = local;
    manual.untracked = true;
    assert(state(&p, manual) == LibraryStatus::Update);
    auto dated = p;
    dated.version = "12/02/2025";
    auto localDated = manual;
    localDated.version = "12.02.2025";
    assert(state(&dated, localDated) == LibraryStatus::Current);
    localDated.version = "02.12.2025";
    assert(state(&dated, localDated) == LibraryStatus::CannotCompare);
    assert(state(nullptr, local) == LibraryStatus::NoDownload);
    auto missing = p;
    missing.download_url.clear();
    assert(state(&missing, local) == LibraryStatus::NoDownload);
    missing.download_url = "http://example.com/app.zip";
    assert(state(&missing, local) == LibraryStatus::NoDownload);
    missing.download_url = p.download_url;
    missing.manifest_url.clear();
    assert(state(&missing, local) == LibraryStatus::NoDownload);
    if (argc == 2) {
        std::ifstream file(argv[1]);
        std::string json((std::istreambuf_iterator<char>(file)), {});
        std::vector<Package> packages;
        IndexExtras extras;
        std::string error;
        assert(parseOwnIndex(json, packages, extras, error));
        for (auto dbi : packages) {
            if (dbi.name != "dbipatcher") continue;
            manual.version = "898";
            assert(state(&dbi, manual) == LibraryStatus::Update);
            dbi.sha256.clear();
            assert(state(&dbi, manual) == LibraryStatus::NoDownload);
            std::cout << "Real DBI feed: verified\n";
            return 0;
        }
        assert(false && "DBI fixture missing");
    }
}
