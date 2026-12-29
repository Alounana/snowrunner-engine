#include "coop_internal.h"

/* ------------------------------------------------------------------ */
/* TimeSync jitter/slew & per-client send throttle / Pass1 dedup      */
/* ------------------------------------------------------------------ */
typedef struct {
    void *key;
    uint32_t gen;
    int32_t ema_base;
    double ema_off;
    double jitter_env;
    ULONGLONG last_rx_ms;
    float slew_frac;
    int outlier_cnt;
    int inited;
} CoopTsSlot;

typedef struct {
    uint64_t *data;
    int32_t size;
    int32_t cap;
} CoopDefArr;

typedef struct {
    void *client;
    uint32_t last_send_ms;
    uint32_t last_check_ms;
    uint32_t last_refill_ms;
    uint32_t send_acc;
    int32_t p1_bits;
    int32_t p2_bits;
    CoopDefArr def_arr;
    void *last_rep_mgr;
    uint64_t send_serial;
    int used;
} CoopSendSlot;

/* Reserve headroom for overlapping old/new peer objects during reconnects. */
#define COOP_PEER_SLOTS 64u
static CoopTsSlot g_coop_ts_slots[COOP_PEER_SLOTS];
/* Separate reconnect headroom from TimeSync. At saturation, confine churn
   to the final slot instead of evicting the next peer on every sweep. */
#define COOP_SEND_SLOTS (COOP_PEER_SLOTS + 16u)
static CoopSendSlot g_coop_send_slots[COOP_SEND_SLOTS];
static unsigned int g_coop_ts_evict = 0;
static volatile LONG g_coop_ts_lock = 0;
static volatile LONG g_coop_send_lock = 0;

/* Weak-network adaptive playback buffer state (protected by g_coop_ts_lock; atomic mirror read by COOPCAVE_DELAY_UP) */
#define COOP_BUF_HOLD_MS 8000ULL
#define COOP_BUF_LOSS_BOOST_CAP 90.0
volatile uint32_t g_coop_eff_upstream_delay_ms = 0u;
static double g_coop_buf_slew_ms = 0.0;
static uint32_t g_coop_buf_target_up_ms = 0u;
static ULONGLONG g_coop_buf_last_tick_ms = 0ULL;
static ULONGLONG g_coop_buf_hold_until_ms = 0ULL;
static double g_coop_buf_loss_boost_ms = 0.0;
static ULONGLONG g_coop_buf_last_drop_boost_ms = 0ULL;
static ULONGLONG g_coop_buf_last_spike_boost_ms = 0ULL;
static ULONGLONG g_coop_buf_last_extrap_boost_ms = 0ULL;
static double g_coop_buf_last_max_jit = 0.0;

/* Weak-network adaptive send-rate downshift state */
static volatile uint64_t g_coop_rs_ovf_last_ms = 0ULL;
static volatile uint64_t g_coop_rs_drop_last_ms = 0ULL;
static volatile uint32_t g_coop_eff_send_hz = 0u;
static ULONGLONG g_coop_send_eval_ms = 0ULL;

/* #3B Pass 1 / Pass 2 replication deduplication snapshot */
void *g_repl_p1_rep_mgr = NULL;
void *g_repl_p1_client = NULL;
uint64_t g_repl_p1_eids[COOP_REPL_P1_CAP];
volatile uint32_t g_repl_p1_cnt = 0u;

/* #1D Redstone MQ1 zero-progress spin guard per Channel* */
/* Keep the last slot for retries without a prior observation. A miss during a
   retry sweep must not evict the next channel's first-packet fingerprint. */
#define COOP_MQ1_GATE_CAP 64u
typedef struct {
    void *ch;
    uintptr_t head_node;
    int32_t tail_seq;
    int32_t head_seq;
    uint32_t next_ms;
    uintptr_t first_sendable;
    uint32_t sendable_cnt;
    int valid;
} CoopMq1GateSlot;
static CoopMq1GateSlot g_coop_mq1_gate[COOP_MQ1_GATE_CAP + 1u];
static unsigned int g_coop_mq1_gate_evict = 0u;
static volatile LONG g_coop_mq1_gate_lock = 0;
static ULONGLONG g_coop_1d_warn_ms = 0ULL;

uint32_t coop_auto_buffer_compute_target_up_ex(double max_jitter_ms, uint32_t smooth_rtt_ms, uint32_t loss_boost_ms)
{
    int down_ms = g_on[G_COOP_SYNC] ? g_coop_interp_delay_ms : 33;
    int base_up = (g_coop_upstream_delay_ms > 0) ? g_coop_upstream_delay_ms : 0;
    int base_total, max_total, want_up;
    double want_jitter, want_rtt, want_total;

    if (!g_on[G_COOP_NET] || !g_coop_auto_buffer) return (uint32_t)base_up;

    base_total = base_up + down_ms;
    max_total = (g_coop_auto_buffer_max_ms > base_total) ? g_coop_auto_buffer_max_ms : base_total;

    if (!isfinite(max_jitter_ms) || max_jitter_ms < 0.0) max_jitter_ms = 0.0;
    if (max_jitter_ms > 250.0) max_jitter_ms = 250.0;

    want_jitter = 35.0 + 2.2 * max_jitter_ms;
    want_rtt = (smooth_rtt_ms > 120u) ? (35.0 + (double)(smooth_rtt_ms - 120u) * 0.22) : 0.0;

    want_total = (double)base_total;
    if (want_jitter > want_total) want_total = want_jitter;
    if (want_rtt > want_total) want_total = want_rtt;
    if (loss_boost_ms > 0u) want_total += (double)loss_boost_ms;
    if (want_total > (double)max_total) want_total = (double)max_total;

    want_up = (int)(want_total + 0.5) - down_ms;
    if (want_up < base_up) want_up = base_up;
    if (want_up > 300) want_up = 300;
    return (uint32_t)want_up;
}

uint32_t coop_auto_buffer_compute_target_up(double max_jitter_ms, uint32_t smooth_rtt_ms)
{
    return coop_auto_buffer_compute_target_up_ex(max_jitter_ms, smooth_rtt_ms, 0u);
}

