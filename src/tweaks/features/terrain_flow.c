#include "../tweaks_internal.h"

static int norm3_safe(float v[3])
{
    float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    float inv;
    if (!(isfinite(l2) && l2 > 1e-6f)) return 0;
    inv = 1.0f / sqrtf(l2);
    v[0] *= inv;
    v[1] *= inv;
    v[2] *= inv;
    return 1;
}

typedef struct {
    uintptr_t cbody;
    ULONGLONG hit_ms;
    float pen_frac;
    float ny;
} WheelPitHint;
#define WHEEL_PIT_HINT_CAP 16u
static WheelPitHint g_wheel_pit_hints[WHEEL_PIT_HINT_CAP];
static volatile LONG g_wheel_pit_lock = 0;
static volatile ULONGLONG g_wheel_pit_hint_last_ms = 0;

void wheel_pit_record_hint(uintptr_t cbody, float pen_frac, float ny)
{
    ULONGLONG now_ms;
    WheelPitHint *slot = NULL;
    int hit = 0;
    if (!ptr_ok(cbody) || !isfinite(pen_frac) || !isfinite(ny)) return;
    now_ms = phys_now_ms();
    spin_lock_acquire(&g_wheel_pit_lock);
    LRU_FIND_OR_ALLOC(g_wheel_pit_hints, WHEEL_PIT_HINT_CAP, cbody, hit_ms, cbody, slot, hit);
    if (hit && now_ms >= slot->hit_ms && (now_ms - slot->hit_ms) <= 60ULL) {
        if (pen_frac > slot->pen_frac) slot->pen_frac = pen_frac;
        if (ny < slot->ny) slot->ny = ny;
    } else {
        slot->cbody = cbody;
        slot->pen_frac = pen_frac;
        slot->ny = ny;
    }
    slot->hit_ms = now_ms;
    __atomic_store_n(&g_wheel_pit_hint_last_ms, now_ms, __ATOMIC_RELEASE);
    spin_lock_release(&g_wheel_pit_lock);
}

int wheel_pit_find_hint(const uintptr_t *bodies, size_t n_bodies, ULONGLONG now_ms, float *out_pen_frac, float *out_ny)
{
    ULONGLONG last_ms;
    int found = 0;
    float max_pen = 0.0f, min_ny = 1.0f;
    unsigned int i;
    size_t j;
    if (!bodies || n_bodies == 0) return 0;
    last_ms = __atomic_load_n(&g_wheel_pit_hint_last_ms, __ATOMIC_ACQUIRE);
    if (last_ms == 0 || now_ms < last_ms || (now_ms - last_ms) > 180ULL) return 0;
    spin_lock_acquire(&g_wheel_pit_lock);
    for (i = 0u; i < WHEEL_PIT_HINT_CAP; i++) {
        uintptr_t b = g_wheel_pit_hints[i].cbody;
        ULONGLONG t = g_wheel_pit_hints[i].hit_ms;
        if (!b || now_ms < t || (now_ms - t) > 180ULL) continue;
        for (j = 0; j < n_bodies; j++) {
            if (bodies[j] == b) {
                float pf = g_wheel_pit_hints[i].pen_frac;
                float ny = g_wheel_pit_hints[i].ny;
                if (!found || pf > max_pen) max_pen = pf;
                if (!found || ny < min_ny) min_ny = ny;
                found = 1;
                break;
            }
        }
    }
    spin_lock_release(&g_wheel_pit_lock);
    if (found) {
        if (out_pen_frac) *out_pen_frac = max_pen;
        if (out_ny) *out_ny = min_ny;
    }
    return found;
}

