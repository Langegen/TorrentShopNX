#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <memory>
#include <chrono>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <future>

#include "../installer/stream_installer.h"
#include "../installer/hybrid_nsp_installer.h"
#include "../installer/PortInstallPlanner.hpp"
#include "../torrent/torrent_manager.h"
#include "../datasource/data_source_manager.h"
#include "../datasource/custom_engine_client.h"
#include "../utils/switch_utils.h"
#include "../utils/extraction_journal.h"
#include "hbp_update_handoff.hpp"
#include <set>

namespace download {

enum class DownloadState {
    Queued,
    Downloading,
    StreamPreparing,     // Новый: асинхронная подготовка стрима
    StreamInstalling,    // Новый: гибридная потоковая установка через NCM
    Installing,          // Совместимость: старый режим
    Completed,
    Cancelled,
    Failed,              // Новый: ошибка
    Paused
};

// Прогресс/результат фонового копирования не-игрового файла в downloads/.
// Поля, кроме written/total/failed/done, пишутся воркером ДО store() в атомарный
// флаг, поэтому их чтение из progress-треда корректно (happens-before).
struct FileDownloadState {
    std::atomic<unsigned long long> written{0};
    std::atomic<unsigned long long> total{0};
    std::atomic<bool> done{false};
    std::atomic<bool> failed{false};
    std::mutex msg_mutex;
    std::string stage_label;
    std::string error;
    std::string dest;              // итоговый путь на диске
    std::string hbp_ready_token;   // published only after a verified handoff is ready
    std::string result_key;        // ретро-игры: i18n-ключ итога ("готово в Tico", "установите в Vita3K")
    unsigned long long size = 0;   // размер исходного файла
};

// Прогресс многоэтапной автоматической установки хоумбрю портов
struct PortInstallProgressState {
    std::atomic<unsigned long long> written{0};
    std::atomic<unsigned long long> total{0};
    std::atomic<float> progress{0.0f};

    // Отдельный трекинг загрузки и распаковки/установки для портов
    std::atomic<unsigned long long> dl_written{0};
    std::atomic<unsigned long long> dl_total{0};
    std::atomic<float> dl_progress{0.0f};

    std::atomic<unsigned long long> inst_written{0};
    std::atomic<unsigned long long> inst_total{0};
    std::atomic<float> inst_progress{0.0f};

    std::atomic<bool> done{false};
    std::atomic<bool> failed{false};
    std::mutex msg_mutex;
    std::string error;
    std::string stage_label;
    std::string current_file;
    std::shared_ptr<installer::PortInstallPlan> resolved_plan;
    std::atomic<int> resolved_variant{-1};   // variant the worker actually installs
    std::string result_note;                 // shown after install (recipe note, "launch from hbmenu")
};

// What a port install already did. Survives "Retry" (finished stages are
// skipped); cancelling or removing the item rolls the created files back.
struct PortInstallResume {
    std::mutex mtx;
    util::ExtractionJournal journal;      // files and folders this install created
    std::vector<std::string> written;     // every file written (for the installed-port manifest)
    std::set<int> done_archives;          // first-volume indices fully extracted
    std::set<int> done_files;             // loose files fully copied
    std::set<int> done_forwarders;        // forwarder NSPs installed
    std::vector<uint64_t> forwarder_tids; // title IDs of installed forwarders
    std::set<std::string> partial_files;  // loose files this install started writing (may be resumed)
    int variant = -1;                     // stages above belong to this variant
};

struct DownloadItem {
    std::string title;
    std::string magnet;
    int forced_file_index = -1;
    std::string forced_stream_name;
    int torrent_id = -1;
    DownloadState state = DownloadState::Queued;

    // Queue order: the waiting item with the smallest value starts first.
    // Skipping a release or moving it up changes only this, never the item's
    // index in the queue (the UI and the progress thread keep indices).
    int64_t queue_seq = 0;
    bool restored_from_persistence = false;
    bool resume_requested = false;
    bool paused_by_battery = false;
    bool battery_pause_overridden = false;
    // The release was moved to the end of the queue because it was too slow.
    // A release is moved this way only once.
    bool slow_skipped = false;
    // The engine torrent was paused when the release was skipped; it is
    // resumed when the release starts again.
    bool torrent_parked = false;
    // Speed window of the slow-release check.
    std::chrono::steady_clock::time_point slow_window_at{};
    unsigned long long slow_window_bytes = 0;
    float progress = 0.0f;
    float install_progress = 0.0f;
    float download_speed_kbps = 0.0f;
    std::chrono::steady_clock::time_point speed_sample_at{};
    std::chrono::steady_clock::time_point start_time{};
    std::chrono::steady_clock::time_point finish_time{};
    int64_t elapsed_seconds = 0;
    int seeds = 0;
    int peers = 0;
    int known_peers = 0;
    int dht = 0;

