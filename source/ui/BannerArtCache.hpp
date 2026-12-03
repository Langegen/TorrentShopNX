#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ui {

// Asynchronous background decoder + LRU GPU texture cache for hero banner artworks.
// Bakes a smooth left-edge horizontal alpha fade into decoded RGBA pixels on the worker
// thread so banner crossfades never expose a hard vertical seam at any opacity.
class BannerArtCache {
public:
    struct TexInfo {
        int handle = 0;
        int width = 0;
        int height = 0;
    };

    static BannerArtCache& instance();

    // Fast UI-thread lookup. Returns {0, 0, 0} if not yet uploaded.
    TexInfo getTexture(const std::string& relPath);

    // High-priority async decode + GPU upload for a visible banner.
    void request(const std::string& relPath,
                 std::shared_ptr<std::atomic<bool>> alive,
                 std::function<void()> onReady);

    // Low-priority background pre-decoding (paced at 1 GPU upload per frame).
    void prewarm(const std::vector<std::string>& relPaths);

    void shutdown();

private:
    BannerArtCache();
    ~BannerArtCache();

    BannerArtCache(const BannerArtCache&) = delete;
    BannerArtCache& operator=(const BannerArtCache&) = delete;

    void workerLoop();
    void schedulePrewarmDrainLocked();
    void drainOnePrewarm();
    void insertLruLocked(const std::string& relPath, int handle, int width, int height);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ui
