#include "../source/download/game_stage_utils.h"
#include "../source/download/queue_policy.h"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

static std::string readFileText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

int main() {
    // 1. Queue policy truth table
    for (int mask = 0; mask < 16; ++mask) {
        const bool has_active = (mask & 1) != 0;
        const bool has_queued = (mask & 2) != 0;
        const bool has_paused = (mask & 4) != 0;
        const bool has_resume = (mask & 8) != 0;
        const bool expected = !has_active && (has_resume || (has_queued && !has_paused));
        assert(download::shouldStartNextDownload(
                   has_active, has_queued, has_paused, has_resume) == expected);
    }

    // 2. Resume offset & stage file cleanup
    constexpr uint64_t chunk = 2ULL * 1024 * 1024;
    assert(download::gameStageResumeOffset(0, 0) == 0);
    assert(download::gameStageResumeOffset(1, 0) == 0);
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

    // 3. Managed stage path validation (both PC and Switch sdmc:/ layouts)
    assert(download::isManagedStagePath(
        "sdmc:/switch/TorrentShopNX/data/game_installs/abc_0.nsp",
        "sdmc:/switch/TorrentShopNX/data"));
    assert(download::isManagedStagePath(
        "./data/game_installs/abc_0.nsp", "./data/"));
    assert(!download::isManagedStagePath("", "./data"));
    assert(!download::isManagedStagePath("./data/game_installs/abc_0.nsp", ""));
    assert(!download::isManagedStagePath(
        "sdmc:/switch/TorrentShopNX/data/game_installs/",
        "sdmc:/switch/TorrentShopNX/data"));
    assert(!download::isManagedStagePath(
        "sdmc:/switch/TorrentShopNX/data/game_installs/.",
        "sdmc:/switch/TorrentShopNX/data"));
    assert(!download::isManagedStagePath(
        "sdmc:/switch/TorrentShopNX/data/game_installs/..",
        "sdmc:/switch/TorrentShopNX/data"));
    assert(!download::isManagedStagePath(
        "sdmc:/switch/TorrentShopNX/data/game_installs/../other.nsp",
        "sdmc:/switch/TorrentShopNX/data"));
    assert(!download::isManagedStagePath(
        "sdmc:/switch/TorrentShopNX/data/game_installs/sub/abc_0.nsp",
        "sdmc:/switch/TorrentShopNX/data"));
    assert(!download::isManagedStagePath(
        "sdmc:/switch/TorrentShopNX/downloads/abc_0.nsp",
        "sdmc:/switch/TorrentShopNX/data"));

    // 4. Staging space checks (startGameStage)
    constexpr uint64_t GiB = 1024ULL * 1024 * 1024;
    constexpr uint64_t R = download::kGameStageReserveBytes;
    const int64_t pkg = static_cast<int64_t>(4ULL * GiB);

    assert(!download::hasEnoughStageSpace("sd", 0, 0, true, 20LL * GiB, true, 20LL * GiB));
    assert(!download::hasEnoughStageSpace("sd", pkg, 0, false, 20LL * GiB, true, 20LL * GiB));
    assert(!download::hasEnoughStageSpace("sd", pkg, 0, true, -1, true, 20LL * GiB));
    // "sd" needs remaining_stage + pkg + 64 MiB
    assert(download::hasEnoughStageSpace("sd", pkg, 0, true, 2 * pkg + static_cast<int64_t>(R), false, 0));
    assert(!download::hasEnoughStageSpace("sd", pkg, 0, true, 2 * pkg + static_cast<int64_t>(R) - 1, false, 0));
    // Partial resume lowers SD requirement
    assert(download::hasEnoughStageSpace("sd", pkg, pkg / 2, true, pkg + pkg / 2 + static_cast<int64_t>(R), false, 0));
    // "auto": SD fits stage+install -> ok without NAND
    assert(download::hasEnoughStageSpace("auto", pkg, 0, true, 2 * pkg + static_cast<int64_t>(R), false, 0));
    // "auto": SD fits only stage -> ok when NAND fits install, fail otherwise
    assert(download::hasEnoughStageSpace("auto", pkg, 0, true, pkg + static_cast<int64_t>(R), true, pkg));
    assert(!download::hasEnoughStageSpace("auto", pkg, 0, true, pkg + static_cast<int64_t>(R), true, pkg - 1));
    assert(!download::hasEnoughStageSpace("auto", pkg, 0, true, pkg + static_cast<int64_t>(R), false, pkg));
    // "auto": SD does not even fit stage -> fail even if NAND is huge
    assert(!download::hasEnoughStageSpace("auto", pkg, 0, true, pkg + static_cast<int64_t>(R) - 1, true, 10 * pkg));
    // "nand" / "usb": SD only needs remaining_stage + 64 MiB
    assert(download::hasEnoughStageSpace("nand", pkg, 0, true, pkg + static_cast<int64_t>(R), false, 0));
    assert(download::hasEnoughStageSpace("usb", pkg, 0, true, pkg + static_cast<int64_t>(R), false, 0));
    assert(!download::hasEnoughStageSpace("nand", pkg, 0, true, pkg + static_cast<int64_t>(R) - 1, false, 0));

    // 5. FileSelectView storage planning
    {
        // Stream mode (max_stage_pkg_bytes == 0): no staging overhead added
        auto p = download::planStageStorageForUi(
            "sd", 5ULL * GiB, 0,
            true, 6LL * GiB, 64LL * GiB,
            true, 10LL * GiB, 25LL * GiB,
            false, 0, 0);
        assert(p.drive_ok && p.drive_free == 6LL * GiB && p.bar_needed == 5ULL * GiB);
    }
    {
        // SD staging: bar_needed includes stage + reserve
        auto p = download::planStageStorageForUi(
            "sd", 5ULL * GiB, 3ULL * GiB,
            true, 10LL * GiB, 64LL * GiB,
            true, 10LL * GiB, 25LL * GiB,
            false, 0, 0);
        assert(p.drive_ok && p.drive_free == 10LL * GiB && p.bar_needed == 8ULL * GiB + R);
    }
    {
        // Auto: SD fits install alone (6 < 8+R), SD fits stage (6 >= 3+R), NAND fits install (7 >= 5) -> picks NAND
        auto p = download::planStageStorageForUi(
            "auto", 5ULL * GiB, 3ULL * GiB,
            true, 6LL * GiB, 64LL * GiB,
            true, 7LL * GiB, 25LL * GiB,
            false, 0, 0);
        assert(p.drive_ok && p.drive_free == 7LL * GiB && p.bar_needed == 5ULL * GiB);
    }
    {
        // Auto: NAND fits install, but SD lacks staging space -> surfaces SD deficit against stage_overhead
        auto p = download::planStageStorageForUi(
            "auto", 5ULL * GiB, 3ULL * GiB,
            true, 2LL * GiB, 64LL * GiB,
            true, 7LL * GiB, 25LL * GiB,
            false, 0, 0);
        assert(p.drive_ok && p.drive_free == 2LL * GiB && p.bar_needed == 3ULL * GiB + R);
    }
    {
        // Auto: neither SD+stage nor NAND fits -> shows SD total deficit
        auto p = download::planStageStorageForUi(
            "auto", 5ULL * GiB, 3ULL * GiB,
            true, 6LL * GiB, 64LL * GiB,
            true, 2LL * GiB, 25LL * GiB,
            false, 0, 0);
        assert(p.drive_ok && p.drive_free == 6LL * GiB && p.bar_needed == 8ULL * GiB + R);
    }
    {
        // NAND / USB selected and target fits, but SD lacks staging space -> surfaces SD deficit
        auto pNand = download::planStageStorageForUi(
            "nand", 5ULL * GiB, 3ULL * GiB,
            true, 1LL * GiB, 64LL * GiB,
            true, 10LL * GiB, 25LL * GiB,
            false, 0, 0);
        assert(pNand.drive_ok && pNand.drive_free == 1LL * GiB && pNand.bar_needed == 3ULL * GiB + R);

        auto pUsb = download::planStageStorageForUi(
            "usb", 5ULL * GiB, 3ULL * GiB,
            true, 1LL * GiB, 64LL * GiB,
            true, 10LL * GiB, 25LL * GiB,
            true, 20LL * GiB, 100LL * GiB);
        assert(pUsb.drive_ok && pUsb.drive_free == 1LL * GiB && pUsb.bar_needed == 3ULL * GiB + R);
    }

    // 6. Save throttling policy
    assert(download::shouldThrottleProgressSave(false, false, false, true, 100));
    assert(download::shouldThrottleProgressSave(true, false, false, true, 100));
    assert(!download::shouldThrottleProgressSave(false, true, false, false, 0));
    assert(!download::shouldThrottleProgressSave(false, true, true, true, 1));
    assert(!download::shouldThrottleProgressSave(true, true, false, true, 1));
    assert(download::shouldThrottleProgressSave(false, true, false, true, 14));
    assert(!download::shouldThrottleProgressSave(false, true, false, true, 15));

    // 7. Atomic snapshot write + fallback restore (ignoring stale .tmp)
    const auto state_path = (dir / "downloads.json").string();
    const auto legacy_path = (dir / "legacy.json").string();
    std::string err;
    assert(download::writeAtomicSnapshot(state_path, "{\"v\":1}", &err));
    assert(std::filesystem::exists(state_path));
    assert(!std::filesystem::exists(state_path + ".tmp"));
    assert(!std::filesystem::exists(state_path + ".bak"));
    assert(readFileText(state_path) == "{\"v\":1}");

    // Overwrite atomically
    assert(download::writeAtomicSnapshot(state_path, "{\"v\":2}", &err));
    assert(!std::filesystem::exists(state_path + ".tmp"));
    assert(!std::filesystem::exists(state_path + ".bak"));
    assert(readFileText(state_path) == "{\"v\":2}");

    // Stale .tmp must be deleted and NEVER shadow primary
    {
        std::ofstream tmp(state_path + ".tmp", std::ios::binary);
        tmp << "{\"v\":999}";
    }
    std::string loaded_content;
    bool ok = download::loadSnapshotWithFallback(state_path, legacy_path, [&](const std::string& cand) {
        std::ifstream in(cand, std::ios::binary);
        if (!in) return false;
        std::string s((std::istreambuf_iterator<char>(in)), {});
        if (s.empty() || s[0] != '{') return false;
        loaded_content = s;
        return true;
    });
    assert(ok);
    assert(!std::filesystem::exists(state_path + ".tmp"));
    assert(loaded_content == "{\"v\":2}");

    // Corrupt primary falls back to .bak
    {
        std::ofstream prim(state_path, std::ios::binary | std::ios::trunc);
        prim << "corrupted{";
    }
    {
        std::ofstream bak(state_path + ".bak", std::ios::binary | std::ios::trunc);
        bak << "{\"v\":1}";
    }
    loaded_content.clear();
    ok = download::loadSnapshotWithFallback(state_path, legacy_path, [&](const std::string& cand) {
        std::ifstream in(cand, std::ios::binary);
        if (!in) return false;
        std::string s((std::istreambuf_iterator<char>(in)), {});
        if (s != "{\"v\":1}") return false;
        loaded_content = s;
        return true;
    });
    assert(ok && loaded_content == "{\"v\":1}");

    // Missing primary and .bak falls back to legacy
    std::filesystem::remove(state_path);
    std::filesystem::remove(state_path + ".bak");
    {
        std::ofstream leg(legacy_path, std::ios::binary | std::ios::trunc);
        leg << "{\"v\":0}";
    }
    loaded_content.clear();
    ok = download::loadSnapshotWithFallback(state_path, legacy_path, [&](const std::string& cand) {
        std::ifstream in(cand, std::ios::binary);
        if (!in) return false;
        loaded_content = std::string(std::istreambuf_iterator<char>(in), {});
        return !loaded_content.empty();
    });
    assert(ok && loaded_content == "{\"v\":0}");

    std::filesystem::remove_all(dir);
}
