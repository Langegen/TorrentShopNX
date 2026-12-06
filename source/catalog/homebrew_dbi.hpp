#pragma once

#include "homebrew_fs.hpp"
#include "homebrew_package.hpp"
#include "local_port_identity.hpp"
#include "../utils/hash_utils.h"
#include <filesystem>

namespace homebrew {
inline constexpr const char* kDbi921Program =
    "https://github.com/rashevskyv/DBIPatcher/releases/download/921/DBI.nro";
inline constexpr const char* kDbi921ProgramSha =
    "1f8ccd8d9d8a944b3be3ef6d3c0ef9f4b433fb94d40747ce0b129be5ad310082";
inline constexpr const char* kDbi921Chinese =
    "https://github.com/rashevskyv/DBIPatcher/releases/download/921/translation_zhcn.bin";
inline constexpr const char* kDbi921ChineseSha =
    "c16c2096c0bc5561992387a9c40aa96d7a15a7adc4db2b90d95974905ac26c2b";
inline constexpr const char* kKnownDbi898 =
    "2e26845e1984080b516933e45f230c7193f2540d6a526841d2a2debfd829ecf7";
inline constexpr const char* kKnownDbi898Translation =
    "a3f2d6b75f64db1df4dc784e1f3545619abc852685dc4f18a246e1e7d53e67ae";
inline constexpr const char* kDbiPublicPath = "switch/dbipatcher/dbipatcher.nro";

inline bool isPublishedDbi921(const Package& p) {
    return fsx::lower(p.name) == "dbipatcher" && fsx::lower(p.repo) == "rashevskyv/dbipatcher" &&
        p.version == "921" && p.download_type == DownloadType::File &&
        fsx::lower(p.download_url) == fsx::lower(kDbi921Program) && p.sha256 == kDbi921ProgramSha &&
        p.files.size() == 1 && fsx::lower(p.files[0].path) == kDbiPublicPath &&
        p.files[0].op == ManifestOp::Update;
}
inline void normalizeObsoleteDbiTestEntry(Package& p) {
    if (p.version != "921" || !isDbiInPlacePackage(p) ||
        p.sha256 != "f76a177434f22356875707263b7b1dfed529f1d6780276651fb5c9ba6f02bd29" ||
        p.download_url.rfind("http://", 0) != 0) return;
    p.download_type = DownloadType::File;
    p.download_url = kDbi921Program; p.sha256 = kDbi921ProgramSha; p.md5.clear();
    p.files = {{ManifestOp::Update, kDbiPublicPath}};
    p.binary = kDbiPublicPath; p.zip_root.clear(); p.manifest_url.clear();
    p.download_bytes = p.extracted_bytes = 16637485;
}

inline catalog::PortLocalIdentity findUniqueDbi(const std::string& root, bool* uncertain = nullptr) {
    namespace fs = std::filesystem;
    catalog::PortLocalIdentity found;
    if (uncertain) *uncertain = false;
    auto reject = [&]() { if (uncertain) *uncertain = true; return catalog::PortLocalIdentity{}; };
    std::error_code ec;
    auto dir = fs::recursive_directory_iterator(root + "switch", fs::directory_options::skip_permission_denied, ec);
    size_t scanned = 0;
    for (; !ec && dir != fs::recursive_directory_iterator{}; dir.increment(ec)) {
        if (++scanned > 4096) return reject();
        if (dir.depth() >= 2) dir.disable_recursion_pending();
        const auto name = fsx::lower(dir->path().filename().string());
        if (name == "torrentshopnx" || name == "appstore" || name == ".overlays") {
            dir.disable_recursion_pending();
            continue;
        }
        if (name != "dbi.nro" && name != "dbipatcher.nro") continue;
        if (!fs::is_regular_file(dir->symlink_status(ec)) || ec) { ec.clear(); continue; }
        const auto path = dir->path().string();
        const auto rel = normalizeRelPath(path.substr(root.size()));
        if (rel.empty() || checkInstallPath(rel).verdict == PathVerdict::Forbidden) continue;
        std::ifstream in(path, std::ios::binary);
        const auto v = in ? catalog::localNroVersion(in, "DBI") : "";
        if (v.empty() || v.find_first_not_of("0123456789") != std::string::npos) continue;
        std::string hash;
        if (!util::hashFile(path, &hash, nullptr) ||
            !((v == "898" && hash == kKnownDbi898) || (v == "921" && hash == kDbi921ProgramSha))) return reject();
        if (found) return reject(); // Do not guess which of two copies should be updated.
        found = {rel, v};
    }
    if (ec && ec != std::errc::no_such_file_or_directory) return reject();
    return found;
}
}