static void coop_buf_recompute_target_locked(ULONGLONG now_ms)
{
    uint32_t boost_i = (g_coop_buf_loss_boost_ms > 0.0) ? (uint32_t)(g_coop_buf_loss_boost_ms + 0.5) : 0u;
    uint32_t next_tgt =
        coop_auto_buffer_compute_target_up_ex(g_coop_buf_last_max_jit, sr_coop_diag_smooth_rtt_at(now_ms), boost_i);
    uint32_t cur_slew = (g_coop_buf_slew_ms > 0.0) ? (uint32_t)(g_coop_buf_slew_ms + 0.5) : 0u;
    g_coop_buf_target_up_ms = next_tgt;
    if (next_tgt > cur_slew && now_ms > 0ULL && now_ms + COOP_BUF_HOLD_MS > g_coop_buf_hold_until_ms) {
        g_coop_buf_hold_until_ms = now_ms + COOP_BUF_HOLD_MS;
    }
}

void coop_auto_buffer_sync_cfg(void)
{
    int down_ms = g_on[G_COOP_SYNC] ? g_coop_interp_delay_ms : 33;
    int base_up = (g_coop_upstream_delay_ms > 0) ? g_coop_upstream_delay_ms : 0;

    spin_lock_acquire(&g_coop_ts_lock);
    if (!g_on[G_COOP_NET] || !g_coop_auto_buffer) {
        g_coop_buf_target_up_ms = (uint32_t)base_up;
        g_coop_buf_slew_ms = (double)base_up;
        g_coop_buf_hold_until_ms = 0ULL;
        g_coop_buf_loss_boost_ms = 0.0;
        g_coop_buf_last_drop_boost_ms = 0ULL;
        g_coop_buf_last_spike_boost_ms = 0ULL;
        g_coop_buf_last_extrap_boost_ms = 0ULL;
        g_coop_buf_last_max_jit = 0.0;
        __atomic_store_n(&g_coop_eff_upstream_delay_ms, (uint32_t)base_up, __ATOMIC_RELEASE);
    } else {
        int max_total =
            (g_coop_auto_buffer_max_ms > base_up + down_ms) ? g_coop_auto_buffer_max_ms : (base_up + down_ms);
        int max_up = max_total - down_ms;
        int eff_i;
        if (max_up < base_up) max_up = base_up;
        if (max_up > 300) max_up = 300;
        if (g_coop_buf_target_up_ms < (uint32_t)base_up) g_coop_buf_target_up_ms = (uint32_t)base_up;
        if (g_coop_buf_target_up_ms > (uint32_t)max_up) g_coop_buf_target_up_ms = (uint32_t)max_up;
        if (g_coop_buf_slew_ms < (double)base_up) g_coop_buf_slew_ms = (double)base_up;
        if (g_coop_buf_slew_ms > (double)max_up) g_coop_buf_slew_ms = (double)max_up;
        eff_i = (int)(g_coop_buf_slew_ms + 0.5);
        if (eff_i < base_up) eff_i = base_up;
        if (eff_i > max_up) eff_i = max_up;
        __atomic_store_n(&g_coop_eff_upstream_delay_ms, (uint32_t)eff_i, __ATOMIC_RELEASE);
    }
    spin_lock_release(&g_coop_ts_lock);
    __atomic_store_n(&g_coop_eff_send_hz, (g_coop_send_rate_hz > 0) ? (uint32_t)g_coop_send_rate_hz : 0u,
                     __ATOMIC_RELAXED);
}

void coop_net_note_rs_pressure_at(uint32_t ev_code, ULONGLONG now_ms)
{
    if (ev_code == 9u) {
        __atomic_store_n(&g_coop_rs_ovf_last_ms, (uint64_t)now_ms, __ATOMIC_RELAXED);
    } else if (ev_code == 7u || ev_code == 8u) {
        __atomic_store_n(&g_coop_rs_drop_last_ms, (uint64_t)now_ms, __ATOMIC_RELAXED);
    }
    if (!g_on[G_COOP_NET] || !g_coop_auto_buffer) return;
    if (ev_code == 7u || ev_code == 8u || ev_code == 9u || ev_code == 12u) {
        spin_lock_acquire(&g_coop_ts_lock);
        if (ev_code == 12u) {
            if (g_coop_buf_last_spike_boost_ms == 0ULL || now_ms >= g_coop_buf_last_spike_boost_ms + 1000ULL) {
                g_coop_buf_loss_boost_ms += 15.0;
                if (g_coop_buf_loss_boost_ms > COOP_BUF_LOSS_BOOST_CAP) {
                    g_coop_buf_loss_boost_ms = COOP_BUF_LOSS_BOOST_CAP;
                }
                g_coop_buf_last_spike_boost_ms = now_ms;
                if (now_ms + COOP_BUF_HOLD_MS > g_coop_buf_hold_until_ms) {
                    g_coop_buf_hold_until_ms = now_ms + COOP_BUF_HOLD_MS;
                }
                coop_buf_recompute_target_locked(now_ms);
            }
        } else {
            if (g_coop_buf_last_drop_boost_ms == 0ULL || now_ms >= g_coop_buf_last_drop_boost_ms + 500ULL) {
                g_coop_buf_loss_boost_ms += 25.0;
                if (g_coop_buf_loss_boost_ms > COOP_BUF_LOSS_BOOST_CAP) {
                    g_coop_buf_loss_boost_ms = COOP_BUF_LOSS_BOOST_CAP;
                }
                g_coop_buf_last_drop_boost_ms = now_ms;
                if (now_ms + COOP_BUF_HOLD_MS > g_coop_buf_hold_until_ms) {
                    g_coop_buf_hold_until_ms = now_ms + COOP_BUF_HOLD_MS;
                }
                coop_buf_recompute_target_locked(now_ms);
            }
        }
        spin_lock_release(&g_coop_ts_lock);
    }
}

