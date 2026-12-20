#include "SettingsTab.hpp"
#include "../utils/file_ops.h"
#include "../utils/i18n_plural.h"
#include "ThemeManager.hpp"
#include "BackgroundFilePicker.hpp"
#include "DownloadUiManager.hpp"
#include "StorageTabView.hpp"
#include "QrCodeView.hpp"
#include "RetroUpdateDialog.hpp"
#include "BugReportFlow.hpp"
#include "VirtualKeyboard.hpp"
#include "../utils/bug_report.h"
#include "../catalog/retro_catalog_manager.h"
#include "../catalog/catalog_updater.h"
#include "../catalog/catalog_fallback.hpp"
#include "../GameData.hpp"
#include "../config/config.h"
#include "../utils/log.h"
#include "../utils/switch_utils.h"
#include "../utils/completion_sound.h"
#include "../utils/update_journal.h"
#include "../net/http_client.h"
#include "../net/image_downloader.h"
#ifdef TSNX_USE_CUSTOM_ENGINE
#include <engine/engine.h>
#endif
#include <borealis/extern/nlohmann/json.hpp>
#include <fstream>
#include <filesystem>
#include <curl/curl.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>
#include <atomic>
#include <chrono>
#include <cctype>
#include <memory>
#include <mutex>
#ifdef __SWITCH__
#include <switch.h>
#include <unistd.h>
#endif

extern std::string g_nroPath;

namespace ui {

struct AppDownloadProgress {
    std::atomic<uint64_t> downloaded{0};
    std::atomic<uint64_t> total{0};
    std::atomic<uint64_t> speedBps{0};
    std::atomic<size_t> mirrorIdx{0};
    std::atomic<size_t> mirrorTotal{1};
    std::atomic<bool> aborted{false};
    std::mutex hostMtx;
    std::string currentHost;
    std::ofstream* file = nullptr;
};

static std::string extractHostFromUrl(const std::string& url) {
    size_t scheme = url.find("://");
    size_t start = (scheme == std::string::npos) ? 0 : (scheme + 3);
    size_t end = url.find('/', start);
    return (end == std::string::npos) ? url.substr(start) : url.substr(start, end - start);
}

static bool verifyFileSha256Hex(const std::string& filePath, const std::string& expectedHex) {
    if (expectedHex.empty()) return true;
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) return false;

    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
#if MBEDTLS_VERSION_MAJOR >= 3
    if (mbedtls_sha256_starts(&ctx, 0) != 0) {
        mbedtls_sha256_free(&ctx);
        return false;
    }
#else
    if (mbedtls_sha256_starts_ret(&ctx, 0) != 0) {
        mbedtls_sha256_free(&ctx);
        return false;
    }
#endif

    unsigned char buf[16384];
    while (in.read(reinterpret_cast<char*>(buf), sizeof(buf)) || in.gcount() > 0) {
        size_t n = static_cast<size_t>(in.gcount());
        if (n == 0) break;
#if MBEDTLS_VERSION_MAJOR >= 3
        if (mbedtls_sha256_update(&ctx, buf, n) != 0) {
#else
        if (mbedtls_sha256_update_ret(&ctx, buf, n) != 0) {
#endif
            mbedtls_sha256_free(&ctx);
            return false;
        }
    }

    unsigned char digest[32];
#if MBEDTLS_VERSION_MAJOR >= 3
    int finRes = mbedtls_sha256_finish(&ctx, digest);
#else
    int finRes = mbedtls_sha256_finish_ret(&ctx, digest);
#endif
    mbedtls_sha256_free(&ctx);
    if (finRes != 0) return false;

    static const char* kHex = "0123456789abcdef";
    std::string actual;
    actual.reserve(64);
    for (unsigned char b : digest) {
        actual.push_back(kHex[(b >> 4) & 0xF]);
        actual.push_back(kHex[b & 0xF]);
    }
    std::string normExpected;
    normExpected.reserve(expectedHex.size());
    for (char ch : expectedHex) {
        if (!std::isspace(static_cast<unsigned char>(ch))) {
            normExpected.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        }
    }
    return actual == normExpected;
}

AppReleaseInfo fetchLatestAppRelease(const std::string& primaryUrl,
                                     const std::atomic<bool>* cancelFlag) {
    AppReleaseInfo info;
    const auto candidates = catalog::getAppReleaseMetadataUrls(primaryUrl);
    for (const auto& u : candidates) {
        if (cancelFlag && cancelFlag->load()) break;
        net::HttpClient http;
        http.setTimeout(10);
        if (cancelFlag) http.setCancelFlag(cancelFlag);
        auto res = http.httpGet(u);
        info.lastStatus = res.status_code;
        if (res.status_code != 200 || res.body.empty()) {
            std::string errDetail;
            if (res.status_code == 0 && !res.body.empty()) {
                errDetail = " err=" + res.body.substr(0, 160);
            }
            util::logLine("app_update_check: failed host=" + extractHostFromUrl(u) +
                          " http=" + std::to_string(res.status_code) +
                          " curl=" + std::to_string(res.curl_code) + errDetail);
            continue;
        }
        try {
            auto j = nlohmann::json::parse(res.body);
            std::string ver;
            std::string dlUrl;
            if (j.contains("tag_name")) {
                ver = j.value("tag_name", "");
                if (j.contains("assets") && j["assets"].is_array()) {
                    for (const auto& asset : j["assets"]) {
                        std::string assetName = asset.value("name", "");
                        if (assetName.size() >= 4 && assetName.rfind(".nro") == assetName.size() - 4) {
                            dlUrl = asset.value("browser_download_url", "");
                            break;
                        }
                    }
                }
            } else {
                ver = j.value("version", "");
                dlUrl = j.value("url", "");
            }
            if (!dlUrl.empty()) {
                info.ok = true;
                info.version = std::move(ver);
                info.url = std::move(dlUrl);
                info.sha256 = j.value("sha256", "");
                info.sourceUrl = u;
                return info;
            }
        } catch (const std::exception& e) {
            util::logLine("app_update_check: parse error from " + extractHostFromUrl(u) + ": " + e.what());
        }
    }
    return info;
}

static size_t curlWriteCallback(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* prog = static_cast<AppDownloadProgress*>(userdata);
    size_t bytes = size * nmemb;
    if (prog->file && prog->file->is_open()) {
        prog->file->write(static_cast<const char*>(ptr), bytes);
    }
    prog->downloaded += bytes;
    return bytes;
}

static int curlProgressCallback(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    auto* prog = static_cast<AppDownloadProgress*>(clientp);
    if (prog->aborted.load() || g_appExiting.load()) {
        return -1; // abort the transfer
    }
    prog->total = dltotal;
    prog->downloaded = dlnow;
    return 0;
}

static bool copyFileOverwrite(const std::string& src, const std::string& dst) {
    std::ifstream in(src, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        util::logLine("copyFileOverwrite: failed to open src " + src);
        return false;
    }
    
    std::streamsize fileSize = in.tellg();
    in.seekg(0, std::ios::beg);
    
    if (fileSize < 100 * 1024) {
        util::logLine("copyFileOverwrite: src file " + src + " size too small (" + std::to_string(fileSize) + " bytes)");
        return false;
    }
    
    std::ofstream out(dst, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        util::logLine("copyFileOverwrite: failed to open dst " + dst);
        return false;
    }
    
    char buffer[65536];
    std::streamsize copied = 0;
    while (in.read(buffer, sizeof(buffer)) || in.gcount() > 0) {
        std::streamsize bytes = in.gcount();
        if (bytes > 0) {
            out.write(buffer, bytes);
            if (out.fail()) {
                util::logLine("copyFileOverwrite: write failed on dst " + dst);
                out.close();
                in.close();
                return false;
            }
            copied += bytes;
        }
    }
    
    out.flush();
    out.close();
    in.close();
    
    util::logLine("copyFileOverwrite: successfully copied " + std::to_string(copied) + " bytes from " + src + " to " + dst);
    return (copied >= 100 * 1024);
}

void downloadAndInstallAppUpdate(const std::string& url, const std::string& version,
                                 std::function<void(bool)> onFinished,
                                 const std::string& expectedSha256) {
    bool expected = false;
    if (!g_appUpdateRunning.compare_exchange_strong(expected, true)) {
        util::logLine("downloadAndInstallAppUpdate: already running, ignoring duplicate request");
        if (onFinished) onFinished(false);
        return;
    }
    // Abort any in-flight background catalog update so it does not compete with
    // or finish right before installing a new app version.
    g_catalogUpdateCancel.store(true);

    brls::Box* content = new brls::Box();
    content->setAxis(brls::Axis::COLUMN);
    content->setPadding(20);
    content->setAlignItems(brls::AlignItems::CENTER);
    
    brls::Label* statusLabel = new brls::Label();
    statusLabel->setFontSize(16);
    statusLabel->setText(brls::getStr("app/settings/downloading_update", version, "0%"));
    content->addView(statusLabel);
    
    brls::Dialog* progressDialog = new brls::Dialog(content);
    progressDialog->setCancelable(false);
    
    auto progressObj = std::make_shared<AppDownloadProgress>();
    // The Cancel button dismisses (and frees) the dialog by itself; after that
    // nothing may touch progressDialog or statusLabel again.
    auto dialogClosed = std::make_shared<std::atomic<bool>>(false);
    auto timer = std::make_shared<brls::RepeatingTimer>();

    progressDialog->addButton("app/common/cancel"_i18n, [progressObj, dialogClosed, timer]() {
        progressObj->aborted.store(true);
        dialogClosed->store(true);
        timer->stop();
    });

    auto lastSampleTime = std::make_shared<std::chrono::steady_clock::time_point>(std::chrono::steady_clock::now());
    auto lastSampleBytes = std::make_shared<uint64_t>(0);

    timer->setPeriod(200);
    timer->setCallback([progressObj, statusLabel, version, dialogClosed, lastSampleTime, lastSampleBytes]() {
        if (progressObj->aborted.load() || dialogClosed->load()) {
            return;
        }
        
        uint64_t dl = progressObj->downloaded.load();
        uint64_t tot = progressObj->total.load();

        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - *lastSampleTime).count();
        if (dt >= 0.8) {
            uint64_t delta = (dl >= *lastSampleBytes) ? (dl - *lastSampleBytes) : 0;
            progressObj->speedBps.store(static_cast<uint64_t>(delta / dt));
            *lastSampleTime = now;
            *lastSampleBytes = dl;
        }
        uint64_t bps = progressObj->speedBps.load();
        std::string speedStr;
        if (bps >= 1024 * 1024) {
            char sb[32];
            std::snprintf(sb, sizeof(sb), "%.2f MB/s", static_cast<double>(bps) / (1024.0 * 1024.0));
            speedStr = sb;
        } else if (bps > 0) {
            char sb[32];
            std::snprintf(sb, sizeof(sb), "%.1f KB/s", static_cast<double>(bps) / 1024.0);
            speedStr = sb;
        }

        std::string hostStr;
        {
            std::lock_guard<std::mutex> lock(progressObj->hostMtx);
            hostStr = progressObj->currentHost;
        }
        size_t mIdx = progressObj->mirrorIdx.load();
        size_t mTot = progressObj->mirrorTotal.load();

        std::string progressInfo;
        if (tot > 0) {
            double percent = (double)dl / (double)tot * 100.0;
            char pctBuf[32];
            std::snprintf(pctBuf, sizeof(pctBuf), "%.1f%%", percent);
            progressInfo = std::string(pctBuf) + " (" + util::formatFileSize(dl) + " / " + util::formatFileSize(tot) + ")";
        } else {
            progressInfo = util::formatFileSize(dl);
        }
        if (!speedStr.empty()) progressInfo += " · " + speedStr;
        if (!hostStr.empty()) {
            progressInfo += " [" + std::to_string(mIdx + 1) + "/" + std::to_string(mTot) + " " + hostStr + "]";
        }
        statusLabel->setText(brls::getStr("app/settings/downloading_update", version, progressInfo));
    });
    timer->start();
    
