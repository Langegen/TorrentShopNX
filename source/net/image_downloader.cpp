#include "image_downloader.h"
#include "http_client.h"
#include "http_body_summary.hpp"
#include "../config/config.h"
#include "../utils/log.h"
#include "../utils/perf_stats.h"
#include "../utils/app_paths.h"
#include "../engine/thread_cfg.h"
#include <borealis/core/cache_helper.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <filesystem>

// Vendored stb headers emit a wall of "defined but not used" for their
// static API surface; the implementation is intentionally compiled into this
// TU. Silence the noise locally instead of patching vendored code.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <borealis/extern/nanovg/stb_image.h>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#pragma GCC diagnostic pop

namespace net {

static uint64_t msSince(std::chrono::steady_clock::time_point t0) {
    if (t0.time_since_epoch().count() == 0) return 0;
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count());
}

namespace {

std::string getThumbnailCachePath(const std::string& url, bool fullSize) {
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : url) {
        hash ^= static_cast<uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    char hex[17];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash));

    return std::string(TSNX_CACHE_THUMBNAILS) + "/" + std::string(hex) + (fullSize ? "_full.jpg" : ".jpg");
}

bool readWholeFileLocal(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    std::streamsize size = in.tellg();
    if (size < 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(size));
    if (size > 0) {
        in.read(&out[0], size);
        if (!in && in.gcount() != size) {
            out.resize(static_cast<size_t>(in.gcount()));
        }
    }
    return true;
}

void ensureParentDirectory(const std::string& filePath) {
    tsnx_ensure_parent_dirs(filePath.c_str());
}

std::vector<uint8_t> resizeImageBilinear(const uint8_t* src, int srcW, int srcH, int channels, int dstW, int dstH) {
    std::vector<uint8_t> dst(dstW * dstH * channels);
    if (dstW <= 0 || dstH <= 0 || srcW <= 0 || srcH <= 0) return dst;

    float xRatio = static_cast<float>(srcW - 1) / static_cast<float>(std::max(1, dstW - 1));
    float yRatio = static_cast<float>(srcH - 1) / static_cast<float>(std::max(1, dstH - 1));

    for (int y = 0; y < dstH; ++y) {
        float srcY = y * yRatio;
        int y0 = static_cast<int>(srcY);
        int y1 = std::min(y0 + 1, srcH - 1);
        float yDiff = srcY - y0;
        float yDiffInv = 1.0f - yDiff;

        const uint8_t* row0 = src + y0 * srcW * channels;
        const uint8_t* row1 = src + y1 * srcW * channels;
        uint8_t* dstRow = dst.data() + y * dstW * channels;

        for (int x = 0; x < dstW; ++x) {
            float srcX = x * xRatio;
            int x0 = static_cast<int>(srcX);
            int x1 = std::min(x0 + 1, srcW - 1);
            float xDiff = srcX - x0;
            float xDiffInv = 1.0f - xDiff;

            float w00 = xDiffInv * yDiffInv;
            float w01 = xDiff * yDiffInv;
            float w10 = xDiffInv * yDiff;
            float w11 = xDiff * yDiff;

            int px0 = x0 * channels;
            int px1 = x1 * channels;

            for (int c = 0; c < channels; ++c) {
                float val = row0[px0 + c] * w00 +
                            row0[px1 + c] * w01 +
                            row1[px0 + c] * w10 +
                            row1[px1 + c] * w11;
                dstRow[x * channels + c] = static_cast<uint8_t>(val + 0.5f);
            }
        }
    }
    return dst;
}

void stbiWriteToVector(void* context, void* data, int size) {
    auto* vec = static_cast<std::vector<uint8_t>*>(context);
    const auto* bytes = static_cast<const uint8_t*>(data);
    vec->insert(vec->end(), bytes, bytes + size);
}

} // namespace

ImageDownloader::~ImageDownloader() {
    stop();
}

void ImageDownloader::init(size_t maxConcurrent) {
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (running_.load()) return;

        running_.store(true);
        diskWorker_ = std::thread(&ImageDownloader::diskWorkerLoop, this);
        for (size_t i = 0; i < maxConcurrent; ++i) {
            workers_.emplace_back(&ImageDownloader::workerLoop, this);
        }
    }
    util::logLine("ImageDownloader: initialized with " + std::to_string(maxConcurrent) + " HTTP workers + 1 disk worker");
}

