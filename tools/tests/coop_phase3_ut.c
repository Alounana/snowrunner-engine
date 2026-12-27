#include "coop_test_common.h"

typedef uint64_t (*UT_WheelWakeFn)(void *wmodel, const unsigned char *truck_state, int widx);
typedef uint64_t (*UT_ApplyModelFn)(void *model, float a2, const unsigned char *a3, void *a4, void *a5, char a6,
                                    uintptr_t a7, char a8, char a9, uint8_t *a10, char a11);
typedef unsigned char (*UT_TruckUnpackFn)(void *stream, void *ctx, void *state);

static unsigned char *g_ut_apply_body0 = NULL;

/* Validate emitted destinations, both short branches and the counter relocation. */
int test_coop_strict_tp_cave(const unsigned char *p, const unsigned char *site)
{
    int32_t allow, deny;
    uintptr_t count;
    if (!p || !hexcmp(p, "84c07505e9", 5) || !hexcmp(p + 9, "488b44245883785800740d48b8", 13) ||
        !hexcmp(p + 30, "f0ff00e9", 4))
        return 1;
    memcpy(&allow, p + 5, sizeof(allow));
    memcpy(&deny, p + 34, sizeof(deny));
    memcpy(&count, p + 22, sizeof(count));
    return (uintptr_t)(p + 9) + (intptr_t)allow != (uintptr_t)(site + 24) ||
           (uintptr_t)(p + 38) + (intptr_t)deny != (uintptr_t)(site + 19) || count != (uintptr_t)&g_coop_tp_block;
}

static uint64_t ut_fake_apply_model_keep(void *model, float a2, const unsigned char *a3, void *a4, void *a5, char a6,
                                         uintptr_t a7, char a8, char a9, uint8_t *a10, char a11)
{
    (void)model;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    (void)a6;
    (void)a7;
    (void)a8;
    (void)a9;
    (void)a10;
    (void)a11;
    return 0ULL;
}

static uint64_t ut_fake_apply_model_tp(void *model, float a2, const unsigned char *a3, void *a4, void *a5, char a6,
                                       uintptr_t a7, char a8, char a9, uint8_t *a10, char a11)
{
    (void)model;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    (void)a6;
    (void)a7;
    (void)a8;
    (void)a9;
    (void)a11;
    if (a10) *a10 = 1u;
    if (g_ut_apply_body0) {
        *(float *)(g_ut_apply_body0 + 0x1A0u) = 0.0f;
        *(float *)(g_ut_apply_body0 + 0x1A4u) = 1.0f;
        *(float *)(g_ut_apply_body0 + 0x1A8u) = 0.0f;
    }
    return 1ULL;
}

static uint32_t g_ut_unpack_post_cur = 256u;
static uint8_t g_ut_unpack_post_err = 1u;

static unsigned char ut_fake_truck_unpack_fail(void *stream, void *ctx, void *state)
{
    unsigned char *s = (unsigned char *)stream;
    (void)ctx;
    if (s) {
        *(int32_t *)(s + 36u) = (int32_t)g_ut_unpack_post_cur;
        *(uint8_t *)(s + 10u) = g_ut_unpack_post_err;
    }
    if (state) {
        *(uint32_t *)state = 2u;
    }
    return 0u;
}

static char g_p3_diag_buf[8192];
static unsigned int g_p3_diag_len = 0u;

static void p3_diag_log_fn(const char *msg)
{
    size_t n;
    if (!msg) return;
    n = strlen(msg);
    if (g_p3_diag_len + n + 2u < sizeof(g_p3_diag_buf)) {
        memcpy(g_p3_diag_buf + g_p3_diag_len, msg, n);
        g_p3_diag_len += (unsigned int)n;
        g_p3_diag_buf[g_p3_diag_len++] = '\n';
        g_p3_diag_buf[g_p3_diag_len] = 0;
    }
}

static uint64_t ut_fake_wheel_wake_skipped(void *wmodel, const unsigned char *truck_state, int widx)
{
    (void)wmodel;
    (void)truck_state;
    (void)widx;
    __atomic_fetch_add(&g_coop_wheel_sleep_skips, 1u, __ATOMIC_RELAXED);
    return 0ULL;
}

static uint64_t ut_fake_wheel_wake_active(void *wmodel, const unsigned char *truck_state, int widx)
{
    (void)wmodel;
    (void)truck_state;
    (void)widx;
    return 1ULL;
}

static unsigned ut_send_count;
static void ut_record_send(void *mgr, void *client, uint32_t ms)
{
    (void)mgr;
    (void)client;
    (void)ms;
    ut_send_count++;
}

static _Alignas(16) unsigned char reuse_mgr[2][1024], reuse_client[64];
static uint64_t reuse_ids[2] = { 41, 42 };
static unsigned reuse_calls, reuse_frees, reuse_errors, reuse_nested;

static void reuse_free(void *arr, uint64_t stride)
{
    uint64_t *data;
    memcpy(&data, arr, sizeof(data));
    if (data != reuse_ids || stride != 8 || ((int32_t *)arr)[2] != 0) ++reuse_errors;
    ++reuse_frees;
}

static void reuse_send(void *mgr, void *client, uint32_t ms)
{
    unsigned char *rm = mgr;
    unsigned idx = rm == reuse_mgr[1];
    uint64_t *data;
    memcpy(&data, rm + 256, sizeof(data));
    int32_t *size = (int32_t *)(rm + 264);
    int32_t *p1 = (int32_t *)(rm + 284), *p2 = (int32_t *)(rm + 292);
    ++reuse_calls;
    if (ms == 1021) {
        if (data != reuse_ids + 1 || size[0] != 1 || size[1] != 1 || *p1 != 100 + 524288 * 20 / 1000 ||
            *p2 != 200 + 262144 * 20 / 1000)
            ++reuse_errors;
    } else if (data || size[0] || size[1] || *p1 != 524288 || *p2 != 262144) {
        ++reuse_errors;
    }
    data = reuse_ids + idx;
    memcpy(rm + 256, &data, sizeof(data));
    size[0] = size[1] = 1;
    *p1 = idx ? 100 : -100;
    *p2 = idx ? 200 : -200;
    if (!idx && reuse_nested) coop_send_throttle_hook(reuse_mgr[1], client, ms + 1);
}

static int test_peer_reuse(void)
{
    int bad = 0;
    g_coop_send_rate_hz = 50;
    g_coop_budget_mult = 1;
    g_coop_auto_buffer = 0;
    g_orig_coop_send_fn = reuse_send;
    g_coop_free_arr_fn = reuse_free;
    for (reuse_nested = 0; reuse_nested <= 1; ++reuse_nested) {
        coop_net_hooks_reset();
        reuse_calls = reuse_frees = reuse_errors = 0;
        coop_send_throttle_hook(reuse_mgr[0], reuse_client, 1000);
        if (!reuse_nested) coop_send_throttle_hook(reuse_mgr[1], reuse_client, 1001);
        unsigned first = reuse_calls;
        coop_send_throttle_hook(reuse_mgr[1], reuse_client, 1020);
        unsigned early = reuse_calls;
        coop_send_throttle_hook(reuse_mgr[1], reuse_client, 1021);
        printf("peer reuse nested=%u calls=%u/%u/%u frees=%u errors=%u\n", reuse_nested, first, early, reuse_calls,
               reuse_frees, reuse_errors);
        bad |= first != 2 || early != 2 || reuse_calls != 3 || reuse_frees != 1 || reuse_errors != 0;
    }
    coop_net_hooks_reset();
    g_orig_coop_send_fn = NULL;
    g_coop_free_arr_fn = NULL;
    return bad;
}

