#pragma once

// Ports are installed from a whole release, not Nintendo update packages.
// Compare only the same catalog topic and keep release changes distinct from
// a proven newer version. A forwarder's NACP version is never used here.
// Header-only and independent of Game/Borealis for the PC regression tests.

#include "game_version.hpp"

#include <cctype>
#include <cstdint>
#include <string>

namespace catalog {

enum class PortUpdateStatus {
    CatalogUnavailable,
    NotInCatalog,
    VersionUnavailable,
    UpToDate,
    UpdateAvailable,
    ReleaseChanged,
    Older,
    NoDownload
};

namespace port_detail {

inline std::string lowerAscii(std::string value) {
    for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

inline std::string trimSpace(const std::string& value) {
    const size_t begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) return {};
    const size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

inline int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

inline bool percentDecode(const std::string& value, std::string& out) {
    out.clear();
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] != '%') {
            out.push_back(value[i]);
            continue;
        }
        if (i + 2 >= value.size()) return false;
        const int hi = hexDigit(value[i + 1]);
        const int lo = hexDigit(value[i + 2]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
    }
    return true;
}

inline std::string canonicalBtih(const std::string& value) {
    if (value.size() == 40) {
        for (char c : value) if (hexDigit(c) < 0) return {};
        return lowerAscii(value);
    }
    if (value.size() != 32) return {};

    // A v1 infohash may also be encoded as 32 base32 characters (160 bits).
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(40);
    uint32_t buffer = 0;
    unsigned bits = 0;
    for (unsigned char c : value) {
        c = static_cast<unsigned char>(std::toupper(c));
        const int digit = c >= 'A' && c <= 'Z' ? c - 'A' :
                          (c >= '2' && c <= '7' ? c - '2' + 26 : -1);
        if (digit < 0) return {};
        buffer = (buffer << 5) | static_cast<uint32_t>(digit);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            const unsigned byte = (buffer >> bits) & 0xff;
            out.push_back(hex[byte >> 4]);
            out.push_back(hex[byte & 0xf]);
        }
    }
    return out;
}

} // namespace port_detail

// Canonical identity of a torrent, ignoring trackers, display name, ordering
// and URI escaping. Invalid/ambiguous BTIH values do not establish identity.
inline std::string portReleaseHash(const std::string& magnetOrHash) {
    const std::string value = port_detail::trimSpace(magnetOrHash);
    if (auto hash = port_detail::canonicalBtih(value); !hash.empty()) return hash;
    const std::string lower = port_detail::lowerAscii(value);
    if (lower.rfind("urn:btih:", 0) == 0)
        return port_detail::canonicalBtih(value.substr(9));
    if (lower.rfind("magnet:?", 0) != 0) return {};

    std::string hash;
    const size_t fragment = value.find('#', 8);
    const size_t limit = fragment == std::string::npos ? value.size() : fragment;
    for (size_t begin = 8; begin < limit;) {
        size_t end = value.find('&', begin);
        if (end == std::string::npos || end > limit) end = limit;
        const size_t equal = value.find('=', begin);
        if (equal != std::string::npos && equal < end) {
            std::string key;
            std::string parameter;
            if (port_detail::percentDecode(value.substr(begin, equal - begin), key) &&
                port_detail::lowerAscii(key) == "xt") {
                if (!port_detail::percentDecode(value.substr(equal + 1, end - equal - 1), parameter))
                    return {};
                if (port_detail::lowerAscii(parameter).rfind("urn:btih:", 0) == 0) {
                    const std::string candidate = port_detail::canonicalBtih(parameter.substr(9));
                    if (candidate.empty() || (!hash.empty() && hash != candidate)) return {};
                    hash = candidate;
                }
            }
        }
        begin = end + 1;
    }
    return hash;
}

// Some remote backends expose an opaque torrent ID instead of an infohash.
// After successfully resolving the queued magnet, its validated BTIH is the
// fallback. A real backend hash always wins, even if it differs from the one
// captured at enqueueing; callers must not attach that stale version to it.
inline std::string installedPortReleaseHash(const std::string& actualHashOrId,
                                            const std::string& queuedMagnet) {
    const std::string actual = portReleaseHash(actualHashOrId);
    return actual.empty() ? portReleaseHash(queuedMagnet) : actual;
}

// Catalog ports also contain dates, prereleases, commit hashes and multiple
// engines' versions. Only a complete dotted numeric version can establish
// ordering; comparing just its numeric prefix would produce false updates.
inline bool isComparablePortVersion(const std::string& raw) {
    const std::string value = trimVersion(raw);
    if (!isPlausibleVersion(value)) return false;
    bool needDigit = true;
    for (unsigned char c : value) {
        if (std::isdigit(c)) needDigit = false;
        else if (c == '.' && !needDigit) needDigit = true;
        else return false;
    }
    return !needDigit;
}

// -1 / 0 / 1, or 2 when either value cannot safely be ordered.
inline int comparePortVersions(const std::string& a, const std::string& b) {
    if (!isComparablePortVersion(a) || !isComparablePortVersion(b)) return 2;
    return compareVersions(a, b);
}

inline PortUpdateStatus comparePortRelease(const std::string& installedTopic,
                                          const std::string& installedVersion,
                                          const std::string& installedHash,
                                          const std::string& catalogTopic,
                                          const std::string& catalogVersion,
                                          const std::string& catalogMagnet,
                                          bool catalogAvailable = true) {
    if (!catalogAvailable) return PortUpdateStatus::CatalogUnavailable;
    if (installedTopic.empty() || catalogTopic.empty() || installedTopic != catalogTopic)
        return PortUpdateStatus::NotInCatalog;

    const std::string currentHash = portReleaseHash(installedHash);
    const std::string latestHash = portReleaseHash(catalogMagnet);
    const bool hashesKnown = !currentHash.empty() && !latestHash.empty();
    if (hashesKnown && currentHash == latestHash) return PortUpdateStatus::UpToDate;

    const int cmp = comparePortVersions(catalogVersion, installedVersion);
    if (cmp == 1) return PortUpdateStatus::UpdateAvailable;
    if (cmp == -1) return PortUpdateStatus::Older;
    if (hashesKnown) return PortUpdateStatus::ReleaseChanged;
    if (cmp == 0) return PortUpdateStatus::UpToDate;
    return PortUpdateStatus::VersionUnavailable;
}

template <class InstalledT, class GameT>
PortUpdateStatus comparePortRelease(const InstalledT& installed, const GameT& release,
                                   bool catalogAvailable = true) {
    return comparePortRelease(installed.topic_id, installed.version, installed.release_hash,
                              release.topic_id, release.version, release.magnet, catalogAvailable);
}

// Keep "known newer version" from "can request the update": version
// metadata alone cannot start the installer when its torrent is absent.
template <class InstalledT, class GameT>
PortUpdateStatus compareInstallablePortRelease(const InstalledT& installed, const GameT& release,
                                              bool catalogAvailable = true) {
    const auto status = comparePortRelease(installed, release, catalogAvailable);
    if ((status == PortUpdateStatus::UpdateAvailable || status == PortUpdateStatus::ReleaseChanged) &&
        portReleaseHash(release.magnet).empty()) return PortUpdateStatus::NoDownload;
    return status;
}

} // namespace catalog
