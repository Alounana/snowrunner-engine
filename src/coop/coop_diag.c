/*
 * coop_diag.c — Extensible Read-Only Multiplayer Event Bus, Blackbox & Anomaly Watchdog
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "coop_diag.h"
#include <math.h>
#include "../sr_core/sr_common.h"
#include <string.h>

/* IDs span the MESH..SYS domains. Each event retains its own session budget. */
typedef struct {
    ULONGLONG until_ms;
    uint16_t exports;
} CoopExportBudget;
#define COOP_RULE_COOLDOWN_MS 10000ULL
#define COOP_RULE_MAX_EXPORTS 12u
#define COOP_POST_WINDOW_MS 3000ULL
#define COOP_PRE_WINDOW_US 15000000ULL
#define COOP_JSONL_MAX_EVENTS 1024u
#define JSONL_ROW_BYTES 512u
#define JSONL_RESERVE ((COOP_JSONL_MAX_EVENTS + 1u) * JSONL_ROW_BYTES)
#define JSONL_LIMIT (19u * 1024u * 1024u)

/* Process lifetime, independent of reconnects and module reconfiguration. */
static uint32_t jsonl_used;
#ifdef SR_ENGINE_TEST_HOOKS
uint32_t sr_test_jsonl_used(uint32_t next)
{
    return __atomic_exchange_n(&jsonl_used, next, __ATOMIC_RELAXED);
}
#endif
static int jsonl_reserve(void)
{
    uint32_t used = __atomic_load_n(&jsonl_used, __ATOMIC_RELAXED);
    while (used <= JSONL_LIMIT - JSONL_RESERVE) {
        if (__atomic_compare_exchange_n(&jsonl_used, &used, used + JSONL_RESERVE, 0, __ATOMIC_RELAXED,
                                        __ATOMIC_RELAXED))
            return 1;
    }
    return 0;
}

volatile uint32_t g_coop_tp_block, g_coop_tp_fast;
static CoopDiagEvent g_ring[COOP_DIAG_RING_CAP];
static __attribute__((aligned(64))) volatile uint32_t g_write_seq = 0u;

static CoopDiagSink g_sink;
static CoopDiagRuntimeCfg g_cfg = { 1, 2, 0xFFu, 1000u, 1 };
static CoopDiagRedstoneMeta g_rs_meta;

static volatile uint32_t g_mods_mask = 0u;
static volatile uint32_t g_is_host = 0u;
static volatile uint32_t g_corr_seq = 0u;
static uint64_t g_qpc_freq = 0ULL;

/* Per-interval atomic counters drained by sr_coop_diag_tick */
static __attribute__((aligned(64))) volatile uint32_t st_rs_send_calls = 0u;
static volatile uint32_t st_rs_udrop_msgs = 0u;
static volatile uint32_t st_rs_udrop_full_ticks = 0u;

static __attribute__((aligned(64))) volatile uint32_t st_repl_send_ticks = 0u;
static volatile uint32_t st_repl_pass1_cnt = 0u;
static volatile uint32_t st_repl_pass2_cnt = 0u;
static volatile uint32_t st_repl_dup_eid_cnt = 0u;
static volatile uint32_t st_repl_starve_cnt = 0u;
static volatile uint32_t st_repl_pkt_cnt = 0u;
static volatile uint32_t st_repl_bytes_total = 0u;
static volatile uint32_t st_repl_frag_cnt = 0u;

static __attribute__((aligned(64))) volatile uint32_t st_tx_cap_cnt = 0u;
static volatile uint32_t st_tx_no_history;
static volatile uint32_t st_tx_dv_sum_x100 = 0u;
static volatile uint32_t st_tx_dv_max_x100 = 0u;
static volatile uint32_t st_tx_cargo_bad_cnt = 0u;

static __attribute__((aligned(64))) volatile uint32_t st_sync_interp_cnt = 0u;
static volatile uint32_t st_sync_extrap_cnt = 0u;
static volatile uint32_t st_sync_extrap_max_ms = 0u;
static volatile uint32_t st_sync_apply_cnt = 0u;
static volatile uint32_t st_sync_err_max_x100 = 0u;
static volatile uint32_t st_sync_fling_risk_cnt = 0u;
static volatile uint32_t st_sync_teleport_cnt = 0u;
static volatile uint32_t st_sync_trailer_flips = 0u;

static __attribute__((aligned(64))) volatile uint32_t st_mesh_peer_count = 0u;
static volatile uint32_t st_mesh_kicks = 0u;
static volatile uint32_t st_mesh_disconns = 0u;
static volatile uint32_t st_repl_5b_hits = 0u;

static __attribute__((aligned(64))) volatile uint32_t st_own_tx_cnt = 0u;
static volatile uint32_t st_own_ack_cnt = 0u;
static volatile uint32_t st_own_dl_cnt = 0u;
static volatile uint32_t st_own_sw_cnt = 0u;
static volatile uint32_t st_own_pp_cnt = 0u;

static __attribute__((aligned(64))) volatile uint32_t st_wheel_wake_cnt = 0u;
static volatile uint32_t st_wheel_idle_wake_cnt = 0u;
static volatile uint32_t st_wheel_last_truck = 0u;
static volatile uint32_t st_wheel_last_widx = 0u;
static volatile int32_t st_wheel_last_omega_x1000 = 0;

static __attribute__((aligned(64))) volatile uint32_t st_rs_data_err_cnt = 0u;
static volatile uint32_t st_rs_timeout_cnt = 0u;
static volatile uint32_t st_rs_win_ovf_cnt = 0u;
static volatile uint32_t st_rs_recv_spike_cnt = 0u;
static volatile uint32_t st_rs_pkt_drop_cnt = 0u;
static volatile uint32_t st_rs_mq1_skip_cnt = 0u;
static volatile uint32_t st_rx_unpack_fail_cnt = 0u;
static volatile uint32_t st_rx_cargo_bad_cnt = 0u;
static volatile uint32_t st_hitch_cnt = 0u;
static volatile uint32_t st_hitch_max_ms = 0u;
static ULONGLONG st_hitch_emit_ts[2] = { 0ULL, 0ULL };

#define COOP_OWN_INFLIGHT_CAP 32u
#define COOP_OWN_DEADLOCK_MS 4000ULL
#define COOP_OWN_PP_CAP 16u
#define COOP_OWN_PP_WINDOW_MS 2000ULL
#define COOP_WHEEL_IDLE_THRESH 30u

typedef struct {
    uint64_t eid;
    ULONGLONG start_ms;
    uint32_t target_peer;
    uint8_t active;
    uint8_t is_yield;
    uint8_t deadlock_reported;
} CoopOwnInflight;

typedef struct {
    uint64_t eid;
    ULONGLONG window_start_ms;
    uint32_t count;
    uint8_t last_remote;
    uint8_t pp_reported;
} CoopOwnPingPong;

static volatile LONG g_own_lock = 0;
static CoopOwnInflight g_own_inflight[COOP_OWN_INFLIGHT_CAP];
static CoopOwnPingPong g_own_pp[COOP_OWN_PP_CAP];

#define COOP_RS_CH_CAP 16u
#define COOP_RS_CH_STALE_MS 5000ULL

typedef struct {
    uintptr_t ch;
    int32_t eff_rate;
    uint32_t rtt_x10;
    uint8_t cong_active;
    ULONGLONG last_ms;
} CoopRsChannelState;

typedef struct {
    uint32_t drop_cnt;
    uint32_t drop_u3_sum;
    uint32_t drop_u3_max;
    uint32_t spike_cnt;
    uint32_t spike_u3_max;
    uint32_t wovf_cnt;
} CoopRsAlertChStat;

static volatile LONG g_rs_lock = 0;
static CoopRsChannelState g_rs_ch[COOP_RS_CH_CAP];
static CoopRsAlertChStat g_rs_alert_ch[COOP_RS_CH_CAP];

typedef struct {
    volatile LONG lock;
    int pending_active;
    ULONGLONG due_ms;
    uint64_t trig_qpc_us;
    uint32_t trig_seq;
    uint16_t rule_event_id;
    uint32_t corr_id;
    CoopExportBudget budget[S_TICK_1S + 1u];
    ULONGLONG last_summary_ms;
    ULONGLONG last_peer_5s_ms;
} CoopDiagCtrl;

static CoopDiagCtrl g_ctrl;

