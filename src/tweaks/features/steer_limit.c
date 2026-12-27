#include "../tweaks_internal.h"

typedef struct {
    uintptr_t wheel;
    ULONGLONG last_ms;
    float cur_ang;
    unsigned char valid;
} SteerWheelState;

#define STEER_STATE_MAX 128u
static SteerWheelState g_steer_states[STEER_STATE_MAX];
static volatile LONG g_steer_state_lock = 0;

static float steer_limit_hook_impl(void *wheel, float req_ang, void *action)
{
    uintptr_t body;
    const float *lv;
    float dt = g_last_phys_dt;
    float v2, spd_ms, ang_scale = 1.0f, out, drift_relief;
    SteerWheelState *st = NULL;
    ULONGLONG now_ms;
    unsigned int base, p, empty_i, lru_i;
    ULONGLONG oldest_ms;
    int stale;

    if (!isfinite(req_ang)) return req_ang;
    if (!(dt > 0.0f && dt <= 0.1f)) dt = 1.0f / 60.0f;
    if (!g_on[G_STEER] || !wheel) return req_ang;
    if (!ptr_ok((uintptr_t)wheel)) return req_ang;
    if (((const unsigned char *)wheel)[OFF_WHEEL_STEER_DIS] != 0) return req_ang;
    if (!ptr_ok((uintptr_t)action)) return req_ang;
    {
        uintptr_t truck = *(const uintptr_t *)((const unsigned char *)action + OFF_ACT_TRUCK);
        if (!ptr_ok(truck)) return req_ang;
        if (*(const unsigned char *)(truck + OFF_TRUCK_IS_REMOTE) != 0u) return req_ang;
        if (*(const unsigned char *)(truck + OFF_TRUCK_IS_TRAILER) != 0u) return req_ang;
        if ((*(const uint32_t *)(truck + OFF_TRUCK_FLAGS) & 0x200u) == 0u) return req_ang;
    }
    if (absf_s(req_ang) < 1e-4f) {
        float wmax = *(const float *)((const unsigned char *)wheel + OFF_WHEEL_MAX_STEER);
        if (!isfinite(wmax) || absf_s(wmax) < 1e-4f) return req_ang;
    }

    body = *(const uintptr_t *)((const unsigned char *)wheel + OFF_WHEEL_CHASSIS_BODY);
    if (!ptr_ok(body)) return req_ang;
    lv = (const float *)(body + OFF_BODY_LINVEL);
    if (!isfinite(lv[0]) || !isfinite(lv[2])) return req_ang;
    v2 = lv[0] * lv[0] + lv[2] * lv[2];
    if (!isfinite(v2) || v2 < 0.0f || v2 >= 10000.0f) return req_ang;
    spd_ms = sqrtf(v2);

    drift_relief =
        (g_on[G_CORNER_SLIP] && g_scout_drift_on && __atomic_load_n(&g_aniso_active_cnt, __ATOMIC_RELAXED) > 0)
            ? aniso_get_drift_steer_relief(body)
            : 0.0f;

    base = (unsigned int)(((uintptr_t)wheel >> 6) ^ ((uintptr_t)wheel >> 15)) & (STEER_STATE_MAX - 1u);
    empty_i = STEER_STATE_MAX;
    lru_i = base;
    spin_lock_acquire(&g_steer_state_lock);
    now_ms = phys_now_ms();
    oldest_ms = g_steer_states[base].last_ms;
    for (p = 0u; p < 8u; p++) {
        unsigned int idx = (base + p) & (STEER_STATE_MAX - 1u);
        SteerWheelState *cs = &g_steer_states[idx];
        if (cs->wheel == (uintptr_t)wheel) {
            st = cs;
            break;
        }
        if (cs->wheel == 0u && empty_i == STEER_STATE_MAX) empty_i = idx;
        if (cs->last_ms < oldest_ms) {
            oldest_ms = cs->last_ms;
            lru_i = idx;
        }
    }
    if (!st) {
        st = &g_steer_states[(empty_i < STEER_STATE_MAX) ? empty_i : lru_i];
        st->wheel = (uintptr_t)wheel;
        st->valid = 0;
    }
    stale = (!st->valid || !isfinite(st->cur_ang) ||
             (st->last_ms != 0 && now_ms >= st->last_ms && (now_ms - st->last_ms) > 2000ULL));
    out = twk_math_steer_slew_step(stale ? req_ang : st->cur_ang, req_ang, spd_ms, drift_relief, dt, g_steer_low_kmh,
                                   g_steer_high_kmh, g_steer_angle_limit ? g_steer_high_max : 1.0f, g_steer_high_rate,
                                   &ang_scale);
    if (stale || !g_steer_rate_limit) {
        /* Track the actual target while slew is off so re-enabling starts from the current angle. */
        out = req_ang * ang_scale;
    }
    st->last_ms = now_ms;
    st->cur_ang = out;
    st->valid = 1;
    spin_lock_release(&g_steer_state_lock);

    if (trace_active() && (ang_scale < 0.995f || absf_s(out - req_ang) > 0.01f)) {
        trace_record_steer(body, ang_scale);
    }
    return out;
}

