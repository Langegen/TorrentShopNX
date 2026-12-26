#include "DownloadUiManager.hpp"
#include <fstream>
#include <algorithm>
#include <filesystem>
#include <cstdio>
#include <borealis.hpp>
#include <borealis/extern/nlohmann/json.hpp>
#include "../utils/log.h"
#include "../utils/perf_stats.h"
#include "../utils/app_paths.h"
#include "../utils/file_ops.h"
#include "../utils/string_utils.h"
#include "../download/game_stage_utils.h"
#include "../config/config.h"

#include <engine/engine.h>
#include "../net/image_downloader.h"
#include "../net/http_client.h"

namespace ui {

namespace {

using json = nlohmann::json;

const char* downloadStateName(download::DownloadState state) {
    switch (state) {
        case download::DownloadState::Queued: return "queued";
        case download::DownloadState::Downloading: return "downloading";
        case download::DownloadState::StreamPreparing: return "stream_preparing";
        case download::DownloadState::StreamInstalling: return "stream_installing";
        case download::DownloadState::Installing: return "installing";
        case download::DownloadState::Completed: return "completed";
        case download::DownloadState::Cancelled: return "cancelled";
        case download::DownloadState::Failed: return "failed";
        case download::DownloadState::Paused: return "paused";
    }
    return "queued";
}

download::DownloadState parseDownloadState(const std::string& state) {
    if (state == "paused") return download::DownloadState::Paused;
    if (state == "completed") return download::DownloadState::Completed;
    if (state == "cancelled") return download::DownloadState::Cancelled;
    if (state == "failed") return download::DownloadState::Failed;
    return download::DownloadState::Queued;
}

template <typename T>
T jsonValue(const json& object, const char* key, T fallback) {
    try {
        if (object.contains(key)) return object.at(key).get<T>();
    } catch (...) {}
    return fallback;
}

// File-copy progress can still be zero when the queue is saved. Keep the
// selected size separately and never infer a handoff from a path or topic ID.
void saveHandoff(json& saved, const download::DownloadItem& item) {
    if (!item.hbp_update) return;
    saved["hbp_update_size"] = item.hbp_update->size;
    if (item.state == download::DownloadState::Completed)
        saved["hbp_ready_token"] = item.hbp_ready_token;
}

void restoreHandoff(const json& saved, download::DownloadItem& item) {
    if (!saved.contains("hbp_update_size")) return;
    using State = download::DownloadState;
    namespace hbp = download::hbp;
    const auto patch = hbp::candidate(item.title_id, item.forced_stream_name,
                                     jsonValue<uint64_t>(saved, "hbp_update_size", 0));
    // Even an inconsistent record must not turn into an ordinary install.
    item.no_install = true;
    item.resume_enabled = false;
    item.hbp_update = patch;
    item.hbp_ready_token.clear();
    if (!patch || item.forced_file_index < 0 || item.selected_files.size() != 1 ||
        item.selected_files.front() != item.forced_file_index ||
        item.is_pc || item.is_homebrew || !item.retro_console_id.empty()) {
        item.hbp_update.emplace(); // invalid even on retry, never an ordinary download
        item.state = State::Failed;
        item.error_message = "app/hbp_handoff/invalid_selection"_i18n;
    } else if (item.state == State::Completed) {
        const auto token = jsonValue<std::string>(saved, "hbp_ready_token", "");
        if (hbp::lowerHex(token, 32) && item.file_dl_dest ==
            (std::filesystem::path(hbp::inbox) / token / patch->payload).string()) {
            item.hbp_ready_token = token; // Open still checks the request asynchronously.
            return;
        }
    } else if (item.state == State::Queued && jsonValue<std::string>(saved, "state", "") != "queued") {
        // A worker may have published before shutdown. Do not silently replay
        // an interrupted transfer as a second independent request.
        item.state = State::Failed;
        item.error_message = "app/hbp_handoff/no_request"_i18n;
    }
    item.file_dl_dest.clear();
}

} // namespace

void DownloadManager::init() {
    auto& cfg = config::ConfigManager::instance();
    // Before the first TorrServer request: the login goes with every one
    net::setServerAuth(cfg.getTorrServerUrl(), cfg.getTorrServerLogin(), cfg.getTorrServerPassword());
    impl_.dataSourceManager().setRemoteUrl(cfg.getTorrServerUrl());
    const std::string mode = cfg.getDataMode();
    if (mode == "local_client" || mode == "custom_engine") {
        impl_.dataSourceManager().setMode(datasource::DataSourceMode::CustomEngine);
    } else {
        impl_.dataSourceManager().setMode(datasource::DataSourceMode::Remote);
    }

    impl_.setProgressCallback([this]() {
        saveDownloads(/*force=*/false);
        triggerCallback();
    });

    net::ImageDownloader::instance().setActiveCheckFn([this]() {
        return impl_.activeTransfersCountFast() > 0;
    });

    // Load and restore previous downloads
    loadDownloads();
}

void DownloadManager::shutdown() {
    saveDownloads(/*force=*/true);
    impl_.shutdown();
    saveDownloads(/*force=*/true);
}

bool DownloadManager::hasActiveDownload(const std::string& topic_id, const std::string& magnet, int forced_file_index, const std::string& forced_stream_name) const {
    std::lock_guard<std::recursive_mutex> lock(const_cast<download::DownloadManager&>(impl_).queueMutex());
    std::string newHash;
    if (!magnet.empty()) {
        newHash = util::extractBtihHash(magnet);
    }

    for (const auto& item : impl_.queue()) {
        if (item.state == download::DownloadState::Completed ||
            item.state == download::DownloadState::Cancelled ||
            item.state == download::DownloadState::Failed) {
            continue;
        }

        // 1. Direct topic_id match (if non-empty)
        if (!topic_id.empty() && !item.topic_id.empty() && item.topic_id == topic_id) {
            return true;
        }

        // 2. Hash and file index / stream name match
        if (!newHash.empty()) {
            std::string itemHash = item.torrent_hash;
            if (itemHash.empty() && !item.magnet.empty()) {
                itemHash = util::extractBtihHash(item.magnet);
            }
            if (!itemHash.empty() && util::equalsIgnoreCase(newHash, itemHash)) {
                if (forced_file_index == -1 && item.forced_file_index == -1 &&
                    !forced_stream_name.empty() && !item.forced_stream_name.empty()) {
                    if (item.forced_stream_name == forced_stream_name) return true;
                    continue;
                }
                // If either is full torrent (forced_file_index == -1), or both target same file
                if (forced_file_index == -1 || item.forced_file_index == -1 || item.forced_file_index == forced_file_index) {
                    return true;
                }
            }
        }
    }
    return false;
}

void DownloadManager::addDownload(const Game& game, const std::vector<int>& selected_files, int forced_file_index, const std::string& forced_stream_name, const std::string& retro_console_id,
                                 const std::string& group_id, const std::string& group_title, const std::string& component_label, const std::string& component_name, int component_type,
                                 unsigned long long initial_file_size, bool no_install, bool resume_enabled, std::optional<download::hbp::Candidate> hbp_update) {
    if (hbp_update && (!no_install || resume_enabled || forced_file_index < 0 ||
                       selected_files.size() != 1 || selected_files.front() != forced_file_index ||
                       isHomebrewGame(game) || isPcGame(game) || !retro_console_id.empty())) {
        brls::Application::notify("app/hbp_handoff/invalid_selection"_i18n);
        return;
    }
    if (hasActiveDownload(game.topic_id, game.magnet, forced_file_index, forced_stream_name)) {
        util::logLine("download_ui: game " + game.title + " (topic_id=" + game.topic_id + ") is already in download queue, ignoring duplicate");
        brls::Application::notify("app/downloads/already_in_queue"_i18n);
        return;
    }

    size_t idx = 0;
    {
        const uint64_t lock_wait_start = perf::nowUs();
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        perf::LockTimer lock_timer(perf::LockSite::UiAdd, lock_wait_start);
        const bool is_pc = isPcGame(game);
        idx = impl_.addToQueue(game.title, game.magnet, forced_file_index, forced_stream_name, isHomebrewGame(game), retro_console_id, is_pc, no_install);

        auto& item = impl_.queueMutable()[idx];
        item.topic_id = game.topic_id;
        item.title_id = game.title_id;
        item.selected_files = selected_files;
        item.priorities_set = false;
        item.cover_url = game.cover;
        item.is_homebrew = isHomebrewGame(game);
        item.is_pc = is_pc;
        item.no_install = no_install;
        item.hbp_update = std::move(hbp_update);
        item.resume_enabled = resume_enabled;
        item.retro_console_id = retro_console_id;

        item.download_total_bytes = initial_file_size;
        item.install_total = initial_file_size;

        item.group_id = !group_id.empty() ? group_id : game.topic_id;
        item.group_title = !group_title.empty() ? group_title : cleanTitle(game.title);
        item.component_label = component_label;
        item.component_name = component_name;
        item.component_type = component_type;

        // Start the download immediately if no transfers are active
        if (!impl_.hasActiveTransfers()) {
            impl_.startDownload(idx);
        }

        util::logLine("download_ui: added game " + game.title + " (topic_id=" + game.topic_id + ") to download queue, is_homebrew=" + (item.is_homebrew ? "true" : "false") + ", no_install=" + (item.no_install ? "true" : "false") + ", retro=" + retro_console_id + ", group=" + item.group_id + ", size=" + std::to_string(initial_file_size));
    }
    saveDownloads();
}

void DownloadManager::addPortInstall(const Game& game, std::shared_ptr<installer::PortInstallPlan> plan, int variant_index,
                                     bool with_optional) {
    if (hasActiveDownload(game.topic_id, game.magnet, -1)) {
        util::logLine("download_ui: port install already in download queue for " + game.title + " (topic_id=" + game.topic_id + "), ignoring duplicate");
        brls::Application::notify("app/downloads/already_in_queue"_i18n);
        return;
    }

    size_t idx = 0;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        idx = impl_.addPortInstall(game.title, game.magnet, plan, variant_index, with_optional);

        auto& item = impl_.queueMutable()[idx];
        item.port_release_version = game.version;
        item.topic_id = game.topic_id;
        item.title_id = game.title_id;
        item.cover_url = game.cover;
        item.group_id = game.topic_id;
        item.group_title = cleanTitle(game.title);
        item.component_label = "OTH";
        item.component_name = cleanTitle(game.title);
        item.component_type = 4;

        if (plan && variant_index >= 0 && (size_t)variant_index < (size_t)plan->variants.size()) {
            // total_size already includes the variant's forwarder
            item.download_total_bytes = plan->variants[variant_index].total_size + (with_optional ? plan->optional_size : 0);
            item.install_total = item.download_total_bytes;
        }

        // Start the download immediately if no transfers are active
        if (!impl_.hasActiveTransfers()) {
            impl_.startDownload(idx);
        }

        util::logLine("download_ui: added port auto install for " + game.title + " (topic_id=" + game.topic_id + ") variant=" + std::to_string(variant_index) + " size=" + std::to_string(item.download_total_bytes));
    }
    saveDownloads();
}

