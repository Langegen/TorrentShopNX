#include "http_client.h"
#include "../utils/log.h"

#include <cctype>
#include <cerrno>
#include <cstring>
#include <sstream>
#include <algorithm>
#include <mutex>
#include <fstream>
#include <filesystem>
#include <cstdio>

#if __has_include(<curl/curl.h>)
#define TSNX_HAVE_CURL 1
#include <curl/curl.h>
#else
#define TSNX_HAVE_CURL 0
#endif

namespace net {

// =============================================================================
// Basic auth for the TorrServer
// =============================================================================
namespace {

std::mutex g_authMutex;
std::string g_authOrigin;   // "http://host:port", "" = no auth
std::string g_authHeader;   // "Authorization: Basic ..."

std::string base64(const std::string& in) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
                     static_cast<unsigned char>(in[i + 2]);
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += tbl[(v >> 6) & 63]; out += tbl[v & 63];
    }
    if (i + 1 == in.size()) {
        unsigned v = static_cast<unsigned char>(in[i]) << 16;
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += "==";
    } else if (i + 2 == in.size()) {
        unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8);
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += tbl[(v >> 6) & 63]; out += '=';
    }
    return out;
}

// "scheme://host:port" of a URL, lower-cased, default port filled in. A URL
// without a scheme is http (the settings accept "192.168.1.5:8090").
std::string originOf(const std::string& url) {
    size_t b = 0, e = url.size();
    while (b < e && std::isspace(static_cast<unsigned char>(url[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(url[e - 1]))) --e;
    std::string s = url.substr(b, e - b);
    std::string scheme = "http";
    size_t sep = s.find("://");
    if (sep != std::string::npos) {
        scheme = s.substr(0, sep);
        s = s.substr(sep + 3);
    }
    s = s.substr(0, s.find_first_of("/?#"));
    size_t at = s.rfind('@');
    if (at != std::string::npos) s = s.substr(at + 1);
    std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (s.empty()) return "";
    size_t bracket = s.rfind(']');
    size_t colon = s.rfind(':');
    bool hasPort = colon != std::string::npos && (bracket == std::string::npos || colon > bracket);
    if (!hasPort) s += (scheme == "https") ? ":443" : ":80";
    return scheme + "://" + s;
}

} // namespace

void setServerAuth(const std::string& serverUrl, const std::string& user, const std::string& password) {
    std::lock_guard<std::mutex> lock(g_authMutex);
    if (user.empty()) {
        g_authOrigin.clear();
        g_authHeader.clear();
        return;
    }
    g_authOrigin = originOf(serverUrl);
    g_authHeader = "Authorization: Basic " + base64(user + ":" + password);
}

std::string authHeaderFor(const std::string& url) {
    std::lock_guard<std::mutex> lock(g_authMutex);
    if (g_authOrigin.empty() || originOf(url) != g_authOrigin) return "";
    return g_authHeader;
}

HttpClient::HttpClient() = default;

HttpClient::~HttpClient() {
#if TSNX_HAVE_CURL
    if (curl_handle_) {
        curl_easy_cleanup(static_cast<CURL*>(curl_handle_));
        curl_handle_ = nullptr;
    }
#endif
}

static bool isHttps(const std::string& url) {
    return url.rfind("https://", 0) == 0;
}

std::string HttpClient::buildRangeHeader(uint64_t offset, uint64_t length) const {
    std::ostringstream oss;
    oss << "Range: bytes=" << offset << "-";
    if (length > 0) {
        oss << (offset + length - 1);
    }
    return oss.str();
}

// =============================================================================
// curl callbacks
// =============================================================================
#if TSNX_HAVE_CURL

static CURLSH* g_curlShareHandle = nullptr;
static std::recursive_mutex g_shareMutexes[CURL_LOCK_DATA_LAST];

static void curlShareLock(CURL*, curl_lock_data data, curl_lock_access, void*) {
    if (data < CURL_LOCK_DATA_LAST) {
        g_shareMutexes[data].lock();
    }
}

static void curlShareUnlock(CURL*, curl_lock_data data, void*) {
    if (data < CURL_LOCK_DATA_LAST) {
        g_shareMutexes[data].unlock();
    }
}

static void initGlobalCurlShare() {
    static std::once_flag flag;
    std::call_once(flag, []() {
        g_curlShareHandle = curl_share_init();
        if (g_curlShareHandle) {
            curl_share_setopt(g_curlShareHandle, CURLSHOPT_LOCKFUNC, curlShareLock);
            curl_share_setopt(g_curlShareHandle, CURLSHOPT_UNLOCKFUNC, curlShareUnlock);
            // Share SSL sessions across connections, but DO NOT share CURL_LOCK_DATA_DNS.
            // On Nintendo Switch (devkitPro), libcurl relies on synchronous getaddrinfo().
            // Sharing DNS locks g_shareMutexes[CURL_LOCK_DATA_DNS] for the entire duration
            // of the DNS query, serializing all network worker threads and causing freezes.
            curl_share_setopt(g_curlShareHandle, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
        }
    });
}

struct CurlXferContext {
    const std::atomic<bool>* cancel_flag = nullptr;
    ProgressCallback progress_cb = nullptr;
};

static int curlXferInfoCb(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    if (g_appExiting.load()) {
        return 1;
    }
    if (clientp) {
        auto* ctx = static_cast<CurlXferContext*>(clientp);
        if (ctx->cancel_flag && ctx->cancel_flag->load()) {
            return 1;
        }
        if (ctx->progress_cb) {
            ctx->progress_cb(static_cast<int64_t>(dltotal), static_cast<int64_t>(dlnow));
        }
    }
    return 0;
}

static CURL* getReusableCurl(void*& handle) {
    auto* curl = static_cast<CURL*>(handle);
    if (!curl) {
        curl = curl_easy_init();
        handle = curl;
    }
    if (curl) {
        curl_easy_reset(curl);
        initGlobalCurlShare();
        if (g_curlShareHandle) {
            curl_easy_setopt(curl, CURLOPT_SHARE, g_curlShareHandle);
        }
    }
    return curl;
}

struct BodyWriteCtx {
    std::string* out = nullptr;
    size_t max_bytes = 0;
    bool exceeded = false;
};

static size_t curlWriteBody(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<BodyWriteCtx*>(userdata);
    if (!ctx || !ctx->out) return 0;
    const size_t bytes = size * nmemb;
    if (ctx->max_bytes > 0 && (bytes > ctx->max_bytes || ctx->out->size() > ctx->max_bytes - bytes)) {
        ctx->exceeded = true;
        return 0;
    }
    ctx->out->append(static_cast<const char*>(ptr), bytes);
    return bytes;
}

static size_t curlWriteHeader(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(static_cast<const char*>(ptr), size * nmemb);
    return size * nmemb;
}

struct CurlStreamCtx {
    StreamCallback* cb;
    size_t total = 0;
};

static size_t curlWriteStream(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<CurlStreamCtx*>(userdata);
    size_t bytes = size * nmemb;
    if (ctx->cb) {
        size_t processed = (*ctx->cb)(ptr, bytes);
        ctx->total += processed;
    }
    return bytes;
}

struct FileWriteCtx {
    FILE* fp = nullptr;
    size_t written = 0;
};

static size_t curlWriteToFile(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<FileWriteCtx*>(userdata);
    if (!ctx || !ctx->fp) return 0;
    size_t bytes = size * nmemb;
    size_t w = std::fwrite(ptr, 1, bytes, ctx->fp);
    ctx->written += w;
    return w;
}
#endif

// =============================================================================
// request() — основной метод
// =============================================================================
HttpResponse HttpClient::request(const std::string& method, const std::string& url,
                                  const std::string& body,
                                  const std::vector<std::string>& extra_headers) {
    HttpResponse resp;

    const bool use_curl = isHttps(url) || url.rfind("http://", 0) == 0;
    if (use_curl) {
#if TSNX_HAVE_CURL
        CURL* curl = getReusableCurl(curl_handle_);
        if (!curl) {
            resp.status_code = 0;
            resp.body = "curl init failed";
            return resp;
        }

        char errbuf[CURL_ERROR_SIZE];
        errbuf[0] = '\0';

        struct curl_slist* headers = nullptr;
        headers = curl_slist_append(headers, "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36");
        if (method == "POST") {
            // JSON unless the caller sends its own Content-Type (curl would
            // otherwise put both headers on the wire).
            const bool custom_type = std::any_of(extra_headers.begin(), extra_headers.end(),
                [](const std::string& h) {
                    static const char kName[] = "content-type:";
                    if (h.size() < sizeof(kName) - 1) return false;
                    for (size_t i = 0; i < sizeof(kName) - 1; ++i) {
                        if (std::tolower(static_cast<unsigned char>(h[i])) != kName[i]) return false;
                    }
                    return true;
                });
            if (!custom_type) {
                headers = curl_slist_append(headers, "Content-Type: application/json");
            }
        }
        for (const auto& h : extra_headers) {
            headers = curl_slist_append(headers, h.c_str());
        }
        const std::string auth = authHeaderFor(url);
        if (!auth.empty()) headers = curl_slist_append(headers, auth.c_str());

        CurlXferContext xfer_ctx{cancel_flag_, progress_cb_};
        BodyWriteCtx body_ctx{&resp.body, max_response_bytes_, false};

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteBody);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body_ctx);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curlWriteHeader);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &resp.headers);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_sec_));
        long conn_timeout = std::min(static_cast<long>(timeout_sec_), 8L);
        if (conn_timeout < 1L) conn_timeout = 1L;
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, conn_timeout);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
        if (max_response_bytes_ > 0) {
            curl_easy_setopt(curl, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(max_response_bytes_));
        }
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 256L * 1024L);
        curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlXferInfoCb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &xfer_ctx);

        if (keep_alive_) {
            curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
            curl_easy_setopt(curl, CURLOPT_TCP_KEEPIDLE, 10L);
            curl_easy_setopt(curl, CURLOPT_TCP_KEEPINTVL, 5L);
        }

        if (method == "POST") {
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        } else {
            curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
        }

        CURLcode res = curl_easy_perform(curl);
        resp.curl_code = static_cast<int>(res);
        long code = 0;
        if (body_ctx.exceeded || res == CURLE_FILESIZE_EXCEEDED) {
            resp.status_code = 0;
            resp.curl_code = static_cast<int>(CURLE_FILESIZE_EXCEEDED);
            resp.body = "Response exceeded max size (" + std::to_string(max_response_bytes_) + "B)";
        } else if (res == CURLE_OK) {
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
            resp.status_code = static_cast<int>(code);
        } else {
            resp.status_code = 0;
            // How far the transfer got and the socket errno, so a log line
            // tells "reset after N KB" apart from "nothing arrived".
            long os_errno = 0;
            long http_code = 0;
            curl_off_t got = 0;
            curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &os_errno);
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
            curl_easy_getinfo(curl, CURLINFO_SIZE_DOWNLOAD_T, &got);
            const char* strerror_msg = curl_easy_strerror(res);
            resp.body = std::string(strerror_msg);
            if (errbuf[0] != '\0' && std::strcmp(errbuf, strerror_msg) != 0) {
                resp.body += " [" + std::string(errbuf) + "]";
            }
            resp.body += "; errno=" + std::to_string(os_errno) +
                         " http=" + std::to_string(http_code) + " got=" + std::to_string((long long)got) + "B";
            if (res == CURLE_SSL_CONNECT_ERROR) {
                curl_easy_cleanup(curl);
                curl_handle_ = nullptr;
            }
        }

        curl_slist_free_all(headers);
        return resp;
