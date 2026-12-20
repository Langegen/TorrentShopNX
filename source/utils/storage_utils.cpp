#include "storage_utils.h"
#include "log.h"

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>
#include <sys/stat.h>

#ifdef __SWITCH__
#include <switch.h>
extern std::recursive_mutex g_switch_service_mutex;
#endif

namespace util {

#ifdef __SWITCH__
// Sums file sizes with the native FS API: fsDirRead returns up to kBatch
// entries per IPC and every entry already carries its size. The portable
// version below does one stat IPC per file; on a cache with thousands of
// covers that floods the fs service, which runs on the system core next to
// the compositor, and the UI thread then waits in eglSwapBuffers.
// Returns false when the path can't be handled natively (caller falls back).
static bool dirSizeNative(const std::string& path, uint64_t& out_total,
                          const std::function<bool()>& shouldCancel) {
    if (shouldCancel && shouldCancel()) {
        out_total = 0;
        return true;
    }

    FsFileSystem* fs = nullptr;
    char root[FS_MAX_PATH] = {0};
    if (fsdevTranslatePath(path.c_str(), &fs, root) < 0 || !fs) return false;

    constexpr size_t kBatch = 64;
    std::vector<FsDirectoryEntry> entries(kBatch);
    std::vector<std::string> pending{root};
    uint64_t total = 0;
    bool openedRoot = false;
    int batches = 0;

    while (!pending.empty()) {
        if (shouldCancel && shouldCancel()) {
            out_total = 0;
            return true;
        }

        std::string dir = std::move(pending.back());
        pending.pop_back();

        FsDir d;
        if (R_FAILED(fsFsOpenDirectory(fs, dir.c_str(), FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &d))) {
            if (!openedRoot) return false;   // root itself unreadable: let the caller decide
            continue;
        }
        openedRoot = true;

        for (;;) {
            if (shouldCancel && shouldCancel()) {
                fsDirClose(&d);
                out_total = 0;
                return true;
            }
            s64 got = 0;
            if (R_FAILED(fsDirRead(&d, &got, kBatch, entries.data())) || got <= 0) break;
            for (s64 i = 0; i < got; ++i) {
                const FsDirectoryEntry& e = entries[static_cast<size_t>(i)];
                if (e.type == FsDirEntryType_Dir) {
                    std::string sub = dir;
                    if (sub.empty() || sub.back() != '/') sub += '/';
                    sub += e.name;
                    pending.push_back(std::move(sub));
                } else if (e.file_size > 0) {
                    total += static_cast<uint64_t>(e.file_size);
                }
            }
            if ((++batches & 3) == 0) {
                svcSleepThread(0);
            }
        }
        fsDirClose(&d);
    }

    out_total = total;
    return true;
}
#endif

uint64_t dirSizeRecursive(const std::string& path,
                          const std::function<bool()>& shouldCancel) {
    if (shouldCancel && shouldCancel()) return 0;
#ifdef __SWITCH__
    {
        struct stat st;
        if (stat(path.c_str(), &st) != 0) return 0;
        uint64_t native = 0;
        if (dirSizeNative(path, native, shouldCancel)) return native;
    }
#endif
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;
    uint64_t total = 0;
    size_t checked = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             path, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if ((checked++ & 31) == 0 && shouldCancel && shouldCancel()) return 0;
        std::error_code ec2;
        if (entry.is_regular_file(ec2)) {
            total += entry.file_size(ec2);
        }
    }
    if (shouldCancel && shouldCancel()) return 0;
    return total;
}

uint64_t dirLooseFilesSize(const std::string& path) {
#ifdef __SWITCH__
    {
        struct stat st;
        if (stat(path.c_str(), &st) != 0) return 0;
        FsFileSystem* fs = nullptr;
        char root[FS_MAX_PATH] = {0};
        if (fsdevTranslatePath(path.c_str(), &fs, root) >= 0 && fs) {
            FsDir d;
            if (R_FAILED(fsFsOpenDirectory(fs, root, FsDirOpenMode_ReadFiles, &d))) {
                return 0;
            }
            constexpr size_t kBatch = 64;
            std::vector<FsDirectoryEntry> entries(kBatch);
            uint64_t total = 0;
            for (;;) {
                s64 got = 0;
                if (R_FAILED(fsDirRead(&d, &got, kBatch, entries.data())) || got <= 0) break;
                for (s64 i = 0; i < got; ++i) {
                    const FsDirectoryEntry& e = entries[static_cast<size_t>(i)];
                    if (e.type == FsDirEntryType_File && e.file_size > 0) {
                        total += static_cast<uint64_t>(e.file_size);
                    }
                }
            }
            fsDirClose(&d);
            return total;
        }
    }
#endif
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;
    uint64_t total = 0;
    for (const auto& entry : std::filesystem::directory_iterator(
             path, std::filesystem::directory_options::skip_permission_denied, ec)) {
        std::error_code ec2;
        if (entry.is_regular_file(ec2)) {
            auto sz = entry.file_size(ec2);
            if (!ec2) total += static_cast<uint64_t>(sz);
        }
    }
    return total;
}

