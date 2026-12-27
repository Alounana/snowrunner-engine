/*
 * sr_blackbox.c — Flight Recorder Ring Buffer & 6-Rule Physics Anomaly Watchdog
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sr_blackbox.h"
#include "sr_log.h"
#include "sr_history.h"
#include <string.h>
#include <math.h>
#include "../sr_core/sr_common.h"

#define SR_BB_CAP 2048u
#define SR_BB_MASK (SR_BB_CAP - 1u)
#define SR_BB_RULE_COUNT 6u
#define SR_BB_TRUCK_SLOTS 32u
#define SR_BB_GEAR_WINDOW_MS 3000ULL
#define SR_BB_COOLDOWN_MS 30000ULL
#define SR_BB_POST_WINDOW 5000ULL
#define SR_BB_MAX_AUTO_EXP 10u
#define SR_BB_MAX_MAN_EXP 32u
#define SR_BB_GEAR_HIST 8u

typedef struct {
    ULONGLONG now_ms;
    uintptr_t truck;
    float pos[3];
    float linvel[3];
    float angvel[3];
    float spd_3d;
    float dt;
    float throttle;
    float brake;
    float susp_k;
    float susp_d;
    float fdyn_diff;
    float fdyn_eq, fdyn_angle;
    float sky_r;
    float sky_p;
    float lvl_a;
    float flow_dv;
    int32_t gear;
    uint32_t anom_mask;
    uint16_t flags;
    uint16_t susp_hit;
} SrBbSample;

typedef struct {
    uintptr_t truck;
    uintptr_t main_body;
    ULONGLONG last_used_ms;
    ULONGLONG last_sample_ms, last_good_ms;
    ULONGLONG prev_ms;
    float prev_linvel[3];
    int has_prev;
    int32_t prev_gear;
    int has_gear;
    struct {
        ULONGLONG time_ms;
        int up;
    } shifts[SR_BB_GEAR_HIST];
    uint32_t gear_cnt;
    uint32_t gear_wr;
    ULONGLONG imp_win_ms;
    uint32_t imp_win_base;
} BbTruckWatch;

static SrBbSample g_ring[SR_BB_CAP];
static __attribute__((aligned(64))) volatile uint32_t g_write_seq = 0u;
static volatile LONG g_bb_lock = 0;

static BbTruckWatch g_trucks[SR_BB_TRUCK_SLOTS];
static ULONGLONG g_rule_cd_until[SR_BB_RULE_COUNT];
static ULONGLONG g_global_cd_until = 0ULL;

static volatile LONG g_manual_req = 0;
static volatile LONG g_cap_active = 0;
static ULONGLONG g_cap_due_ms = 0ULL;
/* Preserve the trigger independently of the live ring and of delayed polling. */
#define SR_BB_EXPORT_CAP 600u
/* Each file holds a header, a trigger marker and at most 600 formatted rows. */
#define BB_HEADER_BYTES 768u
#define BB_ROW_BYTES 512u
_Static_assert((SR_BB_MAX_AUTO_EXP + SR_BB_MAX_MAN_EXP) * (BB_HEADER_BYTES + 64u + SR_BB_EXPORT_CAP * BB_ROW_BYTES) <=
                   13u * 1024u * 1024u,
               "Physical snapshot quota exceeded");
#define SR_BB_PRE_CAP 199u
#define SR_BB_POST_CAP (SR_BB_EXPORT_CAP - SR_BB_PRE_CAP - 1u)
typedef struct {
    SrBbSample rows[SR_BB_EXPORT_CAP];
    uint32_t count, trigger, last_bin;
} SrBbCapture;
static SrBbCapture g_capture;

static void bb_begin_capture(uint32_t seq)
{
    uint32_t n = seq < SR_BB_PRE_CAP ? seq : SR_BB_PRE_CAP;
    for (uint32_t i = 0; i <= n; ++i)
        g_capture.rows[i] = g_ring[(seq - n + i) & SR_BB_MASK];
    g_capture.trigger = n;
    g_capture.count = n + 1u;
    g_capture.last_bin = 0u;
}

static void bb_append_capture(const SrBbSample *sample)
{
    ULONGLONG start = g_capture.rows[g_capture.trigger].now_ms;
    if (sample->now_ms < start || sample->now_ms - start > SR_BB_POST_WINDOW) return;
    uint32_t bin = (uint32_t)((sample->now_ms - start) * SR_BB_POST_CAP / SR_BB_POST_WINDOW);
    if (bin >= SR_BB_POST_CAP) bin = SR_BB_POST_CAP - 1u;
    if (bin < g_capture.last_bin) return;
    if (g_capture.count == g_capture.trigger + 1u || bin > g_capture.last_bin) {
        g_capture.last_bin = bin;
        g_capture.rows[g_capture.count++] = *sample;
    } else {
        SrBbSample *last = &g_capture.rows[g_capture.count - 1u];
        if (sample->anom_mask || !last->anom_mask) *last = *sample;
    }
}
static unsigned int g_cap_trigger_mask = 0u;
static char g_cap_tag[32];
static char g_cap_time[32];
static char g_cap_summary[384];
static uint32_t g_auto_exports = 0u;
static uint32_t g_manual_exports = 0u;
static SrBbObserver observer;
static unsigned manual_id, serial, auto_id, reported_id, limited_mask;
static ULONGLONG trigger_ms, good_ms;

