#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace torrent {

struct TorrentInfo {
    int id = -1;
    std::string name;
    std::string hash;  ///< Хеш торрента (для DataSource стриминга)
    float percent_done = 0.0f;
    float download_speed_kbps = 0.0f;
    unsigned long long loaded_size = 0;
    unsigned long long torrent_size = 0;
    unsigned long long bytes_received = 0;
    int seeds = 0;
    int peers = 0;
    int known_peers = 0;
    int dht = 0;
};

struct TorrentFileInfo {
    int index = -1;
    std::string name;
    unsigned long long size = 0;
    bool wanted = true;
};

class TorrentManager {
public:
    TorrentManager();
    ~TorrentManager();

    int addMagnet(const std::string& magnet);
    std::vector<TorrentInfo> getTorrentList();
    float getTorrentProgress(int id);
    bool pauseTorrent(int id);
    bool resumeTorrent(int id);
    bool cancelTorrent(int id);
    bool getStreamFiles(int id, std::vector<std::string>& out_paths, std::string& out_name);
    bool getTorrentFiles(int id, std::vector<TorrentFileInfo>& out_files);
    bool setFileWanted(int id, int file_index, bool wanted);
    bool preloadTorrentFile(int id, int file_index, const std::string& stream_name = "");
    size_t pumpStreamRead(int id, int file_index, uint64_t offset, size_t max_bytes, const std::string& stream_name = "");
    void setServerUrl(const std::string& url);
    void refreshReachability();
    bool isServerReachable() const { return server_reachable_.load(); }

    /// Получить хеш торрента по локальному ID (для DataSource стриминга)
    bool getTorrentHash(int id, std::string& out_hash);

    /// Удалить торрент с удалённого сервера по хешу
    bool removeTorrentByHash(const std::string& hash);

    /// Получить URL сервера TorrServer (для DataSourceManager)
    std::string getServerUrl() const;

    /// Разобрать JSON ответа TorrServer (/torrents action=get, /torrent/get и др.) в список файлов.
    static bool parseTorrentFilesJson(const std::string& body, std::vector<TorrentFileInfo>& out_files);

    /// Потокобезопасное получение списка файлов с удалённого TorrServer (с ожиданием метаданных и поддержкой отмены/паузы).
    static bool fetchFilesFromServer(const std::string& base_url,
                                     const std::string& magnet_or_hash,
                                     const std::string& known_hash,
                                     std::vector<TorrentFileInfo>& out_files,
                                     const std::atomic<bool>* cancel,
                                     const std::atomic<bool>* pause,
                                     int max_wait_sec,
                                     std::string* out_error = nullptr,
                                     bool add_if_missing = true);

private:
    struct TorrentRef {
        int local_id = -1;
        std::string remote_id;
    };

    void ensureDirs() const;
    void loadConfig();
    bool pingServer();
    bool pingServerUrl(const std::string& base_url) const;
    bool ensureReachableForRequest(const std::string& base_url, std::chrono::seconds min_retry_interval);
    int allocateLocalId();
    bool resolveRemoteId(int local_id, std::string& out_remote_id);

    std::string buildUrl(const std::string& path) const;

    bool addMagnetViaApi(const std::string& magnet, std::string& out_remote_id);
    bool removeViaApi(const std::string& remote_id);
    bool actionViaApi(const std::string& remote_id, const std::vector<std::string>& actions);
    bool getTorrentDetails(const std::string& remote_id, std::string& out_body);
    bool parseAndCacheList(const std::string& body, std::vector<TorrentInfo>& out_list);

    std::string config_dir_;
    std::string download_dir_;
    std::string config_file_;
    mutable std::mutex mutex_;
    std::string torrserver_url_;
    std::atomic<bool> server_reachable_{false};
    std::chrono::steady_clock::time_point last_ping_at_{};
    int next_local_id_ = 1;
    std::unordered_map<int, TorrentRef> refs_;
};

} // namespace torrent
