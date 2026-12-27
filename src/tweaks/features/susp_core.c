/*
 * susp_core.c — Per-step dynamic suspension, preload, Zener viscoelastic & chassis coordination
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   - The dynamic suspension redesign (per-step velocity-dependent damping, progressive
 *     spring rate shaping, travel damping zones, bump-stop buffering, and load-aware
 *     preload) draws reference and inspiration from Next Gen Gameplay by andizla
 *     (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only).
 *   - Extensively modified and extended in SR_Engine with split compression/rebound curves,
 *     Zener viscoelastic spring-damper modeling, force-driven paired-impulse rally damping,
 *     multi-Hz (60–360 Hz) invariance, co-op remote-vehicle guards, and live hot-restore.
 */
#include "../tweaks_internal.h"

typedef struct {
    uintptr_t wheel;
    uintptr_t constraint;
    ULONGLONG last_ms;
    float prev_h;
    float prev_v;
    float wrote_k;
    float wrote_d;
    float dmg_k;
    float dmg_d;
    float extra_k_mult;
    float stock_att1;
    float stock_smin;
    float stock_smax;
    float wrote_att1;
    float wrote_smin;
    float wrote_smax;
    float u_load_avg;
    TwkLoadSample calm;
    float preload_m;
    float zener_x1;
    float zener_yield_m;
    float geom_cool_s;
    float geom_ok_s;
    unsigned char valid;
    unsigned char has_wrote;
    unsigned char rally;
    unsigned char has_stock_geom;
    unsigned char has_wrote_preload;
    unsigned char stock_return;
    unsigned char active_susp_lock;
    unsigned char geom_mismatch_cnt;
    unsigned char u_load_init;
    unsigned char zener_init;
} WheelDynState;

#define WHEEL_DYN_MAX 512u
static WheelDynState g_wheel_dyn[WHEEL_DYN_MAX];
static volatile LONG g_wheel_dyn_lock = 0;

/* Caller holds g_wheel_dyn_lock. Eviction and config changes share the same ownership checks. */
static int susp_restore_wheel(WheelDynState *st)
{
    uintptr_t vtbl = g_wheel_vtbl;
    int did_restore = 0;

    if (!st->wheel || !st->constraint || !st->valid) return 0;
    st->rally = 0;
    if (!sr_mem_is_rw(st->constraint, OFF_CON_D + 4u) || !sr_mem_is_rw(st->wheel, OFF_WHEEL_BASE_D + 4u) ||
        vtbl == 0u || *(const uintptr_t *)st->constraint != vtbl ||
        *(const uintptr_t *)(st->wheel + OFF_WHEEL_CONSTRAINT) != st->constraint) {
        st->valid = 0;
        st->has_wrote = 0;
        st->has_wrote_preload = 0;
        return 0;
    }

    if (st->has_wrote_preload && st->has_stock_geom) {
        float ca1 = *(const float *)(st->constraint + OFF_CON_ATT1);
        float csmin = *(const float *)(st->constraint + OFF_CON_SMIN);
        float csmax = *(const float *)(st->constraint + OFF_CON_SMAX);
        if (absf_s(ca1 - st->wrote_att1) <= 0.0005f) {
            *(volatile float *)(st->constraint + OFF_CON_ATT1) = st->stock_att1;
            did_restore = 1;
        }
        if (absf_s(csmin - st->wrote_smin) <= 0.0005f) {
            *(volatile float *)(st->constraint + OFF_CON_SMIN) = st->stock_smin;
            did_restore = 1;
        }
        if (absf_s(csmax - st->wrote_smax) <= 0.0005f) {
            *(volatile float *)(st->constraint + OFF_CON_SMAX) = st->stock_smax;
            did_restore = 1;
        }
    }

    if (st->has_wrote) {
        float base_k = *(const float *)(st->wheel + OFF_WHEEL_BASE_K);
        float base_d = *(const float *)(st->wheel + OFF_WHEEL_BASE_D);
        float cur_k = *(const float *)(st->constraint + OFF_CON_K);
        float cur_d = *(const float *)(st->constraint + OFF_CON_D);
        if (isfinite(base_k) && base_k > 0.0f && base_k <= 10.0f && absf_s(cur_k - st->wrote_k) <= 1e-4f) {
            *(volatile float *)(st->constraint + OFF_CON_K) = base_k * st->dmg_k;
            did_restore = 1;
        }
        if (isfinite(base_d) && base_d > 0.0f && base_d <= 10.0f && absf_s(cur_d - st->wrote_d) <= 1e-4f) {
            *(volatile float *)(st->constraint + OFF_CON_D) = base_d * st->dmg_d;
            did_restore = 1;
        }
    }

    st->has_wrote = 0;
    st->has_wrote_preload = 0;
    st->calm.left = 0;
    st->u_load_init = 0;
    st->preload_m = 0.0f;
    st->zener_yield_m = 0.0f;
    st->zener_init = 0;
    return did_restore;
}

static WheelDynState *wheel_dyn_find_or_alloc_locked(uintptr_t wheel)
{
    unsigned int base = (unsigned int)((wheel >> 6) ^ (wheel >> 15)) & (WHEEL_DYN_MAX - 1u);
    unsigned int p, empty_i = WHEEL_DYN_MAX, lru_i = base;
    ULONGLONG oldest_ms = g_wheel_dyn[base].last_ms;
    for (p = 0u; p < 8u; p++) {
        unsigned int idx = (base + p) & (WHEEL_DYN_MAX - 1u);
        WheelDynState *s = &g_wheel_dyn[idx];
        if (s->wheel == wheel) return s;
        if (s->wheel == 0u && empty_i == WHEEL_DYN_MAX) empty_i = idx;
        if (s->last_ms < oldest_ms) {
            oldest_ms = s->last_ms;
            lru_i = idx;
        }
    }
    return &g_wheel_dyn[(empty_i < WHEEL_DYN_MAX) ? empty_i : lru_i];
}

typedef struct {
    uintptr_t body;
    float ax1;
    float att1;
    float h;
    float x;
    float u;
    float v;
    float k;
    float d;
    float smin;
    float smax;
    float rw;
    float sk;
    float zy;
    unsigned char valid;
} DiagWheelSnap;

typedef struct {
    uintptr_t wheel;
    uintptr_t constraint;
    uintptr_t body;
    WheelDynState *st;
    uintptr_t wbody;
    float base_k;
    float base_d;
    float smin;
    float smax;
    float travel;
    float h;
    float x;
    float u;
    float v;
    float cur_k;
    float cur_d;
    float ax1;
    float att0;
    float att1;
    float att2;
    float mud_d;
    float wat_d;
    float u_load;
    int pair_idx;
    float signed_du;
    unsigned char body_slot;
    unsigned char act_moving;
    unsigned char valid;
} WheelPass;

typedef struct {
    uintptr_t wheel;
    float travel;
    float base_k;
    float base_d;
    float out_k;
    float out_d;
    LONG call_idx;
} SuspInitSnap;

static void susp_update_dmg_ratios(WheelDynState *st, float cur_k, float cur_d, float base_k, float base_d,
                                   int repair_sync)
{
    if (st->has_wrote) {
        if (absf_s(cur_k - st->wrote_k) > 1e-6f && cur_k >= 0.0f)
            st->dmg_k = (cur_k <= 1e-6f) ? 0.0f : clampf_s(cur_k / base_k, 0.05f, 1.0f);
        if (absf_s(cur_d - st->wrote_d) > 1e-6f && cur_d >= 0.0f)
            st->dmg_d = (cur_d <= 1e-6f) ? 0.0f : clampf_s(cur_d / base_d, 0.05f, 1.0f);
    } else {
        /* After releasing the constraint, a repair can restore each channel
         * by a different amount. Consume the pair before either legacy dead band. */
        if (repair_sync && (st->dmg_k < 1 || st->dmg_d < 1) && cur_k > 1e-6f && cur_k <= base_k * 1.001f &&
            cur_d > 1e-6f && cur_d <= base_d * 1.001f) {
            st->dmg_k = minf_s(1, cur_k / base_k);
            st->dmg_d = minf_s(1, cur_d / base_d);
            return;
        }
        if (cur_k >= 0.0f && cur_k < base_k * 0.999f)
            st->dmg_k = (cur_k <= 1e-6f) ? 0.0f : clampf_s(cur_k / base_k, 0.05f, 1.0f);
        if (cur_d >= 0.0f && cur_d < base_d * 0.999f)
            st->dmg_d = (cur_d <= 1e-6f) ? 0.0f : clampf_s(cur_d / base_d, 0.05f, 1.0f);
    }
}

static void susp_apply_tflow_soft_floor(float u_cur, float u_ahead, float v_cur, float soft_w, float dmg_k,
                                        float base_k, float extra_k_mult, float k_cap, float *io_k0,
                                        float *io_comp_damp, SuspTraceInfo *tr)
{
    float k_base_eff = base_k * dmg_k;
    float u_eff = (u_ahead > u_cur) ? u_ahead : u_cur;
    if (dmg_k <= 0.0f || u_eff <= 0.60f) return;
    {
        float sf = level_smoothstep(u_eff, 0.60f, 0.94f);
        float v_slam = (v_cur > 0.15f) ? level_smoothstep(v_cur, 0.15f, 1.20f) : 0.0f;
        float reb_w = (v_cur < 0.0f) ? (1.0f - level_smoothstep(-v_cur, 0.03f, 0.35f)) : 1.0f;
        float k_floor_base = g_tflow_soft_floor * dmg_k;
        float k_floor_slam = minf_s(g_tflow_soft_floor * 1.75f, 0.24f) * dmg_k;
        float k_abs_cap = k_floor_base + (k_floor_slam - k_floor_base) * v_slam;
        float k_mult_cap = k_base_eff * (2.2f + 0.8f * v_slam);
        float k_tgt;
        if (k_abs_cap > k_mult_cap) k_abs_cap = k_mult_cap;
        k_tgt = (k_abs_cap > k_base_eff) ? clampf_s(k_base_eff + (k_abs_cap - k_base_eff) * sf, 0.0f, k_cap) : 0.0f;
        if (k_tgt > k_base_eff) {
            k_tgt = k_base_eff + (k_tgt - k_base_eff) * extra_k_mult * reb_w;
        }
        if (k_tgt > *io_k0) {
            *io_k0 = k_tgt;
            if (g_trace_log && tr && k_tgt > tr->flow_floor_k) {
                tr->flow_floor_k = k_tgt;
                tr->flow_a_hit = 1;
            }
        }
        if (soft_w > 0.05f && v_slam > 0.01f) {
            *io_comp_damp = 1.0f + 1.35f * soft_w * sf * v_slam;
        }
    }
}

