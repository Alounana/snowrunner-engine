#include "../tweaks_internal.h"
#include "impact_step_hit.h"

typedef struct {
    uintptr_t body;
    ULONGLONG hit_ms;
    float dx;
    float dz;
} BodyImpactHint;
#define BODY_IMPACT_HINT_CAP 16u
static BodyImpactHint g_body_impact_hints[BODY_IMPACT_HINT_CAP];
static volatile LONG g_body_impact_lock = 0;
static volatile ULONGLONG g_body_impact_hint_last_ms = 0;

void impact_record_body_hint(uintptr_t body, float dx, float dz)
{
    float len2, inv_len, ux, uz;
    ULONGLONG now_ms;
    BodyImpactHint *slot = NULL;
    int hit = 0;
    if (!ptr_ok(body) || !isfinite(dx) || !isfinite(dz)) return;
    len2 = dx * dx + dz * dz;
    if (!isfinite(len2) || len2 < 1e-8f) return;
    inv_len = 1.0f / sqrtf(len2);
    ux = dx * inv_len;
    uz = dz * inv_len;
    now_ms = phys_now_ms();
    spin_lock_acquire(&g_body_impact_lock);
    LRU_FIND_OR_ALLOC(g_body_impact_hints, BODY_IMPACT_HINT_CAP, body, hit_ms, body, slot, hit);
    (void)hit;
    slot->body = body;
    slot->hit_ms = now_ms;
    slot->dx = ux;
    slot->dz = uz;
    __atomic_store_n(&g_body_impact_hint_last_ms, now_ms, __ATOMIC_RELEASE);
    spin_lock_release(&g_body_impact_lock);
}

static int impact_find_body_hint(const uintptr_t *bodies, size_t n_bodies, ULONGLONG now_ms, float *out_dx,
                                 float *out_dz)
{
    ULONGLONG last_ms, best_ms = 0ULL;
    int found = 0;
    float best_dx = 0.0f, best_dz = 0.0f;
    unsigned int i;
    size_t j;
    if (!bodies || n_bodies == 0) return 0;
    last_ms = __atomic_load_n(&g_body_impact_hint_last_ms, __ATOMIC_ACQUIRE);
    if (last_ms == 0 || now_ms < last_ms || (now_ms - last_ms) > 180ULL) return 0;
    spin_lock_acquire(&g_body_impact_lock);
    for (i = 0u; i < BODY_IMPACT_HINT_CAP; i++) {
        uintptr_t b = g_body_impact_hints[i].body;
        ULONGLONG t = g_body_impact_hints[i].hit_ms;
        if (!b || now_ms < t || (now_ms - t) > 180ULL) continue;
        for (j = 0; j < n_bodies; j++) {
            if (bodies[j] == b) {
                if (!found || t > best_ms) {
                    best_ms = t;
                    best_dx = g_body_impact_hints[i].dx;
                    best_dz = g_body_impact_hints[i].dz;
                    found = 1;
                }
                break;
            }
        }
    }
    spin_lock_release(&g_body_impact_lock);
    if (found) {
        if (out_dx) *out_dx = best_dx;
        if (out_dz) *out_dz = best_dz;
    }
    return found;
}

void impact_collect_body(uintptr_t b, uintptr_t *bodies, float *masses, size_t *n_bodies)
{
    size_t j;
    float inv_m;
    if (*n_bodies >= 16 || !ptr_ok(b)) return;
    for (j = 0; j < *n_bodies; j++) {
        if (bodies[j] == b) return;
    }
    inv_m = *(const float *)(b + OFF_BODY_INV_MASS);
    if (!isfinite(inv_m) || inv_m <= 1e-7f || inv_m >= 0.05f) return;
    bodies[*n_bodies] = b;
    masses[*n_bodies] = clampf_s(1.0f / inv_m, 20.0f, 60000.0f);
    (*n_bodies)++;
}

static ULONGLONG g_impact_chassis_ms[IMPACT_CHASSIS_CAP];
static ULONGLONG g_impact_wheel_ms[IMPACT_WHEEL_CAP];
static volatile LONG g_impact_chassis_lock = 0;
static volatile uintptr_t g_ichassis_trk[8];
static volatile uintptr_t g_ichassis_body[8];
static volatile ULONGLONG g_ichassis_ms[8];
static uint32_t g_ichassis_rr = 0u;