    progressDialog->open();
    
    std::string tmpPath = g_nroPath + ".tmp";
    
    brls::async([url, tmpPath, expectedSha256, progressObj, progressDialog, timer, version, dialogClosed, onFinished]() {
        const auto candidates = catalog::getAppReleaseDownloadUrls(url);
        progressObj->mirrorTotal.store(candidates.empty() ? 1 : candidates.size());

        CURLcode res = CURLE_FAILED_INIT;
        long http_code = 0;
        std::string lastHost = extractHostFromUrl(url);
        int64_t lastElapsedMs = 0;
        bool validDownloadedFile = false;
        
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (progressObj->aborted.load() || g_appExiting.load()) break;

            const std::string& candidateUrl = candidates[i];
            lastHost = extractHostFromUrl(candidateUrl);
            {
                std::lock_guard<std::mutex> lock(progressObj->hostMtx);
                progressObj->currentHost = lastHost;
            }
            progressObj->mirrorIdx.store(i);
            progressObj->downloaded.store(0);
            progressObj->total.store(0);
            progressObj->speedBps.store(0);

            std::error_code rmEc;
            std::filesystem::remove(tmpPath, rmEc);

            res = CURLE_FAILED_INIT;
            http_code = 0;
            auto attemptStart = std::chrono::steady_clock::now();

            CURL* curl = curl_easy_init();
            if (curl) {
                std::error_code dirEc;
                std::filesystem::create_directories(std::filesystem::path(tmpPath).parent_path(), dirEc);

                std::ofstream file(tmpPath, std::ios::binary | std::ios::trunc);
                if (file.is_open()) {
                    progressObj->file = &file;

                    struct curl_slist* headers = nullptr;
                    headers = curl_slist_append(headers, "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36");

                    curl_easy_setopt(curl, CURLOPT_URL, candidateUrl.c_str());
                    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
                    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
                    curl_easy_setopt(curl, CURLOPT_WRITEDATA, progressObj.get());
                    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
                    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlProgressCallback);
                    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, progressObj.get());
                    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
                    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
                    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
                    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
                    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);
                    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
                    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 131072L);
                    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
                    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
                    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

                    res = curl_easy_perform(curl);
                    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
                    file.flush();
                    file.close();
                    progressObj->file = nullptr;
                    curl_slist_free_all(headers);
                }
                curl_easy_cleanup(curl);
            }

            lastElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - attemptStart).count();

            if (progressObj->aborted.load() || g_appExiting.load()) {
                util::logLine("downloadAndInstallAppUpdate: aborted host=" + lastHost +
                              " mirror=" + std::to_string(i + 1) + "/" + std::to_string(candidates.size()) +
                              " curl=" + std::to_string(res) + " (" + curl_easy_strerror(res) + ")" +
                              " http=" + std::to_string(http_code) +
                              " bytes=" + std::to_string(progressObj->downloaded.load()) +
                              "/" + std::to_string(progressObj->total.load()) +
                              " elapsed=" + std::to_string(lastElapsedMs) + "ms");
                break;
            }

            bool nroOk = (res == CURLE_OK && http_code == 200 && util::isValidNroFile(tmpPath));
            bool shaOk = nroOk && verifyFileSha256Hex(tmpPath, expectedSha256);
            util::logLine("downloadAndInstallAppUpdate: attempt " + std::to_string(i + 1) + "/" + std::to_string(candidates.size()) +
                          " host=" + lastHost + " curl=" + std::to_string(res) +
                          " (" + curl_easy_strerror(res) + ")" +
                          " http=" + std::to_string(http_code) +
                          " bytes=" + std::to_string(progressObj->downloaded.load()) +
                          " nro=" + (nroOk ? "ok" : "bad") +
                          (expectedSha256.empty() ? std::string() : (shaOk ? " sha=ok" : " sha=MISMATCH")) +
                          " elapsed=" + std::to_string(lastElapsedMs) + "ms");

            if (shaOk) {
                validDownloadedFile = true;
                break;
            }
            if (res == CURLE_OK && http_code == 200) {
                // Proxy or mirror returned an invalid/corrupted payload: try next candidate
                res = CURLE_RECV_ERROR;
            }
            std::filesystem::remove(tmpPath, rmEc);
        }
        
        bool userCancelled = progressObj->aborted.load();
        progressObj->aborted.store(true);

        if (g_appExiting.load()) {
            std::error_code ec;
            std::filesystem::remove(tmpPath, ec);
            g_appUpdateRunning.store(false);
            return;
        }
        
        uint64_t finalDl = progressObj->downloaded.load();
        uint64_t finalTot = progressObj->total.load();
        brls::sync([res, http_code, tmpPath, lastHost, finalDl, finalTot, lastElapsedMs, validDownloadedFile, progressDialog, timer, userCancelled, dialogClosed, onFinished]() {
            timer->stop();
            if (dialogClosed->load()) {
                std::error_code ec;
                std::filesystem::remove(tmpPath, ec);
                util::logLine("downloadAndInstallAppUpdate: cancelled by user (host=" + lastHost +
                              " bytes=" + std::to_string(finalDl) + "/" + std::to_string(finalTot) +
                              " curl=" + std::to_string(res) + " http=" + std::to_string(http_code) +
                              " elapsed=" + std::to_string(lastElapsedMs) + "ms)");
                util::updateJournal("download cancelled: host=" + lastHost + " bytes=" + std::to_string(finalDl) +
                                    " curl=" + std::to_string(res) + " http=" + std::to_string(http_code));
                g_appUpdateRunning.store(false);
                if (onFinished) onFinished(false);
                return;
            }
            progressDialog->close([res, http_code, tmpPath, lastHost, finalDl, validDownloadedFile, userCancelled, onFinished]() {
                if (userCancelled) {
                    std::error_code ec;
                    std::filesystem::remove(tmpPath, ec);
                    util::logLine("downloadAndInstallAppUpdate: cancelled by user (host=" + lastHost +
                                  " bytes=" + std::to_string(finalDl) + " curl=" + std::to_string(res) +
                                  " http=" + std::to_string(http_code) + ")");
                    g_appUpdateRunning.store(false);
                    if (onFinished) onFinished(false);
                    return;
                }
                
                struct stat st;
                bool haveFile = (stat(tmpPath.c_str(), &st) == 0);
                bool fileValid = validDownloadedFile && haveFile;

                util::updateJournal("download: host=" + lastHost + " curl=" + std::to_string(res) + " http=" + std::to_string(http_code) +
                                    " size=" + (haveFile ? std::to_string(st.st_size) : "none") +
                                    (fileValid ? " nro=ok" : " nro=INVALID"));
                
                if (res == CURLE_OK && http_code == 200 && fileValid) {
                    try {
                        std::string updatePath = g_nroPath + ".update";
                        
                        std::remove(updatePath.c_str());
                        int renRes = ::rename(tmpPath.c_str(), updatePath.c_str());
                        bool updateSaved = false;
                        if (renRes == 0) {
                            updateSaved = true;
                            util::logLine("downloadAndInstallAppUpdate: successfully renamed tmp to " + updatePath);
                        } else {
                            util::logLine("downloadAndInstallAppUpdate: rename failed (res=" + std::to_string(renRes) + "), falling back to copyFileOverwrite");
                            updateSaved = copyFileOverwrite(tmpPath, updatePath);
                            std::remove(tmpPath.c_str());
                        }
                        
                        if (updateSaved) {
#ifdef __SWITCH__
                            fsdevCommitDevice("sdmc");
#endif
                            util::updateJournal("download: saved " + updatePath);
                            g_appUpdatePendingRestart.store(true);
                            g_appUpdateRunning.store(false);
                            if (onFinished) onFinished(true);
                            brls::Dialog* pendingDialog = new brls::Dialog("app/settings/update_downloaded_restart"_i18n);
                            pendingDialog->addButton("app/settings/restart_btn"_i18n, []() {
                                util::updateJournal("user chose restart-and-update");
                                g_relaunchAfterUpdate.store(true);
                                brls::Application::quit();
                            });
                            pendingDialog->addButton("app/settings/later_btn"_i18n, []() {});
                            pendingDialog->open();
                        } else {
                            g_appUpdateRunning.store(false);
                            if (onFinished) onFinished(false);
                            brls::Dialog* errDialog = new brls::Dialog("app/settings/update_save_error"_i18n);
                            errDialog->addButton("app/common/ok"_i18n, []() {});
                            errDialog->open();
                        }
                    } catch (const std::exception& e) {
                        g_appUpdateRunning.store(false);
                        if (onFinished) onFinished(false);
                        brls::Dialog* errDialog = new brls::Dialog(brls::getStr("app/settings/update_replace_exception", std::string(e.what())));
                        errDialog->addButton("app/common/ok"_i18n, []() {});
                        errDialog->open();
                    }
                } else {
                    std::error_code ec;
                    std::filesystem::remove(tmpPath, ec);
                    
                    std::string errMsg = "app/settings/update_download_failed"_i18n;
                    if (res != CURLE_OK) {
                        errMsg += brls::getStr("app/settings/update_curl_error", std::to_string(res));
                    } else if (http_code != 200) {
                        errMsg += brls::getStr("app/settings/update_http_status", std::to_string(http_code));
                    } else if (!fileValid) {
                        errMsg += brls::getStr("app/settings/update_file_corrupted", (haveFile ? std::to_string(st.st_size) : "0"));
                    }
                    g_appUpdateRunning.store(false);
                    if (onFinished) onFinished(false);
                    brls::Dialog* errDialog = new brls::Dialog(errMsg);
                    errDialog->addButton("app/common/ok"_i18n, []() {});
                    errDialog->open();
                }
            });
        });
    });
}

