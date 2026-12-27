#include "../tweaks_internal.h"

typedef struct {
    uintptr_t body;
    ULONGLONG hit_ms;
    float ny;
} DirtSlopeHint;
#define DIRT_SLOPE_HINT_CAP 16u
static DirtSlopeHint g_dirt_slope_hints[DIRT_SLOPE_HINT_CAP];
static volatile LONG g_dirt_slope_hint_lock = 0;
static volatile ULONGLONG g_dirt_slope_hint_last_ms = 0;

void dirt_slope_record_hint(uintptr_t body, float ny)
{
    ULONGLONG now_ms;
    DirtSlopeHint *slot = NULL;
    int hit = 0;
    if (!ptr_ok(body) || !isfinite(ny)) return;
    now_ms = phys_now_ms();
    spin_lock_acquire(&g_dirt_slope_hint_lock);
    LRU_FIND_OR_ALLOC(g_dirt_slope_hints, DIRT_SLOPE_HINT_CAP, body, hit_ms, body, slot, hit);
    (void)hit;
    slot->body = body;
    slot->hit_ms = now_ms;
    slot->ny = ny;
    __atomic_store_n(&g_dirt_slope_hint_last_ms, now_ms, __ATOMIC_RELEASE);
    spin_lock_release(&g_dirt_slope_hint_lock);
}

static int dirt_slope_find_hint(const uintptr_t *bodies, size_t n_bodies, ULONGLONG now_ms, float *out_ny)
{
    ULONGLONG last_ms, best_ms = 0ULL;
    int found = 0;
    float best_ny = 1.0f;
    unsigned int i;
    size_t j;
    if (!bodies || n_bodies == 0) return 0;
    last_ms = __atomic_load_n(&g_dirt_slope_hint_last_ms, __ATOMIC_ACQUIRE);
    if (last_ms == 0 || now_ms < last_ms || (now_ms - last_ms) > 180ULL) return 0;
    spin_lock_acquire(&g_dirt_slope_hint_lock);
    for (i = 0u; i < DIRT_SLOPE_HINT_CAP; i++) {
        uintptr_t b = g_dirt_slope_hints[i].body;
        ULONGLONG t = g_dirt_slope_hints[i].hit_ms;
        if (!b || now_ms < t || (now_ms - t) > 180ULL) continue;
        for (j = 0; j < n_bodies; j++) {
            if (bodies[j] == b) {
                float ny = g_dirt_slope_hints[i].ny;
                if (!found || ((now_ms - t) <= 60ULL && (now_ms - best_ms) <= 60ULL ? (ny < best_ny) : (t > best_ms))) {
                    best_ms = t;
                    best_ny = ny;
                    found = 1;
                }
                break;
            }
        }
    }
    spin_lock_release(&g_dirt_slope_hint_lock);
    if (found && out_ny) *out_ny = best_ny;
    return found;
}

