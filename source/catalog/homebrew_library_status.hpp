#pragma once

#include "homebrew_package.hpp"
#include "port_version.hpp"

namespace homebrew {

enum class LibraryStatus { NoDownload, CannotCompare, Current, CatalogOlder, Update };

inline bool libraryHasDownload(const Package& pkg) {
    if (hasVerifiedArchiveVersionMismatch(pkg)) return false;
    const auto* package = &pkg;
    const bool manifest = !package->files.empty() || !package->manifest_url.empty();
    // The existing LAN verification feed serves this one pinned official pair.
    // No generic HTTP exception and no LAN host baked into the program.
    const bool pinnedDbi = isDbiInPlacePackage(*package) &&
        package->sha256 == "f76a177434f22356875707263b7b1dfed529f1d6780276651fb5c9ba6f02bd29" &&
        package->download_url.rfind("http://", 0) == 0;
    const bool download = package->download_url.rfind("https://", 0) == 0 || pinnedDbi;
    return manifest && download;
}

// Date releases use either dd/mm/yyyy or dd.mm.yyyy. Normalize only recognized
// full dates; don't treat them as dotted numeric semantic versions.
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
    // A manual app version is populated only from the exact indexed SD path
    // and a verified internal title. Update still requires explicit confirmation.
    return !local.catalog_target_conflict && libraryHasDownload(*package)
        ? LibraryStatus::Update : LibraryStatus::NoDownload;
}

inline bool libraryCanApplyStorePackage(const Package& pkg, const Installed& local) {
    if (!local.present || local.catalog_target_conflict || !libraryHasDownload(pkg) ||
        libraryStatus(&pkg, local) == LibraryStatus::CatalogOlder) return false;
    return local.untracked ? !local.detected_nro.empty() : !local.manifest.empty();
}


}  // namespace homebrew