static __attribute__((noinline)) void susp_emit_init_cold(const SuspInitSnap *snaps, int cnt)
{
    char buf[384];
    int k;
    for (k = 0; k < cnt; k++) {
        const SuspInitSnap *s = &snaps[k];
        char *p = buf;
        p = ps(p, "[SuspInit] #");
        p = pu(p, (unsigned int)(s->call_idx + 1));
        p = ps(p, ": wheel=");
        p = px(p, (unsigned int)(s->wheel >> 32), 8);
        *p++ = ':';
        p = px(p, (unsigned int)s->wheel, 8);
        p = ps(p, " travel=");
        p = pf2(p, s->travel);
        p = ps(p, " baseK=");
        p = pf2(p, s->base_k);
        p = ps(p, " baseD=");
        p = pf2(p, s->base_d);
        p = ps(p, " outK=");
        p = pf2(p, s->out_k);
        p = ps(p, " outD=");
        p = pf2(p, s->out_d);
        *p = 0;
        log_line(buf);
    }
}

static __attribute__((noinline)) void susp_emit_diag_cold(const DiagWheelSnap snaps[4], unsigned int snap_cnt,
                                                          uintptr_t first_body, uintptr_t second_body, int body_cnt,
                                                          float steer_rad, float spd, float roll_w, float pitch_w,
                                                          float yaw_w, int spike, int has_fdyn_diag, float fdyn_ang,
                                                          float fdyn_eq, float fdyn_k, float fdyn_d, ULONGLONG now)
{
    float twist_deg = 0.0f, bend_deg = 0.0f, artic_deg = 0.0f;
    float roll1_w = 0.0f, twist_w = 0.0f;
    int has_frame = (first_body && second_body);
    int frame_active = 0;
    int want_diag;
    char log_bufs[8][384];
    int log_cnt = 0;

    if (has_frame) {
        const float *c0_0 = (const float *)(first_body + 0x170);
        const float *c1_0 = (const float *)(first_body + 0x180);
        const float *c2_0 = (const float *)(first_body + 0x190);
        const float *c0_1 = (const float *)(second_body + 0x170);
        const float *c1_1 = (const float *)(second_body + 0x180);
        const float *av_1 = (const float *)(second_body + 0x240);
        float u_up = c1_1[0] * c1_0[0] + c1_1[1] * c1_0[1] + c1_1[2] * c1_0[2];
        float u_lat = c1_1[0] * c2_0[0] + c1_1[1] * c2_0[1] + c1_1[2] * c2_0[2];
        float f_fwd = c0_1[0] * c0_0[0] + c0_1[1] * c0_0[1] + c0_1[2] * c0_0[2];
        float f_up = c0_1[0] * c1_0[0] + c0_1[1] * c1_0[1] + c0_1[2] * c1_0[2];
        float f_lat = c0_1[0] * c2_0[0] + c0_1[1] * c2_0[1] + c0_1[2] * c2_0[2];
        float av1_x0 = av_1[0] * c0_0[0] + av_1[1] * c0_0[1] + av_1[2] * c0_0[2];
        twist_deg = atan2f(u_lat, u_up) * 57.2957795f;
        bend_deg = atan2f(f_up, f_fwd) * 57.2957795f;
        artic_deg = atan2f(f_lat, f_fwd) * 57.2957795f;
        roll1_w = av_1[0] * c0_1[0] + av_1[1] * c0_1[1] + av_1[2] * c0_1[2];
        twist_w = av1_x0 - roll_w;
        if (isfinite(twist_deg) && isfinite(twist_w) &&
            ((spd > 0.35f && absf_s(twist_deg) > 1.5f) || absf_s(twist_w) > 0.15f)) {
            frame_active = 1;
        }
    }
    want_diag = (spd > 0.35f && absf_s(steer_rad) > 0.15f) || frame_active;
    if (want_diag) {
        ULONGLONG min_gap = 25ULL;
        int need = 1 + (has_frame ? 1 : 0) + (int)snap_cnt;
        if (now - g_diag_last_ms >= min_gap && g_diag_logs < 400 && need <= 8) {
            LONG seq = InterlockedIncrement(&g_diag_logs);
            if (seq <= 400) {
                char *p = log_bufs[log_cnt++];
                unsigned int si;
                int k;
                g_diag_last_ms = now;
                p = ps(p, "diag #");
                p = pu(p, (unsigned int)seq);
                p = ps(p, " steer=");
                p = pf2(p, steer_rad);
                p = ps(p, " spd=");
                p = pf2(p, spd);
                p = ps(p, " rollW=");
                p = pf2(p, roll_w);
                p = ps(p, " pitchW=");
                p = pf2(p, pitch_w);
                p = ps(p, " yawW=");
                p = pf2(p, yaw_w);
                p = ps(p, " bodies=");
                p = pu(p, (unsigned int)body_cnt);
                if (spike) p = ps(p, " SPIKE");
                *p = 0;
                if (has_frame) {
                    p = log_bufs[log_cnt++];
                    p = ps(p, "  FRAME: b1=");
                    p = px(p, (unsigned int)second_body, 8);
                    p = ps(p, " twist=");
                    p = pf2(p, twist_deg);
                    p = ps(p, "deg bend=");
                    p = pf2(p, bend_deg);
                    p = ps(p, "deg artic=");
                    p = pf2(p, artic_deg);
                    p = ps(p, "deg r1=");
                    p = pf2(p, roll1_w);
                    p = ps(p, " twW=");
                    p = pf2(p, twist_w);
                    if (has_fdyn_diag) {
                        p = ps(p, " hA=");
                        p = pf2(p, fdyn_ang);
                        p = ps(p, " eq=");
                        p = pf2(p, fdyn_eq);
                        p = ps(p, " fK=");
                        p = pf2(p, fdyn_k / 1000.0f);
                        *p++ = 'k';
                        p = ps(p, " fD=");
                        p = pf2(p, fdyn_d / 1000.0f);
                        *p++ = 'k';
                    }
                    *p = 0;
                }
                for (si = 0; si < snap_cnt; si++) {
                    const DiagWheelSnap *sn = &snaps[si];
                    p = log_bufs[log_cnt++];
                    p = ps(p, "  W");
                    p = pu(p, si);
                    p = ps(p, ": b=");
                    p = px(p, (unsigned int)sn->body, 8);
                    p = ps(p, " ax1=");
                    p = pf2(p, sn->ax1);
                    p = ps(p, " att1=");
                    p = pf2(p, sn->att1);
                    p = ps(p, " x=");
                    p = pf2(p, sn->x);
                    p = ps(p, " u=");
                    p = pf2(p, sn->u);
                    p = ps(p, " v=");
                    p = pf2(p, sn->v);
                    p = ps(p, " K=");
                    p = pf2(p, sn->k);
                    p = ps(p, " D=");
                    p = pf2(p, sn->d);
                    p = ps(p, " sm=");
                    p = pf2(p, sn->smin);
                    *p++ = '/';
                    p = pf2(p, sn->smax);
                    p = ps(p, " rw=");
                    p = pf2(p, sn->rw);
                    p = ps(p, " sk=");
                    p = pf2(p, sn->sk);
                    if (g_susp_zener) {
                        p = ps(p, " zy=");
                        p = pf2(p, sn->zy);
                    }
                    *p = 0;
                }
                for (k = 0; k < log_cnt; k++) {
                    log_line(log_bufs[k]);
                }
            }
        }
    }
}