void coop_net_note_rs_pressure(uint32_t ev_code)
{
    coop_net_note_rs_pressure_at(ev_code, GetTickCount64());
}

void coop_net_note_extrap_at(uint32_t extrap_ms, ULONGLONG now_ms)
{
    if (extrap_ms < 60u || !g_on[G_COOP_NET] || !g_coop_auto_buffer) return;
    spin_lock_acquire(&g_coop_ts_lock);
    if (g_coop_buf_last_extrap_boost_ms == 0ULL || now_ms >= g_coop_buf_last_extrap_boost_ms + 1000ULL) {
        g_coop_buf_loss_boost_ms += 20.0;
        if (g_coop_buf_loss_boost_ms > COOP_BUF_LOSS_BOOST_CAP) {
            g_coop_buf_loss_boost_ms = COOP_BUF_LOSS_BOOST_CAP;
        }
        g_coop_buf_last_extrap_boost_ms = now_ms;
        if (now_ms + COOP_BUF_HOLD_MS > g_coop_buf_hold_until_ms) {
            g_coop_buf_hold_until_ms = now_ms + COOP_BUF_HOLD_MS;
        }
        coop_buf_recompute_target_locked(now_ms);
    }
    spin_lock_release(&g_coop_ts_lock);
}

void coop_net_note_extrap(uint32_t extrap_ms)
{
    coop_net_note_extrap_at(extrap_ms, GetTickCount64());
}

void coop_net_get_buf_diag(ULONGLONG now_ms, uint32_t *out_boost_ms, uint32_t *out_hold_rem_ms)
{
    uint32_t boost_ms = 0u, hold_rem = 0u;
    spin_lock_acquire(&g_coop_ts_lock);
    if (g_coop_buf_loss_boost_ms > 0.0) {
        boost_ms = (uint32_t)(g_coop_buf_loss_boost_ms + 0.5);
    }
    if (g_coop_buf_hold_until_ms > now_ms) {
        ULONGLONG rem = g_coop_buf_hold_until_ms - now_ms;
        hold_rem = (rem > 60000ULL) ? 60000u : (uint32_t)rem;
    }
    spin_lock_release(&g_coop_ts_lock);
    if (out_boost_ms) *out_boost_ms = boost_ms;
    if (out_hold_rem_ms) *out_hold_rem_ms = hold_rem;
}

uint32_t coop_compute_eff_send_hz(uint32_t cfg_hz, uint32_t smooth_rtt_ms, uint32_t pressure_lvl)
{
    uint32_t rtt_cap, pres_cap, eff;
    if (cfg_hz == 0u || cfg_hz <= 20u || !g_coop_auto_buffer) return cfg_hz;

    rtt_cap = cfg_hz;
    if (smooth_rtt_ms >= 420u) {
        rtt_cap = 20u;
    } else if (smooth_rtt_ms > 180u) {
        rtt_cap = 20u + ((cfg_hz - 20u) * (420u - smooth_rtt_ms)) / 240u;
    }

    pres_cap = cfg_hz;
    if (pressure_lvl >= 2u) {
        pres_cap = 20u;
    } else if (pressure_lvl == 1u) {
        pres_cap = (cfg_hz > 30u) ? 30u : cfg_hz;
    }

    eff = (rtt_cap < pres_cap) ? rtt_cap : pres_cap;
    if (eff < 20u) eff = 20u;
    if (eff > cfg_hz) eff = cfg_hz;
    return eff;
}

uint32_t coop_get_eff_send_hz(void)
{
    uint32_t cur;
    if (!(sr_coop_diag_get_mods_mask() & COOP_MOD_BIT_COOPNETFIX) || g_coop_send_rate_hz <= 0) return 0u;
    cur = __atomic_load_n(&g_coop_eff_send_hz, __ATOMIC_RELAXED);
    return (cur > 0u) ? cur : (uint32_t)g_coop_send_rate_hz;
}

static void coop_auto_buffer_step_locked(uint32_t dt_ms, ULONGLONG now_ms)
{
    double target, diff, max_up, max_dn;
    int up_i;

    if (dt_ms > 200u) dt_ms = 200u;
    if (now_ms >= g_coop_buf_hold_until_ms && g_coop_buf_loss_boost_ms > 0.0) {
        g_coop_buf_loss_boost_ms -= 0.010 * (double)dt_ms;
        if (g_coop_buf_loss_boost_ms < 0.0) g_coop_buf_loss_boost_ms = 0.0;
        coop_buf_recompute_target_locked(now_ms);
    }
    target = (double)g_coop_buf_target_up_ms;
    diff = target - g_coop_buf_slew_ms;
    if (diff > 0.0) {
        max_up = 0.08 * (double)dt_ms;
        if (diff > max_up)
            g_coop_buf_slew_ms += max_up;
        else
            g_coop_buf_slew_ms = target;
        if (now_ms > 0ULL && now_ms + COOP_BUF_HOLD_MS > g_coop_buf_hold_until_ms) {
            g_coop_buf_hold_until_ms = now_ms + COOP_BUF_HOLD_MS;
        }
    } else if (diff < 0.0 && now_ms >= g_coop_buf_hold_until_ms) {
        max_dn = 0.008 * (double)dt_ms;
        if (-diff > max_dn)
            g_coop_buf_slew_ms -= max_dn;
        else
            g_coop_buf_slew_ms = target;
    }

    up_i = (int)(g_coop_buf_slew_ms + 0.5);
    if (up_i < 0) up_i = 0;
    if (up_i > 300) up_i = 300;
    __atomic_store_n(&g_coop_eff_upstream_delay_ms, (uint32_t)up_i, __ATOMIC_RELEASE);
}

void coop_auto_buffer_step_at(uint32_t dt_ms, ULONGLONG now_ms)
{
    if (!g_on[G_COOP_NET] || !g_coop_auto_buffer) {
        coop_auto_buffer_sync_cfg();
        return;
    }
    spin_lock_acquire(&g_coop_ts_lock);
    coop_auto_buffer_step_locked(dt_ms, now_ms);
    spin_lock_release(&g_coop_ts_lock);
}

