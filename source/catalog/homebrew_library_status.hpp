#pragma once

#include "homebrew_package.hpp"
#include "port_version.hpp"

namespace homebrew {

enum class LibraryStatus { NoDownload, CannotCompare, Current, CatalogOlder, Update };

inline bool libraryHasDownload(const Package& pkg) {
    const bool manifest = !pkg.files.empty() || !pkg.manifest_url.empty();
    const bool download = pkg.download_url.rfind("https://", 0) == 0;
    return manifest && download;
}

// Date releases use dd/mm/yyyy, dd.mm.yyyy or yyyy-mm-dd. Normalize recognized
// full dates so they are not treated as dotted semantic versions.
inline std::string libraryReleaseDate(std::string v) {
    v = catalog::port_detail::trimSpace(v);
    if (v.size() != 10) return {};
    if (v[2] == '.' && v[5] == '.') { v[2] = '/'; v[5] = '/'; }
    const bool dmy = v[2] == '/' && v[5] == '/';
    const bool iso = v[4] == '-' && v[7] == '-';
    if (!dmy && !iso) return {};
    for (size_t i = 0; i < v.size(); ++i) {
        if ((dmy && (i == 2 || i == 5)) || (iso && (i == 4 || i == 7))) continue;
        if (v[i] < '0' || v[i] > '9') return {};
    }
    return normalizeDate(v);
}

inline LibraryStatus libraryStatus(const Package* package, const Installed& local) {
    if (!package) return LibraryStatus::NoDownload;
    if (!local.present || local.version.empty() || package->version.empty())
        return LibraryStatus::CannotCompare;
    const auto storeDate = libraryReleaseDate(package->version);
    const auto localDate = libraryReleaseDate(local.version);
    const int cmp = !storeDate.empty() && !localDate.empty()
        ? (storeDate == localDate ? 0 : 2)
        : catalog::comparePortVersions(package->version, local.version);
    if (cmp == 2) return LibraryStatus::CannotCompare;
    if (cmp < 0) return LibraryStatus::CatalogOlder;
    if (cmp == 0) return LibraryStatus::Current;
    // Manual app version is populated only from the indexed SD NRO path and
    // verified internal title. Updating still requires explicit user confirmation.
    return !local.catalog_target_conflict && libraryHasDownload(*package)
        ? LibraryStatus::Update : LibraryStatus::NoDownload;
}

inline bool libraryCanApplyStorePackage(const Package& pkg, const Installed& local) {
    if (!local.present || local.catalog_target_conflict || !libraryHasDownload(pkg) ||
        libraryStatus(&pkg, local) == LibraryStatus::CatalogOlder) {
        return false;
    }
    return local.untracked ? !local.detected_nro.empty() : !local.manifest.empty();
}

} // namespace homebrew
