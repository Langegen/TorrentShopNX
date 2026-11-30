#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace download {

inline uint64_t gameStageResumeOffset(uint64_t partial_size, uint64_t expected_size) {
    constexpr uint64_t kChunk = 2ULL * 1024 * 1024;
    if (partial_size > expected_size) return 0;
    return (partial_size / kChunk) * kChunk;
}

inline void removeGameStageFiles(const std::string& final_path) {
    if (final_path.empty()) return;
    std::error_code ec;
    std::filesystem::remove(final_path, ec);
    ec.clear();
    std::filesystem::remove(final_path + ".part", ec);
}

} // namespace download
