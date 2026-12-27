#include "../tweaks_internal.h"

#define OFFROAD_MAX_WHEELS 32u
#define OFFROAD_MAX_BODIES 8u

#if defined(SR_OFFLINE_EXPERIMENTS) || defined(SR_ENGINE_TEST_HOOKS)
static volatile LONG g_offroad_baseline_live = 0;
#endif
static volatile LONG g_offroad_user_marks = 0;

/* Active player truck wheel/chassis pointers for lock-free contact filtering */
static volatile uintptr_t g_prof_player_truck = 0;
static volatile ULONGLONG g_prof_wheel_ms;
static volatile uint32_t g_prof_wheel_cnt = 0u;
static volatile uintptr_t g_prof_bodies[OFFROAD_MAX_BODIES];
static volatile uint32_t g_prof_body_cnt = 0u;

/* Havok-thread atomic accumulators (drained per window) */
static volatile uint32_t g_at_w_toi_terr = 0u;
static volatile uint32_t g_at_w_toi_stat = 0u;
static volatile uint32_t g_at_w_toi_dyn = 0u;
static volatile uint32_t g_at_w_man_add = 0u;
static volatile uint32_t g_at_w_toi_vn_bits = 0u;
static volatile uint32_t g_at_filtered, g_at_smoothed;
static volatile uint32_t g_at_stub_hit = 0u;
static volatile uint32_t g_at_stub_miss_sw = 0u;
static volatile uint32_t g_at_w_pen_bits = 0u;
static volatile uint32_t g_at_b_con = 0u;
static volatile uint32_t g_at_b_toi = 0u;
static volatile uint32_t g_at_b_dig = 0u;
static volatile uint32_t g_at_b_dig_bits = 0u;
static volatile uint32_t g_at_aniso_skip = 0u;

/* Single-writer physics-step state */
typedef struct {
    OffroadWindow macro;
    uint32_t mode;
    int force_on;
    int win_active;
    ULONGLONG win_start_ms;
    uintptr_t prev_truck, prev_chassis, prev_body;
    ULONGLONG prev_step_ms;
    float prev_lv[3];
    float prev_av[3];
    float prev_a_local[3];
    int has_prev_step;
    int has_prev_accel;
    float prev_d_eff;
    int has_prev_d;
    float prev_mud[OFFROAD_MAX_WHEELS];
    int prev_mud_cnt;

    /* Per-window accumulators */
    OffroadWinRow w;
    float win_mud_sum;
    uint32_t win_mud_steps;
    float win_slip_lat_max;
    int win_sky_lvl_conflict;
    int win_grounded;
    float win_dt_sum;
    uint32_t win_steps;
} OffroadProfState;

static OffroadProfState g_prof;