uint64_t pathSize(const std::string& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;
    if (std::filesystem::is_regular_file(path, ec)) {
        std::error_code ec2;
        std::uintmax_t sz = std::filesystem::file_size(path, ec2);
        return ec2 ? 0 : static_cast<uint64_t>(sz);
    }
    return dirSizeRecursive(path);
}

uint64_t deleteDirContents(const std::string& path) {
    const uint64_t before = dirSizeRecursive(path);
    size_t failed = 0;
    bool existed = (before > 0);

#ifdef __SWITCH__
    {
        struct stat st;
        if (stat(path.c_str(), &st) != 0) {
            return 0;
        }
        existed = true;
        FsFileSystem* fs = nullptr;
        char root[FS_MAX_PATH] = {0};
        if (fsdevTranslatePath(path.c_str(), &fs, root) >= 0 && fs) {
            Result cleanRc = fsFsCleanDirectoryRecursively(fs, root);
            if (R_FAILED(cleanRc)) {
                struct Entry {
                    std::string childPath;
                    bool isDir;
                };
                std::vector<Entry> items;
                FsDir d;
                if (R_SUCCEEDED(fsFsOpenDirectory(fs, root, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &d))) {
                    constexpr size_t kBatch = 64;
                    std::vector<FsDirectoryEntry> entries(kBatch);
                    for (;;) {
                        s64 got = 0;
                        if (R_FAILED(fsDirRead(&d, &got, kBatch, entries.data())) || got <= 0) break;
                        for (s64 i = 0; i < got; ++i) {
                            const FsDirectoryEntry& e = entries[static_cast<size_t>(i)];
                            std::string child = root;
                            if (child.empty() || child.back() != '/') child += '/';
                            child += e.name;
                            items.push_back({std::move(child), e.type == FsDirEntryType_Dir});
                        }
                    }
                    fsDirClose(&d);
                } else {
                    ++failed;
                }
                for (size_t i = 0; i < items.size(); ++i) {
                    const auto& item = items[i];
                    Result rc = item.isDir
                        ? fsFsDeleteDirectoryRecursively(fs, item.childPath.c_str())
                        : fsFsDeleteFile(fs, item.childPath.c_str());
                    if (R_FAILED(rc)) ++failed;
                    if ((i & 7) == 7) svcSleepThread(0);
                }
            }
            const uint64_t after = dirSizeRecursive(path);
            const uint64_t freed = (before > after) ? (before - after) : 0;
            util::logLine("storage: deleteDirContents " + path +
                          " before=" + std::to_string(before) +
                          " freed=" + std::to_string(freed) +
                          " remaining=" + std::to_string(after) +
                          " failed=" + std::to_string(failed));
            return freed;
        }
    }
#endif

    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;
    existed = true;

    std::vector<std::filesystem::path> entries;
    {
        for (const auto& entry : std::filesystem::directory_iterator(
                 path, std::filesystem::directory_options::skip_permission_denied, ec)) {
            entries.push_back(entry.path());
        }
    }
    for (const auto& p : entries) {
        std::error_code ec2;
        std::filesystem::remove_all(p, ec2);
        if (ec2) ++failed;
    }

    const uint64_t after = dirSizeRecursive(path);
    const uint64_t freed = (before > after) ? (before - after) : 0;
    if (existed) {
        util::logLine("storage: deleteDirContents " + path +
                      " before=" + std::to_string(before) +
                      " freed=" + std::to_string(freed) +
                      " remaining=" + std::to_string(after) +
                      " failed=" + std::to_string(failed));
    }
    return freed;
}

