#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>
#include <switch.h>
#include <mbedtls/sha1.h>

#ifdef __MINGW32__
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

#include "torrent_meta.h"
#include "magnet.h"

static int tests_run = 0;
static int tests_failed = 0;

#define TEST(name) static void test_##name(void)
#define RUN(name) do { tests_run++; printf("  " #name " ... "); fflush(stdout); test_##name(); printf("OK\n"); } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); tests_failed++; return; } while (0)
#define ASSERT(cond) do { if (!(cond)) FAIL(#cond); } while (0)

TEST(load_torrent_file) {
    torrent_meta t;
    char err[256] = {0};
    int rc = torrent_load(&t, "pctest/test.torrent", err, sizeof(err));
    ASSERT(rc == 0);
    ASSERT(t.total_len == 1024);
    ASSERT(t.piece_len == 262144);
    ASSERT(t.piece_count == 1);
    ASSERT(t.file_count == 1);
    ASSERT(strcmp(t.name, "test") == 0);
    ASSERT(t.file_count == 1);
    ASSERT(t.files[0].length == 1024);
    ASSERT(strcmp(t.files[0].path, "test") == 0);

    static const uint8_t expected[20] = {
        0x00, 0xe2, 0xd5, 0xf6, 0x86, 0xf7, 0x78, 0x4d,
        0xb5, 0xf7, 0x9a, 0x99, 0x17, 0xcb, 0x8e, 0x6a,
        0xc0, 0x52, 0x74, 0x7f
    };
    ASSERT(memcmp(t.info_hash, expected, 20) == 0);
    torrent_unload(&t);
}

TEST(piece_len_last) {
    torrent_meta t;
    char err[256] = {0};
    int rc = torrent_load(&t, "pctest/test.torrent", err, sizeof(err));
    ASSERT(rc == 0);
    ASSERT(torrent_piece_len(&t, 0) == 1024);
    torrent_unload(&t);
}

TEST(meta_cache_hit) {
    // A magnet whose metadata was fetched earlier must load from the disk
    // cache without touching the network (no trackers in the magnet).
    torrent_meta_cache_set_dir("pctest/meta_cache");

    const char *info =
        "d4:name4:test12:piece lengthi1024e6:pieces20:"
        "aaaaaaaaaaaaaaaaaaaa6:lengthi1024ee";
    size_t info_len = strlen(info);

    uint8_t ih[20];
    mbedtls_sha1((const unsigned char *)info, info_len, ih);

    char hex[41];
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 20; i++) {
        hex[i * 2]     = digits[ih[i] >> 4];
        hex[i * 2 + 1] = digits[ih[i] & 0x0f];
    }
    hex[40] = '\0';

    mkdir("pctest/meta_cache", 0755);
    char path[320];
    snprintf(path, sizeof(path), "pctest/meta_cache/%s.meta", hex);
    FILE *f = fopen(path, "wb");
    ASSERT(f != NULL);
    ASSERT(fwrite(info, 1, info_len, f) == info_len);
    fclose(f);

    char magnet[512];
    snprintf(magnet, sizeof(magnet), "magnet:?xt=urn:btih:%s", hex);

    torrent_meta t;
    char err[256] = {0};
    int rc = torrent_load_magnet_peers(&t, magnet, NULL, 0, NULL,
                                       err, sizeof(err));
    ASSERT(rc == 0);
    ASSERT(t.file_count == 1);
    ASSERT(strcmp(t.name, "test") == 0);
    ASSERT(t.piece_len == 1024);
    ASSERT(t.piece_count == 1);
    ASSERT(t.files[0].length == 1024);
    torrent_unload(&t);
    remove(path);
}

static int write_file(const char *path, const char *data) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = strlen(data);
    int ok = fwrite(data, 1, n, f) == n;
    fclose(f);
    return ok ? 0 : -1;
}

static int has_tracker(const torrent_meta *t, const char *url) {
    for (int i = 0; i < t->tracker_count; i++)
        if (strcmp(t->trackers[i], url) == 0) return 1;
    return 0;
}