    // Сохранение точных размеров загрузки и установки
    unsigned long long download_total_bytes = 0;
    unsigned long long bytes_downloaded = 0;
    bool stream_prep_eng_init = false;
    unsigned long long stream_prep_last_eng_bytes = 0;
    unsigned long long stream_raw_bytes = 0;

    // Гибридный инсталлятор (новый режим)
    std::shared_ptr<installer::HybridNspInstaller> hybrid_installer;
    std::string torrent_hash;  // Хеш торрента для DataSource
    bool sdk_mismatch = false;
    util::SdkVersion game_sdk;
    util::SdkVersion console_sdk;
    bool game_staged = false;
    bool game_stage_dispatched = false;
    int game_stage_file_index = -1;
    std::string game_stage_file_name;
    std::string game_stage_path;
    std::shared_ptr<FileDownloadState> game_stage_state;
    std::shared_ptr<std::future<void>> game_stage_worker;
    std::shared_ptr<datasource::IDataSource> game_stage_source;
    std::shared_ptr<datasource::IDataSource> game_install_source;
    std::chrono::steady_clock::time_point game_metadata_wait_started{};

    // Асинхронный зонд списка файлов (локальный движок). probeFiles() получает
    // метаданные (анонс + DHT, до десятков секунд), поэтому идёт в своём
    // потоке, а не под мьютексом очереди. Поток отсоединён и держит job сам,
    // так что удаление элемента из очереди его не ждёт.
    struct ProbeJob {
        std::atomic<bool> done{false};
        bool ok = false;
        std::vector<datasource::CustomEngineFileInfo> files;
        std::string error;
    };
    std::shared_ptr<ProbeJob> probe_job;
    std::chrono::steady_clock::time_point probe_retry_at{};

    // Асинхронный open
    std::shared_ptr<std::future<bool>> open_future;
    std::shared_ptr<std::future<bool>> start_future;
    std::shared_ptr<std::atomic<bool>> open_done;
    std::shared_ptr<std::atomic<bool>> open_success;
    std::shared_ptr<std::atomic<bool>> cancel_flag = std::make_shared<std::atomic<bool>>(false);

    // Старый streaming install (для совместимости)
    bool stream_ready = false;
    bool stream_done = false;
    std::string stream_name;
    unsigned long long install_total = 0;
    unsigned long long install_written = 0;
    float install_speed_kbps = 0.0f;
    std::chrono::steady_clock::time_point install_speed_sample_at{};
    unsigned long long last_install_written = 0;
    struct StreamFile {
        std::string path;
        uint64_t offset = 0;
    };
    std::vector<StreamFile> stream_files;
    size_t stream_index = 0;
    installer::StreamInstaller installer;
    bool preload_started = false;
    int preload_file_index = -1;
    std::string preload_stream_name;
    bool auto_hybrid_started = false;
    bool stream_consumer_started = false;
    uint64_t pump_offset = 0;
    int pump_zero_reads = 0;
    std::chrono::steady_clock::time_point pump_last_at{};

    // Сообщение об ошибке
    std::string error_message;

    std::string topic_id;
    std::string title_id;
    std::vector<int> selected_files;
    bool priorities_set = false;
    std::string cover_url;

