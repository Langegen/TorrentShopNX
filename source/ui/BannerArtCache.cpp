#include "BannerArtCache.hpp"

#include <borealis.hpp>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <list>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#ifdef __SWITCH__
#include <switch.h>
#endif

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <borealis/extern/nanovg/stb_image.h>
#pragma GCC diagnostic pop

namespace ui {

namespace {

constexpr size_t kMaxCachedTextures = 36;
constexpr size_t kMaxPendingPrewarmUploads = 4;

struct Waiter {
    std::shared_ptr<std::atomic<bool>> alive;
    std::function<void()> onReady;
};

struct DecodedBanner {
    std::string relPath;
    unsigned char* rgba = nullptr;
    int width = 0;
    int height = 0;
};

struct LruEntry {
    std::string key;
    BannerArtCache::TexInfo info;
};

// Bake a smooth horizontal alpha fade along the left edge so the artwork
// dissolves seamlessly into the banner gradient at any animation alpha.
void bakeLeftAlphaFade(unsigned char* rgba, int w, int h) {
    if (!rgba || w <= 1 || h <= 0) return;

    const float denom = static_cast<float>(std::max(1, w - 1));
    std::vector<float> colAlpha(static_cast<size_t>(w), 1.0f);
    for (int x = 0; x < w; ++x) {
        const float t = static_cast<float>(x) / denom;
        if (t <= 0.04f) {
            colAlpha[static_cast<size_t>(x)] = 0.0f;
        } else if (t < 0.44f) {
            const float u = (t - 0.04f) / 0.40f;
            colAlpha[static_cast<size_t>(x)] = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
        }
    }

    for (int y = 0; y < h; ++y) {
        unsigned char* row = rgba + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
        for (int x = 0; x < w; ++x) {
            const float s = colAlpha[static_cast<size_t>(x)];
            unsigned char* px = row + static_cast<size_t>(x) * 4;
            if (s <= 0.0f) {
                px[0] = 0;
                px[1] = 0;
                px[2] = 0;
                px[3] = 0;
            } else if (s < 1.0f) {
                px[3] = static_cast<unsigned char>(static_cast<float>(px[3]) * s + 0.5f);
            }
        }
    }
}

} // namespace

struct BannerArtCache::Impl {
    std::mutex mutex;
    std::condition_variable workerCv;
    std::condition_variable uploadCv;

    std::atomic<bool> stopping{false};
    std::atomic<bool> shutdownDone{false};
    std::thread worker;

    std::deque<std::string> highPrio;
    std::deque<std::string> lowPrio;
    std::unordered_set<std::string> inFlight;
    std::unordered_set<std::string> failedPaths;
    std::unordered_map<std::string, std::vector<Waiter>> waiters;

    std::deque<DecodedBanner> pendingPrewarmUploads;
    bool prewarmDrainScheduled = false;

    std::list<LruEntry> lruList;
    std::unordered_map<std::string, std::list<LruEntry>::iterator> lruMap;
};

BannerArtCache& BannerArtCache::instance() {
    static BannerArtCache inst;
    return inst;
}

BannerArtCache::BannerArtCache() : impl_(std::make_unique<Impl>()) {
    brls::Application::getExitEvent()->subscribe([this]() {
        shutdown();
    });
    impl_->worker = std::thread(&BannerArtCache::workerLoop, this);
}

BannerArtCache::~BannerArtCache() {
    shutdown();
}

void BannerArtCache::shutdown() {
    if (!impl_) return;
    if (impl_->shutdownDone.exchange(true)) return;

    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->stopping.store(true);
    }
    impl_->workerCv.notify_all();
    impl_->uploadCv.notify_all();

    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }

    std::deque<DecodedBanner> leftover;
    std::list<LruEntry> textures;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        leftover.swap(impl_->pendingPrewarmUploads);
        textures.swap(impl_->lruList);
        impl_->lruMap.clear();
        impl_->highPrio.clear();
        impl_->lowPrio.clear();
        impl_->inFlight.clear();
        impl_->waiters.clear();
    }

    for (auto& item : leftover) {
        if (item.rgba) stbi_image_free(item.rgba);
    }

    if (NVGcontext* vg = brls::Application::getNVGContext()) {
        for (const auto& entry : textures) {
            if (entry.info.handle > 0) {
                nvgDeleteImage(vg, entry.info.handle);
            }
        }
    }
}

BannerArtCache::TexInfo BannerArtCache::getTexture(const std::string& relPath) {
    if (relPath.empty() || !impl_ || impl_->stopping.load()) return {};
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto it = impl_->lruMap.find(relPath);
    if (it == impl_->lruMap.end()) return {};
    impl_->lruList.splice(impl_->lruList.begin(), impl_->lruList, it->second);
    return it->second->info;
}