static int test_peer_rotation(void)
{
    static _Alignas(16) unsigned char mgr[1024], clients[17][64];
    g_on[G_COOP_NET] = 1;
    g_coop_send_rate_hz = 60;
    g_coop_auto_buffer = 0;
    g_orig_coop_send_fn = ut_record_send;
    ut_send_count = 0;
    for (unsigned t = 0; t <= 1000; t += 4)
        for (unsigned i = 0; i < 17; ++i)
            coop_send_throttle_hook(mgr, clients[i], 5000 + t);
    g_orig_coop_send_fn = NULL;
    return ut_send_count != 17 * 61;
}

#include "coop_send_capacity_ut.inc"

int test_coop_phase3_fixes_ut(void)
{
    int bad = 0;
    coop_cfg_reset_defaults();
    coop_reset_runtime_state();
    bad |= test_peer_rotation();
    bad |= test_peer_reuse();
    bad |= test_send_capacity();
    coop_cfg_reset_defaults();
    coop_reset_runtime_state();
    g_enabled = 1;
    g_log_on = 0;
    g_on[G_COOP_NET] = 1;
    g_on[G_COOP_SYNC] = 1;

    /* 1. #2A In-flight ownership timeout recovery */
    {
        __attribute__((aligned(8))) unsigned char pol[64];
        __attribute__((aligned(8))) unsigned char ctx[96];
        __attribute__((aligned(8))) unsigned char slots[220 * 4];
        __attribute__((aligned(8))) unsigned char pool[16 * 4];
        __attribute__((aligned(8))) unsigned char ent1[128], ent2[128];
        uintptr_t pvec[4];
        uint64_t eid1 = (0x11ULL << 32) | 1ULL;
        ULONGLONG now0;

        memset(pol, 0, sizeof(pol));
        memset(ctx, 0, sizeof(ctx));
        memset(slots, 0, sizeof(slots));
        memset(pool, 0, sizeof(pool));
        memset(ent1, 0, sizeof(ent1));
        memset(ent2, 0, sizeof(ent2));
        pvec[0] = (uintptr_t)ent1;
        pvec[1] = (uintptr_t)ent2;

        *(uint64_t *)(ent1 + 24u) = eid1;
        *(uint32_t *)(ent1 + 88u) = 1u | 2u | 4u; /* TRACKED | TRANSFER_IN_FLIGHT | IS_SHARED */

        *(uint32_t *)(pool + 16u + 0u) = 0x11u;
        *(uintptr_t *)(pool + 16u + 4u) = (uintptr_t)ent1;

        *(uintptr_t *)(ctx + 72u) = (uintptr_t)pool;
        *(uintptr_t *)(ctx + 80u) = (uintptr_t)(pool + sizeof(pool));

        *(uint32_t *)(slots + 220u * 2u + 0u) = 7u; /* peer_nonce = 7 */
        *(uintptr_t *)(slots + 220u * 2u + 12u) = (uintptr_t)pvec;
        *(int32_t *)(slots + 220u * 2u + 20u) = 2;

        *(uintptr_t *)(pol + 8u) = (uintptr_t)slots;
        *(uintptr_t *)(pol + 16u) = (uintptr_t)(slots + sizeof(slots));
        *(uintptr_t *)(pol + 32u) = (uintptr_t)ctx;

        /* Reject unaligned base pointer (without +4 peer_nonce header offset) */
        coop_own_inflight_track_hook(pol, slots + 220u * 2u, ent1);
        if (g_coop_own_inflight[0].used != 0) {
            printf("[unit] #2A accepted unaligned slot base without +4 offset!\n");
            bad = 1;
        }
        /* Accept valid client_obj at slot_base + peer_idx*220 + 4 */
        coop_own_inflight_track_hook(pol, slots + 220u * 2u + 4u, ent1);
        now0 = GetTickCount64();
        if (coop_own_timeout_sweep_pol((uintptr_t)pol, 0u, now0 + 4500ULL) != 0u ||
            (*(uint32_t *)(ent1 + 88u) & 2u) == 0u || *(int32_t *)(slots + 220u * 2u + 20u) != 2) {
            printf("[unit] #2A cleared too early before 15s default timeout!\n");
            bad = 1;
        }
        if (coop_own_timeout_sweep_pol((uintptr_t)pol, 0u, now0 + 15500ULL) != 1u ||
            (*(uint32_t *)(ent1 + 88u) & 2u) != 0u || *(int32_t *)(slots + 220u * 2u + 20u) != 1 ||
            pvec[0] != (uintptr_t)ent2 || g_coop_2a_recovered != 1u) {
            printf("[unit] #2A failed 15s default timeout recovery!\n");
            bad = 1;
        }
        if (coop_own_check_late_ack(eid1, now0 + 17000ULL) != 1500u ||
            coop_own_check_late_ack(eid1, now0 + 17000ULL) != 0u) {
            printf("[unit] #2A late ACK ring check failed!\n");
            bad = 1;
        }

        /* #2A RTT adaptive floor: cfg=4000ms + smooth_rtt=600ms -> floor = 12000ms */
        {
            uint64_t eid2 = (0x12ULL << 32) | 2ULL;
            int prev_timeout = g_coop_own_timeout_ms;
            *(uint64_t *)(ent2 + 24u) = eid2;
            *(uint32_t *)(ent2 + 88u) = 1u | 2u | 4u;
            *(uint32_t *)(pool + 32u + 0u) = 0x12u;
            *(uintptr_t *)(pool + 32u + 4u) = (uintptr_t)ent2;
            g_coop_own_timeout_ms = 4000;
            sr_coop_diag_stat_rs_rate(120, 6000u, 0); /* 600.0 ms RTT */
            coop_own_inflight_track_hook(pol, slots + 220u * 2u + 4u, ent2);
            if (coop_own_timeout_sweep_pol((uintptr_t)pol, 0u, now0 + 11000ULL) != 0u) {
                printf("[unit] #2A RTT floor (12s) did not block 11s clear!\n");
                bad = 1;
            }
            if (coop_own_timeout_sweep_pol((uintptr_t)pol, 0u, now0 + 12500ULL) != 1u ||
                (*(uint32_t *)(ent2 + 88u) & 2u) != 0u) {
                printf("[unit] #2A RTT floor (12s) did not clear at 12.5s!\n");
                bad = 1;
            }
            g_coop_own_timeout_ms = prev_timeout;
        }
    }

    /* 2. #2B Shared ownership hold debounce */
    {
        __attribute__((aligned(8))) unsigned char ent[128];
        uint64_t eid = (0x22ULL << 32) | 3ULL;
        memset(ent, 0, sizeof(ent));
        *(uint64_t *)(ent + 24u) = eid;

        g_coop_own_hold_ms = 600;
        coop_own_acquire_hook(ent, &eid, 1u);
        if (coop_own_should_hold_hook(ent) != 1 || g_coop_2b_held != 1u) {
            printf("[unit] #2B did not hold inside window!\n");
            bad = 1;
        }
        coop_own_acquire_hook(ent, &eid, 0u);
        if (coop_own_should_hold_hook(ent) != 0) {
            printf("[unit] #2B failed to clear on remote switch!\n");
            bad = 1;
        }
        g_coop_own_hold_ms = 20;
        coop_own_acquire_hook(ent, &eid, 1u);
        Sleep(40);
        if (coop_own_should_hold_hook(ent) != 0) {
            printf("[unit] #2B did not expire after hold window!\n");
            bad = 1;
        }
    }

    /* 3. #3B Pass 1 / Pass 2 replication deduplication */
    {
        int rm_dummy = 0, cli_a = 0, cli_b = 0;
        g_repl_p1_rep_mgr = &rm_dummy;
        g_repl_p1_client = &cli_a;
        g_repl_p1_eids[0] = 0x1001ULL;
        g_repl_p1_eids[1] = 0x2002ULL;
        g_repl_p1_cnt = 2u;
        if (coop_repl_is_pass1_eid_hook(&rm_dummy, &cli_a, 0x2002ULL) != 1 ||
            coop_repl_is_pass1_eid_hook(&rm_dummy, &cli_a, 0x3003ULL) != 0 ||
            coop_repl_is_pass1_eid_hook(&rm_dummy, &cli_b, 0x2002ULL) != 0 || g_coop_3b_dedup != 1u) {
            printf("[unit] #3B dedup check failed!\n");
            bad = 1;
        }
        g_repl_p1_cnt = 0u;
    }

    /* 4. #4A TruckOnTrailer speed-adaptive stiffness */
    {
        __attribute__((aligned(8))) unsigned char ms[32];
        float lv[3] = { 0.0f, 0.0f, 0.0f };
        __attribute__((aligned(8))) unsigned char body0[0x240];
        __attribute__((aligned(8))) unsigned char b_entry[32];
        uintptr_t b_arr = (uintptr_t)b_entry;
        float f0, fmid, fhi, foff;

        memset(ms, 0, sizeof(ms));
        memset(body0, 0, sizeof(body0));
        memset(b_entry, 0, sizeof(b_entry));
        *(uintptr_t *)(b_entry + 8u) = (uintptr_t)body0;
        *(uintptr_t *)(ms + 16u) = (uintptr_t)lv;
        *(int32_t *)(ms + 24u) = 1;

        f0 = coop_trailer_stiff_hook(ms, &b_arr, 0.10f);
        lv[0] = 2.65f; /* midpoint between 0.3 and 5.0 -> 0.5 * (0.20 + 1.20) = 0.70 */
        fmid = coop_trailer_stiff_hook(ms, &b_arr, 0.10f);
        *(int32_t *)(ms + 24u) = 0; /* fallback to body0 velocity */
        *(float *)(body0 + 0x230u) = 6.0f;
        fhi = coop_trailer_stiff_hook(ms, &b_arr, 0.10f);
        g_coop_trailer_stiff_fix = 0;
        foff = coop_trailer_stiff_hook(ms, &b_arr, 0.10f);

        if (fabsf(f0 - 0.20f) > 1e-4f || fabsf(fmid - 0.70f) > 1e-3f || fabsf(fhi - 1.20f) > 1e-4f ||
            fabsf(foff - 0.10f) > 1e-4f) {
            printf("[unit] #4A adaptive stiffness failed (f0=%.3f fmid=%.3f fhi=%.3f foff=%.3f)\n", f0, fmid, fhi,
                   foff);
            bad = 1;
        }
        g_coop_trailer_stiff_fix = 1;
        if (fabsf(coop_trailer_stiff_hook(NULL, NULL, 0.10f) - 0.20f) > 1e-4f) {
            printf("[unit] #4A NULL pointer fallback failed!\n");
            bad = 1;
        }
        g_coop_trailer_stiff_min = 0.90f;
        g_coop_trailer_stiff_max = 0.50f;
        if (fabsf(coop_trailer_stiff_hook(ms, &b_arr, 0.10f) - 0.90f) > 1e-4f) {
            printf("[unit] #4A fmax < fmin clamp failed!\n");
            bad = 1;
        }
    }

    /* 5. dp_wrap_truck_capture linVels (+16 arr, +24 cnt) */
    {
        __attribute__((aligned(8))) unsigned char mstate[32];
        float v0[3] = { 1.0f, 0.0f, 0.0f };
        float v1[3] = { 4.0f, 0.0f, 0.0f };
        int model_dummy = 0;

        memset(g_dp_tx, 0, sizeof(g_dp_tx));
        memset(mstate, 0, sizeof(mstate));
        g_on[G_COOP_DIAG] = 1;
        *(float *)(mstate + 0u) = 1.0f;
        *(float *)(mstate + 8u) = 1.0f;
        *(uintptr_t *)(mstate + 16u) = (uintptr_t)v0;
        *(int32_t *)(mstate + 24u) = 1;
        (void)dp_wrap_truck_capture(&model_dummy, mstate, NULL);
        *(uintptr_t *)(mstate + 16u) = (uintptr_t)v1;
        (void)dp_wrap_truck_capture(&model_dummy, mstate, NULL);
        if (!g_dp_tx[0].valid || fabsf(g_dp_tx[0].vx - 4.0f) > 1e-4f) {
            printf("[unit] dp_wrap_truck_capture linVels (+16/+24) check failed!\n");
            bad = 1;
        }
    }

    /* 6. #1D Redstone MQ1 flag bitmask & gate (rate gate + zero-progress breaker) */
    {
        static const uint8_t states[6] = { 0x04u, 0x06u, 0x22u, 0x26u, 0x03u, 0x00u };
        static const int want_send[6] = { 1, 1, 0, 0, 0, 0 };
        unsigned int si;
        for (si = 0u; si < 6u; si++) {
            int got = ((states[si] & 0x64u) == 0x04u) ? 1 : 0;
            if (got != want_send[si]) {
                printf("[unit] #1D-b bitmask failed for 0x%02X\n", states[si]);
                bad = 1;
            }
        }

        {
            __attribute__((aligned(16))) unsigned char fake_ch[0x1380];
            __attribute__((aligned(16))) unsigned char fake_clk[0x40];
            __attribute__((aligned(16))) unsigned char node1[32], node2[32];
            uintptr_t clk_slot = (uintptr_t)fake_clk;
            unsigned char *mq1 = fake_ch + 0x1280u;
            const uintptr_t *saved_clk_slot = g_rs_clock_slot;
            PFN_RsClockNow saved_clk_fn = g_rs_clock_fn;

            memset(fake_ch, 0, sizeof(fake_ch));
            memset(fake_clk, 0, sizeof(fake_clk));
            memset(node1, 0, sizeof(node1));
            memset(node2, 0, sizeof(node2));

            node1[4] = 0x04u;
            *(uintptr_t *)(node1 + 0x10u) = (uintptr_t)node2;
            node2[4] = 0x04u;
            *(uintptr_t *)(node2 + 0x10u) = 0u;

            *(uint32_t *)(mq1 + 0x1Cu) = 8000u; /* est_bw != 0 */
            *(uint8_t *)(mq1 + 0xA4u) = 0u;
            *(uint32_t *)(mq1 + 0x20u) = 1500u; /* next_ms = 1500 */
            *(int32_t *)(mq1 + 0x40u) = 2;      /* tail_seq */
            *(int32_t *)(mq1 + 0x44u) = 0;      /* head_seq */
            *(uintptr_t *)(mq1 + 0x58u) = (uintptr_t)node1;

            fake_clk[0x2Au] = 1u;
            *(uint32_t *)(fake_clk + 8u) = 1200u;
            *(uint32_t *)(fake_clk + 0x10u) = 100u; /* now_ms = 1100 < 1500 */

            g_rs_clock_slot = &clk_slot;
            g_rs_clock_fn = NULL;

            if (coop_rs_mq1_gate_hook(fake_ch, 0) != 0 || g_coop_1d_rate_skips != 1u) {
                printf("[unit] #1D rate gate did not block now_ms < next_ms!\n");
                bad = 1;
            }
            *(uint32_t *)(fake_clk + 8u) = 1700u; /* now_ms = 1600 >= 1500 */
            if (coop_rs_mq1_gate_hook(fake_ch, 0) != 1) {
                printf("[unit] #1D rate gate blocked valid now_ms >= next_ms!\n");
                bad = 1;
            }
            /* Multi-fragment progress: node1 retired (0x22), node2 now first_sendable -> must allow */
            node1[4] = 0x22u;
            if (coop_rs_mq1_gate_hook(fake_ch, 1) != 1) {
                printf("[unit] #1D breaker blocked progressing multi-fragment send!\n");
                bad = 1;
            }
            /* Same fingerprint again on pkts_sent > 0 -> zero-progress breaker must trip */
            if (coop_rs_mq1_gate_hook(fake_ch, 2) != 0 || g_coop_1d_noprogress_skips != 1u) {
                printf("[unit] #1D zero-progress breaker did not trip!\n");
                bad = 1;
            }
            /* Empty sendable set (0x22 / 0x03 -> sendable_cnt == 0) must NOT trip false-positive spin guard */
            node1[4] = 0x22u;
            node2[4] = 0x03u;
            if (coop_rs_mq1_gate_hook(fake_ch, 0) != 1 || coop_rs_mq1_gate_hook(fake_ch, 1) != 1 ||
                g_coop_1d_noprogress_skips != 1u) {
                printf("[unit] #1D tripped false positive on empty sendable queue!\n");
                bad = 1;
            }

            g_rs_clock_slot = saved_clk_slot;
            g_rs_clock_fn = saved_clk_fn;
        }
    }

    /* 7. Adaptive playback buffer (CoopAutoBuffer) */
    {
        __attribute__((aligned(8))) unsigned char ts_mgr[32];
        __attribute__((aligned(8))) unsigned char ts_entry[24];
        uint32_t u_lan, u_med, u_weak, u_cap, u_off;
        uint64_t peer_h = (7ULL << 32) | 0ULL;
        int step_i;

        coop_cfg_reset_defaults();
        sr_coop_diag_init(NULL, NULL);
        g_on[G_COOP_NET] = 1;
        g_on[G_COOP_SYNC] = 1;
        g_coop_auto_buffer = 1;
        g_coop_auto_buffer_max_ms = 220;
        g_coop_interp_delay_ms = 50;
        g_coop_upstream_delay_ms = 0;
        coop_reset_runtime_state();
        coop_auto_buffer_sync_cfg();

        u_lan = coop_auto_buffer_compute_target_up(5.0, 20u);
        u_med = coop_auto_buffer_compute_target_up(25.0, 180u);
        u_weak = coop_auto_buffer_compute_target_up(70.0, 650u);
        u_cap = coop_auto_buffer_compute_target_up(120.0, 800u);
        if (u_lan != 0u || u_med != 40u || u_weak != 139u || u_cap != 170u) {
            printf("[unit] CoopAutoBuffer target mismatch (lan=%u med=%u weak=%u cap=%u)\n", u_lan, u_med, u_weak,
                   u_cap);
            bad = 1;
        }

        g_coop_auto_buffer = 0;
        g_coop_upstream_delay_ms = 20;
        coop_auto_buffer_sync_cfg();
        u_off = coop_auto_buffer_compute_target_up(120.0, 800u);
        if (u_off != 20u) {
            printf("[unit] CoopAutoBuffer=0 did not fall back to static up_ms (got %u)\n", u_off);
            bad = 1;
        }

        /* Monotonic slew via coop_timesync_recv_hook + coop_auto_buffer_step(100) */
        g_coop_auto_buffer = 1;
        g_coop_upstream_delay_ms = 0;
        coop_reset_runtime_state();
        coop_auto_buffer_sync_cfg();
        memset(ts_mgr, 0, sizeof(ts_mgr));
        memset(ts_entry, 0, sizeof(ts_entry));
        *(uint32_t *)(ts_entry + 0u) = 7u; /* gen = 7 */
        *(uintptr_t *)(ts_mgr + 0u) = (uintptr_t)ts_entry;
        *(uintptr_t *)(ts_mgr + 8u) = (uintptr_t)(ts_entry + 20u);
        *(uint32_t *)(ts_mgr + 24u) = 1000u;
        coop_timesync_recv_hook(ts_mgr, peer_h, 1000u);
        *(uint32_t *)(ts_mgr + 24u) = 1100u;
        coop_timesync_recv_hook(ts_mgr, peer_h, 1200u); /* abs_dev=100 -> jitter_env=25.0 -> target_up=40 */
        coop_auto_buffer_step(100u);
        if (g_coop_eff_upstream_delay_ms != 8u) {
            printf("[unit] CoopAutoBuffer 100ms slew step expected 8ms (got %u)\n", g_coop_eff_upstream_delay_ms);
            bad = 1;
        }
        for (step_i = 0; step_i < 6; step_i++) {
            uint32_t prev = g_coop_eff_upstream_delay_ms;
            coop_auto_buffer_step(100u);
            if (g_coop_eff_upstream_delay_ms < prev || g_coop_eff_upstream_delay_ms > 40u) {
                printf("[unit] CoopAutoBuffer slew non-monotonic or overshot (%u -> %u)\n", prev,
                       g_coop_eff_upstream_delay_ms);
                bad = 1;
            }
        }
        sr_coop_diag_set_mod_bit(COOP_MOD_BIT_COOPNETFIX | COOP_MOD_BIT_COOPSYNCFIX, 1);
        if (g_coop_eff_upstream_delay_ms != 40u || coop_get_eff_total_buffer_ms() != 90u) {
            printf("[unit] CoopAutoBuffer did not converge to up=40 total=90 (up=%u tot=%u)\n",
                   g_coop_eff_upstream_delay_ms, coop_get_eff_total_buffer_ms());
            bad = 1;
        }
    }

    /* 8. #4B dp_wrap_remote_wheel_wake probe-order filter + buf_ms in S_TICK_1S */
    {
        CoopDiagSink sink = { p3_diag_log_fn, NULL, NULL, NULL };
        CoopDiagRuntimeCfg dcfg = { 1, 2, 0xFFu, 1000u, 1 };
        __attribute__((aligned(8))) unsigned char truck_state[200];
        float omega_arr[12];
        UT_WheelWakeFn wrap_fn;
        ULONGLONG t0 = GetTickCount64();

        coop_cfg_reset_defaults();
        coop_reset_runtime_state();
        g_on[G_COOP_DIAG] = 1;
        g_on[G_COOP_NET] = 1;
        g_on[G_COOP_SYNC] = 1;
        g_p3_diag_len = 0u;
        g_p3_diag_buf[0] = 0;

        memset(truck_state, 0, sizeof(truck_state));
        memset(omega_arr, 0, sizeof(omega_arr));
        omega_arr[0] = 0.001f;
        *(uintptr_t *)(truck_state + 168u) = (uintptr_t)omega_arr;

        sr_coop_diag_init(&sink, &dcfg);
        sr_coop_diag_set_mod_bit(COOP_MOD_BIT_COOPNETFIX, 1);
        wrap_fn = (UT_WheelWakeFn)dp_wrap_ptr(DP_REMOTE_WHEEL_WAKE);
        if (!wrap_fn) {
            printf("[unit] DP_REMOTE_WHEEL_WAKE wrapper pointer missing!\n");
            bad = 1;
        } else {
            dp_assign_orig(DP_REMOTE_WHEEL_WAKE, (unsigned char *)(void *)&ut_fake_wheel_wake_skipped);
            (void)wrap_fn(NULL, truck_state, 0);
            sr_coop_diag_stat_mesh_peer_cnt(1u);
            sr_coop_diag_stat_sync_playback(0, 0u);
            sr_coop_diag_tick(t0 + 2000ULL);
            if (!strstr(g_p3_diag_buf, "widle=0") || !strstr(g_p3_diag_buf, "buf_ms=")) {
                printf("[unit] #4B skipped wheel wake still counted widle!=0 or missing buf_ms:\n%s\n", g_p3_diag_buf);
                bad = 1;
            }

            g_p3_diag_len = 0u;
            g_p3_diag_buf[0] = 0;
            dp_assign_orig(DP_REMOTE_WHEEL_WAKE, (unsigned char *)(void *)&ut_fake_wheel_wake_active);
            (void)wrap_fn(NULL, truck_state, 0);
            sr_coop_diag_set_mod_bit(COOP_MOD_BIT_COOPNETFIX, 0);
            sr_coop_diag_stat_mesh_peer_cnt(1u);
            sr_coop_diag_tick(t0 + 4000ULL);
            if (strstr(g_p3_diag_buf, "buf_ms=") || strstr(g_p3_diag_buf, "tx_hz=")) bad = 1;
            if (!strstr(g_p3_diag_buf, "widle=1")) {
                printf("[unit] #4B active wheel wake not counted as widle=1:\n%s\n", g_p3_diag_buf);
                bad = 1;
            }
        }
        sr_coop_diag_shutdown();
        dp_reset_originals();
    }

    /* 9. dp_wrap_apply_model sky-drift / 240Hz-vs-network radar + enriched teleport */
    {
        CoopDiagSink sink = { p3_diag_log_fn, NULL, NULL, NULL };
        CoopDiagRuntimeCfg dcfg = { 1, 2, 0xFFu, 1000u, 1 };
        __attribute__((aligned(16))) unsigned char model[64];
        __attribute__((aligned(16))) unsigned char phys_model[640];
        __attribute__((aligned(16))) unsigned char bodies[64];
        __attribute__((aligned(16))) unsigned char body0[0x260];
        __attribute__((aligned(16))) unsigned char body1[0x260];
        __attribute__((aligned(16))) float frames[16];
        __attribute__((aligned(16))) unsigned char a3_buf[40];
        uintptr_t a4_ptr = (uintptr_t)frames;
        __attribute__((aligned(4))) uint8_t a10_buf[4] = { 0 };
        uint8_t *p_a10 = &a10_buf[1];
        UT_ApplyModelFn apply_wrap;

        coop_cfg_reset_defaults();
        coop_reset_runtime_state();
        g_on[G_COOP_DIAG] = 1;
        g_p3_diag_len = 0u;
        g_p3_diag_buf[0] = 0;

        memset(model, 0, sizeof(model));
        memset(phys_model, 0, sizeof(phys_model));
        memset(bodies, 0, sizeof(bodies));
        memset(body0, 0, sizeof(body0));
        memset(body1, 0, sizeof(body1));
        memset(frames, 0, sizeof(frames));
        memset(a3_buf, 0, sizeof(a3_buf));

        frames[12] = 0.0f;
        frames[13] = 1.0f;
        frames[14] = 0.0f;
        *(uintptr_t *)(a3_buf + 0u) = (uintptr_t)frames;
        *(int32_t *)(a3_buf + 8u) = 1;

        *(uintptr_t *)(bodies + 8u) = (uintptr_t)body0;
        *(uintptr_t *)(bodies + 32u + 8u) = (uintptr_t)body1;
        *(uintptr_t *)(phys_model + 608u) = (uintptr_t)bodies;
        *(uintptr_t *)(phys_model + 616u) = (uintptr_t)(bodies + sizeof(bodies));
        *(uintptr_t *)(model + 24u) = (uintptr_t)phys_model;

        *(float *)(body0 + 0x1A0u) = 0.0f;
        *(float *)(body0 + 0x1A4u) = 15.0f;
        *(float *)(body0 + 0x1A8u) = 0.0f;
        *(float *)(body0 + 0x230u) = 0.0f;
        *(float *)(body0 + 0x234u) = 32.0f;
        *(float *)(body0 + 0x238u) = 0.0f;

        *(float *)(body1 + 0x1A0u) = 0.0f;
        *(float *)(body1 + 0x1A4u) = 30.0f;
        *(float *)(body1 + 0x1A8u) = 0.0f;
        *(float *)(body1 + 0x230u) = 0.0f;
        *(float *)(body1 + 0x234u) = 5.0f;
        *(float *)(body1 + 0x238u) = 0.0f;

        sr_coop_diag_init(&sink, &dcfg);
        apply_wrap = (UT_ApplyModelFn)dp_wrap_ptr(DP_APPLY_MODEL);
        if (!apply_wrap) {
            printf("[unit] DP_APPLY_MODEL wrapper pointer missing!\n");
            bad = 1;
        } else {
            g_ut_apply_body0 = body0;
            dp_assign_orig(DP_APPLY_MODEL, (unsigned char *)(void *)&ut_fake_apply_model_keep);
            *p_a10 = 0u;
            (void)apply_wrap(model, 0.05f, a3_buf, &a4_ptr, NULL, 0, 0u, 0, 0, p_a10, 0);
            if (!strstr(g_p3_diag_buf, "[E_SYNC_SKY_DRIFT]") || !strstr(g_p3_diag_buf, "allow=0") ||
                !strstr(g_p3_diag_buf, "ext_ms=50") || !strstr(g_p3_diag_buf, "net_y10=10") ||
                !strstr(g_p3_diag_buf, "body_y10=150") || !strstr(g_p3_diag_buf, "dy10=140") ||
                !strstr(g_p3_diag_buf, "pre_v10=320") || !strstr(g_p3_diag_buf, "sub_k=1") ||
                !strstr(g_p3_diag_buf, "sub_d10=150")) {
                printf("[unit] sky-drift radar missing expected telemetry fields:\n%s\n", g_p3_diag_buf);
                bad = 1;
            }

            /* 1000ms per-model rate limit must suppress immediate second E_SYNC_SKY_DRIFT for same model */
            g_p3_diag_len = 0u;
            g_p3_diag_buf[0] = 0;
            (void)apply_wrap(model, 0.05f, a3_buf, &a4_ptr, NULL, 0, 0u, 0, 0, p_a10, 0);
            if (g_p3_diag_len != 0u) {
                printf("[unit] sky-drift 1000ms rate limit did not suppress duplicate:\n%s\n", g_p3_diag_buf);
                bad = 1;
            }

            /* Teleport case with residual velocity check (guaranteed unaligned byte ptr) */
            g_p3_diag_len = 0u;
            g_p3_diag_buf[0] = 0;
            dp_assign_orig(DP_APPLY_MODEL, (unsigned char *)(void *)&ut_fake_apply_model_tp);
            *p_a10 = 0u;
            (void)apply_wrap(model, -1.0f, a3_buf, &a4_ptr, NULL, 1, 0u, 0, 0, p_a10, 0);
            if (!strstr(g_p3_diag_buf, "[E_SYNC_TELEPORT]") || !strstr(g_p3_diag_buf, "allow=1") ||
                !strstr(g_p3_diag_buf, "dy10=140") || !strstr(g_p3_diag_buf, "post_berr100=0") ||
                !strstr(g_p3_diag_buf, "post_v10=320")) {
                printf("[unit] enriched E_SYNC_TELEPORT missing residual velocity or post_berr100:\n%s\n",
                       g_p3_diag_buf);
                bad = 1;
            }

            /* Cross-map / garage placeholder (>250m horiz, low speed, unmoved) must NOT trigger E_SYNC_SKY_DRIFT */
            if (coop_diag_is_sky_drift_candidate(74.5f, 968.0f, 968.0f, 965.0f, 5.4f, 5.3f, 0.6f) != 0) {
                printf("[unit] sky-drift candidate filter failed on stationary cross-map placeholder\n");
                bad = 1;
            }
            /* Real far-field high-vy fling MUST still trigger */
            if (coop_diag_is_sky_drift_candidate(25.0f, 310.0f, 310.0f, 300.0f, 5.0f, 25.0f, 12.0f) != 1) {
                printf("[unit] sky-drift candidate filter suppressed real far-field fling\n");
                bad = 1;
            }
            {
                __attribute__((aligned(16))) unsigned char model_ph[64];
                coop_diag_hooks_reset();
                dp_assign_orig(DP_APPLY_MODEL, (unsigned char *)(void *)&ut_fake_apply_model_keep);
                memset(model_ph, 0, sizeof(model_ph));
                *(uintptr_t *)(model_ph + 24u) = (uintptr_t)phys_model;
                frames[12] = 965.0f;
                frames[13] = 0.5f;
                frames[14] = 0.0f;
                *(float *)(body0 + 0x1A0u) = 0.0f;
                *(float *)(body0 + 0x1A4u) = 75.0f;
                *(float *)(body0 + 0x230u) = 5.0f;
                *(float *)(body0 + 0x234u) = 0.5f;
                *(float *)(body1 + 0x1A4u) = 75.0f;
                *(float *)(body1 + 0x234u) = 0.0f;
                g_p3_diag_len = 0u;
                g_p3_diag_buf[0] = 0;
                *p_a10 = 0u;
                (void)apply_wrap(model_ph, 0.0f, a3_buf, &a4_ptr, NULL, 0, 0u, 0, 0, p_a10, 0);
                if (strstr(g_p3_diag_buf, "[E_SYNC_SKY_DRIFT]")) {
                    printf("[unit] apply_wrap false-triggered E_SYNC_SKY_DRIFT on placeholder:\n%s\n", g_p3_diag_buf);
                    bad = 1;
                }
                frames[12] = 0.0f;
                frames[13] = 1.0f;
                *(float *)(body0 + 0x1A4u) = 15.0f;
                *(float *)(body0 + 0x230u) = 0.0f;
                *(float *)(body0 + 0x234u) = 32.0f;
                *(float *)(body1 + 0x1A4u) = 30.0f;
                *(float *)(body1 + 0x234u) = 5.0f;
            }

            /* Normal driving (pre_dy=0.1m, sub_d=1.3m, pre_v=26m/s) must NOT trigger E_SYNC_SKY_DRIFT */
            {
                __attribute__((aligned(16))) unsigned char model2[64];
                coop_diag_hooks_reset();
                dp_assign_orig(DP_APPLY_MODEL, (unsigned char *)(void *)&ut_fake_apply_model_keep);
                memset(model2, 0, sizeof(model2));
                *(uintptr_t *)(model2 + 24u) = (uintptr_t)phys_model;
                *(float *)(body0 + 0x1A4u) = 1.1f;
                *(float *)(body0 + 0x234u) = 26.0f;
                *(float *)(body1 + 0x1A4u) = 2.4f;
                *(float *)(body1 + 0x234u) = 5.0f;
                g_p3_diag_len = 0u;
                g_p3_diag_buf[0] = 0;
                *p_a10 = 0u;
                (void)apply_wrap(model2, 0.05f, a3_buf, &a4_ptr, NULL, 0, 0u, 0, 0, p_a10, 0);
                if (g_p3_diag_len != 0u) {
                    printf("[unit] normal driving false-triggered E_SYNC_SKY_DRIFT:\n%s\n", g_p3_diag_buf);
                    bad = 1;
                }
            }

            /* Multi-model flood suppression: 24 models with real sky-drift must emit at most once within 200ms */
            {
                __attribute__((aligned(16))) unsigned char flood_models[24][64];
                unsigned int m;
                int sky_hits = 0;
                const char *scan;
                ULONGLONG t0, t1;

                coop_diag_hooks_reset();
                dp_assign_orig(DP_APPLY_MODEL, (unsigned char *)(void *)&ut_fake_apply_model_keep);
                *(float *)(body0 + 0x1A4u) = 15.0f;
                *(float *)(body0 + 0x234u) = 32.0f;
                *(float *)(body1 + 0x1A4u) = 30.0f;
                *(float *)(body1 + 0x234u) = 5.0f;
                g_p3_diag_len = 0u;
                g_p3_diag_buf[0] = 0;
                *p_a10 = 0u;

                t0 = GetTickCount64();
                for (m = 0u; m < 24u; m++) {
                    memset(flood_models[m], 0, sizeof(flood_models[m]));
                    *(uintptr_t *)(flood_models[m] + 24u) = (uintptr_t)phys_model;
                    (void)apply_wrap(flood_models[m], 0.05f, a3_buf, &a4_ptr, NULL, 0, 0u, 0, 0, p_a10, 0);
                }
                t1 = GetTickCount64();

                scan = g_p3_diag_buf;
                while ((scan = strstr(scan, "[E_SYNC_SKY_DRIFT]")) != NULL) {
                    sky_hits++;
                    scan += 18;
                }
                if (sky_hits < 1 || ((t1 - t0) < 200ULL && sky_hits > 1)) {
                    printf("[unit] sky-drift multi-model flood check failed (hits=%d, dt=%llu):\n%s\n", sky_hits,
                           (unsigned long long)(t1 - t0), g_p3_diag_buf);
                    bad = 1;
                }
            }
        }
        g_ut_apply_body0 = NULL;
        sr_coop_diag_shutdown();
        dp_reset_originals();
    }

    /* 10. #2A Hitch immunity (coop_own_note_hitch_at extends active deadline without breaking sweeps) */
    {
        __attribute__((aligned(8))) unsigned char pol[64];
        __attribute__((aligned(8))) unsigned char ctx[96];
        __attribute__((aligned(8))) unsigned char slots[220 * 4];
        __attribute__((aligned(8))) unsigned char pool[16 * 4];
        __attribute__((aligned(8))) unsigned char ent1[128], ent2[128];
        uintptr_t pvec[4];
        uint64_t eid1 = (0x13ULL << 32) | 1ULL;
        ULONGLONG now0;

        coop_cfg_reset_defaults();
        coop_reset_runtime_state();
        sr_coop_diag_init(NULL, NULL);
        g_on[G_COOP_NET] = 1;

        memset(pol, 0, sizeof(pol));
        memset(ctx, 0, sizeof(ctx));
        memset(slots, 0, sizeof(slots));
        memset(pool, 0, sizeof(pool));
        memset(ent1, 0, sizeof(ent1));
        memset(ent2, 0, sizeof(ent2));
        pvec[0] = (uintptr_t)ent1;
        pvec[1] = (uintptr_t)ent2;
        *(uint64_t *)(ent1 + 24u) = eid1;
        *(uint32_t *)(ent1 + 88u) = 1u | 2u | 4u;
        *(uint32_t *)(pool + 16u + 0u) = 0x13u;
        *(uintptr_t *)(pool + 16u + 4u) = (uintptr_t)ent1;
        *(uintptr_t *)(ctx + 72u) = (uintptr_t)pool;
        *(uintptr_t *)(ctx + 80u) = (uintptr_t)(pool + sizeof(pool));
        *(uint32_t *)(slots + 220u * 2u + 0u) = 7u;
        *(uintptr_t *)(slots + 220u * 2u + 12u) = (uintptr_t)pvec;
        *(int32_t *)(slots + 220u * 2u + 20u) = 2;
        *(uintptr_t *)(pol + 8u) = (uintptr_t)slots;
        *(uintptr_t *)(pol + 16u) = (uintptr_t)(slots + sizeof(slots));
        *(uintptr_t *)(pol + 32u) = (uintptr_t)ctx;

        coop_own_inflight_track_hook(pol, slots + 220u * 2u + 4u, ent1);
        now0 = GetTickCount64();
        /* Player sampling can pause independently of network progress. */
        for (unsigned i = 0; i < COOP_OWN_INFLIGHT_CAP; i++) {
            if (!g_coop_own_inflight[i].used) continue;
            ULONGLONG saved = g_coop_own_inflight[i].start_ms;
            g_coop_own_inflight[i].start_ms = saved - 1000ULL;
            sr_coop_diag_note_hitch(0u, 3000u, 4u);
            if (g_coop_own_inflight[i].start_ms != saved - 1000ULL) bad = 1;
            g_coop_own_inflight[i].start_ms = saved;
        }
        /* 25s hitch + duplicate 400ms later (deduped) must protect slot at now0 + 25.5s, expire at +40.5s */
        coop_own_note_hitch_at(25000u, now0 + 25000ULL);
        coop_own_note_hitch_at(25000u, now0 + 25400ULL);
        if (coop_own_timeout_sweep_pol((uintptr_t)pol, 0u, now0 + 25500ULL) != 0u ||
            (*(uint32_t *)(ent1 + 88u) & 2u) == 0u) {
            printf("[unit] #2A hitch immunity cleared transfer during freeze!\n");
            bad = 1;
        }
        if (coop_own_timeout_sweep_pol((uintptr_t)pol, 0u, now0 + 40500ULL) != 1u ||
            (*(uint32_t *)(ent1 + 88u) & 2u) != 0u) {
            printf("[unit] #2A hitch immunity did not clear after post-hitch timeout!\n");
            bad = 1;
        }
        sr_coop_diag_shutdown();
    }

    /* 11. Weak-network adaptive send-rate downshift */
    {
        uint32_t hz_lan, hz_med, hz_high, hz_drop, hz_ovf, hz_off, hz_raw;
        coop_cfg_reset_defaults();
        coop_reset_runtime_state();
        g_on[G_COOP_NET] = 1;
        g_coop_auto_buffer = 1;
        hz_lan = coop_compute_eff_send_hz(60u, 80u, 0u);
        hz_med = coop_compute_eff_send_hz(60u, 300u, 0u);
        hz_high = coop_compute_eff_send_hz(60u, 450u, 0u);
        hz_drop = coop_compute_eff_send_hz(60u, 80u, 1u);
        hz_ovf = coop_compute_eff_send_hz(60u, 80u, 2u);
        hz_raw = coop_compute_eff_send_hz(0u, 500u, 2u);
        g_coop_auto_buffer = 0;
        hz_off = coop_compute_eff_send_hz(60u, 500u, 2u);
        if (hz_lan != 60u || hz_med != 40u || hz_high != 20u || hz_drop != 30u || hz_ovf != 20u || hz_raw != 0u ||
            hz_off != 60u) {
            printf("[unit] adaptive send-rate mismatch (lan=%u med=%u high=%u drop=%u ovf=%u raw=%u off=%u)\n", hz_lan,
                   hz_med, hz_high, hz_drop, hz_ovf, hz_raw, hz_off);
            bad = 1;
        }
    }

    /* 12. E_SYNC_UNPACK_FAIL bitstream cursor/cap diagnostics */
    {
        CoopDiagSink sink = { p3_diag_log_fn, NULL, NULL, NULL };
        CoopDiagRuntimeCfg dcfg = { 1, 2, 0xFFu, 1000u, 1 };
        __attribute__((aligned(8))) unsigned char stream[64];
        __attribute__((aligned(8))) unsigned char ustate[64];
        UT_TruckUnpackFn unpack_wrap;

        coop_cfg_reset_defaults();
        coop_reset_runtime_state();
        coop_diag_hooks_reset();
        g_on[G_COOP_DIAG] = 1;
        g_p3_diag_len = 0u;
        g_p3_diag_buf[0] = 0;

        memset(stream, 0, sizeof(stream));
        memset(ustate, 0, sizeof(ustate));
        *(int32_t *)(stream + 32u) = 0;
        *(int32_t *)(stream + 36u) = 16;
        *(int32_t *)(stream + 40u) = 256;

        sr_coop_diag_init(&sink, &dcfg);
        unpack_wrap = (UT_TruckUnpackFn)dp_wrap_ptr(DP_TRUCK_UNPACK);
        if (!unpack_wrap) {
            printf("[unit] DP_TRUCK_UNPACK wrapper pointer missing!\n");
            bad = 1;
        } else {
            g_ut_unpack_post_cur = 256u;
            g_ut_unpack_post_err = 1u;
            dp_assign_orig(DP_TRUCK_UNPACK, (unsigned char *)(void *)&ut_fake_truck_unpack_fail);
            (void)unpack_wrap(stream, NULL, ustate);
            if (!strstr(g_p3_diag_buf, "[E_SYNC_UNPACK_FAIL]") || !strstr(g_p3_diag_buf, "pre=16") ||
                !strstr(g_p3_diag_buf, "post=256") || !strstr(g_p3_diag_buf, "end=256") ||
                !strstr(g_p3_diag_buf, "rem=0") || !strstr(g_p3_diag_buf, "err=1") ||
                !strstr(g_p3_diag_buf, "reason=eof")) {
                printf("[unit] E_SYNC_UNPACK_FAIL eof diagnostics mismatch:\n%s\n", g_p3_diag_buf);
                bad = 1;
            }

            coop_diag_hooks_reset();
            g_p3_diag_len = 0u;
            g_p3_diag_buf[0] = 0;
            *(int32_t *)(stream + 36u) = 16;
            g_ut_unpack_post_cur = 64u;
            g_ut_unpack_post_err = 0u;
            (void)unpack_wrap(stream, NULL, ustate);
            if (!strstr(g_p3_diag_buf, "post=64") || !strstr(g_p3_diag_buf, "rem=192") ||
                !strstr(g_p3_diag_buf, "reason=parse")) {
                printf("[unit] E_SYNC_UNPACK_FAIL parse diagnostics mismatch:\n%s\n", g_p3_diag_buf);
                bad = 1;
            }
        }
        sr_coop_diag_shutdown();
        dp_reset_originals();
        coop_diag_hooks_reset();
    }

    /* 12. Asymmetric AutoBuffer: packet-loss/extrap boost + 8s hold window + slow decay + LAN 0ms */
    {
        ULONGLONG t0 = 10000ULL;
        uint32_t boost_ms = 0u, hold_rem = 0u, peak_up = 0u, step_k;

        coop_cfg_reset_defaults();
        if (g_coop_auto_buffer_max_ms != 260) {
            printf("[unit] default CoopAutoBufferMaxMs expected 260 (got %d)\n", g_coop_auto_buffer_max_ms);
            bad = 1;
        }
        sr_coop_diag_init(NULL, NULL);
        coop_reset_runtime_state();
        g_on[G_COOP_NET] = 1;
        g_on[G_COOP_SYNC] = 1;
        g_coop_auto_buffer = 1;
        g_coop_interp_delay_ms = 50;
        g_coop_upstream_delay_ms = 0;
        coop_auto_buffer_sync_cfg();

        /* LAN baseline: 0 boost, 0 target */
        if (coop_auto_buffer_compute_target_up_ex(3.0, 15u, 0u) != 0u) {
            printf("[unit] LAN target_up_ex expected 0\n");
            bad = 1;
        }

        /* Trigger loss (ev=7: +25ms), recv spike (ev=12: +15ms), extrap (80ms: +20ms) -> boost=60ms */
        coop_net_note_rs_pressure_at(7u, t0);
        coop_net_note_rs_pressure_at(12u, t0 + 200ULL);
        coop_net_note_extrap_at(80u, t0 + 400ULL);
        coop_net_get_buf_diag(t0 + 400ULL, &boost_ms, &hold_rem);
        if (boost_ms != 60u || hold_rem == 0u) {
            printf("[unit] expected boost=60 hold>0 (got boost=%u hold=%u)\n", boost_ms, hold_rem);
            bad = 1;
        }

        /* Fast rise to target during hold window */
        for (step_k = 0u; step_k < 10u; step_k++) {
            coop_auto_buffer_step_at(100u, t0 + 500ULL + (ULONGLONG)step_k * 100ULL);
        }
        peak_up = g_coop_eff_upstream_delay_ms;
        if (peak_up < 40u) {
            printf("[unit] expected fast rise >=40ms under loss+extrap boost (got %u)\n", peak_up);
            bad = 1;
        }

        /* Within 8s hold window (t0 + 5000ms), buffer MUST NOT drop below peak_up */
        for (step_k = 0u; step_k < 10u; step_k++) {
            coop_auto_buffer_step_at(100u, t0 + 4000ULL + (ULONGLONG)step_k * 100ULL);
        }
        if (g_coop_eff_upstream_delay_ms < peak_up) {
            printf("[unit] buffer dropped during 8s hold window (%u -> %u)\n", peak_up, g_coop_eff_upstream_delay_ms);
            bad = 1;
        }

        /* After 8s hold window expires (t0 + 9000ms..), buffer decays slowly (~8 ms/s, not 80 ms/s) */
        for (step_k = 0u; step_k < 10u; step_k++) {
            coop_auto_buffer_step_at(100u, t0 + 9000ULL + (ULONGLONG)step_k * 100ULL);
        }
        if (g_coop_eff_upstream_delay_ms >= peak_up || (peak_up - g_coop_eff_upstream_delay_ms) > 12u) {
            printf("[unit] expected slow decay <=12ms over 1s (peak=%u now=%u)\n", peak_up,
                   g_coop_eff_upstream_delay_ms);
            bad = 1;
        }

        sr_coop_diag_shutdown();
    }

    coop_cfg_reset_defaults();
    coop_reset_runtime_state();
    printf("[unit] test_coop_phase3_fixes_ut -> %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