bool DownloadManager::pauseDownload(const std::string& topic_id) {
    const std::string id = topic_id;
    bool ok = false;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        const auto& queue = impl_.queue();
        for (size_t i = 0; i < queue.size(); ++i) {
            if (queue[i].topic_id == id) {
                ok = impl_.pauseDownload(i);
                break;
            }
        }
    }
    if (ok) {
        saveDownloads(/*force=*/true);
        triggerCallback();
    }
    return ok;
}

bool DownloadManager::resumeDownload(const std::string& topic_id) {
    const std::string id = topic_id;
    bool ok = false;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        const auto& queue = impl_.queue();
        for (size_t i = 0; i < queue.size(); ++i) {
            if (queue[i].topic_id == id) {
                ok = impl_.resumeDownload(i);
                break;
            }
        }
    }
    if (ok) {
        saveDownloads(/*force=*/true);
        triggerCallback();
    }
    return ok;
}

bool DownloadManager::cancelDownload(const std::string& topic_id) {
    const std::string id = topic_id;
    bool ok = false;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        const auto& queue = impl_.queue();
        for (size_t i = 0; i < queue.size(); ++i) {
            if (queue[i].topic_id == id) {
                ok = impl_.cancelDownload(i);
                if (ok) {
                    util::logLine("download_ui: cancelled topic_id=" + id);
                    if (!impl_.hasActiveTransfers()) {
                        impl_.startNextDownload();
                    }
                }
                break;
            }
        }
    }
    if (ok) {
        saveDownloads(/*force=*/true);
        triggerCallback();
    }
    return ok;
}