/* ------------------------------------------------------------------ */
/* Safe Lock-Free Formatting & Time Helpers                           */
/* ------------------------------------------------------------------ */
static void diag_atomic_max_u32(volatile uint32_t *dst, uint32_t val)
{
    uint32_t cur = __atomic_load_n(dst, __ATOMIC_RELAXED);
    while (val > cur) {
        if (__atomic_compare_exchange_n(dst, &cur, val, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            break;
        }
    }
}

static uint64_t diag_now_qpc_us(void)
{
    LARGE_INTEGER li;
    uint64_t freq = g_qpc_freq;
    if (!freq) {
        LARGE_INTEGER lf;
        if (QueryPerformanceFrequency(&lf) && lf.QuadPart > 0) {
            freq = (uint64_t)lf.QuadPart;
            g_qpc_freq = freq;
        } else {
            return (uint64_t)GetTickCount64() * 1000ULL;
        }
    }
    QueryPerformanceCounter(&li);
    {
        uint64_t c = (uint64_t)li.QuadPart;
        uint64_t sec = c / freq;
        uint64_t rem = c % freq;
        return sec * 1000000ULL + (rem * 1000000ULL) / freq;
    }
}

static char *d_ps(char *p, char *end, const char *s)
{
    if (!s) return p;
    while (*s && p < end)
        *p++ = *s++;
    return p;
}

static char *d_pu64(char *p, char *end, uint64_t v)
{
    char t[24];
    int i = 0;
    if (!v) {
        if (p < end) *p++ = '0';
        return p;
    }
    while (v && i < (int)sizeof(t)) {
        t[i++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    }
    while (i > 0 && p < end)
        *p++ = t[--i];
    return p;
}

static char *d_pi64(char *p, char *end, int64_t v)
{
    if (v < 0) {
        if (p < end) *p++ = '-';
        return d_pu64(p, end, (uint64_t)(-v));
    }
    return d_pu64(p, end, (uint64_t)v);
}

static char *d_px(char *p, char *end, uint64_t v, int min_digits)
{
    static const char hx[] = "0123456789ABCDEF";
    char t[16];
    int i = 0;
    while (v && i < 16) {
        t[i++] = hx[v & 0xFULL];
        v >>= 4;
    }
    while (i < min_digits && i < 16)
        t[i++] = '0';
    while (i > 0 && p < end)
        *p++ = t[--i];
    return p;
}

static char *d_json_str(char *p, char *end, const char *s)
{
    static const char hx[] = "0123456789abcdef";
    if (p < end) *p++ = '"';
    if (s) {
        while (*s && p + 6 < end) {
            unsigned char c = (unsigned char)*s++;
            if (c == '"' || c == '\\') {
                *p++ = '\\';
                *p++ = (char)c;
            } else if (c == '\r') {
                *p++ = '\\';
                *p++ = 'r';
            } else if (c == '\n') {
                *p++ = '\\';
                *p++ = 'n';
            } else if (c == '\t') {
                *p++ = '\\';
                *p++ = 't';
            } else if (c < 0x20u) {
                *p++ = '\\';
                *p++ = 'u';
                *p++ = '0';
                *p++ = '0';
                *p++ = hx[(c >> 4) & 0xFu];
                *p++ = hx[c & 0xFu];
            } else {
                *p++ = (char)c;
            }
        }
    }
    if (p < end) *p++ = '"';
    return p;
}

/* ------------------------------------------------------------------ */
/* Name Tables                                                        */
/* ------------------------------------------------------------------ */
const char *sr_coop_diag_domain_name(uint16_t domain_bit)
{
    switch (domain_bit) {
    case COOP_DOM_MESH: return "MESH";
    case COOP_DOM_RS: return "RS";
    case COOP_DOM_REPL: return "REPL";
    case COOP_DOM_OWN: return "OWN";
    case COOP_DOM_SYNC: return "SYNC";
    case COOP_DOM_TXCAP: return "TXCAP";
    case COOP_DOM_WHEEL: return "WHEEL";
    case COOP_DOM_SYS: return "SYS";
    default: return "EXT";
    }
}

const char *sr_coop_diag_event_name(uint16_t event_id)
{
    switch (event_id) {
    case E_MESH_ADMIT: return "E_MESH_ADMIT";
    case E_MESH_REG_PEER: return "E_MESH_REG_PEER";
    case E_MESH_UNREG_PEER: return "E_MESH_UNREG_PEER";
    case E_MESH_SEND_DISC: return "E_MESH_SEND_DISC";
    case E_MESH_CASE5_RECV: return "E_MESH_CASE5_RECV";
    case E_MESH_KICK_UNAUTH: return "E_MESH_KICK_UNAUTH";
    case E_MESH_DISCONN: return "E_MESH_DISCONN";
    case E_MESH_CASCADE_DROP: return "E_MESH_CASCADE_DROP";
    case E_REPL_NODE_DISC: return "E_REPL_NODE_DISC";
    case E_REPL_NULL_SLOT_5B: return "E_REPL_NULL_SLOT_5B";
    case E_MESH_PEER_OOB_5C: return "E_MESH_PEER_OOB_5C";
    case E_REPL_CLIENT_CONN: return "E_REPL_CLIENT_CONN";
    case E_REPL_CLIENT_DISC: return "E_REPL_CLIENT_DISC";
    case E_MESH_CONN_FAIL: return "E_MESH_CONN_FAIL";
    case E_MM_JOIN_WARN: return "E_MM_JOIN_WARN";
    case E_PARTY_MM_STATE: return "E_PARTY_MM_STATE";
    case E_MESH_JOIN_REJECT: return "E_MESH_JOIN_REJECT";
    case E_MESH_JOIN_DUP_ADDR: return "E_MESH_JOIN_DUP_ADDR";
    case E_MESH_JOIN_FAIL_PEER: return "E_MESH_JOIN_FAIL_PEER";
    case E_MESH_ZOMBIE_SLOT: return "E_MESH_ZOMBIE_SLOT";

    case E_RS_RATE_CHANGE: return "E_RS_RATE_CHANGE";
    case E_RS_CONG_ENTER: return "E_RS_CONG_ENTER";
    case E_RS_CONG_EXIT: return "E_RS_CONG_EXIT";
    case E_RS_UDROP_BURST: return "E_RS_UDROP_BURST";
    case E_RS_DATA_ERROR: return "E_RS_DATA_ERROR";
    case E_RS_RECV_TIMEOUT: return "E_RS_RECV_TIMEOUT";
    case E_RS_WIN_OVERFLOW: return "E_RS_WIN_OVERFLOW";
    case E_RS_RECV_SPIKE: return "E_RS_RECV_SPIKE";
    case E_RS_PKT_DROP: return "E_RS_PKT_DROP";
    case E_RS_ALERT_OTHER: return "E_RS_ALERT_OTHER";
    case E_RS_ANCIENT_PKT: return "E_RS_ANCIENT_PKT";
    case E_RS_MQ1_SPIN_GUARD: return "E_RS_MQ1_SPIN_GUARD";

    case E_REPL_STARVE_BURST: return "E_REPL_STARVE_BURST";
    case E_REPL_FRAG_STORM: return "E_REPL_FRAG_STORM";
    case E_REPL_DUP_SEND: return "E_REPL_DUP_SEND";

    case E_OWN_TRANSFER_START: return "E_OWN_TRANSFER_START";
    case E_OWN_TRANSFER_HOLD: return "E_OWN_TRANSFER_HOLD";
    case E_OWN_ACK_CLEAR: return "E_OWN_ACK_CLEAR";
    case E_OWN_DEADLOCK_2A: return "E_OWN_DEADLOCK_2A";
    case E_OWN_SWITCH_2B: return "E_OWN_SWITCH_2B";
    case E_OWN_PINGPONG_2B: return "E_OWN_PINGPONG_2B";
    case E_OWN_LATE_ACK_2A: return "E_OWN_LATE_ACK_2A";

    case E_WHEEL_IDLE_WAKE_4B: return "E_WHEEL_IDLE_WAKE_4B";

    case E_SYNC_TELEPORT: return "E_SYNC_TELEPORT";
    case E_SYNC_FLING_RISK: return "E_SYNC_FLING_RISK";
    case E_SYNC_TRAILER_FLIP: return "E_SYNC_TRAILER_FLIP";
    case E_SYNC_EXTRAP_BURST: return "E_SYNC_EXTRAP_BURST";
    case E_SYNC_UNPACK_FAIL: return "E_SYNC_UNPACK_FAIL";
    case E_RX_CARGO_SLOT_BAD: return "E_RX_CARGO_SLOT_BAD";
    case E_SYNC_SKY_DRIFT: return "E_SYNC_SKY_DRIFT";

    case E_TX_JITTER_SPIKE: return "E_TX_JITTER_SPIKE";
    case E_CARGO_SLOT_BAD: return "E_CARGO_SLOT_BAD";

    case E_SYS_SESSION_INIT: return "E_SYS_SESSION_INIT";
    case E_SYS_MOD_TOGGLE: return "E_SYS_MOD_TOGGLE";
    case E_SYS_SNAPSHOT: return "E_SYS_SNAPSHOT";
    case E_SYS_FRAME_HITCH: return "E_SYS_FRAME_HITCH";
    case S_PEER_5S: return "S_PEER_5S";
    case S_TICK_1S: return "S_TICK_1S";
    default: return "E_UNKNOWN";
    }
}

static const char *diag_sev_tag(uint8_t sev)
{
    switch (sev) {
    case COOP_SEV_TRACE: return "TRC";
    case COOP_SEV_INFO: return "INF";
    case COOP_SEV_WARN: return "WRN";
    case COOP_SEV_ANOM: return "ANM";
    case COOP_SEV_CRIT: return "CRT";
    default: return "INF";
    }
}

/* ------------------------------------------------------------------ */
/* Lifecycle & Config                                                 */
/* ------------------------------------------------------------------ */
void sr_coop_diag_init(const CoopDiagSink *sink, const CoopDiagRuntimeCfg *cfg)
{
    LARGE_INTEGER lf;

    memset(&g_ring, 0, sizeof(g_ring));
    __atomic_store_n(&g_write_seq, 0u, __ATOMIC_RELEASE);

    if (QueryPerformanceFrequency(&lf) && lf.QuadPart > 0) {
        g_qpc_freq = (uint64_t)lf.QuadPart;
    } else {
        g_qpc_freq = 1000000ULL;
    }

    if (sink)
        g_sink = *sink;
    else
        memset(&g_sink, 0, sizeof(g_sink));

    sr_coop_diag_update_cfg(cfg);
    memset(&g_rs_meta, 0, sizeof(g_rs_meta));
    memset(&g_ctrl, 0, sizeof(g_ctrl));
    g_ctrl.last_summary_ms = GetTickCount64();
    g_ctrl.last_peer_5s_ms = g_ctrl.last_summary_ms;

    __atomic_store_n(&g_mods_mask, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_is_host, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_corr_seq, 0u, __ATOMIC_RELEASE);

    __atomic_store_n(&st_rs_send_calls, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rs_udrop_msgs, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rs_udrop_full_ticks, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_send_ticks, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_pass1_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_pass2_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_dup_eid_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_starve_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_pkt_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_bytes_total, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_frag_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_tx_no_history, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_tx_cap_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_tx_dv_sum_x100, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_tx_dv_max_x100, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_tx_cargo_bad_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_sync_interp_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_sync_extrap_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_sync_extrap_max_ms, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_sync_apply_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_sync_err_max_x100, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_sync_fling_risk_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_sync_teleport_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_sync_trailer_flips, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_mesh_peer_count, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_mesh_kicks, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_mesh_disconns, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_repl_5b_hits, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_own_tx_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_own_ack_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_own_dl_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_own_sw_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_own_pp_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_wheel_wake_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_wheel_idle_wake_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_wheel_last_truck, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_wheel_last_widx, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_wheel_last_omega_x1000, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rs_data_err_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rs_timeout_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rs_win_ovf_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rs_recv_spike_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rs_pkt_drop_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rs_mq1_skip_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rx_unpack_fail_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_rx_cargo_bad_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_hitch_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st_hitch_max_ms, 0u, __ATOMIC_RELEASE);
    st_hitch_emit_ts[0] = 0ULL;
    st_hitch_emit_ts[1] = 0ULL;
    InterlockedExchange(&g_own_lock, 0);
    memset(g_own_inflight, 0, sizeof(g_own_inflight));
    memset(g_own_pp, 0, sizeof(g_own_pp));
    InterlockedExchange(&g_rs_lock, 0);
    memset(g_rs_ch, 0, sizeof(g_rs_ch));
    memset(g_rs_alert_ch, 0, sizeof(g_rs_alert_ch));
}

void sr_coop_diag_shutdown(void)
{
    memset(&g_sink, 0, sizeof(g_sink));
}

void sr_coop_diag_update_cfg(const CoopDiagRuntimeCfg *cfg)
{
    CoopDiagRuntimeCfg next;
    if (cfg) {
        next = *cfg;
    } else {
        next.diag_enabled = 1;
        next.level = 2;
        next.mask = 0xFFu;
        next.summary_ms = 1000u;
        next.auto_export = 1;
    }
    if (next.level < 0) next.level = 0;
    if (next.level > 3) next.level = 3;
    if (next.summary_ms < 200u) next.summary_ms = 200u;
    if (next.summary_ms > 10000u) next.summary_ms = 10000u;

    __atomic_store_n(&g_cfg.diag_enabled, next.diag_enabled ? 1 : 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cfg.level, next.level, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cfg.mask, next.mask, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cfg.summary_ms, next.summary_ms, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cfg.auto_export, next.auto_export ? 1 : 0, __ATOMIC_RELAXED);
}

void sr_coop_diag_set_redstone_meta(const CoopDiagRedstoneMeta *rs)
{
    if (rs) g_rs_meta = *rs;
}

void sr_coop_diag_set_mod_bit(uint16_t bit, int enabled)
{
    if (enabled)
        __atomic_fetch_or(&g_mods_mask, (uint32_t)bit, __ATOMIC_RELAXED);
    else
        __atomic_fetch_and(&g_mods_mask, ~((uint32_t)bit), __ATOMIC_RELAXED);
}

uint16_t sr_coop_diag_get_mods_mask(void)
{
    return (uint16_t)(__atomic_load_n(&g_mods_mask, __ATOMIC_RELAXED) & 0xFFFFu);
}

/* Network activity latch; cleared only when the mesh reports zero peers and zero active links. */
static volatile uint32_t network_seen;
int sr_coop_diag_network_quiet(void)
{
    unsigned need = COOP_MOD_BIT_SR_COOP | COOP_MOD_BIT_COOPDIAG;
    return (sr_coop_diag_get_mods_mask() & need) == need && !__atomic_load_n(&network_seen, __ATOMIC_ACQUIRE);
}

void sr_coop_diag_clear_network_seen(void)
{
    __atomic_store_n(&network_seen, 0u, __ATOMIC_RELEASE);
}

void sr_coop_diag_set_role_host(int is_host)
{
    __atomic_store_n(&network_seen, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_is_host, is_host ? 1u : 0u, __ATOMIC_RELAXED);
}

int sr_coop_diag_is_host(void)
{
    return __atomic_load_n(&g_is_host, __ATOMIC_RELAXED) ? 1 : 0;
}

int sr_coop_diag_should_record(uint16_t domain_bit, uint8_t severity)
{
    int en = __atomic_load_n(&g_cfg.diag_enabled, __ATOMIC_RELAXED);
    int lvl = __atomic_load_n(&g_cfg.level, __ATOMIC_RELAXED);
    unsigned int msk = __atomic_load_n(&g_cfg.mask, __ATOMIC_RELAXED);

    if (!en || lvl <= 0) return 0;
    if ((msk & (unsigned int)domain_bit) == 0u) return 0;
    if (lvl == 1 && severity < COOP_SEV_ANOM) return 0;
    if (lvl == 2 && severity < COOP_SEV_INFO) return 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Cooldown & Export Helpers                                          */
/* ------------------------------------------------------------------ */
static ULONGLONG diag_backoff_ms_for_count(uint16_t prev_exports)
{
    if (prev_exports < 2u) return COOP_RULE_COOLDOWN_MS;
    if (prev_exports < 4u) return 30000ULL;
    if (prev_exports < 7u) return 60000ULL;
    return 180000ULL;
}

static int diag_check_cooldown_locked(uint16_t event_id, ULONGLONG now_ms)
{
    if (!event_id || event_id > S_TICK_1S) return 0;
    CoopExportBudget *budget = &g_ctrl.budget[event_id];
    if (budget->exports >= COOP_RULE_MAX_EXPORTS || now_ms < budget->until_ms) return 0;
    budget->until_ms = now_ms + diag_backoff_ms_for_count(budget->exports);
    budget->exports++;
    return 1;
}

int sr_coop_diag_check_export_budget(uint16_t event_id, uint64_t now_ms)
{
    int allow;
    while (InterlockedCompareExchange(&g_ctrl.lock, 1, 0) != 0) {
    }
    allow = diag_check_cooldown_locked(event_id, (ULONGLONG)now_ms);
    InterlockedExchange(&g_ctrl.lock, 0);
    return allow;
}

static HANDLE diag_create_jsonl_file(const WCHAR *dir, const char *rule_name, uint32_t corr_id)
{
    SYSTEMTIME st;
    WCHAR fname[128], full[MAX_PATH + 160];
    unsigned int attempt;

    if (!dir || !dir[0]) return INVALID_HANDLE_VALUE;
    GetLocalTime(&st);

    for (attempt = 0u; attempt < 16u; attempt++) {
        HANDLE h;
        WCHAR *p = fname;
        const char *rs = (rule_name && rule_name[0]) ? rule_name : "ANOM";
        unsigned int i = 0u, k = 0u;

        static const WCHAR pfx[] = L"coop_anom_";
        for (i = 0u; pfx[i]; i++)
            *p++ = pfx[i];
        *p++ = (WCHAR)(L'0' + ((st.wYear / 1000) % 10));
        *p++ = (WCHAR)(L'0' + ((st.wYear / 100) % 10));
        *p++ = (WCHAR)(L'0' + ((st.wYear / 10) % 10));
        *p++ = (WCHAR)(L'0' + (st.wYear % 10));
        *p++ = (WCHAR)(L'0' + ((st.wMonth / 10) % 10));
        *p++ = (WCHAR)(L'0' + (st.wMonth % 10));
        *p++ = (WCHAR)(L'0' + ((st.wDay / 10) % 10));
        *p++ = (WCHAR)(L'0' + (st.wDay % 10));
        *p++ = L'_';
        *p++ = (WCHAR)(L'0' + ((st.wHour / 10) % 10));
        *p++ = (WCHAR)(L'0' + (st.wHour % 10));
        *p++ = (WCHAR)(L'0' + ((st.wMinute / 10) % 10));
        *p++ = (WCHAR)(L'0' + (st.wMinute % 10));
        *p++ = (WCHAR)(L'0' + ((st.wSecond / 10) % 10));
        *p++ = (WCHAR)(L'0' + (st.wSecond % 10));
        *p++ = L'_';
        for (i = 0u; rs[i] && i < 24u; i++) {
            char c = rs[i];
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') {
                *p++ = (WCHAR)c;
            } else {
                *p++ = L'_';
            }
        }
        *p++ = L'_';
        *p++ = L'c';
        {
            char cb[16];
            int ci = 0;
            uint32_t cv = corr_id;
            if (!cv) cb[ci++] = '0';
            while (cv && ci < 12) {
                cb[ci++] = (char)('0' + (cv % 10u));
                cv /= 10u;
            }
            while (ci > 0)
                *p++ = (WCHAR)cb[--ci];
        }
        if (attempt > 0u) {
            *p++ = L'_';
            if (attempt >= 10u) *p++ = (WCHAR)(L'0' + (attempt / 10u));
            *p++ = (WCHAR)(L'0' + (attempt % 10u));
        }
        *p++ = L'.';
        *p++ = L'j';
        *p++ = L's';
        *p++ = L'o';
        *p++ = L'n';
        *p++ = L'l';
        *p = 0;

        for (i = 0u; dir[i] && k + 1u < (unsigned int)(sizeof(full) / sizeof(full[0])); i++) {
            full[k++] = dir[i];
        }
        if (k > 0u && full[k - 1u] != L'\\' && full[k - 1u] != L'/' &&
            k + 1u < (unsigned int)(sizeof(full) / sizeof(full[0]))) {
            full[k++] = L'\\';
        }
        for (i = 0u; fname[i] && k + 1u < (unsigned int)(sizeof(full) / sizeof(full[0])); i++) {
            full[k++] = fname[i];
        }
        full[k] = 0;

        h = CreateFileW(full, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            if (g_sink.record_file) g_sink.record_file(h);
            return h;
        }
    }
    return INVALID_HANDLE_VALUE;
}

int sr_coop_diag_read_slot(uint32_t seq_1based, CoopDiagEvent *out)
{
    uint32_t cur_seq;
    const CoopDiagEvent *src;
    if (!out || seq_1based == 0u) return 0;
    cur_seq = __atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE);
    if (seq_1based > cur_seq) return 0;
    if (cur_seq - seq_1based >= COOP_DIAG_RING_CAP) return 0;

    src = &g_ring[(seq_1based - 1u) & COOP_DIAG_RING_MASK];
    *out = *src;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (out->seq != seq_1based) return 0;
    if (__atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE) - seq_1based >= COOP_DIAG_RING_CAP) return 0;
    return 1;
}

