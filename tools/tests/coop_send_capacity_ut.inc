/* Exercise the send hook directly. MQ1 channel slots have independent state. */
typedef struct {
    uint64_t eid;
    unsigned calls, frees;
} SendPeerUt;

static SendPeerUt send_peers[82];
static _Alignas(16) unsigned char send_mgr[1024];
static unsigned send_errors, send_calls, send_frees;

static void send_peer_free(void *arr, uint64_t stride)
{
    uint64_t *data;
    memcpy(&data, arr, sizeof(data));
    if (stride != 8 || ((int32_t *)arr)[2] || ((int32_t *)arr)[3] != 1) ++send_errors;
    ++send_frees;
    for (unsigned i = 0; i < 82; ++i) {
        if (data == &send_peers[i].eid) {
            if (++send_peers[i].frees != 1) ++send_errors;
            return;
        }
    }
    ++send_errors;
}

static void send_peer_record(void *mgr, void *client, uint32_t ms)
{
    SendPeerUt *peer = client;
    unsigned char *rm = mgr;
    uint64_t *data;
    memcpy(&data, rm + 256, sizeof(data));
    int32_t *size = (int32_t *)(rm + 264);
    int32_t *p1 = (int32_t *)(rm + 284), *p2 = (int32_t *)(rm + 292);
    int32_t id = (int32_t)(peer - send_peers);
    if (!peer->calls) {
        if (data || size[0] || size[1] || *p1 != 524288 || *p2 != 262144) ++send_errors;
    } else {
        if (ms != 1000 + 20 * peer->calls || data != &peer->eid || size[0] != 1 || size[1] != 1 ||
            *p1 != 524288 * 20 / 1000 - id || *p2 != 262144 * 20 / 1000 + id || peer->frees)
            ++send_errors;
    }
    data = &peer->eid;
    memcpy(rm + 256, &data, sizeof(data));
    size[0] = size[1] = 1;
    *p1 = -id;
    *p2 = id;
    ++peer->calls;
    ++send_calls;
}

static void send_peer_begin(void)
{
    coop_net_hooks_reset();
    memset(send_peers, 0, sizeof(send_peers));
    memset(send_mgr, 0, sizeof(send_mgr));
    send_errors = send_calls = send_frees = 0;
    g_coop_send_rate_hz = 50;
    g_coop_budget_mult = 1;
    g_coop_auto_buffer = 0;
    g_orig_coop_send_fn = send_peer_record;
    g_coop_free_arr_fn = send_peer_free;
}

static int test_send_capacity(void)
{
    int bad = 0;
    const unsigned counts[] = { 63, 64, 65, 80 };
    for (unsigned c = 0; c < sizeof(counts) / sizeof(counts[0]); ++c) {
        unsigned n = counts[c];
        send_peer_begin();
        const unsigned offsets[] = { 0, 19, 20, 21, 40 };
        for (unsigned t = 0; t < 5; ++t) {
            for (unsigned i = 0; i < n; ++i) {
                coop_send_throttle_hook(send_mgr, &send_peers[i], 1000 + offsets[t]);
                if (send_peers[i].calls != 1 + offsets[t] / 20) ++send_errors;
            }
        }
        printf("send rotation n=%u calls=%u frees=%u errors=%u\n", n, send_calls, send_frees, send_errors);
        bad |= send_calls != n * 3 || send_frees || send_errors;
    }
    /* Overflow must not evict the next 79 peers in scan order. */
    send_peer_begin();
    for (unsigned i = 0; i < 82; ++i)
        coop_send_throttle_hook(send_mgr, &send_peers[i], 1000);
    for (unsigned i = 0; i < 79; ++i) {
        coop_send_throttle_hook(send_mgr, &send_peers[i], 1019);
        coop_send_throttle_hook(send_mgr, &send_peers[i], 1020);
    }
    coop_send_throttle_hook(send_mgr, &send_peers[81], 1020);
    bad |= send_calls != 162 || send_frees != 2 || !send_peers[79].frees || !send_peers[80].frees || send_errors;
    printf("send overflow calls=%u frees=%u errors=%u\n", send_calls, send_frees, send_errors);

    /* Across a 32-bit tick wrap, exactly 5000 ms is still protected. */
    send_peer_begin();
    coop_send_throttle_hook(send_mgr, &send_peers[0], UINT32_MAX - 3999u);
    for (unsigned i = 1; i <= 80; ++i)
        coop_send_throttle_hook(send_mgr, &send_peers[i], 1000);
    bad |= send_calls != 81 || send_frees != 1 || !send_peers[79].frees || send_errors;

    /* At 5001 ms, recycle the stale peer instead of the active last slot. */
    send_peer_begin();
    coop_send_throttle_hook(send_mgr, &send_peers[0], UINT32_MAX - 3999u);
    for (unsigned i = 1; i < 80; ++i)
        coop_send_throttle_hook(send_mgr, &send_peers[i], 1000);
    coop_send_throttle_hook(send_mgr, &send_peers[80], 1001);
    coop_send_throttle_hook(send_mgr, &send_peers[79], 1002);
    bad |= send_calls != 81 || send_frees != 1 || !send_peers[0].frees || send_errors;
    printf("send idle calls=%u frees=%u errors=%u\n", send_calls, send_frees, send_errors);
    coop_net_hooks_reset();
    g_orig_coop_send_fn = NULL;
    g_coop_free_arr_fn = NULL;
    return bad;
}