    // Скачивание не-игрового файла (простое копирование файла в downloads/).
    // Состояние живёт в фоновом воркере; progress-тред
    // только опрашивает будущее и атомарный прогресс.
    bool file_dl_dispatched = false;
    std::shared_ptr<std::future<void>> file_dl_worker;
    std::shared_ptr<std::atomic<bool>> file_dl_cancel = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> file_dl_pause = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<FileDownloadState> file_dl_state;
    std::shared_ptr<datasource::IDataSource> file_dl_source;
    std::string file_dl_dest;   // итоговый путь (для логов/UI)
    unsigned long long dl_speed_last_bytes = 0;
    std::chrono::steady_clock::time_point dl_speed_last_at{};
    bool is_homebrew = false;   // Homebrew/порт: скачивается как файл(ы) в downloads/ без установки
    bool is_pc = false;         // ПК игра: скачивается в sdmc:/pc_games/<раздача>/
    bool no_install = false;    // Режим «Скачать без установки»: сохранение NSPs/NSZs на SD-карту
    std::optional<hbp::Candidate> hbp_update;
    std::string hbp_ready_token;
    bool resume_enabled = false; // Opt-in: save a complete package before install so the download can resume after exit
    std::string retro_console_id;
    std::string retro_result_key;   // i18n key of the finished retro download

    // Автоматическая установка портов хоумбрю
    bool is_port_auto_install = false;
    bool port_include_optional = false;   // also install the release's optional extras
    // Snapshot of the queued release, not the catalog at completion/resume time.
    std::string port_release_version;
    std::string port_release_hash;
    std::string port_variant_id;          // stable across recipe/variant reordering
    bool port_variant_requires_review = false; // restored queue lacks a stable choice
    std::shared_ptr<installer::PortInstallPlan> port_plan;
    int selected_variant_index = 0;
    std::string install_stage_label;
    std::string install_current_file;
    bool port_install_dispatched = false;
    std::shared_ptr<std::future<void>> port_install_worker;
    std::shared_ptr<std::atomic<bool>> port_install_cancel = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> port_install_pause = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<PortInstallProgressState> port_install_state;
    std::shared_ptr<datasource::IDataSource> port_install_source;
    std::shared_ptr<PortInstallResume> port_resume = std::make_shared<PortInstallResume>();

    // Группировка и классификация компонентов раздачи
    std::string group_id;
    std::string group_title;
    std::string component_label;
    std::string component_name;
    int component_type = 0; // 0: Base, 1: Update, 2: DLC, 3: Extra/Mod, 4: Port/HB
};

class DownloadManager {
public:
    DownloadManager();
    ~DownloadManager();

    size_t addToQueue(const std::string& title,
                      const std::string& magnet,
                      int forced_file_index = -1,
                      const std::string& forced_stream_name = "",
                      bool is_homebrew = false,
                      const std::string& retro_console_id = "",
                      bool is_pc = false,
                      bool no_install = false);
    size_t addPortInstall(const std::string& title,
                          const std::string& magnet,
                          std::shared_ptr<installer::PortInstallPlan> plan,
                          int variant_index,
                          bool with_optional = false);
    bool startDownload(size_t index);
    void startNextDownload();
    void trackProgress();
    void shutdown();
    bool cancelDownload(size_t index, bool preserve_game_stage = false);
    bool retryDownload(size_t index);
    bool deleteFromQueue(size_t index);
    bool pauseDownload(size_t index);
    bool resumeDownload(size_t index);

    // Stops the release of this item (all its files) and moves it to the end
    // of the queue; the next release starts. The stream install starts over
    // when the release's turn comes again.
    bool skipDownload(size_t index);
    // Moves the waiting release of this item to the front of the queue.
    bool downloadNext(size_t index);
    // The release can be skipped (port installs and finishing installs cannot).
    bool canSkip(size_t index) const;
    // Another release waits in the queue (there is something to switch to).
    bool hasOtherQueuedRelease(size_t index) const;
    bool getTorrentFiles(size_t index, std::vector<torrent::TorrentFileInfo>& out_files);
    bool setFileWanted(size_t index, int file_index, bool wanted);
    bool probeTorrentFiles(const std::string& magnet,
                           std::vector<torrent::TorrentFileInfo>& out_files,
                           std::string* out_error = nullptr);
    void cancelProbe();
    void refreshRemoteServer();
    bool hasActiveTransfers() const;

    /// Начать гибридную установку для указанного элемента очереди
    bool startHybridInstall(size_t index);

    /// Доступ к менеджеру источников данных
    datasource::DataSourceManager& dataSourceManager() { return ds_manager_; }

    std::recursive_mutex& queueMutex() const { return queue_mutex_; }
    const std::vector<DownloadItem>& queue() const { return queue_; }
    std::vector<DownloadItem>& queueMutable() { return queue_; }
    int activeTransfersCountFast() const {
        return active_transfers_count_.load(std::memory_order_relaxed);
    }
    void syncActiveTransfersCountLocked();