void ImageDownloader::stop() {
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (!running_.load()) return;
        running_.store(false);
        paused_.store(false);
        tasks_.clear();
    }
    {
        std::lock_guard<std::mutex> dlock(diskMutex_);
        diskTasks_.clear();
    }
    diskCv_.notify_all();
    cv_.notify_all();

    if (diskWorker_.joinable()) {
        diskWorker_.join();
    }
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    workers_.clear();
    util::logLine("ImageDownloader: stopped");
}

void ImageDownloader::pause() {
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (!running_.load() || paused_.load()) return;
        paused_.store(true);
    }
    cv_.notify_all();
    util::logLine("ImageDownloader: paused");
}

void ImageDownloader::resume() {
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (!running_.load() || !paused_.load()) return;
        paused_.store(false);
    }
    cv_.notify_all();
    util::logLine("ImageDownloader: resumed");
}

static bool isKnownBlockedHost(const std::string& host) {
    if (host.empty()) return false;
    return (host.find(".nintendo.net") != std::string::npos ||
            host.find(".nintendo.com") != std::string::npos);
}

std::string ImageDownloader::extractHost(const std::string& url) {
    if (url.empty()) return "";
    size_t start = 0;
    if (url.rfind("http://", 0) == 0) start = 7;
    else if (url.rfind("https://", 0) == 0) start = 8;
    else return "";

    size_t end = url.find('/', start);
    size_t colon = url.find(':', start);
    if (colon != std::string::npos && (end == std::string::npos || colon < end)) {
        end = colon;
    }
    if (end == std::string::npos) return url.substr(start);
    return url.substr(start, end - start);
}

bool ImageDownloader::isHostInCooldown(const std::string& host, bool& isHardCooldown, std::chrono::steady_clock::time_point& until) {
    isHardCooldown = false;
    if (host.empty()) return false;
    if (isKnownBlockedHost(host)) {
        isHardCooldown = true;
        until = std::chrono::steady_clock::now() + std::chrono::hours(24);
        return true;
    }
    std::lock_guard<std::mutex> lock(failedHostsMutex_);
    auto it = failedHosts_.find(host);
    if (it == failedHosts_.end()) return false;
    auto now = std::chrono::steady_clock::now();
    if (now < it->second.until) {
        isHardCooldown = (!it->second.rateLimited && it->second.consecutiveFails >= 3);
        until = it->second.until;
        return true;
    }
    // Cooldown expired
    if (it->second.rateLimited || it->second.consecutiveFails < 3) {
        failedHosts_.erase(it);
    }
    return false;
}

bool ImageDownloader::isHostInCooldown(const std::string& host) {
    bool isHard = false;
    std::chrono::steady_clock::time_point until;
    return isHostInCooldown(host, isHard, until);
}

void ImageDownloader::markHostFailed(const std::string& host) {
    if (host.empty()) return;
    std::lock_guard<std::mutex> lock(failedHostsMutex_);
    auto& entry = failedHosts_[host];
    entry.rateLimited = false;
    entry.consecutiveFails++;
    // Transient failure: short cooldown 2s (or 3s on 2nd fail).
    // Hard failure (3+ consecutive fails): host is confirmed dead/blocked (e.g. 90DNS), cooldown 1 hour.
    int cooldownSec = 2;
    if (entry.consecutiveFails == 2) {
        cooldownSec = 3;
    } else if (entry.consecutiveFails >= 3) {
        cooldownSec = 3600;
    }
    entry.until = std::chrono::steady_clock::now() + std::chrono::seconds(cooldownSec);
    util::logLine("ImageDownloader: marked host " + host + " in cooldown for " +
                  std::to_string(cooldownSec) + "s (consecutive fails=" + std::to_string(entry.consecutiveFails) + ")");
}

void ImageDownloader::markHostRateLimited(const std::string& host, int retryAfterSec) {
    if (host.empty()) return;
    std::lock_guard<std::mutex> lock(failedHostsMutex_);
    auto& entry = failedHosts_[host];
    entry.rateLimited = true;
    entry.rateLimitFails++;
    int cooldownSec = computeRateLimitCooldownSec(entry.rateLimitFails, retryAfterSec);
    entry.until = std::chrono::steady_clock::now() + std::chrono::seconds(cooldownSec);
    util::logLine("ImageDownloader: rate-limited host " + host + " for " +
                  std::to_string(cooldownSec) + "s (count=" + std::to_string(entry.rateLimitFails) + ")");
}

void ImageDownloader::markHostSuccess(const std::string& host) {
    if (host.empty()) return;
    std::lock_guard<std::mutex> lock(failedHostsMutex_);
    failedHosts_.erase(host);
}