namespace {

// Возвращает ScrollingFrame с внутренней колонкой для размещения настроек.
static brls::ScrollingFrame* makeTabBox(brls::Box** out_box) {
    auto* scroll = new brls::ScrollingFrame();
    scroll->setWidth(brls::View::AUTO);
    scroll->setHeight(brls::View::AUTO);

    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setWidth(10000);
    box->setHeight(brls::View::AUTO);
    box->setPaddingTop(30);
    box->setPaddingRight(40);
    box->setPaddingBottom(40);
    box->setPaddingLeft(40);
    box->setAlignItems(brls::AlignItems::STRETCH);

    scroll->setContentView(box);
    if (out_box) *out_box = box;
    return scroll;
}

} // namespace

SettingsTab::SettingsTab() {
    aliveToken_ = std::make_shared<bool>(true);
    // Компактный сайдбар категорий в виде стеклянной рамки дашборда
    brls::getStyle().addMetric("brls/tab_frame/sidebar_width", 260.0f);
    brls::getStyle().addMetric("brls/sidebar/padding_top", 16.0f);
    brls::getStyle().addMetric("brls/sidebar/padding_bottom", 16.0f);
    brls::getStyle().addMetric("brls/sidebar/padding_left", 20.0f);
    brls::getStyle().addMetric("brls/sidebar/padding_right", 20.0f);
    brls::getStyle().addMetric("brls/sidebar/item_height", 56.0f);
    brls::getStyle().addMetric("brls/sidebar/item_font_size", 19.0f);
    brls::getStyle().addMetric("brls/sidebar/item_accent_margin_sides", 10.0f);
}

SettingsTab::~SettingsTab() {
    if (aliveToken_) {
        *aliveToken_ = false;
    }
}

void SettingsTab::onContentAvailable() {
    brls::View* sidebar = tabFrame->getView("brls/tab_frame/sidebar");
    if (sidebar) {
        sidebar->setBackground(brls::ViewBackground::SIDEBAR);
        sidebar->setMarginRight(24.0f);
        sidebar->setCornerRadius(14.0f);
    }

    tabFrame->addTab("app/settings/cat_general"_i18n, [this]() { return buildGeneralTab(); });
    tabFrame->addTab("app/settings/cat_updates"_i18n, [this]() { return buildUpdatesTab(); });
    tabFrame->addTab("app/settings/cat_appearance"_i18n, [this]() { return buildAppearanceTab(); });
    tabFrame->addTab("app/settings/cat_downloads"_i18n, [this]() { return buildDownloadsTab(); });
    tabFrame->addTab("app/settings/cat_retro"_i18n, [this]() { return buildRetroTab(); });
    tabFrame->addTab("app/settings/cat_storage"_i18n, [this]() { return buildStorageTab(); });
    tabFrame->addTab("app/settings/cat_report"_i18n, [this]() { return buildReportTab(); });
    tabFrame->addTab("app/settings/cat_about"_i18n, [this]() { return buildAboutTab(); });
}

static void addSettingsSectionHeader(brls::Box* parent, const std::string& title) {
    auto* header = new brls::Label();
    header->setFontSize(16.0f);
    header->setText(title);
    header->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    header->setMarginTop(20.0f);
    header->setMarginBottom(8.0f);
    parent->addView(header);
}

brls::View* SettingsTab::buildGeneralTab() {
    auto& cfg = config::ConfigManager::instance();
    brls::Box* box = nullptr;
    brls::ScrollingFrame* scroll = makeTabBox(&box);

    // ── Секция Язык ──────────────────────────────────────────────────
    addSettingsSectionHeader(box, "app/settings/sec_language"_i18n);

    // Язык интерфейса
    std::vector<std::string> languages = {
        "app/settings/lang_auto"_i18n,
        "app/settings/lang_ru"_i18n,
        "app/settings/lang_en"_i18n,
        "app/settings/lang_es"_i18n,
        "app/settings/lang_fr"_i18n,
        "app/settings/lang_de"_i18n,
        "app/settings/lang_it"_i18n,
        "app/settings/lang_pt_br"_i18n,
        "app/settings/lang_zh_hans"_i18n,
        "app/settings/lang_ja"_i18n,
        "app/settings/lang_ar"_i18n,
        "app/settings/lang_hu"_i18n,
        "繁體中文",
        "Tiếng Việt",
        "Українська"
    };
    int initialLang = 0;
    std::string curLang = cfg.getLanguage();
    if (curLang == "ru") initialLang = 1;
    else if (curLang == "en-US" || curLang == "en") initialLang = 2;
    else if (curLang == "es") initialLang = 3;
    else if (curLang == "fr") initialLang = 4;
    else if (curLang == "de") initialLang = 5;
    else if (curLang == "it") initialLang = 6;
    else if (curLang == "pt-BR" || curLang == "pt") initialLang = 7;
    else if (curLang == "zh-Hans" || curLang == "zh-CN" || curLang == "zh") initialLang = 8;
    else if (curLang == "ja") initialLang = 9;
    else if (curLang == "ar") initialLang = 10;
    else if (curLang == "hu") initialLang = 11;
    else if (curLang == "zh-Hant" || curLang == "zh-TW" || curLang == "zh-HK") initialLang = 12;
    else if (curLang == "vi") initialLang = 13;
    else if (curLang == "ua" || curLang == "uk") initialLang = 14;

    auto* languageCell = new brls::SelectorCell();
    languageCell->init("app/settings/language"_i18n, languages, initialLang, [](int selected) {}, [&cfg](int selected) {
        std::string newLang = "auto";
        if (selected == 1) newLang = "ru";
        else if (selected == 2) newLang = "en-US";
        else if (selected == 3) newLang = "es";
        else if (selected == 4) newLang = "fr";
        else if (selected == 5) newLang = "de";
        else if (selected == 6) newLang = "it";
        else if (selected == 7) newLang = "pt-BR";
        else if (selected == 8) newLang = "zh-Hans";
        else if (selected == 9) newLang = "ja";
        else if (selected == 10) newLang = "ar";
        else if (selected == 11) newLang = "hu";
        else if (selected == 12) newLang = "zh-Hant";
        else if (selected == 13) newLang = "vi";
        else if (selected == 14) newLang = "ua";

        if (newLang != cfg.getLanguage()) {
            const std::string prevCatalogUrl = cfg.getEffectiveCatalogSourceUrl();
            cfg.setLanguage(newLang);

            // Switch locale in Borealis engine immediately
            brls::Application::setLocale(newLang);

            if (cfg.getEffectiveCatalogSourceUrl() != prevCatalogUrl) {
                catalog::CatalogUpdater::instance().reloadForActiveLanguage();
            }

            // Instantly recreate SettingsTab in the new locale
            brls::Application::popActivity(brls::TransitionAnimation::NONE, []() {
                brls::Application::pushActivity(new ui::SettingsTab(), brls::TransitionAnimation::NONE);
            });
        }
    });
    box->addView(languageCell);

    // Язык каталога игр Switch
    std::vector<std::string> catalogLanguages = {
        "app/settings/catalog_lang_auto"_i18n,
        "app/settings/lang_ru"_i18n,
        "app/settings/lang_en"_i18n,
        "app/settings/lang_es"_i18n,
        "app/settings/lang_fr"_i18n,
        "app/settings/lang_de"_i18n,
        "app/settings/lang_it"_i18n,
        "app/settings/lang_pt_br"_i18n,
        "app/settings/lang_zh_hans"_i18n
    };
    int initialCatalogLang = 0;
    std::string curCatLang = cfg.getCatalogLanguage();
    if (curCatLang == "ru") initialCatalogLang = 1;
    else if (curCatLang == "en") initialCatalogLang = 2;
    else if (curCatLang == "es") initialCatalogLang = 3;
    else if (curCatLang == "fr") initialCatalogLang = 4;
    else if (curCatLang == "de") initialCatalogLang = 5;
    else if (curCatLang == "it") initialCatalogLang = 6;
    else if (curCatLang == "pt-BR") initialCatalogLang = 7;
    else if (curCatLang == "zh-Hans") initialCatalogLang = 8;

    auto* catalogLangCell = new brls::SelectorCell();
    catalogLangCell->init("app/settings/catalog_language"_i18n, catalogLanguages, initialCatalogLang, [](int) {}, [&cfg](int selected) {
        static const char* const kCodes[] = {
            "auto", "ru", "en", "es", "fr", "de", "it", "pt-BR", "zh-Hans"
        };
        std::string newCatLang = (selected >= 0 && selected < 9) ? kCodes[selected] : "auto";
        if (newCatLang != cfg.getCatalogLanguage()) {
            const std::string prevUrl = cfg.getEffectiveCatalogSourceUrl();
            cfg.setCatalogLanguage(newCatLang);
            if (cfg.hasCustomCatalogSourceUrl()) {
                brls::Application::notify("app/settings/catalog_lang_custom_url_note"_i18n);
            } else if (cfg.getEffectiveCatalogSourceUrl() != prevUrl) {
                catalog::CatalogUpdater::instance().reloadForActiveLanguage();
            }
        }
    });
    box->addView(catalogLangCell);

    // ── Секция Управление и отклик ──────────────────────────────────
    addSettingsSectionHeader(box, "app/settings/sec_feedback"_i18n);

    // Вибрация Joy-Con / контроллеров
    auto* rumbleCell = new brls::BooleanCell();
    rumbleCell->init("app/settings/joycon_rumble"_i18n, cfg.getRumbleEnabled(), [&cfg](bool value) {
        cfg.setRumbleEnabled(value);
        if (value) {
            util::triggerHapticFeedback(3);
        }
    });
    box->addView(rumbleCell);

    // Встроенная экранная клавиатура (обход системной клавиатуры на проблемных прошивках)
    auto* builtinKbdCell = new brls::BooleanCell();
    builtinKbdCell->init("app/settings/use_builtin_keyboard"_i18n, cfg.getUseBuiltinKeyboard(), [&cfg](bool value) {
        cfg.setUseBuiltinKeyboard(value);
    });
    box->addView(builtinKbdCell);

    auto* builtinKbdHint = new brls::Label();
    builtinKbdHint->setText("app/settings/use_builtin_keyboard_hint"_i18n);
    builtinKbdHint->setFontSize(14.0f);
    builtinKbdHint->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    builtinKbdHint->setMarginTop(6.0f);
    builtinKbdHint->setMarginBottom(14.0f);
    builtinKbdHint->setMarginLeft(16.0f);
    builtinKbdHint->setMarginRight(16.0f);
    box->addView(builtinKbdHint);

    return scroll;
}