void sr_bb_observe(SrBbObserver cb)
{
    observer = cb;
}

unsigned sr_bb_capture_id(void)
{
    return manual_id;
}

static void report_capture(const char *kind, const char *detail, unsigned id)
{
    if (observer) observer(kind, detail, id);
}

static const char *anom_primary_tag(unsigned int mask)
{
    if (mask & SR_ANOM_NAN_INF) return "NAN_INF";
    if (mask & SR_ANOM_LAUNCH_SPIKE) return "LAUNCH_SPIKE";
    if (mask & SR_ANOM_SPIN_SPIKE) return "SPIN_SPIKE";
    if (mask & SR_ANOM_SUSP_SATURATE) return "SUSP_SATURATE";
    if (mask & SR_ANOM_GEAR_HUNT) return "GEAR_HUNT";
    if (mask & SR_ANOM_DT_ANOMALY) return "DT_ANOMALY";
    return "UNKNOWN";
}

static char *anom_format_mask(char *p, unsigned int mask)
{
    static const struct {
        unsigned int bit;
        const char *name;
    } names[6] = { { SR_ANOM_NAN_INF, "NAN_INF" },       { SR_ANOM_LAUNCH_SPIKE, "LAUNCH_SPIKE" },
                   { SR_ANOM_SPIN_SPIKE, "SPIN_SPIKE" }, { SR_ANOM_SUSP_SATURATE, "SUSP_SATURATE" },
                   { SR_ANOM_GEAR_HUNT, "GEAR_HUNT" },   { SR_ANOM_DT_ANOMALY, "DT_ANOMALY" } };
    unsigned int i;
    int first = 1;
    for (i = 0u; i < 6u; i++) {
        if (mask & names[i].bit) {
            if (!first) *p++ = '|';
            p = ps(p, names[i].name);
            first = 0;
        }
    }
    if (first) p = ps(p, "NONE");
    return p;
}

static BbTruckWatch *acquire_watch(uintptr_t truck, uintptr_t body, ULONGLONG now_ms)
{
    unsigned int i, empty = SR_BB_TRUCK_SLOTS, oldest = 0u;
    ULONGLONG old_ts = ~0ULL;
    for (i = 0u; i < SR_BB_TRUCK_SLOTS; i++) {
        if (g_trucks[i].truck == truck) {
            /* Rejected dt samples have no body identity. Keep the last known one. */
            if (body && g_trucks[i].main_body && body != g_trucks[i].main_body) {
                empty = i;
                break;
            }
            if (body) g_trucks[i].main_body = body;
            g_trucks[i].last_used_ms = now_ms;
            return &g_trucks[i];
        }
        if (empty == SR_BB_TRUCK_SLOTS && g_trucks[i].truck == 0u) empty = i;
        if (g_trucks[i].last_used_ms < old_ts) {
            old_ts = g_trucks[i].last_used_ms;
            oldest = i;
        }
    }
    /* Avoid cascading LRU misses while every slot is within the longest rule window. */
    if (empty < SR_BB_TRUCK_SLOTS)
        i = empty;
    else if (now_ms >= old_ts && now_ms - old_ts > SR_BB_GEAR_WINDOW_MS)
        i = oldest;
    else
        i = SR_BB_TRUCK_SLOTS - 1u;
    memset(&g_trucks[i], 0, sizeof(g_trucks[i]));
    g_trucks[i].truck = truck;
    g_trucks[i].main_body = body;
    g_trucks[i].last_used_ms = now_ms;
    return &g_trucks[i];
}

static unsigned auto_limit = SR_BB_MAX_AUTO_EXP, manual_limit = SR_BB_MAX_MAN_EXP;
static ULONGLONG cooldown_ms = SR_BB_COOLDOWN_MS;

void sr_bb_configure(unsigned automatic, unsigned manual, unsigned cooldown)
{
    spin_lock_acquire(&g_bb_lock);
    auto_limit = automatic <= SR_BB_MAX_AUTO_EXP ? automatic : SR_BB_MAX_AUTO_EXP;
    manual_limit = manual <= SR_BB_MAX_MAN_EXP ? manual : SR_BB_MAX_MAN_EXP;
    cooldown_ms = cooldown >= 6 && cooldown <= 3600 ? cooldown * 1000ULL : SR_BB_COOLDOWN_MS;
    spin_lock_release(&g_bb_lock);
}

