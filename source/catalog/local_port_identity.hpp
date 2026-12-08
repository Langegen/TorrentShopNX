#pragma once

#include <array>
#include <cstdint>
#include <fstream>
#include <string>
#include <string_view>

namespace catalog {

struct PortLocalIdentity {
    std::string path;
    std::string version;
    explicit operator bool() const { return !version.empty(); }
};

// Strictly read the NRO's own NACP (not a HOME shortcut version).
inline std::string localNroVersion(std::istream& in, std::string_view expectedName) {
    auto le = [](const unsigned char* p, unsigned n) {
        uint64_t value = 0;
        for (unsigned i = 0; i < n; ++i) value |= uint64_t(p[i]) << (i * 8);
        return value;
    };
    in.seekg(0, std::ios::end);
    const auto end = in.tellg();
    if (end < 64) return {};
    const uint64_t size = static_cast<uint64_t>(end);
    auto read = [&](uint64_t off, void* dst, size_t len) {
        if (off > size || uint64_t(len) > size - off) return false;
        in.seekg(static_cast<std::streamoff>(off));
        return bool(in.read(static_cast<char*>(dst), len));
    };
    std::array<unsigned char, 32> h{};
    if (!read(0, h.data(), h.size()) ||
        std::string_view(reinterpret_cast<const char*>(h.data() + 16), 4) != "NRO0") {
        return {};
    }
    const uint64_t base = le(h.data() + 24, 4);
    if (base < 32 || !read(base, h.data(), h.size()) ||
        std::string_view(reinterpret_cast<const char*>(h.data()), 4) != "ASET") {
        return {};
    }
    const uint64_t offset = le(h.data() + 24, 8);
    std::array<unsigned char, 8> rawSize{};
    if (!read(base + 32, rawSize.data(), rawSize.size()) || offset < 56 || offset > size - base) {
        return {};
    }
    const auto nacpSize = le(rawSize.data(), 8);
    if (nacpSize < 0x3070 || nacpSize > size - base - offset) return {};
    const uint64_t nacp = base + offset;
    std::array<char, 0x200> name{};
    if (!read(nacp, name.data(), name.size())) return {};
    const auto str = [](const auto& a) {
        const std::string_view sv(a.data(), a.size());
        return sv.substr(0, sv.find('\0'));
    };
    if (!expectedName.empty() && str(name) != expectedName) return {};
    std::array<char, 16> v{};
    if (!read(nacp + 0x3060, v.data(), v.size())) return {};
    const auto value = str(v);
    if (value.empty()) return {};
    for (unsigned char c : value) {
        if (c < 33 || c > 126) return {};
    }
    return std::string(value);
}

} // namespace catalog