int ImageDownloader::calculatePriority(const ImageTask& task, int focusRow, int focusCol) const {
    if (task.priorityOverride > 0) {
        return task.priorityOverride;
    }

    if (task.row < 0 || focusRow < 0) return 100000;

    int d_row = std::abs(task.row - focusRow);
    int d_col = (task.col >= 0 && focusCol >= 0) ? std::abs(task.col - focusCol) : 0;

    if (d_row == 0) {
        if (d_col == 0) {
            return 1000000;
        }
        return 900000 - d_col * 1000;
    }
    return 800000 - d_row * 10000 - d_col * 10;
}

void ImageDownloader::reprioritizeQueueLocked() {
    if (tasks_.size() < 2) return;

    // Keys first, from one focus snapshot: sorting must never see a priority
    // change (see calculatePriority).
    const int focusRow = currentFocusedRow_.load(std::memory_order_relaxed);
    const int focusCol = currentFocusedCol_.load(std::memory_order_relaxed);
    std::vector<std::pair<int, size_t>> keys;
    keys.reserve(tasks_.size());
    for (size_t i = 0; i < tasks_.size(); ++i) {
        keys.emplace_back(calculatePriority(tasks_[i], focusRow, focusCol), i);
    }
    std::stable_sort(keys.begin(), keys.end(), [](const std::pair<int, size_t>& a, const std::pair<int, size_t>& b) {
        return a.first > b.first;
    });
    std::deque<ImageTask> sorted;
    for (const auto& k : keys) sorted.push_back(std::move(tasks_[k.second]));
    tasks_.swap(sorted);
}

void ImageDownloader::setFocusedPosition(int row, int col) {
    if (currentFocusedRow_.load(std::memory_order_relaxed) == row &&
        currentFocusedCol_.load(std::memory_order_relaxed) == col) return;
    currentFocusedRow_.store(row, std::memory_order_relaxed);
    currentFocusedCol_.store(col, std::memory_order_relaxed);
    needsSort_.store(true, std::memory_order_release);
    cv_.notify_one();
}

void ImageDownloader::enqueue(brls::Image* img,
                               const std::string& url,
                               const std::string& cacheKey,
                               std::shared_ptr<bool> token,
                               const std::string& placeholder,
                               bool bypassCache,
                               const std::string& fallbackUrl,
                               int row,
                               int col,
                               int priorityOverride,
                               bool fullSize) {
    std::vector<std::string> fallbacks;
    if (!fallbackUrl.empty()) fallbacks.push_back(fallbackUrl);
    enqueueWithFallbacks(img, url, cacheKey, url, std::move(token), placeholder, bypassCache,
                         std::move(fallbacks), row, col, priorityOverride, fullSize);
}