static void impact_xform_table_upsert(volatile uintptr_t *xforms, ULONGLONG *ms_tab, size_t cap, const uintptr_t *keys,
                                      size_t n_keys, ULONGLONG now_ms)
{
    size_t i, k;
    for (i = 0; i < cap; i++) {
        if (xforms[i] != 0 && (now_ms < ms_tab[i] || (now_ms - ms_tab[i]) > 500ULL)) {
            xforms[i] = 0;
            ms_tab[i] = 0;
        }
    }
    for (k = 0; k < n_keys; k++) {
        uintptr_t xk = keys[k];
        int found = 0;
        size_t empty_i = cap, lru_i = 0u;
        ULONGLONG oldest = ~0ULL;
        for (i = 0; i < cap; i++) {
            if (xforms[i] == xk) {
                ms_tab[i] = now_ms;
                found = 1;
                break;
            }
            if (xforms[i] == 0) {
                if (empty_i == cap) empty_i = i;
            } else if (ms_tab[i] < oldest) {
                oldest = ms_tab[i];
                lru_i = i;
            }
        }
        if (!found) {
            size_t dst = (empty_i < cap) ? empty_i : lru_i;
            xforms[dst] = xk;
            ms_tab[dst] = now_ms;
        }
    }
}

void impact_register_chassis_bodies(const TruckFrameSnapshot *snap)
{
    uintptr_t truck, chassis, main_body, mb_beg, mb_end;
    uintptr_t xkeys[17];
    uintptr_t wxkeys[32];
    size_t nx = 0, nwx = 0;
    ULONGLONG now_ms;
    unsigned int i;

    if (!snap || snap->is_trailer != 0u || !ptr_ok(snap->truck)) return;
    truck = snap->truck;
    chassis = snap->chassis;
    main_body = snap->main_body;
    if (!ptr_ok(chassis)) return;

    now_ms = snap->now_ms;
    if (ptr_ok(main_body)) {
        for (i = 0u; i < 8u; i++) {
            if (__atomic_load_n(&g_ichassis_trk[i], __ATOMIC_RELAXED) == truck &&
                __atomic_load_n(&g_ichassis_body[i], __ATOMIC_RELAXED) == main_body) {
                ULONGLONG tm = __atomic_load_n(&g_ichassis_ms[i], __ATOMIC_ACQUIRE);
                if (now_ms >= tm && (now_ms - tm) < 150ULL &&
                    __atomic_load_n(&g_ichassis_trk[i], __ATOMIC_RELAXED) == truck) {
                    return;
                }
                break;
            }
        }
        {
            float inv_m = *(const float *)(main_body + OFF_BODY_INV_MASS);
            if (isfinite(inv_m) && inv_m > 1e-7f) xkeys[nx++] = main_body + OFF_BODY_XFORM_C0;
        }
    }
    mb_beg = *(const uintptr_t *)(chassis + OFF_CHASSIS_MB_BEG);
    mb_end = *(const uintptr_t *)(chassis + OFF_CHASSIS_MB_END);
    if (ptr_ok(mb_beg) && ptr_ok(mb_end) && mb_end > mb_beg && ((mb_end - mb_beg) & 7u) == 0u) {
        size_t n_mb = (size_t)((mb_end - mb_beg) >> 3);
        size_t bi;
        if (n_mb > 16) n_mb = 16;
        for (bi = 0; bi < n_mb && nx < 17; bi++) {
            uintptr_t b = *(const uintptr_t *)(mb_beg + bi * 8u);
            if (ptr_ok(b) && b != main_body) {
                float inv_m = *(const float *)(b + OFF_BODY_INV_MASS);
                if (isfinite(inv_m) && inv_m > 1e-7f) xkeys[nx++] = b + OFF_BODY_XFORM_C0;
            }
        }
    }
    {
        uintptr_t w_beg = *(const uintptr_t *)(truck + OFF_TRUCK_WHEELS_BEG);
        uintptr_t w_end = *(const uintptr_t *)(truck + OFF_TRUCK_WHEELS_END);
        if (ptr_ok(w_beg) && ptr_ok(w_end) && w_end > w_beg && ((w_end - w_beg) & 7u) == 0u) {
            size_t n_w = (size_t)((w_end - w_beg) >> 3);
            size_t wi;
            if (n_w > 32) n_w = 32;
            for (wi = 0; wi < n_w && nwx < 32; wi++) {
                uintptr_t ent = *(const uintptr_t *)(w_beg + wi * 8u);
                uintptr_t wm, wb;
                float inv_m;
                if (!ptr_ok(ent)) continue;
                wm = *(const uintptr_t *)(ent + OFF_WMODEL_WHEEL);
                if (!ptr_ok(wm)) continue;
                wb = *(const uintptr_t *)(wm + OFF_WHEEL_WHEEL_BODY);
                if (!ptr_ok(wb)) continue;
                inv_m = *(const float *)(wb + OFF_BODY_INV_MASS);
                if (isfinite(inv_m) && inv_m > 1e-7f) wxkeys[nwx++] = wb + OFF_BODY_XFORM_C0;
            }
        }
    }
    if (nx == 0 && nwx == 0) return;

    spin_lock_acquire(&g_impact_chassis_lock);
    impact_xform_table_upsert(g_impact_chassis_xforms, g_impact_chassis_ms, IMPACT_CHASSIS_CAP, xkeys, nx, now_ms);
    impact_xform_table_upsert(g_impact_wheel_xforms, g_impact_wheel_ms, IMPACT_WHEEL_CAP, wxkeys, nwx, now_ms);
    if (ptr_ok(main_body)) {
        unsigned int slot_i = 8u;
        for (i = 0u; i < 8u; i++) {
            if (g_ichassis_trk[i] == truck || g_ichassis_trk[i] == 0u) {
                slot_i = i;
                break;
            }
        }
        if (slot_i >= 8u) slot_i = (g_ichassis_rr++) & 7u;
        __atomic_store_n(&g_ichassis_trk[slot_i], truck, __ATOMIC_RELAXED);
        __atomic_store_n(&g_ichassis_body[slot_i], main_body, __ATOMIC_RELAXED);
        __atomic_store_n(&g_ichassis_ms[slot_i], now_ms, __ATOMIC_RELEASE);
    }
    spin_lock_release(&g_impact_chassis_lock);
}

