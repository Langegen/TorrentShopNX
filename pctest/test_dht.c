/* PC unit tests for dht_search_active() and search continuity state in dht.c. */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "dht.h"

static int s_fake_sent_count = 0;

static ssize_t fake_dht_sendto(int fd, const void *buf, size_t len, int flags,
                               const struct sockaddr *to, socklen_t tolen) {
    (void)fd;
    (void)buf;
    (void)flags;
    (void)to;
    (void)tolen;
    s_fake_sent_count++;
    return (ssize_t)len;
}

/* Intercept dht.c outbound datagrams so the test runs deterministically offline. */
#undef sendto
#define sendto fake_dht_sendto

#include "../source/engine/dht.c"

typedef struct {
    int values_calls;
    int search_done_calls;
    uint32_t last_peer_ip_be;
    uint16_t last_peer_port_be;
} dht_test_events_t;

static void on_dht_test_event(void *closure, int event, const unsigned char *info_hash,
                              const void *data, size_t data_len) {
    (void)info_hash;
    dht_test_events_t *ev = (dht_test_events_t *)closure;
    if (event == DHT_EVENT_VALUES && data && data_len >= 6) {
        const unsigned char *p = (const unsigned char *)data;
        ev->values_calls++;
        memcpy(&ev->last_peer_ip_be, p, 4);
        memcpy(&ev->last_peer_port_be, p + 4, 2);
    } else if (event == DHT_EVENT_SEARCH_DONE) {
        ev->search_done_calls++;
    }
}

static struct sockaddr_in make_sin(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint16_t port) {
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port);
    uint32_t addr = ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | (uint32_t)d;
    sin.sin_addr.s_addr = htonl(addr);
    return sin;
}

static int build_gp_reply(unsigned char *out, int cap,
                          unsigned short sr_tid,
                          const unsigned char *responder_id,
                          const char *token,
                          const unsigned char *next_node_id,
                          const struct sockaddr_in *next_node_sa,
                          const struct sockaddr_in *peer_sa) {
    int n = 0;
    unsigned char tid[4];
    make_tid(tid, "gp", sr_tid);

    n += snprintf((char *)out + n, cap - n, "d1:rd2:id20:");
    assert(n + 20 < cap);
    memcpy(out + n, responder_id, 20);
    n += 20;

    if (next_node_id && next_node_sa) {
        n += snprintf((char *)out + n, cap - n, "5:nodes26:");
        assert(n + 26 < cap);
        memcpy(out + n, next_node_id, 20);
        n += 20;
        memcpy(out + n, &next_node_sa->sin_addr.s_addr, 4);
        n += 4;
        memcpy(out + n, &next_node_sa->sin_port, 2);
        n += 2;
    }

    if (token) {
        int tlen = (int)strlen(token);
        n += snprintf((char *)out + n, cap - n, "5:token%d:%s", tlen, token);
    }

    if (peer_sa) {
        n += snprintf((char *)out + n, cap - n, "6:valuesl6:");
        assert(n + 7 < cap);
        memcpy(out + n, &peer_sa->sin_addr.s_addr, 4);
        n += 4;
        memcpy(out + n, &peer_sa->sin_port, 2);
        n += 2;
        n += snprintf((char *)out + n, cap - n, "e");
    }

    n += snprintf((char *)out + n, cap - n, "e1:t4:");
    assert(n + 4 + 7 < cap);
    memcpy(out + n, tid, 4);
    n += 4;
    n += snprintf((char *)out + n, cap - n, "1:y1:re");
    out[n] = '\0';
    return n;
}

static struct search_node *find_snode(struct search *sr, const unsigned char *id) {
    for (int i = 0; i < sr->numnodes; i++) {
        if (memcmp(sr->nodes[i].id, id, 20) == 0)
            return &sr->nodes[i];
    }
    return NULL;
}

