#ifndef HZ240_HOOKS_RUNTIME_H
#define HZ240_HOOKS_RUNTIME_H

/* ------------------------------------------------------------------ */
/* Runtime helpers & physics hooks                                     */
/* ------------------------------------------------------------------ */
static volatile LONG ice_seq, ice_lost, ice_actions, ice_lines;
static volatile LONG ice_repeat, ice_skipped, ice_kept, ice_mismatch, ice_thinned, ice_busy;
static volatile LONG g_hook_inflight = 0;

enum { HZ_HIT_BRAKE = 0, HZ_HIT_WINCH, HZ_HIT_CAM_FP, HZ_HIT_BODY_DIG, HZ_HIT_BREAKABLE, HZ_HIT_COUNT };

typedef struct {
    const char *name;
    volatile uint64_t hits;
} HzHookHitStat;

static HzHookHitStat g_hz_hook_stats[HZ_HIT_COUNT] = {
    { "brake", 0ULL }, { "winch", 0ULL }, { "cam_fp", 0ULL }, { "body_dig", 0ULL }, { "breakable", 0ULL }
};

static char *hz_pu64(char *p, uint64_t v)
{
    char t[24];
    int i = 0;
    if (!v) {
        *p++ = '0';
        return p;
    }
    while (v && i < (int)sizeof(t)) {
        t[i++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    }
    while (i > 0)
        *p++ = t[--i];
    return p;
}

enum { DIG_REGULAR, DIG_IMPACT, DIG_LIMIT, DIG_COOLDOWN, DIG_FULL, DIG_COUNT };
static HzHookHitStat g_dig_outcomes[DIG_COUNT] = {
    { "dig_regular", 0 }, { "dig_impact", 0 }, { "dig_limit", 0 }, { "dig_cooldown", 0 }, { "dig_full", 0 }
};

/* Watcher only. All six rates divide 3600 exactly. Account for the old rate
   before publishing a different substep count, including a staged reload. */
static uint64_t g_sim_ticks;
static uint32_t g_sim_step, g_sim_hz;
static void hz_account_steps(uint32_t step, uint32_t next_hz)
{
    if (g_sim_hz) g_sim_ticks += (uint64_t)(step - g_sim_step) * (3600u / g_sim_hz);
    g_sim_step = step;
    g_sim_hz = next_hz;
}

static void hz_reset_hook_hits(void)
{
    unsigned int i;
    g_sim_ticks = g_sim_step = g_sim_hz = 0;
    for (i = 0u; i < DIG_COUNT; i++)
        __atomic_store_n(&g_dig_outcomes[i].hits, 0ULL, __ATOMIC_RELAXED);
    for (i = 0u; i < HZ_HIT_COUNT; i++) {
        __atomic_store_n(&g_hz_hook_stats[i].hits, 0ULL, __ATOMIC_RELAXED);
    }
}

static uint64_t hz_total_hook_hits(void)
{
    unsigned int i;
    uint64_t total = 0ULL;
    for (i = 0u; i < HZ_HIT_COUNT; i++) {
        total += __atomic_load_n(&g_hz_hook_stats[i].hits, __ATOMIC_RELAXED);
    }
    return total;
}

static void hz_log_hook_hits_summary(const char *reason, uint32_t phys_step)
{
    char buf[512], *p = buf;
    unsigned int i;
    hz_account_steps(phys_step, g_sim_hz);
    p = ps(p, "[SUMMARY][HITS] reason=");
    p = ps(p, reason ? reason : "unknown");
    p = ps(p, " phys_step=");
    p = pu(p, phys_step);
    p = ps(p, " hz=");
    p = pu(p, g_sim_hz);
    p = ps(p, " sim_ticks=");
    p = hz_pu64(p, g_sim_ticks);
    for (i = 0u; i < HZ_HIT_COUNT + DIG_COUNT; i++) {
        HzHookHitStat *stat = i < HZ_HIT_COUNT ? &g_hz_hook_stats[i] : &g_dig_outcomes[i - HZ_HIT_COUNT];
        *p++ = ' ';
        p = ps(p, stat->name);
        *p++ = '=';
        p = hz_pu64(p, __atomic_load_n(&stat->hits, __ATOMIC_RELAXED));
    }
    *p = 0;
    log_line(buf);
    if (ice_actions || ice_seq || ice_kept) {
        p = pu(ps(buf, "[IceStats] step="), phys_step);
        p = pu(ps(p, " actions="), (unsigned)ice_actions);
        p = pu(ps(p, " lines="), (unsigned)ice_lines);
        p = pu(ps(p, " lost="), (unsigned)ice_lost);
        p = pu(ps(p, " seq="), (unsigned)ice_seq);
        p = pu(ps(p, " keepXZ="), (unsigned)ice_kept);
        p = pu(ps(p, " repeat="), (unsigned)ice_repeat);
        p = pu(ps(p, " skipped="), (unsigned)ice_skipped);
        p = pu(ps(p, " mismatch="), (unsigned)ice_mismatch);
        p = pu(ps(p, " thinned="), (unsigned)ice_thinned);
        p = pu(ps(p, " busy="), (unsigned)ice_busy);
        *p = 0;
        log_line(buf);
    }
}

static int trace_active(void)
{
#ifdef SR_ENGINE_MODULE
    return g_trace_log && g_log_on && sr_log_is_ready() &&
           (g_trace_max == 0 || __atomic_load_n(&g_trace_lines, __ATOMIC_RELAXED) < (LONG)g_trace_max);
#else
    return g_trace_log && g_log != INVALID_HANDLE_VALUE &&
           (g_trace_max == 0 || __atomic_load_n(&g_trace_lines, __ATOMIC_RELAXED) < (LONG)g_trace_max);
#endif
}

static void trace_240_emit(uintptr_t key, const char *tag, float val)
{
    ULONGLONG now;
    Trace240Slot *tslot = NULL;
    int hit = 0, emit = 0;

    if (!trace_active()) return;
    now = GetTickCount64();
    spin_lock_acquire(&g_240_trace_lock);
    LRU_FIND_OR_ALLOC(g_240_trace_slots, TRACE240_SLOT_CAP, veh, last_ms, key, tslot, hit);
    if (!hit) {
        tslot->veh = key;
        tslot->last_ms = 0;
    }
    if (now >= tslot->last_ms && (now - tslot->last_ms) >= (ULONGLONG)g_trace_interval) {
        tslot->last_ms = now;
        emit = 1;
    }
    spin_lock_release(&g_240_trace_lock);

    if (emit) {
        LONG seq = InterlockedIncrement(&g_trace_lines);
        if (g_trace_max == 0 || seq <= (LONG)g_trace_max) {
            char buf[256], *p = buf;
            p = ps(p, "[TRACE] obj=");
            p = px(p, (unsigned int)(key >> 32), 8);
            *p++ = ':';
            p = px(p, (unsigned int)key, 8);
            p = ps(p, " | ");
            p = ps(p, tag);
            *p++ = '=';
            p = pf2(p, val);
            *p = 0;
#ifdef SR_ENGINE_MODULE
            sr_log_push_ts(SR_LOG_CH_TRACE, 1, buf);
#else
            log_line(buf);
#endif
        }
    }
}

#define HZ_WIN_CAP 8u

typedef struct {
    uintptr_t action;
    uint32_t steps[HZ_WIN_CAP];
    float deltas[HZ_WIN_CAP];
    float dts[HZ_WIN_CAP];
    uint32_t last_step;
    unsigned int wr;
    float k_base;
} WinchWinSlot;
#define WINCH_WIN_CAP 16u
static WinchWinSlot g_winch_win[WINCH_WIN_CAP];
static volatile LONG g_winch_win_lock = 0;

static float brake_pow_hook_impl(float x)
{
    int n = active_substeps();
    if (!isfinite(x) || x <= 0.0f) return 0.0f;
    if (x >= 1.0f || n <= 1) return x;
    if (n == 2) return sqrtf(x);
    if (n == 4) return sqrtf(sqrtf(x));
    return powf(x, 1.0f / (float)n);
}

static float brake_pow_hook(float x)
{
    float r;
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    __atomic_fetch_add(&g_hz_hook_stats[HZ_HIT_BRAKE].hits, 1ULL, __ATOMIC_RELAXED);
    r = brake_pow_hook_impl(x);
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return r;
}

static float winch_reel_hook_impl(void *action, const void *step_info, float delta)
{
    unsigned char *a = (unsigned char *)action;
    float dt, cur_strength, max_strength, eff_delta;
    float vmax = g_winch_reel_max_speed;
    float sum_delta = 0.0f, sum_dt = 0.0f, v_win, out;
    float k_base, e, dk, decay, trim;
    uint32_t cur_step = g_phys_step_ptr ? *g_phys_step_ptr : 0u;
    uint32_t win_n = (uint32_t)active_substeps();
    WinchWinSlot *slot = NULL;
    unsigned int i, empty = WINCH_WIN_CAP, lru = 0u;
    uint32_t max_age = 0u;
    int is_fresh = 0;

    /* A one-sample velocity window at 60 Hz still has consecutive ticks. */
    uint32_t restart_gap = win_n < 2u ? 2u : win_n;
    if (!action || !step_info) return 0.0f;
    if (win_n < 1u) win_n = 1u;
    if (win_n > HZ_WIN_CAP) win_n = HZ_WIN_CAP;
    dt = *(const float *)((const unsigned char *)step_info + OFF_STEPINFO_DT);
    cur_strength = *(float *)(a + OFF_PULL_CUR_STRENGTH);
    max_strength = *(float *)(a + OFF_PULL_MAX_STRENGTH);
    if (!isfinite(cur_strength) || cur_strength < 0.0f) cur_strength = 0.0f;
    if (!isfinite(max_strength) || max_strength < 0.0f || !isfinite(delta)) return cur_strength;
    if (cur_strength > max_strength) cur_strength = max_strength;

    if (vmax < 0.05f) vmax = 0.05f;
    if (!(dt > 1e-6f && dt < 0.25f)) return cur_strength;

    spin_lock_acquire(&g_winch_win_lock);
    for (i = 0; i < WINCH_WIN_CAP; i++) {
        uint32_t age;
        if (g_winch_win[i].action == (uintptr_t)action) {
            slot = &g_winch_win[i];
            break;
        }
        if (empty == WINCH_WIN_CAP && g_winch_win[i].action == 0u) empty = i;
        age = (uint32_t)(cur_step - g_winch_win[i].last_step);
        if (age >= restart_gap && empty == WINCH_WIN_CAP) empty = i;
        if (age >= max_age) {
            max_age = age;
            lru = i;
        }
    }
    if (!slot) {
        slot = &g_winch_win[(empty < WINCH_WIN_CAP) ? empty : lru];
        slot->action = (uintptr_t)action;
        is_fresh = 1;
    } else if ((uint32_t)(cur_step - slot->last_step) >= restart_gap) {
        is_fresh = 1;
    }
    if (is_fresh) {
        for (i = 0; i < HZ_WIN_CAP; i++) {
            slot->steps[i] = 0u;
            slot->deltas[i] = 0.0f;
            slot->dts[i] = 0.0f;
        }
        slot->wr = 0u;
        slot->last_step = cur_step;
        slot->k_base = cur_strength;
        /* Ignore stale prev_dist - cur_dist on first frame or after release gap. */
        eff_delta = 0.0f;
    } else {
        eff_delta = delta;
    }
    {
        int same = -1;
        for (i = 0; i < win_n; i++) {
            if (slot->dts[i] > 0.0f && slot->steps[i] == cur_step) {
                same = (int)i;
                break;
            }
            if (slot->dts[i] > 0.0f && (uint32_t)(cur_step - slot->steps[i]) >= win_n) {
                slot->deltas[i] = 0.0f;
                slot->dts[i] = 0.0f;
            }
        }
        if (same >= 0) {
            slot->deltas[same] += eff_delta;
            slot->dts[same] += dt;
        } else {
            unsigned int w = slot->wr % win_n;
            slot->steps[w] = cur_step;
            slot->deltas[w] = eff_delta;
            slot->dts[w] = dt;
            slot->wr = (w + 1u) % win_n;
        }
        slot->last_step = cur_step;
        for (i = 0; i < win_n; i++) {
            if (slot->dts[i] > 0.0f && (uint32_t)(cur_step - slot->steps[i]) < win_n) {
                sum_delta += slot->deltas[i];
                sum_dt += slot->dts[i];
            }
        }
    }

    v_win = (sum_dt > 1e-6f) ? (sum_delta / sum_dt) : (eff_delta / dt);
    k_base = slot->k_base;
    if (!isfinite(k_base) || k_base < 0.0f) k_base = 0.0f;
    if (k_base > max_strength) k_base = max_strength;

    if (!isfinite(v_win)) {
        out = cur_strength;
    } else {
        /* Two-sided gain-scheduled PI velocity servo: tracks balanced force without hard zeroing. */
        e = (vmax - v_win) / vmax;
        if (e > 1.5f) e = 1.5f;
        if (e < -2.0f) e = -2.0f;
        if (e >= 0.0f) {
            dk = (0.65f * max_strength + 1.8f * k_base) * e * dt;
            k_base += dk;
            if (k_base > max_strength) k_base = max_strength;
        } else {
            decay = (-e) * 3.5f * dt;
            if (decay > 0.90f) decay = 0.90f;
            k_base = k_base * (1.0f - decay) + (0.20f * max_strength * e) * dt;
            if (k_base < 0.0f) k_base = 0.0f;
        }
        slot->k_base = k_base;
        trim = 1.0f + 1.6f * e;
        if (trim < 0.0f) trim = 0.0f;
        if (trim > 1.35f) trim = 1.35f;
        out = k_base * trim;
        if (out < 0.0f) out = 0.0f;
        if (out > max_strength) out = max_strength;
    }
    spin_lock_release(&g_winch_win_lock);

    if (trace_active() && isfinite(out) && max_strength > 0.1f && out > 0.1f && delta > 1e-4f) {
        trace_240_emit((uintptr_t)action, "WINCH(r)", (max_strength > 1e-4f) ? (out / max_strength) : 0.0f);
    }
    return isfinite(out) ? out : cur_strength;
}

static float winch_reel_hook(void *action, const void *step_info, float delta)
{
    float r;
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    __atomic_fetch_add(&g_hz_hook_stats[HZ_HIT_WINCH].hits, 1ULL, __ATOMIC_RELAXED);
    r = winch_reel_hook_impl(action, step_info, delta);
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return r;
}

static void cam_fp_smooth_hook(unsigned char *a1, const unsigned char *sp)
{
    /* 1st-person camera low-pass filter inside combineDriveCameraAction::applyAction */
    const float alpha = g_cam_fp_alpha;
    const float keep = g_cam_fp_keep;
    const float *cur_pos = (const float *)(sp + OFF_CAM_SP_POS);
    const float *cur_tgt = (const float *)(sp + OFF_CAM_SP_TGT);
    const float *cur_up = (const float *)(sp + OFF_CAM_SP_UP);
    float *st_pos = (float *)(a1 + OFF_CAM_ST_POS);
    float *st_tgt = (float *)(a1 + OFF_CAM_ST_TGT);
    float *st_up = (float *)(a1 + OFF_CAM_ST_UP);
    int i;
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    __atomic_fetch_add(&g_hz_hook_stats[HZ_HIT_CAM_FP].hits, 1ULL, __ATOMIC_RELAXED);
    for (i = 0; i < 3; i++) {
        st_pos[i] = st_pos[i] * keep + cur_pos[i] * alpha;
        st_tgt[i] = st_tgt[i] * keep + cur_tgt[i] * alpha;
        st_up[i] = st_up[i] * keep + cur_up[i] * alpha;
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

typedef struct {
    uintptr_t body;
    uint32_t last_step;
} BodyDigBypassSlot;
#define BODY_DIG_BUCKETS 16u
#define BODY_DIG_WAYS 16u
typedef struct __attribute__((aligned(64))) {
    volatile LONG lock;
    volatile uint32_t last_bypass_step;
    BodyDigBypassSlot slots[BODY_DIG_WAYS];
} BodyDigBucket;
static BodyDigBucket g_body_dig_buckets[BODY_DIG_BUCKETS];

static BodyDigBucket *body_dig_bucket_for(uintptr_t body)
{
    unsigned int bidx = (unsigned int)(((body >> 6) ^ (body >> 14)) & (BODY_DIG_BUCKETS - 1u));
    return &g_body_dig_buckets[bidx];
}

static void body_dig_insert_slot(BodyDigBucket *bk, int empty, uintptr_t body, uint32_t step)
{
    unsigned int idx = (unsigned int)empty;
    bk->slots[idx].body = body;
    bk->slots[idx].last_step = step;
    __atomic_store_n(&bk->last_bypass_step, step, __ATOMIC_RELEASE);
}

static int body_dig_allow_hook_impl(void *ev_rbx, void *terrain_rsi, float dig_amount)
{
    uint32_t step = g_phys_step_ptr ? *g_phys_step_ptr : 0u;
    uint32_t win_n = (uint32_t)active_substeps();
    int is_bypass = (isfinite(dig_amount) && dig_amount >= g_body_dig_impact_bypass);
    uintptr_t b0, b1, body = 0;
    unsigned int i;
    int empty = -1;
    BodyDigBucket *bk;

    if (win_n < 1u) win_n = 1u;
    if (ptr_ok((uintptr_t)ev_rbx) && ptr_ok((uintptr_t)terrain_rsi)) {
        b0 = *(const uintptr_t *)((const unsigned char *)ev_rbx + OFF_CONTEV_BODY0);
        b1 = *(const uintptr_t *)((const unsigned char *)ev_rbx + OFF_CONTEV_BODY1);
        if (b0 == *(const uintptr_t *)((const unsigned char *)terrain_rsi + OFF_TERRAIN_BODY0) ||
            b0 == *(const uintptr_t *)((const unsigned char *)terrain_rsi + OFF_TERRAIN_BODY1)) {
            body = b1;
        } else {
            body = b0;
        }
    }

    int regular = (step % win_n) == 0u;
    if (!regular && !is_bypass) {
        if (g_event_log && InterlockedCompareExchange(&g_body_dig_logged, 1, 0) == 0) {
            char buf[256], *p = buf;
            p = ps(p, "[BodyDig] throttled property=101 step=");
            p = pu(p, step);
            p = ps(p, " dig=");
            p = pf2(p, dig_amount);
            *p = 0;
#ifdef SR_ENGINE_MODULE
            sr_log_push_ts(SR_LOG_CH_TRACE, 1, buf);
#else
            log_line(buf);
#endif
        }
        return DIG_LIMIT;
    }

    int result = regular ? DIG_REGULAR : DIG_IMPACT;
    if (!ptr_ok(body)) return result;
    bk = body_dig_bucket_for(body);
    if (!is_bypass && (uint32_t)(step - __atomic_load_n(&bk->last_bypass_step, __ATOMIC_ACQUIRE)) >= win_n)
        return result;

    spin_lock_acquire(&bk->lock);
    for (i = 0; i < BODY_DIG_WAYS; i++) {
        BodyDigBypassSlot *slot = &bk->slots[i];
        uint32_t age = step - slot->last_step;
        if (slot->body == body) {
            if (age && age < win_n)
                result = DIG_COOLDOWN;
            else if (is_bypass)
                body_dig_insert_slot(bk, (int)i, body, step);
            spin_lock_release(&bk->lock);
            return result;
        }
        if (empty < 0 && (!slot->body || age >= win_n)) empty = (int)i;
    }
    /* A saturated bucket degrades new bodies to normal cadence. */
    if (is_bypass && empty >= 0)
        body_dig_insert_slot(bk, empty, body, step);
    else if (!regular)
        result = DIG_FULL;
    spin_lock_release(&bk->lock);
    return result;
}

static int body_dig_allow_hook(void *ev_rbx, void *terrain_rsi, float dig_amount)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    __atomic_fetch_add(&g_hz_hook_stats[HZ_HIT_BODY_DIG].hits, 1ULL, __ATOMIC_RELAXED);
    int outcome = body_dig_allow_hook_impl(ev_rbx, terrain_rsi, dig_amount);
    __atomic_fetch_add(&g_dig_outcomes[outcome].hits, 1ULL, __ATOMIC_RELAXED);
    int r = outcome == DIG_REGULAR || outcome == DIG_IMPACT;
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return r;
}

typedef struct {
    uintptr_t key;
    uint32_t steps[HZ_WIN_CAP];
    float imps[HZ_WIN_CAP];
    uint32_t last_step;
    unsigned int wr;
} BreakableWinSlot;
#define BREAKABLE_BUCKETS 32u
#define BREAKABLE_WAYS 16u
typedef struct __attribute__((aligned(64))) {
    volatile LONG lock;
    volatile uint32_t last_active_step;
    unsigned int cursor;
    BreakableWinSlot slots[BREAKABLE_WAYS];
} BreakableBucket;
static BreakableBucket g_breakable_buckets[BREAKABLE_BUCKETS];

#include "scene_trace.h"
#include "ice_bearing.h"

/* A pending release below the normal threshold has no excess impulse
 * to revert. Use the same synchronous setter on the live solver thread,
 * including zero-load steps. PostSolve still clears its own results. */
static void ice_unloaded(uintptr_t key, uintptr_t ci, unsigned step, unsigned hz, float j, float threshold,
                         BreakableBucket *bk)
{
    int rule = ice_decide(key, ci, step, hz, j, threshold, 0);
    if (rule != ICE_LEAVE && rule != ICE_PRESS && rule != ICE_LIMIT &&
        !(ice_crush && ice_native_break && (ice_wide || j > 0) && ice_active_break(key, ci, step, hz)))
        return;
    spin_lock_acquire(&bk->lock);
    for (unsigned i = 0; i < BREAKABLE_WAYS; i++)
        if (bk->slots[i].key == key) memset(&bk->slots[i], 0, sizeof bk->slots[i]);
    spin_lock_release(&bk->lock);
    ice_native_break(key, ci, 1, j);
}

/* 1/60s sliding-window breakable impulse accumulator across PhysicsHz substeps. */
static float breakable_eval_hook_impl(void *data_rdi, float step_imp_sq, float raw_thresh, uintptr_t instance)
{
    float eff_thresh, j_step, prev_sum = 0.0f, win_sum, rem, cap;
    uint32_t cur_step, win_n;
    uintptr_t key = (uintptr_t)data_rdi;
    unsigned int i, k, bidx;
    int found = -1, empty = -1;
    BreakableBucket *bk;

    if (!isfinite(raw_thresh) || raw_thresh <= 0.0f) return raw_thresh;
    eff_thresh = raw_thresh * g_breakable_scale;
    if (!g_on[G_CORE] || !g_phys_step_ptr) return eff_thresh;
    if (!isfinite(step_imp_sq) || step_imp_sq < 0.0f) return 1e18f;

    win_n = (uint32_t)active_substeps();
    if (win_n < 1u) win_n = 1u;
    if (win_n > HZ_WIN_CAP) win_n = HZ_WIN_CAP;

    cur_step = *g_phys_step_ptr;
    bidx = (unsigned int)(((key >> 5) ^ (key >> 13)) & (BREAKABLE_BUCKETS - 1u));
    bk = &g_breakable_buckets[bidx];
    if (!step_imp_sq || (step_imp_sq <= 1e-8f &&
                         (uint32_t)(cur_step - __atomic_load_n(&bk->last_active_step, __ATOMIC_ACQUIRE)) >= win_n)) {
        if (ice_solo) ice_unloaded(key, instance, cur_step, win_n * 60, sqrtf(step_imp_sq), eff_thresh, bk);
        return 1e18f;
    }

    j_step = sqrtf(step_imp_sq);
    if (!isfinite(j_step) || j_step <= 0.0f) return 1e18f;

    float edge_d2 = 0;
    int edge = ice_edge_armed ? ice_edge_wheel(key, instance, cur_step, &edge_d2) : -1;
    float base = eff_thresh;
    if (edge >= 0) eff_thresh *= .35f;
    spin_lock_acquire(&bk->lock);
    for (i = 0; i < BREAKABLE_WAYS; i++) {
        if (bk->slots[i].key == key) {
            found = (int)i;
            break;
        }
        if (empty < 0 && (bk->slots[i].key == 0u || (uint32_t)(cur_step - bk->slots[i].last_step) >= win_n)) {
            empty = (int)i;
        }
    }
    if (found >= 0) {
        BreakableWinSlot *s = &bk->slots[found];
        for (k = 0; k < win_n; k++) {
            if (s->imps[k] > 0.0f) {
                if ((uint32_t)(cur_step - s->steps[k]) < win_n)
                    prev_sum += s->imps[k];
                else
                    s->imps[k] = 0.0f;
            }
        }
    }
    win_sum = prev_sum + j_step;
    if (win_sum > eff_thresh) {
        if (found >= 0) {
            bk->slots[found].key = 0u;
            for (k = 0; k < HZ_WIN_CAP; k++)
                bk->slots[found].imps[k] = 0.0f;
        }
        spin_lock_release(&bk->lock);
        if (edge >= 0 && ice_enabled()) ice_edge_sample(instance, cur_step, edge, win_sum, base, eff_thresh, edge_d2);
        rem = eff_thresh - prev_sum;
        if (rem < 0.0f) rem = 0.0f;
        cap = j_step * 0.999f;
        if (rem > cap) rem = cap;
        scene_constraint(key, instance, cur_step, win_n, j_step, win_sum, eff_thresh, 1);
        if (ice_decide(key, instance, cur_step, win_n * 60, j_step, eff_thresh, 1) == ICE_HOLD) return 1e18f;
        return rem;
    }
    if (j_step > 1e-4f) {
        BreakableWinSlot *s;
        int same = -1;
        if (found >= 0) {
            s = &bk->slots[found];
        } else {
            unsigned int idx = (empty >= 0) ? (unsigned int)empty : ((bk->cursor++) % BREAKABLE_WAYS);
            s = &bk->slots[idx];
            s->key = key;
            for (k = 0; k < HZ_WIN_CAP; k++) {
                s->steps[k] = 0u;
                s->imps[k] = 0.0f;
            }
            s->wr = 0u;
        }
        for (k = 0; k < win_n; k++) {
            if (s->imps[k] > 0.0f && s->steps[k] == cur_step) {
                same = (int)k;
                break;
            }
        }
        if (same >= 0) {
            s->imps[same] += j_step;
        } else {
            unsigned int w = s->wr % win_n;
            s->steps[w] = cur_step;
            s->imps[w] = j_step;
            s->wr = (w + 1u) % win_n;
        }
        s->last_step = cur_step;
        __atomic_store_n(&bk->last_active_step, cur_step, __ATOMIC_RELEASE);
    }
    spin_lock_release(&bk->lock);
    scene_constraint(key, instance, cur_step, win_n, j_step, win_sum, eff_thresh, 0);
    if (ice_solo) ice_unloaded(key, instance, cur_step, win_n * 60, j_step, eff_thresh, bk);
    return 1e18f;
}

static float breakable_eval_hook(void *data_rdi, float step_imp_sq, float raw_thresh, uintptr_t instance)
{
    float r;
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    __atomic_fetch_add(&g_hz_hook_stats[HZ_HIT_BREAKABLE].hits, 1ULL, __ATOMIC_RELAXED);
    r = breakable_eval_hook_impl(data_rdi, step_imp_sq, raw_thresh, instance);
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return r;
}

#endif /* HZ240_HOOKS_RUNTIME_H */