    using ProgressCallback = std::function<void()>;
    void setProgressCallback(ProgressCallback cb) { progress_callback_ = cb; }

private:
    struct StreamConsumer {
        int torrent_id = -1;
        std::shared_ptr<std::atomic<bool>> stop;
        std::thread worker;
    };

    // trackProgress() body, run under queue_mutex_. `list_refreshed`: the
    // engine torrent list was already polled (without the lock) this round.
    void trackProgressLocked(bool list_refreshed);
    // Starts the background probeFiles() for a local-engine item.
    void startLocalProbe(DownloadItem& item);
    bool startGameStage(size_t index, int file_index, const std::string& file_name, uint64_t file_size);

    void ensureStreamConsumer(DownloadItem& item);
    void stopStreamConsumer(int torrent_id);
    void stopAllStreamConsumers();

    // Не-игровые файлы: скачивание в downloads/ через локальный движок.
    void handleFileDownload(size_t index, const std::vector<torrent::TorrentInfo>& list,
                            std::chrono::steady_clock::time_point now);

    // Автоматическая многоэтапная установка портов хоумбрю
    void handlePortAutoInstall(size_t index, const std::vector<torrent::TorrentInfo>& list,
                               std::chrono::steady_clock::time_point now);

    // Moves the release of `index` behind every waiting item. Active items of
    // the release are stopped. `slow`: done by the slow-release check.
    bool requeueRelease(size_t index, bool slow);
    bool hasOtherActiveWork(size_t index = static_cast<size_t>(-1)) const;
    bool hasActiveSiblingTorrentHash(size_t skip_index, const std::string& hash) const;
    // Clears what a run left on the item so it can start again from the queue.
    void resetItemForQueue(DownloadItem& item);
    // Moves the active item's release to the end of the queue when the time
    // left is too long and another release waits.
    void checkSlowDownload(size_t index, std::chrono::steady_clock::time_point now);
    void checkBatteryAutoPause(std::chrono::steady_clock::time_point now);

    mutable std::recursive_mutex queue_mutex_;
    std::vector<DownloadItem> queue_;
    std::atomic<int> active_transfers_count_{0};
    int64_t next_queue_seq_ = 0;    // last value given to the back of the queue
    int64_t front_queue_seq_ = 0;   // last value given to the front of the queue
    std::unique_ptr<torrent::TorrentManager> torrent_;
    datasource::DataSourceManager ds_manager_;
    std::vector<torrent::TorrentInfo> last_torrent_list_;
    std::chrono::steady_clock::time_point last_torrent_list_poll_{};
    bool last_remote_server_reachable_ = true;
    std::chrono::steady_clock::time_point last_battery_check_{};
    std::chrono::steady_clock::time_point charger_connected_since_{};
    std::mutex stream_consumers_mtx_;
    std::vector<StreamConsumer> stream_consumers_;

    // Port workers that were cancelled: they finish on their own; the UI never
    // waits for them under queue_mutex_. A new install of the same torrent waits.
    struct RetiredWorker {
        std::string hash;
        std::shared_ptr<std::future<void>> future;
    };
    std::vector<RetiredWorker> retired_port_workers_;
    void retirePortWorker(DownloadItem& item);
    void reapRetiredWorkers();
    bool hasRetiredWorker(const std::string& hash);

    torrent::TorrentManager* getTorrent();
    bool isLocalBackend() const;
    void releaseRemoteTorrentIfUnneeded(size_t self_index, DownloadItem& item);

    std::thread progress_thread_;
    std::atomic<bool> progress_thread_running_{false};
    ProgressCallback progress_callback_ = nullptr;

    // Used to wake the progress thread early when an async open completes
    std::mutex progress_cv_mutex_;
    std::condition_variable progress_cv_;
    std::atomic<bool> has_open_pending_{false};  // true while any item is in StreamPreparing
    std::atomic<uint64_t> remote_probe_cancel_seq_{0};
    std::mutex remote_probe_mtx_;
    std::vector<std::weak_ptr<std::atomic<bool>>> remote_probe_cancels_;
};

int installFilePriority(const std::string& name);
uint64_t parseTitleIdFromFileName(const std::string& name);

} // namespace download
