#pragma once

// Ports installed by the auto-installer: one manifest per release in
// TSNX_DATA_DIR/ports/<key>.json with every file written and the forwarders,
// so a port can be shown as installed, updated (files that the new version
// no longer has are removed) and uninstalled.

#include <cstdint>
#include <ctime>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace installer {

struct PortLayoutRepair;
struct InstalledPort {
    std::string key;            // topic id, or a name derived from the title
    std::string topic_id;
    std::string title;
    std::string variant_id;
    std::string variant_title;   // as shown when installing ("Русская версия (RUS)")
    std::string game;
    std::string recipe_id;
    // Catalog release metadata captured when this installation was queued.
    // This is the release's version, not the version of an NSP forwarder.
    // Older manifests have neither field and must remain unverified.
    std::string version;
    std::string release_hash;    // canonical BTIH of the installed torrent
    std::time_t installed_at = 0;
    std::vector<std::string> files;          // absolute paths (sdmc:/...)
    std::vector<uint64_t> forwarder_tids;
};

enum class UninstallStage {
    Preparing = 0,
    DeletingFiles,
    CleaningDirs,
    DeletingForwarders
};

struct UninstallProgress {
    UninstallStage stage = UninstallStage::Preparing;
    size_t done = 0;
    size_t total = 0;
    float percent = 0.0f;
    std::string current_item;
};

using UninstallProgressCallback = std::function<void(const UninstallProgress&)>;

class InstalledPorts {
public:
    static InstalledPorts& instance();

    static std::string keyFor(const std::string& topic_id, const std::string& title);

    bool load(const std::string& key, InstalledPort& out) const;
    // Check again at commit; never remove stale paths or claim a launcher.
    bool repairLayout(const std::string& key, const PortLayoutRepair& repair, bool commit);
    // Every installed port (reads all manifests; call off the UI thread).
    std::vector<InstalledPort> list() const;
    // Size of the port's files still on the SD card (stat of each file).
    static uint64_t sizeOnDisk(const InstalledPort& port,
                               size_t* existing_files = nullptr,
                               const std::function<bool()>& shouldCancel = nullptr);
    // From an in-memory list of manifests (read once): cheap enough for list rendering.
    bool isInstalled(const std::string& topic_id, const std::string& title);

    // Saves the manifest. If the port was installed before, files of the old
    // manifest that the new one does not list are deleted (stale files of the
    // previous version). Returns the number of removed stale files.
    size_t saveReplacing(const InstalledPort& port);

    // Deletes the port's files, the folders left empty, its forwarders and the
    // manifest. `removed_files` counts deleted files.
    bool uninstall(const std::string& key, size_t& removed_files, std::string& out_error,
                   const UninstallProgressCallback& progress_cb = nullptr,
                   const std::function<bool()>& shouldCancel = nullptr);

private:
    std::mutex mtx_;
    bool keys_loaded_ = false;
    std::set<std::string> keys_;   // keys with a manifest
    void rememberKey(const std::string& key, bool installed);

    std::string manifestPath(const std::string& key) const;
    // Drops paths listed by other installed ports (shared files stay).
    std::vector<std::string> withoutFilesOfOtherPorts(const std::string& key,
                                                      const std::vector<std::string>& files) const;
};

// Deletes `paths` and then their parent folders that became empty (never the
// SD root or sdmc:/switch itself). Returns how many files were deleted.
size_t removeFilesAndEmptyDirs(
    const std::vector<std::string>& paths,
    const std::function<void(UninstallStage stage, size_t done, size_t total, const std::string& item)>& on_progress = nullptr,
    const std::function<bool()>& shouldCancel = nullptr,
    bool* out_cancelled = nullptr);

} // namespace installer