void sr_bb_reset(void)
{
    spin_lock_acquire(&g_bb_lock);
    auto_limit = SR_BB_MAX_AUTO_EXP;
    manual_limit = SR_BB_MAX_MAN_EXP;
    cooldown_ms = SR_BB_COOLDOWN_MS;
    memset(g_ring, 0, sizeof(g_ring));
    __atomic_store_n(&g_write_seq, 0u, __ATOMIC_RELEASE);
    memset(g_trucks, 0, sizeof(g_trucks));
    memset(g_rule_cd_until, 0, sizeof(g_rule_cd_until));
    g_global_cd_until = 0ULL;
    __atomic_store_n(&g_manual_req, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_cap_active, 0, __ATOMIC_RELEASE);
    g_cap_due_ms = 0ULL;
    g_capture.count = 0u;
    g_cap_trigger_mask = 0u;
    g_cap_tag[0] = 0;
    g_cap_summary[0] = 0;
    auto_id = reported_id = limited_mask = 0;
    g_auto_exports = 0u;
    g_manual_exports = 0u;
    spin_lock_release(&g_bb_lock);
}

unsigned int sr_bb_record_and_check(const SrBbInput *in)
{
    unsigned int mask = SR_ANOM_NONE;
    unsigned int new_mask = SR_ANOM_NONE;
    ULONGLONG now_ms;
    int cap_on, do_sample = 0, k_out = 0, d_out = 0;
    unsigned int burst_hits = 0, burst_ms = 0;
    BbTruckWatch *wt;

    if (!in || !in->truck) return 0u;
    now_ms = in->now_ms;

    /* Rule 1: NaN / Inf check */
    if (in->invalid_body || !isfinite(in->pos[0]) || !isfinite(in->pos[1]) || !isfinite(in->pos[2]) ||
        !isfinite(in->linvel[0]) || !isfinite(in->linvel[1]) || !isfinite(in->linvel[2]) || !isfinite(in->angvel[0]) ||
        !isfinite(in->angvel[1]) || !isfinite(in->angvel[2]) || !isfinite(in->spd_3d) || !isfinite(in->dt) ||
        (in->susp_hit && (!isfinite(in->susp_k) || !isfinite(in->susp_d)))) {
        mask |= SR_ANOM_NAN_INF;
    }

    /* Rule 6: Physics dt anomaly */
    if (!(mask & SR_ANOM_NAN_INF)) {
        if (in->dt <= 1e-5f || in->dt >= 0.10f) {
            mask |= SR_ANOM_DT_ANOMALY;
        }
    }

    spin_lock_acquire(&g_bb_lock);
    wt = acquire_watch(in->truck, in->main_body, now_ms);

    /* Rule 2: Launch / velocity spike */
    if (!(mask & (SR_ANOM_NAN_INF | SR_ANOM_DT_ANOMALY))) {
        if (fabsf(in->linvel[1]) > 8.0f || in->spd_3d > 45.0f ||
            in->linvel[0] * in->linvel[0] + in->linvel[2] * in->linvel[2] > 45.f * 45.f) {
            mask |= SR_ANOM_LAUNCH_SPIKE;
        } else if (wt->has_prev && now_ms >= wt->prev_ms && (now_ms - wt->prev_ms) <= 250ULL) {
            float dvx = in->linvel[0] - wt->prev_linvel[0];
            float dvy = in->linvel[1] - wt->prev_linvel[1];
            float dvz = in->linvel[2] - wt->prev_linvel[2];
            if ((dvx * dvx + dvy * dvy + dvz * dvz) > 144.0f) {
                mask |= SR_ANOM_LAUNCH_SPIKE;
            }
        }
        wt->prev_linvel[0] = in->linvel[0];
        wt->prev_linvel[1] = in->linvel[1];
        wt->prev_linvel[2] = in->linvel[2];
        wt->prev_ms = now_ms;
        wt->has_prev = 1;
    }

    /* Rule 3: Spin / frame twist spike */
    if (!(mask & SR_ANOM_NAN_INF)) {
        float wsq = in->angvel[0] * in->angvel[0] + in->angvel[1] * in->angvel[1] + in->angvel[2] * in->angvel[2];
        if (wsq > 100.0f || fabsf(in->fdyn_diff) > 35.0f) {
            mask |= SR_ANOM_SPIN_SPIKE;
        }
    }

    /* Rule 4: Suspension / impact burst saturation */
    if (!(mask & (SR_ANOM_NAN_INF | SR_ANOM_DT_ANOMALY))) {
        k_out = in->susp_hit && (in->susp_k > 6.0f || in->susp_k <= 0.0f);
        d_out = in->susp_hit && (in->susp_d > 8.0f || in->susp_d < 0.0f);
        if (k_out || d_out) {
            mask |= SR_ANOM_SUSP_SATURATE;
        }
        {
            int moving_or_shock = (in->spd_3d > 0.55f || fabsf(in->linvel[1]) > 0.35f) ? 1 : 0;
            if (!moving_or_shock || in->impact_damp_hits < wt->imp_win_base || wt->imp_win_ms == 0ULL ||
                now_ms < wt->imp_win_ms || (now_ms - wt->imp_win_ms) > 1000ULL) {
                wt->imp_win_ms = now_ms;
                wt->imp_win_base = in->impact_damp_hits;
            } else if (in->impact_damp_hits >= wt->imp_win_base && (in->impact_damp_hits - wt->imp_win_base) >= 20u) {
                mask |= SR_ANOM_SUSP_SATURATE;
                burst_hits = in->impact_damp_hits - wt->imp_win_base;
                burst_ms = (unsigned int)(now_ms - wt->imp_win_ms);
                wt->imp_win_ms = now_ms;
                wt->imp_win_base = in->impact_damp_hits;
            }
        }
    }

    /* Rule 5: Gearbox hunting (>= 6 shifts with a direction reversal in 3 seconds) */
    if (!wt->has_gear) {
        wt->prev_gear = in->gear;
        wt->has_gear = 1;
    } else if (in->gear != wt->prev_gear) {
        unsigned int slot = wt->gear_wr % SR_BB_GEAR_HIST;
        wt->shifts[slot].up = in->gear > wt->prev_gear;
        wt->shifts[slot].time_ms = now_ms;
        wt->prev_gear = in->gear;
        wt->gear_wr++;
        if (wt->gear_cnt < SR_BB_GEAR_HIST) wt->gear_cnt++;
        if (wt->gear_cnt >= 6u) {
            uint32_t oldest_idx = (wt->gear_wr - 6u) % SR_BB_GEAR_HIST;
            ULONGLONG t0 = wt->shifts[oldest_idx].time_ms;
            int reversed = 0;
            for (unsigned j = 1; j < 6; j++)
                if (wt->shifts[(oldest_idx + j) % SR_BB_GEAR_HIST].up != wt->shifts[oldest_idx].up) reversed = 1;
            if (reversed && now_ms >= t0 && (now_ms - t0) <= SR_BB_GEAR_WINDOW_MS) {
                mask |= SR_ANOM_GEAR_HUNT;
                wt->gear_cnt = 0u;
                wt->gear_wr = 0u;
            }
        }
    }

    if (!mask) wt->last_good_ms = now_ms;
    cap_on = __atomic_load_n(&g_cap_active, __ATOMIC_RELAXED);
    if (mask != SR_ANOM_NONE) {
        do_sample = 1;
    } else {
        ULONGLONG min_dt = cap_on ? 25ULL : 100ULL;
        if (wt->last_sample_ms == 0ULL || now_ms < wt->last_sample_ms || (now_ms - wt->last_sample_ms) >= min_dt) {
            do_sample = 1;
        }
    }

    if (do_sample) {
        uint32_t seq = __atomic_load_n(&g_write_seq, __ATOMIC_RELAXED);
        SrBbSample *s = &g_ring[seq & SR_BB_MASK];
        wt->last_sample_ms = now_ms;

        s->now_ms = now_ms;
        s->truck = in->truck;
        s->pos[0] = in->pos[0];
        s->pos[1] = in->pos[1];
        s->pos[2] = in->pos[2];
        s->linvel[0] = in->linvel[0];
        s->linvel[1] = in->linvel[1];
        s->linvel[2] = in->linvel[2];
        s->angvel[0] = in->angvel[0];
        s->angvel[1] = in->angvel[1];
        s->angvel[2] = in->angvel[2];
        s->spd_3d = in->spd_3d;
        s->dt = in->dt;
        s->throttle = in->throttle;
        s->brake = in->brake;
        s->susp_k = in->susp_k;
        s->susp_d = in->susp_d;
        s->fdyn_diff = in->fdyn_diff;
        s->fdyn_eq = in->fdyn_eq;
        s->fdyn_angle = in->fdyn_angle;
        s->sky_r = in->sky_r;
        s->sky_p = in->sky_p;
        s->lvl_a = in->lvl_a;
        s->flow_dv = in->flow_dv;
        s->gear = in->gear;
        s->anom_mask = mask;
        s->flags = in->flags;
        s->susp_hit = (uint16_t)(in->susp_hit ? 1u : 0u);
        __atomic_store_n(&g_write_seq, seq + 1u, __ATOMIC_RELEASE);

        if (cap_on) bb_append_capture(s);
        if (mask != SR_ANOM_NONE && !cap_on && now_ms >= g_global_cd_until && g_auto_exports < auto_limit) {
            unsigned int r;
            for (r = 0u; r < SR_BB_RULE_COUNT; r++) {
                if ((mask & (1u << r)) && now_ms >= g_rule_cd_until[r]) {
                    new_mask |= (1u << r);
                }
            }
            if (new_mask != SR_ANOM_NONE) {
                char *p = g_cap_summary;
                const char *tag = anom_primary_tag(new_mask);
                unsigned int ti = 0u;

                while (tag[ti] && ti + 1u < sizeof(g_cap_tag)) {
                    g_cap_tag[ti] = tag[ti];
                    ti++;
                }
                g_cap_tag[ti] = 0;

                for (r = 0u; r < SR_BB_RULE_COUNT; r++) {
                    if (new_mask & (1u << r)) g_rule_cd_until[r] = now_ms + cooldown_ms;
                }
                g_global_cd_until = now_ms + 6000ULL;
                auto_id = __atomic_add_fetch(&serial, 1u, __ATOMIC_RELAXED);
                good_ms = wt->last_good_ms;
                trigger_ms = now_ms;
                bb_begin_capture(seq);
                g_cap_trigger_mask = new_mask;
                *ptime(g_cap_time) = 0;
                g_cap_due_ms = now_ms + SR_BB_POST_WINDOW;
                __atomic_store_n(&g_cap_active, 1, __ATOMIC_RELEASE);

                p = ps(p, "[WRN][ANOM] triggered=");
                p = anom_format_mask(p, new_mask);
                p = ps(p, " truck=");
                p = px(p, (unsigned int)(in->truck >> 32), 8);
                *p++ = ':';
                p = px(p, (unsigned int)in->truck, 8);
                p = ps(p, " spd=");
                p = pf2(p, in->spd_3d * 3.6f);
                p = ps(p, "km/h");
                p = ps(p, " vy=");
                p = pf2(p, in->linvel[1]);
                p = ps(p, " dt_ms=");
                p = pf2(p, in->dt * 1000.0f);
                if (burst_hits) {
                    p = ps(p, " impact_burst=1 impact_steps=");
                    p = pu(p, burst_hits);
                    p = ps(p, " impact_window_ms=");
                    p = pu(p, burst_ms);
                }
                if (k_out) p = ps(p, " susp_k_out=1");
                if (d_out) p = ps(p, " susp_d_out=1");
                if (in->invalid_body) p = ps(p, " invalid_body=1");
                p = ps(p, " (recording +5s post-trigger)");
                *p = 0;
            }
        }
    }

    if (mask && !new_mask && !cap_on) limited_mask |= mask;
    spin_lock_release(&g_bb_lock);

    if (new_mask != SR_ANOM_NONE && sr_log_is_ready()) {
        sr_log_push_ts(SR_LOG_CH_BOOT, 0, g_cap_summary);
    }

    return mask;
}

