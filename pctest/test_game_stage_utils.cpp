#include "../source/download/game_stage_utils.h"
#include "../source/download/queue_policy.h"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

int main() {
    assert(download::shouldStartNextDownload(false, true, false, false));
    assert(!download::shouldStartNextDownload(false, true, true, false));
    assert(download::shouldStartNextDownload(false, false, true, true));
    assert(!download::shouldStartNextDownload(true, true, false, false));

    constexpr uint64_t chunk = 2ULL * 1024 * 1024;
    assert(download::gameStageResumeOffset(0, 8 * chunk) == 0);
    assert(download::gameStageResumeOffset(chunk - 1, 8 * chunk) == 0);
    assert(download::gameStageResumeOffset(chunk, 8 * chunk) == chunk);
    assert(download::gameStageResumeOffset(chunk + 17, 8 * chunk) == chunk);
    assert(download::gameStageResumeOffset(3 * chunk, 3 * chunk) == 3 * chunk);
    assert(download::gameStageResumeOffset(3 * chunk + 1, 3 * chunk) == 0);

    const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = std::filesystem::temp_directory_path() /
                     ("torrentshopnx-stage-test-" + std::to_string(suffix));
    std::filesystem::create_directories(dir);
    const auto final_path = (dir / "package.nsp").string();
    const auto partial_path = final_path + ".part";
    std::ofstream(partial_path, std::ios::binary).close();
    std::filesystem::resize_file(std::filesystem::path(partial_path), chunk + 123);
    assert(std::filesystem::exists(partial_path));
    assert(std::filesystem::file_size(partial_path) == chunk + 123);
    assert(download::gameStageResumeOffset(
               std::filesystem::file_size(partial_path), 8 * chunk) == chunk);
    assert(std::filesystem::exists(partial_path));

    {
        std::ofstream final_file(final_path, std::ios::binary);
        final_file << "complete";
    }

    download::removeGameStageFiles(final_path);
    assert(!std::filesystem::exists(final_path));
    assert(!std::filesystem::exists(final_path + ".part"));

    {
        std::ofstream part_file(final_path + ".part", std::ios::binary);
        part_file << "partial";
    }
    download::removeGameStageFiles(final_path);
    assert(!std::filesystem::exists(final_path + ".part"));
    download::removeGameStageFiles(final_path);
    download::removeGameStageFiles("");
    std::filesystem::remove_all(dir);
}
