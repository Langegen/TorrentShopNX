#include "image_downloader.h"
#include "http_client.h"
#include "http_body_summary.hpp"
#include "../catalog/catalog_fallback.hpp"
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
        pauseCount_.store(0, std::memory_order_release);
        focusPaused_.store(false, std::memory_order_release);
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
    int prev = 0;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (!running_.load()) return;
        prev = pauseCount_.fetch_add(1, std::memory_order_acq_rel);
    }
    {
        std::lock_guard<std::mutex> dlock(diskMutex_);
    }
    cv_.notify_all();
    diskCv_.notify_all();
    if (prev == 0) {
        util::logLine("ImageDownloader: paused");
    }
}

void ImageDownloader::resume() {
    int prev = 0;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (!running_.load()) return;
        prev = pauseCount_.load(std::memory_order_acquire);
        while (prev > 0 && !pauseCount_.compare_exchange_weak(prev, prev - 1, std::memory_order_acq_rel)) {
        }
    }
    {
        std::lock_guard<std::mutex> dlock(diskMutex_);
    }
    cv_.notify_all();
    diskCv_.notify_all();
    if (prev == 1) {
        util::logLine("ImageDownloader: resumed");
    }
}

void ImageDownloader::setFocusPaused(bool paused) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        const bool was = focusPaused_.exchange(paused, std::memory_order_acq_rel);
        changed = (was != paused);
        if (changed) {
            focusGen_.fetch_add(1, std::memory_order_acq_rel);
        }
    }
    if (!paused && changed) {
        hostCooldowns_.clear();
    }
    {
        std::lock_guard<std::mutex> dlock(diskMutex_);
    }
    cv_.notify_all();
    diskCv_.notify_all();
    if (changed) {
        util::logLine(paused ? "ImageDownloader: focus paused" : "ImageDownloader: focus resumed");
    }
}

void ImageDownloader::clearHostCooldowns() {
    hostCooldowns_.clear();
    cv_.notify_all();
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
    auto now = std::chrono::steady_clock::now();
    if (isKnownBlockedHost(host)) {
        isHardCooldown = true;
        until = now + std::chrono::hours(24);
        return true;
    }
    return hostCooldowns_.isInCooldown(host, now, isHardCooldown, until);
}

bool ImageDownloader::isHostInCooldown(const std::string& host) {
    bool isHard = false;
    std::chrono::steady_clock::time_point until;
    return isHostInCooldown(host, isHard, until);
}

void ImageDownloader::markHostFailed(const std::string& host) {
    if (host.empty()) return;
    auto res = hostCooldowns_.markFailed(host);
    util::logLine("ImageDownloader: marked host " + host + " in cooldown for " +
                  std::to_string(res.cooldownSec) + "s (consecutive fails=" + std::to_string(res.consecutiveFails) + ")");
}

void ImageDownloader::markHostRateLimited(const std::string& host, int retryAfterSec) {
    if (host.empty()) return;
    auto res = hostCooldowns_.markRateLimited(host, retryAfterSec);
    util::logLine("ImageDownloader: rate-limited host " + host + " for " +
                  std::to_string(res.first) + "s (count=" + std::to_string(res.second) + ")");
}