// The t-ru mirror check must look only at the announce URL, not at whatever
// follows it in the file (here: a comment mentioning the tracker).
TEST(tracker_mirrors_only_from_announce_url) {
    const char *path = "pctest/tmp_comment.torrent";
    ASSERT(write_file(path,
        "d8:announce22:http://a.example/annou"
        "7:comment25:mirror at bt.t-ru.org/ann"
        "4:infod6:lengthi1024e4:name4:test12:piece lengthi1024e"
        "6:pieces20:aaaaaaaaaaaaaaaaaaaaee") == 0);
    torrent_meta t;
    char err[256] = {0};
    int rc = torrent_load(&t, path, err, sizeof(err));
    remove(path);
    ASSERT(rc == 0);
    ASSERT(has_tracker(&t, "http://a.example/annou"));
    ASSERT(!has_tracker(&t, "http://bt2.t-ru.org/ann?magnet"));
    torrent_unload(&t);
}

TEST(tracker_mirrors_added_for_t_ru_announce) {
    const char *path = "pctest/tmp_tru.torrent";
    ASSERT(write_file(path,
        "d8:announce26:http://bt.t-ru.org/ann?x=1"
        "4:infod6:lengthi1024e4:name4:test12:piece lengthi1024e"
        "6:pieces20:aaaaaaaaaaaaaaaaaaaaee") == 0);
    torrent_meta t;
    char err[256] = {0};
    int rc = torrent_load(&t, path, err, sizeof(err));
    remove(path);
    ASSERT(rc == 0);
    ASSERT(has_tracker(&t, "http://bt2.t-ru.org/ann?magnet"));
    torrent_unload(&t);
}

TEST(meta_cache_has_check) {
    torrent_meta_cache_set_dir("pctest/meta_cache");
    mkdir("pctest/meta_cache", 0755);

    uint8_t ih[20];
    for (int i = 0; i < 20; i++) ih[i] = (uint8_t)(0xA0 + i);
    char hex[41];
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 20; i++) {
        hex[i * 2]     = digits[ih[i] >> 4];
        hex[i * 2 + 1] = digits[ih[i] & 0x0f];
    }
    hex[40] = '\0';

    char path[320];
    snprintf(path, sizeof(path), "pctest/meta_cache/%s.meta", hex);
    remove(path);

    ASSERT(!torrent_meta_cache_has(ih));
    ASSERT(write_file(path, "d4:name1:ae") == 0);
    ASSERT(torrent_meta_cache_has(ih));
    remove(path);
    ASSERT(!torrent_meta_cache_has(ih));
}

typedef struct {
    int listener;
    volatile int hits;
    volatile bool stop;
} loopback_http_ctx;

static void loopback_http_tracker_fn(void *arg) {
    loopback_http_ctx *ctx = (loopback_http_ctx *)arg;
    const char *body = "d8:intervali60e5:peers0:e";
    char resp[256];
    int rlen = snprintf(resp, sizeof(resp),
                        "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
                        strlen(body), body);
    while (!ctx->stop) {
        struct pollfd pfd = { (SOCKET)ctx->listener, POLLIN, 0 };
        int rc = poll(&pfd, 1, 30);
        if (rc <= 0 || !(pfd.revents & POLLIN)) continue;
        struct sockaddr_in sa;
        socklen_t sl = sizeof(sa);
        int cli = accept(ctx->listener, (struct sockaddr *)&sa, &sl);
        if (cli < 0) continue;
        char req[1024];
        recv(cli, req, sizeof(req), 0);
        ctx->hits++;
        send(cli, resp, rlen, 0);
        close(cli);
    }
}