int is_local_truck_chassis_body(uintptr_t body)
{
    uintptr_t xk;
    unsigned int i;
    if (!ptr_ok(body)) return 0;
    xk = body + OFF_BODY_XFORM_C0;
    for (i = 0u; i < IMPACT_CHASSIS_CAP; i++) {
        if (g_impact_chassis_xforms[i] == xk) return 1;
    }
    return 0;
}

#define CHASSIS_DIS_CAP 128u
static uintptr_t g_chassis_dis_props[CHASSIS_DIS_CAP];
static unsigned int g_chassis_dis_cursor = 0u;
static volatile LONG g_chassis_dis_lock = 0;

int chassis_dis_check(uintptr_t props_ptr)
{
    unsigned int i;
    int found = 0;
    if (!props_ptr) return 0;
    spin_lock_acquire(&g_chassis_dis_lock);
    for (i = 0u; i < CHASSIS_DIS_CAP; i++) {
        if (g_chassis_dis_props[i] == props_ptr) {
            g_chassis_dis_props[i] = 0;
            found = 1;
            break;
        }
    }
    spin_lock_release(&g_chassis_dis_lock);
    return found;
}

void chassis_dis_record(uintptr_t props_ptr)
{
    unsigned int i;
    if (!props_ptr) return;
    spin_lock_acquire(&g_chassis_dis_lock);
    for (i = 0u; i < CHASSIS_DIS_CAP; i++) {
        if (g_chassis_dis_props[i] == props_ptr) {
            spin_lock_release(&g_chassis_dis_lock);
            return;
        }
    }
    g_chassis_dis_props[g_chassis_dis_cursor % CHASSIS_DIS_CAP] = props_ptr;
    g_chassis_dis_cursor++;
    spin_lock_release(&g_chassis_dis_lock);
}