TWK_HOOK_WRAP(float, steer_limit_hook, (void *wheel, float req_ang, void *action), (wheel, req_ang, action))

typedef struct {
    uintptr_t entry;
    ULONGLONG last_ms;
    float cur_val;
    unsigned char valid;
} ArticSteerState;

#define ARTIC_STATE_MAX 32u
static ArticSteerState g_artic_states[ARTIC_STATE_MAX];
static unsigned int g_artic_state_used = 0;
static unsigned int g_artic_state_cursor = 0;
static volatile LONG g_artic_state_lock = 0;

static float artic_steer_hook_impl(void *truck, void *entry, float raw_steer, float dt)
{
    uintptr_t chassis, body;
    const float *lv;
    float v2, spd, ws, min_a, max_a, half_range, ang_scale, target, cur, diff, max_rate, max_delta, out;
    ArticSteerState *st = NULL;
    ULONGLONG now_ms;
    unsigned int j;

    if (!isfinite(raw_steer)) return raw_steer;
    if (!(dt > 0.0f && dt <= 0.1f)) dt = 1.0f / 60.0f;
    if (!g_on[G_ARTIC_STEER] || !truck || !entry) return raw_steer;
    if (!ptr_ok((uintptr_t)truck) || !ptr_ok((uintptr_t)entry)) return raw_steer;
    if (*(const unsigned char *)((const unsigned char *)truck + OFF_TRUCK_IS_TRAILER) != 0u) return raw_steer;
    if (*(const unsigned char *)((const unsigned char *)truck + OFF_TRUCK_IS_REMOTE) != 0u) return raw_steer;
    if ((*(const uint32_t *)((const unsigned char *)truck + OFF_TRUCK_FLAGS) & 0x200u) == 0u) return raw_steer;

    chassis = *(const uintptr_t *)((const unsigned char *)truck + OFF_TRUCK_CHASSIS);
    if (!ptr_ok(chassis)) return raw_steer;
    body = *(const uintptr_t *)(chassis + OFF_CHASSIS_MAIN_BODY);
    if (!ptr_ok(body)) return raw_steer;
    lv = (const float *)(body + OFF_BODY_LINVEL);
    if (!isfinite(lv[0]) || !isfinite(lv[2])) return raw_steer;
    v2 = lv[0] * lv[0] + lv[2] * lv[2];
    if (!isfinite(v2) || v2 < 0.0f || v2 >= 10000.0f) return raw_steer;
    spd = sqrtf(v2);

    min_a = *(const float *)((const unsigned char *)entry + 0x60);
    max_a = *(const float *)((const unsigned char *)entry + 0x64);
    half_range = 1.0f;
    if (isfinite(min_a) && isfinite(max_a)) {
        float hr = 0.5f * absf_s(max_a - min_a);
        if (hr >= 0.15f && hr <= 2.0f) half_range = hr;
    }

    ws = twk_math_speed_steer_weight(spd, g_steer_low_kmh, g_steer_high_kmh);
    ang_scale = 1.0f - (1.0f - clampf_s(g_steer_high_max, 0.25f, 1.0f)) * ws;
    spin_lock_acquire(&g_artic_state_lock);
    now_ms = GetTickCount64();
    for (j = 0; j < g_artic_state_used; j++) {
        if (g_artic_states[j].entry == (uintptr_t)entry) {
            st = &g_artic_states[j];
            break;
        }
    }
    if (!st) {
        float init_val = (ws > 0.001f) ? (raw_steer * ang_scale) : raw_steer;
        if (g_artic_state_used < ARTIC_STATE_MAX) {
            st = &g_artic_states[g_artic_state_used++];
        } else {
            st = &g_artic_states[(g_artic_state_cursor++) % ARTIC_STATE_MAX];
        }
        st->entry = (uintptr_t)entry;
        st->last_ms = now_ms;
        st->cur_val = init_val;
        st->valid = 1;
        spin_lock_release(&g_artic_state_lock);
        return init_val;
    }

    if (ws <= 0.001f || !st->valid || (st->last_ms != 0 && now_ms >= st->last_ms && (now_ms - st->last_ms) > 2000ULL) ||
        !isfinite(st->cur_val) || absf_s(raw_steer - st->cur_val) > 2.5f) {
        float init_val = (ws > 0.001f) ? (raw_steer * ang_scale) : raw_steer;
        st->last_ms = now_ms;
        st->cur_val = init_val;
        st->valid = 1;
        spin_lock_release(&g_artic_state_lock);
        return init_val;
    }

    target = raw_steer * ang_scale;
    cur = st->cur_val;
    diff = target - cur;
    max_rate = (clampf_s(g_steer_high_rate, 0.15f, 5.0f) / ws) / half_range;
    if (absf_s(target) < absf_s(cur) || (target * cur < 0.0f)) {
        max_rate *= 3.0f;
    }
    max_delta = max_rate * dt;
    out = cur + clampf_s(diff, -max_delta, max_delta);
    st->last_ms = now_ms;
    st->cur_val = out;
    spin_lock_release(&g_artic_state_lock);
    if (trace_active() && (ang_scale < 0.995f || absf_s(out - raw_steer) > 0.01f)) {
        trace_record_artic((uintptr_t)truck, ang_scale);
    }
    return out;
}