void sr_bb_manual_disabled(void)
{
    unsigned id = __atomic_add_fetch(&serial, 1u, __ATOMIC_RELAXED);
    report_capture("capture_request", "manual", id);
    report_capture("capture_disabled", "manual", id);
}

void sr_bb_request_manual_export(void)
{
    __atomic_store_n(&g_manual_req, 1, __ATOMIC_RELEASE);
}

/* ------------------------------------------------------------------ */
/* Sample Formatting & File Export                                    */
/* ------------------------------------------------------------------ */
static void format_sample_line(char *out, unsigned int cap, const SrBbSample *s, int is_trigger)
{
    char tmp[512], *p = tmp;
    float wmag = isfinite(s->angvel[0]) && isfinite(s->angvel[1]) && isfinite(s->angvel[2])
                     ? sqrtf(s->angvel[0] * s->angvel[0] + s->angvel[1] * s->angvel[1] + s->angvel[2] * s->angvel[2])
                     : NAN;
    unsigned int n;

    if (is_trigger)
        p = ps(p, ">>> ");
    else
        p = ps(p, "    ");
    p = pu(p, (unsigned int)(s->now_ms & 0xFFFFFFFFu));
    p = ps(p, "ms  g=");
    if (s->gear < 0) {
        *p++ = '-';
        p = pu(p, (unsigned int)(-s->gear));
    } else {
        p = pu(p, (unsigned int)s->gear);
    }
    p = ps(p, " thr=");
    p = pf2(p, s->throttle);
    p = ps(p, " brk=");
    p = pf2(p, s->brake);
    p = ps(p, " spd=");
    p = pf2(p, s->spd_3d * 3.6f);
    p = ps(p, " v=(");
    p = pf2(p, s->linvel[0]);
    *p++ = ',';
    p = pf2(p, s->linvel[1]);
    *p++ = ',';
    p = pf2(p, s->linvel[2]);
    *p++ = ')';
    p = ps(p, " |w|=");
    p = pf2(p, wmag);
    p = ps(p, " dt=");
    p = pf2(p, s->dt * 1000.0f);
    if (s->susp_hit) {
        p = ps(p, " K=");
        p = pf2(p, s->susp_k);
        p = ps(p, " D=");
        p = pf2(p, s->susp_d);
    }
    if (fabsf(s->fdyn_diff) > 0.05f || fabsf(s->fdyn_angle) > 0.05f || fabsf(s->fdyn_eq) > 0.05f) {
        p = ps(p, " eq=");
        p = pf2(p, s->fdyn_eq);
        p = ps(p, " angle=");
        p = pf2(p, s->fdyn_angle);
        p = ps(p, " diff=");
        p = pf2(p, s->fdyn_diff);
    }
    if (s->anom_mask) {
        p = ps(p, " ANOM=");
        p = anom_format_mask(p, s->anom_mask);
    }
    *p++ = '\r';
    *p++ = '\n';

    n = (unsigned int)(p - tmp);
    if (n >= cap) n = cap - 1u;
    memcpy(out, tmp, n);
    out[n] = 0;
}