// Release list of the same repository as the update URL
// (".../releases/latest" -> ".../releases?per_page=20").
static std::string testReleasesUrl(const std::string& latestUrl) {
    const std::string suffix = "/releases/latest";
    std::string base = latestUrl;
    if (base.size() < suffix.size() || base.compare(base.size() - suffix.size(), suffix.size(), suffix) != 0) {
        base = config::ConfigManager::DEFAULT_APP_UPDATE_URL;
    }
    return base.substr(0, base.size() - suffix.size()) + "/releases?per_page=20";
}

// Hidden: newest pre-release or release built from the "test" branch that has
// an .nro. releases/latest skips pre-releases, so regular users never get it.
static void openTestBuildInstaller(const std::string& latestUrl) {
    brls::Application::notify("app/settings/test_build_fetch"_i18n);
    std::string listUrl = testReleasesUrl(latestUrl);
    brls::async([listUrl]() {
        util::logLine("testBuild: fetching " + listUrl);
        net::HttpClient http;
        auto res = http.httpGet(listUrl);
        bool fetched = res.status_code == 200 && !res.body.empty();
        std::string version, url, date;
        if (fetched) {
            try {
                auto list = nlohmann::json::parse(res.body);
                if (list.is_array()) {
                    for (const auto& r : list) {
                        if (r.value("draft", false)) continue;
                        bool isTest = r.value("prerelease", false) || r.value("target_commitish", "") == "test";
                        if (!isTest || !r.contains("assets") || !r["assets"].is_array()) continue;
                        for (const auto& asset : r["assets"]) {
                            std::string name = asset.value("name", "");
                            if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".nro") == 0) {
                                url = asset.value("browser_download_url", "");
                                break;
                            }
                        }
                        if (url.empty()) continue;
                        version = r.value("tag_name", "test");
                        std::string iso = r.value("published_at", "");
                        if (iso.size() >= 10) date = iso.substr(8, 2) + "." + iso.substr(5, 2) + "." + iso.substr(0, 4);
                        break;
                    }
                }
            } catch (const std::exception& e) {
                util::logLine("testBuild: parse error: " + std::string(e.what()));
                fetched = false;
            }
        } else {
            util::logLine("testBuild: fetch failed, status=" + std::to_string(res.status_code));
        }
        util::logLine("testBuild: " + (url.empty() ? std::string("none") : version + " " + url));

        brls::sync([fetched, version, url, date]() {
            if (url.empty()) {
                brls::Dialog* d = new brls::Dialog(fetched ? "app/settings/test_build_none"_i18n
                                                           : "app/settings/update_check_failed"_i18n);
                d->addButton("app/common/ok"_i18n, []() {});
                d->open();
                return;
            }
            brls::Dialog* dialog = new brls::Dialog(brls::getStr("app/settings/test_build_confirm", version, date));
            dialog->addButton("app/common/yes"_i18n, [url, version]() {
                util::updateJournal("test build chosen: " + version);
                downloadAndInstallAppUpdate(url, version);
            });
            dialog->addButton("app/common/no"_i18n, []() {});
            dialog->open();
        });
    });
}