#else
        resp.status_code = 0;
        resp.body = "HTTP client requires libcurl in this build";
        return resp;
#endif
    }

    // Only http:// and https:// are supported (both go through curl above).
    resp.status_code = 0;
    resp.body = "Unsupported URL";
    return resp;
}

// =============================================================================
// Публичные методы
// =============================================================================
HttpResponse HttpClient::httpGet(const std::string& url) {
    return request("GET", url, "", {});
}

HttpResponse HttpClient::httpGet(const std::string& url, const std::vector<std::string>& extra_headers) {
    return request("GET", url, "", extra_headers);
}

HttpResponse HttpClient::httpPost(const std::string& url, const std::string& json_body,
                                   const std::vector<std::string>& extra_headers) {
    return request("POST", url, json_body, extra_headers);
}

// =============================================================================
// httpGetStream — потоковый GET с Range и callback
// =============================================================================
int HttpClient::httpGetStream(const std::string& url, uint64_t offset, uint64_t length,
                               StreamCallback cb, const std::atomic<bool>* cancel_flag) {
#if TSNX_HAVE_CURL
    CURL* curl = getReusableCurl(curl_handle_);
    if (!curl) return 0;

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "User-Agent: TorrentShopNX/0.2");

    // Range-заголовок
    if (offset > 0 || length > 0) {
        std::string range = buildRangeHeader(offset, length);
        headers = curl_slist_append(headers, range.c_str());
    }

    if (keep_alive_) {
        headers = curl_slist_append(headers, "Connection: keep-alive");
    }
    headers = curl_slist_append(headers, "Accept-Encoding: identity");
    const std::string auth = authHeaderFor(url);
    if (!auth.empty()) headers = curl_slist_append(headers, auth.c_str());

    CurlStreamCtx ctx;
    ctx.cb = &cb;
    ctx.total = 0;

    const std::atomic<bool>* effective_flag = cancel_flag ? cancel_flag : cancel_flag_;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteStream);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_sec_));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(std::min(timeout_sec_, 10)));
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTP_CONTENT_DECODING, 0L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 256L * 1024L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    CurlXferContext xfer_ctx{effective_flag, nullptr};
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlXferInfoCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &xfer_ctx);

    if (keep_alive_) {
        curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
        curl_easy_setopt(curl, CURLOPT_TCP_KEEPIDLE, 10L);
        curl_easy_setopt(curl, CURLOPT_TCP_KEEPINTVL, 5L);
    }

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    }

    curl_slist_free_all(headers);

    return static_cast<int>(http_code);