static HANDLE create_unique_anom_file(const WCHAR *dir, const char *tag_ascii, WCHAR *out_path, unsigned int out_cap)
{
    SYSTEMTIME st;
    WCHAR wtag[32];
    unsigned int i, attempt;

    if (!dir || !dir[0]) return INVALID_HANDLE_VALUE;
    GetLocalTime(&st);
    for (i = 0u; i < 31u && tag_ascii && tag_ascii[i]; i++) {
        wtag[i] = (WCHAR)(unsigned char)tag_ascii[i];
    }
    wtag[i] = 0;

    for (attempt = 0u; attempt < 16u; attempt++) {
        WCHAR fname[80];
        WCHAR full[MAX_PATH + 128];
        WCHAR *p = fname;
        unsigned int k = 0u;
        HANDLE h;

        /* HHMMSS_<TAG>[_n].log */
        *p++ = (WCHAR)(L'0' + (st.wHour / 10u));
        *p++ = (WCHAR)(L'0' + (st.wHour % 10u));
        *p++ = (WCHAR)(L'0' + (st.wMinute / 10u));
        *p++ = (WCHAR)(L'0' + (st.wMinute % 10u));
        *p++ = (WCHAR)(L'0' + (st.wSecond / 10u));
        *p++ = (WCHAR)(L'0' + (st.wSecond % 10u));
        *p++ = L'_';
        for (i = 0u; wtag[i]; i++)
            *p++ = wtag[i];
        if (attempt > 0u) {
            unsigned int n = attempt + 1u;
            *p++ = L'_';
            if (n >= 10u) *p++ = (WCHAR)(L'0' + (n / 10u));
            *p++ = (WCHAR)(L'0' + (n % 10u));
        }
        *p++ = L'.';
        *p++ = L'l';
        *p++ = L'o';
        *p++ = L'g';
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
            sr_history_note(h);
            if (out_path && out_cap) {
                unsigned int oi = 0u;
                while (full[oi] && oi + 1u < out_cap) {
                    out_path[oi] = full[oi];
                    oi++;
                }
                out_path[oi] = 0;
            }
            return h;
        }
    }
    return INVALID_HANDLE_VALUE;
}