static void atomic_max_pos_f32(volatile uint32_t *dst_bits, float val)
{
    uint32_t cur, next;
    float cur_f;
    if (!isfinite(val) || val <= 0.0f) return;
    memcpy(&next, &val, sizeof(next));
    cur = __atomic_load_n(dst_bits, __ATOMIC_RELAXED);
    for (;;) {
        memcpy(&cur_f, &cur, sizeof(cur_f));
        if (isfinite(cur_f) && cur_f >= val) return;
        if (__atomic_compare_exchange_n(dst_bits, &cur, next, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    }
}

static float atomic_exch_f32(volatile uint32_t *src_bits)
{
    uint32_t raw = __atomic_exchange_n(src_bits, 0u, __ATOMIC_RELAXED);
    float f = 0.0f;
    memcpy(&f, &raw, sizeof(f));
    return (isfinite(f) && f >= 0.0f) ? f : 0.0f;
}

static float signed_absmax_f32(float cur, float cand)
{
    if (!isfinite(cand)) return cur;
    return (twk_absf(cand) > twk_absf(cur)) ? cand : cur;
}

static float posmax_f32(float cur, float cand)
{
    if (!isfinite(cand)) return cur;
    return (cand > cur) ? cand : cur;
}

static void prof_reset_window(ULONGLONG now_ms)
{
    memset(&g_prof.w, 0, sizeof(g_prof.w));
    g_prof.w.d_min = 99.0f;
    g_prof.win_mud_sum = 0.0f;
    g_prof.win_mud_steps = 0u;
    g_prof.win_slip_lat_max = 0.0f;
    g_prof.win_sky_lvl_conflict = 0;
    g_prof.win_grounded = 0;
    g_prof.win_dt_sum = 0.0f;
    g_prof.win_steps = 0u;
    g_prof.win_start_ms = now_ms;
    g_prof.win_active = 1;
}

void offroad_prof_reset(void)
{
#if defined(SR_OFFLINE_EXPERIMENTS) || defined(SR_ENGINE_TEST_HOOKS)
    __atomic_store_n(&g_offroad_baseline_live, g_offroad_prof_baseline ? 1 : 0, __ATOMIC_RELEASE);
#endif
    __atomic_store_n(&g_offroad_user_marks, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_prof_player_truck, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_prof_wheel_ms, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_at_filtered, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_smoothed, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_prof_wheel_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_prof_body_cnt, 0u, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < OFFROAD_MAX_WHEELS; ++i)
        ride_bind(i, 0);
    memset((void *)g_prof_bodies, 0, sizeof(g_prof_bodies));
    __atomic_store_n(&g_at_w_toi_terr, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_w_toi_stat, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_w_toi_dyn, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_w_man_add, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_w_toi_vn_bits, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_stub_hit, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_stub_miss_sw, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_w_pen_bits, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_b_con, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_b_toi, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_b_dig, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_b_dig_bits, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_at_aniso_skip, 0u, __ATOMIC_RELAXED);
    tire_drain_contacts(NULL);
    rut_publish(NULL);
    rut_drain(NULL);
    rut_probe_flush(NULL);
    water_entry_reset();
    mud_entry_reset();
    offroad_drag_reset();
    memset(&g_prof, 0, sizeof(g_prof));
}

void twk_offroad_prof_sync_cfg(void)
{
    fluid_ramp_step(NULL);
    water_entry_reset();
    mud_entry_reset();
    if (!g_offroad_prof) __atomic_store_n(&g_offroad_fluid_cb, 0u, __ATOMIC_RELEASE);
#if defined(SR_OFFLINE_EXPERIMENTS) || defined(SR_ENGINE_TEST_HOOKS)
    __atomic_store_n(&g_offroad_baseline_live, g_offroad_prof_baseline ? 1 : 0, __ATOMIC_RELEASE);
#endif
}

#if defined(SR_OFFLINE_EXPERIMENTS) || defined(SR_ENGINE_TEST_HOOKS)
int twk_offroad_prof_toggle_baseline(void)
{
    LONG cur = __atomic_load_n(&g_offroad_baseline_live, __ATOMIC_ACQUIRE);
    for (;;) {
        LONG next = cur ? 0 : 1;
        if (InterlockedCompareExchange(&g_offroad_baseline_live, next, cur) == cur) {
            return (int)next;
        }
        cur = __atomic_load_n(&g_offroad_baseline_live, __ATOMIC_ACQUIRE);
    }
}

int twk_offroad_baseline_active(void)
{
    return __atomic_load_n(&g_offroad_baseline_live, __ATOMIC_ACQUIRE) ? 1 : 0;
}

void twk_offroad_prof_mark_user(void)
{
    InterlockedIncrement(&g_offroad_user_marks);
}

#endif

void offroad_prof_register_player(const TruckFrameSnapshot *snap)
{
    uintptr_t wheels[OFFROAD_MAX_WHEELS] = { 0 };
    uintptr_t bodies[OFFROAD_MAX_BODIES];
    uint32_t wcnt = 0u;
    size_t i;

    if (!snap || !snap->is_player || snap->is_remote || snap->is_trailer) return;

    if (ptr_ok(snap->wheels_beg) && ptr_ok(snap->wheels_end) && snap->wheels_end > snap->wheels_beg) {
        size_t n = (size_t)((snap->wheels_end - snap->wheels_beg) >> 3);
        if (n > 32u) n = 32u;
        wcnt = (uint32_t)n;
        for (i = 0u; i < n; i++) {
            uintptr_t wm = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
            uintptr_t wh, wb;
            if (!ptr_ok(wm)) continue;
            wh = *(const uintptr_t *)(wm + OFF_WMODEL_WHEEL);
            if (!ptr_ok(wh)) continue;
            wb = *(const uintptr_t *)(wh + OFF_WHEEL_WHEEL_BODY);
            if (ptr_ok(wb)) wheels[i] = wb;
        }
    }

    uint32_t bcnt = ride_chassis_bodies(snap, bodies, OFFROAD_MAX_BODIES);

    uint32_t prev_count = __atomic_exchange_n(&g_prof_wheel_cnt, 0u, __ATOMIC_ACQ_REL);
    rut_publish(snap);
    __atomic_store_n(&g_prof_body_cnt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_prof_wheel_ms, snap->now_ms, __ATOMIC_RELEASE);
    __atomic_store_n(&g_prof_player_truck, snap->truck, __ATOMIC_RELEASE);
    for (i = 0u; i < wcnt || i < prev_count; i++)
        ride_bind((unsigned)i, wheels[i]);
    __atomic_store_n(&g_prof_wheel_cnt, wcnt, __ATOMIC_RELEASE);
    for (i = 0u; i < bcnt; i++) {
        __atomic_store_n(&g_prof_bodies[i], bodies[i], __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_prof_body_cnt, bcnt, __ATOMIC_RELEASE);
}

int offroad_prof_is_player_wheel(uintptr_t wbody)
{
    if (!wbody || GetTickCount64() - __atomic_load_n(&g_prof_wheel_ms, __ATOMIC_ACQUIRE) > 250ULL) return 0;
    return ride_find(wbody, __atomic_load_n(&g_prof_wheel_cnt, __ATOMIC_ACQUIRE)) >= 0;
}

int offroad_prof_is_player_body(uintptr_t cbody)
{
    uint32_t cnt, i;
    if (!cbody || GetTickCount64() - __atomic_load_n(&g_prof_wheel_ms, __ATOMIC_ACQUIRE) > 250ULL) return 0;
    cnt = __atomic_load_n(&g_prof_body_cnt, __ATOMIC_ACQUIRE);
    if (cnt > OFFROAD_MAX_BODIES) cnt = OFFROAD_MAX_BODIES;
    for (i = 0u; i < cnt; i++) {
        if (__atomic_load_n(&g_prof_bodies[i], __ATOMIC_RELAXED) == cbody) return 1;
    }
    return 0;
}

void offroad_prof_note_wheel_toi(int is_manifold, int bucket, float vn)
{
    if (is_manifold) {
        __atomic_fetch_add(&g_at_w_man_add, 1u, __ATOMIC_RELAXED);
        return;
    }
    if (bucket == 0)
        __atomic_fetch_add(&g_at_w_toi_terr, 1u, __ATOMIC_RELAXED);
    else if (bucket == 1)
        __atomic_fetch_add(&g_at_w_toi_stat, 1u, __ATOMIC_RELAXED);
    else
        __atomic_fetch_add(&g_at_w_toi_dyn, 1u, __ATOMIC_RELAXED);
    atomic_max_pos_f32(&g_at_w_toi_vn_bits, vn);
}

void offroad_prof_note_terrain(int filtered, int smoothed)
{
    if (filtered) __atomic_fetch_add(&g_at_filtered, 1u, __ATOMIC_RELAXED);
    if (smoothed) __atomic_fetch_add(&g_at_smoothed, 1u, __ATOMIC_RELAXED);
}

void offroad_prof_note_wheel_contact(int anti_stubbed, int stub_miss_sw, float pen_frac)
{
    if (anti_stubbed) __atomic_fetch_add(&g_at_stub_hit, 1u, __ATOMIC_RELAXED);
    if (stub_miss_sw) __atomic_fetch_add(&g_at_stub_miss_sw, 1u, __ATOMIC_RELAXED);
    atomic_max_pos_f32(&g_at_w_pen_bits, pen_frac);
}

void offroad_prof_note_body_contact(int is_toi, int is_dig, float pen_m)
{
    __atomic_fetch_add(&g_at_b_con, 1u, __ATOMIC_RELAXED);
    if (is_toi) __atomic_fetch_add(&g_at_b_toi, 1u, __ATOMIC_RELAXED);
    if (is_dig) {
        __atomic_fetch_add(&g_at_b_dig, 1u, __ATOMIC_RELAXED);
        atomic_max_pos_f32(&g_at_b_dig_bits, pen_m);
    }
}

void offroad_prof_note_aniso_skip(void)
{
    __atomic_fetch_add(&g_at_aniso_skip, 1u, __ATOMIC_RELAXED);
}

int offroad_prof_compute_step_kinematics(const float lv[3], const float av[3], const float fwd[3], const float up[3],
                                         const float prev_lv[3], const float prev_av[3], const float prev_a_local[3],
                                         int has_prev_accel, float dt, OffroadStepKin *out)
{
    float dvx, dvy, dvz, ax, ay, az, lat[3], lat_len2, inv_dt;
    if (!lv || !av || !fwd || !up || !prev_lv || !prev_av || !out) return 0;
    if (!isfinite(dt) || dt <= 1e-4f || dt > 0.1f) return 0;

    inv_dt = 1.0f / dt;
    dvx = lv[0] - prev_lv[0];
    dvy = lv[1] - prev_lv[1];
    dvz = lv[2] - prev_lv[2];
    ax = dvx * inv_dt;
    ay = dvy * inv_dt;
    az = dvz * inv_dt;

    /* right/lateral axis = up x fwd */
    lat[0] = up[1] * fwd[2] - up[2] * fwd[1];
    lat[1] = up[2] * fwd[0] - up[0] * fwd[2];
    lat[2] = up[0] * fwd[1] - up[1] * fwd[0];
    lat_len2 = lat[0] * lat[0] + lat[1] * lat[1] + lat[2] * lat[2];
    if (isfinite(lat_len2) && lat_len2 >= 1e-4f) {
        float inv_l = 1.0f / sqrtf(lat_len2);
        lat[0] *= inv_l;
        lat[1] *= inv_l;
        lat[2] *= inv_l;
    } else {
        lat[0] = lat[1] = lat[2] = 0.0f;
    }

    out->a_local[0] = ax * fwd[0] + ay * fwd[1] + az * fwd[2];
    out->a_local[1] = ax * lat[0] + ay * lat[1] + az * lat[2];
    out->a_local[2] = ax * up[0] + ay * up[1] + az * up[2];
    out->a_3d = sqrtf(ax * ax + ay * ay + az * az);
    out->dv_fwd = dvx * fwd[0] + dvy * fwd[1] + dvz * fwd[2];
    out->dv_up = dvx * up[0] + dvy * up[1] + dvz * up[2];
    out->w_mag = sqrtf(av[0] * av[0] + av[1] * av[1] + av[2] * av[2]);
    {
        float dawx = (av[0] - prev_av[0]) * inv_dt;
        float dawy = (av[1] - prev_av[1]) * inv_dt;
        float dawz = (av[2] - prev_av[2]) * inv_dt;
        out->ang_acc = sqrtf(dawx * dawx + dawy * dawy + dawz * dawz);
    }

    if (has_prev_accel && prev_a_local) {
        float j0 = (out->a_local[0] - prev_a_local[0]) * inv_dt;
        float j1 = (out->a_local[1] - prev_a_local[1]) * inv_dt;
        float j2 = (out->a_local[2] - prev_a_local[2]) * inv_dt;
        out->jerk_3d = sqrtf(j0 * j0 + j1 * j1 + j2 * j2);
        out->jerk_up = twk_absf(j2);
    } else {
        out->jerk_3d = 0.0f;
        out->jerk_up = 0.0f;
    }
    return 1;
}

uint32_t offroad_prof_eval_fight_mask(int sky_lvl_conflict, float flow_dv, float imp_dv, float imp_dw,
                                      unsigned ride_risk, float dirt_dw, uint32_t aniso_skip, float slip_lat_g,
                                      int veh_grounded, float spd_kmh, float dv_up_max)
{
    uint32_t fm = 0u;
    if (sky_lvl_conflict) fm |= 0x01u;
    if (flow_dv > 0.05f && (imp_dv > 0.05f || imp_dw > 0.05f)) fm |= 0x02u;
    if (ride_risk) fm |= 0x04u;
    if (dirt_dw > 0.02f && (aniso_skip > 0u || slip_lat_g > 0.15f)) fm |= 0x08u;
    if ((imp_dw > 0.05f || imp_dv > 0.05f) && veh_grounded && spd_kmh < 25.0f && twk_absf(dv_up_max) < 0.80f) {
        fm |= 0x10u;
    }
    return fm;
}

static char *op_ps_bnd(char *p, const char *end, const char *s)
{
    while (s && *s && p < end)
        *p++ = *s++;
    return p;
}

static char *op_pu64_bnd(char *p, const char *end, uint64_t v)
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

static char *op_pf2_bnd(char *p, const char *end, float f)
{
    char t[24], *tp;
    if (!isfinite(f)) f = 0.0f;
    f = twk_clampf(f, -999999.0f, 999999.0f);
    tp = pf2(t, f);
    *tp = 0;
    return op_ps_bnd(p, end, t);
}

static char *op_px8_bnd(char *p, const char *end, uint32_t v)
{
    char t[12], *tp = px(t, v, 8);
    *tp = 0;
    return op_ps_bnd(p, end, t);
}

#define OP_COMMA()                                                                                                     \
    do {                                                                                                               \
        if (p < end) *p++ = ',';                                                                                       \
    } while (0)
#define OP_U(val)                                                                                                      \
    do {                                                                                                               \
        OP_COMMA();                                                                                                    \
        p = op_pu64_bnd(p, end, (uint64_t)(val));                                                                      \
    } while (0)
#define OP_F(val)                                                                                                      \
    do {                                                                                                               \
        OP_COMMA();                                                                                                    \
        p = op_pf2_bnd(p, end, (val));                                                                                 \
    } while (0)

unsigned int offroad_prof_format_row(char *out, unsigned int cap, const OffroadWinRow *r)
{
    char *p, *end;
    if (!out || cap < 64u || !r) return 0u;
    p = out;
    end = out + cap - 1u;

    p = op_pu64_bnd(p, end, (uint64_t)r->t_ms);
    OP_F(r->dt_ms);
    OP_COMMA();
    p = op_px8_bnd(p, end, r->truck_lo);
    OP_U(r->mods_mask);
    OP_F(r->spd_kmh);
    OP_U(r->mark_shock);
    OP_F(r->a_fwd_pk);
    OP_F(r->a_lat_pk);
    OP_F(r->a_up_pk);
    OP_F(r->a_3d_pk);
    OP_F(r->jerk_3d_pk);
    OP_F(r->jerk_up_pk);
    OP_F(r->ang_acc_pk);
    OP_F(r->dv_fwd_min);
    OP_F(r->dv_up_max);
    OP_F(r->w_mag_pk);
    OP_U(r->w_toi_terr);
    OP_U(r->w_toi_stat);
    OP_U(r->w_toi_dyn);
    OP_U(r->w_man_add);
    OP_F(r->w_toi_vn_pk);
    OP_U(r->stub_hit);
    OP_U(r->stub_miss_sw);
    OP_F(r->w_pen_max);
    OP_U(r->b_con);
    OP_U(r->b_toi);
    OP_U(r->b_dig);
    OP_F(r->b_dig_max);
    OP_F(r->mud_avg);
    OP_U(r->mud_edge);
    OP_U(r->aniso_skip);
    OP_F(r->u_f_max);
    OP_F(r->u_r_max);
    OP_U(r->bump_cnt);
    OP_F(r->k_max);
    OP_F(r->d_min);
    OP_F(r->d_max);
    OP_F(r->d_jump_max);
    OP_F(r->imp_dv);
    OP_F(r->imp_dw);
    OP_F(r->flow_dv);
    OP_U(r->flow_wall);
    OP_F(r->sky_dw);
    OP_F(r->lvl_dw);
    OP_F(r->dirt_dw);
    OP_U(r->fight_mask);
    OP_F(r->win_a_3d);
    OP_F(r->win_jerk);
    OP_U(r->toi_filtered);
    OP_U(r->hf_smoothed);
    const OffroadDragRow *d = &r->drag;
    OP_U(d->segment);
    OP_U(d->sim_ms);
    OP_U(d->steps);
    OP_COMMA();
    p = op_ps_bnd(p, end, d->model[0] ? d->model : "unknown");
    OP_U(d->wheel_count);
    OP_F(d->mass_kg);
    OP_U(d->awd);
    OP_U(d->difflock);
    OP_COMMA();
    if (d->gear < 0 && p < end) *p++ = '-';
    p = op_pu64_bnd(p, end, (uint64_t)(d->gear < 0 ? -(int64_t)d->gear : d->gear));
    OP_F(d->throttle_min);
    OP_F(d->brake_max);
    OP_U(d->handbrake);
    OP_F(d->vfwd);
    OP_F(d->drop_from);
    OP_F(d->drop_ms);
    OP_F(d->water_avg);
    OP_U(d->wet);
    OP_U(d->sunk);
    for (int i = 0; i < 2; i++) {
        const OffroadMedium *m = &d->medium[i];
        OP_U(m->body_n);
        OP_U(m->wheel_n);
        OP_U(m->thrust_n);
        OP_F(m->depth_pk);
        OP_F(m->body_j);
        OP_F(m->wheel_j);
        OP_F(m->thrust_j);
    }
    OP_COMMA();
    p = op_ps_bnd(p, end, d->wheels);
    const OffroadStabilityRow *s = &r->stability;
    OP_U(s->flags);
    OP_U(s->roll_ok);
    if (s->roll_ok) {
        OP_F(s->roll_deg);
        OP_F(s->roll_pk);
        OP_F(s->roll_rate);
        OP_F(s->yaw_rate);
    } else {
        p = op_ps_bnd(p, end, ",,,,");
    }
    OP_F(s->steer_in);
    OP_F(s->steer_rad);
    OP_F(s->base_tq);
    OP_F(s->tq_scale);
    OP_U(s->automatic);
    OP_U(s->action_ok);
    if (s->action_ok) {
        OP_U(s->pending);
        OP_F(s->timer_ms);
        OP_U(s->changes);
    } else {
        p = op_ps_bnd(p, end, ",,,");
    }
    OP_U(s->pair_ok);
    if (s->pair_ok)
        OP_F(s->split_pk);
    else
        OP_COMMA();
    for (int i = 0; i < 2; i++) {
        const OffroadFront *front = &s->front[i];
        if (!s->pair_ok) {
            for (int j = 0; j < 16; j++)
                OP_COMMA();
            continue;
        }
        OP_U(front->index);
        OP_U(front->grounded);
        OP_F(front->u);
        OP_F(s->compression_pk[i]);
        OP_F(front->v);
        OP_F(front->load);
        OP_F(front->mud);
        OP_F(front->water);
        OP_F(front->k_ratio);
        OP_F(front->d_ratio);
        OP_U(front->axis_ok);
        if (front->axis_ok) {
            OP_F(front->steer_deg);
            OP_F(front->camber_deg);
        } else {
            p = op_ps_bnd(p, end, ",,");
        }
        if (isfinite(front->hub_z))
            OP_F(front->hub_z * 1000.0f);
        else
            OP_COMMA();
        OP_F(front->omega);
        OP_F(front->torque);
    }
    if (s->roll_ok)
        OP_F(s->pitch_rate);
    else
        OP_COMMA();
    OP_F(s->pitch_down_pk);
    for (int medium = 1; medium >= 0; --medium) {
        const OffroadMedium *fluid = &d->medium[medium];
        OP_F(fluid->down_pk);
        for (unsigned i = 0; i < 2; ++i) {
            OP_F(fluid->y_j[i]);
            OP_F(fluid->buoy_j[i]);
            OP_F(fluid->drag_y_j[i]);
        }
        OP_F(fluid->y_j[2]);
        OP_U(fluid->split_n[0]);
        OP_U(fluid->split_n[1]);
    }
    OP_F(d->medium[1].relief_j);
    OP_F(d->medium[1].lift_j);
    OP_F(d->medium[1].hold_j);
    OP_U(d->mud.pure_n);
    OP_U(d->mud.cap_n);
    OP_F(d->mud.pure_j);
    OP_F(d->mud.lateral_abs_j);
    OP_F(d->mud.lin_pk);
    OP_F(d->mud.mult_pk);
    OP_F(d->mud.slip_pk);
    OP_F(d->mud.paddle_min);
    OP_F(d->mud.depth_r_pk);
    OP_U(d->mud.points_pk);
    OP_U(d->mud.faces_pk);
    OP_U(d->mud.cells_pk);
    OP_F(d->mud.area_pk);
    OP_F(d->mud.cover_pk);
    OP_U(d->mud.blocked_n);
    OP_U(d->mud.invalid_n);
    OP_F(d->mud.wheel_relief_j);
    OP_F(d->mud.body_relief_j);
    OP_U(d->mud.wheel_fix_n);
    OP_U(d->mud.body_fix_n);
    const RideWindow *ride = &r->ride;
    OP_U(ride->pairs);
    OP_U(ride->terrain);
    OP_U(ride->changed);
    OP_U(ride->risk);
    OP_U(ride->deep);
    if (ride->pairs) {
        OP_U(ride->index);
        OP_U(ride->tick);
        OP_F(ride->jump);
        OP_F(ride->prev_d);
        OP_F(ride->d);
        OP_F(ride->u);
        OP_F(ride->v);
        OP_U(ride->on_terrain);
        if (ride->on_terrain)
            OP_F(ride->degrees);
        else
            OP_COMMA();
    } else {
        for (int i = 0; i < 9; ++i)
            OP_COMMA();
    }
    OP_U(r->rally.wheels);
    OP_U(r->rally.damped);
    OP_U(r->rally.stops);
    OP_U(r->rally.bars);
    OP_U(r->rally.skipped);
    OP_F(r->rally.damper_j);
    OP_F(r->rally.stop_j);
    OP_F(r->rally.bar_j);
    OP_F(r->rally.speed_pk);
    OP_U(r->rally.level_shared);
    OP_U(r->rally.water_shared);
    OP_U(r->grip.dirt);
    OP_U(r->grip.road);
    OP_U(r->grip.soft);
    OP_U(r->grip.applied);
    OP_F(r->grip.angle * 57.29578f);
    OP_F(r->grip.spin);
    OP_F(r->grip.drift);
    OP_F(r->grip.reduction);
    OP_U(r->rut.pairs);
    OP_U(r->rut.drops);
    OP_F(r->rut.drop_mm);
    OP_U(r->rut.lips);
    OP_U(r->rut.yields);
    OP_U(r->rut.follows);
    OP_F(r->rut.relief_pct);
    OP_U(r->rally.rebounds);
    OP_F(r->rally.rebound_j);
    *p = 0;
    return p == end ? 0u : (unsigned int)(p - out);
}

#undef OP_COMMA
#undef OP_U
#undef OP_F

static void prof_drain_contacts(OffroadWinRow *w)
{
    w->toi_filtered = __atomic_exchange_n(&g_at_filtered, 0u, __ATOMIC_RELAXED);
    w->hf_smoothed = __atomic_exchange_n(&g_at_smoothed, 0u, __ATOMIC_RELAXED);
    w->w_toi_terr = __atomic_exchange_n(&g_at_w_toi_terr, 0u, __ATOMIC_RELAXED);
    w->w_toi_stat = __atomic_exchange_n(&g_at_w_toi_stat, 0u, __ATOMIC_RELAXED);
    w->w_toi_dyn = __atomic_exchange_n(&g_at_w_toi_dyn, 0u, __ATOMIC_RELAXED);
    w->w_man_add = __atomic_exchange_n(&g_at_w_man_add, 0u, __ATOMIC_RELAXED);
    w->w_toi_vn_pk = atomic_exch_f32(&g_at_w_toi_vn_bits);
    w->stub_hit = __atomic_exchange_n(&g_at_stub_hit, 0u, __ATOMIC_RELAXED);
    w->stub_miss_sw = __atomic_exchange_n(&g_at_stub_miss_sw, 0u, __ATOMIC_RELAXED);
    w->w_pen_max = atomic_exch_f32(&g_at_w_pen_bits);
    w->b_con = __atomic_exchange_n(&g_at_b_con, 0u, __ATOMIC_RELAXED);
    w->b_toi = __atomic_exchange_n(&g_at_b_toi, 0u, __ATOMIC_RELAXED);
    w->b_dig = __atomic_exchange_n(&g_at_b_dig, 0u, __ATOMIC_RELAXED);
    w->b_dig_max = atomic_exch_f32(&g_at_b_dig_bits);
    w->aniso_skip = __atomic_exchange_n(&g_at_aniso_skip, 0u, __ATOMIC_RELAXED);
    tire_drain_contacts(&w->grip);
    rut_drain(&w->rut);
}

/* Integrate linearly interpolated velocities over adjacent 50 ms intervals.
 * Difference their vector means before taking norms. Raw single-step peaks remain in the CSV. */
void offroad_window_push(OffroadWindow *window, const float v[3], float dt, float *acc, float *jerk)
{
    const float span = 0.050f;
    float mean[3][3] = { { 0 } };
    float remain = span;
    int bin = 0;
    *acc = *jerk = 0.0f;
    if (!(dt > 0.0001f && dt < 0.08f) || !isfinite(v[0]) || !isfinite(v[1]) || !isfinite(v[2])) {
        window->count = 0;
        return;
    }
    window->head = (window->head + 1u) % 64u;
    if (window->count < 64u) window->count++;
    window->sample[window->head].dt = dt;
    memcpy(window->sample[window->head].v, v, 3 * sizeof(float));
    for (unsigned int i = 0; i + 1 < window->count && bin < 3; i++) {
        unsigned int cur = (window->head - i) % 64u, prev = (cur - 1u) % 64u;
        float step = window->sample[cur].dt;
        float used = 0.0f;
        while (used < step && bin < 3) {
            float take = (step - used < remain) ? step - used : remain;
            float t = (used + 0.5f * take) / step;
            for (int k = 0; k < 3; k++) {
                float end = window->sample[cur].v[k], start = window->sample[prev].v[k];
                mean[bin][k] += (end + t * (start - end)) * (take / span);
            }
            used += take;
            remain -= take;
            if (remain < 1e-7f) {
                remain = span;
                bin++;
            }
        }
    }
    if (bin >= 2) {
        float a2 = 0.0f, j2 = 0.0f;
        for (int k = 0; k < 3; k++) {
            float a = (mean[0][k] - mean[1][k]) / span;
            float old_a = (mean[1][k] - mean[2][k]) / span;
            a2 += a * a;
            j2 += (a - old_a) * (a - old_a);
        }
        *acc = sqrtf(a2);
        if (bin == 3) *jerk = sqrtf(j2) / span;
    }
}

void offroad_prof_step(const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, int is_240hz)
{
    ULONGLONG now_ms;
    float d_eff;
    int continuous;
    uint32_t mode;
    float a, j;
    OffroadWinRow *w;

    if (!g_offroad_prof || !snap || !snap->is_player || snap->is_remote || snap->is_trailer || !snap->has_body) {
        return;
    }

    now_ms = snap->now_ms ? snap->now_ms : GetTickCount64();
    mode = (is_240hz ? 1u : 0u) | (twk_offroad_baseline_active() ? 4u : 2u);
    int force_on = (g_susp_force && g_on[G_SUSP_DYN]) | (g_susp_travel_brake << 1) | (g_impact_body_rise << 2) |
                   (g_tflow_recovery << 3) | (g_tflow_forward << 4) | (g_susp_bump_stops << 5) |
                   (g_susp_fast_compression << 6) | (g_tflow_fast_carry << 7);
    continuous =
        mode == g_prof.mode && force_on == g_prof.force_on &&
        (g_prof.has_prev_step && g_prof.prev_truck == snap->truck && g_prof.prev_chassis == snap->chassis &&
         g_prof.prev_body == snap->main_body && now_ms >= g_prof.prev_step_ms &&
         (now_ms - g_prof.prev_step_ms) <= 250ULL && isfinite(snap->dt) && snap->dt > 1e-4f && snap->dt < 0.08f);

    if (!continuous) {
        rut_probe_flush(NULL);
        g_prof.has_prev_step = 0;
        g_prof.has_prev_accel = 0;
        g_prof.has_prev_d = 0;
        g_prof.prev_mud_cnt = 0;
        g_prof.macro.count = 0;
        g_prof.mode = mode;
        g_prof.force_on = force_on;
        /* Do not attribute pending contacts from the previous truck/mode to this sample. */
        prof_drain_contacts(&g_prof.w);
        prof_reset_window(now_ms);
    } else if (!g_prof.win_active) {
        prof_reset_window(now_ms);
    }

    w = &g_prof.w;
    g_prof.win_dt_sum += snap->dt * 1000.0f;
    g_prof.win_steps++;
    RideLinks links = ride_step(tr, continuous, g_prof.win_steps, &w->ride);
    offroad_window_push(&g_prof.macro, snap->linvel, snap->dt, &a, &j);
    w->win_a_3d = posmax_f32(w->win_a_3d, a);
    w->win_jerk = posmax_f32(w->win_jerk, j);

    if (continuous) {
        OffroadStepKin kin;
        if (offroad_prof_compute_step_kinematics(snap->linvel, snap->angvel, snap->fwd, snap->up, g_prof.prev_lv,
                                                 g_prof.prev_av, g_prof.prev_a_local, g_prof.has_prev_accel, snap->dt,
                                                 &kin)) {
            w->a_fwd_pk = signed_absmax_f32(w->a_fwd_pk, kin.a_local[0]);
            w->a_lat_pk = signed_absmax_f32(w->a_lat_pk, kin.a_local[1]);
            w->a_up_pk = signed_absmax_f32(w->a_up_pk, kin.a_local[2]);
            w->a_3d_pk = posmax_f32(w->a_3d_pk, kin.a_3d);
            w->jerk_3d_pk = posmax_f32(w->jerk_3d_pk, kin.jerk_3d);
            w->jerk_up_pk = posmax_f32(w->jerk_up_pk, kin.jerk_up);
            w->ang_acc_pk = posmax_f32(w->ang_acc_pk, kin.ang_acc);
            if (kin.dv_fwd < w->dv_fwd_min) w->dv_fwd_min = kin.dv_fwd;
            w->dv_up_max = posmax_f32(w->dv_up_max, kin.dv_up);
            w->w_mag_pk = posmax_f32(w->w_mag_pk, kin.w_mag);

            g_prof.prev_a_local[0] = kin.a_local[0];
            g_prof.prev_a_local[1] = kin.a_local[1];
            g_prof.prev_a_local[2] = kin.a_local[2];
            g_prof.has_prev_accel = 1;
        }
    }

    g_prof.prev_chassis = snap->chassis;
    g_prof.prev_body = snap->main_body;
    g_prof.prev_truck = snap->truck;
    g_prof.prev_step_ms = now_ms;
    g_prof.prev_lv[0] = snap->linvel[0];
    g_prof.prev_lv[1] = snap->linvel[1];
    g_prof.prev_lv[2] = snap->linvel[2];
    g_prof.prev_av[0] = snap->angvel[0];
    g_prof.prev_av[1] = snap->angvel[1];
    g_prof.prev_av[2] = snap->angvel[2];
    g_prof.has_prev_step = 1;

    w->spd_kmh = snap->spd_3d * 3.6f;

    if (tr) {
        if (tr->wheel_mud_cnt > 0) {
            int wc = tr->wheel_mud_cnt;
            int wi;
            if (wc > (int)OFFROAD_MAX_WHEELS) wc = (int)OFFROAD_MAX_WHEELS;
            if (continuous && g_prof.prev_mud_cnt == wc) {
                for (wi = 0; wi < wc; wi++) {
                    float pm = g_prof.prev_mud[wi];
                    float cm = tr->wheel_mud[wi];
                    if ((pm < 0.025f && cm >= 0.025f) || (pm >= 0.025f && cm < 0.025f)) {
                        w->mud_edge++;
                    }
                }
            }
            for (wi = 0; wi < wc; wi++)
                g_prof.prev_mud[wi] = tr->wheel_mud[wi];
            g_prof.prev_mud_cnt = wc;
        }

        g_prof.win_mud_sum += tr->avg_mud;
        g_prof.win_mud_steps++;

        w->u_f_max = posmax_f32(w->u_f_max, tr->u_front_max);
        w->u_r_max = posmax_f32(w->u_r_max, tr->u_rear_max);
        w->rally.wheels += tr->rally.wheels;
        w->rally.damped += tr->rally.damped;
        w->rally.stops += tr->rally.stops;
        w->rally.bars += tr->rally.bars;
        w->rally.skipped += tr->rally.skipped;
        w->rally.damper_j += tr->rally.damper_j;
        w->rally.stop_j += tr->rally.stop_j;
        w->rally.rebounds += tr->rally.rebounds;
        w->rally.rebound_j += tr->rally.rebound_j;
        w->rally.bar_j += tr->rally.bar_j;
        w->rally.speed_pk = fmaxf(w->rally.speed_pk, tr->rally.speed_pk);
        w->rally.level_shared += tr->rally.level_shared;
        w->rally.water_shared += tr->rally.water_shared;
        w->grip.dirt += tr->grip.dirt;
        w->grip.road += tr->grip.road;
        w->grip.angle = fmaxf(w->grip.angle, tr->grip.angle);
        w->grip.spin = fmaxf(w->grip.spin, tr->grip.spin);
        w->grip.drift = fmaxf(w->grip.drift, tr->grip.drift);
        w->bump_cnt += (uint32_t)(tr->bump_cnt > 0 ? tr->bump_cnt : 0);
        w->k_max = posmax_f32(w->k_max, tr->k_max);
        if (tr->d_min < w->d_min) w->d_min = tr->d_min;
        w->d_max = posmax_f32(w->d_max, tr->d_max);

        d_eff = (tr->d_max - 1.0f >= 1.0f - tr->d_min) ? tr->d_max : tr->d_min;
        if (continuous && g_prof.has_prev_d && isfinite(d_eff)) {
            float dj = twk_absf(d_eff - g_prof.prev_d_eff);
            w->d_jump_max = posmax_f32(w->d_jump_max, dj);
        }
        if (isfinite(d_eff)) {
            g_prof.prev_d_eff = d_eff;
            g_prof.has_prev_d = 1;
        }

        w->imp_dv = posmax_f32(w->imp_dv, tr->imp_dv);
        w->imp_dw = posmax_f32(w->imp_dw, tr->imp_dw);
        w->flow_dv = posmax_f32(w->flow_dv, tr->flow_dv);
        if (tr->flow_wall) w->flow_wall++;
        w->sky_dw = posmax_f32(w->sky_dw, tr->sky_dw);
        w->lvl_dw = posmax_f32(w->lvl_dw, tr->lvl_dw);
        w->dirt_dw = posmax_f32(w->dirt_dw, tr->dirt_dw);
        if (tr->sky_lvl_conflict) g_prof.win_sky_lvl_conflict = 1;
        if (tr->veh_grounded) g_prof.win_grounded = 1;
        g_prof.win_slip_lat_max = posmax_f32(g_prof.win_slip_lat_max, tr->slip_lat_g);
    }

    {
        LONG um = __atomic_load_n(&g_offroad_user_marks, __ATOMIC_RELAXED);
        ULONGLONG iv =
            (ULONGLONG)((g_offroad_prof_interval >= 16 && g_offroad_prof_interval <= 200) ? g_offroad_prof_interval
                                                                                          : 50);
        int dropped = offroad_drag_step(snap, continuous, &w->drag);
        offroad_stability_step(snap, tr, continuous, &w->stability);
        if (tr) offroad_forces_log(snap, tr, &w->drag, mode, links);
        if (w->stability.flags || dropped || um > 0 ||
            (now_ms >= g_prof.win_start_ms && (now_ms - g_prof.win_start_ms) >= iv)) {
            char line[SR_OFFROAD_LINE_CAP];
            unsigned int n;
            LONG got_um = InterlockedExchange(&g_offroad_user_marks, 0);

            w->t_ms = now_ms;
            w->dt_ms = (g_prof.win_steps > 0u) ? (g_prof.win_dt_sum / (float)g_prof.win_steps) : (snap->dt * 1000.0f);
            w->truck_lo = (uint32_t)snap->truck;
            w->mods_mask = mode;

            prof_drain_contacts(w);
            rut_probe_flush(w);
            w->mud_avg = (g_prof.win_mud_steps > 0u) ? (g_prof.win_mud_sum / (float)g_prof.win_mud_steps) : 0.0f;
            if (w->d_min > 50.0f) w->d_min = 1.0f;
            if (w->d_max <= 0.0f) w->d_max = 1.0f;
            if (w->k_max <= 0.0f) w->k_max = 1.0f;

            w->fight_mask = offroad_prof_eval_fight_mask(
                g_prof.win_sky_lvl_conflict, w->flow_dv, w->imp_dv, w->imp_dw, w->ride.risk, w->dirt_dw, w->aniso_skip,
                g_prof.win_slip_lat_max, g_prof.win_grounded, w->spd_kmh, w->dv_up_max);

            offroad_drag_finish(snap, &w->drag);
            w->mark_shock = dropped ? 0x40u : 0u;
            if (got_um > 0) w->mark_shock |= 0x01u;
            if (w->win_a_3d >= 30.0f) w->mark_shock |= 0x02u;
            if (w->win_jerk >= 220.0f) w->mark_shock |= 0x04u;
            if (w->dv_fwd_min <= -1.0f) w->mark_shock |= 0x08u;
            if (w->fight_mask != 0u) w->mark_shock |= 0x10u;
            if (w->ride.jump >= 1.2f) w->mark_shock |= 0x20u;

            n = offroad_prof_format_row(line, (unsigned int)sizeof(line), w);
            if (n > 0u) twk_offroad_log_line(line, n);
            prof_reset_window(now_ms);
        }
    }
}