TEST(tracker_cooldown_and_blackout) {
    torrent_tracker_reset_cooldowns();

    // Local errors must never cool down a tracker.
    const char *local_url = "http://local-err.example/ann";
    for (int i = 0; i < 5; i++) torrent_tracker_record_status(local_url, false, true);
    ASSERT(!torrent_tracker_is_cooled_down(local_url));

    // Remote failures cool down after 3 hits; valid 0-peer transport_ok resets it.
    const char *flaky = "http://flaky.example/ann";
    torrent_tracker_record_status(flaky, false, false);
    torrent_tracker_record_status(flaky, false, false);
    ASSERT(!torrent_tracker_is_cooled_down(flaky));
    torrent_tracker_record_status(flaky, false, false);
    ASSERT(torrent_tracker_is_cooled_down(flaky));
    torrent_tracker_record_status(flaky, true, false);
    ASSERT(!torrent_tracker_is_cooled_down(flaky));

    // Blackout guard + live HTTP 0-peer valid reply.
    int lsock = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT(lsock >= 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = 0;
    ASSERT(bind(lsock, (struct sockaddr *)&sa, sizeof(sa)) == 0);
    socklen_t sl = sizeof(sa);
    ASSERT(getsockname(lsock, (struct sockaddr *)&sa, &sl) == 0);
    ASSERT(listen(lsock, 4) == 0);
    uint16_t port = ntohs(sa.sin_port);

    loopback_http_ctx hctx = { lsock, 0, false };
    Thread th;
    ASSERT(threadCreate(&th, loopback_http_tracker_fn, &hctx, NULL, 0x4000, 0x2C, -2) == 0);
    threadStart(&th);

    char url_ok[128];
    snprintf(url_ok, sizeof(url_ok), "http://127.0.0.1:%u/ann", (unsigned)port);
    const char *url_dead = "http://127.0.0.1:1/ann";

    // Pre-cool EVERY tracker so blackout guard must override the cooldown.
    for (int i = 0; i < 3; i++) {
        torrent_tracker_record_status(url_ok, false, false);
        torrent_tracker_record_status(url_dead, false, false);
    }
    ASSERT(torrent_tracker_is_cooled_down(url_ok));
    ASSERT(torrent_tracker_is_cooled_down(url_dead));

    torrent_meta stub;
    memset(&stub, 0, sizeof(stub));
    for (int i = 0; i < 20; i++) stub.info_hash[i] = (uint8_t)(i + 1);
    stub.trackers[0] = (char *)url_ok;
    stub.trackers[1] = (char *)url_dead;
    stub.tracker_count = 2;

    peer_addr peers[16];
    char err[128] = {0};
    torrent_announce(&stub, peers, 16, NULL, err, sizeof(err));

    hctx.stop = true;
    close(lsock);
    threadWaitForExit(&th);
    threadClose(&th);

    ASSERT(hctx.hits >= 1);
    ASSERT(!torrent_tracker_is_cooled_down(url_ok));
    torrent_tracker_reset_cooldowns();
}

TEST(magnet_t_ru_mirrors) {
    magnet_info m;
    char err[128] = {0};
    int rc = magnet_parse(
        "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"
        "&tr=http%3A%2F%2Fbt.t-ru.org%2Fann%3Fmagnet",
        &m, err, sizeof(err));
    ASSERT(rc == 0);

    const char *expected[4] = {
        "http://bt.t-ru.org/ann?magnet",
        "http://bt2.t-ru.org/ann?magnet",
        "http://bt3.t-ru.org/ann?magnet",
        "http://bt4.t-ru.org/ann?magnet",
    };
    for (int k = 0; k < 4; k++) {
        int found = 0;
        for (int i = 0; i < m.tracker_count; i++) {
            if (strcmp(m.trackers[i], expected[k]) == 0) { found = 1; break; }
        }
        ASSERT(found);
    }
    magnet_free(&m);
}

TEST(default_trackers_and_self_peer_filter) {
    torrent_meta t;
    char err[256] = {0};
    ASSERT(torrent_load(&t, "pctest/test.torrent", err, sizeof(err)) == 0);
    ASSERT(!has_tracker(&t, "udp://tracker.opentrackr.org:1337/announce"));
    ASSERT(has_tracker(&t, "udp://open.stealth.si:80/announce"));
    ASSERT(has_tracker(&t, "udp://tracker.qu.ax:6969/announce"));
    ASSERT(has_tracker(&t, "udp://leet-tracker.moe:1337/announce"));
    ASSERT(has_tracker(&t, "udp://open.demonii.com:1337/announce"));
    ASSERT(has_tracker(&t, "udp://explodie.org:6969/announce"));
    ASSERT(has_tracker(&t, "udp://tracker.torrent.eu.org:451/announce"));
    ASSERT(has_tracker(&t, "udp://tracker.dler.org:6969/announce"));
    torrent_unload(&t);

    int saved_port = torrent_announce_port();
    torrent_clear_external_ip();

    const char *ignored[] = {
        "0.0.0.0", "10.0.0.1", "127.0.0.1", "169.254.1.1",
        "172.16.0.1", "172.31.255.254", "192.168.1.104", "224.0.0.1"
    };
    for (size_t i = 0; i < sizeof(ignored) / sizeof(ignored[0]); i++) {
        torrent_set_external_ip(inet_addr(ignored[i]));
        ASSERT(torrent_external_ip() == 0);
    }

    uint32_t pub = inet_addr("95.27.161.169");
    uint32_t other = inet_addr("95.27.161.170");
    torrent_set_announce_port(6882);
    torrent_set_external_ip(pub);
    ASSERT(torrent_external_ip() == pub);

    ASSERT(torrent_is_self_peer(pub, 6882));
    ASSERT(!torrent_is_self_peer(pub, 6881));
    ASSERT(!torrent_is_self_peer(other, 6882));
    ASSERT(!torrent_is_self_peer(htonl(INADDR_LOOPBACK), 6882));

    torrent_clear_external_ip();
    torrent_set_announce_port(saved_port);
}

static uint64_t tm_now_ms(void) {
    return (armGetSystemTick() * 1000ULL) / armGetSystemTickFreq();
}

typedef struct {
    int listener;
    int delay_ms;
    bool hold_open;
    uint32_t peer_ip_net;
    uint16_t peer_port_host;
    volatile int hits;
    volatile int started_hits;
    volatile bool stop;
} flex_http_ctx;

static void flex_http_tracker_fn(void *arg) {
    flex_http_ctx *ctx = (flex_http_ctx *)arg;
    while (!ctx->stop) {
        struct pollfd pfd = { (SOCKET)ctx->listener, POLLIN, 0 };
        if (poll(&pfd, 1, 25) <= 0 || !(pfd.revents & POLLIN)) continue;
        struct sockaddr_in sa;
        socklen_t sl = sizeof(sa);
        int cli = accept(ctx->listener, (struct sockaddr *)&sa, &sl);
        if (cli < 0) continue;

        char req[2048];
        ssize_t rn = recv(cli, req, sizeof(req) - 1, 0);
        if (rn > 0) {
            req[rn] = '\0';
            if (strstr(req, "event=started") != NULL) ctx->started_hits++;
        }
        ctx->hits++;

        if (ctx->hold_open) {
            while (!ctx->stop) svcSleepThread(25000000ULL);
            close(cli);
            continue;
        }
        for (int ms = 0; ms < ctx->delay_ms && !ctx->stop; ms += 25) {
            svcSleepThread(25000000ULL);
        }
        if (ctx->stop) { close(cli); continue; }

        uint8_t body[64];
        int blen = 0;
        if (ctx->peer_port_host != 0) {
            memcpy(body, "d8:intervali60e5:peers6:", 24);
            blen = 24;
            memcpy(body + blen, &ctx->peer_ip_net, 4); blen += 4;
            body[blen++] = (uint8_t)(ctx->peer_port_host >> 8);
            body[blen++] = (uint8_t)(ctx->peer_port_host & 0xff);
            body[blen++] = 'e';
        } else {
            memcpy(body, "d8:intervali60e5:peers0:e", 25);
            blen = 25;
        }
        char hdr[160];
        int hlen = snprintf(hdr, sizeof(hdr),
                            "HTTP/1.1 200 OK\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
                            blen);
        send(cli, hdr, hlen, 0);
        send(cli, (const char *)body, blen, 0);
        close(cli);
    }
}

typedef struct {
    int sock;
    uint32_t peer_ip_net;
    uint16_t peer_port_host;
    volatile int announces;
    volatile int started_announces;
    volatile bool stop;
} mock_udp_tracker_ctx;

static void mock_udp_tracker_fn(void *arg) {
    mock_udp_tracker_ctx *ctx = (mock_udp_tracker_ctx *)arg;
    while (!ctx->stop) {
        struct pollfd pfd = { (SOCKET)ctx->sock, POLLIN, 0 };
        if (poll(&pfd, 1, 25) <= 0 || !(pfd.revents & POLLIN)) continue;
        uint8_t buf[256];
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        ssize_t n = recvfrom(ctx->sock, (char *)buf, sizeof(buf), 0,
                             (struct sockaddr *)&from, &fl);
        if (n < 16) continue;
        uint32_t action = ((uint32_t)buf[8] << 24) | ((uint32_t)buf[9] << 16) |
                          ((uint32_t)buf[10] << 8) | buf[11];
        if (action == 0) {
            uint8_t resp[16];
            memset(resp, 0, sizeof(resp));
            memcpy(resp + 4, buf + 12, 4);
            resp[15] = 1;
            sendto(ctx->sock, (const char *)resp, sizeof(resp), 0,
                   (struct sockaddr *)&from, fl);
        } else if (action == 1 && n >= 98) {
            uint32_t ev = ((uint32_t)buf[80] << 24) | ((uint32_t)buf[81] << 16) |
                          ((uint32_t)buf[82] << 8) | buf[83];
            ctx->announces++;
            if (ev == 2) ctx->started_announces++;
            uint8_t resp[26];
            memset(resp, 0, sizeof(resp));
            resp[3] = 1;
            memcpy(resp + 4, buf + 12, 4);
            resp[11] = 60;
            resp[19] = 1;
            memcpy(resp + 20, &ctx->peer_ip_net, 4);
            resp[24] = (uint8_t)(ctx->peer_port_host >> 8);
            resp[25] = (uint8_t)(ctx->peer_port_host & 0xff);
            sendto(ctx->sock, (const char *)resp, sizeof(resp), 0,
                   (struct sockaddr *)&from, fl);
        }
    }
}

typedef struct {
    uint64_t t0_ms;
    uint64_t udp_cb_ms;
    uint64_t http_cb_ms;
    bool got_udp;
    bool got_http;
    uint32_t udp_ip;
    uint16_t udp_port;
    uint32_t http_ip;
    uint16_t http_port;
    Mutex mu;
} proto_cb_rec;

static void record_proto_peers_cb(void *vctx, const peer_addr *peers, int n) {
    proto_cb_rec *r = (proto_cb_rec *)vctx;
    uint64_t dt = tm_now_ms() - r->t0_ms;
    mutexLock(&r->mu);
    for (int i = 0; i < n; i++) {
        if (peers[i].ip == r->udp_ip && peers[i].port == r->udp_port && !r->got_udp) {
            r->got_udp = true;
            r->udp_cb_ms = dt;
        }
        if (peers[i].ip == r->http_ip && peers[i].port == r->http_port && !r->got_http) {
            r->got_http = true;
            r->http_cb_ms = dt;
        }
    }
    mutexUnlock(&r->mu);
}

static int bind_tcp_loopback(uint16_t *out_port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(fd, 8) != 0) {
        close(fd);
        return -1;
    }
    socklen_t sl = sizeof(sa);
    getsockname(fd, (struct sockaddr *)&sa, &sl);
    *out_port = ntohs(sa.sin_port);
    return fd;
}