static int write_bb_slice_to_handle(HANDLE h, const SrBbSample *rows, uint32_t first, uint32_t count, uint32_t trigger)
{
    char batch[8192];
    unsigned int blen = 0u;
    DWORD wr = 0;

    for (uint32_t i = 0; i < count; i++) {
        char line[BB_ROW_BYTES];
        unsigned int n;
        int is_tr = (i == trigger);
        if (is_tr) {
            if (blen + 64u >= sizeof(batch)) {
                if (!WriteFile(h, batch, blen, &wr, NULL) || wr != blen) return 0;
                blen = 0u;
            }
            static const char marker[] = ">>> TRIGGER <<<\r\n";
            memcpy(batch + blen, marker, sizeof(marker) - 1u);
            blen += (unsigned int)(sizeof(marker) - 1u);
        }
        format_sample_line(line, sizeof(line), &rows[(first + i) & SR_BB_MASK], is_tr);
        n = (unsigned int)strlen(line);
        if (blen + n > sizeof(batch)) {
            if (!WriteFile(h, batch, blen, &wr, NULL) || wr != blen) return 0;
            blen = 0u;
        }
        memcpy(batch + blen, line, n);
        blen += n;
    }
    return !blen || (WriteFile(h, batch, blen, &wr, NULL) && wr == blen);
}