void BannerArtCache::insertLruLocked(const std::string& relPath, int handle, int width, int height) {
    if (handle <= 0) return;

    auto existing = impl_->lruMap.find(relPath);
    if (existing != impl_->lruMap.end()) {
        if (existing->second->info.handle > 0 && existing->second->info.handle != handle) {
            if (NVGcontext* vg = brls::Application::getNVGContext()) {
                nvgDeleteImage(vg, existing->second->info.handle);
            }
        }
        existing->second->info = {handle, width, height};
        impl_->lruList.splice(impl_->lruList.begin(), impl_->lruList, existing->second);
        return;
    }

    while (impl_->lruList.size() >= kMaxCachedTextures) {
        auto last = std::prev(impl_->lruList.end());
        if (last->info.handle > 0) {
            if (NVGcontext* vg = brls::Application::getNVGContext()) {
                nvgDeleteImage(vg, last->info.handle);
            }
        }
        impl_->lruMap.erase(last->key);
        impl_->lruList.pop_back();
    }

    impl_->lruList.push_front(LruEntry{relPath, {handle, width, height}});
    impl_->lruMap[relPath] = impl_->lruList.begin();
}

void BannerArtCache::request(const std::string& relPath,
                             std::shared_ptr<std::atomic<bool>> alive,
                             std::function<void()> onReady) {
    if (relPath.empty() || !impl_ || impl_->stopping.load()) return;

    bool notifyNow = false;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->stopping.load()) return;

        auto it = impl_->lruMap.find(relPath);
        if (it != impl_->lruMap.end()) {
            impl_->lruList.splice(impl_->lruList.begin(), impl_->lruList, it->second);
            notifyNow = true;
        } else if (impl_->failedPaths.count(relPath)) {
            return;
        } else {
            if (onReady) {
                impl_->waiters[relPath].push_back(Waiter{std::move(alive), std::move(onReady)});
            }

            if (impl_->inFlight.count(relPath)) {
                // Promote from lowPrio to highPrio if still waiting in lowPrio
                auto lowIt = std::find(impl_->lowPrio.begin(), impl_->lowPrio.end(), relPath);
                if (lowIt != impl_->lowPrio.end()) {
                    impl_->lowPrio.erase(lowIt);
                    impl_->highPrio.push_front(relPath);
                }
            } else {
                impl_->inFlight.insert(relPath);
                impl_->highPrio.push_front(relPath);
            }
            impl_->workerCv.notify_one();
            return;
        }
    }

    if (notifyNow && onReady && (!alive || alive->load())) {
        onReady();
    }
}

void BannerArtCache::prewarm(const std::vector<std::string>& relPaths) {
    if (relPaths.empty() || !impl_ || impl_->stopping.load()) return;

    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->stopping.load()) return;

    bool added = false;
    for (const auto& path : relPaths) {
        if (path.empty()) continue;
        if (impl_->lruMap.count(path)) continue;
        if (impl_->failedPaths.count(path)) continue;
        if (impl_->inFlight.count(path)) continue;

        impl_->inFlight.insert(path);
        impl_->lowPrio.push_back(path);
        added = true;
    }

    if (added) {
        impl_->workerCv.notify_one();
    }
}

void BannerArtCache::schedulePrewarmDrainLocked() {
    if (impl_->prewarmDrainScheduled || impl_->stopping.load()) return;
    impl_->prewarmDrainScheduled = true;
    brls::sync([this]() {
        drainOnePrewarm();
    });
}

void BannerArtCache::drainOnePrewarm() {
    if (!impl_) return;

    DecodedBanner item;
    bool hasItem = false;
    bool moreRemaining = false;
    std::vector<Waiter> waiters;

    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->prewarmDrainScheduled = false;
        if (impl_->stopping.load()) return;

        if (!impl_->pendingPrewarmUploads.empty()) {
            item = std::move(impl_->pendingPrewarmUploads.front());
            impl_->pendingPrewarmUploads.pop_front();
            hasItem = true;
            moreRemaining = !impl_->pendingPrewarmUploads.empty();
            if (moreRemaining) {
                schedulePrewarmDrainLocked();
            }
        }
    }

    impl_->uploadCv.notify_one();
    if (!hasItem) return;

    if (item.rgba) {
        NVGcontext* vg = brls::Application::getNVGContext();
        int tex = 0;
        if (vg && !impl_->stopping.load()) {
            tex = nvgCreateImageRGBA(vg, item.width, item.height, 0, item.rgba);
        }
        stbi_image_free(item.rgba);
        item.rgba = nullptr;

        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->inFlight.erase(item.relPath);
        if (tex > 0 && !impl_->stopping.load()) {
            insertLruLocked(item.relPath, tex, item.width, item.height);
        } else {
            if (tex > 0 && vg) nvgDeleteImage(vg, tex);
            impl_->failedPaths.insert(item.relPath);
        }
        auto wIt = impl_->waiters.find(item.relPath);
        if (wIt != impl_->waiters.end()) {
            waiters.swap(wIt->second);
            impl_->waiters.erase(wIt);
        }
    }

    for (auto& w : waiters) {
        if ((!w.alive || w.alive->load()) && w.onReady) {
            w.onReady();
        }
    }
}