#else
    // Socket fallback c Range-заголовком
    std::vector<std::string> hdrs;
    if (offset > 0 || length > 0) {
        hdrs.push_back(buildRangeHeader(offset, length));
    }

    auto resp = httpGet(url, hdrs);
    if (resp.status_code >= 200 && resp.status_code < 300 && !resp.body.empty() && cb) {
        cb(resp.body.data(), resp.body.size());
    }
    return resp.status_code;
#endif
}

#if TSNX_HAVE_CURL
struct HeaderCaptureCtx {
    std::string etag;
    std::string last_modified;
};

static bool startsWithCi(std::string_view str, std::string_view prefix) {
    if (str.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(str[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    }
    return true;
}

static size_t curlCaptureHeader(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<HeaderCaptureCtx*>(userdata);
    if (!ctx) return size * nmemb;
    std::string_view line(static_cast<const char*>(ptr), size * nmemb);

    if (startsWithCi(line, "etag:")) {
        auto val = line.substr(5);
        while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.remove_prefix(1);
        while (!val.empty() && (val.back() == '\r' || val.back() == '\n' || val.back() == ' ')) val.remove_suffix(1);
        ctx->etag = std::string(val);
    } else if (startsWithCi(line, "last-modified:")) {
        auto val = line.substr(14);
        while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.remove_prefix(1);
        while (!val.empty() && (val.back() == '\r' || val.back() == '\n' || val.back() == ' ')) val.remove_suffix(1);
        ctx->last_modified = std::string(val);
    }
    return size * nmemb;
}
#endif

// =============================================================================
// downloadToFileEx — потоковая загрузка с поддержкой conditional headers
// =============================================================================
HttpClient::DownloadResult HttpClient::downloadToFileEx(const std::string& url, const std::string& dest_path,
                                                        const std::vector<std::string>& extra_headers,
                                                        const std::atomic<bool>* cancel_flag, int timeout_sec) {
    DownloadResult result;
    std::filesystem::path p(dest_path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    errno = 0;
    FILE* fp = std::fopen(dest_path.c_str(), "wb");
    if (!fp) {
        const int openErr = errno;
        result.file_open_failed = true;
        result.error = "file open failed (errno=" + std::to_string(openErr) + ")";
        util::logLine("HttpClient: failed to open dest file for writing: " + dest_path +
                      " errno=" + std::to_string(openErr));
        return result;
    }

#if TSNX_HAVE_CURL
    CURL* curl = getReusableCurl(curl_handle_);
    if (!curl) {
        std::fclose(fp);
        std::remove(dest_path.c_str());
        result.error = "curl init failed";
        return result;
    }

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "User-Agent: Mozilla/5.0 (Nintendo Switch; TorrentShopNX/2.17)");
    for (const auto& h : extra_headers) {
        headers = curl_slist_append(headers, h.c_str());
    }
    const std::string auth = authHeaderFor(url);
    if (!auth.empty()) headers = curl_slist_append(headers, auth.c_str());

    bool hasAcceptEncoding = false;
    for (const auto& h : extra_headers) {
        if (startsWithCi(h, "accept-encoding:")) {
            hasAcceptEncoding = true;
            break;
        }
    }

    if (!hasAcceptEncoding) {
        bool isTextOrCatalog = (url.find(".json") != std::string::npos ||
                                url.find(".diff") != std::string::npos ||
                                url.find(".txt") != std::string::npos);
        if (isTextOrCatalog) {
            curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
        } else {
            headers = curl_slist_append(headers, "Accept-Encoding: identity");
            curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "identity");
        }
    } else {
        curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    }

    FileWriteCtx file_ctx{fp, 0};
    HeaderCaptureCtx hdr_ctx;
    const std::atomic<bool>* eff_cancel = cancel_flag ? cancel_flag : (cancel_flag_ ? cancel_flag_ : &g_appExiting);
    CurlXferContext xfer_ctx{eff_cancel, progress_cb_};

    int eff_timeout = timeout_sec > 0 ? timeout_sec : (timeout_sec_ > 0 ? timeout_sec_ : 180);

    char errbuf[CURL_ERROR_SIZE];
    errbuf[0] = '\0';

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curlCaptureHeader);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &hdr_ctx);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteToFile);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &file_ctx);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(eff_timeout));
    long conn_timeout = std::min(static_cast<long>(eff_timeout), 10L);
    if (conn_timeout < 5L) conn_timeout = std::min(static_cast<long>(eff_timeout), 5L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, std::max(1L, conn_timeout));
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);  // 1 KB/s
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME,
                     std::max(1L, std::min(static_cast<long>(eff_timeout), 15L)));
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 256L * 1024L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlXferInfoCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &xfer_ctx);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    }

    curl_slist_free_all(headers);
    // A failed final flush means a truncated file (e.g. full SD card): the
    // caller must not rename it over a good catalog.
    bool flushed = std::fflush(fp) == 0;
    if (std::fclose(fp) != 0) flushed = false;
    if (!flushed && res == CURLE_OK) {
        res = CURLE_WRITE_ERROR;
        util::logLine("HttpClient: downloadToFileEx: write to " + dest_path + " failed");
    }

    result.http_code = static_cast<int>(http_code);
    result.etag = hdr_ctx.etag;
    result.last_modified = hdr_ctx.last_modified;
    result.bytes_written = file_ctx.written;

    if (res == CURLE_OK && http_code == 304) {
        result.not_modified = true;
        result.success = true;
        std::remove(dest_path.c_str());
        util::logLine("HttpClient: downloadToFileEx 304 Not Modified for " + url);
        return result;
    }

    if (res == CURLE_OK && http_code == 200 && file_ctx.written > 0) {
        result.success = true;
        util::logLine("HttpClient: downloadToFileEx succeeded for " + url + " bytes=" + std::to_string(file_ctx.written) + " etag=" + result.etag);
        return result;
    }

    long os_errno = 0;
    curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &os_errno);
    if (res == CURLE_SSL_CONNECT_ERROR) {
        curl_easy_cleanup(curl);
        curl_handle_ = nullptr;
    }
    std::string errStr = (errbuf[0] != '\0') ? errbuf : curl_easy_strerror(res);
    result.curl_code = static_cast<int>(res);
    result.error = errStr;
    util::logLine("HttpClient: downloadToFileEx failed for " + url + " res=" + std::to_string(res) +
                  " (" + errStr + ") errno=" + std::to_string(os_errno) +
                  " http_code=" + std::to_string(http_code) +
                  " written=" + std::to_string(file_ctx.written));
    std::remove(dest_path.c_str());
    return result;
#else
    std::fclose(fp);
    auto resp = httpGet(url, extra_headers);
    result.http_code = resp.status_code;
    if (resp.status_code == 304) {
        result.not_modified = true;
        result.success = true;
        std::remove(dest_path.c_str());
        return result;
    }
    if (resp.status_code == 200 && !resp.body.empty()) {
        std::ofstream out(dest_path, std::ios::binary | std::ios::trunc);
        if (out.is_open()) {
            out.write(resp.body.data(), resp.body.size());
            result.success = true;
            result.bytes_written = resp.body.size();
            return result;
        }
    }
    std::remove(dest_path.c_str());
    return result;
#endif
}

bool HttpClient::downloadToFile(const std::string& url, const std::string& dest_path,
                                const std::atomic<bool>* cancel_flag, int timeout_sec) {
    auto res = downloadToFileEx(url, dest_path, {}, cancel_flag, timeout_sec);
    return res.success && !res.not_modified;
}

} // namespace net