static int bind_udp_loopback(uint16_t *out_port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(fd);
        return -1;
    }
    socklen_t sl = sizeof(sa);
    getsockname(fd, (struct sockaddr *)&sa, &sl);
    *out_port = ntohs(sa.sin_port);
    return fd;
}

TEST(http_slow_tracker_and_fast_udp_parallel) {
    torrent_tracker_reset_cooldowns();

    uint16_t hport = 0, uport = 0;
    int hfd = bind_tcp_loopback(&hport);
    int ufd = bind_udp_loopback(&uport);
    ASSERT(hfd >= 0 && ufd >= 0);

    // HTTP delays 5.6s (> old 5L timeout); must now succeed AND not block fast UDP.
    flex_http_ctx hctx = { hfd, 5600, false, inet_addr("127.0.0.1"), 6881, 0, 0, false };
    mock_udp_tracker_ctx uctx = { ufd, inet_addr("127.0.0.2"), 6882, 0, 0, false };

    Thread hth, uth;
    ASSERT(threadCreate(&hth, flex_http_tracker_fn, &hctx, NULL, 0x4000, 0x2C, -2) == 0);
    ASSERT(threadCreate(&uth, mock_udp_tracker_fn, &uctx, NULL, 0x4000, 0x2C, -2) == 0);
    threadStart(&hth);
    threadStart(&uth);

    char url_http[128], url_udp[128];
    snprintf(url_http, sizeof(url_http), "http://127.0.0.1:%u/ann?magnet", (unsigned)hport);
    snprintf(url_udp, sizeof(url_udp), "udp://127.0.0.1:%u/announce", (unsigned)uport);

    torrent_meta stub;
    memset(&stub, 0, sizeof(stub));
    for (int i = 0; i < 20; i++) stub.info_hash[i] = (uint8_t)(i + 10);
    // Deliberately put HTTP BEFORE UDP (matching magnet expansion order).
    stub.trackers[0] = url_http;
    stub.trackers[1] = url_udp;
    stub.tracker_count = 2;

    proto_cb_rec rec;
    memset(&rec, 0, sizeof(rec));
    mutexInit(&rec.mu);
    rec.t0_ms = tm_now_ms();
    rec.udp_ip = inet_addr("127.0.0.2"); rec.udp_port = 6882;
    rec.http_ip = inet_addr("127.0.0.1"); rec.http_port = 6881;

    char err[128] = {0};
    int answered = torrent_announce_cb(&stub, record_proto_peers_cb, &rec, NULL, err, sizeof(err));
    uint64_t total_ms = tm_now_ms() - rec.t0_ms;

    hctx.stop = true;
    uctx.stop = true;
    close(hfd);
    close(ufd);
    threadWaitForExit(&hth); threadClose(&hth);
    threadWaitForExit(&uth); threadClose(&uth);

    ASSERT(answered == 2);
    ASSERT(rec.got_udp && rec.udp_cb_ms < 1500);
    ASSERT(rec.got_http && rec.http_cb_ms >= 5000);
    ASSERT(total_ms < 8500);
    ASSERT(!torrent_tracker_is_cooled_down(url_http));
    torrent_tracker_reset_cooldowns();
}