void coop_auto_buffer_step(uint32_t dt_ms)
{
    coop_auto_buffer_step_at(dt_ms, GetTickCount64());
}

uint32_t coop_get_eff_total_buffer_ms(void)
{
    uint16_t mods = sr_coop_diag_get_mods_mask();
    if (!(mods & (COOP_MOD_BIT_COOPNETFIX | COOP_MOD_BIT_COOPSYNCFIX))) return 0u;
    uint32_t up =
        (mods & COOP_MOD_BIT_COOPNETFIX) ? __atomic_load_n(&g_coop_eff_upstream_delay_ms, __ATOMIC_RELAXED) : 33u;
    uint32_t down = (uint32_t)((mods & COOP_MOD_BIT_COOPSYNCFIX) ? g_coop_interp_delay_ms : 33);
    return up + down;
}

void coop_net_hooks_reset(void)
{
    memset(g_coop_ts_slots, 0, sizeof(g_coop_ts_slots));
    memset(g_coop_send_slots, 0, sizeof(g_coop_send_slots));
    g_coop_ts_evict = 0;
    g_coop_ts_lock = 0;
    g_coop_send_lock = 0;
    g_coop_buf_target_up_ms = 0u;
    g_coop_buf_slew_ms = 0.0;
    g_coop_buf_last_tick_ms = 0ULL;
    g_coop_buf_hold_until_ms = 0ULL;
    g_coop_buf_loss_boost_ms = 0.0;
    g_coop_buf_last_drop_boost_ms = 0ULL;
    g_coop_buf_last_spike_boost_ms = 0ULL;
    g_coop_buf_last_extrap_boost_ms = 0ULL;
    g_coop_buf_last_max_jit = 0.0;
    __atomic_store_n(&g_coop_rs_ovf_last_ms, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_coop_rs_drop_last_ms, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_coop_eff_send_hz, 0u, __ATOMIC_RELAXED);
    g_coop_send_eval_ms = 0ULL;
    coop_auto_buffer_sync_cfg();

    g_repl_p1_rep_mgr = NULL;
    g_repl_p1_client = NULL;
    memset(g_repl_p1_eids, 0, sizeof(g_repl_p1_eids));
    g_repl_p1_cnt = 0u;

    memset(g_coop_mq1_gate, 0, sizeof(g_coop_mq1_gate));
    g_coop_mq1_gate_evict = 0u;
    g_coop_mq1_gate_lock = 0;
    g_coop_1d_warn_ms = 0ULL;
}

static CoopTsSlot *coop_ts_find_or_alloc(void *key, uint32_t gen)
{
    CoopTsSlot *free_slot = NULL, *dst;
    unsigned int i;
    for (i = 0; i < COOP_PEER_SLOTS; i++) {
        if (g_coop_ts_slots[i].inited && g_coop_ts_slots[i].key == key) return &g_coop_ts_slots[i];
        if (!g_coop_ts_slots[i].inited && !free_slot) free_slot = &g_coop_ts_slots[i];
    }
    dst = free_slot ? free_slot : &g_coop_ts_slots[(g_coop_ts_evict++) % COOP_PEER_SLOTS];
    dst->key = key;
    dst->gen = gen;
    dst->ema_base = 0;
    dst->ema_off = 0.0;
    dst->jitter_env = 0.0;
    dst->last_rx_ms = 0ULL;
    dst->slew_frac = 0.0f;
    dst->outlier_cnt = 0;
    dst->inited = 0;
    return dst;
}