void BannerArtCache::workerLoop() {
#ifdef __SWITCH__
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);
#endif

    while (true) {
        std::string relPath;
        bool isHigh = false;

        {
            std::unique_lock<std::mutex> lock(impl_->mutex);
            impl_->workerCv.wait(lock, [this]() {
                return impl_->stopping.load() || !impl_->highPrio.empty() || !impl_->lowPrio.empty();
            });
            if (impl_->stopping.load()) break;

            if (!impl_->highPrio.empty()) {
                relPath = std::move(impl_->highPrio.front());
                impl_->highPrio.pop_front();
                isHigh = true;
            } else if (!impl_->lowPrio.empty()) {
                relPath = std::move(impl_->lowPrio.front());
                impl_->lowPrio.pop_front();
                isHigh = false;
            } else {
                continue;
            }

            if (impl_->lruMap.count(relPath)) {
                impl_->inFlight.erase(relPath);
                auto wIt = impl_->waiters.find(relPath);
                if (wIt != impl_->waiters.end()) {
                    auto waiters = std::move(wIt->second);
                    impl_->waiters.erase(wIt);
                    lock.unlock();
                    brls::sync([waiters = std::move(waiters)]() {
                        for (const auto& w : waiters) {
                            if ((!w.alive || w.alive->load()) && w.onReady) w.onReady();
                        }
                    });
                }
                continue;
            }
        }

        const std::string fullPath = std::string(BRLS_RESOURCES) + relPath;
        int w = 0, h = 0, comp = 0;
        unsigned char* rgba = stbi_load(fullPath.c_str(), &w, &h, &comp, 4);
        if (!rgba || w <= 0 || h <= 0) {
            if (rgba) stbi_image_free(rgba);
            std::vector<Waiter> droppedWaiters;
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->inFlight.erase(relPath);
                impl_->failedPaths.insert(relPath);
                auto wIt = impl_->waiters.find(relPath);
                if (wIt != impl_->waiters.end()) {
                    droppedWaiters.swap(wIt->second);
                    impl_->waiters.erase(wIt);
                }
            }
            continue;
        }

        bakeLeftAlphaFade(rgba, w, h);

        if (isHigh) {
            brls::sync([this, relPath, rgba, w, h]() {
                if (impl_->stopping.load()) {
                    stbi_image_free(rgba);
                    return;
                }
                NVGcontext* vg = brls::Application::getNVGContext();
                int tex = vg ? nvgCreateImageRGBA(vg, w, h, 0, rgba) : 0;
                stbi_image_free(rgba);

                std::vector<Waiter> waiters;
                {
                    std::lock_guard<std::mutex> lock(impl_->mutex);
                    impl_->inFlight.erase(relPath);
                    if (tex > 0 && !impl_->stopping.load()) {
                        insertLruLocked(relPath, tex, w, h);
                    } else {
                        if (tex > 0 && vg) nvgDeleteImage(vg, tex);
                        impl_->failedPaths.insert(relPath);
                    }
                    auto wIt = impl_->waiters.find(relPath);
                    if (wIt != impl_->waiters.end()) {
                        waiters.swap(wIt->second);
                        impl_->waiters.erase(wIt);
                    }
                }
                if (tex > 0) {
                    for (const auto& wt : waiters) {
                        if ((!wt.alive || wt.alive->load()) && wt.onReady) {
                            wt.onReady();
                        }
                    }
                }
            });
        } else {
            std::unique_lock<std::mutex> lock(impl_->mutex);
            impl_->uploadCv.wait(lock, [this]() {
                return impl_->stopping.load() ||
                       impl_->pendingPrewarmUploads.size() < kMaxPendingPrewarmUploads;
            });
            if (impl_->stopping.load()) {
                stbi_image_free(rgba);
                break;
            }
            impl_->pendingPrewarmUploads.push_back(DecodedBanner{relPath, rgba, w, h});
            schedulePrewarmDrainLocked();
        }
    }
}

} // namespace ui