typedef struct {
    volatile bool *cancel;
    int delay_ms;
} delayed_cancel_ctx;

static void delayed_cancel_fn(void *arg) {
    delayed_cancel_ctx *c = (delayed_cancel_ctx *)arg;
    for (int ms = 0; ms < c->delay_ms; ms += 20) svcSleepThread(20000000ULL);
    *c->cancel = true;
}

TEST(curl_multi_fast_cancel) {
    torrent_tracker_reset_cooldowns();
    uint16_t hport = 0;
    int hfd = bind_tcp_loopback(&hport);
    ASSERT(hfd >= 0);

    flex_http_ctx hctx = { hfd, 0, true, 0, 0, 0, 0, false };
    Thread hth, cth;
    ASSERT(threadCreate(&hth, flex_http_tracker_fn, &hctx, NULL, 0x4000, 0x2C, -2) == 0);
    threadStart(&hth);

    volatile bool cancel = false;
    delayed_cancel_ctx cctx = { &cancel, 150 };
    ASSERT(threadCreate(&cth, delayed_cancel_fn, &cctx, NULL, 0x4000, 0x2C, -2) == 0);
    threadStart(&cth);

    char url_http[128];
    snprintf(url_http, sizeof(url_http), "http://127.0.0.1:%u/ann?magnet", (unsigned)hport);

    torrent_meta stub;
    memset(&stub, 0, sizeof(stub));
    memset(stub.info_hash, 0x55, 20);
    stub.trackers[0] = url_http;
    stub.tracker_count = 1;

    uint64_t t0 = tm_now_ms();
    char err[128] = {0};
    torrent_announce_cb_ex(&stub, NULL, NULL, TORRENT_ANNOUNCE_HTTP, &cancel, err, sizeof(err));
    uint64_t dt = tm_now_ms() - t0;

    hctx.stop = true;
    close(hfd);
    threadWaitForExit(&cth); threadClose(&cth);
    threadWaitForExit(&hth); threadClose(&hth);

    ASSERT(dt < 1200);
    ASSERT(!torrent_tracker_is_cooled_down(url_http));
    torrent_tracker_reset_cooldowns();
}