bool DownloadManager::retryDownload(const std::string& topic_id) {
    const std::string id = topic_id;
    bool ok = false;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        const auto& queue = impl_.queue();
        for (size_t i = 0; i < queue.size(); ++i) {
            if (queue[i].topic_id == id) {
                ok = impl_.retryDownload(i);
                if (ok) {
                    util::logLine("download_ui: retried topic_id=" + id);
                }
                break;
            }
        }
    }
    if (ok) {
        saveDownloads(/*force=*/true);
        triggerCallback();
    }
    return ok;
}

bool DownloadManager::skipDownload(const std::string& topic_id) {
    const std::string id = topic_id;
    bool ok = false;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        const auto& queue = impl_.queue();
        for (size_t i = 0; i < queue.size(); ++i) {
            if (queue[i].topic_id == id) {
                ok = impl_.skipDownload(i);
                if (ok) {
                    util::logLine("download_ui: skipped topic_id=" + id);
                }
                break;
            }
        }
    }
    if (ok) {
        saveDownloads(/*force=*/true);
        triggerCallback();
    }
    return ok;
}

bool DownloadManager::downloadNext(const std::string& topic_id) {
    const std::string id = topic_id;
    bool ok = false;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        const auto& queue = impl_.queue();
        for (size_t i = 0; i < queue.size(); ++i) {
            if (queue[i].topic_id == id) {
                ok = impl_.downloadNext(i);
                break;
            }
        }
    }
    if (ok) {
        saveDownloads(/*force=*/true);
        triggerCallback();
    }
    return ok;
}