void terrain_flow_step(TruckContext *ctx, const TruckFrameSnapshot *snap, SuspTraceInfo *tr)
{
    uintptr_t truck, chassis_model, main_body;
    const float *c0, *c1, *pos, *lv, *av;
    float inv_m, v_fwd, u_peak, throttle, brake, dt;
    int32_t gear;
    int handbrake_on, driving_fwd;
    ULONGLONG now_ms;
    TwkTerrainFlowState *st;
    float prev_vfwd, ema_vfwd, u_recent, carry_budget, carry_hold_s;
    int wall_blocked;
    ULONGLONG last_ray_ms;
    float dv_drop, decel;
    int snub_now = 0, front_bottom = 0;
    float dv_add = 0.0f;

    if (!ctx) return;
    st = &ctx->tflow;
    int was_valid = st->valid;
    st->valid = 0;
    if (!snap || !tr || !g_tflow_on || g_tflow_carry <= 0.001f || !ptr_ok(snap->action) || !ptr_ok(snap->truck)) return;
    if ((snap->flags & 0x201u) != 0x201u || snap->is_remote != 0u) return;

    truck = snap->truck;
    gear = snap->gear;
    handbrake_on = (snap->handbrake != 0u);
    throttle = snap->throttle;
    brake = snap->brake;
    dt = snap->dt;
    if (!(dt >= 0.0005f && dt <= 0.05f) || snap->is_trailer || !snap->is_player) return;
    chassis_model = snap->chassis;
    main_body = snap->main_body;
    if (!ptr_ok(chassis_model) || !ptr_ok(main_body) || !snap->has_body) return;
    inv_m = *(const float *)(main_body + OFF_BODY_INV_MASS);
    if (!isfinite(inv_m) || inv_m <= 1e-7f) return;

    c0 = (const float *)(main_body + OFF_BODY_XFORM_C0);
    c1 = (const float *)(main_body + OFF_BODY_XFORM_C1);
    pos = (const float *)(main_body + OFF_BODY_POS);
    lv = (const float *)(main_body + OFF_BODY_LINVEL);
    av = (const float *)(main_body + OFF_BODY_ANGVEL);
    if (!isfinite(c0[0]) || !isfinite(c0[1]) || !isfinite(c0[2]) || !isfinite(c1[0]) || !isfinite(c1[1]) ||
        !isfinite(c1[2]) || !isfinite(pos[0]) || !isfinite(pos[1]) || !isfinite(pos[2]) || !isfinite(lv[0]) ||
        !isfinite(lv[1]) || !isfinite(lv[2]) || !isfinite(av[0]) || !isfinite(av[1]) || !isfinite(av[2]))
        return;

    v_fwd = lv[0] * c0[0] + lv[1] * c0[1] + lv[2] * c0[2];
    if (!isfinite(v_fwd) || absf_s(v_fwd) > 100.0f) return;

    now_ms = GetTickCount64();
    int forward = tr->forces.forward;
    int loss_only = forward && g_tflow_loss_only;
    float dx = pos[0] - st->carry.px, dy = pos[1] - st->carry.py, dz = pos[2] - st->carry.pz;
    if (!was_valid || st->forward != forward || now_ms < st->last_ms || (now_ms - st->last_ms) > 250ULL ||
        dx * dx + dy * dy + dz * dz > 9) {
        st->carry = (TwkCarryState){ 0 };
        st->recovery_accel = 0;
        st->airborne_s = 0;
        st->forward = forward;
        st->before_assist = v_fwd;
        st->prev_vfwd = v_fwd;
        st->ema_vfwd = (v_fwd > 0.0f) ? v_fwd : 0.0f;
        st->u_recent = 0.0f;
        st->u_front_recent = 0.0f;
        st->carry_budget = 0.0f;
        st->carry_hold_s = 0.0f;
        st->thr_grace_s = 0.0f;
        st->wall_blocked = 0;
        st->last_ray_ms = 0ULL;
    }
    st->carry.px = pos[0];
    st->carry.py = pos[1];
    st->carry.pz = pos[2];

    /* Hot switching must not carry a historical floor into a loss-only
     * queue. Keep the wall sample and the direction controller intact. */
    if (st->loss_only != loss_only) {
        st->carry_hold_s = st->carry.remaining = st->carry.rate = 0;
        st->recovery_accel = 0;
        st->loss_only = loss_only;
    }
    float net_drop = st->before_assist - v_fwd;
    st->before_assist = v_fwd;
    prev_vfwd = st->prev_vfwd;
    ema_vfwd = st->ema_vfwd;
    float decay = expf(-dt / 0.30f);
    u_recent = st->u_recent * decay;
    st->u_front_recent = fmaxf(tr->grounded_wheels ? tr->u_front_max : 0, st->u_front_recent * decay);
    carry_budget = st->carry_budget;
    carry_hold_s = st->carry_hold_s;
    wall_blocked = st->wall_blocked;
    last_ray_ms = st->last_ray_ms;

    int fwd_gear = gear > 0 && brake < 0.05f && !handbrake_on;
    float thr_grace_s = st->thr_grace_s;
    if (fwd_gear) {
        if (throttle > 0.04f) {
            thr_grace_s = 0.35f;
        } else if (thr_grace_s > 0.0f) {
            thr_grace_s = (thr_grace_s > dt) ? (thr_grace_s - dt) : 0.0f;
        }
    } else {
        thr_grace_s = 0.0f;
    }
    driving_fwd = fwd_gear && throttle > 0.04f;
    int coast_grace = fwd_gear && throttle <= 0.04f && thr_grace_s > 0.0f;

    u_peak = (tr->u_front_max > tr->u_max) ? tr->u_front_max : tr->u_max;
    if (u_peak > u_recent) u_recent = u_peak;
    /* The ordinary snub still uses all axles. Only the stronger floor,
     * hold duration and nose lift require a recent front compression. */
    front_bottom = (g_tflow_front_only ? st->u_front_recent : u_recent) > 0.78f;
    tr->front_state = 32u | (u_recent > .78f ? 64u : 0u) | (st->u_front_recent > .78f ? 128u : 0u);

    /* A local belly contact can saturate mud relief without bogging the truck.
     * Keep the force batch veto independent of obstacle carry. */
    const MudStep *mud = &tr->forces.mud;
    int bogged = mud->blocked && (!mud->points || mud->coverage >= .65f || mud->area >= 5.5f ||
                                  (mud->area >= 1.5f && mud->depth >= .26f));
    /* Never replay a queued impulse or a speed floor across a jump. */
    int landing = tr->grounded_wheels && st->airborne_s > 0;
    st->airborne_s = tr->grounded_wheels ? 0 : fminf(1, st->airborne_s + dt);
    if (landing) last_ray_ms = 0;
    if (!tr->grounded_wheels && st->airborne_s <= .30f && (driving_fwd || coast_grace) && !bogged && !wall_blocked &&
        c1[1] >= .60f && v_fwd > 0) {
        st->carry.remaining = st->carry.rate = st->recovery_accel = 0;
        st->carry.active = 0;
        st->carry_hold_s = 0;
        st->thr_grace_s = thr_grace_s;
        st->prev_vfwd = v_fwd;
        st->valid = 1;
        st->u_recent *= decay;
        st->last_ms = now_ms;
        return;
    }
    if (coast_grace && tr->grounded_wheels && !bogged && !wall_blocked && c1[1] >= 0.60f && v_fwd > 0) {
        st->recovery_accel = 0;
        if (carry_hold_s > 0.0f) {
            carry_hold_s = (carry_hold_s > dt) ? (carry_hold_s - dt) : 0.0f;
            if (carry_hold_s <= 0.0f) {
                st->carry.remaining = st->carry.rate = 0;
                st->carry.active = 0;
            }
        }
        prev_vfwd = v_fwd;
    } else if (!driving_fwd || !tr->grounded_wheels || c1[1] < 0.60f || v_fwd <= 0 || bogged) {
        st->recovery_accel = 0;
        st->carry.ready = st->carry.active = 0;
        st->carry.remaining = st->carry.rate = 0;
        float v_pos = (v_fwd > 0.0f) ? v_fwd : 0.0f;
        ema_vfwd += clampf_s(dt / (0.20f + dt), 0.001f, 1.0f) * (v_pos - ema_vfwd);
        carry_hold_s = 0.0f;
        carry_budget = 0;
        prev_vfwd = v_fwd;
    } else {
        dv_drop = prev_vfwd - v_fwd;
        decel = dv_drop / dt;

        if (g_get_phys_mgr_fn && g_world_cast_ray_fn &&
            (v_fwd > TWK_CARRY_MIN_SPEED || ema_vfwd > TWK_CARRY_MIN_SPEED || prev_vfwd > TWK_CARRY_MIN_SPEED)) {
            if (now_ms >= last_ray_ms &&
                ((now_ms - last_ray_ms) >= 32ULL || (decel > 4.5f && (now_ms - last_ray_ms) >= 12ULL))) {
                void **pm = g_get_phys_mgr_fn();
                void *world = NULL;
                if (ptr_ok((uintptr_t)pm) && ptr_ok((uintptr_t)*pm)) {
                    world = *(void **)((unsigned char *)(*pm) + 0x20);
                }
                if (ptr_ok((uintptr_t)world)) {
                    float ref_v = (v_fwd > ema_vfwd) ? v_fwd : ema_vfwd;
                    float dist = clampf_s(2.6f + 0.10f * ref_v, 2.6f, 4.2f);
                    wall_blocked = cast_forward_wall_blocked(world, truck, main_body, pos, c0, c1, dist);
                    last_ray_ms = now_ms;
                }
            }
        } else if (v_fwd <= TWK_CARRY_MIN_SPEED && ema_vfwd <= TWK_CARRY_MIN_SPEED &&
                   prev_vfwd <= TWK_CARRY_MIN_SPEED) {
            wall_blocked = 0;
        }

        if (v_fwd > ema_vfwd) {
            ema_vfwd += clampf_s(dt / (0.12f + dt), 0.001f, 1.0f) * (v_fwd - ema_vfwd);
        } else {
            float v_tgt = (v_fwd > 0.0f) ? v_fwd : 0.0f;
            float tau_d = wall_blocked ? 0.25f : 0.90f;
            ema_vfwd += clampf_s(dt / (tau_d + dt), 0.001f, 1.0f) * (v_tgt - ema_vfwd);
        }

        if (wall_blocked) {
            carry_hold_s = 0.0f;
            carry_budget *= expf(-dt / 0.10f);
        } else if (decel < 2.5f && v_fwd > TWK_CARRY_MIN_SPEED) {
            float max_b = minf_s(0.80f * ema_vfwd, 11.0f);
            carry_budget += 8.0f * dt;
            if (carry_budget > max_b) carry_budget = max_b;
        }

        snub_now = (!wall_blocked && prev_vfwd > TWK_CARRY_MIN_SPEED && (front_bottom || u_recent > 0.42f) &&
                    ((front_bottom && (decel > 4.5f || dv_drop > 0.12f)) || (u_recent > 0.42f && decel > 4.0f) ||
                     decel > 10.0f || dv_drop > 0.25f));
        if (snub_now) {
            float hold_tgt = front_bottom ? 0.38f : 0.28f;
            if (carry_hold_s < hold_tgt) carry_hold_s = hold_tgt;
        } else if (carry_hold_s > 0.0f) {
            carry_hold_s = (carry_hold_s > dt) ? (carry_hold_s - dt) : 0.0f;
        }

        int enabled = !wall_blocked && carry_budget > 0.00001f && carry_hold_s > 0;
        /* prev_vfwd already includes last step's issued horizontal assist.
         * Smooth the remaining recovery over 30 ms, reset on a new hit.
         * Retire withheld credit instead of queuing a delayed push. */
        if (enabled && g_tflow_recovery && forward && !snub_now) {
            float rise = clampf_s(-decel, -30, 30);
            st->recovery_accel += (rise - st->recovery_accel) * (1 - expf(-dt / .030f));
            tr->flow_rise = st->recovery_accel;
        } else {
            st->recovery_accel = 0;
        }
        int bump = tr->v_front_max > 0.45f && tr->u_front_max > 0.52f;
        CarryDirection cmd =
            terrain_carry_direction(&st->carry, snap, tr, snub_now || bump, !wall_blocked, lv, av, c0, c1);
        tr->forces.flow_error = cmd.error;
        tr->forces.flow_steer = cmd.steer;
        tr->carry_active = forward && st->carry.active;
        if (!enabled) st->carry.remaining = st->carry.rate = 0;
        if (enabled || (forward && st->carry.active)) {
            float w_mud = 1.0f - level_smoothstep(tr->avg_mud, 0.25f, 0.55f);
            float w_wat = 1.0f - level_smoothstep(tr->avg_wat, 0.35f, 0.65f);
            float eff_carry = g_tflow_carry * ((w_mud < w_wat) ? w_mud : w_wat);
            float target_floor = ema_vfwd * (front_bottom ? (0.50f + 0.42f * eff_carry) : (0.40f + 0.45f * eff_carry));
            float max_to_ema = ema_vfwd - v_fwd;
            if (enabled) {
                /* A pinned vehicle can lose the entire previous assist without
                 * slowing further. Never count that loss a second time. */
                float loss = loss_only ? minf_s(dv_drop, net_drop) : dv_drop;
                float gap = loss_only ? 0 : target_floor - v_fwd;
                dv_add = terrain_carry_release(&st->carry, snub_now ? loss : 0, gap, minf_s(max_to_ema, carry_budget),
                                               eff_carry, dt) *
                         terrain_drift_weight(tr->grip.drift);
            }
            if (dv_add > 0.00001f || (forward && (fabsf(cmd.side) > 1e-6f || fabsf(cmd.yaw) > 1e-6f))) {
                uintptr_t bodies[32];
                float masses[32], vys[32];
                size_t n_bodies = 0, ib, n_wheels = 0;
                float m_collected = 0.0f, sum_mvy = 0.0f, m_cargo_extra = 0.0f, wheel_avg_m = 0.0f;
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
                        scout_float_collect_body(cb, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);
                        scout_float_collect_body(wb, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);
                    }
                }
                scout_float_collect_body(main_body, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);
                scout_float_collect_model_bodies(chassis_model, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);
                if (ptr_ok(ad_beg) && ptr_ok(ad_end) && ad_end > ad_beg && ((ad_end - ad_beg) & 7u) == 0u) {
                    size_t n_ad = (size_t)((ad_end - ad_beg) >> 3);
                    if (n_ad > 32) n_ad = 32;
                    for (ib = 0; ib < n_ad; ib++) {
                        uintptr_t amodel = *(const uintptr_t *)(ad_beg + ib * 8u);
                        scout_float_collect_model_bodies(amodel, bodies, masses, vys, &n_bodies, &m_collected,
                                                         &sum_mvy);
                    }
                }
                if (n_bodies > 0 && m_collected >= 100.0f) {
                    float dir[3];
                    if (wheel_avg_m > 0.0f && n_wheels > 0) {
                        float m_engine_total = wheel_avg_m * (float)n_wheels;
                        if (isfinite(m_engine_total) && m_engine_total > m_collected && m_engine_total < 250000.0f) {
                            m_cargo_extra = m_engine_total - m_collected;
                            if (m_cargo_extra > 100000.0f) m_cargo_extra = 100000.0f;
                        }
                    }
                    dir[0] = cmd.x;
                    dir[1] = 0.0f;
                    dir[2] = cmd.z;
                    if (norm3_safe(dir)) {
                        float pit_pen = 0.0f, pit_ny = 1.0f;
                        int has_pit = wheel_pit_find_hint(&main_body, 1, now_ms, &pit_pen, &pit_ny);
                        if (has_pit && pit_pen >= 0.22f) {
                            st->carry.remaining = st->carry.rate = 0;
                            st->carry.active = st->carry.ready = 0;
                            float up_dv =
                                (dv_add > 0 && lv[1] < 0.80f && c1[1] >= 0.60f) ? minf_s(3.5f * dt, 0.18f) : 0.0f;
                            if (up_dv > 1e-5f) {
                                for (ib = 0; ib < n_bodies; ib++) {
                                    uintptr_t b = bodies[ib];
                                    uintptr_t motion = b + OFF_BODY_MOTION;
                                    uintptr_t vtable = *(const uintptr_t *)motion;
                                    uintptr_t fn_lin;
                                    float m_eff = masses[ib] + ((b == main_body) ? m_cargo_extra : 0.0f);
                                    __attribute__((aligned(16))) float imp[4];
                                    hk_apply_imp_fn apply_lin;
                                    if (!ptr_ok(vtable)) continue;
                                    fn_lin = *(const uintptr_t *)(vtable + OFF_MOTION_VT_APPLY_LIN);
                                    if (!ptr_ok(fn_lin)) continue;
                                    imp[0] = 0.0f;
                                    imp[1] = m_eff * up_dv;
                                    imp[2] = 0.0f;
                                    imp[3] = 0.0f;
                                    apply_lin = (hk_apply_imp_fn)fn_lin;
                                    apply_lin((void *)motion, imp);
                                    tr->forces.flow_up_j += imp[1];
                                }
                                carry_budget = (carry_budget > up_dv) ? (carry_budget - up_dv) : 0.0f;
                                tr->flow_pit_applied = 1;
                                tr->flow_bot_hit = 1;
                            }
                        } else {
                            tr->forces.flow_candidate = dv_add;
                            float horizontal = dv_add;
                            if (forward && g_tflow_recovery && dv_add > 0) {
                                float fade = level_smoothstep(tr->flow_rise, 2, 12);
                                tr->flow_trim = .70f * fade * dv_add;
                                horizontal -= tr->flow_trim;
                            }
                            /* Draw ahead from the release queue only while
                             * losing speed. Do not scale lift, steering or
                             * the credit earned from the actual impact. */
                            float boost = 0;
                            if (g_tflow_fast_carry && forward && snub_now && st->carry.ready && horizontal > 0 &&
                                st->carry.remaining > 0 && v_fwd > 5 && throttle > .25f && c1[1] > .85f &&
                                fabsf(c0[1]) < .16f && fabsf(cmd.steer) < .35f && tr->avg_mud < .25f &&
                                tr->avg_wat < .35f && snap->float_righting == 0) {
                                /* horizontal already carries the continuous drift fade. */
                                float weight = level_smoothstep(v_fwd, 5, 9) * level_smoothstep(throttle, .25f, .7f) *
                                               level_smoothstep(decel, 4, 12) *
                                               (1 - level_smoothstep(fabsf(cmd.steer), .1f, .35f));
                                float room = minf_s(st->carry.remaining, minf_s(carry_budget, max_to_ema) - dv_add);
                                boost = minf_s(fmaxf(0, room), .25f * weight * minf_s(horizontal, dv_drop));
                                horizontal += boost;
                            }
                            tr->carry_active = forward && (dv_add > 0 || st->carry.active);
                            if (forward) terrain_carry_yaw(main_body, cmd.yaw, &tr->forces);
                            float w_hi_fade = 1.0f - level_smoothstep(v_fwd, 5.5f, 8.5f);
                            float up_frac =
                                (front_bottom && c0[1] < 0.28f && lv[1] < 1.00f) ? (0.15f * w_hi_fade) : 0.0f;
                            for (ib = 0; ib < n_bodies; ib++) {
                                uintptr_t b = bodies[ib];
                                uintptr_t motion = b + OFF_BODY_MOTION;
                                uintptr_t vtable = *(const uintptr_t *)motion;
                                uintptr_t fn_lin;
                                float m_eff = masses[ib] + ((b == main_body) ? m_cargo_extra : 0.0f);
                                __attribute__((aligned(16))) float imp[4];
                                hk_apply_imp_fn apply_lin;
                                if (!ptr_ok(vtable)) continue;
                                fn_lin = *(const uintptr_t *)(vtable + OFF_MOTION_VT_APPLY_LIN);
                                if (!ptr_ok(fn_lin)) continue;
                                imp[0] = forward ? m_eff * (horizontal * dir[0] - cmd.side * dir[2]) : 0;
                                imp[1] = m_eff * dv_add * up_frac;
                                imp[2] = forward ? m_eff * (horizontal * dir[2] + cmd.side * dir[0]) : 0;
                                if (!forward && !imp[1]) continue;
                                imp[3] = 0.0f;
                                apply_lin = (hk_apply_imp_fn)fn_lin;
                                apply_lin((void *)motion, imp);
                                if (forward) {
                                    tr->forces.flow_j += m_eff * horizontal;
                                    tr->forces.flow_side_j += m_eff * cmd.side;
                                }
                                tr->forces.flow_up_j += imp[1];
                            }
                            if (dv_add > 0 && g_tflow_nose_lift > 0.0f && c0[1] < 0.26f && w_hi_fade > 0.01f) {
                                float px = c0[1] * c1[2] - c0[2] * c1[1];
                                float py = c0[2] * c1[0] - c0[0] * c1[2];
                                float pz = c0[0] * c1[1] - c0[1] * c1[0];
                                float w_nose = av[0] * px + av[1] * py + av[2] * pz;
                                float w_lim = front_bottom ? 0.40f : 0.35f;
                                float lift_rate =
                                    (front_bottom ? (g_tflow_nose_lift * 1.35f) : g_tflow_nose_lift) * w_hi_fade;
                                if (isfinite(w_nose) && w_nose < w_lim) {
                                    float target = lift_rate * dt * level_smoothstep(dv_add / dt, 0, 2);
                                    float add_p = minf_s(rally_lift_remaining(snap, tr, target), w_lim - w_nose);
                                    if (add_p > 1e-5f) {
                                        void **m_vtbl = *(void ***)(main_body + OFF_BODY_MOTION);
                                        if (ptr_ok((uintptr_t)m_vtbl)) {
                                            void (*set_av_fn)(void *, const float *) =
                                                (void (*)(void *, const float *))m_vtbl[OFF_MOTION_VT_SET_AV / 8];
                                            if (ptr_ok((uintptr_t)set_av_fn)) {
                                                __attribute__((aligned(16))) float new_av[4];
                                                new_av[0] = av[0] + add_p * px;
                                                new_av[1] = av[1] + add_p * py;
                                                new_av[2] = av[2] + add_p * pz;
                                                new_av[3] = 0.0f;
                                                set_av_fn((void *)(main_body + OFF_BODY_MOTION), new_av);
                                                tr->nose_lift_applied = 1;
                                                tr->forces.nose_dw += add_p;
                                            }
                                        }
                                    }
                                }
                            }
                            /* Retire the full pulse from the queue, but charge only the untrimmed
                             * base when no vertical lift uses it. Boost is charged separately. */
                            float charge = up_frac > 0 ? dv_add : horizontal - boost;
                            carry_budget = fmaxf(0, carry_budget - charge);
                            if (forward && tr->forces.flow_j > 0) {
                                if (boost > 0) {
                                    tr->flow_boost = boost;
                                    st->carry.remaining -= boost;
                                    if (st->carry.remaining <= .00001f) st->carry.rate = 0;
                                    carry_budget = fmaxf(0, carry_budget - boost);
                                }
                                v_fwd += horizontal * (dir[0] * c0[0] + dir[2] * c0[2]) +
                                         cmd.side * (dir[0] * c0[2] - dir[2] * c0[0]);
                                tr->flow_b_hit = 1;
                                tr->flow_dv = horizontal;
                            }
                            if (front_bottom) tr->flow_bot_hit = 1;
                        }
                    }
                }
            }
        }
        prev_vfwd = v_fwd;
    }

    st->last_ms = now_ms;
    st->last_ray_ms = last_ray_ms;
    st->prev_vfwd = prev_vfwd;
    st->ema_vfwd = ema_vfwd;
    st->u_recent = u_recent;
    st->carry_budget = carry_budget;
    st->carry_hold_s = carry_hold_s;
    st->thr_grace_s = thr_grace_s;
    st->wall_blocked = wall_blocked;
    st->valid = 1;
    tr->flow_wall = wall_blocked;
}

void terrain_flow_reset(void)
{
    memset(g_wheel_pit_hints, 0, sizeof(g_wheel_pit_hints));
    g_wheel_pit_lock = 0;
    g_wheel_pit_hint_last_ms = 0;
}