void ImageDownloader::markHostSuccess(const std::string& host) {
    hostCooldowns_.markSuccess(host);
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

    auto setPlaceholderOrClear = [&]() {
        if (placeholder.empty()) {
            img->clear();
        } else {
            img->setImageFromFile(placeholder);
        }
    };

    if (url.empty()) {
        setPlaceholderOrClear();
        return;
    }

    // Set placeholder on UI thread immediately without marking shared placeholder as freeable
    if (bypassCache) {
        setPlaceholderOrClear();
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
        setPlaceholderOrClear();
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
                placeholder = task.placeholder,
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
                if (img && !placeholder.empty()) {
                    img->setImageFromFile(placeholder);
                    img->setFreeTexture(false);
                }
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
            } else if (tex <= 0 && img && !placeholder.empty()) {
                img->setImageFromFile(placeholder);
                img->setFreeTexture(false);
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
    int infoW = 0, infoH = 0, infoComp = 0;
    if (!stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(cachedBody.data()),
                               static_cast<int>(cachedBody.size()),
                               &infoW, &infoH, &infoComp) ||
        !isImageDimensionsSafeToDecode(infoW, infoH)) {
        std::remove(thumbPath.c_str());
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

bool ImageDownloader::tryAdvanceFallback(ImageTask& task, int lastHttpStatus, bool requireDifferentHost) {
    const std::string currentHost = extractHost(task.url);
    for (auto it = task.fallbackUrls.begin(); it != task.fallbackUrls.end(); ) {
        const std::string& candidate = *it;
        if (candidate.empty() || candidate == task.url ||
            notFoundCache_.contains(candidate) ||
            shouldSkipFallbackForHttpStatus(task.url, lastHttpStatus, candidate)) {
            it = task.fallbackUrls.erase(it);
            continue;
        }
        const std::string fbHost = extractHost(candidate);
        const bool sameHost = (!fbHost.empty() && fbHost == currentHost);
        if (requireDifferentHost && sameHost) {
            ++it;
            continue;
        }
        if (!fbHost.empty() && !sameHost && isHostInCooldown(fbHost)) {
            ++it;
            continue;
        }
        std::string nextUrl = std::move(*it);
        task.fallbackUrls.erase(it);
        task.url = std::move(nextUrl);
        task.fallbackUrl = task.fallbackUrls.empty() ? std::string() : task.fallbackUrls.front();
        task.retryCount = 0;
        task.skipDiskCheck = true;
        return true;
    }
    if (task.fallbackUrls.empty() && !task.fallbackUrl.empty() && task.fallbackUrl != task.url &&
        !notFoundCache_.contains(task.fallbackUrl) &&
        !shouldSkipFallbackForHttpStatus(task.url, lastHttpStatus, task.fallbackUrl)) {
        const std::string fbHost = extractHost(task.fallbackUrl);
        const bool sameHost = (!fbHost.empty() && fbHost == currentHost);
        if (!(requireDifferentHost && sameHost) &&
            (fbHost.empty() || sameHost || !isHostInCooldown(fbHost))) {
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
                return !running_.load() || g_appExiting.load() ||
                       (!isPaused() && !diskTasks_.empty());
            });
            if (!running_.load() || g_appExiting.load()) break;
            if (isPaused() || diskTasks_.empty()) continue;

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
    http.setMaxResponseBytes(kMaxImagePayloadBytes);
    http.setCancelFlag(&focusPaused_);

    while (running_.load() && !g_appExiting.load()) {
        ImageTask task;
        bool hasTask = false;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            while (running_.load() && !g_appExiting.load()) {
                if (isPaused() || tasks_.empty()) {
                    cv_.wait(lock, [this]() {
                        return !running_.load() || g_appExiting.load() ||
                               (!isPaused() && !tasks_.empty());
                    });
                    if (!running_.load() || g_appExiting.load()) break;
                    if (isPaused() || tasks_.empty()) continue;
                }

                // Limit concurrent HTTP cover fetches to 2 while a game download is active.
                if (activeHttpFetches_.load(std::memory_order_relaxed) >= 2) {
                    // Never invoke an external callback while holding queueMutex_.
                    lock.unlock();
                    const bool downloadActive = isDownloadActive();
                    lock.lock();

                    if (!running_.load() || g_appExiting.load()) break;
                    if (isPaused() || tasks_.empty()) continue;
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
                        if (tryAdvanceFallback(cand, 0, true)) {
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
        if (tryAdvanceFallback(task, 0, true)) {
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
    int timeoutSec = task.fullSize ? (dlActive ? 20 : 15) : (dlActive ? 8 : 6);

    http.setTimeout(timeoutSec);
    const uint64_t focusGenBefore = focusGen_.load(std::memory_order_acquire);
    auto res = http.httpGet(task.url);

    if (g_appExiting.load()) return;

    if (focusPaused_.load(std::memory_order_acquire) ||
        focusGen_.load(std::memory_order_acquire) != focusGenBefore) {
        if (res.status_code != 200 || res.body.empty() ||
            focusPaused_.load(std::memory_order_acquire)) {
            if (task.token && *task.token) {
                enqueueNetworkTask(std::move(task));
            }
            return;
        }
    }

    if (res.status_code == 200 && !res.body.empty()) {
        std::string bodyToDisplay = std::move(res.body);

        int infoW = 0, infoH = 0, infoComp = 0;
        const bool infoOk = stbi_info_from_memory(
            reinterpret_cast<const stbi_uc*>(bodyToDisplay.data()),
            static_cast<int>(bodyToDisplay.size()),
            &infoW, &infoH, &infoComp
        ) != 0;
        if (!infoOk || !isImageDimensionsSafeToDecode(infoW, infoH)) {
            if (!infoOk) {
                const bool isGitHost = (host == "raw.githubusercontent.com" ||
                                        host == "fastly.jsdelivr.net" ||
                                        host == "cdn.jsdelivr.net");
                const bool isSymlink = isGitHost && isLikelyGitSymlinkPayload(bodyToDisplay);
                util::logLine("ImageDownloader: invalid image payload (HTTP 200, bytes=" +
                              std::to_string(bodyToDisplay.size()) +
                              (isSymlink ? ", git-symlink" : "") +
                              ") url=" + task.url);
                if (!host.empty() && shouldCooldownHostOnInvalidImagePayload(bodyToDisplay)) {
                    markHostFailed(host);
                }
                if (isSymlink) {
                    notFoundCache_.insert(task.url);
                    setPlaceholderOnUi(task);
                    return;
                }
            } else {
                util::logLine("ImageDownloader: skipping oversized image (" +
                              std::to_string(infoW) + "x" + std::to_string(infoH) +
                              ", bytes=" + std::to_string(bodyToDisplay.size()) + ") url=" + task.url);
            }
            notFoundCache_.insert(task.url);
            if (tryAdvanceFallback(task)) {
                if (!task.token || !*task.token) return;
                util::logLine("ImageDownloader: switching to fallback " + task.url);
                enqueueNetworkTask(std::move(task));
                return;
            }
            setPlaceholderOnUi(task);
            return;
        }

        int dw = 0, dh = 0, dcomp = 0;
        stbi_uc* rgba = nullptr;

        const bool isBox3d = (infoW == 393 && infoH == 640);
        const ImageTargetSize preTarget = computeImageTargetSize(
            isBox3d ? 342 : infoW,
            isBox3d ? 594 : infoH,
            task.fullSize
        );
        const bool needProcess = cacheEnabled || isBox3d || preTarget.needsResize;

        // Always downscale oversized images and crop 3D boxart to save GPU TextureCache
        // memory even when disk thumbnail caching is turned off.
        if (!needProcess) {
            rgba = stbi_load_from_memory(
                reinterpret_cast<const stbi_uc*>(bodyToDisplay.data()),
                static_cast<int>(bodyToDisplay.size()),
                &dw, &dh, &dcomp, 4
            );
            bodyToDisplay.clear();
            bodyToDisplay.shrink_to_fit();

            if (rgba && dw > 0 && dh > 0) {
                const ImageTargetSize target = computeImageTargetSize(dw, dh, task.fullSize);
                if (target.needsResize) {
                    std::vector<uint8_t> resizedData = resizeImageBilinear(rgba, dw, dh, 4, target.width, target.height);
                    stbi_image_free(rgba);
                    rgba = nullptr;
                    const size_t byteSize = static_cast<size_t>(target.width) * static_cast<size_t>(target.height) * 4;
                    stbi_uc* capped = static_cast<stbi_uc*>(malloc(byteSize));
                    if (capped) {
                        std::memcpy(capped, resizedData.data(), byteSize);
                        rgba = capped;
                        dw = target.width;
                        dh = target.height;
                    }
                }
            }
        } else {
            const int decCh = cacheEnabled ? 3 : ((infoComp == 2 || infoComp == 4) ? 4 : 3);
            int srcW = 0, srcH = 0, comp = 0;
            stbi_uc* decoded = stbi_load_from_memory(
                reinterpret_cast<const stbi_uc*>(bodyToDisplay.data()),
                static_cast<int>(bodyToDisplay.size()),
                &srcW, &srcH, &comp, decCh
            );
            bodyToDisplay.clear();
            bodyToDisplay.shrink_to_fit();

            if (decoded && isImageDimensionsSafeToDecode(srcW, srcH)) {
                // If it's a 3D box mock-up with side spine, crop the front artwork
                stbi_uc* sourcePixels = decoded;
                std::vector<uint8_t> croppedBuffer;
                int activeW = srcW;
                int activeH = srcH;

                if (srcW == 393 && srcH == 640) {
                    constexpr int cropX = 22;
                    constexpr int cropY = 24;
                    constexpr int cropW = 342;
                    constexpr int cropH = 594;

                    croppedBuffer.resize(static_cast<size_t>(cropW) * static_cast<size_t>(cropH) * static_cast<size_t>(decCh));
                    for (int y = 0; y < cropH; ++y) {
                        const uint8_t* srcRow = decoded + ((cropY + y) * srcW + cropX) * decCh;
                        uint8_t* dstRow = croppedBuffer.data() + (y * cropW) * decCh;
                        std::memcpy(dstRow, srcRow, static_cast<size_t>(cropW) * static_cast<size_t>(decCh));
                    }
                    sourcePixels = croppedBuffer.data();
                    activeW = cropW;
                    activeH = cropH;
                }

                const ImageTargetSize target = computeImageTargetSize(activeW, activeH, task.fullSize);
                const int dstW = target.width;
                const int dstH = target.height;

                std::vector<uint8_t> resizedData;
                const uint8_t* pixelData = sourcePixels;
                if (target.needsResize) {
                    resizedData = resizeImageBilinear(sourcePixels, activeW, activeH, decCh, dstW, dstH);
                    pixelData = resizedData.data();
                }

                if (cacheEnabled && !thumbPath.empty() && decCh == 3) {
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

                // Directly convert pixelData to RGBA without redundant decompression.
                dw = dstW;
                dh = dstH;
                const size_t pxCount = static_cast<size_t>(dw) * static_cast<size_t>(dh);
                rgba = static_cast<stbi_uc*>(malloc(pxCount * 4));
                if (rgba) {
                    if (decCh == 4) {
                        std::memcpy(rgba, pixelData, pxCount * 4);
                    } else {
                        for (size_t i = 0; i < pxCount; ++i) {
                            rgba[i * 4 + 0] = pixelData[i * 3 + 0];
                            rgba[i * 4 + 1] = pixelData[i * 3 + 1];
                            rgba[i * 4 + 2] = pixelData[i * 3 + 2];
                            rgba[i * 4 + 3] = 255;
                        }
                    }
                }
            }
            if (decoded) {
                stbi_image_free(decoded);
            }
        }

        if (rgba && dw > 0 && dh > 0) {
            if (!host.empty()) {
                markHostSuccess(host);
            }
            catalog::recordMirrorSuccess(task.url);
            perf::imageLoaded(msSince(task.enqueuedAt), false);
            uploadRgbaToImage(task, rgba, dw, dh);
        } else {
            if (rgba) stbi_image_free(rgba);
            util::logLine("ImageDownloader: decode failed (HTTP 200) url=" + task.url);
            notFoundCache_.insert(task.url);
            if (tryAdvanceFallback(task)) {
                if (!task.token || !*task.token) return;
                util::logLine("ImageDownloader: switching to fallback " + task.url);
                enqueueNetworkTask(std::move(task));
                return;
            }
            setPlaceholderOnUi(task);
        }
    } else {
        const std::string bodySummary = shouldSuppressImageErrorBody(res.status_code)
            ? std::string()
            : util::summarizeHttpErrorBody(res.body);
        util::logLine("ImageDownloader: HTTP fetch failed, code=" + std::to_string(res.status_code) +
                      (bodySummary.empty() ? std::string() : (" (" + bodySummary + ")")) +
                      " url=" + task.url);
        if (isPermanentImageHttpFailure(res.status_code)) {
            notFoundCache_.insert(task.url);
        } else if (res.status_code == 429 || res.status_code == 503) {
            if (!host.empty()) {
                markHostRateLimited(host, parseRetryAfterSeconds(res.headers));
            }
        } else if (res.status_code == 0 && !host.empty()) {
            markHostFailed(host);
        } else if (isHostLevelImageHttpFailure(res.status_code) && !host.empty()) {
            markHostFailed(host);
        }

        // Switch right away when another mirror/fallback host is available.
        const bool requireDifferentHost = (res.status_code == 0 || res.status_code == 429 ||
                                           res.status_code == 503 || isHostLevelImageHttpFailure(res.status_code));
        if ((shouldImmediatelyFallbackImageHttp(res.status_code) ||
             isHostLevelImageHttpFailure(res.status_code)) &&
            tryAdvanceFallback(task, res.status_code, requireDifferentHost)) {
            if (!task.token || !*task.token) return;
            util::logLine("ImageDownloader: switching to fallback " + task.url);
            enqueueNetworkTask(std::move(task));
            return;
        }

        // If it was a transient network error (code == 0) and we haven't exhausted retries,
        // retry the task instead of giving up immediately (skip known blocked hosts and DNS/SSL failures).
        if (res.status_code == 0 && !isKnownBlockedHost(host) &&
            !isNonTransientImageCurlError(res.curl_code) && task.retryCount < 2) {
            task.retryCount++;
            util::logLine("ImageDownloader: transient error for " + task.url + ", will retry (attempt " +
                          std::to_string(task.retryCount) + "/2)");
            enqueueNetworkTask(std::move(task));
            return;
        }

        if (tryAdvanceFallback(task, res.status_code, false)) {
            if (!task.token || !*task.token) return;
            enqueueNetworkTask(std::move(task));
        } else {
            setPlaceholderOnUi(task);
        }
    }
}

} // namespace net
