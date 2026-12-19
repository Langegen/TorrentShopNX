#include "hybrid_nsp_installer.h"
#include "installer_flow.h"
#include "ncm_installer.h"
#include "nexus_usb_client.h"
#include "ncz_parser.h"
#include "write_behind.h"
#include "ns_ext.h"
#include "../buffer/ring_buffer.h"
#include "../utils/log.h"
#include "../utils/switch_utils.h"
#include "../utils/nacp_text.h"
#include "../engine/thread_cfg.h"
#include "../ui/CompanionInstallDialog.hpp"
#include <borealis.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <thread>

#ifdef __SWITCH__
#include <switch.h>
#include <mutex>
// SHA-256 через аппаратный ARMv8 CE (libnx crypto) — mbedtls-путь был чисто
// программным и жег целое ядро на верификацию каждого NCA.
extern "C" {
#include <switch/crypto/sha256.h>
}
extern std::recursive_mutex g_switch_service_mutex;
#endif

namespace installer {

namespace {

uint32_t readLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

bool endsWithIcase(const std::string& value, const char* ext) {
    const size_t ext_len = std::strlen(ext);
    if (value.size() < ext_len) return false;

    const size_t offset = value.size() - ext_len;
    for (size_t i = 0; i < ext_len; ++i) {
        unsigned char a = static_cast<unsigned char>(value[offset + i]);
        unsigned char b = static_cast<unsigned char>(ext[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

} // namespace

// =============================================================================
// Размеры и константы
// =============================================================================
static constexpr size_t NSP_HEADER_READ_SIZE = 128 * 1024; // 128KB для заголовка
static constexpr size_t NSP_HEADER_PROBE_SIZE = 4 * 1024;  // 4KB для быстрого определения реального размера header
static constexpr size_t NSP_HEADER_MAX_SIZE  = 4 * 1024 * 1024; // защитный лимит для неадекватных header
static constexpr size_t LOCAL_STREAM_CHUNK_SIZE = 4 * 1024 * 1024; // Increased from 128KB to 4MB to prevent starvation
static constexpr size_t LOCAL_PREBUFFER_TARGET_SIZE = 24 * 1024 * 1024; // 24MB for fast responsive streaming start
// If the full prebuffer target never fills (slow/dead swarm), start installing
// with whatever has arrived after this long -- provided at least one byte is
// there. Without the timeout a slow wifi swarm that trickles below the
// target keeps the install stuck in the buffering phase forever.
static constexpr int LOCAL_PREBUFFER_TIMEOUT_MS = 30000;
static constexpr int LOCAL_HEADER_READ_TIMEOUT_MS = 180000;
static constexpr int LOCAL_HEADER_READ_LOG_MS = 5000;
static constexpr size_t MIN_BUFFER_SIZE = 16 * 1024 * 1024; // 16MB (smooth streaming buffer)
static constexpr size_t DEFAULT_CHUNK_SIZE = 4 * 1024 * 1024;  // 4MB chunk
#ifdef __SWITCH__
static constexpr size_t COLLECTOR_THREAD_STACK_SIZE = 0x20000; // 128KB
static constexpr size_t INSTALLER_THREAD_STACK_SIZE = 0x80000; // 512KB (was 256KB, increased to prevent stack overflow)
#endif

namespace {

size_t effectiveStreamingChunkSize(const datasource::IDataSource* source, size_t configured) {
    size_t chunk_size = configured == 0 ? DEFAULT_CHUNK_SIZE : configured;
    if (source && source->type() == datasource::SourceType::LocalInternal && chunk_size > LOCAL_STREAM_CHUNK_SIZE) {
        chunk_size = LOCAL_STREAM_CHUNK_SIZE;
    }
    return chunk_size;
}

// limitReadToPieceBoundary — УДАЛЕНО.
// Ранее обрезала запрос до границы куска, что гарантировало stall на каждой
// 8MB границе: коллектор читал хвост куска (например, 16936 байт), останавливался,
// затем ждал верификацию следующего куска.
// readPreparedFileRangeLocked в torrent_engine сам склеивает multi-piece reads.
// Читаем полный chunk_size=131072 не обращая внимания на границы.
inline size_t limitReadToPieceBoundary(const datasource::IDataSource* /*source*/,
                                       uint64_t /*offset*/,
                                       size_t requested) {
    return requested; // no-op: не обрезаем по границе куска
}

void sleepPrebufferPoll() {
#ifdef __SWITCH__
    svcSleepThread(100000000LL);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
#endif
}

} // namespace

// =============================================================================
// Обёртки для запуска потоков на Switch (libnx Thread)
// =============================================================================
#ifdef __SWITCH__
void collectorThreadEntry(void* arg) {
    auto* self = static_cast<HybridNspInstaller*>(arg);
    self->runGuarded(&HybridNspInstaller::collectorThreadFunc, "collector");
}

void installerThreadEntry(void* arg) {
    auto* self = static_cast<HybridNspInstaller*>(arg);
    self->runGuarded(&HybridNspInstaller::installerThreadFunc, "installer");
}
#endif

void HybridNspInstaller::runGuarded(void (HybridNspInstaller::*fn)(), const char* name) {
    try {
        (this->*fn)();
    } catch (const std::exception& e) {
        setError(std::string("internal error in ") + name + " thread: " + e.what());
    } catch (...) {
        setError(std::string("internal error in ") + name + " thread");
    }
}

// =============================================================================
// Конструктор / Деструктор
// =============================================================================

HybridNspInstaller::HybridNspInstaller()
    : ring_buffer_(0) {
}

HybridNspInstaller::~HybridNspInstaller() {
    cancel();

#ifdef __SWITCH__
    if (threads_started_) {
        threadWaitForExit(&collector_thread_);
        threadWaitForExit(&installer_thread_);
        threadClose(&collector_thread_);
        threadClose(&installer_thread_);
        threads_started_ = false;
    }
#else
    if (threads_started_) {
        if (collector_thread_.joinable()) collector_thread_.join();
        if (installer_thread_.joinable()) installer_thread_.join();
        threads_started_ = false;
    }
#endif
    ring_buffer_.clear();
    if (boost_held_.exchange(false)) {
        util::backgroundBoostEnd();
    }
}

void HybridNspInstaller::setSourceFileNameHint(const std::string& name) {
    is_xci_ = endsWithIcase(name, ".xci") || endsWithIcase(name, ".xcz");
}

// =============================================================================
// Определение оптимального размера буфера
// =============================================================================
size_t HybridNspInstaller::autoBufferSize() {
#ifdef __SWITCH__
    AppletType type = appletGetAppletType();
    if (type == AppletType_LibraryApplet || type == AppletType_OverlayApplet) {
        return 16 * 1024 * 1024; // 16MB для аплет-режима
    }
    // Application/Title Mode: 64MB is optimal for streaming without heap exhaustion
    return 64 * 1024 * 1024;
#else
    return 64 * 1024 * 1024;
#endif
}

// =============================================================================
// start() — точка входа
// =============================================================================
bool HybridNspInstaller::start(datasource::IDataSource* source, const InstallConfig& config) {
    if (!source) {
        setError("Data source is not set");
        return false;
    }

    source_ = source;
    config_ = config;

    size_t max_buf = autoBufferSize();
    if (config_.buffer_size > 0 && config_.buffer_size < max_buf) {
        max_buf = config_.buffer_size;
    }
    uint64_t file_sz = source_->totalSize();
    size_t buf_size = max_buf;
    if (file_sz > 0 && file_sz < max_buf) {
        size_t needed = static_cast<size_t>(file_sz) + 2 * 1024 * 1024;
        if (needed < 1024 * 1024) needed = 1024 * 1024;
        buf_size = std::min(max_buf, needed);
    }
    if (buf_size < 1024 * 1024) buf_size = 1024 * 1024;

    ring_buffer_.reinit(buf_size);
    if (ring_buffer_.capacity() == 0) {
        setError("Out of memory allocating streaming ring buffer");
        return false;
    }

    cancel_requested_ = false;
    bytes_downloaded_ = 0;
    download_total_bytes_.store(0);
    bytes_installed_  = 0;
    payload_consumed_ = 0;
    total_bytes_.store(0);
    current_nca_index_  = 0;
    current_nca_offset_ = 0;
    error_message_.clear();
    header_data_.clear();
    if (source_) {
        source_->setCancelFlag(&cancel_requested_);
    }

#ifdef __SWITCH__
    last_bytes_ = 0;
    last_time_  = armGetSystemTick();
#endif
    current_speed_kbps_ = 0;
    ticket_data_.clear();
    cert_data_.clear();

    util::logLine("hybrid: start install, buffer=" + std::to_string(ring_buffer_.capacity() / (1024*1024)) + "MB");

    // Фаза 1: Парсинг заголовка
    // Фаза 1: парсинг заголовка, фаза 2: плейсхолдеры, фаза 3: стриминг
    const bool ok = parseNspHeaderPhase() &&
                    createPlaceHoldersPhase() &&
                    startStreamingPhase();

    // The installer thread releases the stream when it ends. A failure before
    // it started (e.g. the header never arrived) left the shared engine
    // stream open, and every later install failed to open its stream until
    // the app was restarted.
    if (!ok && !threads_started_ && source_) {
        source_->notifyStreamingComplete(false);
    }
    return ok;
}

// =============================================================================
// Фаза 1: Парсинг заголовка
// =============================================================================
bool HybridNspInstaller::parseNspHeaderPhase() {
    state_ = InstallState::ParsingHeader;
    util::logLine("hybrid: phase 1 - parsing header");

    if (is_xci_) {
        uint64_t file_size = source_->totalSize();
        if (file_size == 0) {
            setError("Failed to get total size from DataSource for XCI parsing");
            return false;
        }

        if (!xci_header_.parse(source_, file_size)) {
            setError("Invalid XCI format (parse failed)");
            return false;
        }

        total_bytes_.store(0);
        download_total_bytes_.store(0);
        for (const auto& e : xci_header_.entries()) {
            total_bytes_.fetch_add(e.size);
            download_total_bytes_.fetch_add(e.size);
        }

        util::logLine("hybrid: XCI contains " + std::to_string(xci_header_.fileCount()) + " files"
                       + ", total size=" + std::to_string(total_bytes_.load() / (1024*1024)) + "MB"
                       + ", ticket=" + std::string(xci_header_.hasTicket() ? "yes" : "no"));
        source_->notifyInstallInfoParsed(xci_header_.getInitialStreamPos(),
                                         effectiveStreamingChunkSize(source_, config_.chunk_size));
        return true;
    }

    auto read_header_range = [this](uint64_t offset, uint8_t* dst, size_t size, const char* label) -> size_t {
        if (!source_ || size == 0) {
            return 0;
        }

        const bool retry_transient_timeout = source_->type() == datasource::SourceType::LocalInternal;
        size_t total = 0;
        const auto start = std::chrono::steady_clock::now();
        auto last_log = start;

        while (total < size && !cancel_requested_ && !hasError()) {
            size_t read = source_->read(offset + total, dst + total, size - total);
            if (read > 0) {
                total += read;
                continue;
            }

            if (!retry_transient_timeout) {
                break;
            }

            const auto now = std::chrono::steady_clock::now();
            const auto waited_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
            if (waited_ms >= LOCAL_HEADER_READ_TIMEOUT_MS) {
                break;
            }

            const auto log_wait_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_log).count();
            if (log_wait_ms >= LOCAL_HEADER_READ_LOG_MS) {
                util::logLine("hybrid: waiting local NSP header " + std::string(label ? label : "read") +
                              " got=" + std::to_string(total) +
                              " need=" + std::to_string(size) +
                              " waited_ms=" + std::to_string(waited_ms));
                last_log = now;
            }
            sleepPrebufferPoll();
        }

        return total;
    };

    header_data_.resize(NSP_HEADER_PROBE_SIZE);
    size_t read = read_header_range(0, header_data_.data(), NSP_HEADER_PROBE_SIZE, "probe");

    if (read < 0x10) {
        setError("Failed to read NSP header (" + std::to_string(read) + " bytes read)");
        return false;
    }
    header_data_.resize(read);

    if (std::memcmp(header_data_.data(), "PFS0", 4) != 0) {
        setError("Invalid NSP format (PFS0 magic not found)");
        return false;
    }

    const uint32_t file_count = readLe32(header_data_.data() + 4);
    const uint32_t string_table_size = readLe32(header_data_.data() + 8);
    const size_t required_header_size =
        0x10u + static_cast<size_t>(file_count) * 0x18u + static_cast<size_t>(string_table_size);

    util::logLine("hybrid: NSP header probe read=" + std::to_string(read) +
                  " need=" + std::to_string(required_header_size) +
                  " files=" + std::to_string(file_count));

    if (required_header_size == 0 || required_header_size > NSP_HEADER_MAX_SIZE) {
        setError("Invalid NSP header size (" + std::to_string(required_header_size) + ")");
        return false;
    }

    if (header_data_.size() < required_header_size) {
        const size_t current_size = header_data_.size();
        header_data_.resize(required_header_size);
        size_t extra_read = read_header_range(current_size, header_data_.data() + current_size,
                                              required_header_size - current_size, "full");
        if (current_size + extra_read < required_header_size) {
            setError("Failed to read full NSP header");
            return false;
        }
    } else {
        header_data_.resize(required_header_size);
    }

    if (!nsp_header_.parse(header_data_.data(), header_data_.size())) {
        setError("Failed to parse full NSP header");
        return false;
    }

    if (nsp_header_.dataRegionOffset() != required_header_size) {
        util::logLine("hybrid: NSP header size mismatch parsed=" +
                      std::to_string(nsp_header_.dataRegionOffset()) +
                      " computed=" + std::to_string(required_header_size));
    }

    total_bytes_.store(0);
    download_total_bytes_.store(0);
    for (const auto& e : nsp_header_.entries()) {
        total_bytes_.fetch_add(e.size);
        download_total_bytes_.fetch_add(e.size);
    }

    util::logLine("hybrid: NSP contains " + std::to_string(nsp_header_.fileCount()) + " files"
                   + ", total size=" + std::to_string(total_bytes_.load() / (1024*1024)) + "MB"
                   + ", ticket=" + std::string(nsp_header_.hasTicket() ? "yes" : "no"));
    for (const auto& e : nsp_header_.entries()) {
        util::logLine("hybrid: nsp file " + e.name + " size=" + std::to_string(e.size) +
                      " type=" + std::to_string(static_cast<int>(e.type)));
    }

    source_->notifyInstallInfoParsed(nsp_header_.dataRegionOffset(),
                                     effectiveStreamingChunkSize(source_, config_.chunk_size));

    return true;
}

// =============================================================================
// Фаза 2: Создание NCM-плейсхолдеров
// =============================================================================
bool HybridNspInstaller::createPlaceHoldersPhase() {
    state_ = InstallState::CreatingPlaceHolders;
    util::logLine("hybrid: phase 2 - creating placeholders");

#ifdef __SWITCH__
    StorageTarget target = config_.storage_target;
    if (target == StorageTarget::SdCard && config_.storage == NcmStorageId_BuiltInUser) {
        target = StorageTarget::Nand;
    }
    if (!ncm_.begin(target, config_.usb_generation)) {
        setError(ncm_.lastError().empty() ? "Failed to initialize NCM" : ncm_.lastError());
        return false;
    }

    const auto& entries = is_xci_ ? xci_header_.entries() : nsp_header_.entries();
    for (const auto& e : entries) {
        if (cancel_requested_) {
            setError("Cancelled by user");
            return false;
        }

        if (e.type == NspEntryType::Nca || e.type == NspEntryType::CnmtNca) {
            NcmContentId id = e.content_id;
            bool is_ncz = (e.name.find(".ncz") != std::string::npos);

            // Если это NCZ, мы не знаем распакованный размер до начала чтения файла.
            // Поэтому создадим placeholder прямо перед записью в Thread B.
            if (is_ncz) {
                util::logLine("installer: skipping placeholder creation for NCZ (will create later): " + e.name);
                continue;
            }

            if (!ncm_.createPlaceHolder(id, e.size)) {
                setError("Failed to create placeholder for " + e.name);
                return false;
            }
            util::logLine("ncm: placeholder created for " + e.name);
        }
    }
#else
    util::logLine("hybrid: (host) skipping placeholder creation");
#endif

    return true;
}

// =============================================================================
// Фаза 3: Запуск двухпоточного стриминга
// =============================================================================
bool HybridNspInstaller::startStreamingPhase() {
    state_ = InstallState::Streaming;
    util::logLine("hybrid: phase 3 - starting Collector + Installer threads");

    ring_buffer_.reset();

#ifdef __SWITCH__
    // Collector (pulls torrent data into the ring buffer): work core, not the
    // UI core. It used to run on core 0 at 0x20 -- above the UI thread.
    Result rc = threadCreate(&collector_thread_, collectorThreadEntry, this,
                              nullptr, COLLECTOR_THREAD_STACK_SIZE,
                              TSNX_THREAD_ARGS(TSNX_CORE_WORK, TSNX_PRIO_COLLECTOR));
    if (R_FAILED(rc)) {
        setError("Failed to create Collector thread, rc=" + std::to_string(rc));
        return false;
    }

    // Decompression/Installer thread: lowest priority on the work core
    rc = threadCreate(&installer_thread_, installerThreadEntry, this,
                       nullptr, INSTALLER_THREAD_STACK_SIZE,
                       TSNX_THREAD_ARGS(TSNX_CORE_WORK, 0x30));
    if (R_FAILED(rc)) {
        setError("Failed to create Installer thread, rc=" + std::to_string(rc));
        threadClose(&collector_thread_);
        return false;
    }

    rc = threadStart(&collector_thread_);
    if (R_FAILED(rc)) {
        setError("Failed to start Collector thread, rc=" + std::to_string(rc));
        threadClose(&collector_thread_);
        threadClose(&installer_thread_);
        return false;
    }

    rc = threadStart(&installer_thread_);
    if (R_FAILED(rc)) {
        setError("Failed to start Installer thread, rc=" + std::to_string(rc));
        cancel_requested_ = true;
        ring_buffer_.setEof();
        threadWaitForExit(&collector_thread_);
        threadClose(&collector_thread_);
        threadClose(&installer_thread_);
        return false;
    }

    threads_started_ = true;
    // The transfer is now running: enable sleep inhibition and allow 1785 MHz CPU boost
    // while UI is idle or screen is off (releasing to 1020 MHz on input for 60 FPS UI).
    if (!boost_held_.exchange(true)) {
        util::backgroundBoostBegin();
    }
    util::logLine("hybrid: both threads started");
#else
    // На хосте — запуск через std::thread
    threads_started_ = true;
    collector_thread_ = std::thread(&HybridNspInstaller::runGuarded, this,
                                    &HybridNspInstaller::collectorThreadFunc, "collector");
    installer_thread_ = std::thread(&HybridNspInstaller::runGuarded, this,
                                    &HybridNspInstaller::installerThreadFunc, "installer");
#endif

    return true;
}

// =============================================================================
// Thread A: Collector — DataSource → RingBuffer
// =============================================================================
void HybridNspInstaller::collectorThreadFunc() {
    util::logLine("collector: start");

    uint64_t data_offset = is_xci_ ? xci_header_.getInitialStreamPos() : nsp_header_.dataRegionOffset();
    uint64_t current_offset = data_offset;

    uint64_t data_end = data_offset;
    const auto& entries = is_xci_ ? xci_header_.entries() : nsp_header_.entries();
    for (const auto& e : entries) {
        uint64_t file_end = data_offset + e.offset + e.size;
        if (file_end > data_end) data_end = file_end;
    }

    const size_t chunk_size = effectiveStreamingChunkSize(source_, config_.chunk_size);
    const bool allow_partial_progress =
        source_ && source_->type() == datasource::SourceType::LocalInternal;
    if (source_) {
        util::logLine("collector: source_type=" + std::to_string(static_cast<int>(source_->type())) +
                      " chunk_size=" + std::to_string(chunk_size));
    }
    if (source_ && source_->type() == datasource::SourceType::LocalInternal) {
        util::logLine("collector: local chunk size=" + std::to_string(chunk_size));
    }
    std::vector<uint8_t> chunk_buf(chunk_size);

    int retry_count = 0;
    const int max_retries = 240; // 240 * 500ms = 120s patience for large 16MB pieces or slow swarms
    const uint64_t partial_log_interval = 16ULL * 1024ULL * 1024ULL;
    const size_t min_coalesce_size = (chunk_size >= 1024 * 1024) ? (1024 * 1024) : chunk_size;
    uint64_t next_partial_log_offset = data_offset;
    auto last_collector_stats_at = std::chrono::steady_clock::now();
    uint64_t last_collector_stats_bytes = 0;
    auto logCollectorStats = [&]() {
        const auto now = std::chrono::steady_clock::now();
        const double elapsed =
            std::chrono::duration<double>(now - last_collector_stats_at).count();
        if (elapsed < 10.0) {
            return;
        }

        const uint64_t downloaded = bytes_downloaded_.load();
        const uint64_t delta = downloaded >= last_collector_stats_bytes
            ? downloaded - last_collector_stats_bytes
            : 0;
        const double speed_kbps = elapsed > 0.0
            ? static_cast<double>(delta) / 1024.0 / elapsed
            : 0.0;
        util::logLine("collector: stats downloaded=" + std::to_string(downloaded) +
                      " speed=" + std::to_string(static_cast<int>(speed_kbps)) + "KB/s" +
                      " rb_avail=" + std::to_string(ring_buffer_.available()) +
                      " rb_free=" + std::to_string(ring_buffer_.freeSpace()) +
                      " rb_cap=" + std::to_string(ring_buffer_.capacity()));
        last_collector_stats_at = now;
        last_collector_stats_bytes = downloaded;
    };

    while (current_offset < data_end && !cancel_requested_.load() && !g_appExiting.load() && !hasError()) {
        size_t to_read_total = static_cast<size_t>(
            std::min(static_cast<uint64_t>(chunk_size), data_end - current_offset));
        to_read_total = limitReadToPieceBoundary(source_, current_offset, to_read_total);

        size_t accumulated = 0;
        while (accumulated < to_read_total && !cancel_requested_.load() && !g_appExiting.load() && !hasError()) {
            size_t req = to_read_total - accumulated;
            size_t read = source_->read(current_offset + accumulated, chunk_buf.data() + accumulated, req);
            if (cancel_requested_.load() || g_appExiting.load() || hasError()) break;

            if (read > 0) {
                accumulated += read;
                retry_count = 0;
                if (!allow_partial_progress) {
                    if (accumulated >= to_read_total) break;
                    continue;
                }
                // For local torrent streaming, flush when we reach min_coalesce_size or complete chunk
                if (accumulated >= min_coalesce_size || accumulated >= to_read_total || current_offset + accumulated >= data_end) {
                    break;
                }
                continue;
            }

            // read == 0
            if (accumulated > 0) {
                // Flush accumulated data so far to RingBuffer
                break;
            }

            // No data accumulated and read == 0 -> retry logic
            if (is_paused_.load()) {
                retry_count = 0;
#ifdef __SWITCH__
                svcSleepThread(100000000LL); // 100ms
#else
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
#endif
                continue;
            }

            ++retry_count;
            if (retry_count >= max_retries) {
                util::logLine("collector: retry limit reached at offset="
                               + std::to_string(current_offset)
                               + " requested=" + std::to_string(to_read_total)
                               + " got=0");
                break;
            }
            if (retry_count == 1 || (retry_count % 10) == 0) {
                util::logLine("collector: retry " + std::to_string(retry_count)
                               + "/" + std::to_string(max_retries)
                               + " offset=" + std::to_string(current_offset));
            }
#ifdef __SWITCH__
            svcSleepThread(500000000LL); // 500ms
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
#endif
        }

        if (cancel_requested_.load() || g_appExiting.load()) break;
        if (accumulated == 0) {
            break;
        }

        if (accumulated < to_read_total && allow_partial_progress) {
            if (current_offset >= next_partial_log_offset) {
                util::logLine("collector: partial read advance offset=" + std::to_string(current_offset) +
                               " requested=" + std::to_string(to_read_total) +
                               " got=" + std::to_string(accumulated));
                next_partial_log_offset = current_offset + partial_log_interval;
            }
        }

        retry_count = 0;
        ring_buffer_.write(chunk_buf.data(), accumulated);
        current_offset += accumulated;
        bytes_downloaded_ = current_offset - data_offset;
        logCollectorStats();
    }

    if (!cancel_requested_ && current_offset < data_end && !hasError()) {
        setError("Collector stopped early at offset=" + std::to_string(current_offset) +
                 " of " + std::to_string(data_end));
    }

    ring_buffer_.setEof();
    util::logLine("collector: finished, downloaded " + std::to_string(bytes_downloaded_.load()) + " bytes");
}

// =============================================================================
// Thread B: Installer — RingBuffer → NCM
// =============================================================================

// =============================================================================
void HybridNspInstaller::installerThreadFunc() {
    util::logLine("installer: start");

    const size_t chunk_size = effectiveStreamingChunkSize(source_, config_.chunk_size);
    if (source_ && source_->type() == datasource::SourceType::LocalInternal) {
        util::logLine("installer: local chunk size=" + std::to_string(chunk_size));
    }
    std::vector<uint8_t> chunk_buf(chunk_size);
    auto last_installer_stats_at = std::chrono::steady_clock::now();
    uint64_t last_installer_stats_installed = bytes_installed_.load();
    uint64_t last_installer_stats_downloaded = bytes_downloaded_.load();
    uint64_t last_installer_stats_consumed  = payload_consumed_.load();
    std::vector<int64_t> wait_ms_samples;   // waits >= 500 ms (совпадает с starvation_count_)
    int64_t stall_total_ms = 0;
    double install_speed_sum = 0.0, install_speed_max = 0.0;
    double source_speed_sum  = 0.0, source_speed_max  = 0.0;
    double consume_speed_sum = 0.0, consume_speed_max = 0.0;
    int     speed_samples = 0;
    int     live_peers_min = -1;
    auto percentile = [](std::vector<int64_t> v, double p) -> int64_t {
        if (v.empty()) return 0;
        std::sort(v.begin(), v.end());
        size_t idx = static_cast<size_t>(std::ceil(v.size() * p / 100.0)) - 1;
        return v[idx];
    };
    auto buildSummarySuffix = [&]() {
        std::string msg = " starvation_events=" + std::to_string(starvation_count_.load());
        if (!wait_ms_samples.empty()) {
            msg += " wait_p50_ms=" + std::to_string(percentile(wait_ms_samples, 50.0)) +
                   " wait_p95_ms=" + std::to_string(percentile(wait_ms_samples, 95.0)) +
                   " wait_max_ms=" +
                   std::to_string(*std::max_element(wait_ms_samples.begin(), wait_ms_samples.end())) +
                   " stall_total_ms=" + std::to_string(stall_total_ms);
        }
        if (speed_samples > 0) {
            msg += " install_speed_avg_kbps=" + std::to_string(static_cast<int>(install_speed_sum / speed_samples)) +
                   " install_speed_max_kbps=" + std::to_string(static_cast<int>(install_speed_max)) +
                   " source_speed_avg_kbps=" + std::to_string(static_cast<int>(source_speed_sum / speed_samples)) +
                   " source_speed_max_kbps=" + std::to_string(static_cast<int>(source_speed_max)) +
                   " consume_speed_avg_kbps=" + std::to_string(static_cast<int>(consume_speed_sum / speed_samples)) +
                   " consume_speed_max_kbps=" + std::to_string(static_cast<int>(consume_speed_max));
        }
        if (live_peers_min >= 0) {
            msg += " live_peers_min=" + std::to_string(live_peers_min);
        }
        return msg;
    };
    bool summary_logged = false;
    auto logSummary = [&]() {
        if (summary_logged) return;
        summary_logged = true;
        util::logLine("installer: summary" + buildSummarySuffix());
    };
    auto logInstallerStats = [&]() {
        const auto now = std::chrono::steady_clock::now();
        const double elapsed =
            std::chrono::duration<double>(now - last_installer_stats_at).count();
        if (elapsed < 10.0) {
            return;
        }

        const uint64_t installed = bytes_installed_.load();
        const uint64_t downloaded = bytes_downloaded_.load();
        const uint64_t consumed = payload_consumed_.load();
        const uint64_t installed_delta = installed >= last_installer_stats_installed
            ? installed - last_installer_stats_installed
            : 0;
        const uint64_t downloaded_delta = downloaded >= last_installer_stats_downloaded
            ? downloaded - last_installer_stats_downloaded
            : 0;
        const uint64_t consumed_delta = consumed >= last_installer_stats_consumed
            ? consumed - last_installer_stats_consumed
            : 0;
        const double install_kbps = elapsed > 0.0
            ? static_cast<double>(installed_delta) / 1024.0 / elapsed
            : 0.0;
        const double source_kbps = elapsed > 0.0
            ? static_cast<double>(downloaded_delta) / 1024.0 / elapsed
            : 0.0;
        const double consume_kbps = elapsed > 0.0
            ? static_cast<double>(consumed_delta) / 1024.0 / elapsed
            : 0.0;
        util::logLine("installer: stats installed=" + std::to_string(installed) +
                      " install_speed=" + std::to_string(static_cast<int>(install_kbps)) + "KB/s" +
                      " downloaded=" + std::to_string(downloaded) +
                      " source_speed=" + std::to_string(static_cast<int>(source_kbps)) + "KB/s" +
                      " consume_speed=" + std::to_string(static_cast<int>(consume_kbps)) + "KB/s" +
                      " rb_avail=" + std::to_string(ring_buffer_.available()) +
                      " rb_free=" + std::to_string(ring_buffer_.freeSpace()) +
                      " rb_cap=" + std::to_string(ring_buffer_.capacity()));
        if (elapsed > 0.0) {
            install_speed_sum += install_kbps;
            source_speed_sum  += source_kbps;
            consume_speed_sum += consume_kbps;
            if (install_kbps > install_speed_max) install_speed_max = install_kbps;
            if (source_kbps  > source_speed_max)  source_speed_max  = source_kbps;
            if (consume_kbps > consume_speed_max) consume_speed_max = consume_kbps;
            speed_samples++;
        }
        if (source_) {
            const int live = source_->livePeers();
            if (live >= 0 && (live_peers_min < 0 || live < live_peers_min)) {
                live_peers_min = live;
            }
        }
        last_installer_stats_at = now;
        last_installer_stats_installed = installed;
        last_installer_stats_downloaded = downloaded;
        last_installer_stats_consumed = consumed;
    };

    if (source_ && source_->type() == datasource::SourceType::LocalInternal) {
        size_t target = std::min(LOCAL_PREBUFFER_TARGET_SIZE, ring_buffer_.capacity());
        const uint64_t total = download_total_bytes_.load();
        if (total > 0 && total < target) {
            target = static_cast<size_t>(total);
        } else {
            // Адаптивный target: время наполнения буфера при текущей скорости
            // сети. Медленный/нестабильный рой (полевой прогон: 3.5 МБ/с в
            // среднем, просадки до нуля) получает максимум, быстрый рой не
            // тратит лишние секунды на ожидание полного буфера.
            const int src_kbps = source_->downloadSpeedKBps();
            if (src_kbps > 0) {
                const size_t speed_target = static_cast<size_t>(src_kbps) * 20 * 1024; // ~20s of network
                target = std::max(MIN_BUFFER_SIZE, std::min(target, speed_target));
            }
        }
        if (total > 0 && target > total) {
            target = static_cast<size_t>(total);
        }
        if (target > 0) {
            util::logLine("installer: waiting local prebuffer target=" + std::to_string(target));
            const auto prebuffer_start = std::chrono::steady_clock::now();
            while (!cancel_requested_ && !hasError() && ring_buffer_.available() < target && !ring_buffer_.isEof()) {
                sleepPrebufferPoll();
                if (ring_buffer_.isEof()) break;
                // Slow swarm: give up on the full target after a minute and
                // install with what has arrived. Requires at least one byte --
                // a completely dead swarm just keeps waiting (cancellable).
                const auto waited_ms =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - prebuffer_start).count();
                if (ring_buffer_.available() > 0 &&
                    waited_ms >= LOCAL_PREBUFFER_TIMEOUT_MS) {
                    util::logLine("installer: prebuffer timeout after " +
                                  std::to_string(waited_ms) + "ms, starting with available=" +
                                  std::to_string(ring_buffer_.available()));
                    break;
                }
            }
            util::logLine("installer: local prebuffer ready available=" +
                          std::to_string(ring_buffer_.available()));
        }
    }

    const auto& entries = is_xci_ ? xci_header_.entries() : nsp_header_.entries();
    // Сжатый объём payload (для NSZ total_bytes_ скорректирован вверх до
    // распакованного размера — сравнение stream_pos (сжатый) с ним сломало
    // бы хвостовое исключение watermark'а).
    uint64_t total_payload = 0;
    for (const auto& e : entries) total_payload += e.size;
    uint64_t stream_pos = 0;
    uint64_t progress_pos = 0;

    // =========================================================================
    // Pacing + watermark: единая реализация в installer_flow::InstallerFlow
    // (тот же код исполняется в pctest/apptest — PC-прогон точно повторяет
    // поведение железа). Не даём инсталлеру стабильно обгонять сеть: если
    // потребление ring buffer заметно выше скорости скачивания, буфер
    // упирается в пустоту и read() блокируется на секунды (starvation_events
    // в полевых логах: 542 события, p95 ~15.6s). Ограничение потребления
    // ~92% от download_speed превращает длинные ожидания в плавный поток и
    // держит буфер наполненным (страховка от кратковременных просадок сети).
    // =========================================================================
    installer_flow::InstallerFlow flow{installer_flow::FlowConfig()};
    auto flow_eof     = [&]() { return ring_buffer_.isEof(); };
    auto flow_cancel  = [&]() { return cancel_requested_.load(); };
    auto flow_err     = [&]() { return hasError(); };
    auto flow_avail   = [&]() { return ring_buffer_.available(); };
    auto flow_sleep   = [&]() { sleepPrebufferPoll(); };
    auto flow_log     = [&](const std::string& m) { util::logLine("installer: " + m); };

#ifdef __SWITCH__
    Sha256Context sha_ctx;
    bool hashing_active = false;
#endif

    ticket_data_.clear();
    cert_data_.clear();

    while (!cancel_requested_) {
        flow.waitForWatermark(stream_pos, total_payload, flow_eof, flow_cancel,
                              flow_err, flow_avail, flow_sleep);
        const auto read_wait_start = std::chrono::steady_clock::now();
        util::logLine("installer: [RingBuffer] read start rb_avail=" + std::to_string(ring_buffer_.available()) +
                      " downloaded=" + std::to_string(bytes_downloaded_.load()));
        size_t read = ring_buffer_.read(chunk_buf.data(), chunk_size);
        payload_consumed_.fetch_add(read);
        util::logLine("installer: [RingBuffer] read done got=" + std::to_string(read));
        const auto read_wait_end = std::chrono::steady_clock::now();
        const auto read_wait_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(read_wait_end - read_wait_start).count();
        if (read_wait_ms >= 500 && read > 0) {
            ++starvation_count_;
            wait_ms_samples.push_back(read_wait_ms);
            stall_total_ms += read_wait_ms;
            util::logLine("installer: buffer wait wait_ms=" + std::to_string(read_wait_ms) +
                          " got=" + std::to_string(read) +
                          " rb_avail=" + std::to_string(ring_buffer_.available()) +
                          " downloaded=" + std::to_string(bytes_downloaded_.load()) +
                          " installed=" + std::to_string(bytes_installed_.load()) +
                          " starvation_total=" + std::to_string(starvation_count_.load()));
        }
        if (read == 0) break; // EOF

        size_t processed = 0;

        while (processed < read && !cancel_requested_) {
            const NspFileEntry* current_entry = nullptr;
            uint64_t entry_start = 0;
            uint64_t entry_end   = 0;

            for (const auto& e : entries) {
                entry_start = e.offset;
                entry_end   = e.offset + e.size;

                if (stream_pos >= entry_start && stream_pos < entry_end) {
                    current_entry = &e;
                    break;
                }
            }

            if (!current_entry) {
                // Padding between entries (XCI partitions have large gaps):
                // jump to the next entry or the end of the chunk at once. It
                // used to advance one byte per loop, each with a full scan.
                uint64_t next_start = UINT64_MAX;
                for (const auto& e : entries) {
                    if (e.offset > stream_pos && e.offset < next_start) next_start = e.offset;
                }
                uint64_t skip = static_cast<uint64_t>(read - processed);
                if (next_start != UINT64_MAX && next_start - stream_pos < skip) skip = next_start - stream_pos;
                processed  += static_cast<size_t>(skip);
                stream_pos += skip;
                continue;
            }

            uint64_t remaining_in_file = entry_end - stream_pos;
            size_t remaining_in_chunk = read - processed;
            size_t to_process = static_cast<size_t>(
                std::min(static_cast<uint64_t>(remaining_in_chunk), remaining_in_file));
            uint64_t progress_advance = to_process;

            uint64_t offset_in_file = stream_pos - entry_start;

            switch (current_entry->type) {
                case NspEntryType::Nca:
                case NspEntryType::CnmtNca: {
#ifdef __SWITCH__
                    bool is_ncz = (current_entry->name.find(".ncz") != std::string::npos);

                    if (is_ncz && offset_in_file == 0) {
                        uint64_t ncz_bytes_read = 0;
                        uint64_t ncz_total_compressed = current_entry->size;

                        auto fetch_cb = [&](void* buf, size_t fetch_size) -> size_t {
                            if (ncz_bytes_read >= ncz_total_compressed) {
                                return 0;
                            }
                            size_t actual_fetch = std::min(fetch_size, static_cast<size_t>(ncz_total_compressed - ncz_bytes_read));
                            size_t returned = 0;
                            uint8_t* out = static_cast<uint8_t*>(buf);

                            // Consume from chunk_buf first
                            if (ncz_bytes_read < to_process) {
                                size_t from_chunk = std::min(actual_fetch, static_cast<size_t>(to_process - ncz_bytes_read));
                                std::memcpy(out, chunk_buf.data() + processed + ncz_bytes_read, from_chunk);
                                returned += from_chunk;
                                ncz_bytes_read += from_chunk;
                                actual_fetch -= from_chunk;
                                out += from_chunk;
                            }

                            // Consume from ring_buffer_
                            if (actual_fetch > 0) {
                                while (actual_fetch > 0) {
                                    const auto rb_wait_start = std::chrono::steady_clock::now();
                                    size_t from_rb = ring_buffer_.read(out, actual_fetch);
                                    payload_consumed_.fetch_add(from_rb);
                                    const auto rb_wait_end = std::chrono::steady_clock::now();
                                    const auto rb_wait_ms =
                                        std::chrono::duration_cast<std::chrono::milliseconds>(rb_wait_end - rb_wait_start).count();
                                    if (rb_wait_ms >= 500 && from_rb > 0) {
                                        ++starvation_count_;
                                        wait_ms_samples.push_back(rb_wait_ms);
                                        stall_total_ms += rb_wait_ms;
                                        util::logLine("installer: ncz buffer wait wait_ms=" + std::to_string(rb_wait_ms) +
                                                      " got=" + std::to_string(from_rb) +
                                                      " rb_avail=" + std::to_string(ring_buffer_.available()) +
                                                      " downloaded=" + std::to_string(bytes_downloaded_.load()) +
                                                      " installed=" + std::to_string(bytes_installed_.load()) +
                                                      " starvation_total=" + std::to_string(starvation_count_.load()));
                                    }
                                    if (from_rb == 0) return returned; // EOF
                                    returned += from_rb;
                                    ncz_bytes_read += from_rb;
                                    actual_fetch -= from_rb;
                                    out += from_rb;
                                    logInstallerStats();
                                }
                            }
                            return returned;
                        };

                        NczDecompressor decompressor(fetch_cb, ncz_total_compressed);
                        if (!decompressor.init()) {
                            setError("NCZ: Failed to init decompressor for " + current_entry->name);
                            ring_buffer_.setEof();
                            goto cleanup_sha; // Use existing cleanup label
                        }

                        uint64_t d_size = decompressor.getDecompressedSize();
                        if (d_size > current_entry->size) {
                            total_bytes_.fetch_add(d_size - current_entry->size);
                        } else if (d_size < current_entry->size) {
                            total_bytes_.fetch_sub(current_entry->size - d_size);
                        }
                        if (d_size != current_entry->size) {
                            util::logLine("ncz: adjusted logical install size for " + current_entry->name
                                          + " from " + std::to_string(current_entry->size)
                                          + " to " + std::to_string(d_size));
                        }
                        if (!ncm_.createPlaceHolder(current_entry->content_id, d_size)) {
                            setError("NCZ: Not enough free space or failed to create placeholder for " +
                                     current_entry->name + " (requires " +
                                     std::to_string((d_size + 1024*1024*1024 - 1) / (1024*1024*1024)) + " GB)");
                            ring_buffer_.setEof();
                            goto cleanup_sha;
                        }

                        util::logLine("ncz: installing " + current_entry->name + " (compressed: " + std::to_string(ncz_total_compressed/(1024*1024)) + "MB, orig: " + std::to_string(d_size/(1024*1024)) + "MB)");

                        constexpr size_t kOutBufSize = 4 * 1024 * 1024; // 4MB buffer for NCM
                        const NcmContentId ncz_content_id = current_entry->content_id;
                        // The SD write of one buffer overlaps decompression of the next.
                        WriteBehind writer([this, ncz_content_id](uint64_t off, const uint8_t* data, size_t size) {
                            return ncm_.writePlaceHolder(ncz_content_id, off, data, size);
                        }, kOutBufSize);
                        const uint64_t progress_base = progress_pos;
                        uint64_t out_written = 0;
                        bool ok = true;
                        
                        if (config_.verify_sha256) {
                            sha256ContextCreate(&sha_ctx);
                            hashing_active = true;
                        }
                        
                        while (out_written < d_size && !cancel_requested_) {
                            uint8_t* out_buf = writer.acquire();
                            if (!out_buf) {
                                setError("NCZ: Failed to write placeholder " + current_entry->name);
                                ok = false;
                                break;
                            }
                            size_t got = decompressor.read(out_buf, kOutBufSize);
                            if (got == 0) {
                                writer.release(out_buf);
                                if (out_written < d_size) {
                                    setError("NCZ: Unexpected EOF decompessing " + current_entry->name);
                                    ok = false;
                                }
                                break;
                            }

                            if (out_written == 0 && got >= 0x4000) {
                                checkNcaSdk(out_buf, current_entry->name);
                            }

                            if (config_.verify_sha256 && hashing_active) {
                                sha256ContextUpdate(&sha_ctx, out_buf, got);
                            }

                            if (current_entry->type == NspEntryType::CnmtNca) {
                                cnmt_nca_data_.insert(cnmt_nca_data_.end(), out_buf, out_buf + got);
                            }

                            if (!writer.submit(out_buf, out_written, got)) {
                                setError("NCZ: Failed to write placeholder " + current_entry->name);
                                ok = false;
                                break;
                            }

                            out_written += got;

                            // Report progress using decompressed bytes written to NCM.
                            bytes_installed_ = progress_base + out_written;
                        }

                        if (ok && !cancel_requested_ && !writer.finish()) {
                            setError("NCZ: Failed to write placeholder " + current_entry->name);
                            ok = false;
                        }

                        if (cancel_requested_) {
                            ring_buffer_.setEof();
                            goto cleanup_sha;
                        }

                        if (!ok) {
                            ring_buffer_.setEof();
                            goto cleanup_sha;
                        }

                        if (config_.verify_sha256 && hashing_active) {
                            uint8_t hash[32];
                            sha256ContextGetHash(&sha_ctx, hash);
                            hashing_active = false;

                            bool is_zero_id = true;
                            for (int i = 0; i < 16; ++i) {
                                if (current_entry->content_id.c[i] != 0) {
                                    is_zero_id = false;
                                    break;
                                }
                            }

                            if (!is_zero_id) {
                                char hash_hex[33] = {0};
                                char exp_hex[33] = {0};
                                for (int i = 0; i < 16; ++i) {
                                    snprintf(hash_hex + i * 2, 3, "%02x", hash[i]);
                                    snprintf(exp_hex + i * 2, 3, "%02x", current_entry->content_id.c[i]);
                                }

                                if (std::memcmp(hash, current_entry->content_id.c, 16) != 0) {
                                    util::logLine("installer: NCZ SHA256 mismatch for " + current_entry->name +
                                                  " got=" + hash_hex + " exp=" + exp_hex +
                                                  " (warning: non-fatal, continuing install for mod/fan-translation compatibility)");
                                } else {
                                    util::logLine("installer: NCZ SHA256 verified OK: " + current_entry->name + " (" + hash_hex + ")");
                                }
                            }
                        }

                        if (!ncm_.finalizePlaceHolder(current_entry->content_id)) {
                            setError("NCZ: Failed to finalize NCA: " + current_entry->name);
                            ring_buffer_.setEof();
                            goto cleanup_sha;
                        }

                        util::logLine("installer: NCZ installed: " + current_entry->name);
                        hashing_active = false;
                        progress_advance = out_written;

                        // NCZ полностью обработан через callback: в этом чанке потреблено только `to_process`,
                        // остальной compressed-поток уже прочитан из ring_buffer_ внутри декомпрессора.
                        // Outer loop затем добавит `+to_process`, поэтому здесь добавляем только остаток.
                        stream_pos += (current_entry->size - to_process);
                        break; 
                    } else if (is_ncz) {
                        // is_ncz && offset_in_file > 0
                        // This should never happen if we process it completely at offset_in_file == 0.
                        break;
                    }

                    if (offset_in_file == 0) {
                        if (to_process >= 0x4000) {
                            checkNcaSdk(chunk_buf.data() + processed, current_entry->name);
                        }
                        if (config_.verify_sha256) {
                            sha256ContextCreate(&sha_ctx);
                            hashing_active = true;
                        }
                        if (current_entry->type == NspEntryType::CnmtNca) {
                            cnmt_nca_data_.clear();
                            cnmt_nca_data_.reserve(static_cast<size_t>(current_entry->size));
                        }
                    }

                    // Буферизуем CNMT NCA для Phase 5
                    if (current_entry->type == NspEntryType::CnmtNca) {
                        cnmt_nca_data_.insert(cnmt_nca_data_.end(),
                                              chunk_buf.data() + processed,
                                              chunk_buf.data() + processed + to_process);
                    }

                    if (offset_in_file == 0) {   // once per NCA, not per chunk
                        util::logLine("installer: [NcaWrite] start content=" + current_entry->name +
                                      " size=" + std::to_string(current_entry->size));
                    }
                    if (!ncm_.writePlaceHolder(current_entry->content_id,
                                                offset_in_file,
                                                chunk_buf.data() + processed,
                                                to_process)) {
                        setError("Failed to write NCA: " + current_entry->name);
                        ring_buffer_.setEof();
                        goto cleanup_sha;
                    }
                    if (config_.verify_sha256 && hashing_active) {
                        sha256ContextUpdate(&sha_ctx,
                                            chunk_buf.data() + processed,
                                            to_process);
                    }

                    if (offset_in_file + to_process >= current_entry->size) {
                        if (config_.verify_sha256 && hashing_active) {
                            uint8_t hash[32];
                            sha256ContextGetHash(&sha_ctx, hash);
                            hashing_active = false;

                            bool is_zero_id = true;
                            for (int i = 0; i < 16; ++i) {
                                if (current_entry->content_id.c[i] != 0) {
                                    is_zero_id = false;
                                    break;
                                }
                            }

                            if (!is_zero_id) {
                                char hash_hex[33] = {0};
                                char exp_hex[33] = {0};
                                for (int i = 0; i < 16; ++i) {
                                    snprintf(hash_hex + i * 2, 3, "%02x", hash[i]);
                                    snprintf(exp_hex + i * 2, 3, "%02x", current_entry->content_id.c[i]);
                                }

                                if (std::memcmp(hash, current_entry->content_id.c, 16) != 0) {
                                    util::logLine("installer: NCA SHA256 mismatch for " + current_entry->name +
                                                  " got=" + hash_hex + " exp=" + exp_hex +
                                                  " (warning: non-fatal, continuing install for mod/fan-translation compatibility)");
                                } else {
                                    util::logLine("installer: NCA SHA256 verified OK: " + current_entry->name + " (" + hash_hex + ")");
                                }
                            }
                        }

                        util::logLine("installer: [NcaFinalize] start content=" + current_entry->name);
                        if (!ncm_.finalizePlaceHolder(current_entry->content_id)) {
                            setError("Failed to finalize NCA: " + current_entry->name);
                            ring_buffer_.setEof();
                            goto cleanup_sha;
                        }
                        util::logLine("installer: [NcaFinalize] success");
                        util::logLine("installer: NCA installed: " + current_entry->name);
                    }
#else
                    (void)offset_in_file;
                    if (current_entry->type == NspEntryType::CnmtNca) {
                        cnmt_nca_data_.insert(cnmt_nca_data_.end(),
                                              chunk_buf.data() + processed,
                                              chunk_buf.data() + processed + to_process);
                    }
#endif
                    break;
                }

                // A package may carry several tickets (multi-program titles
                // such as collections): each file is kept on its own, gluing
                // them together imported only the first one.
                case NspEntryType::Ticket:
                    if (offset_in_file == 0 || ticket_data_.empty()) ticket_data_.emplace_back();
                    ticket_data_.back().insert(ticket_data_.back().end(),
                                               chunk_buf.data() + processed,
                                               chunk_buf.data() + processed + to_process);
                    break;

                case NspEntryType::Cert:
                    if (offset_in_file == 0 || cert_data_.empty()) cert_data_.emplace_back();
                    cert_data_.back().insert(cert_data_.back().end(),
                                             chunk_buf.data() + processed,
                                             chunk_buf.data() + processed + to_process);
                    break;

                case NspEntryType::Other:
                    break;
            }

            processed   += to_process;
            stream_pos  += to_process;
            progress_pos += progress_advance;
            bytes_installed_ = progress_pos;
        }
        logInstallerStats();
        flow.pace(source_ != nullptr,
                  source_ ? source_->downloadSpeedKBps() : 0,
                  payload_consumed_.load(),
                  flow_cancel, flow_err, flow_sleep, flow_log);
    }

#ifdef __SWITCH__
cleanup_sha:
#endif

    if (!cancel_requested_ && !hasError()) {
        installTicketsPhase();
        registerContentMetaPhase();

        if (!hasError()) {
            state_ = InstallState::Completed;
            util::logLine("installer: installation completed successfully" + buildSummarySuffix());
            summary_logged = true;
        }
    }

#ifdef __SWITCH__
    // A failed or cancelled install must not leave NCAs behind: drop the open
    // placeholders and the contents already registered by this install.
    if (state_.load() == InstallState::Completed) {
        ncm_.forgetRegistered();
    } else {
        ncm_.cleanup();
        ncm_.rollbackRegistered();
    }
#endif

    if (source_) {
        source_->notifyStreamingComplete(!cancel_requested_ && !hasError());
    }

    // Every installer-thread exit path converges here (completion, cancel,
    // error), so this is the single place the transfer releases its boost.
    if (boost_held_.exchange(false)) {
        util::backgroundBoostEnd();
    }

    logSummary();

    util::logLine("installer: thread finished, installed " + std::to_string(bytes_installed_.load()) + " bytes");
}

// =============================================================================
// Фаза 4: Установка тикетов
// =============================================================================
bool HybridNspInstaller::installTicketsPhase() {
    if (!config_.install_ticket) return true;
    if (ticket_data_.empty()) {
        util::logLine("hybrid: no tickets found, skipping");
        return true;
    }

    state_ = InstallState::InstallingTickets;
    util::logLine("hybrid: phase 4 - installing tickets");

    util::logLine("hybrid: tickets=" + std::to_string(ticket_data_.size()) +
                  " certs=" + std::to_string(cert_data_.size()));
#ifdef __SWITCH__
    for (size_t i = 0; i < ticket_data_.size(); ++i) {
        const auto& tik = ticket_data_[i];
        if (tik.empty()) continue;
        // Packages ship a cert per ticket (usually the same chain); a
        // missing one falls back to the first.
        const std::vector<uint8_t>* cert = nullptr;
        if (i < cert_data_.size() && !cert_data_[i].empty()) cert = &cert_data_[i];
        else if (!cert_data_.empty() && !cert_data_.front().empty()) cert = &cert_data_.front();
        const bool ok = cert ? ticket_.installTicket(tik.data(), tik.size(), cert->data(), cert->size())
                             : ticket_.installTicketOnly(tik.data(), tik.size());
        if (!ok) {
            util::logLine("hybrid: warning - ticket " + std::to_string(i) +
                          " install failed (title may require fixes)");
        }

        if (config_.storage_target == StorageTarget::Usb) {
            uint64_t tid = hint_title_id_;
            if (tik.size() >= 0x2A8) {
                uint64_t tik_tid = 0;
                for (int b = 0; b < 8; ++b) {
                    tik_tid = (tik_tid << 8) | tik[0x2A0 + b];
                }
                if (tik_tid != 0) tid = tik_tid;
            }
            if (tid != 0) {
                NexusUsbClient::instance().saveTicketBackup(tid, tik.data(), tik.size());
            }
        }
    }
#endif

    return true;
}

// =============================================================================
// Фаза 5: Регистрация CNMT + nsPushApplicationRecord → игра видна в Home Menu
// =============================================================================
bool HybridNspInstaller::registerContentMetaPhase() {
    state_ = InstallState::RegisteringMeta;
    util::logLine("hybrid: phase 5 - registering CNMT metadata");

#ifdef __SWITCH__
    CnmtData cnmt;
    bool cnmt_ready = false;

    // =========================================================================
    // 1) Основной путь: читаем CNMT NCA из установленного контента через
    //    FsFileSystemType_ContentMeta. Работает всегда: NCA уже финализирован
    //    к этому моменту, размер файла не важен. Полевые логи: in-memory путь
    //    спотыкался на неполных данных ring buffer ("insufficient data, need
    //    3368553 but have 3584") в обоих файлах, а этот путь был стабилен.
    // =========================================================================
    {
        const NspFileEntry* cnmt_entry = is_xci_ ? xci_header_.findByType(NspEntryType::CnmtNca) : nsp_header_.findByType(NspEntryType::CnmtNca);
        if (cnmt_entry && ncm_.isInitialized()) {
            // Awoo-like путь: читаем внутренний *.cnmt через FsFileSystemType_ContentMeta.
            std::vector<uint8_t> cnmt_buf;
            if (ncm_.readCnmtFromContentMetaFs(cnmt_entry->content_id, cnmt_buf)) {
                util::logLine("hybrid: read CNMT from ContentMeta FS, size=" + std::to_string(cnmt_buf.size()));
                CnmtData cnmt2;
                if (CnmtParser::parse(cnmt_buf.data(), cnmt_buf.size(), cnmt2)) {
                    cnmt = cnmt2;
                    cnmt_ready = true;
                    util::logLine("hybrid: CNMT parsed from ContentMeta FS OK");
                } else {
                    util::logLine("hybrid: failed to parse CNMT buffer from ContentMeta FS");
                }
            }

            // Fallback: старый путь (сырые данные NCA по content id).
            if (!cnmt_ready) {
                std::vector<uint8_t> nca_buf;
                if (ncm_.readContentIdFile(cnmt_entry->content_id, nca_buf)) {
                    util::logLine("hybrid: read installed CNMT NCA, size=" + std::to_string(nca_buf.size()));
                    CnmtData cnmt2;
                    if (CnmtParser::extractFromNca(nca_buf.data(), nca_buf.size(), cnmt2)) {
                        cnmt = cnmt2;
                        cnmt_ready = true;
                        util::logLine("hybrid: CNMT extracted from installed NCA OK");
                    } else if (CnmtParser::parse(nca_buf.data(), nca_buf.size(), cnmt2)) {
                        cnmt = cnmt2;
                        cnmt_ready = true;
                        util::logLine("hybrid: CNMT parsed directly from installed NCA buffer OK");
                    } else {
                        util::logLine("hybrid: failed to parse CNMT from installed NCA");
                    }
                } else {
                    util::logLine("hybrid: failed to read back installed NCA file");
                }
            }
        }
    }

    // 2) Запасной путь: парсим из буфера CNMT NCA, собранного во время стрима.
    if (!cnmt_ready && !cnmt_nca_data_.empty()) {
        util::logLine("hybrid: in-memory CNMT parse (fallback), buffered=" +
                      std::to_string(cnmt_nca_data_.size()));
        if (CnmtParser::extractFromNca(cnmt_nca_data_.data(), cnmt_nca_data_.size(), cnmt)) {
            cnmt_ready = true;
        } else {
            util::logLine("hybrid: failed to extract CNMT from NCA in-memory, trying direct parse");
            if (CnmtParser::parse(cnmt_nca_data_.data(), cnmt_nca_data_.size(), cnmt)) {
                cnmt_ready = true;
            } else {
                util::logLine("hybrid: direct CNMT parse from buffered data failed");
            }
        }
    }

    if (!cnmt_ready) {
        // Without the CNMT the title is never registered: the NCAs would sit
        // on storage and the game would not show up, so this is a failure.
        setError("CNMT parse failed, title not registered");
        return false;
    }
    cnmt_data_ = cnmt;

    // =========================================================================
    // Шаг 5б: Формируем буфер NcmContentMetaHeader + NcmContentInfo[]
    //          (как в Awoo-Installer — GetInstallContentMeta)
    // =========================================================================
    std::vector<NcmContentInfo> content_infos;
    content_infos.reserve(cnmt.contents.size() + 1);

    // 1. По стандарту Awoo/HOS запись для самой CNMT NCA (Meta) ВСЕГДА идет ПЕРВОЙ!
    {
        const NspFileEntry* e = is_xci_ ? xci_header_.findByType(NspEntryType::CnmtNca)
                                        : nsp_header_.findByType(NspEntryType::CnmtNca);
        if (e) {
            uint64_t cnmt_size = e->size;
            ncm_.getContentSize(e->content_id, cnmt_size);
            NcmContentInfo cnmt_ci = {};
            cnmt_ci.content_id = e->content_id;
            ncmU64ToContentInfoSize(cnmt_size, &cnmt_ci);
            cnmt_ci.content_type = NcmContentType_Meta;
            cnmt_ci.id_offset = 0;
            content_infos.push_back(cnmt_ci);
        } else {
            util::logLine("hybrid: CNMT content entry not found in header");
        }
    }

    // 2. Контент из CNMT (Awoo отбрасывает delta fragments > 5)
    bool multi_program = false;
    for (const auto& ce : cnmt.contents) {
        if (static_cast<uint8_t>(ce.type) > 5) {
            continue;
        }
        NcmContentInfo ci = {};
        std::memcpy(ci.content_id.c, ce.content_id, 16);
        ncmU64ToContentInfoSize(ce.size, &ci);
        ci.content_type = static_cast<NcmContentType>(static_cast<uint8_t>(ce.type));
        // Multi-program titles (collections) tell their programs apart by
        // this index: writing 0 for all of them registers every program,
        // control and manual as program 0, and the title crashes on launch.
        ci.id_offset = ce.id_offset;
        if (ce.id_offset != 0) multi_program = true;
        content_infos.push_back(ci);
    }

    if (multi_program) util::logLine("hybrid: multi-program title, contents keep their program index");

    uint16_t ext_hdr_size = cnmt.extended_header_size;
    if (cnmt.raw_data.size() < (0x20u + ext_hdr_size)) {
        util::logLine("hybrid: CNMT raw data is too small for extended header, dropping ext header");
        ext_hdr_size = 0;
    }

    if (content_infos.empty()) {
        setError("no content records for ContentMetaDatabaseSet");
        return false;
    }

    // Для патчей (0x81) выделяем дополнительное место под extended_data_size
    size_t patch_ext_data_size = 0;
    if (cnmt.meta_type == 0x81 && ext_hdr_size >= sizeof(NcmPatchMetaExtendedHeader)) {
        const auto* patch_hdr = reinterpret_cast<const NcmPatchMetaExtendedHeader*>(cnmt.raw_data.data() + 0x20);
        patch_ext_data_size = patch_hdr->extended_data_size;
    }

    const size_t raw_tail_off = 0x20u + static_cast<size_t>(cnmt.extended_header_size) +
                                static_cast<size_t>(cnmt.content_count) * 0x38u;
    uint16_t out_meta_count = cnmt.content_meta_count;
    size_t meta_infos_size = static_cast<size_t>(out_meta_count) * sizeof(NcmContentMetaInfo);
    if (cnmt.raw_data.size() < raw_tail_off ||
        (cnmt.raw_data.size() - raw_tail_off) < meta_infos_size) {
        out_meta_count = 0;
        meta_infos_size = 0;
    }

    // Буфер: NcmContentMetaHeader + ExtendedHeader + NcmContentInfo[] + NcmContentMetaInfo[] + [patch_ext_data]
    size_t buf_size = sizeof(NcmContentMetaHeader)
                    + ext_hdr_size
                    + content_infos.size() * sizeof(NcmContentInfo)
                    + meta_infos_size
                    + patch_ext_data_size;
    std::vector<uint8_t> meta_buf(buf_size, 0);
    auto* hdr = reinterpret_cast<NcmContentMetaHeader*>(meta_buf.data());
    hdr->extended_header_size = ext_hdr_size;
    hdr->content_count      = static_cast<uint16_t>(content_infos.size());
    hdr->content_meta_count = out_meta_count;
    hdr->attributes         = cnmt.attributes;
    hdr->storage_id         = 0; // В HOS базе ContentMetaHeader::storage_id ВСЕГДА 0 (None)

    size_t write_off = sizeof(NcmContentMetaHeader);
    if (ext_hdr_size > 0) {
        std::memcpy(meta_buf.data() + write_off,
                    cnmt.raw_data.data() + 0x20,
                    ext_hdr_size);

        // ВАЖНО: Сбрасываем required_system_version в 0 (как в Awoo-Installer),
        // чтобы игры запускались даже если версия прошивки консоли ниже требуемой игрой!
        // В NcmApplicationMetaExtendedHeader и NcmPatchMetaExtendedHeader
        // required_system_version находится по смещению +8 от начала extended header.
        if ((cnmt.meta_type == 0x80 || cnmt.meta_type == 0x81) && ext_hdr_size >= 12) {
            uint32_t* req_sys_ver = reinterpret_cast<uint32_t*>(meta_buf.data() + write_off + 8);
            if (*req_sys_ver != 0) {
                util::logLine("hybrid: zeroing required_system_version (was " + std::to_string(*req_sys_ver) + ")");
                *req_sys_ver = 0;
            }
        }

        write_off += ext_hdr_size;
    }

    std::memcpy(meta_buf.data() + write_off,
                content_infos.data(),
                content_infos.size() * sizeof(NcmContentInfo));
    write_off += content_infos.size() * sizeof(NcmContentInfo);

    if (meta_infos_size > 0) {
        std::memcpy(meta_buf.data() + write_off,
                    cnmt.raw_data.data() + raw_tail_off,
                    meta_infos_size);
        write_off += meta_infos_size;
    }

    if (patch_ext_data_size > 0 &&
        cnmt.raw_data.size() >= raw_tail_off + meta_infos_size + patch_ext_data_size) {
        std::memcpy(meta_buf.data() + write_off,
                    cnmt.raw_data.data() + raw_tail_off + meta_infos_size,
                    patch_ext_data_size);
    }

    // =========================================================================
    // Шаг 5в: Записываем в ContentMetaDatabase
    // =========================================================================
    NcmContentMetaDatabase meta_db;
    Result rc = ncmOpenContentMetaDatabase(&meta_db, config_.storage);
    if (R_FAILED(rc)) {
        setError("ncmOpenContentMetaDatabase failed, rc=" + std::to_string(rc));
        return false;
    }

    NcmContentMetaKey key = cnmt.toKey();

    rc = ncmContentMetaDatabaseSet(&meta_db, &key, meta_buf.data(), meta_buf.size());
    if (R_FAILED(rc)) {
        ncmContentMetaDatabaseClose(&meta_db);
        setError("ncmContentMetaDatabaseSet failed, rc=" + std::to_string(rc));
        return false;
    }

    rc = ncmContentMetaDatabaseCommit(&meta_db);
    if (R_SUCCEEDED(rc)) {
        util::logLine("hybrid: ContentMetaDatabase commit OK, title_id=0x"
                       + std::to_string(cnmt.title_id));
    } else {
        ncmContentMetaDatabaseClose(&meta_db);
        setError("ncmContentMetaDatabaseCommit failed, rc=" + std::to_string(rc));
        return false;
    }
    ncmContentMetaDatabaseClose(&meta_db);

    // =========================================================================
    // Шаг 5в-2: Очистка устаревших версий обновлений (Patch 0x81)
    // =========================================================================
    bool removed_newer = false;
    if (cnmt.meta_type == 0x81) {
        util::logLine("hybrid: patch installed (v" + std::to_string(key.version) +
                      "), checking for obsolete patch versions to clean up");

        auto isNewContentId = [&](const NcmContentId& cid) -> bool {
            for (const auto& ci : content_infos) {
                if (std::memcmp(ci.content_id.c, cid.c, sizeof(NcmContentId)) == 0) {
                    return true;
                }
            }
            return false;
        };

        const NcmStorageId storages[] = {
            config_.storage,
            (config_.storage == NcmStorageId_SdCard) ? NcmStorageId_BuiltInUser : NcmStorageId_SdCard
        };

        for (NcmStorageId st_id : storages) {
            NcmContentMetaDatabase db = {};
            if (R_FAILED(ncmOpenContentMetaDatabase(&db, st_id))) continue;

            std::vector<NcmContentMetaKey> keys(32);
            s32 total = 0, written = 0;
            Result list_rc = ncmContentMetaDatabaseList(&db, &total, &written, keys.data(),
                                                        static_cast<s32>(keys.size()),
                                                        NcmContentMetaType_Patch,
                                                        0, key.id, key.id,
                                                        NcmContentInstallType_Full);
            if (R_SUCCEEDED(list_rc) && total > written) {
                keys.resize(static_cast<size_t>(total));
                list_rc = ncmContentMetaDatabaseList(&db, &total, &written, keys.data(),
                                                    static_cast<s32>(keys.size()),
                                                    NcmContentMetaType_Patch,
                                                    0, key.id, key.id,
                                                    NcmContentInstallType_Full);
            }
            if (R_FAILED(list_rc) || written == 0) {
                // Fallback: list all patch records across this storage and match by ID
                keys.resize(512);
                total = written = 0;
                list_rc = ncmContentMetaDatabaseList(&db, &total, &written, keys.data(),
                                                    static_cast<s32>(keys.size()),
                                                    NcmContentMetaType_Patch,
                                                    0, 0, UINT64_MAX,
                                                    NcmContentInstallType_Full);
                if (R_SUCCEEDED(list_rc) && total > written) {
                    keys.resize(static_cast<size_t>(total));
                    list_rc = ncmContentMetaDatabaseList(&db, &total, &written, keys.data(),
                                                        static_cast<s32>(keys.size()),
                                                        NcmContentMetaType_Patch,
                                                        0, 0, UINT64_MAX,
                                                        NcmContentInstallType_Full);
                }
            }

            if (R_SUCCEEDED(list_rc) && written > 0) {
                bool db_modified = false;
                NcmContentStorage cs = {};
                bool cs_opened = false;

                for (s32 i = 0; i < written; ++i) {
                    const auto& old_k = keys[static_cast<size_t>(i)];
                    if (old_k.id != key.id) continue;

                    // Clean up any other patch version on the same storage (covers downgrades),
                    // or any version of this patch on the alternate storage.
                    bool should_remove = (st_id == config_.storage)
                                       ? (old_k.version != key.version)
                                       : true;
                    if (!should_remove) continue;
                    if (old_k.version > key.version) removed_newer = true;

                    util::logLine("hybrid: cleaning up obsolete patch v" + std::to_string(old_k.version) +
                                  " on storage " + std::to_string(static_cast<int>(st_id)));

                    s32 old_start = 0;
                    for (;;) {
                        NcmContentInfo old_cis[32] = {};
                        s32 old_entries = 0;
                        if (R_FAILED(ncmContentMetaDatabaseListContentInfo(&db, &old_entries, old_cis, 32, &old_k, old_start)) ||
                            old_entries <= 0) {
                            break;
                        }
                        if (!cs_opened) {
                            Result cs_rc = 0;
                            if (st_id == NcmStorageId_SdCard && NexusUsbClient::instance().isSupported()) {
                                cs_rc = NexusUsbClient::instance().openNativeSdContentStorage(&cs);
                                if (R_FAILED(cs_rc)) {
                                    cs_rc = ncmOpenContentStorage(&cs, st_id);
                                }
                            } else {
                                cs_rc = ncmOpenContentStorage(&cs, st_id);
                            }
                            if (R_SUCCEEDED(cs_rc)) {
                                cs_opened = true;
                            }
                        }
                        for (s32 j = 0; j < old_entries; ++j) {
                            if (!isNewContentId(old_cis[j].content_id)) {
                                if (config_.storage_target == StorageTarget::Usb && st_id == NcmStorageId_SdCard) {
                                    ncm_.deleteContent(old_cis[j].content_id);
                                }
                                if (cs_opened) {
                                    ncmContentStorageDelete(&cs, &old_cis[j].content_id);
                                }
                            } else {
                                util::logLine("hybrid: preserving shared NCA between patch versions");
                            }
                        }
                        old_start += old_entries;
                        if (old_entries < 32) break;
                    }

                    if (R_SUCCEEDED(ncmContentMetaDatabaseRemove(&db, &old_k))) {
                        db_modified = true;
                    }
                }

                if (cs_opened) {
                    ncmContentStorageClose(&cs);
                }
                if (db_modified) {
                    ncmContentMetaDatabaseCommit(&db);
                }
            }
            ncmContentMetaDatabaseClose(&db);
        }
    }

    // =========================================================================
    // Шаг 5г: nsPushApplicationRecord
    // =========================================================================
    {
        u64 base_tid = cnmt.title_id;
        if (base_tid == 0 && hint_title_id_ != 0) {
            char tid_hex[32];
            std::snprintf(tid_hex, sizeof(tid_hex), "0x%016llX", (unsigned long long)hint_title_id_);
            util::logLine("hybrid: using hint Title ID as fallback: " + std::string(tid_hex));
            base_tid = hint_title_id_;
        }
        
        if (cnmt.meta_type == 0x81) {
            base_tid ^= 0x800ULL;                        // Patch → base
        } else if (cnmt.meta_type == 0x82) {
            base_tid = (base_tid ^ 0x1000ULL) & ~0xFFFULL; // DLC → base
        }
        // Application (0x80): base_tid без изменений

        std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
        Result ns_rc = nsInitialize();
        if (R_SUCCEEDED(ns_rc)) {
            // Как в Awoo-Installer: пушим единичную запись для текущего мета-ключа,
            // не трогая и не удаляя существующие записи base/dlc через nsDeleteApplicationRecord!
            NcmStorageId app_storage = (config_.storage_target == StorageTarget::Nand || config_.storage == NcmStorageId_BuiltInUser)
                ? NcmStorageId_BuiltInUser
                : NcmStorageId_SdCard;
            ContentStorageRecord rec = {};
            rec.key = key;
            rec.storage_id = static_cast<u64>(app_storage);

            ns_rc = nsPushApplicationRecordCustom(base_tid,
                                                  NsApplicationRecordType_Installed,
                                                  &rec,
                                                  1);
            if (R_SUCCEEDED(ns_rc)) {
                char base_hex[32];
                std::snprintf(base_hex, sizeof(base_hex), "0x%016llX", (unsigned long long)base_tid);
                util::logLine("hybrid: nsPushApplicationRecord OK, base_tid="
                               + std::string(base_hex));
            } else {
                util::logLine("hybrid: nsPushApplicationRecord FAILED, rc=" + std::to_string(ns_rc));
            }

            if (cnmt.meta_type == 0x81 && removed_newer) {
                nsSyncLaunchVersion(base_tid, key.version);
            }

            nsDeleteRedundantApplicationEntity();

            std::vector<NsApplicationControlData> app_ctrl(1);
            size_t app_ctrl_size = 0;
            Result ctrl_rc = nsGetApplicationControlData(
                NsApplicationControlSource_Storage,
                base_tid,
                app_ctrl.data(),
                sizeof(NsApplicationControlData),
                &app_ctrl_size);
            if (R_SUCCEEDED(ctrl_rc) && app_ctrl_size >= sizeof(app_ctrl[0].nacp)) {
                util::unpackNacpTitles(app_ctrl[0].nacp.lang, sizeof(app_ctrl[0].nacp.lang));   // SDK 20+
                NacpLanguageEntry* lang = nullptr;
                Result lang_rc = nacpGetLanguageEntry(&app_ctrl[0].nacp, &lang);
                if (R_SUCCEEDED(lang_rc) && lang && lang->name[0] != '\0') {
                    util::logLine("hybrid: application title from NACP: " + util::sanitizeUtf8(lang->name, sizeof(lang->name)));
                } else {
                    bool found = false;
                    for (int l = 0; l < 16; l++) {
                        const NacpLanguageEntry& e = app_ctrl[0].nacp.lang[l];
                        if (e.name[0] != '\0') {
                            util::logLine("hybrid: application title from NACP (lang " + std::to_string(l) + "): " + util::sanitizeUtf8(e.name, sizeof(e.name)));
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        util::logLine("hybrid: nacpGetLanguageEntry failed or empty, rc=" + std::to_string(lang_rc));
                    }
                }
            } else {
                util::logLine("hybrid: nsGetApplicationControlData failed, rc=" + std::to_string(ctrl_rc));
            }
            nsExit();
        } else {
            util::logLine("hybrid: nsInitialize failed, rc=" + std::to_string(ns_rc));
        }

        // Инвалидируем кэш прав доступа NCM
        if (R_SUCCEEDED(ncmInitialize())) {
            ncmInvalidateRightsIdCache();
            ncmExit();
            util::logLine("hybrid: invalidated NCM rights ID cache");
        }
    }

    {
        char tid_hex[32], type_hex[8];
        std::snprintf(tid_hex, sizeof(tid_hex), "0x%016llX", (unsigned long long)cnmt.title_id);
        std::snprintf(type_hex, sizeof(type_hex), "0x%02X", cnmt.meta_type);
        util::logLine("hybrid: phase 5 complete: tid=" + std::string(tid_hex)
                       + " v=" + std::to_string(cnmt.version)
                       + " type=" + std::string(type_hex)
                       + " files=" + std::to_string(cnmt.content_count));
    }
#endif

    return true;
}

// =============================================================================
// cancel()
// =============================================================================
void HybridNspInstaller::cancel() {
    std::lock_guard<std::mutex> lock(cancel_mutex_);
    if (state_ == InstallState::Idle ||
        state_ == InstallState::Completed ||
        state_ == InstallState::Failed ||
        state_ == InstallState::Cancelled) {
#ifdef __SWITCH__
        if (threads_started_) {
            threadWaitForExit(&collector_thread_);
            threadWaitForExit(&installer_thread_);
            threadClose(&collector_thread_);
            threadClose(&installer_thread_);
            threads_started_ = false;
        }
#else
        if (threads_started_) {
            if (collector_thread_.joinable()) collector_thread_.join();
            if (installer_thread_.joinable()) installer_thread_.join();
            threads_started_ = false;
        }
#endif
        ring_buffer_.clear();
        return;
    }

    util::logLine("hybrid: cancelling installation...");
    cancel_requested_ = true;
    ring_buffer_.setEof();

    if (source_) {
        source_->setCancelFlag(&cancel_requested_);
    }

#ifdef __SWITCH__
    if (threads_started_) {
        threadWaitForExit(&collector_thread_);
        threadWaitForExit(&installer_thread_);
        threadClose(&collector_thread_);
        threadClose(&installer_thread_);
        threads_started_ = false;
    }

    ncm_.cleanup();
    if (boost_held_.exchange(false)) {
        util::backgroundBoostEnd();
    }
#endif
    ring_buffer_.clear();

    state_ = InstallState::Cancelled;
    util::logLine("hybrid: installation cancelled");
}

// =============================================================================
// Прогресс и статус
// =============================================================================
float HybridNspInstaller::progress() const {
    const uint64_t total = total_bytes_.load();
    if (total == 0) return 0.0f;
    const double done = static_cast<double>(bytes_installed_.load());
    const double ratio = done / static_cast<double>(total);
    return static_cast<float>(std::min(1.0, ratio));
}

float HybridNspInstaller::downloadProgress() const {
    const uint64_t total = download_total_bytes_.load();
    if (total == 0) return 0.0f;
    const double done = static_cast<double>(bytes_downloaded_.load());
    const double ratio = done / static_cast<double>(total);
    return static_cast<float>(std::min(1.0, ratio));
}

std::string HybridNspInstaller::statusText() const {
    switch (state_.load()) {
        case InstallState::Idle:                return "Idle";
        case InstallState::ParsingHeader:       return "Reading NSP Header...";
        case InstallState::CreatingPlaceHolders:return "Preparing Storage...";
        case InstallState::Streaming: {
            const uint64_t done = bytes_installed_.load();
            const uint64_t total = total_bytes_.load();
            if (total == 0) return "Installing...";

            const double pct = (static_cast<double>(done) * 100.0) / static_cast<double>(total);
            char buf[128] = {0};
            std::snprintf(buf, sizeof(buf), "Installing... %.1f%% (%llu/%llu MB)",
                          pct,
                          static_cast<unsigned long long>(done / (1024ull * 1024ull)),
                          static_cast<unsigned long long>(total / (1024ull * 1024ull)));
            return std::string(buf);
        }
        case InstallState::InstallingTickets:   return "Installing Tickets...";
        case InstallState::RegisteringMeta:     return "Registering Meta...";
        case InstallState::Completed:           return "Installation Completed!";
        case InstallState::Failed:              return "Error: " + error_message_;
        case InstallState::Cancelled:           return "Cancelled";
    }
    return "Unknown";
}

double HybridNspInstaller::downloadSpeedKbps() const {
    if (source_) {
        int speed = source_->downloadSpeedKBps();
        if (speed >= 0) {
            return static_cast<double>(speed);
        }
    }
#ifdef __SWITCH__
    u64 now = armGetSystemTick();
    u64 freq = armGetSystemTickFreq();
    double dt = static_cast<double>(now - last_time_) / static_cast<double>(freq);
    if (dt < 1.0) return current_speed_kbps_;

    uint64_t current_bytes = bytes_downloaded_.load();
    uint64_t delta = current_bytes - last_bytes_;
    const double instant_kbps = static_cast<double>(delta) / 1024.0 / dt;

    auto* self = const_cast<HybridNspInstaller*>(this);
    const double alpha = dt >= 2.0 ? 0.50 : 0.30;
    if (self->current_speed_kbps_ <= 0.0) {
        self->current_speed_kbps_ = instant_kbps;
    } else {
        self->current_speed_kbps_ += (instant_kbps - self->current_speed_kbps_) * alpha;
    }
    self->last_bytes_ = current_bytes;
    self->last_time_  = now;
#endif
    return current_speed_kbps_;
}

bool HybridNspInstaller::isFinished() const {
    InstallState s = state_.load();
    return s == InstallState::Completed ||
           s == InstallState::Failed ||
           s == InstallState::Cancelled;
}

void HybridNspInstaller::setError(const std::string& message) {
    error_message_ = message;
    state_ = InstallState::Failed;
    cancel_requested_.store(true);
    ring_buffer_.setEof();
    util::logLine("hybrid: ERROR - " + message);
}

// =============================================================================
// SHA-256 хелперы (реализованы inline в installerThreadFunc через mbedtls)
// =============================================================================
void HybridNspInstaller::hashUpdate(const void* /*data*/, size_t /*size*/) {}
bool HybridNspInstaller::hashVerify() { return true; }
void HybridNspInstaller::hashReset() {}

bool HybridNspInstaller::resumeFromOffset(uint64_t offset) {
    util::logLine("hybrid: Smart Resume from offset " + std::to_string(offset));
    return true;
}

void HybridNspInstaller::checkNcaSdk(const uint8_t* header_data, const std::string& entry_name) {
    if (sdk_warning_shown_ || !header_data) return;

    uint8_t hdr_key[0x20] = {};
    if (!deriveNcaHeaderKey(hdr_key)) return;

    NcaHeader nca_hdr = {};
    if (!decryptNcaHeader(header_data, hdr_key, nca_hdr)) return;

    // Only inspect Program NCA (content_type == 0)
    if (nca_hdr.content_type != 0) return;

    util::SdkVersion game_sdk = util::SdkVersion::parse(nca_hdr.sdk_addon_version);
    if (!game_sdk.valid) return;

    util::SdkVersion console_sdk = util::getConsoleSdkVersion();
    util::logLine("hybrid: detected Program NCA SDK=" + game_sdk.toString() +
                  " console SDK=" + (console_sdk.valid ? console_sdk.toString() : "unknown") +
                  " file=" + entry_name);

    if (console_sdk.valid && game_sdk > console_sdk) {
        sdk_mismatch_ = true;
        game_sdk_ = game_sdk;
        console_sdk_ = console_sdk;
        sdk_warning_shown_ = true;
        util::logLine("hybrid: WARNING: Game SDK " + game_sdk.toString() +
                      " > Console SDK " + console_sdk.toString() + " for " + entry_name);
        brls::sync([game_sdk, console_sdk]() {
            ui::showModKitOfferDialog(game_sdk, console_sdk);
        });
    }
}

} // namespace installer





