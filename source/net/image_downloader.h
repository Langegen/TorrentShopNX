#pragma once

#include "image_policy.hpp"
#include <borealis.hpp>
#include <string>
#include <vector>
#include <deque>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <memory>
#include <unordered_set>
#include <unordered_map>
#include <chrono>

namespace net {

struct ImageTask {
    brls::Image* img = nullptr;
    std::string url;
    std::string cacheKey;
    std::shared_ptr<bool> token;
    std::string placeholder;
    bool bypassCache = false;
    std::string fallbackUrl;
    std::vector<std::string> fallbackUrls;
    std::string diskCacheKey; // original canonical URL for thumbnail disk cache
    int row = -1;
    int col = -1;
    int priorityOverride = 0;
    // Detail views (game card cover, screenshots) are drawn larger than a
    // catalog card: keep the picture at its own size instead of the 160x245
    // thumbnail. Uses its own memory-cache key and disk-cache file.
    bool fullSize = false;
    bool skipDiskCheck = false;
    int retryCount = 0;
    // When the image was first requested, for the [perf] load-latency metric.
    std::chrono::steady_clock::time_point enqueuedAt{};
};

/// Синглтон очереди скачивания изображений с ограничением параллелизма.
class ImageDownloader {
public:
    static ImageDownloader& instance() {
        static ImageDownloader inst;
        return inst;
    }

    /// Инициализация пула потоков (по умолчанию 2 параллельных загрузки)
    void init(size_t maxConcurrent = 2);

    /// Остановка и очистка очереди
    void stop();

    /// Приостановить приём новых задач (текущие докачиваются)
    void pause();

    /// Возобновить приём задач
    void resume();

    /// Обновить текущую позицию фокуса для приоритизации очереди обложек
    void setFocusedPosition(int row, int col);

    using ActiveCheckFn = std::function<bool()>;
    void setActiveCheckFn(ActiveCheckFn fn) { activeCheck_ = fn; }
    bool isDownloadActive() const { return activeCheck_ ? activeCheck_() : false; }

    /// Добавить задачу на скачивание изображения в очередь
    void enqueue(brls::Image* img,
                 const std::string& url,
                 const std::string& cacheKey,
                 std::shared_ptr<bool> token = nullptr,
                 const std::string& placeholder = "romfs:/img/cover_blank.png",
                 bool bypassCache = false,
                 const std::string& fallbackUrl = "",
                 int row = -1,
                 int col = -1,
                 int priorityOverride = 0,
                 bool fullSize = false);

    void enqueueWithFallbacks(brls::Image* img,
                              const std::string& url,
                              const std::string& cacheKey,
                              const std::string& diskCacheKey,
                              std::shared_ptr<bool> token = nullptr,
                              const std::string& placeholder = "romfs:/img/cover_blank.png",
                              bool bypassCache = false,
                              std::vector<std::string> fallbackUrls = {},
                              int row = -1,
                              int col = -1,
                              int priorityOverride = 0,
                              bool fullSize = false);

private:
    ImageDownloader() = default;
    ~ImageDownloader();

    ImageDownloader(const ImageDownloader&) = delete;
    ImageDownloader& operator=(const ImageDownloader&) = delete;

    void workerLoop();
    void diskWorkerLoop();
    void processTask(ImageTask& task, class HttpClient& http);
    bool tryAdvanceFallback(ImageTask& task);
    // Priority against one snapshot of the focused cell: the UI thread moves
    // the focus at any time, and a comparator that changes its mind mid-sort
    // makes std::stable_sort write outside the queue (heap corruption).
    int calculatePriority(const ImageTask& task, int focusRow, int focusCol) const;
    void reprioritizeQueueLocked();
    void enqueueNetworkTask(ImageTask task);

    struct HostCooldownInfo {
        std::chrono::steady_clock::time_point until;
        int consecutiveFails = 0;
        int rateLimitFails = 0;
        bool rateLimited = false;
    };

    bool isHostInCooldown(const std::string& host, bool& isHardCooldown, std::chrono::steady_clock::time_point& until);
    bool isHostInCooldown(const std::string& host);
    void markHostFailed(const std::string& host);
    void markHostRateLimited(const std::string& host, int retryAfterSec);
    void markHostSuccess(const std::string& host);
    static std::string extractHost(const std::string& url);

    std::vector<std::thread> workers_;
    std::deque<ImageTask> tasks_;
    std::mutex queueMutex_;
    std::condition_variable cv_;

    // Dedicated disk-cache reader thread so cached thumbnails never wait behind slow HTTP sockets.
    std::thread diskWorker_;
    std::deque<ImageTask> diskTasks_;
    std::mutex diskMutex_;
    std::condition_variable diskCv_;

    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<size_t> activeHttpFetches_{0};
    std::atomic<int> currentFocusedRow_{-1};
    std::atomic<int> currentFocusedCol_{-1};
    std::atomic<bool> needsSort_{false};
    ActiveCheckFn activeCheck_;

    std::mutex failedHostsMutex_;
    std::unordered_map<std::string, HostCooldownInfo> failedHosts_;
    NotFoundUrlCache notFoundCache_;
};

} // namespace net