static char *diag_format_event_json(char *p, char *end, const CoopDiagEvent *ev, int is_trig)
{
    unsigned int k;
    p = d_ps(p, end, "{\"type\":\"ev\",\"seq\":");
    p = d_pu64(p, end, ev->seq);
    p = d_ps(p, end, ",\"qpc_us\":");
    p = d_pu64(p, end, ev->qpc_us);
    p = d_ps(p, end, ",\"dom\":");
    p = d_json_str(p, end, sr_coop_diag_domain_name(ev->domain_bit));
    p = d_ps(p, end, ",\"event\":");
    p = d_json_str(p, end, sr_coop_diag_event_name(ev->event_id));
    p = d_ps(p, end, ",\"event_id\":");
    p = d_pu64(p, end, ev->event_id);
    p = d_ps(p, end, ",\"sev\":");
    p = d_json_str(p, end, diag_sev_tag(ev->severity));
    p = d_ps(p, end, ",\"flags\":");
    p = d_pu64(p, end, ev->flags);
    p = d_ps(p, end, ",\"role\":");
    p = d_json_str(p, end, (ev->flags & COOP_EVF_HOST) ? "H" : "C");
    p = d_ps(p, end, ",\"mods\":");
    p = d_pu64(p, end, ev->active_mods_mask);
    p = d_ps(p, end, ",\"probe\":");
    p = d_pu64(p, end, ev->probe_id);
    p = d_ps(p, end, ",\"subj\":");
    p = d_pu64(p, end, ev->subject_id);
    p = d_ps(p, end, ",\"aux\":");
    p = d_pu64(p, end, ev->aux_id);
    p = d_ps(p, end, ",\"corr\":");
    p = d_pu64(p, end, ev->corr_id);
    if (is_trig) p = d_ps(p, end, ",\"trigger\":true");

    if (ev->payload_fmt == COOP_PFMT_TAG) {
        char tmp[25];
        memcpy(tmp, ev->p.tag, 24u);
        tmp[24] = 0;
        p = d_ps(p, end, ",\"tag\":");
        p = d_json_str(p, end, tmp);
    } else if (ev->payload_fmt == COOP_PFMT_I32) {
        p = d_ps(p, end, ",\"i\":[");
        for (k = 0u; k < 6u; k++) {
            if (k) p = d_ps(p, end, ",");
            p = d_pi64(p, end, ev->p.i[k]);
        }
        p = d_ps(p, end, "]");
    } else if (ev->payload_fmt == COOP_PFMT_U32 || ev->payload_fmt == COOP_PFMT_STAT) {
        p = d_ps(p, end, ",\"u\":[");
        for (k = 0u; k < 6u; k++) {
            if (k) p = d_ps(p, end, ",");
            p = d_pu64(p, end, ev->p.u[k]);
        }
        p = d_ps(p, end, "]");
    }
    p = d_ps(p, end, "}\r\n");
    return p;
}