void ImageDownloader::enqueueWithFallbacks(brls::Image* img,
                                           const std::string& url,
                                           const std::string& cacheKey,
                                           const std::string& diskCacheKey,
                                           std::shared_ptr<bool> token,
                                           const std::string& placeholder,
                                           bool bypassCache,
                                           std::vector<std::string> fallbackUrls,
                                           int row,
                                           int col,
                                           int priorityOverride,
                                           bool fullSize) {
    if (!img || !token || !*token) return;

    if (url.empty()) {
        img->setImageFromFile(placeholder);
        return;
    }

    // Set placeholder on UI thread immediately without marking shared placeholder as freeable
    if (bypassCache) {
        img->setImageFromFile(placeholder);
        img->setFreeTexture(false);
    } else {
        if (int tex = brls::TextureCache::instance().getCache(cacheKey); tex > 0) {
            img->setImageFromFile(cacheKey);
            // setImageFromFile took its own reference: drop the one from the
            // lookup above, or the texture stays pinned and the cache can
            // never evict it (GPU memory grew with every scroll).
            brls::TextureCache::instance().removeCache(tex);
            return;
        }
        img->setImageFromFile(placeholder);
    }

    std::string effectiveUrl = url;
    std::vector<std::string> remainingFallbacks;
    remainingFallbacks.reserve(fallbackUrls.size());
    for (const auto& fb : fallbackUrls) {
        if (!fb.empty() && fb != effectiveUrl &&
            std::find(remainingFallbacks.begin(), remainingFallbacks.end(), fb) == remainingFallbacks.end()) {
            remainingFallbacks.push_back(fb);
        }
    }
    if (!bypassCache && notFoundCache_.contains(effectiveUrl)) {
        bool foundAlt = false;
        while (!remainingFallbacks.empty()) {
            std::string next = std::move(remainingFallbacks.front());
            remainingFallbacks.erase(remainingFallbacks.begin());
            if (!notFoundCache_.contains(next)) {
                effectiveUrl = std::move(next);
                foundAlt = true;
                break;
            }
        }
        if (!foundAlt) return;
    }

    if (!running_.load()) {
        init(4);
    }

    ImageTask task;
    task.img = img;
    task.url = std::move(effectiveUrl);
    task.cacheKey = cacheKey;
    task.diskCacheKey = diskCacheKey.empty() ? url : diskCacheKey;
    task.token = std::move(token);
    task.placeholder = placeholder;
    task.bypassCache = bypassCache;
    task.fallbackUrls = std::move(remainingFallbacks);
    if (!task.fallbackUrls.empty()) task.fallbackUrl = task.fallbackUrls.front();
    task.row = row;
    task.col = col;
    task.priorityOverride = priorityOverride;
    task.fullSize = fullSize;
    task.enqueuedAt = std::chrono::steady_clock::now();

    if (!bypassCache && config::ConfigManager::instance().getCacheCoverThumbnails() && !task.diskCacheKey.empty()) {
        {
            std::lock_guard<std::mutex> dlock(diskMutex_);
            if (diskTasks_.size() > 40) {
                for (auto it = diskTasks_.begin(); it != diskTasks_.end(); ) {
                    if (!it->token || !*it->token) it = diskTasks_.erase(it);
                    else ++it;
                }
            }
            const int focusRow = currentFocusedRow_.load(std::memory_order_relaxed);
            const int focusCol = currentFocusedCol_.load(std::memory_order_relaxed);
            const int newPriority = calculatePriority(task, focusRow, focusCol);
            auto insertPos = std::lower_bound(diskTasks_.begin(), diskTasks_.end(), newPriority,
                                              [this, focusRow, focusCol](const ImageTask& t, int targetPriority) {
                return calculatePriority(t, focusRow, focusCol) > targetPriority;
            });
            diskTasks_.insert(insertPos, std::move(task));
        }
        diskCv_.notify_one();
        return;
    }

    enqueueNetworkTask(std::move(task));
}