int sr_bb_poll_export(const WCHAR *anomalies_dir, ULONGLONG now_ms, WCHAR *out_path, unsigned int out_cap)
{
    int manual = 0, auto_due = 0, announce = 0, ok = 1;
    unsigned id = 0, notice = 0, mask = 0, limited = 0;
    ULONGLONG good = 0, triggered = 0;
    static ULONGLONG next_limit;
    const char *tag = "MANUAL_F12";
    /* Single watcher owns this snapshot. No disk I/O under the producer lock. */
    static SrBbSample rows[SR_BB_EXPORT_CAP];
    uint32_t count = 0u, trigger = UINT32_MAX;
    char cap_tag[sizeof(g_cap_tag)], cap_time[sizeof(g_cap_time)];
    unsigned int trig_mask = 0u;
    char summary[sizeof(g_cap_summary)];
    WCHAR saved_path[MAX_PATH + 128];
    HANDLE h;

    if (!anomalies_dir || !anomalies_dir[0]) return 0;
    saved_path[0] = 0;

    if (__atomic_exchange_n(&g_manual_req, 0, __ATOMIC_ACQ_REL)) {
        manual_id = id = __atomic_add_fetch(&serial, 1u, __ATOMIC_RELAXED);
        report_capture("capture_request", "manual", id);
        if (g_manual_exports >= manual_limit) {
            report_capture("capture_limited", "manual_budget", id);
            return 0;
        }
        manual = 1;
    }

    spin_lock_acquire(&g_bb_lock);
    if (limited_mask && now_ms >= next_limit) {
        limited = limited_mask;
        limited_mask = 0;
        next_limit = now_ms + 6000;
    }
    if (auto_id && reported_id != auto_id) {
        notice = reported_id = auto_id;
        announce = 1;
        good = good_ms;
        triggered = trigger_ms;
        mask = g_cap_trigger_mask;
    }
    if (!manual && __atomic_load_n(&g_cap_active, __ATOMIC_RELAXED) && now_ms >= g_cap_due_ms) {
        auto_due = 1;
        id = auto_id;
        ++g_auto_exports; /* Reserve the budget before a producer can start another capture. */
        memcpy(cap_tag, g_cap_tag, sizeof(cap_tag));
        memcpy(cap_time, g_cap_time, sizeof(cap_time));
        tag = cap_tag[0] ? cap_tag : "ANOMALY";
        trigger = g_capture.trigger;
        count = g_capture.count;
        memcpy(rows, g_capture.rows, count * sizeof(*rows));
        trig_mask = g_cap_trigger_mask;
        memcpy(summary, g_cap_summary, sizeof(summary));
        __atomic_store_n(&g_cap_active, 0, __ATOMIC_RELEASE);
    } else if (manual) {
        tag = "MANUAL_F12";
        summary[0] = 0;
        uint32_t end_seq = __atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE);
        count = end_seq < SR_BB_EXPORT_CAP ? end_seq : SR_BB_EXPORT_CAP;
        for (uint32_t i = 0; i < count; i++)
            rows[i] = g_ring[(end_seq - count + i) & SR_BB_MASK];
    }
    spin_lock_release(&g_bb_lock);

    if (limited)
        report_capture(auto_limit ? "capture_limited" : "capture_disabled", "automatic_cooldown_or_budget_mask",
                       limited);
    if (announce) {
        char message[512], *q = message;
        q = ps(q, "physics expected=clear actual=");
        q = anom_format_mask(q, mask);
        q = ps(q, " trigger_tick_hex=");
        q = px(q, (unsigned)(triggered >> 32), 8);
        q = px(q, (unsigned)triggered, 8);
        q = ps(q, " last_normal_tick_hex=");
        if (good) {
            q = px(q, (unsigned)(good >> 32), 8);
            q = px(q, (unsigned)good, 8);
        } else
            q = ps(q, "unknown");
        *ps(q, " action=record_only post_ms=5000") = 0;
        report_capture("anomaly", message, notice);
        report_capture("capture_request", "automatic", notice);
    }
    if (!manual && !auto_due) return 0;

    CreateDirectoryW(anomalies_dir, NULL);
    h = create_unique_anom_file(anomalies_dir, tag, saved_path,
                                (unsigned int)(sizeof(saved_path) / sizeof(saved_path[0])));
    if (h == INVALID_HANDLE_VALUE) {
        report_capture("capture_failed", "create", id);
        if (auto_due) {
            spin_lock_acquire(&g_bb_lock);
            if (g_auto_exports) --g_auto_exports;
            spin_lock_release(&g_bb_lock);
        }
        return 0;
    }
    if (out_path && out_cap) {
        unsigned int oi = 0u;
        while (saved_path[oi] && oi + 1u < out_cap) {
            out_path[oi] = saved_path[oi];
            oi++;
        }
        out_path[oi] = 0;
    }

    {
        char hdr[BB_HEADER_BYTES], *p = hdr;
        DWORD wr = 0;
        p = manual ? ptime(p) : ps(p, cap_time);
        if (manual) {
            p = ps(p, "  SR_Engine Blackbox Manual Snapshot (Ctrl+F12)\r\n");
            g_manual_exports++;
        } else {
            p = ps(p, "  SR_Engine Blackbox Anomaly Auto-Capture (mask=");
            p = anom_format_mask(p, trig_mask);
            p = ps(p, ") exported_at=");
            p = ptime(p);
            p = ps(p, "\r\n");
            if (summary[0]) {
                p = ps(p, summary);
                p = ps(p, "\r\n");
            }
        }
        p = pu(ps(p, "capture_id="), id);
        p = ps(
            p,
            "\r\ncolumns: time_ms gear thr brk spd(km/h) linvel(x,y,z) |angvel| dt(ms) [K D eq angle diff ANOM]\r\n");
        p = ps(p, "-------------------------------------------------------------------------------\r\n");
        ok = WriteFile(h, hdr, (DWORD)(p - hdr), &wr, NULL) && wr == (DWORD)(p - hdr);
    }

    ok = ok && write_bb_slice_to_handle(h, rows, 0u, count, trigger) && FlushFileBuffers(h);
    if (!CloseHandle(h) || !ok) {
        if (out_path && out_cap) out_path[0] = 0;
        report_capture("capture_failed", "write_or_flush", id);
        return 0;
    }
    const WCHAR *leaf = saved_path;
    for (const WCHAR *it = saved_path; *it; it++)
        if (*it == L'\\') leaf = it + 1;
    char filename[192];
    report_capture("snapshot",
                   WideCharToMultiByte(CP_UTF8, 0, leaf, -1, filename, sizeof filename, NULL, NULL)
                       ? filename
                       : "filename_unknown",
                   id);

    if (sr_log_is_ready()) {
        char msg[256], *p = msg;
        const WCHAR *base_w = saved_path;
        const WCHAR *scan = saved_path;
        char fname_u8[128];
        int nu = 0;
        while (*scan) {
            if (*scan == L'\\' || *scan == L'/') base_w = scan + 1;
            scan++;
        }
        if (base_w[0]) {
            nu = WideCharToMultiByte(CP_UTF8, 0, base_w, -1, fname_u8, (int)sizeof(fname_u8), NULL, NULL);
        }
        p = ps(p, manual ? "[INF][BB] Ctrl+F12 snapshot saved -> anomalies\\"
                         : "[WRN][ANOM] snapshot saved -> anomalies\\");
        if (nu > 0 && fname_u8[0]) {
            p = ps(p, fname_u8);
        } else {
            p = ps(p, tag);
            p = ps(p, ".log");
        }
        *p = 0;
        sr_log_push_ts(SR_LOG_CH_BOOT, 0, msg);
    }
    return 1;
}