bool DownloadManager::deleteDownload(const std::string& topic_id) {
    const std::string id = topic_id;
    bool ok = false;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        const auto& queue = impl_.queue();
        for (size_t i = 0; i < queue.size(); ++i) {
            if (queue[i].topic_id == id) {
                impl_.deleteFromQueue(i);
                util::logLine("download_ui: deleted topic_id=" + id + " from queue");
                ok = true;
                break;
            }
        }
    }
    if (ok) {
        saveDownloads(/*force=*/true);
        triggerCallback();
    }
    return ok;
}

int DownloadManager::getActiveDownloadsCount() const {
    return impl_.activeTransfersCountFast();
}

bool DownloadManager::hasActiveDownloads() const {
    std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
    for (const auto& item : impl_.queue()) {
        if (item.state == download::DownloadState::Downloading ||
            item.state == download::DownloadState::StreamPreparing ||
            item.state == download::DownloadState::StreamInstalling ||
            item.state == download::DownloadState::Installing ||
            item.state == download::DownloadState::Queued) {
            return true;
        }
    }
    return false;
}

void DownloadManager::saveDownloads(bool force) {
    std::string snapshot;
    std::string structural_snapshot;
    {
        std::lock_guard<std::recursive_mutex> queue_lock(impl_.queueMutex());
        json root;
        root["version"] = 1;
        root["downloads"] = json::array();

        json structural_root;
        structural_root["version"] = 1;
        structural_root["downloads"] = json::array();

        std::vector<const download::DownloadItem*> ordered;
        ordered.reserve(impl_.queue().size());
        for (const auto& item : impl_.queue()) ordered.push_back(&item);
        std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b) {
            return a->queue_seq < b->queue_seq;
        });

        for (const auto* item : ordered) {
            unsigned long long saved_total = item->download_total_bytes;
            unsigned long long saved_bytes = item->bytes_downloaded;
            std::string saved_file_dest = item->file_dl_dest;
            if (item->game_stage_state) {
                const auto total = item->game_stage_state->total.load();
                if (total > 0) saved_total = total;
                saved_bytes = item->game_stage_state->written.load();
            } else if (item->file_dl_state) {
                const auto total = item->file_dl_state->total.load();
                if (total > 0) saved_total = total;
                saved_bytes = item->file_dl_state->written.load();
                if (saved_file_dest.empty()) {
                    std::lock_guard<std::mutex> st_lock(item->file_dl_state->msg_mutex);
                    if (!item->file_dl_state->dest.empty()) {
                        saved_file_dest = item->file_dl_state->dest;
                    }
                }
            }
            json saved = {
                {"title", item->title},
                {"magnet", item->magnet},
                {"forced_file_index", item->forced_file_index},
                {"forced_stream_name", item->forced_stream_name},
                {"state", downloadStateName(item->state)},
                {"queue_seq", item->queue_seq},
                {"topic_id", item->topic_id},
                {"title_id", item->title_id},
                {"selected_files", item->selected_files},
                {"cover_url", item->cover_url},
                {"group_id", item->group_id},
                {"group_title", item->group_title},
                {"component_label", item->component_label},
                {"component_name", item->component_name},
                {"component_type", item->component_type},
                {"download_total_bytes", saved_total},
                {"bytes_downloaded", saved_bytes},
                {"install_total", item->install_total},
                {"is_homebrew", item->is_homebrew},
                {"is_pc", item->is_pc},
                {"no_install", item->no_install},
                {"resume_enabled", item->resume_enabled},
                {"retro_console_id", item->retro_console_id},
                {"is_port_auto_install", item->is_port_auto_install},
                {"port_include_optional", item->port_include_optional},
                {"port_release_version", item->port_release_version},
                {"port_release_hash", item->port_release_hash},
                {"port_variant_id", item->port_variant_id},
                {"selected_variant_index", item->selected_variant_index},
                {"file_dl_dest", saved_file_dest},
                {"game_stage_file_index", item->game_stage_file_index},
                {"game_stage_file_name", item->game_stage_file_name},
                {"game_stage_path", item->game_stage_path},
                {"game_staged", item->game_staged},
                {"paused_by_battery", item->paused_by_battery},
                {"error_message", item->error_message}
            };
            saveHandoff(saved, *item);
            json structural = saved;
            structural["bytes_downloaded"] = 0;
            root["downloads"].push_back(std::move(saved));
            structural_root["downloads"].push_back(std::move(structural));
        }

        snapshot = root.dump(2);
        structural_snapshot = structural_root.dump();
    }

    std::lock_guard<std::mutex> persistence_lock(persistence_mutex_);
    const bool snapshot_changed = (snapshot != last_saved_downloads_);
    const bool structural_changed = (structural_snapshot != last_saved_structural_);
    const auto now = std::chrono::steady_clock::now();
    const bool has_prev_save = (last_progress_save_at_.time_since_epoch().count() != 0);
    const int64_t elapsed_seconds = has_prev_save
        ? std::chrono::duration_cast<std::chrono::seconds>(now - last_progress_save_at_).count()
        : 0;
    if (download::shouldThrottleProgressSave(
            force, snapshot_changed, structural_changed, has_prev_save, elapsed_seconds)) {
        return;
    }

    const std::string path = std::string(TSNX_DATA_DIR) + "/downloads.json";
    if (!util::safeCreateDirectories(TSNX_DATA_DIR)) {
        util::logLine("download_ui: cannot create download-state directory");
        return;
    }

    std::string write_err;
    if (!download::writeAtomicSnapshot(path, snapshot, &write_err)) {
        util::logLine("download_ui: " + write_err);
        return;
    }

    last_saved_downloads_ = std::move(snapshot);
    last_saved_structural_ = std::move(structural_snapshot);
    last_progress_save_at_ = now;
}