static void coop_timesync_recv_hook_impl(void *ts_mgr, uint64_t peer_handle, uint32_t remote_ts)
{
    uintptr_t beg, end;
    uint32_t idx, gen, local_ms;
    uint32_t *entry;
    unsigned char *v6;
    int32_t sample;
    CoopTsSlot *slot;

    if (!ptr_ok((uintptr_t)ts_mgr)) return;
    beg = *(const uintptr_t *)ts_mgr;
    end = *(const uintptr_t *)((const unsigned char *)ts_mgr + 8);
    idx = (uint32_t)peer_handle;
    gen = (uint32_t)(peer_handle >> 32);
    if (!ptr_ok(beg) || end <= beg || ((end - beg) / 20u) <= (uint64_t)idx) return;
    entry = (uint32_t *)(beg + 20u * (uint64_t)idx);
    if (!ptr_ok((uintptr_t)entry) || entry[0] != gen || entry[0] == 0u) return;
    v6 = (unsigned char *)(entry + 1);
    local_ms = *(const uint32_t *)((const unsigned char *)ts_mgr + 24);
    if (local_ms == 0u) return;
    sample = (int32_t)(remote_ts - local_ms);

    if (v6[0] == 0u) {
        spin_lock_acquire(&g_coop_ts_lock);
        if (v6[0] == 0u) {
            *(int32_t *)(v6 + 4) = sample;
            *(int32_t *)(v6 + 8) = sample;
            *(uint32_t *)(v6 + 12) = remote_ts;
            slot = coop_ts_find_or_alloc((void *)v6, gen);
            slot->gen = gen;
            slot->ema_base = sample;
            slot->ema_off = 0.0;
            slot->jitter_env = 0.0;
            slot->last_rx_ms = GetTickCount64();
            slot->slew_frac = 0.0f;
            slot->outlier_cnt = 0;
            slot->inited = 1;
            __sync_synchronize();
            v6[0] = 1u;
            spin_lock_release(&g_coop_ts_lock);
            return;
        }
        spin_lock_release(&g_coop_ts_lock);
    }

    if ((int32_t)(remote_ts - *(const uint32_t *)(v6 + 12)) < 0) return;
    *(uint32_t *)(v6 + 12) = remote_ts;

    spin_lock_acquire(&g_coop_ts_lock);
    slot = coop_ts_find_or_alloc((void *)v6, gen);
    if (slot->gen != gen) {
        slot->inited = 0;
        slot->jitter_env = 0.0;
        slot->last_rx_ms = 0ULL;
        slot->slew_frac = 0.0f;
        slot->outlier_cnt = 0;
        slot->gen = gen;
    }
    {
        ULONGLONG now_tick = GetTickCount64();
        int32_t target = *(const int32_t *)(v6 + 4);
        int32_t cur_delta = *(const int32_t *)(v6 + 8);
        int32_t dev = (int32_t)((uint32_t)sample - (uint32_t)target);
        if (!slot->inited) {
            slot->ema_base = sample;
            slot->ema_off = 0.0;
            slot->jitter_env = 0.0;
            slot->last_rx_ms = now_tick;
            slot->slew_frac = 0.0f;
            slot->outlier_cnt = 0;
            slot->inited = 1;
            *(int32_t *)(v6 + 4) = sample;
        } else {
            double abs_dev = fabs((double)(int32_t)((uint32_t)sample - (uint32_t)cur_delta));
            if (abs_dev > 250.0) abs_dev = 250.0;
            slot->jitter_env += (abs_dev > slot->jitter_env) ? (abs_dev - slot->jitter_env) * 0.25
                                                             : (abs_dev - slot->jitter_env) * 0.02;
            slot->last_rx_ms = now_tick;
            if (dev > 250 || dev < -250) {
                slot->outlier_cnt++;
                if (slot->outlier_cnt >= 3) {
                    slot->ema_base = sample;
                    slot->ema_off = 0.0;
                    slot->slew_frac = 0.0f;
                    slot->outlier_cnt = 0;
                    *(int32_t *)(v6 + 4) = sample;
                }
            } else {
                int32_t ds = (int32_t)((uint32_t)sample - (uint32_t)slot->ema_base);
                int32_t ema_i, diff_cur;
                slot->outlier_cnt = 0;
                slot->ema_off += ((double)ds - slot->ema_off) * 0.125;
                if (slot->ema_off >= 1.0 || slot->ema_off <= -1.0) {
                    int32_t step_i = (int32_t)slot->ema_off;
                    slot->ema_base = (int32_t)((uint32_t)slot->ema_base + (uint32_t)step_i);
                    slot->ema_off -= (double)step_i;
                }
                ema_i =
                    (int32_t)((uint32_t)slot->ema_base +
                              (uint32_t)(int32_t)(slot->ema_off >= 0.0 ? slot->ema_off + 0.5 : slot->ema_off - 0.5));
                diff_cur = (int32_t)((uint32_t)ema_i - (uint32_t)cur_delta);
                if (diff_cur > 20 || diff_cur < -20) {
                    *(int32_t *)(v6 + 4) = ema_i;
                }
            }
        }
        {
            double max_jit = 0.0;
            unsigned int si;
            for (si = 0u; si < COOP_PEER_SLOTS; si++) {
                if (g_coop_ts_slots[si].inited && now_tick >= g_coop_ts_slots[si].last_rx_ms &&
                    (now_tick - g_coop_ts_slots[si].last_rx_ms) <= 10000ULL) {
                    if (g_coop_ts_slots[si].jitter_env > max_jit) max_jit = g_coop_ts_slots[si].jitter_env;
                }
            }
            g_coop_buf_last_max_jit = max_jit;
            coop_buf_recompute_target_locked(now_tick);
        }
    }
    spin_lock_release(&g_coop_ts_lock);
}

static void coop_timesync_slew_hook_impl(int32_t *v8, uint32_t dt_ms)
{
    int32_t target, cur, diff;
    uint32_t gen;
    CoopTsSlot *slot;
    ULONGLONG now_tick;

    if (!ptr_ok((uintptr_t)v8)) return;
    if (dt_ms > 200u) dt_ms = 200u;

    now_tick = GetTickCount64();
    spin_lock_acquire(&g_coop_ts_lock);
    if (g_on[G_COOP_NET] && g_coop_auto_buffer) {
        if (g_coop_buf_last_tick_ms != 0ULL && now_tick > g_coop_buf_last_tick_ms) {
            ULONGLONG el = now_tick - g_coop_buf_last_tick_ms;
            if (el > 200ULL) el = 200ULL;
            coop_auto_buffer_step_locked((uint32_t)el, now_tick);
        }
        g_coop_buf_last_tick_ms = now_tick;
    }
    target = v8[1];
    cur = v8[2];
    if (target == cur) {
        spin_lock_release(&g_coop_ts_lock);
        return;
    }
    diff = (int32_t)((uint32_t)target - (uint32_t)cur);
    gen = *(const uint32_t *)((const unsigned char *)v8 - 4);
    slot = coop_ts_find_or_alloc((void *)v8, gen);
    if (slot->gen != gen) {
        slot->slew_frac = 0.0f;
        slot->inited = 0;
        slot->outlier_cnt = 0;
        slot->gen = gen;
    }
    if (!slot->inited) {
        slot->ema_base = target;
        slot->ema_off = 0.0;
        slot->slew_frac = 0.0f;
        slot->outlier_cnt = 0;
        slot->inited = 1;
    }
    if (diff > 500 || diff < -500) {
        v8[2] = target;
        slot->slew_frac = 0.0f;
    } else {
        float step = 0.15f * (float)dt_ms;
        int32_t move;
        if ((diff > 0 && slot->slew_frac < 0.0f) || (diff < 0 && slot->slew_frac > 0.0f)) slot->slew_frac = 0.0f;
        slot->slew_frac += (diff > 0) ? step : -step;
        move = (int32_t)slot->slew_frac;
        if (move != 0) {
            slot->slew_frac -= (float)move;
            if (diff > 0 && move > diff) move = diff;
            if (diff < 0 && move < diff) move = diff;
            v8[2] = (int32_t)((uint32_t)cur + (uint32_t)move);
        }
    }
    spin_lock_release(&g_coop_ts_lock);
}