int main(void) {
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    assert(sock >= 0);

    unsigned char myid[20];
    unsigned char ih[20];
    unsigned char other_ih[20];
    unsigned char node1_id[20];
    unsigned char node2_id[20];
    memset(myid, 0x11, 20);
    memset(ih, 0xAA, 20);
    memset(other_ih, 0xBB, 20);
    memset(node1_id, 0x55, 20);
    memset(node2_id, 0xAB, 20); /* closer to ih (0xAA) than 0x55 */

    assert(dht_init(sock, -1, myid, NULL) >= 0);

    /* Non-existent / NULL searches report inactive. */
    assert(dht_search_active(NULL, AF_INET) == 0);
    assert(dht_search_active(ih, AF_INET) == 0);

    struct sockaddr_in sa1 = make_sin(192, 0, 2, 1, 6881);
    struct sockaddr_in sa2 = make_sin(192, 0, 2, 2, 6881);
    struct sockaddr_in peer_sa = make_sin(198, 51, 100, 42, 6882);

    assert(new_node(node1_id, (struct sockaddr *)&sa1, sizeof(sa1), 2) != NULL);

    dht_test_events_t ev;
    memset(&ev, 0, sizeof(ev));

    int sent0 = s_fake_sent_count;
    int rc = dht_search(ih, 0, AF_INET, on_dht_test_event, &ev);
    assert(rc >= 0);
    assert(s_fake_sent_count > sent0);

    /* Newly started search is active for (ih, AF_INET) only. */
    assert(dht_search_active(ih, AF_INET) == 1);
    assert(dht_search_active(other_ih, AF_INET) == 0);
    assert(dht_search_active(ih, AF_INET6) == 0);
    assert(searches != NULL && memcmp(searches->id, ih, 20) == 0);
    unsigned short sr_tid = searches->tid;

    /* Reply from hop 1 adds closer node2 and preserves active search state. */
    unsigned char pkt[512];
    int pkt_len = build_gp_reply(pkt, (int)sizeof(pkt), sr_tid,
                                 node1_id, "tok1", node2_id, &sa2, NULL);
    time_t tosleep = 0;
    rc = dht_periodic(pkt, pkt_len, (struct sockaddr *)&sa1, sizeof(sa1),
                      &tosleep, on_dht_test_event, &ev);
    assert(rc >= 0);
    assert(dht_search_active(ih, AF_INET) == 1);

    struct search_node *sn1 = find_snode(searches, node1_id);
    struct search_node *sn2 = find_snode(searches, node2_id);
    assert(sn1 != NULL && sn1->replied == 1);
    assert(sn1->token_len == 4 && memcmp(sn1->token, "tok1", 4) == 0);
    assert(sn2 != NULL);

    /* Calling dht_search() when dht_search_active() is false vs guarding when true:
     * verify guard prevents resetting replied/token state while search walks hop 2. */
    if (!dht_search_active(ih, AF_INET))
        dht_search(ih, 0, AF_INET, on_dht_test_event, &ev);
    assert(sn1->replied == 1 && sn1->token_len == 4);

    /* Reply from hop 2 delivers peer value; once all nodes replied, step completes search. */
    pkt_len = build_gp_reply(pkt, (int)sizeof(pkt), sr_tid,
                             node2_id, "tok2", NULL, NULL, &peer_sa);
    rc = dht_periodic(pkt, pkt_len, (struct sockaddr *)&sa2, sizeof(sa2),
                      &tosleep, on_dht_test_event, &ev);
    assert(rc >= 0);
    assert(ev.values_calls == 1);
    assert(ev.last_peer_ip_be == peer_sa.sin_addr.s_addr);
    assert(ev.last_peer_port_be == peer_sa.sin_port);

    /* Advance step_time/search_time by 6s so do_searches() runs search_step() and finalizes search. */
    searches->step_time = now.tv_sec - 6;
    search_time = now.tv_sec;
    rc = dht_periodic(NULL, 0, NULL, 0, &tosleep, on_dht_test_event, &ev);
    assert(rc >= 0);
    assert(ev.search_done_calls == 1);
    assert(dht_search_active(ih, AF_INET) == 0);

    /* Once inactive, a new dht_search() is permitted and reactivates the search. */
    assert(dht_search(ih, 0, AF_INET, on_dht_test_event, &ev) >= 0);
    assert(dht_search_active(ih, AF_INET) == 1);

    dht_uninit();
    close(sock);
    printf("PASS: test_dht (all checks)\n");
    return 0;
}
