#include "utils/storage_utils.h"
#include "utils/mod_utils.h"
#include "installer/installed_ports.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static int g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

static void writeBytes(const fs::path& p, size_t n) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    std::string data(n, 'x');
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

int main() {
    const fs::path tmpRoot = fs::temp_directory_path() / "tsnx_test_library_perf";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);
    fs::create_directories(tmpRoot, ec);

    // 1. util::dirSizeRecursive with and without cancellation
    {
        const fs::path sizeDir = tmpRoot / "dir_size";
        uint64_t expected = 0;
        for (int i = 0; i < 40; ++i) {
            size_t len = static_cast<size_t>(100 + i * 7);
            writeBytes(sizeDir / ("sub" + std::to_string(i % 4)) / ("f" + std::to_string(i) + ".bin"), len);
            expected += len;
        }

        uint64_t got = util::dirSizeRecursive(sizeDir.string());
        check(got == expected, "dirSizeRecursive returns exact total size");

        uint64_t cancelledImmediate = util::dirSizeRecursive(sizeDir.string(), []() { return true; });
        check(cancelledImmediate == 0, "dirSizeRecursive returns 0 when cancelled immediately");

        int checks = 0;
        uint64_t cancelledMidWalk = util::dirSizeRecursive(sizeDir.string(), [&checks]() {
            return ++checks >= 2;
        });
        check(cancelledMidWalk == 0, "dirSizeRecursive returns 0 when cancelled mid-walk");
    }

    // 2. InstalledPorts::sizeOnDisk with and without cancellation
    {
        const fs::path portDir = tmpRoot / "port";
        installer::InstalledPort port;
        port.key = "test_port";
        uint64_t expected = 0;
        for (int i = 0; i < 8; ++i) {
            fs::path p = portDir / ("asset_" + std::to_string(i) + ".dat");
            size_t len = static_cast<size_t>(256 + i * 13);
            writeBytes(p, len);
            port.files.push_back(p.string());
            expected += len;
        }
        port.files.push_back((portDir / "missing_1.dat").string());
        port.files.push_back((portDir / "missing_2.dat").string());

        size_t existing = 0;
        uint64_t total = installer::InstalledPorts::sizeOnDisk(port, &existing);
        check(total == expected && existing == 8, "InstalledPorts::sizeOnDisk counts existing files and sizes");

        int calls = 0;
        size_t existingCancelled = 0;
        uint64_t totalCancelled = installer::InstalledPorts::sizeOnDisk(
            port, &existingCancelled, [&calls]() { return ++calls > 3; });
        check(existingCancelled == 3 && totalCancelled < expected,
              "InstalledPorts::sizeOnDisk aborts early when shouldCancel triggers");
    }

    // 3. util::scanModRoots + util::detectGameMods
    {
        const fs::path root1 = tmpRoot / "mods_hi";
        const fs::path root2 = tmpRoot / "mods_lo";

        fs::create_directories(root1 / "0100111122220000" / "romfs");
        fs::create_directories(root2 / "0100111122220000" / "exefs");
        fs::create_directories(root1 / "0100333344440000" / "romfs");
        fs::create_directories(root1 / "0100333344440000" / "exefs");
        fs::create_directories(root1 / "0100555566660000" / "exefs");
        fs::create_directories(root2 / "0100777788880000" / "cheats");
        writeBytes(root1 / "01009999AAAA0000" / "dummy.txt", 4);
        fs::create_directories(root1 / "0100BBBBCCCC0000");
        fs::create_directories(root1 / "not_a_tid_folder" / "romfs");

        util::ModFolderIndex idx = util::scanModRoots({root1.string(), root2.string()});
        check(idx.dirsByTid.count(0x0100111122220000ULL) == 1, "scanModRoots indexes 16-hex folders");

        auto m1 = util::detectGameMods(0x0100111122220000ULL, idx);
        check(m1.hasMods && m1.summary == "RomFS" && m1.modPath.find("mods_hi") != std::string::npos,
              "detectGameMods prefers higher-priority mod root");

        auto m2 = util::detectGameMods(0x0100333344440000ULL, idx);
        check(m2.hasMods && m2.summary == "RomFS + ExeFS", "detectGameMods detects RomFS + ExeFS");

        auto m3 = util::detectGameMods(0x0100555566660000ULL, idx);
        check(m3.hasMods && m3.summary == "ExeFS", "detectGameMods detects ExeFS");

        auto m4 = util::detectGameMods(0x0100777788880000ULL, idx);
        check(m4.hasMods && m4.summary == "Cheats", "detectGameMods detects Cheats");

        auto m5 = util::detectGameMods(0x01009999AAAA0000ULL, idx);
        check(m5.hasMods && m5.summary == "LayeredFS", "detectGameMods detects generic LayeredFS");

        auto mEmpty = util::detectGameMods(0x0100BBBBCCCC0000ULL, idx);
        check(!mEmpty.hasMods, "detectGameMods ignores empty tid directory");

        auto mAbsent = util::detectGameMods(0x0100DDDDEEEE0000ULL, idx);
        check(!mAbsent.hasMods, "detectGameMods reports no mods for absent tid");
    }

    // 4. removeFilesAndEmptyDirs progress & cancellation
    {
        const fs::path delRoot = tmpRoot / "del_progress";
        std::vector<std::string> paths;
        for (int i = 0; i < 6; ++i) {
            fs::path p = delRoot / ("sub" + std::to_string(i % 2)) / "inner" / ("file_" + std::to_string(i) + ".bin");
            writeBytes(p, 16);
            paths.push_back(p.generic_string());
        }

        bool sawFiles = false;
        bool sawDirs = false;
        bool sawItemLabel = false;
        size_t maxFilesDone = 0;
        size_t filesTotal = 0;
        size_t maxDirsDone = 0;
        size_t dirsTotal = 0;
        bool cancelledOut = false;

        size_t removed = installer::removeFilesAndEmptyDirs(
            paths,
            [&](installer::UninstallStage stage, size_t done, size_t total, const std::string& item) {
                if (!item.empty()) sawItemLabel = true;
                if (stage == installer::UninstallStage::DeletingFiles) {
                    sawFiles = true;
                    filesTotal = total;
                    if (done > maxFilesDone) maxFilesDone = done;
                } else if (stage == installer::UninstallStage::CleaningDirs) {
                    sawDirs = true;
                    dirsTotal = total;
                    if (done > maxDirsDone) maxDirsDone = done;
                }
            },
            nullptr, &cancelledOut);
        check(!cancelledOut && removed == 6, "removeFilesAndEmptyDirs deletes all files without cancel");
        check(sawFiles && filesTotal == 6 && maxFilesDone == 6,
              "removeFilesAndEmptyDirs reports file deletion progress to completion");
        check(sawDirs && dirsTotal > 0 && maxDirsDone == dirsTotal,
              "removeFilesAndEmptyDirs reports empty-dir cleanup progress to completion");
        check(sawItemLabel && !fs::exists(delRoot / "sub0") && !fs::exists(delRoot / "sub1"),
              "removeFilesAndEmptyDirs removes empty subdirs and provides item labels");

        // Cancel immediately after first check
        std::vector<std::string> cancelPaths;
        for (int i = 0; i < 40; ++i) {
            fs::path p = tmpRoot / "del_cancel" / ("f_" + std::to_string(i) + ".bin");
            writeBytes(p, 8);
            cancelPaths.push_back(p.generic_string());
        }
        int cancelChecks = 0;
        bool wasCancelled = false;
        size_t partialRemoved = installer::removeFilesAndEmptyDirs(
            cancelPaths, nullptr, [&cancelChecks]() { return ++cancelChecks >= 2; }, &wasCancelled);
        check(wasCancelled && partialRemoved < 40,
              "removeFilesAndEmptyDirs stops early and sets out_cancelled when cancelled");
    }

    // 5. InstalledPorts::uninstall progress stages, shared file protection, and cancel preservation
    {
        const fs::path isoCwd = tmpRoot / "iso_cwd";
        fs::create_directories(isoCwd, ec);
        const fs::path prevCwd = fs::current_path(ec);
        fs::current_path(isoCwd, ec);

        const fs::path portBase = isoCwd / "ports_root";
        const fs::path sharedFile = portBase / "shared.cfg";
        writeBytes(sharedFile, 32);

        installer::InstalledPort portA;
        portA.key = "port_alpha";
        portA.topic_id = "1001";
        portA.title = "Port Alpha";
        portA.files.push_back(sharedFile.generic_string());
        for (int i = 0; i < 5; ++i) {
            fs::path p = portBase / "alpha" / ("data_" + std::to_string(i) + ".pak");
            writeBytes(p, 64);
            portA.files.push_back(p.generic_string());
        }

        installer::InstalledPort portB;
        portB.key = "port_beta";
        portB.topic_id = "1002";
        portB.title = "Port Beta";
        portB.files.push_back(sharedFile.generic_string());
        for (int i = 0; i < 36; ++i) {
            fs::path p = portBase / "beta" / ("res_" + std::to_string(i) + ".dat");
            writeBytes(p, 16);
            portB.files.push_back(p.generic_string());
        }

        auto& ip = installer::InstalledPorts::instance();
        ip.saveReplacing(portA);
        ip.saveReplacing(portB);

        bool sawPreparing = false;
        bool sawFiles = false;
        bool sawDirs = false;
        bool monotonicPct = true;
        float lastPct = -1.0f;
        size_t removedA = 0;
        std::string errA;

        bool okA = ip.uninstall(
            portA.key, removedA, errA,
            [&](const installer::UninstallProgress& p) {
                if (p.stage == installer::UninstallStage::Preparing) sawPreparing = true;
                if (p.stage == installer::UninstallStage::DeletingFiles) sawFiles = true;
                if (p.stage == installer::UninstallStage::CleaningDirs) sawDirs = true;
                if (p.percent + 1e-4f < lastPct) monotonicPct = false;
                lastPct = p.percent;
            });
        check(okA && removedA == 5 && errA.empty(),
              "InstalledPorts::uninstall deletes unique files while preserving shared files");
        check(fs::exists(sharedFile) && !fs::exists(portBase / "alpha"),
              "InstalledPorts::uninstall keeps shared file and cleans empty port folders");
        check(sawPreparing && sawFiles && sawDirs && monotonicPct && lastPct >= 99.9f,
              "InstalledPorts::uninstall reports ordered stages with monotonic percent to 100");

        // Cancel portB mid-uninstall: manifest must stay intact until completed cleanly
        int bChecks = 0;
        size_t removedBCancelled = 0;
        std::string errB;
        bool okBCancelled = ip.uninstall(
            portB.key, removedBCancelled, errB, nullptr, [&bChecks]() { return ++bChecks >= 2; });
        installer::InstalledPort loadedB;
        check(!okBCancelled && ip.load(portB.key, loadedB),
              "InstalledPorts::uninstall keeps manifest when cancelled mid-walk");

        size_t removedBFinal = 0;
        std::string errBFinal;
        bool okBFinal = ip.uninstall(portB.key, removedBFinal, errBFinal);
        check(okBFinal && !fs::exists(sharedFile) && !ip.load(portB.key, loadedB),
              "InstalledPorts::uninstall removes remaining shared file and manifest on retry");

        fs::current_path(prevCwd, ec);
    }

    fs::remove_all(tmpRoot, ec);
    return g_fail;
}