static int coop_repl_is_pass1_eid_hook_impl(void *rep_mgr, void *client, uint64_t eid)
{
    uint32_t cnt = __atomic_load_n(&g_repl_p1_cnt, __ATOMIC_ACQUIRE);
    uint32_t i;
    if (cnt == 0u || rep_mgr != g_repl_p1_rep_mgr || client != g_repl_p1_client) return 0;
    if (cnt > COOP_REPL_P1_CAP) cnt = COOP_REPL_P1_CAP;
    for (i = 0u; i < cnt; i++) {
        if (g_repl_p1_eids[i] == eid) {
            __atomic_fetch_add(&g_coop_3b_dedup, 1u, __ATOMIC_RELAXED);
            return 1;
        }
    }
    return 0;
}

/* Called under the send lock only on a full-table miss. Prefer a peer
   past the deferred queue timeout. A small backward clock step is not idle. */
static CoopSendSlot *coop_send_replacement(uint32_t now)
{
    CoopSendSlot *dst = &g_coop_send_slots[COOP_SEND_SLOTS - 1u];
    uint32_t oldest = 5000u;
    for (unsigned i = 0; i < COOP_SEND_SLOTS; ++i) {
        uint32_t age = now - g_coop_send_slots[i].last_check_ms;
        if (age > oldest && age < 0x80000000u) {
            oldest = age;
            dst = &g_coop_send_slots[i];
        }
    }
    return dst;
}