void ImageDownloader::enqueueNetworkTask(ImageTask newTask) {
    if (!running_.load()) {
        init(4);
    }

    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        // Prune invalidated tasks if queue grows
        if (tasks_.size() > 30) {
            for (auto it = tasks_.begin(); it != tasks_.end(); ) {
                if (!it->token || !*it->token) {
                    it = tasks_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        const int focusRow = currentFocusedRow_.load(std::memory_order_relaxed);
        const int focusCol = currentFocusedCol_.load(std::memory_order_relaxed);
        int newPriority = calculatePriority(newTask, focusRow, focusCol);
        auto insertPos = std::lower_bound(tasks_.begin(), tasks_.end(), newPriority,
                                          [this, focusRow, focusCol](const ImageTask& t, int targetPriority) {
            return calculatePriority(t, focusRow, focusCol) > targetPriority;
        });
        tasks_.insert(insertPos, std::move(newTask));
    }
    cv_.notify_one();
}

namespace {

void uploadRgbaToImage(const ImageTask& task, stbi_uc* rgba, int dw, int dh) {
    brls::sync([img = task.img, cacheKey = task.cacheKey, rgba, dw, dh,
                token = task.token, bypassCache = task.bypassCache,
                url = task.url, row = task.row, col = task.col]() {
        if (g_appExiting.load()) {
            if (rgba) stbi_image_free(rgba);
            return;
        }

        if (bypassCache) {
            if (!token || !*token) {
                if (rgba) stbi_image_free(rgba);
                util::logLine("ImageDownloader: set skipped (token invalidated) row=" + std::to_string(row) +
                              " col=" + std::to_string(col) + " url=" + url);
                return;
            }
            int tex = 0;
            if (rgba) {
                tex = nvgCreateImageRGBA(
                    brls::Application::getNVGContext(),
                    dw, dh,
                    NVG_IMAGE_GENERATE_MIPMAPS,
                    rgba
                );
                stbi_image_free(rgba);
            }
            if (tex > 0) {
                if (!token || !*token) {
                    nvgDeleteImage(brls::Application::getNVGContext(), tex);
                    return;
                }
                if (img) {
                    const int prevTex = img->getTexture();
                    if (prevTex > 0 && !img->getFreeTexture()) {
                        brls::TextureCache::instance().removeCache(prevTex);
                    }
                    img->innerSetImage(tex);
                    img->setFreeTexture(true); // Own dynamically created non-cached texture
                }
            } else {
                util::logLine("ImageDownloader: nvgCreateImageRGBA failed for " + url);
            }
        } else {
            if (!token || !*token) {
                if (rgba) stbi_image_free(rgba);
                return;
            }
            int tex = brls::TextureCache::instance().getCache(cacheKey);
            if (tex == 0) {
                if (rgba) {
                    tex = nvgCreateImageRGBA(
                        brls::Application::getNVGContext(),
                        dw, dh,
                        NVG_IMAGE_GENERATE_MIPMAPS,
                        rgba
                    );
                }
                if (tex > 0) {
                    brls::TextureCache::instance().addCache(cacheKey, tex);
                } else {
                    util::logLine("ImageDownloader: nvgCreateImageRGBA failed for " + url);
                }
            }
            if (rgba) {
                stbi_image_free(rgba);
            }
            if (!token || !*token) {
                util::logLine("ImageDownloader: set skipped (token invalidated) row=" + std::to_string(row) +
                              " col=" + std::to_string(col) + " url=" + url);
                if (tex > 0) brls::TextureCache::instance().removeCache(tex);
                return;
            }
            if (tex > 0 && img) {
                const int prevTex = img->getTexture();
                if (prevTex > 0 && !img->getFreeTexture()) {
                    brls::TextureCache::instance().removeCache(prevTex);
                }
                img->innerSetImage(tex);
                img->setFreeTexture(false); // Texture is owned by TextureCache
            }
        }
    });
}

void setPlaceholderOnUi(const ImageTask& task) {
    if (task.placeholder.empty() || !task.img) return;
    brls::sync([img = task.img, token = task.token, placeholder = task.placeholder]() {
        if (g_appExiting.load() || !token || !*token) return;
        if (img) {
            img->setImageFromFile(placeholder);
            img->setFreeTexture(false);
        }
    });
}

bool tryLoadDiskThumbnail(const ImageTask& task) {
    const std::string& diskKey = task.diskCacheKey.empty() ? task.url : task.diskCacheKey;
    if (diskKey.empty()) return false;
    const std::string thumbPath = getThumbnailCachePath(diskKey, task.fullSize);
    std::string cachedBody;
    if (!readWholeFileLocal(thumbPath, cachedBody) || cachedBody.empty()) {
        return false;
    }
    int dw = 0, dh = 0, dcomp = 0;
    stbi_uc* rgba = stbi_load_from_memory(
        reinterpret_cast<const stbi_uc*>(cachedBody.data()),
        static_cast<int>(cachedBody.size()),
        &dw, &dh, &dcomp, 4
    );
    if (!rgba) {
        // Corrupt cache file: delete and fall back to network fetch.
        std::remove(thumbPath.c_str());
        return false;
    }
    perf::imageLoaded(msSince(task.enqueuedAt), true);
    uploadRgbaToImage(task, rgba, dw, dh);
    return true;
}

} // namespace

bool ImageDownloader::tryAdvanceFallback(ImageTask& task) {
    const std::string currentHost = extractHost(task.url);
    while (!task.fallbackUrls.empty()) {
        std::string nextUrl = std::move(task.fallbackUrls.front());
        task.fallbackUrls.erase(task.fallbackUrls.begin());
        if (nextUrl.empty() || nextUrl == task.url) continue;
        if (notFoundCache_.contains(nextUrl)) continue;
        const std::string fbHost = extractHost(nextUrl);
        if (!fbHost.empty() && fbHost != currentHost && isHostInCooldown(fbHost)) continue;
        task.url = std::move(nextUrl);
        task.fallbackUrl = task.fallbackUrls.empty() ? std::string() : task.fallbackUrls.front();
        task.retryCount = 0;
        task.skipDiskCheck = true;
        return true;
    }
    if (!task.fallbackUrl.empty() && task.fallbackUrl != task.url && !notFoundCache_.contains(task.fallbackUrl)) {
        const std::string fbHost = extractHost(task.fallbackUrl);
        if (fbHost.empty() || !isHostInCooldown(fbHost)) {
            task.url = std::move(task.fallbackUrl);
            task.fallbackUrl.clear();
            task.retryCount = 0;
            task.skipDiskCheck = true;
            return true;
        }
    }
    return false;
}

void ImageDownloader::diskWorkerLoop() {
    tsnx_thread_pin_self(TSNX_CORE_WORK, TSNX_PRIO_IMAGE);
    while (running_.load() && !g_appExiting.load()) {
        ImageTask task;
        {
            std::unique_lock<std::mutex> dlock(diskMutex_);
            diskCv_.wait(dlock, [this]() {
                return !running_.load() || g_appExiting.load() || !diskTasks_.empty();
            });
            if (!running_.load() || g_appExiting.load()) break;
            if (diskTasks_.empty()) continue;

            // Pick the first still-valid task (inserted in priority order).
            bool got = false;
            while (!diskTasks_.empty()) {
                task = std::move(diskTasks_.front());
                diskTasks_.pop_front();
                if (task.token && *task.token) {
                    got = true;
                    break;
                }
            }
            if (!got) continue;
        }

        if (config::ConfigManager::instance().getCacheCoverThumbnails() &&
            !task.bypassCache && tryLoadDiskThumbnail(task)) {
            continue;
        }

        task.skipDiskCheck = true;
        enqueueNetworkTask(std::move(task));
    }
}

void ImageDownloader::workerLoop() {
    // Fetch + decode on the work core, off the UI core (see thread_cfg.h).
    tsnx_thread_pin_self(TSNX_CORE_WORK, TSNX_PRIO_IMAGE);
    net::HttpClient http;
    http.setKeepAlive(true);

    while (running_.load() && !g_appExiting.load()) {
        ImageTask task;
        bool hasTask = false;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            while (running_.load() && !g_appExiting.load()) {
                if (paused_.load() || tasks_.empty()) {
                    cv_.wait(lock, [this]() {
                        return !running_.load() || g_appExiting.load() ||
                               (!paused_.load() && !tasks_.empty());
                    });
                    if (!running_.load() || g_appExiting.load()) break;
                    if (paused_.load() || tasks_.empty()) continue;
                }

                // Limit concurrent HTTP cover fetches to 2 while a game download is active.
                if (activeHttpFetches_.load(std::memory_order_relaxed) >= 2) {
                    // The callback can lock the download queue. The Downloads
                    // view holds that queue when it enqueues cover requests, so
                    // do not hold the image queue while calling back into it.
                    lock.unlock();
                    const bool downloadActive = isDownloadActive();
                    lock.lock();

                    // The queue and worker state may have changed while unlocked.
                    if (!running_.load() || g_appExiting.load()) break;
                    if (paused_.load() || tasks_.empty()) continue;
                    if (downloadActive && activeHttpFetches_.load(std::memory_order_relaxed) >= 2) {
                        cv_.wait_for(lock, std::chrono::milliseconds(100));
                        continue;
                    }
                }

                if (needsSort_.exchange(false, std::memory_order_acq_rel)) {
                    reprioritizeQueueLocked();
                }

                auto earliestCooldown = std::chrono::steady_clock::time_point::max();
                bool foundExecutableTask = false;

                for (auto it = tasks_.begin(); it != tasks_.end(); ) {
                    if (!it->token || !*it->token) {
                        it = tasks_.erase(it);
                        continue;
                    }

                    std::string host = extractHost(it->url);
                    bool isHard = false;
                    std::chrono::steady_clock::time_point until;
                    if (!host.empty() && isHostInCooldown(host, isHard, until)) {
                        ImageTask cand = *it;
                        if (tryAdvanceFallback(cand)) {
                            task = std::move(cand);
                            tasks_.erase(it);
                            foundExecutableTask = true;
                            break;
                        }

                        if (isHard) {
                            // Host is confirmed dead/blocked (3+ consecutive fails, e.g. 90DNS).
                            // Discard with placeholder immediately so we don't stall the queue.
                            util::logLine("ImageDownloader: host " + host + " in hard cooldown, discarding " + it->url);
                            ImageTask deadTask = std::move(*it);
                            it = tasks_.erase(it);
                            setPlaceholderOnUi(deadTask);
                            continue;
                        }

                        // Soft cooldown (transient backoff, 2-3s, or rate limit).
                        // Keep this task in the queue and record when to wake up!
                        if (until < earliestCooldown) {
                            earliestCooldown = until;
                        }
                        ++it;
                        continue;
                    }

                    // Host is ready to fetch!
                    task = std::move(*it);
                    tasks_.erase(it);
                    foundExecutableTask = true;
                    break;
                }

                if (foundExecutableTask) {
                    hasTask = true;
                    break;
                }

                // If all remaining tasks in queue are in soft cooldown, wait until earliest cooldown expires or a new task arrives
                if (!tasks_.empty() && earliestCooldown != std::chrono::steady_clock::time_point::max()) {
                    cv_.wait_until(lock, earliestCooldown);
                } else if (tasks_.empty()) {
                    continue;
                }
            }
        }

        if (!hasTask || !running_.load() || g_appExiting.load()) {
            break;
        }

        if (!task.token || !*task.token) {
            util::logLine("ImageDownloader: task skipped (token invalidated) url=" + task.url);
            continue; // Skip invalidated task (card scrolled offscreen)
        }

        struct ActiveFetchGuard {
            std::atomic<size_t>& counter;
            std::condition_variable& cv;
            explicit ActiveFetchGuard(std::atomic<size_t>& c, std::condition_variable& v)
                : counter(c), cv(v) {
                counter.fetch_add(1, std::memory_order_relaxed);
            }
            ~ActiveFetchGuard() {
                counter.fetch_sub(1, std::memory_order_relaxed);
                cv.notify_one();
            }
        } fetchGuard(activeHttpFetches_, cv_);

        processTask(task, http);
    }
}

void ImageDownloader::processTask(ImageTask& task, net::HttpClient& http) {
    if (g_appExiting.load()) return;
    if (!task.token || !*task.token) return;

    const bool cacheEnabled = config::ConfigManager::instance().getCacheCoverThumbnails() && !task.bypassCache;
    const std::string& diskKey = task.diskCacheKey.empty() ? task.url : task.diskCacheKey;
    const std::string thumbPath = diskKey.empty() ? "" : getThumbnailCachePath(diskKey, task.fullSize);
    if (!task.skipDiskCheck && cacheEnabled && !thumbPath.empty() && tryLoadDiskThumbnail(task)) {
        return;
    }

    std::string host = extractHost(task.url);
    bool isHard = false;
    std::chrono::steady_clock::time_point until;
    if (!host.empty() && isHostInCooldown(host, isHard, until)) {
        if (tryAdvanceFallback(task)) {
            enqueueNetworkTask(std::move(task));
            return;
        }
        if (!isHard) {
            // Soft cooldown active: re-queue task so it is preserved and retried when cooldown passes!
            enqueueNetworkTask(std::move(task));
            return;
        }
        util::logLine("ImageDownloader: host " + host + " in hard cooldown, skipping network fetch for " + task.url);
        setPlaceholderOnUi(task);
        return;
    }

    bool dlActive = isDownloadActive();
    int timeoutSec = dlActive ? 8 : 6;

    http.setTimeout(timeoutSec);
    auto res = http.httpGet(task.url);

    if (g_appExiting.load()) return;

    if (res.status_code == 200 && !res.body.empty()) {
        if (!host.empty()) {
            markHostSuccess(host);
        }

        std::string bodyToDisplay = std::move(res.body);

        int dw = 0, dh = 0, dcomp = 0;
        stbi_uc* rgba = nullptr;

        // Always downscale catalog thumbnails (160x245) and crop 3D boxart to save GPU TextureCache
        // memory even when disk thumbnail caching is turned off.
        if (!task.fullSize || cacheEnabled) {
            int srcW = 0, srcH = 0, comp = 0;
            stbi_uc* decoded = stbi_load_from_memory(
                reinterpret_cast<const stbi_uc*>(bodyToDisplay.data()),
                static_cast<int>(bodyToDisplay.size()),
                &srcW, &srcH, &comp, 3
            );
            if (decoded) {
                // If it's a 3D box mock-up with side spine, crop the front artwork
                stbi_uc* sourcePixels = decoded;
                std::vector<uint8_t> croppedBuffer;
                int activeW = srcW;
                int activeH = srcH;

                if (srcW == 393 && srcH == 640) {
                    int cropX = 22;
                    int cropY = 24;
                    int cropW = 342;
                    int cropH = 594;

                    croppedBuffer.resize(cropW * cropH * 3);
                    for (int y = 0; y < cropH; ++y) {
                        const uint8_t* srcRow = decoded + ((cropY + y) * srcW + cropX) * 3;
                        uint8_t* dstRow = croppedBuffer.data() + (y * cropW) * 3;
                        std::memcpy(dstRow, srcRow, cropW * 3);
                    }
                    sourcePixels = croppedBuffer.data();
                    activeW = cropW;
                    activeH = cropH;
                }

                // Catalog cards draw covers at about 160x245. Detail views keep
                // the picture capped only so a huge upload can't eat GPU memory.
                const int maxW = task.fullSize ? 1280 : 160;
                const int maxH = task.fullSize ? 1280 : 245;
                float scale = std::min(static_cast<float>(maxW) / static_cast<float>(activeW),
                                       static_cast<float>(maxH) / static_cast<float>(activeH));
                int dstW = (scale < 1.0f) ? std::max(1, static_cast<int>(activeW * scale + 0.5f)) : activeW;
                int dstH = (scale < 1.0f) ? std::max(1, static_cast<int>(activeH * scale + 0.5f)) : activeH;

                std::vector<uint8_t> resizedData;
                const uint8_t* pixelData = nullptr;

                if (dstW < activeW || dstH < activeH) {
                    resizedData = resizeImageBilinear(sourcePixels, activeW, activeH, 3, dstW, dstH);
                    pixelData = resizedData.data();
                } else {
                    pixelData = sourcePixels;
                }

                if (cacheEnabled && !thumbPath.empty()) {
                    std::vector<uint8_t> thumbJpeg;
                    stbi_write_jpg_to_func(stbiWriteToVector, &thumbJpeg, dstW, dstH, 3, pixelData, task.fullSize ? 90 : 80);

                    if (!thumbJpeg.empty()) {
                        ensureParentDirectory(thumbPath);
                        const std::string tmpThumb = thumbPath + ".part";
                        std::ofstream out(tmpThumb, std::ios::binary | std::ios::trunc);
                        if (out.is_open()) {
                            out.write(reinterpret_cast<const char*>(thumbJpeg.data()), thumbJpeg.size());
                            out.close();
                            if (out) {
                                std::error_code ec;
                                std::filesystem::remove(thumbPath, ec);
                                std::filesystem::rename(tmpThumb, thumbPath, ec);
                                if (ec) std::filesystem::remove(tmpThumb, ec);
                            } else {
                                std::remove(tmpThumb.c_str());
                            }
                        }
                    }
                }

                // Directly convert RGB pixelData to RGBA without redundant JPEG decompression.
                dw = dstW;
                dh = dstH;
                rgba = static_cast<stbi_uc*>(malloc(dw * dh * 4));
                if (rgba) {
                    for (int i = 0; i < dw * dh; ++i) {
                        rgba[i * 4 + 0] = pixelData[i * 3 + 0];
                        rgba[i * 4 + 1] = pixelData[i * 3 + 1];
                        rgba[i * 4 + 2] = pixelData[i * 3 + 2];
                        rgba[i * 4 + 3] = 255;
                    }
                }
                stbi_image_free(decoded);
            }
        }

        perf::imageLoaded(msSince(task.enqueuedAt), false);
        if (!rgba) {
            rgba = stbi_load_from_memory(
                reinterpret_cast<const stbi_uc*>(bodyToDisplay.data()),
                static_cast<int>(bodyToDisplay.size()),
                &dw, &dh, &dcomp, 4
            );
        }

        uploadRgbaToImage(task, rgba, dw, dh);
    } else {
        const std::string bodySummary = util::summarizeHttpErrorBody(res.body);
        util::logLine("ImageDownloader: HTTP fetch failed, code=" + std::to_string(res.status_code) +
                      (bodySummary.empty() ? std::string() : (" (" + bodySummary + ")")) +
                      " url=" + task.url);
        if (res.status_code == 404 || res.status_code == 410) {
            notFoundCache_.insert(task.url);
        } else if (res.status_code == 429 || res.status_code == 503) {
            if (!host.empty()) {
                markHostRateLimited(host, parseRetryAfterSeconds(res.headers));
            }
        } else if (res.status_code == 0 && !host.empty()) {
            markHostFailed(host);
        }

        // Switch right away when another mirror/fallback host is available.
        if ((res.status_code == 0 || res.status_code == 429 || res.status_code == 503 ||
             res.status_code == 404 || res.status_code == 410) &&
            tryAdvanceFallback(task)) {
            if (!task.token || !*task.token) return;
            util::logLine("ImageDownloader: switching to fallback " + task.url);
            enqueueNetworkTask(std::move(task));
            return;
        }

        // If it was a network timeout / connection error (code == 0) and we haven't exhausted retries,
        // retry the task instead of giving up immediately (skip retrying known blocked hosts).
        if (res.status_code == 0 && !isKnownBlockedHost(host) && task.retryCount < 2) {
            task.retryCount++;
            util::logLine("ImageDownloader: transient error for " + task.url + ", will retry (attempt " +
                          std::to_string(task.retryCount) + "/2)");
            enqueueNetworkTask(std::move(task));
            return;
        }

        if (tryAdvanceFallback(task)) {
            if (!task.token || !*task.token) return;
            enqueueNetworkTask(std::move(task));
        } else {
            setPlaceholderOnUi(task);
        }
    }
}

} // namespace net