void dirt_slope_heading_step(TruckContext *ctx, const TruckFrameSnapshot *snap, SuspTraceInfo *tr)
{
    uintptr_t truck, chassis, main_body;
    const float *c0, *c1, *pos, *com, *lv, *av;
    int32_t gear;
    int handbrake_on, has_prev = 0, continuous = 0, has_hint = 0, cancel, wall_blocked = 0;
    float raw_steer, fx, fz, fh2, inv_fh, cur_vfwd, hint_ny = 1.0f;
    float dt, throttle, brake;
    uintptr_t ch_bodies[16];
    float ch_masses[16];
    size_t n_ch = 0, bi;
    uintptr_t mb_beg, mb_end;
    ULONGLONG now_ms, last_ray_ms = 0ULL;
    TwkDirtSlopeState prev_st;
    TwkDirtSlopeState *st;
    float ema_hx, ema_hz, ema_vfwd, lock_hx, lock_hz, lock_vfwd, hold_s, carry_budget;
    float log_err_deg = 0.0f, log_wy = 0.0f, log_lat = 0.0f, log_rev = 0.0f, log_fwd = 0.0f, log_v = 0.0f;
    int do_log = 0;
    float slope_rate = 0;
    const float lift = g_dirt_slope_lift ? g_dirt_slope_lift_scale : 0;
    const float carry = g_dirt_slope_carry ? g_dirt_slope_carry_scale : 0;

    if (!ctx || !snap || !g_chassis_skid_on || !ptr_ok(snap->action) || !ptr_ok(snap->truck) || !isfinite(snap->dt) ||
        snap->dt < 0.0005f || snap->dt > 0.05f)
        return;
    if ((snap->flags & 0x201u) != 0x201u || snap->is_remote != 0u) return;

    truck = snap->truck;
    dt = snap->dt;
    throttle = snap->throttle;
    brake = snap->brake;
    gear = snap->gear;
    handbrake_on = (snap->handbrake != 0u);
    chassis = snap->chassis;
    main_body = snap->main_body;
    if (!ptr_ok(chassis) || !ptr_ok(main_body) || !snap->has_body) return;

    c0 = (const float *)(main_body + OFF_BODY_XFORM_C0);
    c1 = (const float *)(main_body + OFF_BODY_XFORM_C1);
    pos = (const float *)(main_body + OFF_BODY_POS);
    com = (const float *)(main_body + OFF_BODY_COM);
    lv = (const float *)(main_body + OFF_BODY_LINVEL);
    av = (const float *)(main_body + OFF_BODY_ANGVEL);
    if (!isfinite(c0[0]) || !isfinite(c0[1]) || !isfinite(c0[2]) || !isfinite(c1[0]) || !isfinite(c1[1]) ||
        !isfinite(c1[2]) || !isfinite(pos[0]) || !isfinite(pos[1]) || !isfinite(pos[2]) || !isfinite(com[0]) ||
        !isfinite(com[1]) || !isfinite(com[2]) || !isfinite(lv[0]) || !isfinite(lv[1]) || !isfinite(lv[2]) ||
        !isfinite(av[0]) || !isfinite(av[1]) || !isfinite(av[2]))
        return;

    fh2 = c0[0] * c0[0] + c0[2] * c0[2];
    if (!isfinite(fh2) || fh2 < 0.04f) return;
    inv_fh = 1.0f / sqrtf(fh2);
    fx = c0[0] * inv_fh;
    fz = c0[2] * inv_fh;

    raw_steer = *(const float *)((const unsigned char *)snap->action + OFF_ACT_STEER_IN);
    if (!isfinite(raw_steer)) raw_steer = 0.0f;
    raw_steer = clampf_s(raw_steer, -1.0f, 1.0f);

    impact_collect_body(main_body, ch_bodies, ch_masses, &n_ch);
    mb_beg = *(const uintptr_t *)(chassis + OFF_CHASSIS_MB_BEG);
    mb_end = *(const uintptr_t *)(chassis + OFF_CHASSIS_MB_END);
    if (ptr_ok(mb_beg) && ptr_ok(mb_end) && mb_end > mb_beg && ((mb_end - mb_beg) & 7u) == 0u) {
        size_t n_mb = (size_t)((mb_end - mb_beg) >> 3);
        if (n_mb > 16) n_mb = 16;
        for (bi = 0; bi < n_mb; bi++) {
            impact_collect_body(*(const uintptr_t *)(mb_beg + bi * 8u), ch_bodies, ch_masses, &n_ch);
        }
    }
    if (n_ch == 0) return;

    now_ms = GetTickCount64();
    st = &ctx->dirt_slope;
    if (st->valid) {
        prev_st = *st;
        has_prev = 1;
    } else {
        memset(&prev_st, 0, sizeof(prev_st));
    }

    if (has_prev && prev_st.last_ms != 0 && now_ms >= prev_st.last_ms && (now_ms - prev_st.last_ms) <= 250ULL) {
        float dx = com[0] - prev_st.pos[0], dy = com[1] - prev_st.pos[1], dz = com[2] - prev_st.pos[2];
        if ((dx * dx + dy * dy + dz * dz) < 9.0f) continuous = 1;
    }

    if (continuous) {
        ema_hx = prev_st.ema_hx;
        ema_hz = prev_st.ema_hz;
        ema_vfwd = prev_st.ema_vfwd;
        lock_hx = prev_st.lock_hx;
        lock_hz = prev_st.lock_hz;
        lock_vfwd = prev_st.lock_vfwd;
        hold_s = prev_st.hold_s;
        carry_budget = prev_st.carry_budget;
        last_ray_ms = prev_st.last_ray_ms;
        wall_blocked = prev_st.wall_blocked;
    } else {
        ema_hx = fx;
        ema_hz = fz;
        ema_vfwd = 0.0f;
        lock_hx = fx;
        lock_hz = fz;
        lock_vfwd = 0.0f;
        hold_s = 0.0f;
        carry_budget = 0.0f;
    }

    cur_vfwd = lv[0] * fx + lv[2] * fz;
    has_hint = dirt_slope_find_hint(ch_bodies, n_ch, now_ms, &hint_ny);
    if (g_tflow_on && g_tflow_carry > 0.001f && tr) {
        wall_blocked = tr->flow_wall;
    } else if (g_get_phys_mgr_fn && g_world_cast_ray_fn && gear > 0 && brake <= 0.15f && !handbrake_on &&
               (cur_vfwd > 1.2f || ema_vfwd > 1.5f)) {
        if (now_ms >= last_ray_ms && (now_ms - last_ray_ms) >= 32ULL) {
            void **pm = g_get_phys_mgr_fn();
            void *world = NULL;
            if (ptr_ok((uintptr_t)pm) && ptr_ok((uintptr_t)*pm)) {
                world = *(void **)((unsigned char *)(*pm) + 0x20);
            }
            if (ptr_ok((uintptr_t)world)) {
                float ref_v = (cur_vfwd > ema_vfwd) ? cur_vfwd : ema_vfwd;
                float dist = clampf_s(2.6f + 0.10f * ref_v, 2.6f, 4.2f);
                wall_blocked = cast_forward_wall_blocked(world, truck, main_body, pos, c0, c1, dist);
                last_ray_ms = now_ms;
            }
        }
    } else if (cur_vfwd <= 1.2f && ema_vfwd <= 1.5f) {
        wall_blocked = 0;
    }
    cancel =
        (c1[1] < 0.45f || gear <= 0 || brake >= 0.05f || handbrake_on || wall_blocked || !(tr && tr->veh_grounded));

    if (cancel) {
        float a_h = clampf_s(dt / (0.060f + dt), 0.02f, 0.50f);
        float a_v = clampf_s(dt / (0.080f + dt), 0.02f, 0.50f);
        float hl2;
        hold_s = 0.0f;
        ema_hx += a_h * (fx - ema_hx);
        ema_hz += a_h * (fz - ema_hz);
        hl2 = ema_hx * ema_hx + ema_hz * ema_hz;
        if (isfinite(hl2) && hl2 > 1e-4f) {
            float inv_hl = 1.0f / sqrtf(hl2);
            ema_hx *= inv_hl;
            ema_hz *= inv_hl;
        } else {
            ema_hx = fx;
            ema_hz = fz;
        }
        ema_vfwd += a_v * (fmaxf(cur_vfwd, 0.0f) - ema_vfwd);
    } else {
        if (hold_s > 0.0f) {
            hold_s = (hold_s > dt) ? (hold_s - dt) : 0.0f;
        }
        if (has_hint) {
            if (hold_s <= 0.0f) {
                float hl2 = ema_hx * ema_hx + ema_hz * ema_hz;
                if (isfinite(hl2) && hl2 > 1e-4f) {
                    float inv_hl = 1.0f / sqrtf(hl2);
                    lock_hx = ema_hx * inv_hl;
                    lock_hz = ema_hz * inv_hl;
                } else {
                    lock_hx = fx;
                    lock_hz = fz;
                }
                lock_vfwd = (ema_vfwd > cur_vfwd) ? ema_vfwd : cur_vfwd;
                if (lock_vfwd < 0.0f) lock_vfwd = 0.0f;
                carry_budget = clampf_s(lock_vfwd * 0.75f, 0.0f, 7.5f);
            }
            hold_s = 0.45f;
        }
        if (hold_s <= 0.0f) {
            float a_h = clampf_s(dt / (0.060f + dt), 0.02f, 0.50f);
            float a_v = clampf_s(dt / (0.080f + dt), 0.02f, 0.50f);
            float hl2;
            ema_hx += a_h * (fx - ema_hx);
            ema_hz += a_h * (fz - ema_hz);
            hl2 = ema_hx * ema_hx + ema_hz * ema_hz;
            if (isfinite(hl2) && hl2 > 1e-4f) {
                float inv_hl = 1.0f / sqrtf(hl2);
                ema_hx *= inv_hl;
                ema_hz *= inv_hl;
            } else {
                ema_hx = fx;
                ema_hz = fz;
            }
            ema_vfwd += a_v * (fmaxf(cur_vfwd, 0.0f) - ema_vfwd);
            carry_budget = minf_s(carry_budget + 4.0f * dt, 7.5f);
        } else {
            float abs_steer = fabsf(raw_steer);
            float steer_rad = sr_rd_f32(snap->action, OFF_ACT_STEER_RAD);
            float w_steer = isfinite(steer_rad) ? (1.0f - level_smoothstep(abs_steer, 0.035f, 0.25f)) *
                                                      (1 - level_smoothstep(fabsf(steer_rad), 0.025f, 0.14f))
                                                : 0;
            w_steer *= 1 - tr->grip.drift;
            if (tr->carry_active) w_steer = 0;
            float new_vx = lv[0], new_vz = lv[2];
            float cur_av[3];
            float rx, rz, v_lat, v_along;
            uintptr_t all_bodies[32];
            float all_masses[32], all_vys[32];
            size_t n_all = 0, ib, n_wheels = 0;
            float m_collected = 0.0f, sum_mvy = 0.0f, m_cargo_extra = 0.0f, wheel_avg_m = 0.0f;

            cur_av[0] = av[0];
            cur_av[1] = av[1];
            cur_av[2] = av[2];

            if (abs_steer > 0.15f) {
                float a_st = clampf_s(dt / (0.15f + dt), 0.02f, 0.35f);
                float ll2;
                lock_hx += a_st * (fx - lock_hx);
                lock_hz += a_st * (fz - lock_hz);
                ll2 = lock_hx * lock_hx + lock_hz * lock_hz;
                if (isfinite(ll2) && ll2 > 1e-4f) {
                    float inv_ll = 1.0f / sqrtf(ll2);
                    lock_hx *= inv_ll;
                    lock_hz *= inv_ll;
                } else {
                    lock_hx = fx;
                    lock_hz = fz;
                }
            }

            {
                uintptr_t w_beg = snap->wheels_beg;
                uintptr_t w_end = snap->wheels_end;
                uintptr_t ad_beg = *(const uintptr_t *)((const unsigned char *)truck + OFF_TRUCK_ADDONS_BEG);
                uintptr_t ad_end = *(const uintptr_t *)((const unsigned char *)truck + OFF_TRUCK_ADDONS_END);
                if (ptr_ok(w_beg) && ptr_ok(w_end) && w_end > w_beg && ((w_end - w_beg) & 7u) == 0u) {
                    n_wheels = (size_t)((w_end - w_beg) >> 3);
                    if (n_wheels > 32) n_wheels = 32;
                    for (ib = 0; ib < n_wheels; ib++) {
                        uintptr_t ent = *(const uintptr_t *)(w_beg + ib * 8u);
                        uintptr_t w, cb, wb;
                        float avg_m;
                        if (!ptr_ok(ent)) continue;
                        w = *(const uintptr_t *)(ent + OFF_WMODEL_WHEEL);
                        if (!ptr_ok(w)) continue;
                        avg_m = *(const float *)(w + 0x1B4);
                        if (wheel_avg_m <= 0.0f && isfinite(avg_m) && avg_m > 10.0f && avg_m < 50000.0f)
                            wheel_avg_m = avg_m;
                        cb = *(const uintptr_t *)(w + OFF_WHEEL_CHASSIS_BODY);
                        wb = *(const uintptr_t *)(w + OFF_WHEEL_WHEEL_BODY);
                        scout_float_collect_body(cb, all_bodies, all_masses, all_vys, &n_all, &m_collected, &sum_mvy);
                        scout_float_collect_body(wb, all_bodies, all_masses, all_vys, &n_all, &m_collected, &sum_mvy);
                    }
                }
                scout_float_collect_body(main_body, all_bodies, all_masses, all_vys, &n_all, &m_collected, &sum_mvy);
                scout_float_collect_model_bodies(chassis, all_bodies, all_masses, all_vys, &n_all, &m_collected,
                                                 &sum_mvy);
                if (ptr_ok(ad_beg) && ptr_ok(ad_end) && ad_end > ad_beg && ((ad_end - ad_beg) & 7u) == 0u) {
                    size_t n_ad = (size_t)((ad_end - ad_beg) >> 3);
                    if (n_ad > 32) n_ad = 32;
                    for (ib = 0; ib < n_ad; ib++) {
                        uintptr_t amodel = *(const uintptr_t *)(ad_beg + ib * 8u);
                        scout_float_collect_model_bodies(amodel, all_bodies, all_masses, all_vys, &n_all, &m_collected,
                                                         &sum_mvy);
                    }
                }
                if (wheel_avg_m > 0.0f && n_wheels > 0) {
                    float m_engine_total = wheel_avg_m * (float)n_wheels;
                    if (isfinite(m_engine_total) && m_engine_total > m_collected && m_engine_total < 250000.0f) {
                        m_cargo_extra = m_engine_total - m_collected;
                        if (m_cargo_extra > 100000.0f) m_cargo_extra = 100000.0f;
                    }
                }
            }

            /* 1) Closed-loop Heading Hold (Anti-Yaw PD on chassis bodies). */
            {
                float sin_e = fz * lock_hx - fx * lock_hz;
                float cos_e = fx * lock_hx + fz * lock_hz;
                float yaw_err = clampf_s(atan2f(sin_e, cos_e), -0.65f, 0.65f);
                float w_yaw = cur_av[0] * c1[0] + cur_av[1] * c1[1] + cur_av[2] * c1[2];
                float w_yaw_tgt = clampf_s(yaw_err * 5.5f, -1.10f, 1.10f);
                float alpha_yaw = 1 - expf(-dt / 0.055f);
                alpha_yaw = g_dirt_slope_yaw ? minf_s(1, alpha_yaw * g_dirt_slope_yaw_scale) : 0;
                float dw_yaw = clampf_s((w_yaw_tgt - w_yaw) * alpha_yaw, -3.5f * dt, 3.5f * dt) * w_steer;
                log_err_deg = yaw_err * 57.2957795f;
                if (w_steer > 0.05f && fabsf(dw_yaw) > 0.002f) {
                    for (bi = 0; bi < n_ch; bi++) {
                        uintptr_t b = ch_bodies[bi];
                        void **m_vtbl = *(void ***)(b + OFF_BODY_MOTION);
                        const float *b_av = (const float *)(b + OFF_BODY_ANGVEL);
                        const float *b_c1 = (const float *)(b + OFF_BODY_XFORM_C1);
                        if (!ptr_ok((uintptr_t)m_vtbl)) continue;
                        if (!isfinite(b_av[0]) || !isfinite(b_av[1]) || !isfinite(b_av[2]) || !isfinite(b_c1[0]) ||
                            !isfinite(b_c1[1]) || !isfinite(b_c1[2]))
                            continue;
                        {
                            void (*set_av_fn)(void *, const float *) =
                                (void (*)(void *, const float *))m_vtbl[OFF_MOTION_VT_SET_AV / 8];
                            if (ptr_ok((uintptr_t)set_av_fn)) {
                                __attribute__((aligned(16))) float nav[4];
                                nav[0] = b_av[0] + dw_yaw * b_c1[0];
                                nav[1] = b_av[1] + dw_yaw * b_c1[1];
                                nav[2] = b_av[2] + dw_yaw * b_c1[2];
                                nav[3] = 0.0f;
                                set_av_fn((void *)(b + OFF_BODY_MOTION), nav);
                                if (b == main_body) {
                                    cur_av[0] = nav[0];
                                    cur_av[1] = nav[1];
                                    cur_av[2] = nav[2];
                                }
                            }
                        }
                    }
                    log_wy = dw_yaw;
                    if (fabsf(dw_yaw) > 0.02f) do_log = 1;
                }
            }

            /* 2) Lateral slide cancellation perpendicular to lock_h across all bodies. */
            rx = lock_hz;
            rz = -lock_hx;
            v_lat = new_vx * rx + new_vz * rz;
            if (g_dirt_slope_side && n_all > 0 && w_steer > 0.15f && fabsf(v_lat) > 0.05f) {
                float cut_lat = clampf_s(v_lat * minf_s(1, (1 - expf(-dt / 0.060f)) * g_dirt_slope_side_scale),
                                         -4.5f * dt, 4.5f * dt) *
                                w_steer;
                if (fabsf(cut_lat) > 0.005f) {
                    for (ib = 0; ib < n_all; ib++) {
                        uintptr_t b = all_bodies[ib];
                        uintptr_t motion = b + OFF_BODY_MOTION;
                        uintptr_t vtable = *(const uintptr_t *)motion;
                        uintptr_t fn_lin;
                        float m_eff = all_masses[ib] + ((b == main_body) ? m_cargo_extra : 0.0f);
                        __attribute__((aligned(16))) float imp[4];
                        if (!ptr_ok(vtable)) continue;
                        fn_lin = *(const uintptr_t *)(vtable + OFF_MOTION_VT_APPLY_LIN);
                        if (!ptr_ok(fn_lin)) continue;
                        imp[0] = -m_eff * cut_lat * rx;
                        imp[1] = 0.0f;
                        imp[2] = -m_eff * cut_lat * rz;
                        imp[3] = 0.0f;
                        ((hk_apply_imp_fn)fn_lin)((void *)motion, imp);
                    }
                    new_vx -= cut_lat * rx;
                    new_vz -= cut_lat * rz;
                    log_lat = cut_lat;
                    if (fabsf(cut_lat) > 0.05f) do_log = 1;
                }
            }

            /* 3) Zero reverse bounce along lock_h across all bodies. */
            v_along = new_vx * lock_hx + new_vz * lock_hz;
            if (g_dirt_slope_rollback && n_all > 0 && v_along < -0.02f) {
                float c_rev = -v_along * g_dirt_slope_rollback_ratio;
                if (c_rev > 0.005f) {
                    for (ib = 0; ib < n_all; ib++) {
                        uintptr_t b = all_bodies[ib];
                        uintptr_t motion = b + OFF_BODY_MOTION;
                        uintptr_t vtable = *(const uintptr_t *)motion;
                        uintptr_t fn_lin;
                        float m_eff = all_masses[ib] + ((b == main_body) ? m_cargo_extra : 0.0f);
                        __attribute__((aligned(16))) float imp[4];
                        if (!ptr_ok(vtable)) continue;
                        fn_lin = *(const uintptr_t *)(vtable + OFF_MOTION_VT_APPLY_LIN);
                        if (!ptr_ok(fn_lin)) continue;
                        imp[0] = m_eff * c_rev * lock_hx;
                        imp[1] = 0.0f;
                        imp[2] = m_eff * c_rev * lock_hz;
                        imp[3] = 0.0f;
                        ((hk_apply_imp_fn)fn_lin)((void *)motion, imp);
                    }
                    v_along += c_rev;
                    log_rev = c_rev;
                    if (c_rev > 0.03f) do_log = 1;
                }
            }

            /* 4) Forward climb carry + gentle nose-lift along lock_h (suppressed if wheel deeply buried). */
            if (n_all > 0 && (carry_budget > 0.02f || (carry <= 0 && lift > 0)) && tr && tr->veh_grounded &&
                throttle > 0.15f && lock_vfwd >= 1.0f) {
                float pit_pen = 0.0f, pit_ny = 1.0f;
                int has_pit = wheel_pit_find_hint(ch_bodies, n_ch, now_ms, &pit_pen, &pit_ny);
                if (has_pit && pit_pen >= 0.22f) {
                    if (lift > 0 && !tr->flow_pit_applied) {
                        float up_dv = (lv[1] < 0.80f && c1[1] >= 0.60f) ? minf_s(3.5f * dt * lift, 0.18f) : 0.0f;
                        if (up_dv > 0.002f) {
                            for (ib = 0; ib < n_all; ib++) {
                                uintptr_t b = all_bodies[ib];
                                uintptr_t motion = b + OFF_BODY_MOTION;
                                uintptr_t vtable = *(const uintptr_t *)motion;
                                uintptr_t fn_lin;
                                float m_eff = all_masses[ib] + ((b == main_body) ? m_cargo_extra : 0.0f);
                                __attribute__((aligned(16))) float imp[4];
                                if (!ptr_ok(vtable)) continue;
                                fn_lin = *(const uintptr_t *)(vtable + OFF_MOTION_VT_APPLY_LIN);
                                if (!ptr_ok(fn_lin)) continue;
                                imp[0] = 0.0f;
                                imp[1] = m_eff * up_dv;
                                imp[2] = 0.0f;
                                imp[3] = 0.0f;
                                ((hk_apply_imp_fn)fn_lin)((void *)motion, imp);
                            }
                            do_log = 1;
                        }
                    }
                } else {
                    float target_v = (throttle > 0.10f) ? clampf_s(fmaxf(lock_vfwd * 0.72f, 2.2f * throttle), 0.8f,
                                                                   fmaxf(lock_vfwd, 2.5f))
                                                        : (lock_vfwd * 0.60f);
                    if (carry > 0 && v_along < target_v && !tr->carry_active && tr->forces.forward &&
                        !tr->forces.mud.blocked && tr->grounded_wheels && v_along > 0) {
                        TwkCarryState ramp = { .rate = continuous ? prev_st.slope_rate : 0 };
                        float gap = target_v - v_along;
                        float room = minf_s(gap, carry_budget);
                        float dv_fwd = terrain_carry_release(&ramp, 0, gap, room, 1, dt);
                        /* Scale before drift attenuation. Never repay more than the loss or budget. */
                        if (carry != 1) dv_fwd = minf_s(room, minf_s(14.0f * dt, dv_fwd * carry));
                        dv_fwd *= (1 - tr->grip.drift);
                        slope_rate = ramp.rate;
                        if (dv_fwd > 0.00001f) {
                            float slope_ny = (has_pit && pit_ny < hint_ny) ? pit_ny : hint_ny;
                            float w_hi_fade = 1.0f - level_smoothstep(v_along, 5.5f, 8.5f);
                            float up_frac = (slope_ny < 0.78f && c0[1] < 0.30f && lv[1] < 1.20f)
                                                ? (clampf_s((0.82f - slope_ny) * 0.30f * lift, 0.0f, 0.18f) * w_hi_fade)
                                                : 0.0f;
                            for (ib = 0; ib < n_all; ib++) {
                                uintptr_t b = all_bodies[ib];
                                uintptr_t motion = b + OFF_BODY_MOTION;
                                uintptr_t vtable = *(const uintptr_t *)motion;
                                uintptr_t fn_lin;
                                float m_eff = all_masses[ib] + ((b == main_body) ? m_cargo_extra : 0.0f);
                                __attribute__((aligned(16))) float imp[4];
                                if (!ptr_ok(vtable)) continue;
                                fn_lin = *(const uintptr_t *)(vtable + OFF_MOTION_VT_APPLY_LIN);
                                if (!ptr_ok(fn_lin)) continue;
                                imp[0] = m_eff * dv_fwd * lock_hx;
                                imp[1] = m_eff * dv_fwd * up_frac;
                                imp[2] = m_eff * dv_fwd * lock_hz;
                                imp[3] = 0.0f;
                                ((hk_apply_imp_fn)fn_lin)((void *)motion, imp);
                            }
                            carry_budget -= dv_fwd;
                            v_along += dv_fwd;
                            log_fwd = dv_fwd;
                            tr->forces.slope_dv = dv_fwd;
                            if (dv_fwd > 0.03f) do_log = 1;
                        }
                    }
                    {
                        float w_hi_fade = 1.0f - level_smoothstep(v_along, 5.5f, 8.5f);
                        if (lift > 0 && has_hint && hint_ny < 0.75f && c0[1] < 0.34f && v_along < target_v + 0.5f &&
                            !tr->nose_lift_applied && w_hi_fade > 0.01f) {
                            float px = c0[1] * c1[2] - c0[2] * c1[1];
                            float py = c0[2] * c1[0] - c0[0] * c1[2];
                            float pz = c0[0] * c1[1] - c0[1] * c1[0];
                            float w_nose = cur_av[0] * px + cur_av[1] * py + cur_av[2] * pz;
                            if (isfinite(w_nose) && w_nose < 0.35f) {
                                float add_p = minf_s(3.0f * dt * w_hi_fade * lift, 0.35f - w_nose);
                                add_p = rally_lift_remaining(snap, tr, add_p);
                                if (add_p > 1e-5f) {
                                    void **m_vtbl = *(void ***)(main_body + OFF_BODY_MOTION);
                                    if (ptr_ok((uintptr_t)m_vtbl)) {
                                        void (*set_av_fn)(void *, const float *) =
                                            (void (*)(void *, const float *))m_vtbl[OFF_MOTION_VT_SET_AV / 8];
                                        if (ptr_ok((uintptr_t)set_av_fn)) {
                                            __attribute__((aligned(16))) float nav[4];
                                            nav[0] = cur_av[0] + add_p * px;
                                            nav[1] = cur_av[1] + add_p * py;
                                            nav[2] = cur_av[2] + add_p * pz;
                                            nav[3] = 0.0f;
                                            set_av_fn((void *)(main_body + OFF_BODY_MOTION), nav);
                                            tr->nose_lift_applied = 1;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            log_v = v_along * 3.6f;
            if (tr) {
                tr->dirt_dw += absf_s(log_wy) + 0.25f * (absf_s(log_lat) + absf_s(log_rev));
            }

            if (g_event_log && do_log && g_dirt_slope_log_count < 60) {
                LONGLONG now_ll = (LONGLONG)now_ms;
                LONGLONG prev_ll = g_dirt_slope_last_ms;
                if (now_ll >= prev_ll && (now_ll - prev_ll) >= 1500LL &&
                    InterlockedCompareExchange64(&g_dirt_slope_last_ms, now_ll, prev_ll) == prev_ll) {
                    LONG idx = InterlockedIncrement(&g_dirt_slope_log_count) - 1;
                    if (idx < 60) {
                        char line[224], *p = line;
                        p = ps(p, "[DirtSlopeHold] #");
                        p = pu(p, (unsigned int)(idx + 1));
                        p = ps(p, ": err=");
                        p = pf2(p, log_err_deg);
                        p = ps(p, "deg wy=");
                        p = pf2(p, log_wy);
                        p = ps(p, " lat=");
                        p = pf2(p, log_lat);
                        p = ps(p, " rev=");
                        p = pf2(p, log_rev);
                        p = ps(p, " fwd=");
                        p = pf2(p, log_fwd);
                        p = ps(p, " v=");
                        p = pf2(p, log_v);
                        p = ps(p, " ny=");
                        p = pf2(p, hint_ny);
                        *p = 0;
                        log_line(line);
                    }
                }
            }
        }
    }

    st->last_ms = now_ms;
    st->pos[0] = com[0];
    st->pos[1] = com[1];
    st->pos[2] = com[2];
    st->ema_hx = ema_hx;
    st->ema_hz = ema_hz;
    st->ema_vfwd = ema_vfwd;
    st->lock_hx = lock_hx;
    st->lock_hz = lock_hz;
    st->lock_vfwd = lock_vfwd;
    st->slope_rate = slope_rate;
    st->hold_s = hold_s;
    /* An inactive carry must not bank a kick for re-enable. Lift can still use the contact. */
    st->carry_budget = carry > 0 ? carry_budget : 0;
    st->last_ray_ms = last_ray_ms;
    st->wall_blocked = wall_blocked;
    st->valid = 1;
}

void dirt_slope_reset(void)
{
    memset(g_dirt_slope_hints, 0, sizeof(g_dirt_slope_hints));
    g_dirt_slope_hint_lock = 0;
    g_dirt_slope_hint_last_ms = 0;
}