TEST(announce_seq_per_protocol_started) {
    torrent_tracker_reset_cooldowns();
    uint16_t hport = 0, uport = 0;
    int hfd = bind_tcp_loopback(&hport);
    int ufd = bind_udp_loopback(&uport);
    ASSERT(hfd >= 0 && ufd >= 0);

    flex_http_ctx hctx = { hfd, 0, false, 0, 0, 0, 0, false };
    mock_udp_tracker_ctx uctx = { ufd, inet_addr("127.0.0.2"), 6882, 0, 0, false };
    Thread hth, uth;
    ASSERT(threadCreate(&hth, flex_http_tracker_fn, &hctx, NULL, 0x4000, 0x2C, -2) == 0);
    ASSERT(threadCreate(&uth, mock_udp_tracker_fn, &uctx, NULL, 0x4000, 0x2C, -2) == 0);
    threadStart(&hth);
    threadStart(&uth);

    char url_http[128], url_udp[128];
    snprintf(url_http, sizeof(url_http), "http://127.0.0.1:%u/ann", (unsigned)hport);
    snprintf(url_udp, sizeof(url_udp), "udp://127.0.0.1:%u/announce", (unsigned)uport);

    torrent_meta stub;
    memset(&stub, 0, sizeof(stub));
    memset(stub.info_hash, 0x77, 20);
    stub.trackers[0] = url_http;
    stub.trackers[1] = url_udp;
    stub.tracker_count = 2;

    char err[128] = {0};
    torrent_announce_cb_ex(&stub, NULL, NULL, TORRENT_ANNOUNCE_UDP, NULL, err, sizeof(err));
    torrent_announce_cb_ex(&stub, NULL, NULL, TORRENT_ANNOUNCE_UDP, NULL, err, sizeof(err));
    torrent_announce_cb_ex(&stub, NULL, NULL, TORRENT_ANNOUNCE_HTTP, NULL, err, sizeof(err));
    torrent_announce_cb_ex(&stub, NULL, NULL, TORRENT_ANNOUNCE_HTTP, NULL, err, sizeof(err));

    hctx.stop = true;
    uctx.stop = true;
    close(hfd);
    close(ufd);
    threadWaitForExit(&hth); threadClose(&hth);
    threadWaitForExit(&uth); threadClose(&uth);

    ASSERT(uctx.announces == 2 && uctx.started_announces == 1);
    ASSERT(hctx.hits == 2 && hctx.started_hits == 1);
    torrent_tracker_reset_cooldowns();
}

int main(void) {
    torrent_announce_mutex_init();
    printf("Running torrent_meta unit tests:\n");
    RUN(load_torrent_file);
    RUN(piece_len_last);
    RUN(meta_cache_hit);
    RUN(tracker_mirrors_only_from_announce_url);
    RUN(tracker_mirrors_added_for_t_ru_announce);
    RUN(meta_cache_has_check);
    RUN(tracker_cooldown_and_blackout);
    RUN(magnet_t_ru_mirrors);
    RUN(default_trackers_and_self_peer_filter);
    RUN(http_slow_tracker_and_fast_udp_parallel);
    RUN(curl_multi_fast_cancel);
    RUN(announce_seq_per_protocol_started);
    printf("\n%d tests run, %d failed\n", tests_run, tests_failed);
    return tests_failed ? 1 : 0;
}