void impact_launch_damp_step(TruckContext *ctx, const TruckFrameSnapshot *snap, float sf_ay, SuspTraceInfo *tr)
{
    uintptr_t chassis, main_body;
    const float *c0, *c1, *c2, *com, *lv, *av;
    uintptr_t bodies[16];
    float masses[16];
    size_t n_bodies = 0, bi;
    uintptr_t mb_beg, mb_end;
    ULONGLONG now_ms;
    TwkImpactDampState prev_st;
    TwkImpactDampState *st;
    float dt, throttle, brake;
    int has_prev = 0, continuous = 0, is_tipped = 0, handbrake_on = 0;
    float new_vx, new_vy, new_vz, new_av[3];
    float cut_rev = 0.0f, cut_vy = 0.0f, cut_w = 0.0f;
    float vy_ref, av_ref[3], ema_vx, ema_vz, imp_dx = 0.0f, imp_dz = 0.0f, rebound_guard_s = 0.0f, rearm_cd_s = 0.0f;

    if (!ctx || !snap || !ptr_ok(snap->truck) || snap->is_remote != 0u || !isfinite(snap->dt) || snap->dt < 0.0005f ||
        snap->dt > 0.05f)
        return;
    if (g_impact_launch_damp <= 0.001f && g_impact_rebound_damp <= 0.001f) return;

    dt = snap->dt;
    throttle = snap->throttle;
    brake = snap->brake;
    handbrake_on = (snap->handbrake != 0u);
    chassis = snap->chassis;
    main_body = snap->main_body;
    if (!ptr_ok(chassis) || !ptr_ok(main_body) || !snap->has_body) return;

    c0 = (const float *)(main_body + OFF_BODY_XFORM_C0);
    c1 = (const float *)(main_body + OFF_BODY_XFORM_C1);
    c2 = (const float *)(main_body + OFF_BODY_XFORM_C2);
    com = (const float *)(main_body + OFF_BODY_COM);
    lv = (const float *)(main_body + OFF_BODY_LINVEL);
    av = (const float *)(main_body + OFF_BODY_ANGVEL);
    if (!isfinite(com[0]) || !isfinite(com[1]) || !isfinite(com[2]) || !isfinite(lv[0]) || !isfinite(lv[1]) ||
        !isfinite(lv[2]) || !isfinite(av[0]) || !isfinite(av[1]) || !isfinite(av[2]))
        return;
    is_tipped = twk_is_tipped(c1, c2);

    impact_collect_body(main_body, bodies, masses, &n_bodies);
    mb_beg = *(const uintptr_t *)(chassis + OFF_CHASSIS_MB_BEG);
    mb_end = *(const uintptr_t *)(chassis + OFF_CHASSIS_MB_END);
    if (ptr_ok(mb_beg) && ptr_ok(mb_end) && mb_end > mb_beg && ((mb_end - mb_beg) & 7u) == 0u) {
        size_t n_mb = (size_t)((mb_end - mb_beg) >> 3);
        if (n_mb > 16) n_mb = 16;
        for (bi = 0; bi < n_mb; bi++) {
            impact_collect_body(*(const uintptr_t *)(mb_beg + bi * 8u), bodies, masses, &n_bodies);
        }
    }
    if (n_bodies == 0) return;

    now_ms = GetTickCount64();
    st = &ctx->impact_damp;
    if (st->valid) {
        prev_st = *st;
        has_prev = 1;
    } else {
        memset(&prev_st, 0, sizeof(prev_st));
    }

    new_vx = lv[0];
    new_vy = lv[1];
    new_vz = lv[2];
    new_av[0] = av[0];
    new_av[1] = av[1];
    new_av[2] = av[2];

    if (has_prev && prev_st.last_ms != 0 && now_ms >= prev_st.last_ms && (now_ms - prev_st.last_ms) <= 250ULL) {
        float dx = com[0] - prev_st.pos[0], dy = com[1] - prev_st.pos[1], dz = com[2] - prev_st.pos[2];
        if ((dx * dx + dy * dy + dz * dz) < 9.0f) {
            continuous = 1;
        }
    }

    if (tr && tr->launch.enabled) tr->launch.state = 1;
    if (continuous) {
        float ema_spd;
        float hint_dx = 0.0f, hint_dz = 0.0f;
        int has_hint = impact_find_body_hint(bodies, n_bodies, now_ms, &hint_dx, &hint_dz);
        vy_ref = prev_st.vy_ref;
        av_ref[0] = prev_st.av_ref[0];
        av_ref[1] = prev_st.av_ref[1];
        av_ref[2] = prev_st.av_ref[2];
        ema_vx = prev_st.ema_vx;
        ema_vz = prev_st.ema_vz;
        imp_dx = prev_st.imp_dx;
        imp_dz = prev_st.imp_dz;
        rebound_guard_s = prev_st.rebound_guard_s;
        if (rebound_guard_s > 0.0f) {
            rebound_guard_s -= dt;
            if (rebound_guard_s < 0.0f) rebound_guard_s = 0.0f;
        }
        rearm_cd_s = prev_st.rearm_cd_s;
        if (rearm_cd_s > 0.0f) {
            rearm_cd_s -= dt;
            if (rearm_cd_s < 0.0f) rearm_cd_s = 0.0f;
        }

        /* Step A: detect hard horizontal impact or fresh body/TOI contact hint & latch direction once (with cooldown). */
        {
            ema_spd = sqrtf(ema_vx * ema_vx + ema_vz * ema_vz);
            if (!is_tipped && !handbrake_on && (has_hint || ema_spd >= 1.20f) && rebound_guard_s <= 0.0f &&
                rearm_cd_s <= 0.0f) {
                float ux = 0.0f, uz = 0.0f;
                int has_dir = 0;
                if (ema_spd >= 0.50f) {
                    ux = ema_vx / ema_spd;
                    uz = ema_vz / ema_spd;
                    has_dir = 1;
                } else if (has_hint) {
                    ux = hint_dx;
                    uz = hint_dz;
                    has_dir = 1;
                }
                if (has_dir) {
                    float prev_along = prev_st.prev_vx * ux + prev_st.prev_vz * uz;
                    float cur_along = new_vx * ux + new_vz * uz;
                    float win_drop = ema_spd - cur_along;
                    float win_th = (brake > 0.45f) ? 2.20f : 1.50f;
                    int arm = (has_hint && (win_drop > 0.60f || cur_along < ema_spd * 0.75f)) ||
                              (ema_spd >= 1.80f && ((win_drop > win_th && cur_along < ema_spd * 0.50f) ||
                                                    (cur_along < -0.15f && prev_along > 0.35f)));
                    if (arm) {
                        imp_dx = ux;
                        imp_dz = uz;
                        rebound_guard_s = 0.28f;
                        rearm_cd_s = 0.85f;
                        ema_vx = new_vx;
                        ema_vz = new_vz;
                    }
                }
            }
        }

        /* Step B: absorb post-impact horizontal reverse bounce-back unless tipped or driver intentionally drives opposite. */
        if (is_tipped) {
            rebound_guard_s = 0.0f;
        } else if (rebound_guard_s > 0.0f) {
            int32_t gear = snap->gear;
            if (throttle > 0.10f && gear != 0 && isfinite(c0[0]) && isfinite(c0[2])) {
                float c0h2 = c0[0] * c0[0] + c0[2] * c0[2];
                if (c0h2 > 0.04f) {
                    float inv_c0h = 1.0f / sqrtf(c0h2);
                    float dir_s = (gear < 0) ? -1.0f : 1.0f;
                    float intent_dot = dir_s * (c0[0] * inv_c0h * imp_dx + c0[2] * inv_c0h * imp_dz);
                    if (intent_dot < -0.25f) {
                        rebound_guard_s = 0.0f;
                    }
                }
            }
        }
        if (!is_tipped && !handbrake_on && rebound_guard_s > 0.0f && g_impact_rebound_damp > 0.001f) {
            float v_along = new_vx * imp_dx + new_vz * imp_dz;
            if (v_along < -0.08f) {
                float c_rev = clampf_s((-v_along - 0.04f) * g_impact_rebound_damp, 0.0f, -v_along - 0.02f);
                if (c_rev > 0.01f) {
                    for (bi = 0; bi < n_bodies; bi++) {
                        uintptr_t b = bodies[bi];
                        uintptr_t motion = b + OFF_BODY_MOTION;
                        uintptr_t vtable = *(const uintptr_t *)motion;
                        uintptr_t fn_lin;
                        __attribute__((aligned(16))) float imp[4];
                        if (!ptr_ok(vtable)) continue;
                        fn_lin = *(const uintptr_t *)(vtable + OFF_MOTION_VT_APPLY_LIN);
                        if (!ptr_ok(fn_lin)) continue;
                        imp[0] = masses[bi] * c_rev * imp_dx;
                        imp[1] = 0.0f;
                        imp[2] = masses[bi] * c_rev * imp_dz;
                        imp[3] = 0.0f;
                        ((hk_apply_imp_fn)fn_lin)((void *)motion, imp);
                        if (tr) {
                            tr->forces.impact_x += imp[0];
                            tr->forces.impact_z += imp[2];
                        }
                    }
                    new_vx += c_rev * imp_dx;
                    new_vz += c_rev * imp_dz;
                    cut_rev = c_rev;
                }
            }
        }

        /* Step C: 45ms sliding-window upward launch absorption (slope-aware & dt-invariant). */
        {
            float ay = (new_vy - prev_st.prev_vy) / dt;
            float v_fwd = (isfinite(c0[0]) && isfinite(c0[1]) && isfinite(c0[2]))
                              ? (new_vx * c0[0] + new_vy * c0[1] + new_vz * c0[2])
                              : 0.0f;
            float vy_slope = twk_grade_rise(v_fwd, c0[1]);
            float vy_base = fmaxf(fmaxf(vy_ref, 0.0f), vy_slope);
            float win_dvy = new_vy - vy_base;
            float c_vy = 0;
            if (!is_tipped && !handbrake_on && sf_ay <= 0.01f && g_impact_launch_damp > 0.001f &&
                new_vy > vy_slope + 0.45f && win_dvy > g_impact_launch_vy_thresh &&
                (ay > 35.0f || (has_hint && (ay > 12.0f || win_dvy > g_impact_launch_vy_thresh + 0.60f)))) {
                float eff_damp = (ay > 35.0f) ? clampf_s(g_impact_launch_damp * 0.65f, 0.0f, 0.60f)
                                              : (1.0f - expf(-22.0f * g_impact_launch_damp * dt));
                c_vy = (win_dvy - g_impact_launch_vy_thresh) * eff_damp;
            }
            float vy_floor = vy_slope + 0.25f;
            /* A fast wheel hitting its stop can launch the frame without
             * any direct body hit. Compete with the generic cut, only
             * against the upward component above grade and history. */
            if (tr && tr->rally.landing > 0 && g_susp_energy_stop && snap->is_player && !snap->is_remote &&
                !snap->is_trailer && !is_tipped && !handbrake_on && sf_ay <= .01f && c1[1] > .72f &&
                fabsf(v_fwd) > .5f && ay > 16 && new_vy > vy_floor && g_impact_launch_damp > .001f) {
                float excess = minf_s(new_vy - vy_floor, win_dvy - .5f * g_impact_launch_vy_thresh);
                float weight = tr->rally.landing * level_smoothstep(ay, 16, 48);
                float cut = minf_s(excess, minf_s(ay, 90) * dt) * weight * minf_s(.85f, g_impact_launch_damp);
                c_vy = fmaxf(c_vy, cut);
            }
            float min_cut = fminf(.01f, 1.2f * dt);
            float old_cut = c_vy > min_cut ? c_vy : 0;
            /* A resolved main-frame hit can start below the launch gate.
             * Absorb only new upward speed, and compete with the existing
             * cut rather than paying twice. No impulse into a landing. */
            if (tr && tr->launch.enabled) {
                tr->launch.state = 2;
                tr->launch.ref = vy_ref;
                tr->launch.slope = vy_slope;
                tr->launch.forward = v_fwd;
                tr->launch.ay = ay;
                tr->launch.old = c_vy;
                tr->launch.candidate = NAN;
                tr->launch.blocked = !g_impact_body_rise | ((!snap->is_player || snap->is_trailer) << 1) |
                                     (!!is_tipped << 2) | (!!handbrake_on << 3) | (!(sf_ay <= .01f) << 4) |
                                     (!(g_impact_launch_damp > .001f) << 5) | (!(c1[1] > .72f) << 6) |
                                     (!(fabsf(v_fwd) > .25f) << 7) | (!(new_vy > vy_floor) << 8) |
                                     (!(win_dvy > .5f * g_impact_launch_vy_thresh) << 9) | (!(ay > 16) << 10);
            }
            if (g_impact_body_rise && snap->is_player && !snap->is_trailer && !is_tipped && !handbrake_on &&
                sf_ay <= .01f && g_impact_launch_damp > .001f && c1[1] > .72f && fabsf(v_fwd) > .25f &&
                new_vy > vy_floor && win_dvy > .5f * g_impact_launch_vy_thresh && ay > 16) {
                float support = ride_main_support(main_body) * sr_rd_f32(main_body, OFF_BODY_INV_MASS);
                float excess = minf_s(new_vy - vy_floor, win_dvy - .5f * g_impact_launch_vy_thresh);
                float weight = level_smoothstep(ay, 16, 42) * level_smoothstep(support / dt, 12, 32);
                float cut = minf_s(minf_s(support, ay * dt), minf_s(excess, (g_impact_frame_release ? 42 : 24) * dt));
                if (support > 0 && isfinite(support)) {
                    float candidate = cut * weight * g_impact_launch_damp * (g_impact_frame_release ? .8f : .55f);
                    c_vy = fmaxf(c_vy, candidate);
                    if (tr && tr->launch.enabled) {
                        tr->launch.candidate = candidate;
                        if (candidate <= tr->launch.old) tr->launch.blocked |= 4096;
                        if (candidate <= min_cut) tr->launch.blocked |= 8192;
                    }
                } else if (tr && tr->launch.enabled)
                    tr->launch.blocked |= 2048;
            }
            if (c_vy > new_vy - vy_floor) c_vy = new_vy - vy_floor;
            if (c_vy > min_cut) {
                if (tr) tr->body_trim = fmaxf(0, c_vy - old_cut);
                for (bi = 0; bi < n_bodies; bi++) {
                    uintptr_t b = bodies[bi];
                    uintptr_t motion = b + OFF_BODY_MOTION;
                    uintptr_t vtable = *(const uintptr_t *)motion;
                    uintptr_t fn_lin;
                    __attribute__((aligned(16))) float imp[4];
                    if (!ptr_ok(vtable)) continue;
                    fn_lin = *(const uintptr_t *)(vtable + OFF_MOTION_VT_APPLY_LIN);
                    if (!ptr_ok(fn_lin)) continue;
                    imp[0] = 0.0f;
                    imp[1] = -masses[bi] * c_vy;
                    imp[2] = 0.0f;
                    imp[3] = 0.0f;
                    ((hk_apply_imp_fn)fn_lin)((void *)motion, imp);
                    if (tr) tr->forces.impact_y += imp[1];
                }
                new_vy -= c_vy;
                cut_vy = c_vy;
                if (tr && tr->launch.enabled) tr->launch.selected = cut_vy;
            }
        }

        /* Step D: 45ms sliding-window angular catapult absorption across all chassis bodies (roll/pitch only, yaw stripped). */
        {
            float dwx = av[0] - av_ref[0], dwy = av[1] - av_ref[1], dwz = av[2] - av_ref[2];
            float dw_yaw = dwx * c1[0] + dwy * c1[1] + dwz * c1[2];
            float idwx = av[0] - prev_st.prev_av[0], idwy = av[1] - prev_st.prev_av[1],
                  idwz = av[2] - prev_st.prev_av[2];
            float idw_yaw = idwx * c1[0] + idwy * c1[1] + idwz * c1[2];
            float dw_win, inst_dw, ang_acc;
            float rotation = g_impact_rotation ? g_impact_launch_damp * g_impact_rotation_scale : 0;
            dwx -= dw_yaw * c1[0];
            dwy -= dw_yaw * c1[1];
            dwz -= dw_yaw * c1[2];
            idwx -= idw_yaw * c1[0];
            idwy -= idw_yaw * c1[1];
            idwz -= idw_yaw * c1[2];
            dw_win = sqrtf(dwx * dwx + dwy * dwy + dwz * dwz);
            inst_dw = sqrtf(idwx * idwx + idwy * idwy + idwz * idwz);
            ang_acc = inst_dw / dt;
            if (isfinite(c1[1]) && c1[1] >= 0.15f && !handbrake_on && g_impact_launch_damp > 0.001f && rotation > 0 &&
                dw_win > g_impact_launch_ang_thresh && (!is_tipped || dw_win > 1.60f || ang_acc > 30.0f || has_hint) &&
                (ang_acc > 30.0f || has_hint || dw_win > 1.60f)) {
                float frac = (ang_acc > 30.0f)
                                 ? clampf_s(((dw_win - g_impact_launch_ang_thresh) * rotation) / dw_win, 0.0f, 0.65f)
                                 : clampf_s(((dw_win - g_impact_launch_ang_thresh) / dw_win) *
                                                (1.0f - expf(-20.0f * rotation * dt)),
                                            0.0f, 0.50f);
                if (frac > 0.005f) {
                    for (bi = 0; bi < n_bodies; bi++) {
                        uintptr_t b = bodies[bi];
                        void **m_vtbl = *(void ***)(b + OFF_BODY_MOTION);
                        const float *b_av = (const float *)(b + OFF_BODY_ANGVEL);
                        if (!ptr_ok((uintptr_t)m_vtbl)) continue;
                        if (!isfinite(b_av[0]) || !isfinite(b_av[1]) || !isfinite(b_av[2])) continue;
                        {
                            void (*set_av_fn)(void *, const float *) =
                                (void (*)(void *, const float *))m_vtbl[OFF_MOTION_VT_SET_AV / 8];
                            if (ptr_ok((uintptr_t)set_av_fn)) {
                                __attribute__((aligned(16))) float nav[4];
                                nav[0] = b_av[0] - dwx * frac;
                                nav[1] = b_av[1] - dwy * frac;
                                nav[2] = b_av[2] - dwz * frac;
                                nav[3] = 0.0f;
                                set_av_fn((void *)(b + OFF_BODY_MOTION), nav);
                                if (tr && b == main_body) {
                                    tr->forces.impact_dw[0] = -dwx * frac;
                                    tr->forces.impact_dw[1] = -dwy * frac;
                                    tr->forces.impact_dw[2] = -dwz * frac;
                                }
                                if (bi == 0) {
                                    new_av[0] = nav[0];
                                    new_av[1] = nav[1];
                                    new_av[2] = nav[2];
                                }
                            }
                        }
                    }
                    cut_w = dw_win * frac;
                }
            }
        }

        /* Step E: update sliding baselines & pre-impact horizontal EMA (symmetric tracking). */
        {
            float a_win = clampf_s(dt / 0.045f, 0.02f, 0.65f);
            vy_ref += a_win * (new_vy - vy_ref);
            av_ref[0] += a_win * (new_av[0] - av_ref[0]);
            av_ref[1] += a_win * (new_av[1] - av_ref[1]);
            av_ref[2] += a_win * (new_av[2] - av_ref[2]);
            if (rebound_guard_s <= 0.0f) {
                float a_ema = clampf_s(dt / 0.080f, 0.02f, 0.50f);
                ema_vx += a_ema * (new_vx - ema_vx);
                ema_vz += a_ema * (new_vz - ema_vz);
            }
        }
    } else {
        vy_ref = (new_vy > 0.0f) ? new_vy : 0.0f;
        av_ref[0] = new_av[0];
        av_ref[1] = new_av[1];
        av_ref[2] = new_av[2];
        ema_vx = new_vx;
        ema_vz = new_vz;
        rebound_guard_s = 0.0f;
        rearm_cd_s = 0.0f;
    }

    st->last_ms = now_ms;
    st->pos[0] = com[0];
    st->pos[1] = com[1];
    st->pos[2] = com[2];
    st->prev_vx = new_vx;
    st->prev_vy = new_vy;
    st->prev_vz = new_vz;
    st->prev_av[0] = new_av[0];
    st->prev_av[1] = new_av[1];
    st->prev_av[2] = new_av[2];
    st->vy_ref = vy_ref;
    st->av_ref[0] = av_ref[0];
    st->av_ref[1] = av_ref[1];
    st->av_ref[2] = av_ref[2];
    st->ema_vx = ema_vx;
    st->ema_vz = ema_vz;
    st->imp_dx = imp_dx;
    st->imp_dz = imp_dz;
    st->rebound_guard_s = rebound_guard_s;
    st->rearm_cd_s = rearm_cd_s;
    st->valid = 1;

    if (tr) {
        tr->imp_dv = cut_rev + cut_vy;
        tr->imp_dw = cut_w;
    }
    if (twk_impact_step_hit(cut_rev, cut_vy, cut_w)) {
        ++st->damp_hits;
        LONG hits = InterlockedIncrement(&g_impact_damp_hits);
        if (g_event_log && g_impact_log_count < 60) {
            LONGLONG now_ll = (LONGLONG)now_ms;
            LONGLONG prev_ll = g_impact_last_ms;
            if (now_ll >= prev_ll && (now_ll - prev_ll) >= 1500LL &&
                InterlockedCompareExchange64(&g_impact_last_ms, now_ll, prev_ll) == prev_ll) {
                LONG idx = InterlockedIncrement(&g_impact_log_count) - 1;
                if (idx < 60) {
                    char line[224], *p = line;
                    p = ps(p, "[ImpactReshape] #");
                    p = pu(p, (unsigned int)(idx + 1));
                    p = ps(p, " LaunchDamp: cut_rev=");
                    p = pf2(p, cut_rev);
                    p = ps(p, " cut_vy=");
                    p = pf2(p, cut_vy);
                    p = ps(p, " cut_w=");
                    p = pf2(p, cut_w);
                    p = ps(p, " vy=");
                    p = pf2(p, new_vy);
                    p = ps(p, " nb=");
                    p = pu(p, (unsigned int)n_bodies);
                    p = ps(p, " hits=");
                    p = pu(p, (unsigned int)hits);
                    *p = 0;
                    log_line(line);
                }
            }
        }
    }
}

void impact_damp_reset(void)
{
    memset(g_body_impact_hints, 0, sizeof(g_body_impact_hints));
    g_body_impact_lock = 0;
    g_body_impact_hint_last_ms = 0;

    memset(g_impact_chassis_ms, 0, sizeof(g_impact_chassis_ms));
    memset(g_impact_wheel_ms, 0, sizeof(g_impact_wheel_ms));
    g_impact_chassis_lock = 0;
    memset((void *)g_ichassis_trk, 0, sizeof(g_ichassis_trk));
    memset((void *)g_ichassis_body, 0, sizeof(g_ichassis_body));
    memset((void *)g_ichassis_ms, 0, sizeof(g_ichassis_ms));
    g_ichassis_rr = 0u;

    memset(g_chassis_dis_props, 0, sizeof(g_chassis_dis_props));
    g_chassis_dis_cursor = 0u;
    g_chassis_dis_lock = 0;
}