void susp_chassis_step(TruckContext *ctx, const TruckFrameSnapshot *snap, SuspTraceInfo *tr)
{
    uintptr_t vehicle, begin, end;
    void *action;
    float throttle, brake, dt;
    unsigned int count, i;
    uintptr_t vtbl = g_wheel_vtbl;
    SuspInitSnap init_snaps[8];
    int init_snap_cnt = 0;
    int is_trailer, is_player;
    int32_t gear;
    int dyn_on = g_on[G_SUSP_DYN];
    int sky_on = g_skyhook_on && (g_skyhook_roll > 0.0f || g_skyhook_pitch > 0.0f);
    int level_on;
    int tflow_on = g_tflow_on;
    int diag_on = g_diag_log;
    int frame_dyn_on, frame_on;
    float steer_rad = 0.0f;
    uintptr_t bodies[4];
    unsigned char body_grounded[4] = { 0, 0, 0, 0 };
    unsigned contact_mask = 0;
    float front_u_max[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float front_v_max[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    int veh_grounded = 0;
    uintptr_t first_body = 0, second_body = 0;
    int body_cnt = 0;
    int bi, bj;
    float spd = 0.0f, roll_w = 0.0f, pitch_w = 0.0f, yaw_w = 0.0f;
    int has_fdyn_diag = 0;
    float fdyn_ang = 0.0f, fdyn_eq = 0.0f, fdyn_k = 0.0f, fdyn_d = 0.0f;
    int spike = 0;
    int veh_act_moving = 0;
    DiagWheelSnap snaps[4];
    WheelPass wp[32];
    RallyStep rally;
    rally.count = rally.mount_count = 0;
    unsigned int snap_cnt = 0;
    ULONGLONG now_ms;
    int is_240, has_soft_eff_patch;
    int prof_on = g_offroad_prof;
    int baseline = twk_offroad_baseline_active();
    float k_cap, d_cap;
    TwkSuspDamperParams dp;
    TwkSuspZoneParams zp;

    memset(tr, 0, sizeof(*tr));
    tr->k_max = 1.0f;
    tr->d_max = 1.0f;
    tr->d_min = 1.0f;
    tr->sway_max = 1.0f;

    if (!snap || !ptr_ok(snap->truck) || !ptr_ok(snap->action)) return;
    vehicle = snap->truck;
    action = (void *)snap->action;
    throttle = snap->throttle;
    brake = snap->brake;
    dt = snap->dt;
    now_ms = snap->now_ms;

    is_trailer = snap->is_trailer;
    is_player = snap->is_player;
    int repair_sync = g_enabled && g_susp_repair_sync && !baseline && is_player && !is_trailer && !snap->is_remote;
    int force_on = g_enabled && dyn_on && g_susp_force && !baseline && is_player && !is_trailer && !snap->is_remote &&
                   snap->has_body && dt >= .0005f && dt <= .025f;
    gear = snap->gear;
    level_on = !is_trailer && is_player && g_level_assist_on && g_level_strength > 0.0f && g_get_phys_mgr_fn &&
               g_world_cast_ray_fn;
    frame_dyn_on = !is_trailer && g_frame_dynamic;
    frame_on = !is_trailer && (frame_dyn_on || g_frame_torsion_damping > 0.0f);
    is_240 = twk_high_rate_dt(dt);
    has_soft_eff_patch = (is_240 && g_soft_eff_site && (*(volatile const unsigned char *)g_soft_eff_site == 0xE9u));
    k_cap = (is_240 && !has_soft_eff_patch) ? 1.0f : 0.35f;
    if (has_soft_eff_patch && dt > 1e-4f) {
        float soft_d_scale = clampf_s(1.0f / (120.0f * dt), 1.0f, 3.0f);
        d_cap = 0.78f * soft_d_scale;
    } else {
        d_cap = 0.78f;
    }

    if (!vtbl || (!dyn_on && !sky_on && !level_on && !frame_on && !diag_on && !tflow_on && !prof_on)) return;
    begin = snap->wheels_beg;
    end = snap->wheels_end;
    if (!ptr_ok(begin) || end <= begin || ((end - begin) & 7u) != 0u || (end - begin) > 32u * 8u) return;
    count = (unsigned int)((end - begin) >> 3);
    if (prof_on && is_player && !is_trailer && !snap->is_remote && snap->has_body) {
        tr->ride_count = count;
        tr->ride_pre_vy = tr->ride_post_vy = NAN;
    }
    {
        uint32_t veh_act_cur = *(const uint32_t *)(vehicle + OFF_TRUCK_ACT_CUR);
        uint32_t veh_act_tgt = *(const uint32_t *)(vehicle + OFF_TRUCK_ACT_TGT);
        veh_act_moving = (veh_act_cur == 3u) || (veh_act_cur != veh_act_tgt);
    }

    if (diag_on || g_trace_log || frame_dyn_on || (dyn_on && (g_susp_sway_bar > 0.0f || g_susp_zener))) {
        float sr = *(const float *)((const unsigned char *)action + OFF_ACT_STEER_RAD);
        if (isfinite(sr) && absf_s(sr) <= 3.2f) steer_rad = sr;
    }
    if (diag_on) {
        for (i = 0; i < 4; i++)
            snaps[i].valid = 0;
    }

    dp.comp_low = g_susp_comp_low;
    dp.comp_high = g_susp_comp_high;
    dp.comp_curve = g_susp_comp_curve;
    dp.reb_low = g_susp_reb_low;
    dp.reb_high = g_susp_reb_high;
    dp.reb_curve = g_susp_reb_curve;
    dp.knee = g_susp_damper_knee;

    zp.damping_zones = g_susp_damping_zones;
    zp.zone_from = g_susp_zone_from;
    zp.zone_to = g_susp_zone_to;
    zp.zone_soft = g_susp_zone_soft;
    zp.zone_firm = g_susp_zone_firm;
    zp.bump_damping = g_susp_bump_damping;
    zp.deep_reb_lock = g_susp_deep_reb_lock;

    float w_steer_g = 0.0f;
    float body_w_lat[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    unsigned char body_c2_compat[4][4];
    int kdss_pos_idx[4][2];
    float kdss_pos_val[4][2];
    int kdss_neg_idx[4][2];
    float kdss_neg_val[4][2];

    spin_lock_acquire(&g_wheel_dyn_lock);
    for (i = 0; i < count; i++) {
        uintptr_t wmodel, wheel, constraint, body, wbody;
        const float *wpos, *wcom, *wlv, *wav, *bup, *bpos, *bcom, *blv, *bav, *att, *ax;
        float base_k, base_d, raw_smin, raw_smax, raw_att1, smin, smax, travel, h, v, dv;
        float x, u, cur_k, cur_d;
        WheelDynState *st = NULL;
        unsigned char bslot = 255u;
        unsigned geom_changed = 0;
        float observed_max = 0, prior_max = 0;

        wp[i].valid = 0;
        wmodel = *(const uintptr_t *)(begin + (uintptr_t)i * 8u);
        if (!ptr_ok(wmodel)) continue;
        wheel = *(const uintptr_t *)(wmodel + OFF_WMODEL_WHEEL);
        if (!ptr_ok(wheel)) continue;
        constraint = *(const uintptr_t *)(wheel + OFF_WHEEL_CONSTRAINT);
        if (!ptr_ok(constraint)) continue;
        if (*(const uintptr_t *)constraint != vtbl) continue;
        body = *(const uintptr_t *)(wheel + OFF_WHEEL_CHASSIS_BODY);
        if (!ptr_ok(body)) continue;

        if (dyn_on || diag_on || g_trace_log || frame_on || sky_on || level_on || tflow_on || prof_on) {
            if (body_cnt == 0) {
                bodies[0] = body;
                first_body = body;
                body_cnt = 1;
                bslot = 0u;
                if (diag_on || g_trace_log || frame_on) {
                    const float *c0 = (const float *)(body + OFF_BODY_XFORM_C0);
                    const float *c1 = (const float *)(body + OFF_BODY_XFORM_C1);
                    const float *c2 = (const float *)(body + OFF_BODY_XFORM_C2);
                    const float *lv = (const float *)(body + OFF_BODY_LINVEL);
                    const float *av = (const float *)(body + OFF_BODY_ANGVEL);
                    float v2 = lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2];
                    if (isfinite(v2) && v2 >= 0.0f && v2 < 10000.0f) spd = sqrtf(v2);
                    if (diag_on) {
                        roll_w = av[0] * c0[0] + av[1] * c0[1] + av[2] * c0[2];
                        pitch_w = av[0] * c2[0] + av[1] * c2[1] + av[2] * c2[2];
                        yaw_w = av[0] * c1[0] + av[1] * c1[1] + av[2] * c1[2];
                    }
                }
            } else {
                int found = 0;
                for (bi = 0; bi < body_cnt; bi++) {
                    if (bodies[bi] == body) {
                        found = 1;
                        bslot = (unsigned char)bi;
                        break;
                    }
                }
                if (!found && body_cnt < 4) {
                    bslot = (unsigned char)body_cnt;
                    bodies[body_cnt++] = body;
                    if (!second_body) second_body = body;
                }
            }
        }
        if (!dyn_on && !diag_on && !sky_on && !level_on && !tflow_on && !prof_on) continue;
        wbody = *(const uintptr_t *)(wheel + OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(wbody)) continue;

        base_k = *(const float *)(wheel + OFF_WHEEL_BASE_K);
        base_d = *(const float *)(wheel + OFF_WHEEL_BASE_D);
        if (!(base_k > 0.0f && base_k <= 10.0f && base_d > 0.0f && base_d <= 10.0f)) continue;

        raw_smin = *(const float *)(constraint + OFF_CON_SMIN);
        raw_smax = *(const float *)(constraint + OFF_CON_SMAX);

        wpos = (const float *)(wbody + OFF_BODY_POS);
        bup = (const float *)(body + OFF_BODY_XFORM_C1);
        bpos = (const float *)(body + OFF_BODY_POS);
        att = (const float *)(constraint + OFF_CON_ATT);
        ax = (const float *)(constraint + OFF_CON_AXIS);
        if (!(absf_s(ax[1]) > 0.05f && absf_s(ax[1]) <= 1.5f)) continue;

        raw_att1 = att[1];
        h = (wpos[0] - bpos[0]) * bup[0] + (wpos[1] - bpos[1]) * bup[1] + (wpos[2] - bpos[2]) * bup[2];
        if (!(h >= -50.0f && h <= 50.0f && raw_att1 >= -20.0f && raw_att1 <= 20.0f && isfinite(raw_smin) &&
              isfinite(raw_smax)))
            continue;
        cur_k = *(const float *)(constraint + OFF_CON_K);
        cur_d = *(const float *)(constraint + OFF_CON_D);
        if (!isfinite(cur_k) || !isfinite(cur_d)) continue;

        st = wheel_dyn_find_or_alloc_locked(wheel);
        if (st->wheel != wheel) {
            if (st->wheel) susp_restore_wheel(st);
            memset(st, 0, sizeof(*st));
            st->wheel = wheel;
            st->constraint = constraint;
            st->last_ms = now_ms;
            st->prev_h = h;
            st->dmg_k = 1.0f;
            st->dmg_d = 1.0f;
            st->extra_k_mult = 1.0f;
            st->stock_att1 = raw_att1;
            st->stock_smin = raw_smin;
            st->stock_smax = raw_smax;
            st->has_stock_geom = 1;
            st->valid = 1;
            continue;
        }
        {
            if (baseline || !dyn_on || now_ms - st->last_ms > 300) st->calm.left = 0;
            int need_full_reset = (st->constraint != constraint || !st->valid || !st->has_stock_geom);
            if (!need_full_reset && st->last_ms != 0 && now_ms >= st->last_ms && (now_ms - st->last_ms) > 2000ULL) {
                int looks_live = 0;
                if (st->has_wrote && (absf_s(cur_k - st->wrote_k) <= 1e-4f) && (absf_s(cur_d - st->wrote_d) <= 1e-4f))
                    looks_live = 1;
                if (st->has_wrote_preload && absf_s(raw_att1 - st->wrote_att1) <= 0.0005f &&
                    absf_s(raw_smin - st->wrote_smin) <= 0.0005f)
                    looks_live = 1;
                if (looks_live) {
                    st->last_ms = now_ms;
                    st->prev_h = h;
                    st->prev_v = 0.0f;
                    st->zener_init = 0;
                    continue;
                }
                need_full_reset = 1;
            }
            if (need_full_reset) {
                st->constraint = constraint;
                st->last_ms = now_ms;
                st->prev_h = h;
                st->prev_v = 0.0f;
                st->dmg_k = 1.0f;
                st->dmg_d = 1.0f;
                st->extra_k_mult = 1.0f;
                st->has_wrote = 0;
                st->rally = 0;
                st->stock_att1 = raw_att1;
                st->stock_smin = raw_smin;
                st->stock_smax = raw_smax;
                st->has_stock_geom = 1;
                st->has_wrote_preload = 0;
                st->stock_return = 0;
                st->active_susp_lock = 0;
                st->geom_cool_s = 0.0f;
                st->geom_ok_s = 0.0f;
                st->geom_mismatch_cnt = 0;
                st->calm.left = 0;
                st->u_load_init = 0;
                st->u_load_avg = 0.0f;
                st->preload_m = 0.0f;
                st->zener_x1 = 0.0f;
                st->zener_yield_m = 0.0f;
                st->zener_init = 0;
                st->valid = 1;
                continue;
            }
        }
        if (!dyn_on && (st->has_wrote_preload || (st->has_wrote && (!tflow_on || g_tflow_soft_floor <= 0.001f)))) {
            susp_restore_wheel(st);
            raw_att1 = att[1];
            raw_smin = *(const float *)(constraint + OFF_CON_SMIN);
            raw_smax = *(const float *)(constraint + OFF_CON_SMAX);
            cur_k = *(const float *)(constraint + OFF_CON_K);
            cur_d = *(const float *)(constraint + OFF_CON_D);
        }
        if (absf_s(h - st->prev_h) > 0.5f) {
            st->last_ms = now_ms;
            st->prev_h = h;
            st->prev_v = 0.0f;
            st->extra_k_mult = 1.0f;
            st->zener_yield_m = 0.0f;
            st->zener_init = 0;
            continue;
        }
        st->last_ms = now_ms;

        {
            int act_moving = veh_act_moving || (*(const uint32_t *)(wheel + OFF_WHEEL_ACT_STATE) == 3u);
            wp[i].act_moving = (unsigned char)act_moving;
            /* Once the restored geometry changes, revoke the exception for the
             * entire hold. Never infer ownership from time spent stationary. */
            if (st->stock_return &&
                (raw_att1 != st->stock_att1 || raw_smin != st->stock_smin || raw_smax != st->stock_smax || cur_k <= 0 ||
                 cur_d <= 0 || !force_on || !g_susp_stock_return))
                st->stock_return = 0;
            int broken = repair_sync && cur_k == 0 && cur_d == 0;
            if (act_moving || broken) {
                if (st->has_wrote_preload) {
                    if (absf_s(raw_att1 - st->wrote_att1) <= 0.0003f) {
                        *(volatile float *)(constraint + OFF_CON_ATT1) = st->stock_att1;
                        raw_att1 = st->stock_att1;
                    }
                    if (absf_s(raw_smin - st->wrote_smin) <= 0.0003f) {
                        *(volatile float *)(constraint + OFF_CON_SMIN) = st->stock_smin;
                        raw_smin = st->stock_smin;
                    }
                    if (absf_s(raw_smax - st->wrote_smax) <= 0.0003f) {
                        *(volatile float *)(constraint + OFF_CON_SMAX) = st->stock_smax;
                        raw_smax = st->stock_smax;
                    }
                    st->has_wrote_preload = 0;
                    st->preload_m = 0.0f;
                    st->calm.left = 0;
                    st->u_load_init = 0;
                    st->u_load_avg = 0.0f;
                }
                st->zener_yield_m = 0.0f;
                st->zener_init = 0;
                st->stock_return = 0;
                /* Damage alone never clears a pre-existing geometry lock. */
                if (act_moving) {
                    st->active_susp_lock = 0;
                    st->geom_mismatch_cnt = 0;
                    st->geom_cool_s = 0.25f;
                }
                st->geom_ok_s = 0.0f;
                st->stock_att1 = raw_att1;
                st->stock_smin = raw_smin;
                st->stock_smax = raw_smax;
            } else if (st->geom_cool_s > 0.0f) {
                if (absf_s(raw_att1 - st->stock_att1) > 0.0003f || absf_s(raw_smin - st->stock_smin) > 0.0003f ||
                    absf_s(raw_smax - st->stock_smax) > 0.0003f) {
                    st->geom_cool_s = 0.50f;
                } else {
                    st->geom_cool_s -= dt;
                    if (st->geom_cool_s < 0.0f) st->geom_cool_s = 0.0f;
                }
                st->stock_att1 = raw_att1;
                st->stock_smin = raw_smin;
                st->stock_smax = raw_smax;
            } else if (st->has_wrote_preload && !st->active_susp_lock) {
                geom_changed = (absf_s(raw_att1 - st->wrote_att1) > .0003f ? 1u : 0u) |
                               (absf_s(raw_smin - st->wrote_smin) > .0003f ? 2u : 0u) |
                               (absf_s(raw_smax - st->wrote_smax) > .0003f ? 4u : 0u);
                if (geom_changed) {
                    observed_max = raw_smax;
                    prior_max = st->stock_smax;
                    /* Compare with the pre-mismatch stock value, before adoption.
                     * This only permits force dispatch, never a geometry write. */
                    st->stock_return = g_susp_stock_return && force_on && geom_changed == 4u &&
                                       raw_smax == st->stock_smax && raw_smax >= 0 && cur_k > 0 && cur_d > 0;
                    if (absf_s(raw_att1 - st->wrote_att1) <= 0.0003f) {
                        *(volatile float *)(constraint + OFF_CON_ATT1) = st->stock_att1;
                        raw_att1 = st->stock_att1;
                    }
                    if (absf_s(raw_smin - st->wrote_smin) <= 0.0003f) {
                        *(volatile float *)(constraint + OFF_CON_SMIN) = st->stock_smin;
                        raw_smin = st->stock_smin;
                    }
                    if (absf_s(raw_smax - st->wrote_smax) <= 0.0003f) {
                        *(volatile float *)(constraint + OFF_CON_SMAX) = st->stock_smax;
                        raw_smax = st->stock_smax;
                    }
                    st->has_wrote_preload = 0;
                    st->preload_m = 0.0f;
                    st->calm.left = 0;
                    st->u_load_init = 0;
                    st->u_load_avg = 0.0f;
                    st->zener_yield_m = 0.0f;
                    st->zener_init = 0;
                    st->geom_ok_s = 0.0f;
                    st->stock_att1 = raw_att1;
                    st->stock_smin = raw_smin;
                    st->stock_smax = raw_smax;
                    if (st->geom_mismatch_cnt < 255u) st->geom_mismatch_cnt++;
                    if (st->geom_mismatch_cnt >= 3u) {
                        st->active_susp_lock = 1;
                    } else {
                        st->geom_cool_s = 0.50f;
                    }
                } else {
                    st->geom_ok_s += dt;
                    if (st->geom_ok_s >= 1.0f) {
                        st->geom_mismatch_cnt = 0;
                        st->geom_ok_s = 1.0f;
                    }
                }
            } else {
                st->stock_att1 = raw_att1;
                st->stock_smin = raw_smin;
                st->stock_smax = raw_smax;
            }
        }

        smin = st->stock_smin;
        smax = st->stock_smax;
        travel = (smin < 0.0f && smin > -5.0f) ? -smin : 0.0f;

        st->prev_h = h;
        wcom = (const float *)(wbody + OFF_BODY_COM);
        wlv = (const float *)(wbody + OFF_BODY_LINVEL);
        wav = (const float *)(wbody + OFF_BODY_ANGVEL);
        bcom = (const float *)(body + OFF_BODY_COM);
        blv = (const float *)(body + OFF_BODY_LINVEL);
        bav = (const float *)(body + OFF_BODY_ANGVEL);
        {
            float rwx = wpos[0] - wcom[0], rwy = wpos[1] - wcom[1], rwz = wpos[2] - wcom[2];
            float vwx = wlv[0] + (wav[1] * rwz - wav[2] * rwy);
            float vwy = wlv[1] + (wav[2] * rwx - wav[0] * rwz);
            float vwz = wlv[2] + (wav[0] * rwy - wav[1] * rwx);
            float rbx = wpos[0] - bcom[0], rby = wpos[1] - bcom[1], rbz = wpos[2] - bcom[2];
            float vbx = blv[0] + (bav[1] * rbz - bav[2] * rby);
            float vby = blv[1] + (bav[2] * rbx - bav[0] * rbz);
            float vbz = blv[2] + (bav[0] * rby - bav[1] * rbx);
            v = (vwx - vbx) * bup[0] + (vwy - vby) * bup[1] + (vwz - vbz) * bup[2];
        }
        if (!(isfinite(v) && v >= -100.0f && v <= 100.0f)) continue;
        dv = v - st->prev_v;
        if (i < 2 && (absf_s(dv) > 0.15f || (st->prev_v * v < -0.0005f))) spike = 1;
        st->prev_v = v;

        x = (h - st->stock_att1) / ax[1];
        u = (travel > 0.0f) ? clampf_s(-x / travel, 0.0f, 1.0f) : 0.0f;

        wp[i].wheel = wheel;
        wp[i].wbody = wbody;
        wp[i].constraint = constraint;
        wp[i].body = body;
        wp[i].st = st;
        wp[i].base_k = base_k;
        wp[i].base_d = base_d;
        wp[i].smin = smin;
        wp[i].smax = smax;
        wp[i].travel = travel;
        wp[i].h = h;
        wp[i].x = x;
        wp[i].u = u;
        wp[i].v = v;
        if (prof_on && is_player && !is_trailer && !snap->is_remote && travel > 0.01f && base_d > 1e-4f)
            tr->ride[i] =
                (RideSample){ .wheel_body = wbody,
                              .geom_changed = geom_changed,
                              .geom_state =
                                  (st->geom_cool_s > 0 ? 1u : 0u) | (st->active_susp_lock ? 2u : 0u) |
                                  (st->stock_return && (st->geom_cool_s > 0 || st->active_susp_lock) ? 4u : 0u) |
                                  (wp[i].act_moving ? 8u : 0u) | (geom_changed && observed_max == prior_max ? 16u : 0u),
                              .raw_smax = observed_max,
                              .stock_smax = prior_max,
                              .wrote_smax = st->wrote_smax,
                              .constraint = constraint,
                              .mount = body,
                              .wheel_vy = wlv[1],
                              .clearance = sr_rd_f32(wheel, OFF_WHEEL_CLEARANCE),
                              .skip = baseline ? RIDE_BASELINE : (!force_on ? RIDE_OFF : RIDE_NO_DISPATCH),
                              .d = cur_d / base_d,
                              .u = u,
                              .v = v,
                              .grounded = sr_rd_u8(wheel, OFF_WHEEL_GROUNDED) != 0 };
        wp[i].cur_k = cur_k;
        wp[i].cur_d = cur_d;
        wp[i].ax1 = ax[1];
        wp[i].att0 = att[0];
        wp[i].att1 = st->stock_att1;
        wp[i].att2 = att[2];
        if (travel > 0.01f && st->has_wrote && base_k * st->dmg_k > 1e-6f) {
            float eff_sp = clampf_s(cur_k / (base_k * st->dmg_k), 0.20f, 3.0f);
            wp[i].u_load = clampf_s(eff_sp * (u + (st->preload_m - st->zener_yield_m) / travel), 0.0f, 1.20f);
        } else {
            wp[i].u_load = u;
        }
        {
            float md = *(const float *)(wheel + OFF_WHEEL_MUD_DEPTH);
            float wd = *(const float *)(wheel + OFF_WHEEL_WATER_DEPTH);
            wp[i].mud_d = (isfinite(md) && md > 0.0f && md < 50.0f) ? md : 0.0f;
            wp[i].wat_d = (isfinite(wd) && wd > 0.0f && wd < 50.0f) ? wd : 0.0f;
        }
        wp[i].body_slot = bslot;
        wp[i].valid = 1;
    }

    if ((tflow_on || prof_on || g_chassis_skid_on) && body_cnt > 0) {
        float min_att0[4], max_att0[4];
        unsigned char has_att0[4] = { 0, 0, 0, 0 };
        float u_all_max = 0.0f, u_front_all = 0.0f, u_rear_all = 0.0f, v_front_all = 0.0f;
        float sum_mud = 0.0f, sum_wat = 0.0f;
        int cnt_valid = 0, bump_cnt = 0;

        for (bi = 0; bi < 4; bi++) {
            min_att0[bi] = 0.0f;
            max_att0[bi] = 0.0f;
        }
        for (i = 0; i < count; i++) {
            if (!wp[i].valid) continue;
            cnt_valid++;
            if (sr_rd_u8(wp[i].wheel, OFF_WHEEL_GROUNDED)) {
                tr->grounded_wheels++;
                if (wp[i].body_slot < body_cnt) contact_mask |= 1u << wp[i].body_slot;
            }
            if (wp[i].u > u_all_max) u_all_max = wp[i].u;
            if (wp[i].u >= 0.90f) bump_cnt++;
            if (wp[i].u > 0.02f) {
                veh_grounded = 1;
                tr->veh_grounded = 1;
            }
            if (tr->wheel_mud_cnt < 16) {
                tr->wheel_mud[tr->wheel_mud_cnt++] = wp[i].mud_d;
            }
            if (baseline && prof_on) {
                float rk = (wp[i].base_k > 1e-4f) ? (wp[i].cur_k / wp[i].base_k) : 1.0f;
                float rd = (wp[i].base_d > 1e-4f) ? (wp[i].cur_d / wp[i].base_d) : 1.0f;
                if (rk > tr->k_max) tr->k_max = rk;
                if (rd > tr->d_max) tr->d_max = rd;
                if (rd < tr->d_min) tr->d_min = rd;
            }
            sum_mud += wp[i].mud_d;
            sum_wat += wp[i].wat_d;
            for (bi = 0; bi < body_cnt; bi++) {
                if (bodies[bi] == wp[i].body) {
                    if (!has_att0[bi]) {
                        min_att0[bi] = wp[i].att0;
                        max_att0[bi] = wp[i].att0;
                        has_att0[bi] = 1;
                    } else {
                        if (wp[i].att0 < min_att0[bi]) min_att0[bi] = wp[i].att0;
                        if (wp[i].att0 > max_att0[bi]) max_att0[bi] = wp[i].att0;
                    }
                    break;
                }
            }
        }
        for (i = 0; i < count; i++) {
            if (!wp[i].valid) continue;
            if (wp[i].body == bodies[0] && has_att0[0]) {
                float span = max_att0[0] - min_att0[0];
                int is_front = (span > 0.4f) ? (wp[i].att0 >= max_att0[0] - 0.35f * span) : (wp[i].att0 >= 0.0f);
                if (prof_on && is_player && !is_trailer && !snap->is_remote && wp[i].att0 >= max_att0[0] - 0.20f &&
                    absf_s(wp[i].att2) > 0.05f && wp[i].travel > 0.01f) {
                    OffroadFront *side = &tr->front[wp[i].att2 < 0.0f];
                    side->u = wp[i].u;
                    side->v = wp[i].v;
                    side->load = wp[i].u_load;
                    side->mud = wp[i].mud_d;
                    side->water = wp[i].wat_d;
                    side->k_ratio = wp[i].cur_k / wp[i].base_k;
                    side->d_ratio = wp[i].cur_d / wp[i].base_d;
                    offroad_front_sample(side, i, wp[i].wheel, wp[i].body);
                }
                if (is_front) {
                    if (wp[i].u > front_u_max[0]) front_u_max[0] = wp[i].u;
                    if (wp[i].v > front_v_max[0]) front_v_max[0] = wp[i].v;
                    if (wp[i].u > u_front_all) u_front_all = wp[i].u;
                    if (wp[i].v > v_front_all) v_front_all = wp[i].v;
                } else {
                    if (wp[i].u > u_rear_all) u_rear_all = wp[i].u;
                }
            } else if (wp[i].body != bodies[0] && wp[i].u > u_rear_all) {
                /* Rear frame has its own local origin. Keep the front controller inputs unchanged. */
                u_rear_all = wp[i].u;
            }
        }
        tr->u_max = u_all_max;
        tr->u_front_max = u_front_all;
        tr->u_rear_max = u_rear_all;
        tr->v_front_max = v_front_all;
        tr->bump_cnt = bump_cnt;
        if (cnt_valid > 0) {
            tr->avg_mud = sum_mud / (float)cnt_valid;
            tr->avg_wat = sum_wat / (float)cnt_valid;
        }
    }

    if (!baseline) {
        if (dyn_on) {
            for (i = 0; i < count; i++) {
                int p_idx = -1;
                float best_dx = 0.35f;
                unsigned int pi;
                wp[i].pair_idx = -1;
                wp[i].signed_du = 0.0f;
                if (!wp[i].valid) continue;
                for (pi = 0; pi < count; pi++) {
                    float dx_att;
                    if (pi == i || !wp[pi].valid || wp[pi].body != wp[i].body) continue;
                    if (wp[pi].att2 * wp[i].att2 >= -0.04f) continue;
                    dx_att = absf_s(wp[pi].att0 - wp[i].att0);
                    if (dx_att < best_dx) {
                        best_dx = dx_att;
                        p_idx = (int)pi;
                    }
                }
                /* Publish both sides before any paired reader runs. */
                WheelPass *w = &wp[i];
                WheelDynState *st = w->st;
                int stable = !w->act_moving && !st->active_susp_lock && st->geom_cool_s <= 0 && w->travel > .01f;
                twk_load_sample(&st->calm, stable, w->u, w->v, w->u_load, dt);
                wp[i].pair_idx = p_idx;
                if (p_idx >= 0) {
                    wp[i].signed_du = (wp[i].att2 > 0.0f) ? (wp[i].u - wp[p_idx].u) : (wp[p_idx].u - wp[i].u);
                }
            }
            if (g_susp_sway_bar > 0.0f && body_cnt > 0) {
                float ts_st_g = clampf_s((absf_s(steer_rad) - 0.04f) / 0.18f, 0.0f, 1.0f);
                unsigned int ki;
                w_steer_g = ts_st_g * ts_st_g * (3.0f - 2.0f * ts_st_g);
                for (bi = 0; bi < body_cnt; bi++) {
                    uintptr_t bb = bodies[bi];
                    const float *blv_b = (const float *)(bb + OFF_BODY_LINVEL);
                    const float *bav_b = (const float *)(bb + OFF_BODY_ANGVEL);
                    const float *bc1_b = (const float *)(bb + OFF_BODY_XFORM_C1);
                    float v2_b = blv_b[0] * blv_b[0] + blv_b[1] * blv_b[1] + blv_b[2] * blv_b[2];
                    float wl = 0.0f;
                    if (isfinite(v2_b) && v2_b >= 0.0f && v2_b < 10000.0f && isfinite(bav_b[0]) && isfinite(bav_b[1]) &&
                        isfinite(bav_b[2]) && isfinite(bc1_b[0]) && isfinite(bc1_b[1]) && isfinite(bc1_b[2])) {
                        float spd_b = sqrtf(v2_b);
                        float yaw_b = bav_b[0] * bc1_b[0] + bav_b[1] * bc1_b[1] + bav_b[2] * bc1_b[2];
                        float lat_a = absf_s(spd_b * yaw_b);
                        if (isfinite(lat_a)) {
                            float ts_lat = clampf_s((lat_a - 0.35f) / 1.50f, 0.0f, 1.0f);
                            wl = ts_lat * ts_lat * (3.0f - 2.0f * ts_lat);
                        }
                    }
                    body_w_lat[bi] = wl;
                    kdss_pos_idx[bi][0] = -1;
                    kdss_pos_idx[bi][1] = -1;
                    kdss_pos_val[bi][0] = 0.0f;
                    kdss_pos_val[bi][1] = 0.0f;
                    kdss_neg_idx[bi][0] = -1;
                    kdss_neg_idx[bi][1] = -1;
                    kdss_neg_val[bi][0] = 0.0f;
                    kdss_neg_val[bi][1] = 0.0f;
                    for (bj = 0; bj < body_cnt; bj++) {
                        if (bi == bj) {
                            body_c2_compat[bi][bj] = 1u;
                        } else {
                            const float *bc2_i = (const float *)(bodies[bi] + OFF_BODY_XFORM_C2);
                            const float *bc2_j = (const float *)(bodies[bj] + OFF_BODY_XFORM_C2);
                            body_c2_compat[bi][bj] =
                                (isfinite(bc2_i[0]) && isfinite(bc2_i[1]) && isfinite(bc2_i[2]) && isfinite(bc2_j[0]) &&
                                 isfinite(bc2_j[1]) && isfinite(bc2_j[2]) &&
                                 (bc2_i[0] * bc2_j[0] + bc2_i[1] * bc2_j[1] + bc2_i[2] * bc2_j[2]) > 0.5f)
                                    ? 1u
                                    : 0u;
                        }
                    }
                }
                for (ki = 0; ki < count; ki++) {
                    unsigned char bs;
                    float sdu;
                    if (!wp[ki].valid || wp[ki].pair_idx < 0 || wp[ki].att2 <= 0.0f) continue;
                    bs = wp[ki].body_slot;
                    if (bs >= (unsigned char)body_cnt) continue;
                    sdu = wp[ki].signed_du;
                    if (sdu > 0.0f) {
                        if (sdu > kdss_pos_val[bs][0]) {
                            kdss_pos_val[bs][1] = kdss_pos_val[bs][0];
                            kdss_pos_idx[bs][1] = kdss_pos_idx[bs][0];
                            kdss_pos_val[bs][0] = sdu;
                            kdss_pos_idx[bs][0] = (int)ki;
                        } else if (sdu > kdss_pos_val[bs][1]) {
                            kdss_pos_val[bs][1] = sdu;
                            kdss_pos_idx[bs][1] = (int)ki;
                        }
                    } else if (sdu < 0.0f) {
                        float adu = -sdu;
                        if (adu > kdss_neg_val[bs][0]) {
                            kdss_neg_val[bs][1] = kdss_neg_val[bs][0];
                            kdss_neg_idx[bs][1] = kdss_neg_idx[bs][0];
                            kdss_neg_val[bs][0] = adu;
                            kdss_neg_idx[bs][0] = (int)ki;
                        } else if (adu > kdss_neg_val[bs][1]) {
                            kdss_neg_val[bs][1] = adu;
                            kdss_neg_idx[bs][1] = (int)ki;
                        }
                    }
                }
            }
        }

        for (i = 0; i < count; i++) {
            WheelPass *w = &wp[i];
            WheelDynState *st;
            float out_k, out_d;
            if (!w->valid) continue;
            st = w->st;
            if (!st->active_susp_lock && st->geom_cool_s <= 0) st->stock_return = 0;
            out_k = w->cur_k;
            out_d = w->cur_d;
            int flexible = w->base_k < .25f;
            if (force_on && tr->ride[i].wheel_body) {
                unsigned why = (w->body_slot >= body_cnt ? RIDE_MOUNT : 0) | (!flexible ? RIDE_STIFF : 0) |
                               (w->act_moving ? RIDE_MOVING : 0) | (st->active_susp_lock ? RIDE_LOCK : 0) |
                               (st->geom_cool_s > 0 ? RIDE_COOL : 0) | (absf_s(w->ax1) <= .5f ? RIDE_AXIS : 0);
                tr->ride[i].skip = why ? why : RIDE_NO_DISPATCH;
            }

            if (dyn_on && flexible) {
                int pair_idx = w->pair_idx;
                float du, u_ahead, s_ahead, s_cur, sp_factor, sp_extra, bump_zone, u0;
                float c_area_1, c_area_u, b_area, sway_d;
                float g, z_fac, d_mult;
                float soft_w, hyst_eff;

                susp_update_dmg_ratios(st, w->cur_k, w->cur_d, w->base_k, w->base_d, repair_sync);
                int use_force = 0;
                if (force_on && w->body_slot < body_cnt && !w->act_moving &&
                    ((!st->active_susp_lock && st->geom_cool_s <= 0) || st->stock_return) && absf_s(w->ax1) > .5f) {
                    RallyWheel rw = { .wb = w->wbody,
                                      .constraint = w->constraint,
                                      .sample = tr->ride[i].wheel_body ? &tr->ride[i] : NULL,
                                      .index = i,
                                      .mate = pair_idx,
                                      .grounded = sr_rd_u8(w->wheel, OFF_WHEEL_GROUNDED) != 0,
                                      .u = w->u,
                                      .travel = w->travel,
                                      .sign = w->ax1 < 0 ? 1.f : -1.f,
                                      .damage = minf_s(st->dmg_d, st->dmg_k) };
                    if ((g_susp_fast_compression || g_susp_energy_stop || g_susp_split_damping) &&
                        fabsf(snap->v_fwd) > .5f && fabsf(snap->v_fwd) < 100 && snap->up[1] > .72f &&
                        snap->float_righting == 0) {
                        rw.road_weight = level_smoothstep(fabsf(snap->v_fwd), .5f, 4) *
                                         (1 - level_smoothstep(w->mud_d, .12f, .25f)) *
                                         (1 - level_smoothstep(w->wat_d, .15f, .35f));
                        if (g_susp_fast_compression) rw.fast_weight = rw.road_weight;
                    }
                    use_force = rally_prepare(&rally, rw, w->body);
                    if (!use_force && rw.sample) rw.sample->skip = RIDE_PREPARE;
                    if (use_force) tr->rally_mask |= 1u << w->body_slot;
                }
                if (force_on && !use_force) tr->rally.skipped++;
                /* Leave progressive headroom for heavy springs without lifting the
                 * ceiling on ordinary soft suspension or admitting rigid axles. */
                float spring_cap = use_force ? minf_s(k_cap, clampf_s(1.2f * w->base_k, .14f, .25f)) : k_cap;

                soft_w = twk_math_susp_soft_weight(w->base_k, w->travel);

                du = (pair_idx >= 0) ? (w->u - wp[pair_idx].u) : 0.0f;

                s_ahead = 0.0f;
                s_cur = 0.0f;
                u_ahead = w->u;
                int curve = use_force && g_susp_load_curve && g_susp_spring_curve == 1 &&
                                    g_susp_spring_rise > g_susp_spring_init
                                ? 3
                                : g_susp_spring_curve;
                sp_factor = (g_susp_spring_curve == 1 || g_susp_spring_curve == 2)
                                ? clampf_s(g_susp_spring_init, 0.25f, 1.50f)
                                : 1.0f;
                if (w->travel > 0.0f) {
                    u_ahead = clampf_s(-(w->x + (w->v / w->ax1) * dt) / w->travel, 0.0f, 1.0f);
                    bump_zone = g_susp_bump_stops ? minf_s(g_susp_bump_zone, w->travel / 3.0f) : 0.0f;
                    u0 = (bump_zone > 0.0f) ? (1.0f - bump_zone / w->travel) : 1.0f;
                    if (g_susp_bump_stops && u0 < 1.0f) {
                        if (u_ahead > u0) s_ahead = clampf_s((u_ahead - u0) / (1.0f - u0), 0.0f, 1.0f);
                        if (w->u > u0) s_cur = clampf_s((w->u - u0) / (1.0f - u0), 0.0f, 1.0f);
                    }
                    if (w->u > 1e-4f) {
                        c_area_1 = twk_math_spring_curve_area(1.0f, curve, g_susp_spring_init, g_susp_spring_rise,
                                                              g_susp_spring_cross);
                        c_area_u = twk_math_spring_curve_area(w->u, curve, g_susp_spring_init, g_susp_spring_rise,
                                                              g_susp_spring_cross);
                        if (!use_force && g_susp_bump_stops && g_susp_bump_force > 1.0f && s_ahead > 0.0f) {
                            b_area = (g_susp_bump_force - 1.0f) * c_area_1 * (s_ahead * s_ahead * s_ahead);
                        } else {
                            b_area = 0.0f;
                        }
                        sp_factor =
                            (c_area_u / w->u) + ((b_area > 0.0f && u_ahead > 1e-4f) ? (b_area / u_ahead) : 0.0f);
                    }
                }
                if (soft_w > 0.001f && sp_factor < 1.0f) {
                    sp_factor += soft_w * 0.85f * (1.0f - sp_factor);
                }

                sp_extra = (sp_factor > 1.0f) ? (sp_factor - 1.0f) : 0.0f;
                hyst_eff = g_susp_spring_hyst;
                if (hyst_eff > 0.0f) {
                    float comp_v = use_force && w->ax1 > 0 ? -w->v : w->v;
                    if (comp_v < -0.02f) {
                        float t_r = clampf_s((-comp_v - 0.02f) / 0.18f, 0.0f, 1.0f);
                        float s_r = t_r * t_r * (3.0f - 2.0f * t_r);
                        float tgt = 1.0f - hyst_eff * s_r;
                        float ak = clampf_s(dt / (0.020f + dt), 0.01f, 1.0f);
                        st->extra_k_mult += ak * (tgt - st->extra_k_mult);
                    } else {
                        float ak = clampf_s(dt / (0.100f + dt), 0.01f, 1.0f);
                        st->extra_k_mult += ak * (1.0f - st->extra_k_mult);
                    }
                } else {
                    st->extra_k_mult = 1.0f;
                }
                if (sp_extra > 0.0f) {
                    sp_factor = 1.0f + sp_extra * st->extra_k_mult;
                }

                sway_d = 1.0f;
                if (g_susp_sway_bar > 0.0f && pair_idx >= 0) {
                    float w_lat, w_turn;
                    float axle_mud, axle_wat, tm, w_mud, tw, w_wat, w_terrain;
                    float v_opp, tb, w_bump, max_opp, tk, w_kdss, sway_base;
                    float ts, w_comp, sd_reb;

                    w_lat = (w->body_slot < (unsigned char)body_cnt) ? body_w_lat[w->body_slot] : 0.0f;
                    w_turn = (w_steer_g > w_lat) ? w_steer_g : w_lat;

                    axle_mud = (w->mud_d > wp[pair_idx].mud_d) ? w->mud_d : wp[pair_idx].mud_d;
                    axle_wat = (w->wat_d > wp[pair_idx].wat_d) ? w->wat_d : wp[pair_idx].wat_d;
                    tm = clampf_s((axle_mud - 0.02f) / 0.06f, 0.0f, 1.0f);
                    w_mud = 1.0f - tm * tm * (3.0f - 2.0f * tm);
                    tw = clampf_s((axle_wat - 0.04f) / 0.10f, 0.0f, 1.0f);
                    w_wat = 1.0f - tw * tw * (3.0f - 2.0f * tw);
                    w_terrain = (w_mud < w_wat) ? w_mud : w_wat;

                    v_opp = wp[pair_idx].v;
                    tb = clampf_s((v_opp - 0.20f) / 0.45f, 0.0f, 1.0f);
                    w_bump = 1.0f - tb * tb * (3.0f - 2.0f * tb);

                    max_opp = 0.0f;
                    if (w->signed_du != 0.0f && w->body_slot < (unsigned char)body_cnt) {
                        int want_neg = (w->signed_du > 0.0f);
                        int bk;
                        for (bk = 0; bk < body_cnt; bk++) {
                            const int *idx_arr;
                            const float *val_arr;
                            if (!body_c2_compat[w->body_slot][bk]) continue;
                            idx_arr = want_neg ? kdss_neg_idx[bk] : kdss_pos_idx[bk];
                            val_arr = want_neg ? kdss_neg_val[bk] : kdss_pos_val[bk];
                            if (idx_arr[0] >= 0) {
                                if (idx_arr[0] != (int)i && idx_arr[0] != pair_idx) {
                                    if (val_arr[0] > max_opp) max_opp = val_arr[0];
                                } else if (idx_arr[1] >= 0 && idx_arr[1] != (int)i && idx_arr[1] != pair_idx) {
                                    if (val_arr[1] > max_opp) max_opp = val_arr[1];
                                }
                            }
                        }
                    }
                    tk = clampf_s((max_opp - 0.06f) / 0.18f, 0.0f, 1.0f);
                    w_kdss = 1.0f - 0.85f * (tk * tk * (3.0f - 2.0f * tk));
                    if (use_force) {
                        RallyWheel *rw = &rally.wheels[rally.count - 1];
                        rw->turn = w_turn;
                        rw->terrain = w_terrain * (1 - snap->float_righting);
                        rw->articulation = w_kdss;
                    }

                    sway_base = g_susp_sway_bar * w_turn * w_terrain * w_kdss;
                    ts = clampf_s((w->v + 0.05f) / 0.10f, 0.0f, 1.0f);
                    w_comp = ts * ts * (3.0f - 2.0f * ts);
                    sd_reb = 1.0f;
                    if (du < 0.0f) {
                        float uf = clampf_s(w->u / 0.12f, 0.0f, 1.0f);
                        float sf = uf * uf * (3.0f - 2.0f * uf);
                        sd_reb = 1.0f + sway_base * w_bump * (-du) * 1.4f * (0.25f + 0.75f * sf);
                    } else if (du > 0.0f && s_cur > 0.0f) {
                        sd_reb = 1.0f + 0.30f * sway_base * du;
                    }
                    sway_d = sd_reb + w_comp * (1.0f - sd_reb);
                }

                if (use_force) {
                    /* Keep a steady solver floor. The paired damper owns the velocity response. */
                    d_mult = .65f;
                    sway_d = 1;
                } else {
                    g = twk_math_damper_gain(w->v, &dp);
                    z_fac = twk_math_zone_factor(w->u, w->v, g_susp_bump_stops, s_ahead, s_cur, &zp);
                    d_mult = ride_compression_gain(g * z_fac, w->v, soft_w);
                }

                {
                    float k_base_eff = w->base_k * st->dmg_k;
                    float k_reb_damp_comp = 1.0f;
                    float k_comp_damp = 1.0f;
                    float k0 =
                        (st->dmg_k <= 0.0f)
                            ? 0.0f
                            : ((w->travel > 0.0f) ? clampf_s(w->base_k * st->dmg_k * sp_factor, 0.001f, spring_cap)
                                                  : clampf_s(w->base_k * st->dmg_k, 0.001f, k_cap));
                    if (!use_force && tflow_on && g_tflow_soft_floor > 0.001f && w->travel > 0.0f) {
                        susp_apply_tflow_soft_floor(w->u, u_ahead, w->v, soft_w, st->dmg_k, w->base_k, st->extra_k_mult,
                                                    k_cap, &k0, &k_comp_damp, tr);
                    }
                    if (!use_force) k_reb_damp_comp = ride_rebound_gain(w->v, k0, k_base_eff);
                    out_k = k0;
                    out_d = (st->dmg_d <= 0.0f)
                                ? 0.0f
                                : clampf_s(w->base_d * st->dmg_d * d_mult * sway_d * k_reb_damp_comp * k_comp_damp,
                                           0.01f, d_cap);
                    {
                        int geom_ready = !st->active_susp_lock && st->geom_cool_s <= 0.0f && !w->act_moving &&
                                         w->travel > 0.01f && (!repair_sync || st->dmg_k > 0 || st->dmg_d > 0);

                        if (geom_ready) {
                            const TwkLoadSample *a = &st->calm;
                            const TwkLoadSample *b = pair_idx >= 0 ? &wp[pair_idx].st->calm : a;
                            int got_sample = a->left > 0 && b->left > 0 && (a->fresh || b->fresh);
                            float u_sample = .5f * (a->value + b->value);
                            float delta_tgt = 0.0f;
                            float ap_p;
                            if (got_sample) {
                                if (!st->u_load_init) {
                                    st->u_load_avg = u_sample;
                                    st->u_load_init = 1;
                                } else {
                                    float au = clampf_s(dt / (1.50f + dt), 0.0005f, 1.0f);
                                    st->u_load_avg += au * (u_sample - st->u_load_avg);
                                }
                            }
                            if (g_susp_preload > 0.001f && st->u_load_init) {
                                delta_tgt = twk_math_susp_preload_target(st->u_load_avg, w->travel, soft_w, curve,
                                                                         g_susp_spring_init, g_susp_spring_rise,
                                                                         g_susp_spring_cross, g_susp_preload);
                            }
                            ap_p = clampf_s(dt / (0.45f + dt), 0.001f, 1.0f);
                            st->preload_m += ap_p * (delta_tgt - st->preload_m);
                            if (st->preload_m < 1e-4f && delta_tgt <= 0.0f) st->preload_m = 0.0f;
                        }

                        if (g_susp_zener && g_susp_zener_gain > 0.001f && geom_ready && k0 > 0.0f) {
                            float d = clampf_s(-w->x, 0.0f, w->travel);
                            float s_bump = (s_cur > s_ahead) ? s_cur : s_ahead;
                            float w_z_fade = 1.0f - s_bump * s_bump * (3.0f - 2.0f * s_bump);
                            float z_gain_eff, k_tot;

                            if (tflow_on && soft_w > 0.10f) {
                                float u_eff_z = (u_ahead > w->u) ? u_ahead : w->u;
                                float w_z_dive = 1.0f - level_smoothstep(u_eff_z, 0.52f, 0.82f);
                                if (w_z_dive < w_z_fade) w_z_fade = w_z_dive;
                            }
                            z_gain_eff = g_susp_zener_gain * w_z_fade * (1.0f - 0.80f * soft_w);
                            k_tot = clampf_s(k0 * (1.0f + z_gain_eff), 0.001f, spring_cap);

                            if (!st->zener_init) {
                                st->zener_x1 = d;
                                st->zener_yield_m = 0.0f;
                                st->zener_init = 1;
                            } else {
                                float tau;
                                if (d >= st->zener_x1) {
                                    tau = g_susp_zener_comp_tau;
                                } else if (w->u < 0.12f) {
                                    tau = 0.025f;
                                } else {
                                    float ts_st = clampf_s((absf_s(steer_rad) - 0.08f) / 0.22f, 0.0f, 1.0f);
                                    float w_st = ts_st * ts_st * (3.0f - 2.0f * ts_st);
                                    float du_abs = (pair_idx >= 0) ? absf_s(du) : 0.0f;
                                    float ts_du = clampf_s((du_abs - 0.03f) / 0.12f, 0.0f, 1.0f);
                                    float w_du = ts_du * ts_du * (3.0f - 2.0f * ts_du);
                                    float w_hold = (w_st > w_du) ? w_st : w_du;
                                    float tau_str = minf_s(0.08f, g_susp_zener_reb_tau);
                                    tau = tau_str + w_hold * (g_susp_zener_reb_tau - tau_str);
                                    if (tflow_on && soft_w > 0.10f && w->u > 0.50f && 0.025f < tau) tau = 0.025f;
                                }
                                twk_math_zener_step(&st->zener_x1, d, dt, tau);
                                {
                                    float y_max = g_susp_zener_max_yield * w->travel * (1.0f - 0.75f * soft_w);
                                    if (st->zener_x1 > d + y_max) st->zener_x1 = d + y_max;
                                    st->zener_x1 = clampf_s(st->zener_x1, 0.0f, w->travel);
                                }
                            }
                            st->zener_yield_m =
                                twk_math_susp_zener_yield(d, st->preload_m, st->zener_x1, k0, k_tot, w->travel, soft_w);
                            out_k = k_tot;
                        } else {
                            st->zener_yield_m = 0.0f;
                            st->zener_init = 0;
                        }

                        if (w->travel > 0.0f) *(volatile float *)(w->constraint + OFF_CON_K) = out_k;
                        *(volatile float *)(w->constraint + OFF_CON_D) = out_d;
                        st->wrote_k = (w->travel > 0.0f) ? out_k : w->cur_k;
                        st->wrote_d = out_d;
                        st->has_wrote = 1;
                        st->rally = (unsigned char)use_force;
                        if (g_trace_log || g_twk_bb_hook || prof_on) {
                            float rk = (w->base_k > 1e-4f) ? (st->wrote_k / w->base_k) : 1.0f;
                            float rd = (w->base_d > 1e-4f) ? (out_d / w->base_d) : 1.0f;
                            if (rk > tr->k_max) tr->k_max = rk;
                            if (rd > tr->d_max) tr->d_max = rd;
                            if (rd < tr->d_min) tr->d_min = rd;
                            if (sway_d > tr->sway_max) tr->sway_max = sway_d;
                            if (st->zener_yield_m > tr->zener_max) tr->zener_max = st->zener_yield_m;
                            if ((absf_s(w->v) > 0.05f &&
                                 (rk > 1.05f || rd > 1.05f || rd < 0.95f || st->zener_yield_m > 0.005f)) ||
                                sway_d > 1.03f)
                                tr->susp_hit = 1;
                        }

                        if (geom_ready) {
                            float total_shift = st->preload_m - st->zener_yield_m;
                            if (absf_s(total_shift) > 1e-6f || st->has_wrote_preload) {
                                float new_att1 = st->stock_att1 + total_shift * w->ax1;
                                float new_smin = st->stock_smin - total_shift;
                                float new_smax = st->stock_smax - total_shift;
                                *(volatile float *)(w->constraint + OFF_CON_ATT1) = new_att1;
                                *(volatile float *)(w->constraint + OFF_CON_SMIN) = new_smin;
                                *(volatile float *)(w->constraint + OFF_CON_SMAX) = new_smax;
                                st->wrote_att1 = new_att1;
                                st->wrote_smin = new_smin;
                                st->wrote_smax = new_smax;
                                st->has_wrote_preload = (absf_s(total_shift) > 1e-6f) ? 1 : 0;
                            }
                        }
                    }
                }

                if (g_event_log && g_susp_dyn_calls < 8) {
                    LONG call_idx = InterlockedIncrement(&g_susp_dyn_calls) - 1;
                    if (call_idx < 8 && init_snap_cnt < 8) {
                        SuspInitSnap *si = &init_snaps[init_snap_cnt++];
                        si->wheel = w->wheel;
                        si->travel = w->travel;
                        si->base_k = w->base_k;
                        si->base_d = w->base_d;
                        si->out_k = out_k;
                        si->out_d = out_d;
                        si->call_idx = call_idx;
                    }
                }
            } else if (!dyn_on && tflow_on && g_tflow_soft_floor > 0.001f && w->base_k < 0.25f && w->travel > 0.0f) {
                float soft_w, u_ahead, k_base_eff, k_reb_damp_comp = 1.0f, k_comp_damp = 1.0f, k0;
                susp_update_dmg_ratios(st, w->cur_k, w->cur_d, w->base_k, w->base_d, repair_sync);
                soft_w = twk_math_susp_soft_weight(w->base_k, w->travel);
                u_ahead = clampf_s(-(w->x + (w->v / w->ax1) * dt) / w->travel, 0.0f, 1.0f);
                k_base_eff = w->base_k * st->dmg_k;
                k0 = (st->dmg_k <= 0.0f) ? 0.0f : clampf_s(k_base_eff, 0.001f, k_cap);
                susp_apply_tflow_soft_floor(w->u, u_ahead, w->v, soft_w, st->dmg_k, w->base_k, st->extra_k_mult, k_cap,
                                            &k0, &k_comp_damp, tr);
                k_reb_damp_comp = ride_rebound_gain(w->v, k0, k_base_eff);
                out_k = k0;
                out_d = (st->dmg_d <= 0.0f)
                            ? 0.0f
                            : clampf_s(w->base_d * st->dmg_d * k_reb_damp_comp * k_comp_damp, 0.01f, d_cap);
                *(volatile float *)(w->constraint + OFF_CON_K) = out_k;
                *(volatile float *)(w->constraint + OFF_CON_D) = out_d;
                st->wrote_k = out_k;
                st->wrote_d = out_d;
                st->has_wrote = 1;
                st->rally = 0;
            }

            if (tr->ride[i].wheel_body) tr->ride[i].d = out_d / w->base_d;
            if (w->u > 0.02f) {
                veh_grounded = 1;
                tr->veh_grounded = 1;
                for (bi = 0; bi < body_cnt; bi++) {
                    if (bodies[bi] == w->body) {
                        body_grounded[bi] = 1;
                        break;
                    }
                }
            }

            if (diag_on && snap_cnt < 4u) {
                DiagWheelSnap *sn = &snaps[snap_cnt++];
                sn->body = w->body;
                sn->ax1 = w->ax1;
                sn->att1 = w->att1;
                sn->h = w->h;
                sn->x = w->x;
                sn->u = w->u;
                sn->v = w->v;
                sn->k = out_k;
                sn->d = out_d;
                sn->smin = w->smin;
                sn->smax = w->smax;
                sn->rw = *(const float *)(w->wheel + OFF_WHEEL_ANGVEL);
                sn->sk = *(const float *)(w->wheel + OFF_WHEEL_MUD_DEPTH);
                sn->zy = st->zener_yield_m;
                sn->valid = 1;
            }
        }
    }
    spin_lock_release(&g_wheel_dyn_lock);
    if (baseline) return;
    if (rally.count && g_enabled && g_susp_force && g_on[G_SUSP_DYN] && !twk_offroad_baseline_active()) {
        for (bi = 0; bi < body_cnt; ++bi) {
            if (bodies[bi] == snap->main_body && (tr->rally_mask & (1u << bi))) {
                tr->rally_main = 1;
                tr->rally_nose_dw = -rally_pitch_rate(bodies[bi]);
            }
        }
        if (tr->ride_count && ptr_ok(snap->main_body)) tr->ride_pre_vy = twk_body_linvel(snap->main_body)[1];
        rally_dispatch(&rally, dt, &dp, &zp, bodies, body_cnt, tr);
        if (tr->ride_count && ptr_ok(snap->main_body)) tr->ride_post_vy = twk_body_linvel(snap->main_body)[1];
        /* A compressed wheel can still be airborne after leaving a crest.
         * Only change attitude control here, not TerrainFlow's contact history. */
        veh_grounded = 0;
        for (bi = 0; bi < body_cnt; ++bi) {
            if (tr->rally_mask & (1u << bi)) body_grounded[bi] = (contact_mask & (1u << bi)) != 0;
            veh_grounded |= body_grounded[bi];
        }
    }
    if (init_snap_cnt > 0) {
        susp_emit_init_cold(init_snaps, init_snap_cnt);
    }

    {
        SuspAvWrite av_writes[8];
        int av_write_cnt = 0;

        susp_level_skyhook_step(ctx, snap, bodies, body_grounded, front_u_max, front_v_max, body_cnt, veh_grounded,
                                level_on, sky_on, tflow_on, diag_on, is_trailer, is_player, gear, dt, throttle, brake,
                                now_ms, tr, av_writes, &av_write_cnt, &roll_w, &pitch_w, &yaw_w);

        frame_hinge_step(snap, bodies, body_cnt, is_trailer, is_player, diag_on, frame_on, frame_dyn_on, dt, spd,
                         throttle, steer_rad, now_ms, tr, &has_fdyn_diag, &fdyn_ang, &fdyn_eq, &fdyn_k, &fdyn_d);

        if (diag_on && snap_cnt >= 2u) {
            susp_emit_diag_cold(snaps, snap_cnt, first_body, second_body, body_cnt, steer_rad, spd, roll_w, pitch_w,
                                yaw_w, spike, has_fdyn_diag, fdyn_ang, fdyn_eq, fdyn_k, fdyn_d, now_ms);
        }

        for (i = 0; i < (unsigned int)av_write_cnt; i++) {
            uintptr_t wb = av_writes[i].b;
            void **m_vtbl = *(void ***)(wb + OFF_BODY_MOTION);
            if (ptr_ok((uintptr_t)m_vtbl)) {
                void (*set_av_fn)(void *, const float *) =
                    (void (*)(void *, const float *))m_vtbl[OFF_MOTION_VT_SET_AV / 8];
                if (ptr_ok((uintptr_t)set_av_fn)) {
                    set_av_fn((void *)(wb + OFF_BODY_MOTION), av_writes[i].av);
                    if (wb == snap->main_body && av_writes[i].dive > 0) {
                        tr->nose_lift_applied = 1;
                        tr->forces.nose_dw = av_writes[i].dive;
                    }
                }
            }
        }
        if (tr->rally_main) tr->rally_nose_dw += rally_pitch_rate(snap->main_body);
    }
}

static int susp_restore_live(int only_rally)
{
    int restored = 0;
    spin_lock_acquire(&g_wheel_dyn_lock);
    for (unsigned i = 0; i < WHEEL_DYN_MAX; ++i)
        if (!only_rally || g_wheel_dyn[i].rally) restored += susp_restore_wheel(&g_wheel_dyn[i]);
    spin_lock_release(&g_wheel_dyn_lock);
    return restored;
}

int susp_restore_rally_live(void)
{
    return susp_restore_live(1);
}
int susp_restore_all_live(void)
{
    return susp_restore_live(0);
}

void susp_chassis_reset(void)
{
    memset(g_wheel_dyn, 0, sizeof(g_wheel_dyn));
    g_wheel_dyn_lock = 0;
}
