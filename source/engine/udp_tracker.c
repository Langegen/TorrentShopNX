#include "udp_tracker.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

// BEP 15 magic protocol id used to initiate a connection.
#define UDP_PROTOCOL_ID 0x41727101980ULL

enum { ACTION_CONNECT = 0, ACTION_ANNOUNCE = 1, ACTION_ERROR = 3 };

static void set_err(char *err, size_t errlen, const char *msg) {
    if (err && errlen) snprintf(err, errlen, "%s", msg);
}

// Splits "udp://host:port/path" into host and port. Returns 0 on success.
static int parse_udp_url(const char *url, char *host, size_t hostlen, char *port, size_t portlen) {
    if (strncmp(url, "udp://", 6) != 0) return -1;
    const char *h = url + 6;

    const char *colon = strchr(h, ':');
    if (!colon) return -1;
    // Port ends at the next '/' or end of string.
    const char *slash = strchr(colon, '/');
    const char *pend = slash ? slash : colon + strlen(colon);

    size_t hlen = (size_t)(colon - h);
    size_t plen = (size_t)(pend - (colon + 1));
    if (hlen == 0 || hlen >= hostlen || plen == 0 || plen >= portlen) return -1;

    memcpy(host, h, hlen); host[hlen] = '\0';
    memcpy(port, colon + 1, plen); port[plen] = '\0';
    return 0;
}

// Big-endian writers into a byte buffer.
static void put32(uint8_t *p, uint32_t v) {
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}
static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)(v >> 32));
    put32(p + 4, (uint32_t)v);
}
static uint32_t get32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// Sends one datagram and waits for a reply, retrying on timeout. UDP is lossy,
// so BEP 15 mandates retransmission; we retry a few times to survive packet
// loss on congested links, then give up to stay responsive.
static bool is_local_sock_err(int e) {
    return e == ENOBUFS || e == ENOMEM || e == EAGAIN || e == EWOULDBLOCK
#ifdef __SWITCH__
        || e == 105
#endif
    ;
}

static int request_reply(int sock, const uint8_t *req, size_t reqlen,
                         uint8_t *resp, size_t respcap, ssize_t *resplen,
                         uint32_t expect_txid, uint8_t expect_action,
                         const volatile bool *cancel) {
    // 2s per attempt (4 * 500ms); connect fails fast (4s max) so unreachable
    // trackers free announce slots quickly, announce keeps 3 attempts (6s max).
    const int max_attempts = (expect_action == ACTION_CONNECT) ? 2 : 3;
    for (int attempt = 0; attempt < max_attempts; attempt++) {
        if (cancel && *cancel) return -3;  // teardown: don't wait out the recv
        if (send(sock, req, reqlen, 0) < 0) {
            return is_local_sock_err(errno) ? -3 : -1;
        }

        // Poll up to 4 * 500ms = 2s per attempt so cancel wakes within 500ms.
        for (int wait_slice = 0; wait_slice < 4; wait_slice++) {
            if (cancel && *cancel) return -3;
            ssize_t n = recv(sock, resp, respcap, 0);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ETIMEDOUT) continue;
                break;
            }
            if (n < 16) continue;  // too short; keep waiting in this attempt

            uint32_t action = get32(resp);
            uint32_t txid = get32(resp + 4);
            if (txid != expect_txid) continue;
            if (action == ACTION_ERROR) return -2;  // tracker rejected us
            if (action != expect_action) continue;

            *resplen = n;
            return 0;
        }
    }
    return -1;
}

int udp_announce(const char *url, const uint8_t info_hash[20],
                 const uint8_t peer_id[20], int64_t left,
                 bool first, int port,
                 peer_addr *peers, int max_peers,
                 const volatile bool *cancel, char *err, size_t errlen) {
    if (cancel && *cancel) {
        set_err(err, errlen, "cancelled");
        return -2;
    }
    char host[256], portstr[16];
    if (parse_udp_url(url, host, sizeof(host), portstr, sizeof(portstr)) != 0) {
        set_err(err, errlen, "invalid udp URL");
        return -1;
    }

    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res) {
        set_err(err, errlen, "DNS resolution failed");
        return -1;
    }
    if (cancel && *cancel) {
        freeaddrinfo(res);
        set_err(err, errlen, "cancelled");
        return -2;
    }

    int sock = socket(AF_INET, SOCK_DGRAM, 0);