int sr_bb_export_manual_now(const WCHAR *anomalies_dir, ULONGLONG now_ms, unsigned *out_id, char *out_file,
                            unsigned out_file_cap, int *out_reason)
{
    WCHAR saved_path[MAX_PATH + 128];
    if (out_id) *out_id = 0u;
    if (out_file && out_file_cap) out_file[0] = 0;
    if (out_reason) *out_reason = SR_BB_CAP_IO_ERROR;
    if (!anomalies_dir || !anomalies_dir[0]) {
        unsigned id = __atomic_add_fetch(&serial, 1u, __ATOMIC_RELAXED);
        manual_id = id;
        report_capture("capture_request", "manual", id);
        report_capture("capture_failed", "no_dir", id);
        if (out_id) *out_id = id;
        return 0;
    }
    if (g_manual_exports >= manual_limit) {
        unsigned id = __atomic_add_fetch(&serial, 1u, __ATOMIC_RELAXED);
        manual_id = id;
        report_capture("capture_request", "manual", id);
        report_capture("capture_limited", "manual_budget", id);
        if (out_id) *out_id = id;
        if (out_reason) *out_reason = SR_BB_CAP_BUDGET;
        return 0;
    }
    saved_path[0] = 0;
    sr_bb_request_manual_export();
    int ok = sr_bb_poll_export(anomalies_dir, now_ms, saved_path,
                               (unsigned int)(sizeof(saved_path) / sizeof(saved_path[0])));
    if (out_id) *out_id = sr_bb_capture_id();
    if (!ok) {
        if (out_reason) *out_reason = SR_BB_CAP_IO_ERROR;
        return 0;
    }
    if (out_file && out_file_cap) {
        const WCHAR *leaf = saved_path;
        for (const WCHAR *it = saved_path; *it; ++it) {
            if (*it == L'\\' || *it == L'/') leaf = it + 1;
        }
        if (WideCharToMultiByte(CP_UTF8, 0, leaf, -1, out_file, (int)out_file_cap, NULL, NULL) <= 0) {
            out_file[0] = 0;
        }
    }
    if (out_reason) *out_reason = SR_BB_CAP_OK;
    return 1;
}

void sr_bb_dump_recent_to_handle(HANDLE h_file)
{
    uint32_t end_seq;
    static const char hdr[] = "\r\n--- Recent Blackbox Samples (lock-free crash tail) ---\r\n";
    DWORD wr = 0;

    if (h_file == INVALID_HANDLE_VALUE) return;
    end_seq = __atomic_load_n(&g_write_seq, __ATOMIC_ACQUIRE);
    WriteFile(h_file, hdr, (DWORD)(sizeof(hdr) - 1u), &wr, NULL);
    uint32_t count = end_seq < 200u ? end_seq : 200u;
    write_bb_slice_to_handle(h_file, g_ring, end_seq - count, count, UINT32_MAX);
}