void DownloadManager::loadDownloads() {
    const std::string path = std::string(TSNX_DATA_DIR) + "/downloads.json";
    json root;
    const bool loaded = download::loadSnapshotWithFallback(
        path, std::string(TSNX_BASE_DIR) + "/downloads.json",
        [&](const std::string& candidate) -> bool {
            std::ifstream in(candidate, std::ios::binary);
            if (!in) return false;
            try {
                json parsed;
                in >> parsed;
                if (!parsed.is_object() || !parsed.contains("downloads") ||
                    !parsed["downloads"].is_array()) {
                    return false;
                }
                root = std::move(parsed);
                return true;
            } catch (const std::exception& e) {
                util::logLine("download_ui: ignoring invalid state file " + candidate + ": " + e.what());
                return false;
            }
        });
    if (!loaded) return;

    std::vector<json> saved_items;
    for (const auto& saved : root["downloads"]) {
        if (saved.is_object()) saved_items.push_back(saved);
    }
    std::stable_sort(saved_items.begin(), saved_items.end(), [](const json& a, const json& b) {
        return jsonValue<int64_t>(a, "queue_seq", 0) < jsonValue<int64_t>(b, "queue_seq", 0);
    });

    size_t restored = 0;
    {
        std::lock_guard<std::recursive_mutex> lock(impl_.queueMutex());
        for (const auto& saved : saved_items) {
            const std::string title = jsonValue<std::string>(saved, "title", "");
            const std::string magnet = jsonValue<std::string>(saved, "magnet", "");
            if (title.empty() || magnet.empty()) continue;

            const bool handoff = saved.contains("hbp_update_size");
            const bool is_port = !handoff && jsonValue<bool>(saved, "is_port_auto_install", false);
            const int forced_file_index = jsonValue<int>(saved, "forced_file_index", -1);
            const std::string forced_stream_name =
                jsonValue<std::string>(saved, "forced_stream_name", "");
            const bool is_homebrew = jsonValue<bool>(saved, "is_homebrew", false);
            const bool is_pc = jsonValue<bool>(saved, "is_pc", false);
            const bool no_install = handoff || jsonValue<bool>(saved, "no_install", false);
            const bool resume_enabled = jsonValue<bool>(saved, "resume_enabled", false);
            const std::string retro_console_id =
                jsonValue<std::string>(saved, "retro_console_id", "");
            const int variant = jsonValue<int>(saved, "selected_variant_index", 0);
            const bool with_optional = jsonValue<bool>(saved, "port_include_optional", false);

            size_t index = is_port
                ? impl_.addPortInstall(title, magnet, nullptr, variant, with_optional)
                : impl_.addToQueue(title, magnet, forced_file_index, forced_stream_name,
                                   is_homebrew, retro_console_id, is_pc, no_install);
            auto& item = impl_.queueMutable()[index];
            item.state = parseDownloadState(jsonValue<std::string>(saved, "state", "queued"));
            if (item.state != download::DownloadState::Paused &&
                item.state != download::DownloadState::Completed &&
                item.state != download::DownloadState::Cancelled &&
                item.state != download::DownloadState::Failed) {
                item.state = download::DownloadState::Queued;
            }
            item.restored_from_persistence = true;
            item.paused_by_battery = (item.state == download::DownloadState::Paused) &&
                                     jsonValue<bool>(saved, "paused_by_battery", false);
            item.topic_id = jsonValue<std::string>(saved, "topic_id", "");
            item.title_id = jsonValue<std::string>(saved, "title_id", "");
            item.cover_url = jsonValue<std::string>(saved, "cover_url", "");
            item.group_id = jsonValue<std::string>(saved, "group_id", "");
            item.group_title = jsonValue<std::string>(saved, "group_title", "");
            item.component_label = jsonValue<std::string>(saved, "component_label", "");
            item.component_name = jsonValue<std::string>(saved, "component_name", "");
            item.component_type = jsonValue<int>(saved, "component_type", 0);
            item.download_total_bytes =
                jsonValue<unsigned long long>(saved, "download_total_bytes", 0);
            item.bytes_downloaded =
                jsonValue<unsigned long long>(saved, "bytes_downloaded", 0);
            if (item.download_total_bytes > 0) {
                item.progress = std::clamp(
                    static_cast<float>(static_cast<double>(item.bytes_downloaded) /
                                       static_cast<double>(item.download_total_bytes)),
                    0.0f, 1.0f);
            }
            item.install_total = jsonValue<unsigned long long>(saved, "install_total", 0);
            item.error_message = jsonValue<std::string>(saved, "error_message", "");
            item.file_dl_dest = jsonValue<std::string>(saved, "file_dl_dest", "");
            item.is_port_auto_install = is_port;
            item.port_include_optional = with_optional;
            // Missing fields in old queue files stay unknown. Never infer the
            // installed version from today's catalog.
            item.port_release_version = jsonValue<std::string>(saved, "port_release_version", "");
            item.port_release_hash = jsonValue<std::string>(saved, "port_release_hash", "");
            item.port_variant_id = jsonValue<std::string>(saved, "port_variant_id", "");
            item.port_variant_requires_review = is_port && item.port_variant_id.empty();
            item.selected_variant_index = variant;
            item.resume_enabled = resume_enabled;

            try {
                if (saved.contains("selected_files") && saved["selected_files"].is_array()) {
                    item.selected_files = saved["selected_files"].get<std::vector<int>>();
                }
            } catch (...) {
                item.selected_files.clear();
            }

            restoreHandoff(saved, item);
            item.game_stage_file_index =
                jsonValue<int>(saved, "game_stage_file_index", -1);
            item.game_stage_file_name =
                jsonValue<std::string>(saved, "game_stage_file_name", "");
            item.preload_file_index = item.game_stage_file_index;
            item.preload_stream_name = item.game_stage_file_name;
            const std::string stage_path = handoff ? "" :
                jsonValue<std::string>(saved, "game_stage_path", "");

            if (item.state == download::DownloadState::Completed) {
                item.game_stage_path.clear();
                item.game_staged = false;
                if (item.download_total_bytes > 0) {
                    item.bytes_downloaded = item.download_total_bytes;
                }
                if (item.install_total == 0) item.install_total = item.download_total_bytes;
                item.install_written = item.install_total;
                item.progress = 1.0f;
                item.install_progress = 1.0f;
            } else if (download::isManagedStagePath(stage_path, TSNX_DATA_DIR)) {
                item.game_stage_path = stage_path;
                item.bytes_downloaded = 0;
                item.progress = 0.0f;
                std::error_code stage_ec;
                item.game_staged = item.download_total_bytes > 0 &&
                    std::filesystem::exists(stage_path, stage_ec) && !stage_ec &&
                    std::filesystem::file_size(stage_path, stage_ec) == item.download_total_bytes &&
                    !stage_ec;
                if (item.game_staged) {
                    item.bytes_downloaded = item.download_total_bytes;
                    item.progress = 1.0f;
                } else if (item.download_total_bytes > 0) {
                    const std::string part_path = stage_path + ".part";
                    stage_ec.clear();
                    if (std::filesystem::exists(part_path, stage_ec) && !stage_ec) {
                        uint64_t partial = std::filesystem::file_size(part_path, stage_ec);
                        if (!stage_ec && partial <= item.download_total_bytes) {
                            partial = download::gameStageResumeOffset(partial, item.download_total_bytes);
                            item.bytes_downloaded = partial;
                            item.progress = static_cast<float>(
                                static_cast<double>(partial) /
                                static_cast<double>(item.download_total_bytes));
                        }
                    }
                }
            } else if (!item.resume_enabled && !item.is_homebrew && !item.is_pc &&
                       !item.no_install && !item.is_port_auto_install &&
                       item.retro_console_id.empty() &&
                       (item.state == download::DownloadState::Queued ||
                        item.state == download::DownloadState::Paused)) {
                item.bytes_downloaded = 0;
                item.progress = 0.0f;
            }
            ++restored;
        }
        impl_.syncActiveTransfersCountLocked();
    }

    if (restored > 0) {
        util::logLine("download_ui: restored " + std::to_string(restored) + " download tasks");
        impl_.startNextDownload();
    }
}

} // namespace ui