brls::View* SettingsTab::buildUpdatesTab() {
    auto& cfg = config::ConfigManager::instance();
    brls::Box* box = nullptr;
    brls::ScrollingFrame* scroll = makeTabBox(&box);

    // ── Приложение ──────────────────────────────────────────────────
    addSettingsSectionHeader(box, "app/settings/sec_app_update"_i18n);

    // Авто-проверка обновлений приложения
    auto* autoAppUpdateCell = new brls::BooleanCell();
    autoAppUpdateCell->init("app/settings/auto_app_update"_i18n, cfg.getAutoAppUpdate(), [&cfg](bool value) {
        cfg.setAutoAppUpdate(value);
    });
    box->addView(autoAppUpdateCell);

    // Принудительное обновление приложения (с GitHub)
    auto* forceAppUpdateCell = new brls::DetailCell();
    forceAppUpdateCell->setText("app/settings/force_app_update"_i18n);
    forceAppUpdateCell->setDetailText("app/settings/force_app_update_desc"_i18n);
    forceAppUpdateCell->registerClickAction([&cfg](brls::View* view) {
        brls::Application::notify("app/settings/force_app_update_fetch"_i18n);
        std::string updateUrl = cfg.getEffectiveAppUpdateUrl();
        brls::async([updateUrl]() {
            AppReleaseInfo rel = fetchLatestAppRelease(updateUrl, &g_appExiting);
            if (rel.ok && !rel.url.empty()) {
                brls::sync([url = rel.url, version = rel.version, sha256 = rel.sha256]() {
                    std::string promptVer = !version.empty() ? version : "latest";
                    std::string msg = brls::getStr("app/settings/force_app_update_confirm", promptVer);
                    brls::Dialog* dialog = new brls::Dialog(msg);
                    dialog->addButton("app/common/yes"_i18n, [url, version, sha256]() {
                        downloadAndInstallAppUpdate(url, version, nullptr, sha256);
                    });
                    dialog->addButton("app/common/no"_i18n, []() {});
                    dialog->open();
                });
                return;
            }
            util::logLine("forceAppUpdate: fetch failed, status=" + std::to_string(rel.lastStatus));

            brls::sync([]() {
                brls::Dialog* errDialog = new brls::Dialog("app/settings/update_check_failed"_i18n);
                errDialog->addButton("app/common/ok"_i18n, []() {});
                errDialog->open();
            });
        });
        return true;
    });
    // Hidden: ZR pressed 5 times within 2.5 s on this cell offers the test build.
    auto zrTaps = std::make_shared<std::pair<int, std::chrono::steady_clock::time_point>>(0, std::chrono::steady_clock::time_point{});
    forceAppUpdateCell->registerAction("", brls::ControllerButton::BUTTON_RT, [zrTaps, &cfg](brls::View*) {
        auto now = std::chrono::steady_clock::now();
        if (zrTaps->first == 0 || now - zrTaps->second > std::chrono::milliseconds(2500)) {
            zrTaps->first = 0;
            zrTaps->second = now;
        }
        if (++zrTaps->first >= 5) {
            zrTaps->first = 0;
            openTestBuildInstaller(cfg.getEffectiveAppUpdateUrl());
        }
        return true;
    }, true);
    box->addView(forceAppUpdateCell);

    // ── Каталог игр ─────────────────────────────────────────────────
    addSettingsSectionHeader(box, "app/settings/sec_catalog_update"_i18n);

    // URL каталога JSON
    auto* catalogUrlCell = new brls::DetailCell();
    catalogUrlCell->setText("app/settings/catalog_url"_i18n);
    auto updateCatalogUrlDisplay = [catalogUrlCell, &cfg, alive = aliveToken_]() {
        if (!alive || !*alive) return;
        std::string url = cfg.getCatalogSourceUrl();
        if (url.empty()) {
            url = cfg.getEffectiveCatalogSourceUrl();
        }
        if (url.length() > 35) {
            url = url.substr(0, 32) + "...";
        }
        catalogUrlCell->setDetailText(url);
    };
    updateCatalogUrlDisplay();
    catalogUrlCell->registerClickAction([updateCatalogUrlDisplay, &cfg, alive = aliveToken_](brls::View* view) {
        ui::openTextInput(
            [updateCatalogUrlDisplay, &cfg, alive](std::string text) {
                if (!alive || !*alive) return;
                if (!text.empty()) {
                    {
                        config::ConfigManager::ScopedSaveBatch batch(cfg);
                        if (text == "default" || text == "reset") {
                            cfg.setCatalogSourceUrl("");
                        } else {
                            cfg.setCatalogSourceUrl(text);
                        }
                        cfg.setLastCatalogUpdateDate(""); // Force catalog refresh with new URL
                    }
                    brls::Application::notify("app/settings/catalog_url_updated"_i18n);
                    updateCatalogUrlDisplay();
                }
            },
            "app/settings/catalog_url_dialog_title"_i18n,
            "app/settings/catalog_url_hint"_i18n,
            255,
            cfg.getCatalogSourceUrl(),
            0
        );
        return true;
    });
    box->addView(catalogUrlCell);

    // Выбор приоритетного зеркала каталогов и обложек (GitHub / jsDelivr / GitLab)
    {
        const std::vector<std::string> mirrorModes = {"auto", "github", "jsdelivr", "gitlab"};
        const std::vector<std::string> mirrorLabels = {
            "app/settings/catalog_mirror_auto"_i18n,
            "app/settings/catalog_mirror_github"_i18n,
            "app/settings/catalog_mirror_jsdelivr"_i18n,
            "app/settings/catalog_mirror_gitlab"_i18n
        };
        int initialMirrorIdx = 0;
        const std::string currentMirror = cfg.getCatalogMirrorMode();
        for (size_t i = 0; i < mirrorModes.size(); ++i) {
            if (mirrorModes[i] == currentMirror) {
                initialMirrorIdx = static_cast<int>(i);
                break;
            }
        }
        auto* mirrorCell = new brls::SelectorCell();
        mirrorCell->init("app/settings/catalog_mirror"_i18n, mirrorLabels, initialMirrorIdx, [](int) {}, [&cfg, mirrorModes](int selected) {
            if (selected >= 0 && static_cast<size_t>(selected) < mirrorModes.size()) {
                cfg.setCatalogMirrorMode(mirrorModes[selected]);
                net::ImageDownloader::instance().clearHostCooldowns();
            }
        });
        box->addView(mirrorCell);
    }

    // Обновление каталога игр (принудительное обновление)
    auto* catalogUpdateCell = new brls::DetailCell();
    catalogUpdateCell->setText("app/settings/update_catalog_btn"_i18n);
    auto updateCatalogStatusDisplay = [catalogUpdateCell, alive = aliveToken_]() {
        if (!alive || !*alive) return;
        auto snap = getCatalogSnapshot();
        size_t gameCount = snap ? snap->size() : 0;
        catalogUpdateCell->setDetailText(brls::getStr("app/catalog/games_count", std::to_string(gameCount)));
    };
    updateCatalogStatusDisplay();
    catalogUpdateCell->registerClickAction([updateCatalogStatusDisplay, alive = aliveToken_](brls::View* view) {
        if (g_appUpdateRunning.load()) {
            return true;
        }
        if (catalog::CatalogUpdater::instance().isUpdateRunning()) {
            brls::Application::notify("app/catalog/updating_db"_i18n);
            return true;
        }

        auto* dialog = new brls::Dialog("app/settings/update_catalog_dialog_msg"_i18n);
        dialog->addButton("app/settings/update_catalog_fast_diff"_i18n, [updateCatalogStatusDisplay, alive]() {
            catalog::CatalogUpdater::instance().startUpdate(
                catalog::CatalogUpdateMode::ForceDiff,
                [updateCatalogStatusDisplay, alive](const catalog::CatalogUpdateResult& res) {
                    if (alive && *alive) {
                        updateCatalogStatusDisplay();
                    }
                },
                true
            );
        });
        dialog->addButton("app/settings/update_catalog_full"_i18n, [updateCatalogStatusDisplay, alive]() {
            catalog::CatalogUpdater::instance().startUpdate(
                catalog::CatalogUpdateMode::ForceFull,
                [updateCatalogStatusDisplay, alive](const catalog::CatalogUpdateResult& res) {
                    if (alive && *alive) {
                        updateCatalogStatusDisplay();
                    }
                },
                true
            );
        });
        dialog->addButton("app/common/cancel"_i18n, []() {});
        dialog->open();
        return true;
    });
    box->addView(catalogUpdateCell);

    return scroll;
}

