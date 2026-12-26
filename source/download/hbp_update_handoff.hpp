#pragma once

#include "../utils/hash_utils.h"
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace download::hbp {
inline constexpr const char* inbox = "sdmc:/switch/hbp-update-inbox";
inline constexpr const char* receiver = "sdmc:/switch/hacbrewpacklz.nro";

inline bool lowerHex(std::string_view s, size_t size) {
    if (s.size() != size) return false;
    for (char c : s)
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return false;
    return true;
}

inline bool requestWaiting(const std::string& token) {
    if (!lowerHex(token, 32)) return false;
    std::error_code ec;
    const auto dir = std::filesystem::path(inbox) / token;
    if (std::filesystem::exists(dir / "request.done.txt", ec) || ec) return false;
    const auto path = dir / "request.txt";
    return std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) && !ec &&
           std::filesystem::file_size(path, ec) > 0 && !ec;
}

// This is a compatibility probe, not an authenticity or trust check.
inline bool receiverSupportsHandoff(const std::filesystem::path& file) {
    std::error_code ec;
    constexpr uintmax_t limit = 16 * 1024 * 1024;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec || size > limit) return false;
    std::ifstream in(file, std::ios::binary);
    std::string window;
    std::vector<char> buffer(8192);
    constexpr std::string_view arg = "--hbp-update";
    constexpr std::string_view protocol = "HBP-UPDATE-1";
    bool hasArg = false, hasProtocol = false;
    uintmax_t remaining = size;
    while (in && remaining) {
        const auto want = static_cast<std::streamsize>(remaining > buffer.size() ? buffer.size() : remaining);
        in.read(buffer.data(), want);
        const auto got = static_cast<size_t>(in.gcount());
        if (!got) break;
        remaining -= got;
        window.append(buffer.data(), got);
        hasArg = hasArg || window.find(arg) != std::string::npos;
        hasProtocol = hasProtocol || window.find(protocol) != std::string::npos;
        if (hasArg && hasProtocol) return true;
        constexpr size_t overlap = 16;
        if (window.size() > overlap) window.erase(0, window.size() - overlap);
    }
    return false;
}

inline std::string asciiLower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return out;
}

inline bool canonicalAppId(std::string_view s) {
    return lowerHex(s, 16) && s.substr(0, 2) == "01" && s.substr(13) == "000"
        && (s[12] == '0' || s[12] == '2' || s[12] == '4' || s[12] == '6'
            || s[12] == '8' || s[12] == 'a' || s[12] == 'c' || s[12] == 'e');
}

// Zero or multiple candidates require a user selection; never guess between releases.
template<class Eligible>
inline size_t uniqueSelection(size_t count, Eligible eligible) {
    size_t found = count;
    for (size_t i = 0; i < count; ++i) {
        if (!eligible(i)) continue;
        if (found != count) return count;
        found = i;
    }
    return found;
}

struct Candidate {
    std::string app_id;
    uint32_t version = 0;
    uint64_t size = 0;
    std::string payload;
    bool operator==(const Candidate& rhs) const {
        return app_id == rhs.app_id && version == rhs.version &&
            size == rhs.size && payload == rhs.payload;
    }
};

inline std::optional<Candidate> candidate(std::string_view catalogId,
                                         std::string_view path, uint64_t size) {
    const auto app = asciiLower(catalogId);
    if (!size || !canonicalAppId(app)) return {};
    const auto file = path.substr(path.find_last_of("/\\") == std::string_view::npos
        ? 0 : path.find_last_of("/\\") + 1);
    if (file.size() <= 4) return {};
    const auto ext = asciiLower(file.substr(file.size() - 4));
    if (ext != ".nsp" && ext != ".nsz") return {};
    const std::string patch = app.substr(0, 13) + "800";
    bool sawPatch = false;
    uint32_t version = 0;
    for (size_t open = file.find('['); open != std::string_view::npos;) {
        const size_t close = file.find(']', open + 1);
        if (close == std::string_view::npos) return {};
        const auto tag = file.substr(open + 1, close - open - 1);
        if (tag.find('[') != std::string_view::npos) return {};
        const auto lower = asciiLower(tag);
        if (lowerHex(lower, 16)) {
            if (sawPatch || lower != patch) return {};
            sawPatch = true;
        } else if (tag.size() > 1 && (tag[0] == 'v' || tag[0] == 'V') &&
                   tag[1] >= '0' && tag[1] <= '9') {
            if (version) return {};
            const auto result = std::from_chars(tag.data() + 1, tag.data() + tag.size(), version);
            if (result.ec != std::errc{} || result.ptr != tag.data() + tag.size() || !version)
                return {};
        }
        open = file.find('[', close + 1);
    }
    if (!sawPatch || !version) return {};
    return Candidate{app, version, size, "update" + ext};
}

inline std::string matchedCatalogueApp(const std::vector<std::string>& apps, std::string_view context,
                                       std::string_view filename, uint64_t size) {
    for (const auto& app : apps) {
        if ((!context.empty() && app != context) || !candidate(app, filename, size)) continue;
        return app;
    }
    return {};
}

inline std::string manifest(const Candidate& patch, std::string_view sha) {
    if (!canonicalAppId(patch.app_id) || !patch.version || !patch.size ||
        (patch.payload != "update.nsp" && patch.payload != "update.nsz") || !lowerHex(sha, 64))
        return {};
    return "HBP-UPDATE-1\n" + patch.app_id + "\n" + std::to_string(patch.version) +
        "\n" + std::to_string(patch.size) + "\n" + patch.payload + "\n" + std::string(sha) + "\n";
}

// Called only by the owner of a freshly reserved job directory. The receiver
// does not see a request until the closed payload and manifest are both ready.
template<class Cancel>
inline bool publish(const std::filesystem::path& job, const Candidate& patch, Cancel cancelled) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (manifest(patch, std::string(64, '0')).empty() ||
        !lowerHex(job.filename().string(), 32)) return false;
    const auto file = job / patch.payload;
    if (!fs::is_regular_file(fs::symlink_status(file, ec)) || ec ||
        fs::file_size(file, ec) != patch.size || ec) return false;
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    util::Sha256 digest;
    uint64_t read = 0;
    std::vector<char> buffer(64 * 1024); // Switch workers have a small stack.
    while (!cancelled() && in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = in.gcount();
        digest.update(buffer.data(), static_cast<size_t>(count));
        read += static_cast<uint64_t>(count);
        if (read > patch.size) return false;
    }
    if (cancelled() || in.bad() || !in.eof() || read != patch.size) return false;
    in.close();
    const auto ready = job / "request.txt";
    const auto temp = job / "request.txt.part";
    if (fs::exists(ready, ec) || ec) return false;
    const auto body = manifest(patch, digest.hexDigest());
    if (body.empty()) return false;
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(body.data(), static_cast<std::streamsize>(body.size()));
    out.close();
    if (!out || cancelled()) return false;
    fs::rename(temp, ready, ec);
    return !ec;
}
} // namespace download::hbp