TWK_HOOK_WRAP(float, artic_steer_hook, (void *truck, void *entry, float raw_steer, float dt),
              (truck, entry, raw_steer, dt))

static float tire_friction_hook_impl(void *wheel, void *action, float raw_mu)
{
    uintptr_t body;
    const float *lv;
    float v2, spd, ws, steer_rad, ts, w_steer, w_rsc, wmax, axle_w;
    float base_mu, f_norm, f_rsc, eff_f, drop, mult;

    if (!g_on[G_CORNER_SLIP] || g_orig_contact_build_jac != NULL || g_corner_slip_drop <= 0.001f || !isfinite(raw_mu) ||
        raw_mu <= 0.0f)
        return raw_mu;
    if (!ptr_ok((uintptr_t)wheel) || !ptr_ok((uintptr_t)action)) return raw_mu;
    {
        uintptr_t slip_veh = *(const uintptr_t *)((const unsigned char *)action + OFF_ACT_TRUCK);
        if (!ptr_ok(slip_veh)) return raw_mu;
        if (*(const unsigned char *)(slip_veh + OFF_TRUCK_IS_TRAILER) != 0u) return raw_mu;
        if (*(const unsigned char *)(slip_veh + OFF_TRUCK_IS_REMOTE) != 0u) return raw_mu;
        if ((*(const uint32_t *)(slip_veh + OFF_TRUCK_FLAGS) & 0x200u) == 0u) return raw_mu;
    }

    {
        const unsigned char *wp = (const unsigned char *)wheel;
        float mud_d = *(const float *)(wp + OFF_WHEEL_MUD_DEPTH);
        float wat_d = *(const float *)(wp + OFF_WHEEL_WATER_DEPTH);
        base_mu = *(const float *)(wp + 0xA4);
        if (wp[OFF_WHEEL_STEER_DIS] != 0) return raw_mu;
        if (wp[0x1C0] != 0) return raw_mu;
        if (isfinite(mud_d) && mud_d > 0.025f) return raw_mu;
        if (isfinite(wat_d) && wat_d > 0.05f) return raw_mu;
    }

    steer_rad = *(const float *)((const unsigned char *)action + OFF_ACT_STEER_RAD);
    if (!isfinite(steer_rad) || absf_s(steer_rad) <= 0.05f) return raw_mu;

    body = *(const uintptr_t *)((const unsigned char *)wheel + OFF_WHEEL_CHASSIS_BODY);
    if (!ptr_ok(body)) return raw_mu;
    lv = (const float *)(body + OFF_BODY_LINVEL);
    v2 = lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2];
    if (!isfinite(v2) || v2 < 0.0f || v2 >= 10000.0f) return raw_mu;
    spd = sqrtf(v2);

    ws = twk_math_speed_steer_weight(spd, g_steer_low_kmh, g_steer_high_kmh);
    ts = clampf_s((absf_s(steer_rad) - 0.05f) / 0.25f, 0.0f, 1.0f);
    w_steer = ts * ts * (3.0f - 2.0f * ts);
    if (w_steer <= 0.001f) return raw_mu;

    w_rsc = 0.0f;
    if (spd > 2.5f) {
        const float *c0 = (const float *)(body + OFF_BODY_XFORM_C0);
        const float *c1 = (const float *)(body + OFF_BODY_XFORM_C1);
        const float *av = (const float *)(body + OFF_BODY_ANGVEL);
        if (isfinite(c0[0]) && isfinite(c0[1]) && isfinite(c0[2]) && isfinite(c1[0]) && isfinite(c1[1]) &&
            isfinite(c1[2]) && isfinite(av[0]) && isfinite(av[1]) && isfinite(av[2])) {
            float lat_tilt_sin = c0[2] * c1[0] - c0[0] * c1[2];
            float wr = av[0] * c0[0] + av[1] * c0[1] + av[2] * c0[2];
            float roll_dc1y = wr * lat_tilt_sin;
            if (roll_dc1y < -0.02f) {
                float t_tilt = clampf_s((absf_s(lat_tilt_sin) - 0.21f) / 0.24f, 0.0f, 1.0f);
                float s_tilt = t_tilt * t_tilt * (3.0f - 2.0f * t_tilt);
                float t_wr = clampf_s((absf_s(wr) - 0.30f) / 0.45f, 0.0f, 1.0f);
                float s_wr = t_wr * t_wr * (3.0f - 2.0f * t_wr);
                float t_sp = clampf_s((spd - 2.5f) / 3.5f, 0.0f, 1.0f);
                float s_sp = t_sp * t_sp * (3.0f - 2.0f * t_sp);
                w_rsc = ((s_tilt > s_wr) ? s_tilt : s_wr) * s_sp;
            }
        }
    }

    f_norm = ws * w_steer;
    if (g_on[G_HIGHWAY_FRIC] && isfinite(base_mu) && base_mu > 0.0f && raw_mu > base_mu * 1.02f) {
        f_norm *= 0.50f;
    }
    f_rsc = w_rsc * w_steer * 1.25f;
    eff_f = (f_norm > f_rsc) ? f_norm : f_rsc;
    if (eff_f <= 0.001f) return raw_mu;

    wmax = *(const float *)((const unsigned char *)wheel + OFF_WHEEL_MAX_STEER);
    axle_w = (isfinite(wmax) && absf_s(wmax) > 0.05f) ? 1.00f : 0.72f;
    drop = clampf_s(clampf_s(g_corner_slip_drop, 0.0f, 0.60f) * eff_f * axle_w, 0.0f, 0.45f);
    mult = clampf_s(1.0f - corner_slip_speed_weight(spd) * drop, 0.55f, 1.0f);
    if (trace_active() && mult < 0.995f) {
        uintptr_t slip_veh = *(const uintptr_t *)((const unsigned char *)action + OFF_ACT_TRUCK);
        if (ptr_ok(slip_veh)) {
            trace_record_slip(slip_veh, mult, 1.0f);
        }
    }
    return raw_mu * mult;
}

TWK_HOOK_WRAP(float, tire_friction_hook, (void *wheel, void *action, float raw_mu), (wheel, action, raw_mu))

void steer_limit_reset(void)
{
    spin_lock_acquire(&g_steer_state_lock);
    memset(g_steer_states, 0, sizeof(g_steer_states));
    spin_lock_release(&g_steer_state_lock);
    spin_lock_acquire(&g_artic_state_lock);
    memset(g_artic_states, 0, sizeof(g_artic_states));
    g_artic_state_used = 0;
    g_artic_state_cursor = 0;
    spin_lock_release(&g_artic_state_lock);
}