static int diag_write_jsonl_slice(const WCHAR *dir, const char *rule_name, uint32_t corr_id, uint64_t min_qpc_us,
                                  uint32_t end_seq, uint32_t trig_seq)
{
    HANDLE h;
    char batch[8192];
    unsigned int blen = 0u;
    DWORD wr = 0;
    uint32_t start_seq, s, charged = 0u;

    if (!dir || !dir[0] || !jsonl_reserve()) return 0;
    CreateDirectoryW(dir, NULL);
    h = diag_create_jsonl_file(dir, rule_name, corr_id);
    if (h == INVALID_HANDLE_VALUE) {
        __atomic_fetch_sub(&jsonl_used, JSONL_RESERVE, __ATOMIC_RELAXED);
        return 0;
    }

    {
        char hdr[JSONL_ROW_BYTES], *p = hdr, *end = hdr + sizeof(hdr) - 1u;
        p = d_ps(p, end, "{\"type\":\"meta\",\"schema_ver\":");
        p = d_pu64(p, end, COOP_DIAG_SCHEMA_VER);
        p = d_ps(p, end, ",\"corr_id\":");
        p = d_pu64(p, end, corr_id);
        p = d_ps(p, end, ",\"rule\":");
        p = d_json_str(p, end, rule_name);
        p = d_ps(p, end, ",\"mods\":");
        p = d_pu64(p, end, sr_coop_diag_get_mods_mask());
        p = d_ps(p, end, ",\"role\":");
        p = d_json_str(p, end, sr_coop_diag_is_host() ? "H" : "C");
        p = d_ps(p, end, ",\"rs\":{\"ping_ms\":");
        p = d_pi64(p, end, g_rs_meta.ping_ms);
        p = d_ps(p, end, ",\"min_ms\":");
        p = d_pi64(p, end, g_rs_meta.min_time_ms);
        p = d_ps(p, end, ",\"crate\":");
        p = d_pi64(p, end, g_rs_meta.cong_rate);
        p = d_ps(p, end, ",\"drate\":");
        p = d_pi64(p, end, g_rs_meta.desired_rate);
        p = d_ps(p, end, ",\"mpkt\":");
        p = d_pi64(p, end, g_rs_meta.max_pkt);
        p = d_ps(p, end, ",\"dmin\":");
        p = d_pi64(p, end, g_rs_meta.drop_active_ms);
        p = d_ps(p, end, ",\"drec\":");
        p = d_pi64(p, end, g_rs_meta.drop_recv_ms);
        p = d_ps(p, end, ",\"pay\":");
        p = d_pi64(p, end, g_rs_meta.payload_size);
        p = d_ps(p, end, ",\"hbw\":");
        p = d_pi64(p, end, g_rs_meta.hipri_est_bw);
        p = d_ps(p, end, ",\"anc\":");
        p = d_pi64(p, end, g_rs_meta.discard_ancient_thr);
        p = d_ps(p, end, "}}\r\n");
        charged = (uint32_t)(p - hdr);
        WriteFile(h, hdr, (DWORD)(p - hdr), &wr, NULL);
    }

    start_seq = (end_seq > COOP_JSONL_MAX_EVENTS) ? (end_seq - COOP_JSONL_MAX_EVENTS + 1u) : 1u;
    if (end_seq >= COOP_DIAG_RING_CAP && start_seq <= end_seq - COOP_DIAG_RING_CAP) {
        start_seq = end_seq - COOP_DIAG_RING_CAP + 2u;
    }

    for (s = start_seq; s <= end_seq; s++) {
        CoopDiagEvent ev;
        char line[JSONL_ROW_BYTES], *lp;
        unsigned int ln;
        if (!sr_coop_diag_read_slot(s, &ev)) continue;
        if (min_qpc_us > 0ULL && ev.qpc_us < min_qpc_us && s != trig_seq) continue;
        lp = diag_format_event_json(line, line + sizeof(line), &ev, (trig_seq != 0u && s == trig_seq));
        ln = (unsigned int)(lp - line);
        if (ln > (unsigned int)sizeof(line)) ln = (unsigned int)sizeof(line);
        if (blen + ln > (unsigned int)sizeof(batch)) {
            WriteFile(h, batch, blen, &wr, NULL);
            blen = 0u;
        }
        if (ln <= (unsigned int)sizeof(line) && ln <= (unsigned int)sizeof(batch)) {
            memcpy(batch + blen, line, ln);
            blen += ln;
            charged += ln;
        }
    }
    if (blen > 0u) WriteFile(h, batch, blen, &wr, NULL);

    FlushFileBuffers(h);
    CloseHandle(h);
    __atomic_fetch_sub(&jsonl_used, JSONL_RESERVE - charged, __ATOMIC_RELAXED);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Event Emission (Hot-Path Safe)                                     */
/* ------------------------------------------------------------------ */
void sr_coop_diag_emit(uint16_t domain_bit, uint16_t event_id, uint8_t severity, uint8_t extra_flags, uint16_t probe_id,
                       uint32_t subject_id, uint32_t aux_id, const char *kv_detail, uint8_t payload_fmt,
                       const void *payload_24b)
{
    int allow_ring = (event_id == S_TICK_1S || event_id == S_PEER_5S)
                         ? (__atomic_load_n(&g_cfg.diag_enabled, __ATOMIC_RELAXED) &&
                            __atomic_load_n(&g_cfg.level, __ATOMIC_RELAXED) > 0)
                         : sr_coop_diag_should_record(domain_bit, severity);
    uint64_t qpc_us;
    uint32_t idx, seq, corr_id = 0u;
    uint8_t flags = extra_flags;
    uint16_t mods;
    CoopDiagEvent *dst;

    if (!allow_ring) return;

    qpc_us = diag_now_qpc_us();
    if (sr_coop_diag_is_host()) flags |= COOP_EVF_HOST;
    mods = sr_coop_diag_get_mods_mask();

    if (severity >= COOP_SEV_ANOM) {
        corr_id = __atomic_add_fetch(&g_corr_seq, 1u, __ATOMIC_RELAXED);
        if (__atomic_load_n(&g_cfg.auto_export, __ATOMIC_RELAXED)) {
            flags |= COOP_EVF_AUTO_EXPORT;
        }
    }

    idx = __atomic_fetch_add(&g_write_seq, 1u, __ATOMIC_RELAXED);
    seq = idx + 1u;
    dst = &g_ring[idx & COOP_DIAG_RING_MASK];

    __atomic_store_n(&dst->seq, 0u, __ATOMIC_RELEASE);
    dst->qpc_us = qpc_us;
    dst->domain_bit = domain_bit;
    dst->event_id = event_id;
    dst->severity = severity;
    dst->flags = flags;
    dst->active_mods_mask = mods;
    dst->subject_id = subject_id;
    dst->aux_id = aux_id;
    dst->corr_id = corr_id;
    dst->payload_fmt = payload_fmt;
    dst->res0 = 0u;
    dst->probe_id = probe_id;
    dst->res1 = 0u;
    if (payload_24b) {
        memcpy(&dst->p, payload_24b, sizeof(dst->p));
    } else {
        memset(&dst->p, 0, sizeof(dst->p));
    }
    __atomic_store_n(&dst->seq, seq, __ATOMIC_RELEASE);

    /* Push formatted structured line to coop.log when level allows */
    if (g_sink.log_line) {
        int lvl = __atomic_load_n(&g_cfg.level, __ATOMIC_RELAXED);
        int do_log = severity >= COOP_SEV_ANOM || ((event_id == S_TICK_1S || event_id == S_PEER_5S) && lvl >= 1) ||
                     (lvl >= 2 && severity >= COOP_SEV_INFO) || lvl >= 3;

        if (do_log) {
            char line[896], *p = line, *end = line + sizeof(line) - 1u;
            p = d_ps(p, end, "[");
            p = d_ps(p, end, diag_sev_tag(severity));
            p = d_ps(p, end, "]");
            p = d_ps(p, end, "[COOP.");
            p = d_ps(p, end, sr_coop_diag_domain_name(domain_bit));
            p = d_ps(p, end, "]");
            p = d_ps(p, end, "[");
            p = d_ps(p, end, sr_coop_diag_event_name(event_id));
            p = d_ps(p, end, "] ");
            if (kv_detail && kv_detail[0]) {
                p = d_ps(p, end, kv_detail);
                p = d_ps(p, end, " ");
            } else {
                p = d_ps(p, end, "subj=");
                p = d_pu64(p, end, subject_id);
                p = d_ps(p, end, " aux=");
                p = d_pu64(p, end, aux_id);
                p = d_ps(p, end, " ");
            }
            if (corr_id) {
                p = d_ps(p, end, "corr=");
                p = d_pu64(p, end, corr_id);
                p = d_ps(p, end, " ");
            }
            p = d_ps(p, end, "mods=0x");
            p = d_px(p, end, mods, 2);
            p = d_ps(p, end, (flags & COOP_EVF_HOST) ? " role=H" : " role=C");
            *p = 0;
            g_sink.log_line(line);
        }
    }

    /* Arm auto-export or flush immediately on CRIT */
    if (severity == COOP_SEV_CRIT) {
        if (__atomic_load_n(&g_cfg.auto_export, __ATOMIC_RELAXED)) {
            sr_coop_diag_export_immediate(event_id, corr_id ? corr_id : seq);
        }
        if (g_sink.flush_sync) g_sink.flush_sync();
    } else if (severity == COOP_SEV_ANOM && __atomic_load_n(&g_cfg.auto_export, __ATOMIC_RELAXED)) {
        ULONGLONG now_ms = GetTickCount64();
        while (InterlockedCompareExchange(&g_ctrl.lock, 1, 0) != 0) {
        }
        if (!g_ctrl.pending_active && diag_check_cooldown_locked(event_id, now_ms)) {
            g_ctrl.pending_active = 1;
            g_ctrl.due_ms = now_ms + COOP_POST_WINDOW_MS;
            g_ctrl.trig_qpc_us = qpc_us;
            g_ctrl.trig_seq = seq;
            g_ctrl.rule_event_id = event_id;
            g_ctrl.corr_id = corr_id;
        }
        InterlockedExchange(&g_ctrl.lock, 0);
    }
}

/* ------------------------------------------------------------------ */
/* Periodic 1Hz Rollup & Delayed Export                               */
/* ------------------------------------------------------------------ */
void sr_coop_diag_tick(ULONGLONG now_ms)
{
    unsigned int sum_ms = __atomic_load_n(&g_cfg.summary_ms, __ATOMIC_RELAXED);
    int do_export = 0;
    uint16_t exp_eid = 0u;
    uint32_t exp_corr = 0u, exp_trig_seq = 0u;
    uint64_t exp_trig_qpc = 0ULL;

    /* 1. Check delayed [-15s .. +3s] export */
    while (InterlockedCompareExchange(&g_ctrl.lock, 1, 0) != 0) {
    }
    if (g_ctrl.pending_active && now_ms >= g_ctrl.due_ms) {
        do_export = 1;
        exp_eid = g_ctrl.rule_event_id;
        exp_corr = g_ctrl.corr_id;
        exp_trig_seq = g_ctrl.trig_seq;
        exp_trig_qpc = g_ctrl.trig_qpc_us;
        g_ctrl.pending_active = 0;
    }
    InterlockedExchange(&g_ctrl.lock, 0);

    if (do_export && g_sink.get_anomalies_dir) {
        const WCHAR *adir = g_sink.get_anomalies_dir();
        if (adir && adir[0]) {
            uint64_t min_qpc = (exp_trig_qpc > COOP_PRE_WINDOW_US) ? (exp_trig_qpc - COOP_PRE_WINDOW_US) : 0ULL;
            uint32_t end_seq = __atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE);
            const char *rname = sr_coop_diag_event_name(exp_eid);
            if (diag_write_jsonl_slice(adir, rname, exp_corr, min_qpc, end_seq, exp_trig_seq) && g_sink.log_line) {
                char msg[192], *p = msg, *end = msg + sizeof(msg) - 1u;
                p = d_ps(p, end, "[ANM][COOP.SYS][E_SYS_SNAPSHOT] exported=anomalies\\");
                p = d_ps(p, end, rname);
                p = d_ps(p, end, " corr=");
                p = d_pu64(p, end, exp_corr);
                *p = 0;
                g_sink.log_line(msg);
            }
        }
    }

    /* 1b. Ownership #2A deadlock watchdog (> 4000ms unacked in-flight) */
    {
        CoopOwnInflight expired[4];
        unsigned int n_exp = 0u, i;
        while (InterlockedCompareExchange(&g_own_lock, 1, 0) != 0) {
        }
        for (i = 0u; i < COOP_OWN_INFLIGHT_CAP; i++) {
            if (g_own_inflight[i].active && !g_own_inflight[i].deadlock_reported &&
                now_ms >= g_own_inflight[i].start_ms + COOP_OWN_DEADLOCK_MS) {
                g_own_inflight[i].deadlock_reported = 1u;
                if (n_exp < 4u) expired[n_exp++] = g_own_inflight[i];
            }
        }
        InterlockedExchange(&g_own_lock, 0);

        for (i = 0u; i < n_exp; i++) {
            uint32_t age_ms = (uint32_t)(now_ms - expired[i].start_ms);
            uint32_t pl[6] = { (uint32_t)(expired[i].eid & 0xFFFFFFFFu),
                               (uint32_t)(expired[i].eid >> 32),
                               expired[i].target_peer,
                               age_ms,
                               (uint32_t)expired[i].is_yield,
                               0u };
            char kv[128], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            __atomic_fetch_add(&st_own_dl_cnt, 1u, __ATOMIC_RELAXED);
            kp = d_ps(kp, ke, "eid=");
            kp = d_pu64(kp, ke, expired[i].eid);
            kp = d_ps(kp, ke, " peer=");
            kp = d_pu64(kp, ke, expired[i].target_peer);
            kp = d_ps(kp, ke, " age_ms=");
            kp = d_pu64(kp, ke, age_ms);
            kp = d_ps(kp, ke, " yield=");
            kp = d_pu64(kp, ke, expired[i].is_yield);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_OWN, E_OWN_DEADLOCK_2A, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u,
                              (uint32_t)expired[i].eid, expired[i].target_peer, kv, COOP_PFMT_U32, pl);
        }
    }

    /* 2. Check summary window */
    if (!__atomic_load_n(&g_cfg.diag_enabled, __ATOMIC_RELAXED) ||
        __atomic_load_n(&g_cfg.level, __ATOMIC_RELAXED) <= 0) {
        return;
    }
    if (g_ctrl.last_summary_ms == 0ULL) {
        g_ctrl.last_summary_ms = now_ms;
        return;
    }
    if (now_ms < g_ctrl.last_summary_ms + (ULONGLONG)sum_ms) return;
    g_ctrl.last_summary_ms = now_ms;

    {
        uint32_t rs_send = __atomic_exchange_n(&st_rs_send_calls, 0u, __ATOMIC_RELAXED);
        uint32_t rs_udrop = __atomic_exchange_n(&st_rs_udrop_msgs, 0u, __ATOMIC_RELAXED);
        uint32_t rs_full = __atomic_exchange_n(&st_rs_udrop_full_ticks, 0u, __ATOMIC_RELAXED);
        uint32_t mq1_skip = __atomic_exchange_n(&st_rs_mq1_skip_cnt, 0u, __ATOMIC_RELAXED);
        int32_t rs_rate = 0;
        uint32_t rs_rtt10 = 0u;
        uint32_t rs_cong = 0u;
        {
            unsigned int ci, act_cnt = 0u;
            int32_t min_rate = 0x7FFFFFFF;
            uint32_t max_rtt = 0u, cong_cnt = 0u;
            while (InterlockedCompareExchange(&g_rs_lock, 1, 0) != 0) {
            }
            for (ci = 0u; ci < COOP_RS_CH_CAP; ci++) {
                if (g_rs_ch[ci].ch != 0u && now_ms <= g_rs_ch[ci].last_ms + COOP_RS_CH_STALE_MS) {
                    act_cnt++;
                    if (g_rs_ch[ci].eff_rate < min_rate) min_rate = g_rs_ch[ci].eff_rate;
                    if (g_rs_ch[ci].rtt_x10 > max_rtt) max_rtt = g_rs_ch[ci].rtt_x10;
                    if (g_rs_ch[ci].cong_active) cong_cnt++;
                }
            }
            InterlockedExchange(&g_rs_lock, 0);
            if (act_cnt > 0u) {
                rs_rate = min_rate;
                rs_rtt10 = max_rtt;
                rs_cong = cong_cnt;
            }
        }

        uint32_t r_ticks = __atomic_exchange_n(&st_repl_send_ticks, 0u, __ATOMIC_RELAXED);
        uint32_t r_p1 = __atomic_exchange_n(&st_repl_pass1_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t r_p2 = __atomic_exchange_n(&st_repl_pass2_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t r_dup = __atomic_exchange_n(&st_repl_dup_eid_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t r_starve = __atomic_exchange_n(&st_repl_starve_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t r_pkt = __atomic_exchange_n(&st_repl_pkt_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t r_bytes = __atomic_exchange_n(&st_repl_bytes_total, 0u, __ATOMIC_RELAXED);
        uint32_t r_frag = __atomic_exchange_n(&st_repl_frag_cnt, 0u, __ATOMIC_RELAXED);

        uint32_t tx_valid = __atomic_exchange_n(&st_tx_cap_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t tx_missing = __atomic_exchange_n(&st_tx_no_history, 0u, __ATOMIC_RELAXED);
        uint32_t tx_cnt = tx_valid + tx_missing;
        uint32_t tx_dvsum = __atomic_exchange_n(&st_tx_dv_sum_x100, 0u, __ATOMIC_RELAXED);
        uint32_t tx_dvmax = __atomic_exchange_n(&st_tx_dv_max_x100, 0u, __ATOMIC_RELAXED);
        uint32_t c_bad = __atomic_exchange_n(&st_tx_cargo_bad_cnt, 0u, __ATOMIC_RELAXED);

        uint32_t sy_interp = __atomic_exchange_n(&st_sync_interp_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t sy_extrap = __atomic_exchange_n(&st_sync_extrap_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t sy_emax = __atomic_exchange_n(&st_sync_extrap_max_ms, 0u, __ATOMIC_RELAXED);
        uint32_t sy_apply = __atomic_exchange_n(&st_sync_apply_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t sy_errmax = __atomic_exchange_n(&st_sync_err_max_x100, 0u, __ATOMIC_RELAXED);
        uint32_t sy_fling = __atomic_exchange_n(&st_sync_fling_risk_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t sy_tp = __atomic_exchange_n(&st_sync_teleport_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t sy_trflip = __atomic_exchange_n(&st_sync_trailer_flips, 0u, __ATOMIC_RELAXED);

        uint32_t m_peers = __atomic_load_n(&st_mesh_peer_count, __ATOMIC_RELAXED);
        uint32_t m_kicks = __atomic_exchange_n(&st_mesh_kicks, 0u, __ATOMIC_RELAXED);
        uint32_t m_disc = __atomic_exchange_n(&st_mesh_disconns, 0u, __ATOMIC_RELAXED);
        uint32_t r_5b = __atomic_exchange_n(&st_repl_5b_hits, 0u, __ATOMIC_RELAXED);

        uint32_t o_tx = __atomic_exchange_n(&st_own_tx_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t o_ack = __atomic_exchange_n(&st_own_ack_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t o_dl = __atomic_exchange_n(&st_own_dl_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t o_sw = __atomic_exchange_n(&st_own_sw_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t o_pp = __atomic_exchange_n(&st_own_pp_cnt, 0u, __ATOMIC_RELAXED);

        uint32_t w_tot = __atomic_exchange_n(&st_wheel_wake_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t w_idle = __atomic_exchange_n(&st_wheel_idle_wake_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t w_truck = __atomic_load_n(&st_wheel_last_truck, __ATOMIC_RELAXED);
        uint32_t w_idx = __atomic_load_n(&st_wheel_last_widx, __ATOMIC_RELAXED);
        int32_t w_omg1000 = __atomic_load_n(&st_wheel_last_omega_x1000, __ATOMIC_RELAXED);

        uint32_t rs_derr = __atomic_exchange_n(&st_rs_data_err_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t rs_tout = __atomic_exchange_n(&st_rs_timeout_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t rs_wovf = __atomic_exchange_n(&st_rs_win_ovf_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t rs_rspk = __atomic_exchange_n(&st_rs_recv_spike_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t rs_pdrp = __atomic_exchange_n(&st_rs_pkt_drop_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t rx_ufail = __atomic_exchange_n(&st_rx_unpack_fail_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t rx_cbad = __atomic_exchange_n(&st_rx_cargo_bad_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t h_cnt = __atomic_exchange_n(&st_hitch_cnt, 0u, __ATOMIC_RELAXED);
        uint32_t h_max = __atomic_exchange_n(&st_hitch_max_ms, 0u, __ATOMIC_RELAXED);

        uint32_t tx_dvavg = tx_valid ? (tx_dvsum / tx_valid) : 0u;
        uint32_t total_act = rs_send + r_ticks + r_pkt + tx_cnt + sy_interp + sy_extrap + sy_apply + m_kicks + m_disc +
                             r_5b + o_tx + o_ack + o_sw + o_dl + o_pp + w_tot + rs_derr + rs_tout + rs_wovf + rs_rspk +
                             rs_pdrp + rx_ufail + rx_cbad + h_cnt;
        if (total_act == 0u) return; /* Single-player / idle silence */

        /* Evaluate interval anomaly rules */
        if (rs_udrop >= 30u && sr_coop_diag_should_record(COOP_DOM_RS, COOP_SEV_ANOM)) {
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { rs_udrop, rs_full, (uint32_t)rs_rate, rs_send, 0u, 0u };
            kp = d_ps(kp, ke, "udrop=");
            kp = d_pu64(kp, ke, rs_udrop);
            kp = d_ps(kp, ke, " full_ticks=");
            kp = d_pu64(kp, ke, rs_full);
            kp = d_ps(kp, ke, " rate=");
            kp = d_pi64(kp, ke, rs_rate);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_RS, E_RS_UDROP_BURST, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u, rs_udrop, rs_full,
                              kv, COOP_PFMT_U32, pl);
        }
        if (r_starve >= 10u && sr_coop_diag_should_record(COOP_DOM_REPL, COOP_SEV_ANOM)) {
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { r_starve, r_p2, r_pkt, r_bytes, 0u, 0u };
            kp = d_ps(kp, ke, "starve=");
            kp = d_pu64(kp, ke, r_starve);
            kp = d_ps(kp, ke, " p2=");
            kp = d_pu64(kp, ke, r_p2);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_REPL, E_REPL_STARVE_BURST, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u, r_starve, r_p2,
                              kv, COOP_PFMT_U32, pl);
        }
        if ((r_frag >= 30u || (r_p2 > 0u && r_dup >= 8u && r_dup * 4u > r_p2)) &&
            sr_coop_diag_should_record(COOP_DOM_REPL, COOP_SEV_ANOM)) {
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { r_frag, r_dup, r_p1, r_p2, r_bytes, 0u };
            kp = d_ps(kp, ke, "frag=");
            kp = d_pu64(kp, ke, r_frag);
            kp = d_ps(kp, ke, " dup=");
            kp = d_pu64(kp, ke, r_dup);
            kp = d_ps(kp, ke, " p2=");
            kp = d_pu64(kp, ke, r_p2);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_REPL, E_REPL_FRAG_STORM, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u, r_frag, r_dup,
                              kv, COOP_PFMT_U32, pl);
        }
        if (tx_dvmax >= 250u && sr_coop_diag_should_record(COOP_DOM_TXCAP, COOP_SEV_ANOM)) {
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { tx_dvmax, tx_dvavg, tx_cnt, 0u, 0u, 0u };
            kp = d_ps(kp, ke, "dv_max_x100=");
            kp = d_pu64(kp, ke, tx_dvmax);
            kp = d_ps(kp, ke, " dv_avg_x100=");
            kp = d_pu64(kp, ke, tx_dvavg);
            kp = d_ps(kp, ke, " samples=");
            kp = d_pu64(kp, ke, tx_cnt);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_TXCAP, E_TX_JITTER_SPIKE, COOP_SEV_ANOM, 0u, 0u, tx_dvmax, tx_cnt, kv,
                              COOP_PFMT_U32, pl);
        }
        if ((sy_fling >= 3u || sy_trflip >= 4u) && sr_coop_diag_should_record(COOP_DOM_SYNC, COOP_SEV_ANOM)) {
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { sy_fling, sy_errmax, sy_trflip, sy_tp, sy_extrap, sy_emax };
            kp = d_ps(kp, ke, "fling=");
            kp = d_pu64(kp, ke, sy_fling);
            kp = d_ps(kp, ke, " err_max_x100=");
            kp = d_pu64(kp, ke, sy_errmax);
            kp = d_ps(kp, ke, " tr_flip=");
            kp = d_pu64(kp, ke, sy_trflip);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_SYNC, E_SYNC_FLING_RISK, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u, sy_fling,
                              sy_trflip, kv, COOP_PFMT_U32, pl);
        }
        if (w_idle >= COOP_WHEEL_IDLE_THRESH && sr_coop_diag_should_record(COOP_DOM_WHEEL, COOP_SEV_ANOM)) {
            char kv[128], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { w_idle, w_tot, w_truck, w_idx, (uint32_t)w_omg1000, 0u };
            kp = d_ps(kp, ke, "widle=");
            kp = d_pu64(kp, ke, w_idle);
            kp = d_ps(kp, ke, " whl=");
            kp = d_pu64(kp, ke, w_tot);
            kp = d_ps(kp, ke, " truck=");
            kp = d_pu64(kp, ke, w_truck);
            kp = d_ps(kp, ke, " widx=");
            kp = d_pu64(kp, ke, w_idx);
            kp = d_ps(kp, ke, " omg1000=");
            kp = d_pi64(kp, ke, w_omg1000);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_WHEEL, E_WHEEL_IDLE_WAKE_4B, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u, w_truck,
                              w_idle, kv, COOP_PFMT_U32, pl);
        }

        /* Emit S_TICK_1S rollup */
        {
            char kv[768], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6];
            uint32_t aux = (m_kicks & 0xFFu) | ((m_disc & 0xFFu) << 8) | ((r_5b & 0xFFFFu) << 16);
            pl[0] = (rs_udrop & 0xFFFFu) | (((uint32_t)rs_rate & 0xFFFFu) << 16);
            pl[1] = (r_starve & 0xFFFFu) | ((r_dup & 0xFFFFu) << 16);
            pl[2] = (r_frag & 0xFFFFu) | ((r_pkt & 0xFFFFu) << 16);
            pl[3] = (tx_dvmax & 0xFFFFu) | ((sy_errmax & 0xFFFFu) << 16);
            pl[4] = (sy_extrap & 0xFFFFu) | ((sy_emax & 0xFFFFu) << 16);
            pl[5] = (sy_fling & 0xFFu) | ((sy_tp & 0xFFu) << 8) | ((sy_trflip & 0xFFu) << 16) | ((c_bad & 0xFFu) << 24);

            kp = d_ps(kp, ke, "rs_send=");
            kp = d_pu64(kp, ke, rs_send);
            kp = d_ps(kp, ke, " rs_udrop=");
            kp = d_pu64(kp, ke, rs_udrop);
            kp = d_ps(kp, ke, " rs_full=");
            kp = d_pu64(kp, ke, rs_full);
            kp = d_ps(kp, ke, " rs_rate=");
            kp = d_pi64(kp, ke, rs_rate);
            kp = d_ps(kp, ke, " rs_cong=");
            kp = d_pu64(kp, ke, rs_cong);
            kp = d_ps(kp, ke, " rtt10=");
            kp = d_pu64(kp, ke, rs_rtt10);
            kp = d_ps(kp, ke, " repl_t=");
            kp = d_pu64(kp, ke, r_ticks);
            kp = d_ps(kp, ke, " p1=");
            kp = d_pu64(kp, ke, r_p1);
            kp = d_ps(kp, ke, " p2=");
            kp = d_pu64(kp, ke, r_p2);
            kp = d_ps(kp, ke, " dup=");
            kp = d_pu64(kp, ke, r_dup);
            kp = d_ps(kp, ke, " starve=");
            kp = d_pu64(kp, ke, r_starve);
            kp = d_ps(kp, ke, " pkt=");
            kp = d_pu64(kp, ke, r_pkt);
            kp = d_ps(kp, ke, " bytes=");
            kp = d_pu64(kp, ke, r_bytes);
            kp = d_ps(kp, ke, " frag=");
            kp = d_pu64(kp, ke, r_frag);
            kp = d_ps(kp, ke, " tx=");
            kp = d_pu64(kp, ke, tx_cnt);
            kp = d_ps(kp, ke, " tx_missing=");
            kp = d_pu64(kp, ke, tx_missing);
            kp = d_ps(kp, ke, " dv_avg100=");
            kp = d_pu64(kp, ke, tx_dvavg);
            kp = d_ps(kp, ke, " dv_max100=");
            kp = d_pu64(kp, ke, tx_dvmax);
            kp = d_ps(kp, ke, " cbad=");
            kp = d_pu64(kp, ke, c_bad);
            kp = d_ps(kp, ke, " interp=");
            kp = d_pu64(kp, ke, sy_interp);
            kp = d_ps(kp, ke, " extrap=");
            kp = d_pu64(kp, ke, sy_extrap);
            kp = d_ps(kp, ke, " emax=");
            kp = d_pu64(kp, ke, sy_emax);
            kp = d_ps(kp, ke, " apply=");
            kp = d_pu64(kp, ke, sy_apply);
            kp = d_ps(kp, ke, " err100=");
            kp = d_pu64(kp, ke, sy_errmax);
            kp = d_ps(kp, ke, " fling=");
            kp = d_pu64(kp, ke, sy_fling);
            kp = d_ps(kp, ke, " tp=");
            kp = d_pu64(kp, ke, sy_tp);
            kp = d_ps(kp, ke, " tp_block=");
            kp = d_pu64(kp, ke, __atomic_exchange_n(&g_coop_tp_block, 0u, __ATOMIC_RELAXED));
            kp = d_ps(kp, ke, " tp_fast=");
            kp = d_pu64(kp, ke, __atomic_exchange_n(&g_coop_tp_fast, 0u, __ATOMIC_RELAXED));
            kp = d_ps(kp, ke, " flip=");
            kp = d_pu64(kp, ke, sy_trflip);
            kp = d_ps(kp, ke, " peers=");
            kp = d_pu64(kp, ke, m_peers);
            kp = d_ps(kp, ke, " own_tx=");
            kp = d_pu64(kp, ke, o_tx);
            kp = d_ps(kp, ke, " own_sw=");
            kp = d_pu64(kp, ke, o_sw);
            kp = d_ps(kp, ke, " own_dl=");
            kp = d_pu64(kp, ke, o_dl);
            kp = d_ps(kp, ke, " own_pp=");
            kp = d_pu64(kp, ke, o_pp);
            kp = d_ps(kp, ke, " whl=");
            kp = d_pu64(kp, ke, w_tot);
            kp = d_ps(kp, ke, " widle=");
            kp = d_pu64(kp, ke, w_idle);
            if (rs_derr) {
                kp = d_ps(kp, ke, " rs_derr=");
                kp = d_pu64(kp, ke, rs_derr);
            }
            if (rs_tout) {
                kp = d_ps(kp, ke, " rs_tout=");
                kp = d_pu64(kp, ke, rs_tout);
            }
            if (rs_wovf) {
                kp = d_ps(kp, ke, " rs_wovf=");
                kp = d_pu64(kp, ke, rs_wovf);
            }
            if (rs_rspk) {
                kp = d_ps(kp, ke, " rs_rspk=");
                kp = d_pu64(kp, ke, rs_rspk);
            }
            if (rs_pdrp) {
                kp = d_ps(kp, ke, " rs_pdrp=");
                kp = d_pu64(kp, ke, rs_pdrp);
            }
            if (mq1_skip) {
                kp = d_ps(kp, ke, " mq1_skip=");
                kp = d_pu64(kp, ke, mq1_skip);
            }
            if (rx_ufail) {
                kp = d_ps(kp, ke, " rx_ufail=");
                kp = d_pu64(kp, ke, rx_ufail);
            }
            if (rx_cbad) {
                kp = d_ps(kp, ke, " rx_cbad=");
                kp = d_pu64(kp, ke, rx_cbad);
            }
            if (h_cnt) {
                kp = d_ps(kp, ke, " hitch=");
                kp = d_pu64(kp, ke, h_cnt);
                kp = d_ps(kp, ke, " hitch_max=");
                kp = d_pu64(kp, ke, h_max);
            }
            if ((sr_coop_diag_get_mods_mask() & (COOP_MOD_BIT_COOPNETFIX | COOP_MOD_BIT_COOPSYNCFIX)) &&
                (m_peers > 0u || sy_interp > 0u || sy_extrap > 0u || sy_apply > 0u)) {
                uint32_t eff_tx_hz = coop_get_eff_send_hz();
                kp = d_ps(kp, ke, " buf_ms=");
                kp = d_pu64(kp, ke, coop_get_eff_total_buffer_ms());
                if (eff_tx_hz > 0u) {
                    kp = d_ps(kp, ke, " tx_hz=");
                    kp = d_pu64(kp, ke, eff_tx_hz);
                }
            }
            *kp = 0;

            sr_coop_diag_emit(COOP_DOM_SYS, S_TICK_1S, COOP_SEV_INFO, 0u, 0u, m_peers, aux, kv, COOP_PFMT_STAT, pl);
        }

        if (g_ctrl.last_peer_5s_ms == 0ULL) {
            g_ctrl.last_peer_5s_ms = now_ms;
        } else if (now_ms >= g_ctrl.last_peer_5s_ms + 5000ULL) {
            CoopRsChannelState snap_ch[COOP_RS_CH_CAP];
            CoopRsAlertChStat snap_al[COOP_RS_CH_CAP];
            unsigned int ci, act_ch_cnt = 0u, act_al_cnt = 0u;

            g_ctrl.last_peer_5s_ms = now_ms;
            while (InterlockedCompareExchange(&g_rs_lock, 1, 0) != 0) {
            }
            memcpy(snap_ch, g_rs_ch, sizeof(snap_ch));
            memcpy(snap_al, g_rs_alert_ch, sizeof(snap_al));
            memset(g_rs_alert_ch, 0, sizeof(g_rs_alert_ch));
            InterlockedExchange(&g_rs_lock, 0);

            for (ci = 0u; ci < COOP_RS_CH_CAP; ci++) {
                if (snap_ch[ci].ch != 0u && now_ms <= snap_ch[ci].last_ms + COOP_RS_CH_STALE_MS) {
                    act_ch_cnt++;
                }
                if (snap_al[ci].drop_cnt > 0u || snap_al[ci].spike_cnt > 0u || snap_al[ci].wovf_cnt > 0u) {
                    act_al_cnt++;
                }
            }

            if (act_ch_cnt > 0u || act_al_cnt > 0u) {
                char kv[768], *kp = kv, *ke = kv + sizeof(kv) - 1u;
                uint32_t boost_ms = 0u, hold_rem_ms = 0u;
                uint32_t tot_buf = coop_get_eff_total_buffer_ms();
                uint32_t pl[6];
                unsigned int n_emitted = 0u;

                coop_net_get_buf_diag(now_ms, &boost_ms, &hold_rem_ms);
                pl[0] = act_ch_cnt;
                pl[1] = act_al_cnt;
                pl[2] = tot_buf;
                pl[3] = boost_ms;
                pl[4] = hold_rem_ms;
                pl[5] = 0u;

                kp = d_ps(kp, ke, "rs_ch=");
                if (act_ch_cnt == 0u) {
                    kp = d_ps(kp, ke, "none");
                } else {
                    for (ci = 0u; ci < COOP_RS_CH_CAP; ci++) {
                        if (snap_ch[ci].ch != 0u && now_ms <= snap_ch[ci].last_ms + COOP_RS_CH_STALE_MS) {
                            if (n_emitted > 0u) kp = d_ps(kp, ke, ";");
                            kp = d_px(kp, ke, (uint64_t)(uint32_t)snap_ch[ci].ch, 8);
                            kp = d_ps(kp, ke, ":");
                            kp = d_pu64(kp, ke, snap_ch[ci].rtt_x10);
                            kp = d_ps(kp, ke, "/");
                            kp = d_pi64(kp, ke, snap_ch[ci].eff_rate);
                            kp = d_ps(kp, ke, "/");
                            kp = d_pu64(kp, ke, snap_ch[ci].cong_active);
                            n_emitted++;
                        }
                    }
                }

                n_emitted = 0u;
                kp = d_ps(kp, ke, " alerts=");
                if (act_al_cnt == 0u) {
                    kp = d_ps(kp, ke, "none");
                } else {
                    for (ci = 0u; ci < COOP_RS_CH_CAP; ci++) {
                        if (snap_al[ci].drop_cnt > 0u || snap_al[ci].spike_cnt > 0u || snap_al[ci].wovf_cnt > 0u) {
                            uint32_t davg10 =
                                snap_al[ci].drop_cnt ? (snap_al[ci].drop_u3_sum * 10u) / snap_al[ci].drop_cnt : 0u;
                            if (n_emitted > 0u) kp = d_ps(kp, ke, ";");
                            kp = d_pu64(kp, ke, ci);
                            kp = d_ps(kp, ke, ":");
                            kp = d_pu64(kp, ke, snap_al[ci].drop_cnt);
                            kp = d_ps(kp, ke, "/");
                            kp = d_pu64(kp, ke, davg10);
                            kp = d_ps(kp, ke, "/");
                            kp = d_pu64(kp, ke, snap_al[ci].drop_u3_max);
                            kp = d_ps(kp, ke, "/");
                            kp = d_pu64(kp, ke, snap_al[ci].spike_cnt);
                            kp = d_ps(kp, ke, "/");
                            kp = d_pu64(kp, ke, snap_al[ci].spike_u3_max);
                            kp = d_ps(kp, ke, "/");
                            kp = d_pu64(kp, ke, snap_al[ci].wovf_cnt);
                            n_emitted++;
                        }
                    }
                }

                kp = d_ps(kp, ke, " buf_ms=");
                kp = d_pu64(kp, ke, tot_buf);
                kp = d_ps(kp, ke, " boost_ms=");
                kp = d_pu64(kp, ke, boost_ms);
                kp = d_ps(kp, ke, " hold_ms=");
                kp = d_pu64(kp, ke, hold_rem_ms);
                kp = d_ps(kp, ke, " peers=");
                kp = d_pu64(kp, ke, m_peers);
                *kp = 0;

                sr_coop_diag_emit(COOP_DOM_SYS, S_PEER_5S, COOP_SEV_INFO, 0u, 0u, m_peers, act_ch_cnt, kv,
                                  COOP_PFMT_U32, pl);
            }
        }
    }
}

int sr_coop_diag_export_manual(uint32_t corr_id, const WCHAR *anomalies_dir)
{
    uint64_t qpc = diag_now_qpc_us();
    uint64_t min_qpc = (qpc > COOP_PRE_WINDOW_US) ? (qpc - COOP_PRE_WINDOW_US) : 0ULL;
    const WCHAR *dir = (anomalies_dir && anomalies_dir[0])
                           ? anomalies_dir
                           : (g_sink.get_anomalies_dir ? g_sink.get_anomalies_dir() : NULL);
    sr_coop_diag_emit(COOP_DOM_SYS, E_SYS_SNAPSHOT, COOP_SEV_INFO, 0u, 0u, corr_id, 0u, "manual=CtrlF12",
                      COOP_PFMT_NONE, NULL);
    uint32_t end_seq = __atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE);
    return diag_write_jsonl_slice(dir, "MANUAL_F12", corr_id, min_qpc, end_seq, end_seq);
}

int sr_coop_diag_export_immediate(uint16_t event_id, uint32_t corr_id)
{
    const WCHAR *dir = g_sink.get_anomalies_dir ? g_sink.get_anomalies_dir() : NULL;
    uint32_t end_seq = __atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE);
    uint64_t qpc = diag_now_qpc_us();
    uint64_t min_qpc = (qpc > COOP_PRE_WINDOW_US) ? (qpc - COOP_PRE_WINDOW_US) : 0ULL;
    return diag_write_jsonl_slice(dir, sr_coop_diag_event_name(event_id), corr_id, min_qpc, end_seq, end_seq);
}

void sr_coop_diag_dump_recent_to_handle(HANDLE h_file)
{
    uint32_t end_seq, count, start_seq, s;
    char batch[4096];
    unsigned int blen = 0u;
    DWORD wr = 0;

    if (h_file == INVALID_HANDLE_VALUE) return;
    end_seq = __atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE);
    if (end_seq == 0u) {
        static const char none_msg[] = "(no coop diagnostic events recorded)\r\n";
        WriteFile(h_file, none_msg, (DWORD)(sizeof(none_msg) - 1u), &wr, NULL);
        return;
    }

    count = (end_seq < COOP_DIAG_RING_CAP) ? end_seq : COOP_DIAG_RING_CAP;
    if (count > 200u) count = 200u;
    start_seq = end_seq - count + 1u;

    for (s = start_seq; s <= end_seq; s++) {
        CoopDiagEvent ev;
        char line[256], *p = line, *end = line + sizeof(line) - 2u;
        unsigned int n;
        if (!sr_coop_diag_read_slot(s, &ev)) continue;

        p = d_ps(p, end, "seq=");
        p = d_pu64(p, end, ev.seq);
        p = d_ps(p, end, " qpc_us=");
        p = d_pu64(p, end, ev.qpc_us);
        p = d_ps(p, end, " [");
        p = d_ps(p, end, diag_sev_tag(ev.severity));
        p = d_ps(p, end, "][");
        p = d_ps(p, end, sr_coop_diag_domain_name(ev.domain_bit));
        p = d_ps(p, end, "][");
        p = d_ps(p, end, sr_coop_diag_event_name(ev.event_id));
        p = d_ps(p, end, "] mods=0x");
        p = d_px(p, end, ev.active_mods_mask, 2);
        p = d_ps(p, end, (ev.flags & COOP_EVF_HOST) ? " role=H" : " role=C");
        p = d_ps(p, end, " subj=");
        p = d_pu64(p, end, ev.subject_id);
        p = d_ps(p, end, " aux=");
        p = d_pu64(p, end, ev.aux_id);
        if (ev.payload_fmt == COOP_PFMT_TAG) {
            char tmp[25];
            memcpy(tmp, ev.p.tag, 24u);
            tmp[24] = 0;
            p = d_ps(p, end, " tag=");
            p = d_ps(p, end, tmp);
        } else if (ev.payload_fmt == COOP_PFMT_U32 || ev.payload_fmt == COOP_PFMT_STAT) {
            p = d_ps(p, end, " u0=");
            p = d_pu64(p, end, ev.p.u[0]);
            p = d_ps(p, end, " u1=");
            p = d_pu64(p, end, ev.p.u[1]);
        }
        *p++ = '\r';
        *p++ = '\n';
        n = (unsigned int)(p - line);
        if (blen + n > sizeof(batch)) {
            WriteFile(h_file, batch, blen, &wr, NULL);
            blen = 0u;
        }
        memcpy(batch + blen, line, n);
        blen += n;
    }
    if (blen > 0u) WriteFile(h_file, batch, blen, &wr, NULL);
}

/* ------------------------------------------------------------------ */
/* Atomic Stat Helpers                                                */
/* ------------------------------------------------------------------ */
void sr_coop_diag_stat_rs_send(uint32_t drop_delta, int full_drop)
{
    __atomic_store_n(&network_seen, 1u, __ATOMIC_RELEASE);
    __atomic_fetch_add(&st_rs_send_calls, 1u, __ATOMIC_RELAXED);
    if (drop_delta > 0u) __atomic_fetch_add(&st_rs_udrop_msgs, drop_delta, __ATOMIC_RELAXED);
    if (full_drop) __atomic_fetch_add(&st_rs_udrop_full_ticks, 1u, __ATOMIC_RELAXED);
}

int sr_coop_diag_stat_rs_rate_ch(uintptr_t ch, int32_t eff_rate, uint32_t rtt_x10, int cong_active,
                                 int32_t *out_prev_eff, int *out_was_cong)
{
    ULONGLONG now_ms = GetTickCount64();
    unsigned int i, hit_i = COOP_RS_CH_CAP, free_i = COOP_RS_CH_CAP, oldest_i = 0u;
    ULONGLONG oldest_ms = ~0ULL;
    int existed = 0;

    if (!ch) return 0;

    while (InterlockedCompareExchange(&g_rs_lock, 1, 0) != 0) {
    }
    for (i = 0u; i < COOP_RS_CH_CAP; i++) {
        if (g_rs_ch[i].ch == ch) {
            hit_i = i;
            break;
        }
        if (g_rs_ch[i].ch == 0u && free_i == COOP_RS_CH_CAP) {
            free_i = i;
        }
        if (g_rs_ch[i].last_ms < oldest_ms) {
            oldest_ms = g_rs_ch[i].last_ms;
            oldest_i = i;
        }
    }
    if (hit_i < COOP_RS_CH_CAP) {
        existed = 1;
        if (out_prev_eff) *out_prev_eff = g_rs_ch[hit_i].eff_rate;
        if (out_was_cong) *out_was_cong = g_rs_ch[hit_i].cong_active ? 1 : 0;
    } else {
        hit_i = (free_i < COOP_RS_CH_CAP) ? free_i : oldest_i;
        g_rs_ch[hit_i].ch = ch;
    }
    g_rs_ch[hit_i].eff_rate = eff_rate;
    g_rs_ch[hit_i].rtt_x10 = rtt_x10;
    g_rs_ch[hit_i].cong_active = cong_active ? 1u : 0u;
    g_rs_ch[hit_i].last_ms = now_ms;
    InterlockedExchange(&g_rs_lock, 0);
    return existed;
}

void sr_coop_diag_stat_rs_rate(int new_rate, uint32_t rtt_x10, int cong_active)
{
    (void)sr_coop_diag_stat_rs_rate_ch((uintptr_t)1u, (int32_t)new_rate, rtt_x10, cong_active, NULL, NULL);
}

void sr_coop_diag_stat_repl_pass1(void)
{
    __atomic_fetch_add(&st_repl_pass1_cnt, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&st_repl_send_ticks, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_repl_pass2(int is_dup, int is_starve)
{
    __atomic_fetch_add(&st_repl_pass2_cnt, 1u, __ATOMIC_RELAXED);
    if (is_dup) __atomic_fetch_add(&st_repl_dup_eid_cnt, 1u, __ATOMIC_RELAXED);
    if (is_starve) __atomic_fetch_add(&st_repl_starve_cnt, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_repl_pkt(uint32_t bytes, int is_frag)
{
    __atomic_store_n(&network_seen, 1u, __ATOMIC_RELEASE);
    __atomic_fetch_add(&st_repl_pkt_cnt, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&st_repl_bytes_total, bytes, __ATOMIC_RELAXED);
    if (is_frag) __atomic_fetch_add(&st_repl_frag_cnt, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_tx_cap(uint32_t dv_x100)
{
    if (dv_x100 == UINT32_MAX) {
        __atomic_fetch_add(&st_tx_no_history, 1u, __ATOMIC_RELAXED);
        return;
    }
    __atomic_fetch_add(&st_tx_cap_cnt, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&st_tx_dv_sum_x100, dv_x100, __ATOMIC_RELAXED);
    diag_atomic_max_u32(&st_tx_dv_max_x100, dv_x100);
}

void sr_coop_diag_stat_cargo_bad(void)
{
    __atomic_fetch_add(&st_tx_cargo_bad_cnt, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_sync_apply(uint32_t err_x100, int fling_risk, int teleport, int trailer_flip)
{
    __atomic_store_n(&network_seen, 1u, __ATOMIC_RELEASE);
    __atomic_fetch_add(&st_sync_apply_cnt, 1u, __ATOMIC_RELAXED);
    diag_atomic_max_u32(&st_sync_err_max_x100, err_x100);
    if (fling_risk) __atomic_fetch_add(&st_sync_fling_risk_cnt, 1u, __ATOMIC_RELAXED);
    if (teleport) __atomic_fetch_add(&st_sync_teleport_cnt, 1u, __ATOMIC_RELAXED);
    if (trailer_flip) __atomic_fetch_add(&st_sync_trailer_flips, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_sync_playback(int is_extrap, uint32_t extrap_ms)
{
    if (is_extrap) {
        __atomic_fetch_add(&st_sync_extrap_cnt, 1u, __ATOMIC_RELAXED);
        diag_atomic_max_u32(&st_sync_extrap_max_ms, extrap_ms);
        if (extrap_ms >= 60u) {
            coop_net_note_extrap(extrap_ms);
        }
    } else {
        __atomic_fetch_add(&st_sync_interp_cnt, 1u, __ATOMIC_RELAXED);
    }
}

void sr_coop_diag_stat_mesh_peer_cnt(uint32_t peer_cnt)
{
    __atomic_store_n(&st_mesh_peer_count, peer_cnt, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_mesh_kick(void)
{
    __atomic_fetch_add(&st_mesh_kicks, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_mesh_disconn(void)
{
    __atomic_fetch_add(&st_mesh_disconns, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_repl_5b_hit(void)
{
    __atomic_fetch_add(&st_repl_5b_hits, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_rs_data_err(void)
{
    __atomic_fetch_add(&st_rs_data_err_cnt, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_rs_timeout(void)
{
    __atomic_fetch_add(&st_rs_timeout_cnt, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_rs_alert_ch(uint32_t ch_id, uint32_t ev_code, uint32_t cnt)
{
    if (ev_code == 9u) {
        __atomic_fetch_add(&st_rs_win_ovf_cnt, 1u, __ATOMIC_RELAXED);
        coop_net_note_rs_pressure(ev_code);
    } else if (ev_code == 12u) {
        __atomic_fetch_add(&st_rs_recv_spike_cnt, 1u, __ATOMIC_RELAXED);
        coop_net_note_rs_pressure(ev_code);
    } else if (ev_code == 7u || ev_code == 8u) {
        __atomic_fetch_add(&st_rs_pkt_drop_cnt, 1u, __ATOMIC_RELAXED);
        coop_net_note_rs_pressure(ev_code);
    }
    if (ch_id < COOP_RS_CH_CAP && (ev_code == 7u || ev_code == 8u || ev_code == 9u || ev_code == 12u)) {
        CoopRsAlertChStat *st;
        while (InterlockedCompareExchange(&g_rs_lock, 1, 0) != 0) {
        }
        st = &g_rs_alert_ch[ch_id];
        if (ev_code == 7u || ev_code == 8u) {
            st->drop_cnt++;
            st->drop_u3_sum += cnt;
            if (cnt > st->drop_u3_max) st->drop_u3_max = cnt;
        } else if (ev_code == 12u) {
            st->spike_cnt++;
            if (cnt > st->spike_u3_max) st->spike_u3_max = cnt;
        } else if (ev_code == 9u) {
            st->wovf_cnt++;
        }
        InterlockedExchange(&g_rs_lock, 0);
    }
}

void sr_coop_diag_stat_rs_alert(uint32_t ev_code)
{
    sr_coop_diag_stat_rs_alert_ch(COOP_RS_CH_CAP, ev_code, 0u);
}

void sr_coop_diag_stat_mq1_skip(uint32_t delta)
{
    if (delta > 0u) {
        __atomic_fetch_add(&st_rs_mq1_skip_cnt, delta, __ATOMIC_RELAXED);
    }
}

uint32_t sr_coop_diag_smooth_rtt_at(ULONGLONG now_ms)
{
    uint32_t max_rtt10 = 0u;
    unsigned int ci;
    while (InterlockedCompareExchange(&g_rs_lock, 1, 0) != 0) {
    }
    for (ci = 0u; ci < COOP_RS_CH_CAP; ci++) {
        if (g_rs_ch[ci].ch != 0u && now_ms <= g_rs_ch[ci].last_ms + COOP_RS_CH_STALE_MS) {
            if (g_rs_ch[ci].rtt_x10 > max_rtt10) max_rtt10 = g_rs_ch[ci].rtt_x10;
        }
    }
    InterlockedExchange(&g_rs_lock, 0);
    return max_rtt10 / 10u;
}

uint32_t sr_coop_diag_get_smooth_rtt_ms(void)
{
    return sr_coop_diag_smooth_rtt_at(GetTickCount64());
}

void sr_coop_diag_stat_rx_unpack_fail(void)
{
    __atomic_fetch_add(&st_rx_unpack_fail_cnt, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_stat_rx_cargo_bad(void)
{
    __atomic_fetch_add(&st_rx_cargo_bad_cnt, 1u, __ATOMIC_RELAXED);
}

void sr_coop_diag_note_hitch(uint32_t source_id, uint32_t gap_ms, uint32_t dt_ms)
{
    ULONGLONG now_ms;
    uint32_t bkt = (source_id == 0u) ? 0u : 1u;

    /* A missing player snapshot is not evidence of a network stall.
       The independent send loop and ownership sweep still protect actual stalls. */
    if (source_id == 1u && gap_ms >= 1000u) {
        coop_own_note_hitch(gap_ms);
    }
    if (!__atomic_load_n(&g_cfg.diag_enabled, __ATOMIC_RELAXED)) return;
    if (gap_ms < 250u) return;

    __atomic_fetch_add(&st_hitch_cnt, 1u, __ATOMIC_RELAXED);
    diag_atomic_max_u32(&st_hitch_max_ms, gap_ms);

    now_ms = GetTickCount64();
    if (st_hitch_emit_ts[bkt] != 0ULL && now_ms < st_hitch_emit_ts[bkt] + 1000ULL) return;
    st_hitch_emit_ts[bkt] = now_ms;

    {
        uint8_t sev = (gap_ms >= 1000u) ? COOP_SEV_ANOM : COOP_SEV_WARN;
        if (sr_coop_diag_should_record(COOP_DOM_SYS, sev)) {
            uint32_t pl[6] = { source_id, gap_ms, dt_ms, 0u, 0u, 0u };
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            kp = d_ps(kp, ke, "src=");
            kp = d_ps(kp, ke, (source_id == 0u) ? "MAIN_PHYS" : "RS_LOOP");
            kp = d_ps(kp, ke, " gap_ms=");
            kp = d_pu64(kp, ke, gap_ms);
            kp = d_ps(kp, ke, " dt_ms=");
            kp = d_pu64(kp, ke, dt_ms);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_SYS, E_SYS_FRAME_HITCH, sev, 0u, 0u, source_id, gap_ms, kv, COOP_PFMT_U32, pl);
        }
    }
}

void sr_coop_diag_own_transfer_start(uint64_t eid, uint32_t target_peer, int is_yield)
{
    ULONGLONG now_ms = GetTickCount64();
    unsigned int i, free_i = COOP_OWN_INFLIGHT_CAP, oldest_i = 0u;
    ULONGLONG oldest_ms = ~0ULL;

    __atomic_fetch_add(&st_own_tx_cnt, 1u, __ATOMIC_RELAXED);

    while (InterlockedCompareExchange(&g_own_lock, 1, 0) != 0) {
    }
    for (i = 0u; i < COOP_OWN_INFLIGHT_CAP; i++) {
        if (g_own_inflight[i].active && g_own_inflight[i].eid == eid) {
            free_i = i;
            break;
        }
        if (!g_own_inflight[i].active && free_i == COOP_OWN_INFLIGHT_CAP) {
            free_i = i;
        }
        if (g_own_inflight[i].start_ms < oldest_ms) {
            oldest_ms = g_own_inflight[i].start_ms;
            oldest_i = i;
        }
    }
    if (free_i == COOP_OWN_INFLIGHT_CAP) free_i = oldest_i;
    g_own_inflight[free_i].eid = eid;
    g_own_inflight[free_i].start_ms = now_ms;
    g_own_inflight[free_i].target_peer = target_peer;
    g_own_inflight[free_i].active = 1u;
    g_own_inflight[free_i].is_yield = is_yield ? 1u : 0u;
    g_own_inflight[free_i].deadlock_reported = 0u;
    InterlockedExchange(&g_own_lock, 0);

    if (sr_coop_diag_should_record(COOP_DOM_OWN, COOP_SEV_INFO)) {
        char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
        uint32_t pl[6] = {
            (uint32_t)(eid & 0xFFFFFFFFu), (uint32_t)(eid >> 32), target_peer, (uint32_t)(is_yield ? 1u : 0u), 0u, 0u
        };
        kp = d_ps(kp, ke, "eid=");
        kp = d_pu64(kp, ke, eid);
        kp = d_ps(kp, ke, " peer=");
        kp = d_pu64(kp, ke, target_peer);
        kp = d_ps(kp, ke, " yield=");
        kp = d_pu64(kp, ke, (uint64_t)(is_yield ? 1u : 0u));
        *kp = 0;
        sr_coop_diag_emit(COOP_DOM_OWN, E_OWN_TRANSFER_START, COOP_SEV_INFO, 0u, 0u, (uint32_t)eid, target_peer, kv,
                          COOP_PFMT_U32, pl);
    }
}

void sr_coop_diag_own_ack(uint64_t eid)
{
    ULONGLONG now_ms = GetTickCount64();
    unsigned int i;
    int found = 0;
    uint32_t held_ms = 0u, peer = 0u;

    __atomic_fetch_add(&st_own_ack_cnt, 1u, __ATOMIC_RELAXED);

    while (InterlockedCompareExchange(&g_own_lock, 1, 0) != 0) {
    }
    for (i = 0u; i < COOP_OWN_INFLIGHT_CAP; i++) {
        if (g_own_inflight[i].active && g_own_inflight[i].eid == eid) {
            held_ms = (now_ms >= g_own_inflight[i].start_ms) ? (uint32_t)(now_ms - g_own_inflight[i].start_ms) : 0u;
            peer = g_own_inflight[i].target_peer;
            g_own_inflight[i].active = 0u;
            found = 1;
            break;
        }
    }
    InterlockedExchange(&g_own_lock, 0);

    if (found) {
        if (held_ms >= 500u && sr_coop_diag_should_record(COOP_DOM_OWN, COOP_SEV_WARN)) {
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { (uint32_t)(eid & 0xFFFFFFFFu), (uint32_t)(eid >> 32), peer, held_ms, 0u, 0u };
            kp = d_ps(kp, ke, "eid=");
            kp = d_pu64(kp, ke, eid);
            kp = d_ps(kp, ke, " peer=");
            kp = d_pu64(kp, ke, peer);
            kp = d_ps(kp, ke, " held_ms=");
            kp = d_pu64(kp, ke, held_ms);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_OWN, E_OWN_TRANSFER_HOLD, COOP_SEV_WARN, COOP_EVF_KNOWN_BUG, 0u, (uint32_t)eid,
                              held_ms, kv, COOP_PFMT_U32, pl);
        } else if (sr_coop_diag_should_record(COOP_DOM_OWN, COOP_SEV_INFO)) {
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { (uint32_t)(eid & 0xFFFFFFFFu), (uint32_t)(eid >> 32), peer, held_ms, 0u, 0u };
            kp = d_ps(kp, ke, "eid=");
            kp = d_pu64(kp, ke, eid);
            kp = d_ps(kp, ke, " peer=");
            kp = d_pu64(kp, ke, peer);
            kp = d_ps(kp, ke, " held_ms=");
            kp = d_pu64(kp, ke, held_ms);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_OWN, E_OWN_ACK_CLEAR, COOP_SEV_INFO, 0u, 0u, (uint32_t)eid, held_ms, kv,
                              COOP_PFMT_U32, pl);
        }
    }
}

void sr_coop_diag_own_disconnect(uint32_t peer_id, uint64_t pending_eid, uint8_t transfer_state)
{
    unsigned int i, inflight_hits = 0u;
    uint64_t hit_eid = pending_eid;

    while (InterlockedCompareExchange(&g_own_lock, 1, 0) != 0) {
    }
    for (i = 0u; i < COOP_OWN_INFLIGHT_CAP; i++) {
        if (!g_own_inflight[i].active) continue;
        if ((pending_eid != 0ULL && g_own_inflight[i].eid == pending_eid) || g_own_inflight[i].target_peer == peer_id) {
            if (!hit_eid) hit_eid = g_own_inflight[i].eid;
            inflight_hits++;
        }
    }
    InterlockedExchange(&g_own_lock, 0);

    if ((pending_eid != 0ULL || transfer_state != 0u || inflight_hits > 0u) &&
        sr_coop_diag_should_record(COOP_DOM_OWN, COOP_SEV_ANOM)) {
        char kv[128], *kp = kv, *ke = kv + sizeof(kv) - 1u;
        uint32_t pl[6] = { peer_id,
                           (uint32_t)(hit_eid & 0xFFFFFFFFu),
                           (uint32_t)(hit_eid >> 32),
                           (uint32_t)transfer_state,
                           inflight_hits,
                           0u };
        kp = d_ps(kp, ke, "disc_peer=");
        kp = d_pu64(kp, ke, peer_id);
        kp = d_ps(kp, ke, " eid=");
        kp = d_pu64(kp, ke, hit_eid);
        kp = d_ps(kp, ke, " state=");
        kp = d_pu64(kp, ke, transfer_state);
        kp = d_ps(kp, ke, " inflight=");
        kp = d_pu64(kp, ke, inflight_hits);
        *kp = 0;
        sr_coop_diag_emit(COOP_DOM_OWN, E_OWN_TRANSFER_HOLD, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u, peer_id,
                          (uint32_t)hit_eid, kv, COOP_PFMT_U32, pl);
    }
}

void sr_coop_diag_own_switch(uint64_t eid, uint32_t is_remote)
{
    ULONGLONG now_ms = GetTickCount64();
    unsigned int i, free_i = COOP_OWN_PP_CAP, oldest_i = 0u;
    ULONGLONG oldest_ms = ~0ULL;
    uint32_t sw_count = 1u;
    int emit_pp = 0;
    uint8_t rem = is_remote ? 1u : 0u;

    __atomic_fetch_add(&st_own_sw_cnt, 1u, __ATOMIC_RELAXED);

    while (InterlockedCompareExchange(&g_own_lock, 1, 0) != 0) {
    }
    for (i = 0u; i < COOP_OWN_PP_CAP; i++) {
        if (g_own_pp[i].eid == eid && g_own_pp[i].count > 0u) {
            free_i = i;
            break;
        }
        if (g_own_pp[i].count == 0u && free_i == COOP_OWN_PP_CAP) {
            free_i = i;
        }
        if (g_own_pp[i].window_start_ms < oldest_ms) {
            oldest_ms = g_own_pp[i].window_start_ms;
            oldest_i = i;
        }
    }
    if (free_i == COOP_OWN_PP_CAP) free_i = oldest_i;

    if (g_own_pp[free_i].eid != eid || g_own_pp[free_i].count == 0u ||
        now_ms > g_own_pp[free_i].window_start_ms + COOP_OWN_PP_WINDOW_MS) {
        g_own_pp[free_i].eid = eid;
        g_own_pp[free_i].window_start_ms = now_ms;
        g_own_pp[free_i].count = 1u;
        g_own_pp[free_i].last_remote = rem;
        g_own_pp[free_i].pp_reported = 0u;
        sw_count = 1u;
    } else if (g_own_pp[free_i].last_remote != rem) {
        g_own_pp[free_i].count++;
        g_own_pp[free_i].last_remote = rem;
        sw_count = g_own_pp[free_i].count;
        if (sw_count >= 4u && !g_own_pp[free_i].pp_reported) {
            g_own_pp[free_i].pp_reported = 1u;
            emit_pp = 1;
        }
    } else {
        sw_count = g_own_pp[free_i].count;
    }
    InterlockedExchange(&g_own_lock, 0);

    if (sw_count <= 4u && sr_coop_diag_should_record(COOP_DOM_OWN, COOP_SEV_INFO)) {
        char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
        uint32_t pl[6] = { (uint32_t)(eid & 0xFFFFFFFFu), (uint32_t)(eid >> 32), (uint32_t)rem, sw_count, 0u, 0u };
        kp = d_ps(kp, ke, "eid=");
        kp = d_pu64(kp, ke, eid);
        kp = d_ps(kp, ke, " remote=");
        kp = d_pu64(kp, ke, rem);
        kp = d_ps(kp, ke, " sw=");
        kp = d_pu64(kp, ke, sw_count);
        *kp = 0;
        sr_coop_diag_emit(COOP_DOM_OWN, E_OWN_SWITCH_2B, COOP_SEV_INFO, 0u, 0u, (uint32_t)eid, (uint32_t)rem, kv,
                          COOP_PFMT_U32, pl);
    }

    if (emit_pp) {
        __atomic_fetch_add(&st_own_pp_cnt, 1u, __ATOMIC_RELAXED);
        if (sr_coop_diag_should_record(COOP_DOM_OWN, COOP_SEV_ANOM)) {
            char kv[96], *kp = kv, *ke = kv + sizeof(kv) - 1u;
            uint32_t pl[6] = { (uint32_t)(eid & 0xFFFFFFFFu), (uint32_t)(eid >> 32), sw_count, (uint32_t)rem, 0u, 0u };
            kp = d_ps(kp, ke, "eid=");
            kp = d_pu64(kp, ke, eid);
            kp = d_ps(kp, ke, " flips=");
            kp = d_pu64(kp, ke, sw_count);
            kp = d_ps(kp, ke, " remote=");
            kp = d_pu64(kp, ke, rem);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_OWN, E_OWN_PINGPONG_2B, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u, (uint32_t)eid,
                              sw_count, kv, COOP_PFMT_U32, pl);
        }
    }
}

void sr_coop_diag_stat_wheel_wake(uint64_t truck_id, int widx, float omega)
{
    int32_t omega_x1000 = (int32_t)(omega * 1000.0f);
    __atomic_fetch_add(&st_wheel_wake_cnt, 1u, __ATOMIC_RELAXED);
    if (fabsf(omega) < 0.05f) {
        __atomic_fetch_add(&st_wheel_idle_wake_cnt, 1u, __ATOMIC_RELAXED);
        __atomic_store_n(&st_wheel_last_truck, (uint32_t)truck_id, __ATOMIC_RELAXED);
        __atomic_store_n(&st_wheel_last_widx, (uint32_t)(widx >= 0 ? widx : 0), __ATOMIC_RELAXED);
        __atomic_store_n(&st_wheel_last_omega_x1000, omega_x1000, __ATOMIC_RELAXED);
    }
}

uint32_t sr_coop_diag_get_write_seq(void)
{
    return __atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE);
}