static void coop_send_throttle_hook_impl(void *rep_mgr, void *client_ptr, uint32_t local_ms)
{
    int32_t max_p1, max_p2, cur_p1, cur_p2;
    CoopDefArr cur_arr = { NULL, 0, 0 };
    CoopDefArr free_arr = { NULL, 0, 0 };
    CoopDefArr orig_arr = { NULL, 0, 0 };
    CoopDefArr post_arr = { NULL, 0, 0 };
    int has_orig_arr = 0;
    CoopSendSlot *hit = NULL, *free_slot = NULL, *dst;
    uint64_t serial;
    unsigned int i;

    if (!g_orig_coop_send_fn) return;
    if (g_event_log && InterlockedCompareExchange(&g_coop_net_logged, 1, 0) == 0) {
        char buf[256], *p = buf;
        p = ps(p, "[CoopNetFix] active: send_hz=");
        p = pu(p, (unsigned int)g_coop_send_rate_hz);
        p = ps(p, " budget_mult=");
        p = pu(p, (unsigned int)g_coop_budget_mult);
        p = ps(p, " upstream_delay_ms=");
        p = pu(p, (unsigned int)g_coop_upstream_delay_ms);
        *p = 0;
        coop_log_line(buf);
        log_redstone_cvars("RedstoneCoop");
    }

    coop_own_timeout_sweep(rep_mgr);

    max_p1 = (int32_t)(0x00080000u * (uint32_t)g_coop_budget_mult);
    max_p2 = (int32_t)(0x00040000u * (uint32_t)g_coop_budget_mult);

    spin_lock_acquire(&g_coop_send_lock);
    for (i = 0; i < COOP_SEND_SLOTS; i++) {
        if (g_coop_send_slots[i].used && g_coop_send_slots[i].client == client_ptr) {
            hit = &g_coop_send_slots[i];
            break;
        }
        if (!g_coop_send_slots[i].used && !free_slot) {
            free_slot = &g_coop_send_slots[i];
        }
    }
    /* A reused client address must start fresh before the throttle can return. */
    if (hit && hit->last_rep_mgr != rep_mgr) {
        free_slot = hit;
        hit = NULL;
    }
    if (hit) {
        dst = hit;
        if (g_coop_send_rate_hz > 0) {
            uint32_t cfg_hz = (uint32_t)g_coop_send_rate_hz;
            uint32_t eff_hz = cfg_hz;
            uint32_t elapsed = local_ms - hit->last_check_ms;
            if (g_coop_auto_buffer && cfg_hz > 20u) {
                ULONGLONG now_tick = GetTickCount64();
                uint32_t cur_hz = __atomic_load_n(&g_coop_eff_send_hz, __ATOMIC_RELAXED);
                if (cur_hz == 0u || cur_hz > cfg_hz) cur_hz = cfg_hz;
                if (g_coop_send_eval_ms == 0ULL || now_tick >= g_coop_send_eval_ms + 250ULL) {
                    uint64_t ovf_ms = __atomic_load_n(&g_coop_rs_ovf_last_ms, __ATOMIC_RELAXED);
                    uint64_t drop_ms = __atomic_load_n(&g_coop_rs_drop_last_ms, __ATOMIC_RELAXED);
                    uint32_t plvl = 0u;
                    uint32_t target;
                    g_coop_send_eval_ms = now_tick;
                    if (ovf_ms != 0ULL && (uint64_t)now_tick <= ovf_ms + 10000ULL) {
                        plvl = 2u;
                    } else if (drop_ms != 0ULL && (uint64_t)now_tick <= drop_ms + 8000ULL) {
                        plvl = 1u;
                    }
                    target = coop_compute_eff_send_hz(cfg_hz, sr_coop_diag_get_smooth_rtt_ms(), plvl);
                    if (target < cur_hz) {
                        cur_hz = target;
                    } else if (target > cur_hz) {
                        uint32_t step = cur_hz + 2u;
                        cur_hz = (step < target) ? step : target;
                    }
                    __atomic_store_n(&g_coop_eff_send_hz, cur_hz, __ATOMIC_RELAXED);
                }
                eff_hz = cur_hz;
            } else {
                __atomic_store_n(&g_coop_eff_send_hz, cfg_hz, __ATOMIC_RELAXED);
            }
            if (elapsed > 1000u) elapsed = 1000u;
            hit->last_check_ms = local_ms;
            hit->send_acc += elapsed * eff_hz;
            if (hit->send_acc < 1000u) {
                spin_lock_release(&g_coop_send_lock);
                return;
            }
            hit->send_acc -= 1000u;
            if (hit->send_acc >= 1000u) hit->send_acc = 999u;
        } else {
            __atomic_store_n(&g_coop_eff_send_hz, 0u, __ATOMIC_RELAXED);
            hit->last_check_ms = local_ms;
        }
        {
            uint32_t dt = local_ms - hit->last_refill_ms;
            int64_t b1, b2;
            if (dt > 5000u) {
                hit->def_arr.size = 0;
            }
            if (dt > 1000u) dt = 1000u;
            hit->last_refill_ms = local_ms;
            b1 = (int64_t)hit->p1_bits + ((int64_t)max_p1 * (int64_t)dt) / 1000;
            b2 = (int64_t)hit->p2_bits + ((int64_t)max_p2 * (int64_t)dt) / 1000;
            if (b1 > max_p1) b1 = max_p1;
            if (b2 > max_p2) b2 = max_p2;
            hit->p1_bits = (int32_t)b1;
            hit->p2_bits = (int32_t)b2;
            hit->last_send_ms = local_ms;
            cur_p1 = hit->p1_bits;
            cur_p2 = hit->p2_bits;
            cur_arr = hit->def_arr;
            memset(&hit->def_arr, 0, sizeof(hit->def_arr));
        }
    } else {
        dst = free_slot ? free_slot : coop_send_replacement(local_ms);
        if (dst->used && dst->def_arr.data != NULL) {
            free_arr = dst->def_arr;
            memset(&dst->def_arr, 0, sizeof(dst->def_arr));
        }
        dst->client = client_ptr;
        dst->last_send_ms = local_ms;
        dst->last_check_ms = local_ms;
        dst->last_refill_ms = local_ms;
        dst->send_acc = 0u;
        dst->p1_bits = max_p1;
        dst->p2_bits = max_p2;
        memset(&dst->def_arr, 0, sizeof(dst->def_arr));
        dst->last_rep_mgr = rep_mgr;
        dst->used = 1;
        cur_p1 = max_p1;
        cur_p2 = max_p2;
    }
    /* Keep the serial across eviction and even A -> B -> A manager switches. */
    serial = ++dst->send_serial;
    spin_lock_release(&g_coop_send_lock);

    if (free_arr.data != NULL) {
        free_arr.size = 0;
        if (g_coop_free_arr_fn) g_coop_free_arr_fn(&free_arr, 8u);
    }

    if (cur_arr.size < 0 || cur_arr.cap < 0 || cur_arr.size > cur_arr.cap ||
        (cur_arr.size > 0 && !ptr_ok((uintptr_t)cur_arr.data)) ||
        (cur_arr.cap > 0 && !ptr_ok((uintptr_t)cur_arr.data))) {
        cur_arr.data = NULL;
        cur_arr.size = 0;
        cur_arr.cap = 0;
    }

    if (ptr_ok((uintptr_t)rep_mgr)) {
        unsigned char *rm = (unsigned char *)rep_mgr;
        coop_m_copy(&orig_arr, rm + 256, 16);
        has_orig_arr = 1;
        coop_m_copy(rm + 256, &cur_arr, 16);
        rm[280] = 0;
        rm[288] = 0;
        *(int32_t *)(rm + 284) = cur_p1;
        *(int32_t *)(rm + 292) = cur_p2;
    }

    if (g_on[G_COOP_NET] && g_coop_repl_fair_queue && cur_arr.size > 0 && ptr_ok((uintptr_t)cur_arr.data)) {
        int32_t p1n = cur_arr.size;
        if (p1n > (int32_t)COOP_REPL_P1_CAP) p1n = (int32_t)COOP_REPL_P1_CAP;
        memcpy(g_repl_p1_eids, cur_arr.data, (size_t)p1n * sizeof(uint64_t));
        g_repl_p1_rep_mgr = rep_mgr;
        g_repl_p1_client = client_ptr;
        __atomic_store_n(&g_repl_p1_cnt, (uint32_t)p1n, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(&g_repl_p1_cnt, 0u, __ATOMIC_RELEASE);
    }

    g_orig_coop_send_fn(rep_mgr, client_ptr, local_ms);

    __atomic_store_n(&g_repl_p1_cnt, 0u, __ATOMIC_RELEASE);
    g_repl_p1_rep_mgr = NULL;
    g_repl_p1_client = NULL;

    if (ptr_ok((uintptr_t)rep_mgr)) {
        unsigned char *rm = (unsigned char *)rep_mgr;
        int32_t rem1 = *(int32_t *)(rm + 284);
        int32_t rem2 = *(int32_t *)(rm + 292);
        if (rem1 < -(max_p1 / 4)) rem1 = -(max_p1 / 4);
        if (rem2 < -(max_p2 / 4)) rem2 = -(max_p2 / 4);
        coop_m_copy(&post_arr, rm + 256, 16);
        if (has_orig_arr) {
            orig_arr.size = 0;
            coop_m_copy(rm + 256, &orig_arr, 16);
        }
        cur_p1 = rem1;
        cur_p2 = rem2;
    } else {
        post_arr = cur_arr;
    }

    spin_lock_acquire(&g_coop_send_lock);
    if (dst->used && dst->send_serial == serial && dst->client == client_ptr && dst->last_rep_mgr == rep_mgr) {
        dst->p1_bits = cur_p1;
        dst->p2_bits = cur_p2;
        dst->def_arr = post_arr;
        post_arr.data = NULL;
    }
    spin_lock_release(&g_coop_send_lock);
    if (post_arr.data != NULL) {
        post_arr.size = 0;
        if (g_coop_free_arr_fn) g_coop_free_arr_fn(&post_arr, 8u);
    }
}

static int coop_rs_mq1_gate_hook_impl(void *ch, int32_t pkts_sent)
{
    const unsigned char *mq1;
    uint32_t est_bw, next_ms;
    uint8_t paused;
    uintptr_t head_node, first_sendable = 0u;
    int32_t tail_seq, head_seq, count;
    uint32_t sendable_cnt = 0u;
    unsigned int i;
    CoopMq1GateSlot *slot = NULL, *free_slot = NULL;
    int spin_trip = 0, warn = 0;

    if (!g_on[G_COOP_NET] || !g_coop_fix_mq1_spin || !ptr_ok((uintptr_t)ch)) return 1;
    mq1 = (const unsigned char *)ch + 0x1280u;
    est_bw = *(const uint32_t *)(mq1 + 0x1Cu);
    paused = *(const uint8_t *)(mq1 + 0xA4u);
    next_ms = *(const uint32_t *)(mq1 + 0x20u);

    /* Defense B: synchronize Channel::SendPackets MQ1 check with MQ::WriteOutgoingPacket rate timer */
    if (est_bw != 0u && paused == 0u && g_rs_clock_slot) {
        uintptr_t clk = *g_rs_clock_slot;
        if (ptr_ok(clk)) {
            uint8_t use_cached = *(const uint8_t *)(clk + 0x2Au);
            if (use_cached != 0u || g_rs_clock_fn != NULL) {
                uint32_t raw_ms = (use_cached != 0u) ? *(const uint32_t *)(clk + 8u) : g_rs_clock_fn();
                uint32_t now_ms = raw_ms - *(const uint32_t *)(clk + 0x10u);
                if (now_ms < next_ms) {
                    __atomic_fetch_add(&g_coop_1d_rate_skips, 1u, __ATOMIC_RELAXED);
                    sr_coop_diag_stat_mq1_skip(1u);
                    return 0;
                }
            }
        }
    }

    /* Defense C: same-frame zero-progress circuit breaker (preserves multi-fragment send when progressing) */
    tail_seq = *(const int32_t *)(mq1 + 0x40u);
    head_seq = *(const int32_t *)(mq1 + 0x44u);
    head_node = *(const uintptr_t *)(mq1 + 0x58u);
    count = (int32_t)((uint32_t)tail_seq - (uint32_t)head_seq);
    if (count > 0 && ptr_ok(head_node)) {
        int32_t lim = (count > 64) ? 64 : count;
        int32_t step;
        uintptr_t cur = head_node;
        for (step = 0; step < lim && ptr_ok(cur); step++) {
            uint8_t flags = *(const uint8_t *)(cur + 4u);
            if ((flags & 0x64u) == 0x04u) {
                if (first_sendable == 0u) first_sendable = cur;
                sendable_cnt++;
            }
            cur = *(const uintptr_t *)(cur + 0x10u);
        }
    }

    spin_lock_acquire(&g_coop_mq1_gate_lock);
    CoopMq1GateSlot *retry = &g_coop_mq1_gate[COOP_MQ1_GATE_CAP];
    for (i = 0u; i < COOP_MQ1_GATE_CAP; i++) {
        if (g_coop_mq1_gate[i].valid && g_coop_mq1_gate[i].ch == ch) {
            slot = &g_coop_mq1_gate[i];
            break;
        }
        if (!g_coop_mq1_gate[i].valid && !free_slot) free_slot = &g_coop_mq1_gate[i];
    }
    if (retry->valid && retry->ch == ch) {
        if (pkts_sent > 0 && !slot)
            slot = retry;
        else
            retry->valid = 0;
    }
    if (!sendable_cnt) {
        if (slot) slot->valid = 0;
        spin_lock_release(&g_coop_mq1_gate_lock);
        return 1;
    }
    if (!slot) {
        slot = free_slot;
        if (!slot) slot = pkts_sent > 0 ? retry : &g_coop_mq1_gate[g_coop_mq1_gate_evict++ % COOP_MQ1_GATE_CAP];
        slot->ch = ch;
        slot->valid = 0;
    }

    if (pkts_sent > 0 && slot->valid && slot->head_node == head_node && slot->tail_seq == tail_seq &&
        slot->head_seq == head_seq && slot->next_ms == next_ms && slot->first_sendable == first_sendable &&
        slot->sendable_cnt == sendable_cnt) {
        spin_trip = 1;
        ULONGLONG now_tick = GetTickCount64();
        if (now_tick >= g_coop_1d_warn_ms + 1000ULL && g_on[G_COOP_DIAG]) {
            g_coop_1d_warn_ms = now_tick;
            warn = 1;
        }
    } else {
        slot->head_node = head_node;
        slot->tail_seq = tail_seq;
        slot->head_seq = head_seq;
        slot->next_ms = next_ms;
        slot->first_sendable = first_sendable;
        slot->sendable_cnt = sendable_cnt;
        slot->valid = 1;
    }
    spin_lock_release(&g_coop_mq1_gate_lock);

    if (spin_trip) {
        __atomic_fetch_add(&g_coop_1d_noprogress_skips, 1u, __ATOMIC_RELAXED);
        sr_coop_diag_stat_mq1_skip(1u);
        if (warn) {
            uint32_t pl[6] = { (uint32_t)(uintptr_t)ch, (uint32_t)pkts_sent, sendable_cnt, next_ms, 0u, 0u };
            char kv[96], *kp = kv;
            kp = ps(kp, "pkts=");
            kp = pu(kp, (unsigned int)pkts_sent);
            kp = ps(kp, " sendable=");
            kp = pu(kp, sendable_cnt);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_RS, E_RS_MQ1_SPIN_GUARD, COOP_SEV_WARN, COOP_EVF_KNOWN_BUG, DP_RS_SEND_LOOP,
                              (uint32_t)(uintptr_t)ch, (uint32_t)pkts_sent, kv, COOP_PFMT_U32, pl);
        }
        return 0;
    }
    return 1;
}

COOP_HOOK_WRAP_VOID(coop_timesync_recv_hook, (void *ts_mgr, uint64_t peer_handle, uint32_t remote_ts),
                    (ts_mgr, peer_handle, remote_ts))
COOP_HOOK_WRAP_VOID(coop_timesync_slew_hook, (int32_t *v8, uint32_t dt_ms), (v8, dt_ms))
COOP_HOOK_WRAP(int, coop_repl_is_pass1_eid_hook, (void *rep_mgr, void *client, uint64_t eid), (rep_mgr, client, eid))
COOP_HOOK_WRAP_VOID(coop_send_throttle_hook, (void *rep_mgr, void *client_ptr, uint32_t local_ms),
                    (rep_mgr, client_ptr, local_ms))
COOP_HOOK_WRAP(int, coop_rs_mq1_gate_hook, (void *ch, int32_t pkts_sent), (ch, pkts_sent))
