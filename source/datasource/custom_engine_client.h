#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include <engine/engine.h>

namespace datasource {

struct CustomEngineFileInfo {
    int index = 0;
    std::string path;
    std::int64_t size = 0;
    std::int64_t offset = 0;
};

struct CustomEngineProbeStatus {
    bool active = false;
    std::string phase;
    int seeds = 0;
    int peers = 0;
    int known_peers = 0;
    int dht_nodes = 0;
    float progress = 0.0f;
    int meta_peers_tried = 0;
    int meta_peers_total = 0;
};

/*
 * Shared entry point to the custom engine. One long-lived engine instance
 * serves both the file-list probe and the download/stream backend, so a
 * torrent probed moments ago is still registered when the download starts:
 * no second metadata fetch, no "preparing for installation" stall.
 */
class CustomEngineClient {
public:
    static CustomEngineClient& instance();

    bool isEnabled() const { return true; }
    const std::string& lastError() const { return last_error_; }

    /* Shared engine for probe AND download. Starts on first use. */
    tsnx_engine* sharedEngine();

    /* Returns the already-started shared engine without starting it. */
    tsnx_engine* existingEngine() const { return engine_; }

    /*
     * Fetch and return the torrent's file list. The torrent is left
     * registered in the engine (metadata-only, no download threads) so the
     * download can pick it up instantly; releaseProbeTorrent() drops it if
     * the user leaves without downloading.
     */
    bool probeFiles(const std::string& info_hash,
                    const std::string& magnet_link,
                    const std::string& torrent_file_path,
                    std::vector<CustomEngineFileInfo>& out_files,
                    std::string* err = nullptr);

    CustomEngineProbeStatus probeStatus() const;

    /* Aborts an in-flight probe's metadata fetch (does not stop the engine). */
    void cancelProbe();

    /* Signals imminent process shutdown so queued/new probes bail out before
     * resetting probe_cancel_ or locking probe_mtx_. */
    void beginShutdown();

    /* Removes the kept probe torrent, unless a download has adopted it. */
    void releaseProbeTorrent();

    /* Download took over the torrent: it survives probe cleanup. */
    void markInUse(const std::string& hash);
    void unmarkInUse(const std::string& hash);
    bool isInUse(const std::string& hash) const;

    /* Kept probe torrent hash (or empty if none). */
    std::string keptHash() const;

    /* Reads bytes from the probed torrent stream. */
    int64_t readTorrentData(const std::string& hash, int file_index, int64_t offset, void* buf, int64_t size);

    /* Cancels an in-flight read on the torrent stream. */
    void cancelRead(const std::string& hash);

    /* Stops the shared engine and joins all background engine threads.
     * Returns true if the engine stopped cleanly (or was never started). */
    bool shutdown();

private:
    CustomEngineClient() = default;
    ~CustomEngineClient();
    CustomEngineClient(const CustomEngineClient&) = delete;
    CustomEngineClient& operator=(const CustomEngineClient&) = delete;

    bool ensureEngine();
    void releaseKeptHashLocked();

    tsnx_engine* engine_ = nullptr;
    bool clean_shutdown_ = true;
    std::string last_error_;

    mutable std::mutex probe_mtx_;
    std::atomic<bool> probe_cancel_{false};
    std::atomic<uint64_t> probe_cancel_seq_{0};
    std::atomic<bool> shutdown_requested_{false};
    bool probing_ = false;

    mutable std::mutex keep_mtx_;
    bool probe_running_ = false;         // guarded by keep_mtx_; true while probeFiles() holds probe_mtx_
    bool release_after_probe_ = false;   // guarded by keep_mtx_; deferred release requested during probe
    std::string kept_hash_;              // probe torrent kept for download
    std::vector<std::string> in_use_;    // hashes adopted by a download
};

} // namespace datasource