uint64_t deleteLooseFilesInDir(const std::string& path) {
    const uint64_t before = dirLooseFilesSize(path);
    size_t failed = 0;

#ifdef __SWITCH__
    {
        struct stat st;
        if (stat(path.c_str(), &st) != 0) return 0;
        FsFileSystem* fs = nullptr;
        char root[FS_MAX_PATH] = {0};
        if (fsdevTranslatePath(path.c_str(), &fs, root) >= 0 && fs) {
            std::vector<std::string> files;
            FsDir d;
            if (R_SUCCEEDED(fsFsOpenDirectory(fs, root, FsDirOpenMode_ReadFiles, &d))) {
                constexpr size_t kBatch = 64;
                std::vector<FsDirectoryEntry> entries(kBatch);
                for (;;) {
                    s64 got = 0;
                    if (R_FAILED(fsDirRead(&d, &got, kBatch, entries.data())) || got <= 0) break;
                    for (s64 i = 0; i < got; ++i) {
                        const FsDirectoryEntry& e = entries[static_cast<size_t>(i)];
                        if (e.type == FsDirEntryType_File) {
                            std::string child = root;
                            if (child.empty() || child.back() != '/') child += '/';
                            child += e.name;
                            files.push_back(std::move(child));
                        }
                    }
                }
                fsDirClose(&d);
            } else {
                ++failed;
            }
            for (size_t i = 0; i < files.size(); ++i) {
                if (R_FAILED(fsFsDeleteFile(fs, files[i].c_str()))) ++failed;
                if ((i & 7) == 7) svcSleepThread(0);
            }
            const uint64_t after = dirLooseFilesSize(path);
            const uint64_t freed = (before > after) ? (before - after) : 0;
            util::logLine("storage: deleteLooseFilesInDir " + path +
                          " before=" + std::to_string(before) +
                          " freed=" + std::to_string(freed) +
                          " remaining=" + std::to_string(after) +
                          " failed=" + std::to_string(failed));
            return freed;
        }
    }
#endif

    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;

    std::vector<std::filesystem::path> files;
    {
        for (const auto& entry : std::filesystem::directory_iterator(
                 path, std::filesystem::directory_options::skip_permission_denied, ec)) {
            std::error_code ec2;
            if (entry.is_regular_file(ec2)) {
                files.push_back(entry.path());
            }
        }
    }
    for (const auto& f : files) {
        std::error_code ec2;
        if (!std::filesystem::remove(f, ec2) || ec2) ++failed;
    }
    const uint64_t after = dirLooseFilesSize(path);
    const uint64_t freed = (before > after) ? (before - after) : 0;
    util::logLine("storage: deleteLooseFilesInDir " + path +
                  " before=" + std::to_string(before) +
                  " freed=" + std::to_string(freed) +
                  " remaining=" + std::to_string(after) +
                  " failed=" + std::to_string(failed));
    return freed;
}

uint64_t deleteFile(const std::string& path) {
    std::error_code ec;
    uint64_t size = 0;
    if (std::filesystem::exists(path, ec)) {
        std::error_code ec2;
        size = std::filesystem::file_size(path, ec2);
        if (ec2) size = 0;
        std::filesystem::remove(path, ec2);
    }
    return size;
}

#ifdef __SWITCH__
namespace {

bool listAllPlaceholders(NcmContentStorage* cs, std::vector<NcmPlaceHolderId>& out) {
    s32 offset = 0;
    while (true) {
        std::vector<NcmPlaceHolderId> batch(64);
        s32 count = 0;
        Result rc = ncmContentStorageListPlaceHolder(cs, batch.data(), 64, &count);
        if (R_FAILED(rc)) return false;
        for (s32 i = 0; i < count; ++i) {
            out.push_back(batch[i]);
        }
        if (count < 64) break;
        offset += count;
    }
    return true;
}

} // namespace
#endif

bool getLeftoverPlaceholders(int storageId, int& out_count, int64_t& out_total_size) {
    out_count = 0;
    out_total_size = 0;
#ifdef __SWITCH__
    std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);

    NcmContentStorage cs = {};
    NcmStorageId target_id = (storageId == 1) ? NcmStorageId_SdCard : NcmStorageId_BuiltInUser;

    Result rc = ncmInitialize();
    if (R_FAILED(rc)) return false;
    rc = ncmOpenContentStorage(&cs, target_id);
    if (R_FAILED(rc)) {
        ncmExit();
        return false;
    }

    std::vector<NcmPlaceHolderId> ids;
    bool ok = listAllPlaceholders(&cs, ids);
    if (ok) {
        for (const auto& id : ids) {
            s64 sz = 0;
            if (R_SUCCEEDED(ncmContentStorageGetSizeFromPlaceHolderId(&cs, &sz, &id))) {
                out_total_size += sz;
            }
        }
        out_count = static_cast<int>(ids.size());
    }

    ncmContentStorageClose(&cs);
    ncmExit();
    return ok;
#else
    return true; // на хосте плейсхолдеров нет
#endif
}

bool cleanupLeftoverPlaceholders(int storageId, int& out_count, int64_t& out_freed_size) {
    out_count = 0;
    out_freed_size = 0;
#ifdef __SWITCH__
    std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);

    NcmContentStorage cs = {};
    NcmStorageId target_id = (storageId == 1) ? NcmStorageId_SdCard : NcmStorageId_BuiltInUser;

    Result rc = ncmInitialize();
    if (R_FAILED(rc)) return false;
    rc = ncmOpenContentStorage(&cs, target_id);
    if (R_FAILED(rc)) {
        ncmExit();
        return false;
    }

    std::vector<NcmPlaceHolderId> ids;
    bool ok = listAllPlaceholders(&cs, ids);
    if (ok) {
        for (const auto& id : ids) {
            s64 sz = 0;
            if (R_SUCCEEDED(ncmContentStorageGetSizeFromPlaceHolderId(&cs, &sz, &id))) {
                out_freed_size += sz;
            }
        }
        out_count = static_cast<int>(ids.size());
        if (out_count > 0) {
            if (R_FAILED(ncmContentStorageCleanupAllPlaceHolder(&cs))) {
                ok = false;
            }
        }
    }

    ncmContentStorageClose(&cs);
    ncmExit();
    return ok;
#else
    return true;
#endif
}

} // namespace util