#ifdef __SWITCH__
    if (sock < 0 && errno == 105) {
        svcSleepThread(50000000ULL); // 50ms sleep if buffer pool momentarily full
        sock = socket(AF_INET, SOCK_DGRAM, 0);
    }
#endif
    if (sock < 0) {
        int e = errno;
        freeaddrinfo(res);
        char ebuf[64];
        snprintf(ebuf, sizeof(ebuf), "UDP socket failed (errno=%d)", e);
        set_err(err, errlen, ebuf);
        return is_local_sock_err(e) ? -2 : -1;
    }
#ifdef __SWITCH__
    int rcvbuf = 16 * 1024;
    int sndbuf = 8 * 1024;
    setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    setsockopt(sock, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
#endif
    struct timeval tv = { .tv_sec = 0, .tv_usec = 500000 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    if (connect(sock, res->ai_addr, res->ai_addrlen) < 0) {
        int e = errno;
        freeaddrinfo(res);
        close(sock);
        set_err(err, errlen, "UDP connect failed");
        return is_local_sock_err(e) ? -2 : -1;
    }
    freeaddrinfo(res);

    srand((unsigned)time(NULL) ^ (unsigned)(uintptr_t)&sock);

    // --- Step 1: connect, to obtain a short-lived connection_id ---
    uint8_t creq[16];
    uint32_t ctxid = (uint32_t)rand();
    put64(creq, UDP_PROTOCOL_ID);
    put32(creq + 8, ACTION_CONNECT);
    put32(creq + 12, ctxid);

    uint8_t cresp[64];
    ssize_t clen;
    int rc = request_reply(sock, creq, sizeof(creq), cresp, sizeof(cresp), &clen,
                           ctxid, ACTION_CONNECT, cancel);
    if (rc != 0) {
        close(sock);
        set_err(err, errlen, rc == -2 ? "tracker: connect error" :
                             (rc == -3 ? "cancelled/local socket error" : "no connect reply"));
        return rc == -3 ? -2 : -1;
    }
    uint64_t connection_id = ((uint64_t)get32(cresp + 8) << 32) | get32(cresp + 12);

    // --- Step 2: announce ---
    uint8_t areq[98];
    uint32_t atxid = (uint32_t)rand();
    put64(areq + 0, connection_id);
    put32(areq + 8, ACTION_ANNOUNCE);
    put32(areq + 12, atxid);
    memcpy(areq + 16, info_hash, 20);
    memcpy(areq + 36, peer_id, 20);
    put64(areq + 56, 0);                     // downloaded
    put64(areq + 64, (uint64_t)left);        // left
    put64(areq + 72, 0);                     // uploaded
    put32(areq + 80, first ? 2 : 0);         // event: started or none
    put32(areq + 84, 0);                     // IP (0 = use source)
    put32(areq + 88, torrent_announce_key()); // key: stable for the process
    put32(areq + 92, (uint32_t)max_peers);   // num_want
    areq[96] = (uint8_t)(port >> 8);
    areq[97] = (uint8_t)(port & 0xff);

    // Response: 20-byte header + 6 bytes per peer (room for 512 peers).
    uint8_t aresp[20 + 6 * 512];
    ssize_t alen;
    rc = request_reply(sock, areq, sizeof(areq), aresp, sizeof(aresp), &alen,
                       atxid, ACTION_ANNOUNCE, cancel);
    close(sock);
    if (rc != 0) {
        set_err(err, errlen, rc == -2 ? "tracker: announce error" :
                             (rc == -3 ? "cancelled/local socket error" : "no announce reply"));
        return rc == -3 ? -2 : -1;
    }

    int count = 0;
    for (ssize_t off = 20; off + 6 <= alen && count < max_peers; off += 6) {
        memcpy(&peers[count].ip, aresp + off, 4);
        peers[count].port = (uint16_t)((aresp[off + 4] << 8) | aresp[off + 5]);
        if (peers[count].port) count++;
    }
    return count;
}
