#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace download {

constexpr uint64_t kGameStageReserveBytes = 64ULL * 1024 * 1024;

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

inline bool isManagedStagePath(const std::string& path, const std::string& data_dir) {
    if (path.empty() || data_dir.empty()) return false;
    const auto expected_parent =
        (std::filesystem::path(data_dir) / "game_installs").lexically_normal();
    const auto norm = std::filesystem::path(path).lexically_normal();
    if (!norm.has_filename()) return false;
    const auto file = norm.filename();
    if (file == "." || file == "..") return false;
    return norm.parent_path() == expected_parent;
}

inline bool hasEnoughStageSpace(const std::string& install_location,
                                uint64_t file_size,
                                uint64_t partial_size,
                                bool sd_ok,
                                int64_t sd_free,
                                bool nand_ok,
                                int64_t nand_free) {
    if (!sd_ok || sd_free < 0 || file_size == 0) return false;
    const uint64_t remaining_stage = (file_size > partial_size) ? (file_size - partial_size) : 0;
    const uint64_t sd_stage_only = remaining_stage + kGameStageReserveBytes;
    const uint64_t sd_stage_and_install = sd_stage_only + file_size;
    const uint64_t sd_avail = static_cast<uint64_t>(sd_free);

    if (install_location == "sd") {
        return sd_avail >= sd_stage_and_install;
    }
    if (install_location == "auto") {
        if (sd_avail < sd_stage_only) return false;
        if (sd_avail >= sd_stage_and_install) return true;
        return nand_ok && nand_free >= 0 && static_cast<uint64_t>(nand_free) >= file_size;
    }
    return sd_avail >= sd_stage_only;
}

struct StageStoragePlan {
    bool drive_ok = false;
    int64_t drive_free = 0;
    int64_t drive_total = 0;
    uint64_t bar_needed = 0;
};

inline StageStoragePlan planStageStorageForUi(const std::string& loc,
                                              uint64_t needed_bytes,
                                              uint64_t max_stage_pkg_bytes,
                                              bool sd_ok,
                                              int64_t sd_free,
                                              int64_t sd_total,
                                              bool nand_ok,
                                              int64_t nand_free,
                                              int64_t nand_total,
                                              bool usb_ok,
                                              int64_t usb_free,
                                              int64_t usb_total) {
    const uint64_t stage_overhead = (max_stage_pkg_bytes > 0)
        ? (max_stage_pkg_bytes + kGameStageReserveBytes)
        : 0;
    StageStoragePlan plan;
    plan.bar_needed = needed_bytes;

    auto applyExternalTarget = [&](bool target_ok, int64_t target_free, int64_t target_total) {
        plan.drive_ok = target_ok;
        plan.drive_free = target_free;
        plan.drive_total = target_total;
        if (plan.drive_ok &&
            static_cast<uint64_t>(std::max<int64_t>(0, plan.drive_free)) >= needed_bytes &&
            stage_overhead > 0 && sd_ok &&
            static_cast<uint64_t>(std::max<int64_t>(0, sd_free)) < stage_overhead) {
            plan.drive_ok = sd_ok;
            plan.drive_free = sd_free;
            plan.drive_total = sd_total;
            plan.bar_needed = stage_overhead;
        }
    };

    if (loc == "usb") {
        applyExternalTarget(usb_ok, usb_free, usb_total);
    } else if (loc == "nand") {
        applyExternalTarget(nand_ok, nand_free, nand_total);
    } else if (loc == "sd") {
        plan.drive_ok = sd_ok;
        plan.drive_free = sd_free;
        plan.drive_total = sd_total;
        plan.bar_needed = needed_bytes + stage_overhead;
    } else {
        const bool sd_fits_with_stage = sd_ok &&
            static_cast<uint64_t>(std::max<int64_t>(0, sd_free)) >= (needed_bytes + stage_overhead);
        const bool sd_fits_stage_only = !stage_overhead || (sd_ok &&
            static_cast<uint64_t>(std::max<int64_t>(0, sd_free)) >= stage_overhead);
        const bool nand_fits = nand_ok &&
            static_cast<uint64_t>(std::max<int64_t>(0, nand_free)) >= needed_bytes;
        if (sd_fits_with_stage) {
            plan.drive_ok = true;
            plan.drive_free = sd_free;
            plan.drive_total = sd_total;
            plan.bar_needed = needed_bytes + stage_overhead;
        } else if (nand_fits && sd_fits_stage_only) {
            plan.drive_ok = true;
            plan.drive_free = nand_free;
            plan.drive_total = nand_total;
            plan.bar_needed = needed_bytes;
        } else if (nand_fits && !sd_fits_stage_only) {
            plan.drive_ok = sd_ok;
            plan.drive_free = sd_free;
            plan.drive_total = sd_total;
            plan.bar_needed = stage_overhead;
        } else {
            plan.drive_ok = sd_ok;
            plan.drive_free = sd_free;
            plan.drive_total = sd_total;
            plan.bar_needed = needed_bytes + stage_overhead;
        }
    }
    return plan;
}

inline bool shouldThrottleProgressSave(bool force,
                                       bool snapshot_changed,
                                       bool structural_changed,
                                       bool has_prev_save,
                                       int64_t elapsed_seconds,
                                       int64_t throttle_seconds = 15) {
    if (!snapshot_changed) return true;
    if (force || structural_changed || !has_prev_save) return false;
    return elapsed_seconds < throttle_seconds;
}

inline bool writeAtomicSnapshot(const std::string& path,
                                const std::string& snapshot,
                                std::string* error_out = nullptr) {
    const std::string temp_path = path + ".tmp";
    const std::string backup_path = path + ".bak";
    auto cleanupTemp = [&]() {
        std::error_code cleanup_ec;
        std::filesystem::remove(temp_path, cleanup_ec);
    };

    {
        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (error_out) *error_out = "cannot write download-state temporary file";
            return false;
        }
        out.write(snapshot.data(), static_cast<std::streamsize>(snapshot.size()));
        out.flush();
        if (!out) {
            if (error_out) *error_out = "failed to flush download-state temporary file";
            out.close();
            cleanupTemp();
            return false;
        }
    }

    std::error_code ec;
    if (std::filesystem::exists(path, ec) && !ec) {
        std::filesystem::remove(backup_path, ec);
        ec.clear();
        std::filesystem::rename(path, backup_path, ec);
        if (ec) {
            if (error_out) *error_out = "cannot rotate prior download-state file: " + ec.message();
            cleanupTemp();
            return false;
        }
    }

    ec.clear();
    std::filesystem::rename(temp_path, path, ec);
    if (ec) {
        std::error_code restore_ec;
        if (std::filesystem::exists(backup_path, restore_ec) && !restore_ec) {
            std::filesystem::rename(backup_path, path, restore_ec);
        }
        cleanupTemp();
        if (error_out) *error_out = "cannot commit download-state file: " + ec.message();
        return false;
    }

    std::filesystem::remove(backup_path, ec);
    return true;
}

template <typename LoaderFn>
inline bool loadSnapshotWithFallback(const std::string& primary_path,
                                     const std::string& legacy_path,
                                     LoaderFn&& try_load) {
    {
        std::error_code tmp_ec;
        std::filesystem::remove(primary_path + ".tmp", tmp_ec);
    }
    const std::string backup_path = primary_path + ".bak";
    if (try_load(primary_path)) return true;
    if (try_load(backup_path)) return true;
    if (!legacy_path.empty() && legacy_path != primary_path && legacy_path != backup_path) {
        if (try_load(legacy_path)) return true;
    }
    return false;
}

} // namespace download