brls::View* SettingsTab::buildAppearanceTab() {
    auto& tm = ThemeManager::instance();
    brls::Box* box = nullptr;
    brls::ScrollingFrame* scroll = makeTabBox(&box);

    // 1. Цветовая тема (Theme Preset)
    const auto& allThemes = tm.getAllThemes();
    std::vector<std::string> themeNames;
    int initialThemeIdx = 0;
    std::string curTheme = tm.getCurrentThemeId();
    for (size_t i = 0; i < allThemes.size(); ++i) {
        themeNames.push_back(brls::getStr(allThemes[i].nameKey));
        if (allThemes[i].id == curTheme) {
            initialThemeIdx = static_cast<int>(i);
        }
    }

    auto* themeCell = new brls::SelectorCell();
    themeCell->init("app/appearance/theme_title"_i18n, themeNames, initialThemeIdx, [](int selected) {}, [&tm, allThemes, this](int selected) {
        if (selected >= 0 && selected < static_cast<int>(allThemes.size())) {
            std::string newId = allThemes[selected].id;
            if (newId != tm.getCurrentThemeId()) {
                tm.setTheme(newId);
                brls::Application::notify("app/appearance/theme_applied"_i18n);
                // Instantly recreate SettingsTab to reflect updated theme colors in sidebar and controls
                brls::Application::popActivity(brls::TransitionAnimation::NONE, []() {
                    auto* newSettings = new ui::SettingsTab();
                    brls::Application::pushActivity(newSettings, brls::TransitionAnimation::NONE);
                });
            }
        }
    });
    box->addView(themeCell);

    // 2. Отображать нижнюю информационную панель в главном меню
    auto& cfg = config::ConfigManager::instance();
    auto* showDashboardCell = new brls::BooleanCell();
    showDashboardCell->init("app/appearance/show_bottom_dashboard"_i18n, cfg.getShowBottomDashboard(), [&cfg](bool value) {
        cfg.setShowBottomDashboard(value);
    });
    box->addView(showDashboardCell);

    // Размер шрифта (Font Scale)
    std::vector<std::string> fontScaleOptions = {
        "app/appearance/font_scale_0"_i18n,
        "app/appearance/font_scale_1"_i18n,
        "app/appearance/font_scale_2"_i18n
    };
    int initialFontScaleIdx = cfg.getFontScale();
    if (initialFontScaleIdx < 0 || initialFontScaleIdx >= static_cast<int>(fontScaleOptions.size())) {
        initialFontScaleIdx = 0;
    }

    auto* fontScaleCell = new brls::SelectorCell();
    fontScaleCell->init("app/appearance/font_scale_title"_i18n, fontScaleOptions, initialFontScaleIdx, [](int selected) {}, [&cfg](int selected) {
        if (selected != cfg.getFontScale()) {
            cfg.setFontScale(selected);
            brls::Application::notify("app/appearance/font_scale_applied"_i18n);
        }
    });
    box->addView(fontScaleCell);

    // 3. Фоновое изображение (Wallpaper Preset)
    std::vector<std::string> bgOptions;
    std::vector<std::string> bgModes;
    bgOptions.push_back("app/appearance/bg_auto"_i18n);
    bgModes.push_back("auto");
    for (const auto& th : allThemes) {
        bgOptions.push_back(brls::getStr(th.nameKey));
        bgModes.push_back(th.id);
    }
    bgOptions.push_back("app/appearance/bg_custom"_i18n);
    bgModes.push_back("custom");

    std::string curBgMode = tm.getBackgroundMode();
    int initialBgIdx = 0;
    for (size_t i = 0; i < bgModes.size(); ++i) {
        if (bgModes[i] == curBgMode) {
            initialBgIdx = static_cast<int>(i);
            break;
        }
    }

    auto* customFileCell = new brls::DetailCell();
    customFileCell->setText("app/appearance/choose_file"_i18n);

    auto updateCustomFileDisplay = [customFileCell, &tm]() {
        std::string p = tm.getCustomBackgroundPath();
        if (p.empty()) {
            p = "app/appearance/no_file_selected"_i18n;
        } else if (p.length() > 38) {
            p = "..." + p.substr(p.length() - 35);
        }
        customFileCell->setDetailText(p);
    };
    updateCustomFileDisplay();

    customFileCell->registerClickAction([updateCustomFileDisplay](brls::View* view) {
        brls::Application::pushActivity(new ui::BackgroundFilePicker());
        return true;
    });

    auto* bgCell = new brls::SelectorCell();
    bgCell->init("app/appearance/bg_title"_i18n, bgOptions, initialBgIdx, [](int selected) {}, [&tm, customFileCell, bgModes](int selected) {
        if (selected >= 0 && selected < static_cast<int>(bgModes.size())) {
            std::string mode = bgModes[selected];
            tm.setBackgroundMode(mode);
            customFileCell->setVisibility((mode == "custom") ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
            brls::Application::notify("app/appearance/bg_applied"_i18n);
        }
    });
    box->addView(bgCell);

    customFileCell->setVisibility((bgModes[initialBgIdx] == "custom") ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    box->addView(customFileCell);

    // Размытие фона (Background Blur)
    std::vector<std::string> blurOptions = {
        "app/appearance/bg_blur_0"_i18n,
        "app/appearance/bg_blur_1"_i18n,
        "app/appearance/bg_blur_2"_i18n,
        "app/appearance/bg_blur_3"_i18n
    };
    int initialBlurIdx = tm.getBackgroundBlurLevel();
    if (initialBlurIdx < 0 || initialBlurIdx >= static_cast<int>(blurOptions.size())) initialBlurIdx = 0;

    auto* bgBlurCell = new brls::SelectorCell();
    bgBlurCell->init("app/appearance/bg_blur_title"_i18n, blurOptions, initialBlurIdx, [](int selected) {}, [&tm](int selected) {
        tm.setBackgroundBlurLevel(selected);
        brls::Application::notify("app/appearance/bg_blur_applied"_i18n);
    });
    box->addView(bgBlurCell);

    // Затемнение фона в главном меню (Background Dimming)
    std::vector<std::string> dimOptions = {
        "app/appearance/bg_dim_0"_i18n,
        "app/appearance/bg_dim_1"_i18n,
        "app/appearance/bg_dim_2"_i18n,
        "app/appearance/bg_dim_3"_i18n,
        "app/appearance/bg_dim_4"_i18n
    };
    int initialDimIdx = tm.getBackgroundDimLevel();
    if (initialDimIdx < 0 || initialDimIdx >= static_cast<int>(dimOptions.size())) initialDimIdx = 2;

    auto* bgDimCell = new brls::SelectorCell();
    bgDimCell->init("app/appearance/bg_dim_title"_i18n, dimOptions, initialDimIdx, [](int selected) {}, [&tm](int selected) {
        tm.setBackgroundDimLevel(selected);
        brls::Application::notify("app/appearance/bg_dim_applied"_i18n);
    });
    box->addView(bgDimCell);

    // 3. Сброс фона на стандартный
    auto* resetBgCell = new brls::DetailCell();
    resetBgCell->setText("app/appearance/reset_bg"_i18n);
    resetBgCell->registerClickAction([this, &tm](brls::View* view) {
        tm.setBackgroundMode("auto");
        tm.setCustomBackgroundPath("");
        tm.setBackgroundBlurLevel(0);
        tm.setBackgroundDimLevel(2);
        brls::Application::notify("app/appearance/bg_reset_done"_i18n);
        brls::Application::popActivity(brls::TransitionAnimation::NONE, []() {
            brls::Application::pushActivity(new ui::SettingsTab(), brls::TransitionAnimation::NONE);
        });
        return true;
    });
    box->addView(resetBgCell);

    return scroll;
}

brls::View* SettingsTab::buildDownloadsTab() {
    auto& cfg = config::ConfigManager::instance();
    auto& dm = ui::DownloadManager::instance().getImpl();
    brls::Box* box = nullptr;
    brls::ScrollingFrame* scroll = makeTabBox(&box);

    // Предотвращать сон при скачивании
    auto* keepAwakeCell = new brls::BooleanCell();
    keepAwakeCell->init("app/settings/keep_awake"_i18n, cfg.getKeepAwakeDuringDownloads(), [&cfg](bool value) {
        cfg.setKeepAwakeDuringDownloads(value);
    });
    box->addView(keepAwakeCell);

    // Тайм-аут отключения подсветки во время загрузки
    std::vector<std::string> backlightOptions = {
        "app/settings/backlight_manual"_i18n,
        "app/settings/backlight_15s"_i18n,
        "app/settings/backlight_30s"_i18n,
        "app/settings/backlight_60s"_i18n,
        "app/settings/backlight_120s"_i18n
    };
    int currentBacklightTimeout = cfg.getBacklightTimeout();
    int initialBacklightIdx = 0;
    if (currentBacklightTimeout == 15) initialBacklightIdx = 1;
    else if (currentBacklightTimeout == 30) initialBacklightIdx = 2;
    else if (currentBacklightTimeout == 60) initialBacklightIdx = 3;
    else if (currentBacklightTimeout == 120) initialBacklightIdx = 4;

    auto* backlightTimeoutCell = new brls::SelectorCell();
    backlightTimeoutCell->init("app/settings/backlight_timeout"_i18n, backlightOptions, initialBacklightIdx, [](int selected) {}, [&cfg](int selected) {
        int timeoutSec = 0;
        if (selected == 1) timeoutSec = 15;
        else if (selected == 2) timeoutSec = 30;
        else if (selected == 3) timeoutSec = 60;
        else if (selected == 4) timeoutSec = 120;
        cfg.setBacklightTimeout(timeoutSec);
    });
    box->addView(backlightTimeoutCell);

    // Автопауза при низком заряде батареи
    const std::vector<int> batteryThresholds = {0, 10, 15, 20};
    std::vector<std::string> batteryOptions = {
        "app/settings/battery_auto_pause_off"_i18n,
        "10%",
        "15%",
        "20%"
    };
    int initialBatteryIdx = 0;
    for (size_t k = 0; k < batteryThresholds.size(); ++k) {
        if (batteryThresholds[k] == cfg.getBatteryAutoPausePercent()) {
            initialBatteryIdx = static_cast<int>(k);
        }
    }
    auto* batteryAutoPauseCell = new brls::SelectorCell();
    batteryAutoPauseCell->init("app/settings/battery_auto_pause"_i18n, batteryOptions, initialBatteryIdx,
                               [](int) {}, [&cfg, batteryThresholds](int selected) {
        if (selected < 0 || static_cast<size_t>(selected) >= batteryThresholds.size()) return;
        cfg.setBatteryAutoPausePercent(batteryThresholds[selected]);
    });
    box->addView(batteryAutoPauseCell);

    // Звуковой сигнал при завершении загрузки
    auto* downloadCompleteSoundCell = new brls::BooleanCell();
    downloadCompleteSoundCell->init("app/settings/download_complete_sound"_i18n,
                                    cfg.getDownloadCompleteSound(),
                                    [&cfg](bool value) {
        cfg.setDownloadCompleteSound(value);
        if (value) {
            util::playDownloadCompleteSound(true);
        }
    });
    box->addView(downloadCompleteSoundCell);

    // Медленная раздача уходит в конец очереди, если ждут другие
    const std::vector<int> slowSkipHours = {0, 1, 2, 3, 6};
    std::vector<std::string> slowSkipOptions = {
        "app/settings/slow_skip_off"_i18n,
        brls::getStr("app/settings/slow_skip_hours", "1"),
        brls::getStr("app/settings/slow_skip_hours", "2"),
        brls::getStr("app/settings/slow_skip_hours", "3"),
        brls::getStr("app/settings/slow_skip_hours", "6")
    };
    int initialSlowSkipIdx = 3;
    for (size_t k = 0; k < slowSkipHours.size(); ++k) {
        if (slowSkipHours[k] == cfg.getSlowSkipHours()) initialSlowSkipIdx = static_cast<int>(k);
    }
    auto* slowSkipCell = new brls::SelectorCell();
    slowSkipCell->init("app/settings/slow_skip"_i18n, slowSkipOptions, initialSlowSkipIdx, [](int selected) {}, [&cfg, slowSkipHours](int selected) {
        if (selected < 0 || static_cast<size_t>(selected) >= slowSkipHours.size()) return;
        cfg.setSlowSkipHours(slowSkipHours[selected]);
    });
    box->addView(slowSkipCell);

    auto* slowSkipHint = new brls::Label();
    slowSkipHint->setText("app/settings/slow_skip_hint"_i18n);
    slowSkipHint->setFontSize(14.0f);
    slowSkipHint->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    slowSkipHint->setMarginTop(6.0f);
    slowSkipHint->setMarginBottom(14.0f);
    slowSkipHint->setMarginLeft(16.0f);
    slowSkipHint->setMarginRight(16.0f);
    box->addView(slowSkipHint);

    // Режим работы (движок / TorrServer)
    std::vector<std::string> modes = {
        "app/settings/mode_torrserver"_i18n,
        "app/settings/mode_engine"_i18n
    };
    int initialMode = 0;
    if (cfg.getDataMode() == "local_client" || cfg.getDataMode() == "custom_engine") initialMode = 1;

    // Адрес удалённого TorrServer
    auto* remoteUrlCell = new brls::DetailCell();
    remoteUrlCell->setText("app/settings/remote_url"_i18n);
    auto updateRemoteUrlDisplay = [remoteUrlCell, &cfg]() {
        std::string url = cfg.getTorrServerUrl();
        if (url.length() > 35) {
            url = url.substr(0, 32) + "...";
        } else if (url.empty()) {
            url = "http://127.0.0.1:8090";
        }
        remoteUrlCell->setDetailText(url);
    };
    updateRemoteUrlDisplay();
    // The login goes only to the TorrServer's address (net::setServerAuth),
    // so it is re-applied whenever the address or the login changes.
    auto applyServerAuth = [&cfg]() {
        net::setServerAuth(cfg.getTorrServerUrl(), cfg.getTorrServerLogin(), cfg.getTorrServerPassword());
        brls::async([]() {
            ui::DownloadManager::instance().getImpl().refreshRemoteServer();
        });
    };
    remoteUrlCell->registerClickAction([remoteUrlCell, updateRemoteUrlDisplay, applyServerAuth, &cfg, &dm, alive = aliveToken_](brls::View* view) {
        ui::openTextInput(
            [updateRemoteUrlDisplay, applyServerAuth, &cfg, &dm, alive](std::string text) {
                if (!alive || !*alive) return;
                if (!text.empty()) {
                    cfg.setTorrServerUrl(text);
                    dm.dataSourceManager().setRemoteUrl(text);
                    applyServerAuth();
                    brls::Application::notify("app/settings/remote_url_updated"_i18n);
                    updateRemoteUrlDisplay();
                }
            },
            "app/settings/remote_url_dialog_title"_i18n,
            "app/settings/remote_url_hint"_i18n,
            255,
            cfg.getTorrServerUrl(),
            0
        );
        return true;
    });

    // Login and password, for a TorrServer started with --httpauth
    auto* loginCell = new brls::DetailCell();
    loginCell->setText("app/settings/server_login"_i18n);
    auto* passwordCell = new brls::DetailCell();
    passwordCell->setText("app/settings/server_password"_i18n);
    auto updateLoginDisplay = [loginCell, passwordCell, &cfg]() {
        const std::string& login = cfg.getTorrServerLogin();
        loginCell->setDetailText(login.empty() ? "app/settings/server_login_none"_i18n
                                               : (login.size() > 35 ? login.substr(0, 32) + "..." : login));
        // Never shown: dots only, one per character up to 8
        const size_t n = std::min<size_t>(cfg.getTorrServerPassword().size(), 8);
        std::string dots;
        for (size_t i = 0; i < n; ++i) dots += "•";
        passwordCell->setDetailText(n == 0 ? "app/settings/server_login_none"_i18n : dots);
    };
    updateLoginDisplay();
    loginCell->registerClickAction([updateLoginDisplay, applyServerAuth, &cfg, alive = aliveToken_](brls::View*) {
        ui::openTextInput(
            [updateLoginDisplay, applyServerAuth, &cfg, alive](std::string text) {
                if (!alive || !*alive) return;
                // Empty login turns the login off (the password goes with it)
                cfg.setTorrServerCredentials(text, cfg.getTorrServerPassword());
                applyServerAuth();
                brls::Application::notify("app/settings/server_login_updated"_i18n);
                updateLoginDisplay();
            },
            "app/settings/server_login"_i18n,
            "app/settings/server_login_hint"_i18n,
            128,
            cfg.getTorrServerLogin(),
            0);
        return true;
    });
    passwordCell->registerClickAction([updateLoginDisplay, applyServerAuth, &cfg, alive = aliveToken_](brls::View*) {
        if (cfg.getTorrServerLogin().empty()) {
            brls::Application::notify("app/settings/server_password_need_login"_i18n);
            return true;
        }
        // Starts empty: the saved password is never put on screen
        ui::openTextInput(
            [updateLoginDisplay, applyServerAuth, &cfg, alive](std::string text) {
                if (!alive || !*alive) return;
                cfg.setTorrServerCredentials(cfg.getTorrServerLogin(), text);
                applyServerAuth();
                brls::Application::notify("app/settings/server_login_updated"_i18n);
                updateLoginDisplay();
            },
            "app/settings/server_password"_i18n,
            "app/settings/server_password_hint"_i18n,
            128,
            "",
            0);
        return true;
    });

    auto* preferMseCell = new brls::BooleanCell();
    preferMseCell->init("app/settings/prefer_mse"_i18n, cfg.getPreferMse(), [&cfg](bool value) {
        cfg.setPreferMse(value);
#ifdef TSNX_USE_CUSTOM_ENGINE
        tsnx_engine_set_prefer_mse(nullptr, value ? 1 : 0);
#endif
    });

    auto* preferMseHint = new brls::Label();
    preferMseHint->setText("app/settings/prefer_mse_hint"_i18n);
    preferMseHint->setFontSize(14.0f);
    preferMseHint->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    preferMseHint->setMarginTop(6.0f);
    preferMseHint->setMarginBottom(14.0f);
    preferMseHint->setMarginLeft(16.0f);
    preferMseHint->setMarginRight(16.0f);

    auto* modeCell = new brls::SelectorCell();
    modeCell->init("app/settings/data_mode"_i18n, modes, initialMode, [](int selected) {}, [&cfg, &dm, remoteUrlCell, loginCell, passwordCell, preferMseCell, preferMseHint](int selected) {
        const auto vis = (selected == 1) ? brls::Visibility::GONE : brls::Visibility::VISIBLE;
        const auto engineVis = (selected == 1) ? brls::Visibility::VISIBLE : brls::Visibility::GONE;
        if (selected == 1) {
            cfg.setDataMode("custom_engine");
            dm.dataSourceManager().setMode(datasource::DataSourceMode::CustomEngine);
        } else {
            cfg.setDataMode("torrserver");
            dm.dataSourceManager().setMode(datasource::DataSourceMode::Remote);
            brls::async([]() {
                ui::DownloadManager::instance().getImpl().refreshRemoteServer();
            });
        }
        remoteUrlCell->setVisibility(vis);
        loginCell->setVisibility(vis);
        passwordCell->setVisibility(vis);
        preferMseCell->setVisibility(engineVis);
        preferMseHint->setVisibility(engineVis);
        brls::Application::notify("app/settings/mode_changed"_i18n);
    });
    box->addView(modeCell);

    const auto serverVis = (initialMode == 0) ? brls::Visibility::VISIBLE : brls::Visibility::GONE;
    const auto engineVis = (initialMode == 1) ? brls::Visibility::VISIBLE : brls::Visibility::GONE;
    remoteUrlCell->setVisibility(serverVis);
    loginCell->setVisibility(serverVis);
    passwordCell->setVisibility(serverVis);
    preferMseCell->setVisibility(engineVis);
    preferMseHint->setVisibility(engineVis);
    box->addView(remoteUrlCell);
    box->addView(loginCell);
    box->addView(passwordCell);
    box->addView(preferMseCell);
    box->addView(preferMseHint);

    return scroll;
}

brls::View* SettingsTab::buildRetroTab() {
    auto& cfg = config::ConfigManager::instance();
    brls::Box* box = nullptr;
    brls::ScrollingFrame* scroll = makeTabBox(&box);

    // 1. Where games go: automatically (Tico, Vita3K, Cemu folders) or a custom folder
    std::vector<std::string> folderOptions = {
        "app/settings/retro_folder_auto"_i18n,
        "app/settings/retro_folder_custom"_i18n
    };
    int initialFolderIdx = cfg.isRetroCustomFolder() ? 1 : 0;

    auto* customFolderCell = new brls::DetailCell();
    customFolderCell->setText("app/settings/retro_custom_folder"_i18n);

    auto updateCustomFolderDisplay = [customFolderCell, &cfg]() {
        std::string p = cfg.getRetroCustomPath();
        if (p.empty()) {
            p = "sdmc:/roms/";
        }
        customFolderCell->setDetailText(p);
    };
    updateCustomFolderDisplay();

    customFolderCell->registerClickAction([customFolderCell, updateCustomFolderDisplay, &cfg, alive = aliveToken_](brls::View* view) {
        ui::openTextInput(
            [updateCustomFolderDisplay, &cfg, alive](std::string text) {
                if (!alive || !*alive) return;
                if (!text.empty()) {
                    cfg.setRetroCustomPath(text);
                    updateCustomFolderDisplay();
                }
            },
            "app/settings/retro_custom_folder_dialog"_i18n,
            "app/settings/retro_custom_folder_hint"_i18n,
            255,
            cfg.getRetroCustomPath(),
            0
        );
        return true;
    });

    auto* folderCell = new brls::SelectorCell();
    folderCell->init("app/settings/retro_roms_folder"_i18n, folderOptions, initialFolderIdx, [](int selected) {}, [&cfg, customFolderCell](int selected) {
        cfg.setRetroRomsMode(selected == 1 ? "custom" : "auto");
        customFolderCell->setVisibility(selected == 1 ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    });
    box->addView(folderCell);

    customFolderCell->setVisibility((initialFolderIdx == 1) ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    box->addView(customFolderCell);

    // 2. How the folder is used (shown under the selector)
    auto* folderHint = new brls::Label();
    folderHint->setText("app/settings/retro_folder_hint"_i18n);
    folderHint->setFontSize(14.0f);
    folderHint->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    folderHint->setMarginTop(6.0f);
    folderHint->setMarginBottom(14.0f);
    folderHint->setMarginLeft(16.0f);
    folderHint->setMarginRight(16.0f);
    box->addView(folderHint);

    // 3. Update retro game databases
    auto* updateCatalogsCell = new brls::DetailCell();
    updateCatalogsCell->setText("app/settings/retro_update_catalogs"_i18n);

    auto updateDetailText = [updateCatalogsCell, alive = aliveToken_]() {
        if (!alive || !*alive) return;
        int count = catalog::RetroCatalogManager::instance().getTotalCachedGamesCount();
        if (count > 0) {
            updateCatalogsCell->setDetailText(brls::getStr("app/settings/retro_update_catalogs_cached", util::pluralize("app/plural/games", count), brls::Hint::getKeyIcon(brls::ControllerButton::BUTTON_A)));
        } else {
            updateCatalogsCell->setDetailText("app/settings/retro_update_catalogs_empty"_i18n);
        }
    };
    updateDetailText();

    updateCatalogsCell->registerClickAction([updateDetailText, alive = aliveToken_](brls::View* view) {
        showRetroCatalogUpdateDialog([updateDetailText, alive](int updatedCount) {
            if (alive && *alive) {
                updateDetailText();
            }
        });
        return true;
    });
    box->addView(updateCatalogsCell);

    return scroll;
}

brls::View* SettingsTab::buildStorageTab() {
    auto* scroll = new brls::ScrollingFrame();
    scroll->setWidth(brls::View::AUTO);
    scroll->setHeight(brls::View::AUTO);
    scroll->setContentView(new StorageTabView());
    return scroll;
}

brls::View* SettingsTab::buildReportTab() {
    brls::Box* box = nullptr;
    brls::ScrollingFrame* scroll = makeTabBox(&box);

    auto* intro = new brls::Label();
    intro->setText("app/report/intro"_i18n);
    intro->setFontSize(16.0f);
    intro->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    intro->setMarginBottom(4.0f);
    box->addView(intro);

    // ── Описание проблемы ───────────────────────────────────────────
    addSettingsSectionHeader(box, "app/report/sec_description"_i18n);

    auto* messageCell = new brls::DetailCell();
    messageCell->setText("app/report/message_title"_i18n);
    auto showMessage = [messageCell, alive = aliveToken_]() {
        if (!alive || !*alive) return;
        std::string text = bugreport::message();
        if (text.empty()) {
            text = "app/report/message_empty"_i18n;
        } else if (text.size() > 40) {
            size_t cut = 37;   // do not split a UTF-8 character
            while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
            text = text.substr(0, cut) + "...";
        }
        messageCell->setDetailText(text);
    };
    showMessage();
    messageCell->registerClickAction([showMessage, alive = aliveToken_](brls::View*) {
        ui::openTextInput(
            [showMessage, alive](std::string text) {
                if (!alive || !*alive) return;
                bugreport::setMessage(text);
                showMessage();
            },
            "app/report/message_ime_title"_i18n,
            "app/report/message_ime_hint"_i18n,
            500,
            bugreport::message(),
            0);
        return true;
    });
    box->addView(messageCell);

    // Telegram @username: tells the developer who sent the report. Saved in
    // config.ini so it is asked only once.
    auto* contactCell = new brls::DetailCell();
    contactCell->setText("app/report/contact_title"_i18n);
    auto showContact = [contactCell, alive = aliveToken_]() {
        if (!alive || !*alive) return;
        std::string contact = config::ConfigManager::instance().getReportContact();
        contactCell->setDetailText(contact.empty() ? "app/report/contact_empty"_i18n : contact);
    };
    showContact();
    contactCell->registerClickAction([showContact, alive = aliveToken_](brls::View*) {
        ui::openTextInput(
            [showContact, alive](std::string text) {
                if (!alive || !*alive) return;
                auto& cfg = config::ConfigManager::instance();
                if (text.empty()) {
                    cfg.setReportContact("");
                } else {
                    std::string contact = report::normalizeTelegramContact(text);
                    if (contact.empty()) {
                        brls::Application::notify("app/report/contact_invalid"_i18n);
                        return;
                    }
                    cfg.setReportContact(contact);
                }
                showContact();
            },
            "app/report/contact_ime_title"_i18n,
            "app/report/contact_ime_hint"_i18n,
            40,
            config::ConfigManager::instance().getReportContact(),
            0);
        return true;
    });
    box->addView(contactCell);

    // ── Отправка ────────────────────────────────────────────────────
    addSettingsSectionHeader(box, "app/report/sec_send"_i18n);

    if (report::canUpload()) {
        auto* sendCell = new brls::DetailCell();
        sendCell->setText("app/report/send_title"_i18n);
        sendCell->setDetailText("app/report/send_detail"_i18n);
        sendCell->registerClickAction([](brls::View*) {
            bugreport::startSend();
            return true;
        });
        box->addView(sendCell);
    }

    auto* shareCell = new brls::DetailCell();
    shareCell->setText("app/report/share_title"_i18n);
    shareCell->setDetailText("app/report/share_detail"_i18n);
    shareCell->registerClickAction([](brls::View*) {
        bugreport::startShare();
        return true;
    });
    box->addView(shareCell);

    auto* saveCell = new brls::DetailCell();
    saveCell->setText("app/report/save_title"_i18n);
    saveCell->setDetailText("app/report/save_detail"_i18n);
    saveCell->registerClickAction([](brls::View*) {
        bugreport::startSave();
        return true;
    });
    box->addView(saveCell);

    auto* footer = new brls::Label();
    footer->setText(report::canUpload() ? "app/report/footer"_i18n : "app/report/footer_manual"_i18n);
    footer->setFontSize(14.0f);
    footer->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    footer->setMarginTop(16.0f);
    box->addView(footer);

    return scroll;
}

brls::View* SettingsTab::buildAboutTab() {
    brls::Box* box = nullptr;
    brls::ScrollingFrame* scroll = makeTabBox(&box);

    // Header Box
    brls::Box* headerBox = new brls::Box(brls::Axis::COLUMN);
    headerBox->setAlignItems(brls::AlignItems::CENTER);
    headerBox->setMarginBottom(16.0f);

    brls::Label* titleLabel = new brls::Label();
    titleLabel->setText(std::string("TorrentShopNX v") + config::ConfigManager::APP_VERSION);
    titleLabel->setFontSize(26.0f);
    titleLabel->setTextColor(ThemeManager::instance().getTextPrimaryColor());
    titleLabel->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    titleLabel->setMarginBottom(4.0f);
    headerBox->addView(titleLabel);

    brls::Label* descLabel = new brls::Label();
    descLabel->setText("app/settings/about_desc"_i18n);
    descLabel->setFontSize(14.5f);
    descLabel->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    descLabel->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    descLabel->setMarginBottom(4.0f);
    headerBox->addView(descLabel);

    brls::Label* authorLabel = new brls::Label();
    authorLabel->setText("app/settings/about_author"_i18n);
    authorLabel->setFontSize(14.0f);
    authorLabel->setTextColor(ThemeManager::instance().getTextSecondaryColor());
    authorLabel->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    authorLabel->setMarginBottom(10.0f);
    headerBox->addView(authorLabel);

    brls::Label* hintLabel = new brls::Label();
    hintLabel->setText("app/settings/community_hint"_i18n);
    hintLabel->setFontSize(14.0f);
    hintLabel->setTextColor(ThemeManager::instance().getTextAccentColor());
    hintLabel->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    headerBox->addView(hintLabel);

    box->addView(headerBox);

    // Row of 2 QR cards
    brls::Box* cardsRow = new brls::Box(brls::Axis::ROW);
    cardsRow->setJustifyContent(brls::JustifyContent::CENTER);
    cardsRow->setAlignItems(brls::AlignItems::CENTER);
    cardsRow->setWidth(brls::View::AUTO);
    cardsRow->setHeight(brls::View::AUTO);

    auto createQrCard = [](const std::string& title, const std::string& desc,
                           const std::string& url, NVGcolor accentColor, bool isLeft) -> brls::Box* {
        brls::Box* card = new brls::Box(brls::Axis::COLUMN);
        card->setWidth(400.0f);
        card->setAlignItems(brls::AlignItems::CENTER);
        card->setBackgroundColor(ThemeManager::instance().isCurrentThemeLight() ? nvgRGBA(255, 255, 255, 245) : nvgRGBA(34, 38, 48, 220));
        card->setBorderThickness(1.0f);
        card->setBorderColor(ThemeManager::instance().getCardBorderColor());
        card->setCornerRadius(16.0f);
        card->setPadding(18.0f, 18.0f, 16.0f, 18.0f);
        if (isLeft) {
            card->setMarginRight(14.0f);
        } else {
            card->setMarginLeft(14.0f);
        }
        card->setFocusable(true);

        brls::Label* lblTitle = new brls::Label();
        lblTitle->setText(title);
        lblTitle->setFontSize(20.0f);
        lblTitle->setTextColor(accentColor);
        lblTitle->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        lblTitle->setMarginBottom(3.0f);
        card->addView(lblTitle);

        brls::Label* lblDesc = new brls::Label();
        lblDesc->setText(desc);
        lblDesc->setFontSize(14.0f);
        lblDesc->setTextColor(ThemeManager::instance().getTextSecondaryColor());
        lblDesc->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        lblDesc->setMarginBottom(12.0f);
        card->addView(lblDesc);

        brls::Box* qrContainer = new brls::Box();
        qrContainer->setWidth(200.0f);
        qrContainer->setHeight(200.0f);
        qrContainer->setBackgroundColor(nvgRGB(255, 255, 255));
        qrContainer->setCornerRadius(12.0f);
        qrContainer->setJustifyContent(brls::JustifyContent::CENTER);
        qrContainer->setAlignItems(brls::AlignItems::CENTER);
        qrContainer->setPadding(10.0f, 10.0f, 10.0f, 10.0f);
        qrContainer->setMarginBottom(12.0f);

        QrCodeView* qrView = new QrCodeView();
        qrView->setWidth(180.0f);
        qrView->setHeight(180.0f);
        qrView->setContent(url);
        qrContainer->addView(qrView);
        card->addView(qrContainer);

        brls::Box* urlBox = new brls::Box();
        urlBox->setWidth(350.0f);
        urlBox->setBackgroundColor(ThemeManager::instance().isCurrentThemeLight() ? nvgRGBA(242, 246, 252, 240) : nvgRGBA(18, 20, 26, 220));
        urlBox->setCornerRadius(8.0f);
        urlBox->setPadding(6.0f, 10.0f, 6.0f, 10.0f);
        urlBox->setAlignItems(brls::AlignItems::CENTER);
        urlBox->setMarginBottom(8.0f);

        brls::Label* lblUrl = new brls::Label();
        lblUrl->setText(url);
        lblUrl->setFontSize(14.0f);
        lblUrl->setTextColor(accentColor);
        lblUrl->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        urlBox->addView(lblUrl);
        card->addView(urlBox);

        brls::Label* hintAction = new brls::Label();
        hintAction->setText(brls::getStr("app/settings/qr_press_hint", brls::Hint::getKeyIcon(brls::ControllerButton::BUTTON_A)));
        hintAction->setFontSize(14.0f);
        hintAction->setTextColor(ThemeManager::instance().getTextSecondaryColor());
        hintAction->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        card->addView(hintAction);

        card->registerClickAction([title, url, desc](brls::View* view) {
            QrDialog::open(title, url, desc);
            return true;
        });

        return card;
    };

    cardsRow->addView(createQrCard("app/settings/telegram_title"_i18n,
                                   "app/settings/telegram_desc"_i18n,
                                   "https://t.me/TorrentShopNX",
                                   nvgRGB(56, 170, 245),
                                   true));
    cardsRow->addView(createQrCard("app/settings/github_title"_i18n,
                                   "app/settings/github_desc"_i18n,
                                   "https://github.com/Langegen/TorrentShopNX",
                                   ThemeManager::instance().isCurrentThemeLight() ? nvgRGB(36, 42, 54) : nvgRGB(235, 240, 245),
                                   false));

    box->addView(cardsRow);

    return scroll;
}

void SettingsTab::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    if (resetState) {
        tabFrame->focusTab(0);
    }
}

void SettingsTab::willDisappear(bool resetState) {
    brls::Activity::willDisappear(resetState);
}

} // namespace ui