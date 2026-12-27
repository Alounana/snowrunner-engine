#include "../tweaks_internal.h"
#include "../../sr_core/sr_ice_frame.h"

static float trace_wheel_speed_kmh_fallback(uintptr_t truck)
{
    uintptr_t beg_addr = *(const uintptr_t *)((const unsigned char *)truck + OFF_TRUCK_WHEELS_BEG);
    uintptr_t end_addr = *(const uintptr_t *)((const unsigned char *)truck + OFF_TRUCK_WHEELS_END);
    size_t n_total, i;
    if (!ptr_ok(beg_addr) || !ptr_ok(end_addr) || end_addr <= beg_addr || ((end_addr - beg_addr) & 7u) != 0u)
        return 0.0f;
    n_total = (size_t)((end_addr - beg_addr) >> 3);
    if (n_total < 1 || n_total > 32) return 0.0f;
    for (i = 0; i < n_total; i++) {
        uintptr_t ent = *(const uintptr_t *)(beg_addr + i * 8u);
        uintptr_t w, body;
        const float *lv;
        float v2;
        if (!ptr_ok(ent)) continue;
        w = *(const uintptr_t *)(ent + OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        body = *(const uintptr_t *)(w + OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(body)) continue;
        lv = (const float *)(body + OFF_BODY_LINVEL);
        v2 = lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2];
        if (isfinite(v2) && v2 >= 0.0f && v2 < 10000.0f) return sqrtf(v2) * 3.6f;
    }
    return 0.0f;
}

static void difflock_step_hook_impl(void *action, float throttle, float brake, float dt)
{
    uintptr_t truck;
    float eb_dw = 0.0f, drag_a = 0.0f, sf_ay = 0.0f, sf_clear = 0.0f, wcap_dw = 0.0f, awd_dw = 0.0f, diff_dw = 0.0f;
    int awd_mode = 0;
    int32_t diff_type = -1;
    SuspTraceInfo susp_tr;
    ULONGLONG now_ms, prev_phys_ms;
    TruckFrameSnapshot snap;
    TruckContext *ctx = NULL;

    if (!ptr_ok((uintptr_t)action)) return;
    if (!isfinite(dt) || dt <= 1e-5f || dt >= 0.1f) {
        /* Report rejected player samples without advancing any gameplay state. */
        if (g_twk_bb_hook) {
            truck = sr_rd_ptr((uintptr_t)action, OFF_ACT_TRUCK);
            if (ptr_ok(truck) && !twk_truck_is_remote(truck) && !twk_truck_is_trailer(truck) &&
                twk_truck_is_player(truck)) {
                memset(&snap, 0, sizeof(snap));
                snap.truck = truck;
                snap.now_ms = GetTickCount64();
                snap.is_player = 1;
                snap.gear = twk_act_gear((uintptr_t)action);
                snap.dt = dt;
                g_twk_bb_hook(&snap, NULL, 0u, 0);
            }
        }
        return;
    }

    g_last_phys_dt = dt;
    g_have_phys_dt = 1;
    now_ms = GetTickCount64();
    prev_phys_ms = __atomic_exchange_n(&g_phys_tick_ms, now_ms, __ATOMIC_RELAXED);

    truck = *(const uintptr_t *)((const unsigned char *)action + OFF_ACT_TRUCK);
    if (!ptr_ok(truck)) return;
    if (*(const unsigned char *)((const unsigned char *)truck + OFF_TRUCK_IS_REMOTE) != 0u) return;

    if (g_hgear_ui_sync_pending) {
        int is_player = ((*(const uint32_t *)((const unsigned char *)truck + OFF_TRUCK_FLAGS) & 0x200u) != 0u);
        spin_lock_acquire(&g_hgear_ui_lock);
        if (g_hgear_ui_sync_pending) {
            if (truck == g_hgear_sync_truck) {
                if (is_player && ((const unsigned char *)action)[OFF_ACT_IS_AUTO] == 1 &&
                    *(const int32_t *)((const unsigned char *)action + OFF_ACT_GEAR) >= 1) {
                    g_hgear_sync_alive_ms = now_ms;
                } else {
                    InterlockedExchange(&g_hgear_ui_sync_pending, 0);
                }
            } else if (is_player) {
                InterlockedExchange(&g_hgear_ui_sync_pending, 0);
            }
        }
        spin_lock_release(&g_hgear_ui_lock);
    }

    if (!isfinite(throttle)) throttle = 0.0f;
    if (!isfinite(brake)) brake = 0.0f;

    twk_build_frame_snapshot(&snap, action, truck, throttle, brake, dt, now_ms);
    saddle_action(&snap);
    ride_ice_sample(&snap);
    ctx = twk_truck_ctx_acquire(truck, snap.chassis, snap.main_body, now_ms, 1);
    if (ctx && g_on[G_SMART_SHIFT] &&
        (!snap.is_auto || !snap.is_player || snap.is_remote || snap.is_trailer || snap.gear < 1))
        shift_leave_auto(ctx, &snap);
    {
        static int s_prev_baseline = 0;
        int prof_on = g_offroad_prof;
        MudStep mud = { 0 };
        int baseline = twk_offroad_baseline_active();

        if (baseline && !s_prev_baseline) {
            susp_restore_all_live();
            frame_restore_all_live();
        }
        s_prev_baseline = baseline;

        if ((prof_on || g_on[G_MUD_CONTACT] || g_on[G_MUD_ENTRY] || g_on[G_WATER_ENTRY] || g_on[G_TERRAIN_SMOOTH] ||
             g_on[G_TERRAIN_TOI]) &&
            snap.is_player && !snap.is_remote && !snap.is_trailer) {
            offroad_prof_register_player(&snap);
            fluid_ramp_step(&snap);
            if (prof_on || g_on[G_MUD_ENTRY]) mud_entry_step(&snap, &mud);
            if (g_on[G_WATER_ENTRY]) water_entry_step(&snap);
        } else if (snap.is_player && !snap.is_remote && !snap.is_trailer &&
                   ((g_on[G_DAMAGE] && g_wheel_damage_full_speed > 8.0f) ||
                    __atomic_load_n(&g_ice_load, __ATOMIC_ACQUIRE))) {
            offroad_prof_register_player(&snap);
        }

        if (snap.is_trailer == 0u) {
            if (ctx) {
                spin_lock_acquire(&ctx->lock);
                ctx->throttle.throttle = throttle;
                ctx->throttle.brake = brake;
                ctx->throttle.last_ms = now_ms;
                ctx->throttle.valid = 1u;
                spin_lock_release(&ctx->lock);
            }
            if (!baseline) mud_thrust_gate_update(&snap);
        }
        if (g_on[G_TORQUE_CONV]) tc_load_step(ctx, &snap);

        if (g_on[G_HIGH_GEAR_DOWNSHIFT]) high_gear_downshift_step(ctx, &snap);
        if (g_on[G_ENGINE_BRAKE]) engine_brake_step(ctx, &snap, &eb_dw);
        if (g_on[G_ROAD_LOAD]) road_load_step(&snap, &drag_a);
        snap.float_righting = 0;
        if (g_on[G_SCOUT_FLOAT]) scout_float_step(ctx, &snap, &sf_ay, &sf_clear);
        if (g_on[G_AUTO_AWD]) auto_awd_step(ctx, &snap);
        if (g_on[G_REAL_AWD]) real_awd_step(&snap, &awd_dw, &awd_mode);
        if (g_on[G_DIFFLOCK]) difflock_only_step(&snap, &diff_type, &diff_dw);
        if (g_on[G_LOW_RANGE_CAP]) low_range_cap_step(&snap, &wcap_dw);
        susp_chassis_step(ctx, &snap, &susp_tr);
        susp_tr.forces.mud = mud;
        susp_tr.forces.forward = g_tflow_forward;
        if (ctx && (baseline || !g_tflow_on || g_tflow_carry <= 0.001f)) ctx->tflow.valid = 0;
        if (ctx && (baseline || !g_chassis_skid_on)) ctx->dirt_slope.valid = 0;
        if (!baseline) {
            if (g_on[G_CORNER_SLIP]) corner_slip_aniso_step(ctx, &snap, &susp_tr.grip);
            const float *velocity = prof_on && snap.is_player && snap.has_body && ptr_ok(snap.main_body)
                                        ? twk_body_linvel(snap.main_body)
                                        : NULL;
            float along =
                velocity ? velocity[0] * snap.fwd[0] + velocity[1] * snap.fwd[1] + velocity[2] * snap.fwd[2] : 0;
            terrain_flow_step(ctx, &snap, &susp_tr);
            if (velocity)
                susp_tr.flow_measured =
                    velocity[0] * snap.fwd[0] + velocity[1] * snap.fwd[1] + velocity[2] * snap.fwd[2] - along;
            if (g_on[G_IMPACT_RESHAPE] || g_chassis_skid_on || g_tflow_on) impact_register_chassis_bodies(&snap);
            if (g_chassis_skid_on) dirt_slope_heading_step(ctx, &snap, &susp_tr);
            if (g_on[G_IMPACT_RESHAPE]) {
                float vy = velocity ? velocity[1] : 0;
                susp_tr.launch.enabled = velocity != NULL;
                impact_launch_damp_step(ctx, &snap, sf_ay, &susp_tr);
                if (velocity) {
                    susp_tr.body_measured = velocity[1] - vy;
                    susp_tr.launch.before = vy;
                    susp_tr.launch.after = velocity[1];
                }
            }
        }
        if (ctx && (g_on[G_AIR_STEER] || ctx->air_steer.body))
            air_steer_step(ctx, &snap, !baseline && g_on[G_AIR_STEER] ? g_air_steer_rate : 0.0f);
        if (prof_on && snap.is_player && !snap.is_remote && !snap.is_trailer && snap.has_body) {
            if (ctx) {
                spin_lock_acquire(&ctx->lock);
                if (ctx->trace.slip_ms != 0ULL && now_ms >= ctx->trace.slip_ms &&
                    (now_ms - ctx->trace.slip_ms) <= 260ULL) {
                    susp_tr.slip_lat_g = ctx->trace.slip_mu;
                }
                spin_lock_release(&ctx->lock);
            }
            if (ctx && g_on[G_SMART_SHIFT]) shift_observe(ctx, &snap, &susp_tr.forces.shift);
            offroad_prof_step(&snap, &susp_tr, is_240hz_active());
        }
    }

    if (g_twk_bb_hook && snap.is_player && !snap.is_remote && !snap.is_trailer && snap.main_body) {
        snap.prev_phys_ms = prev_phys_ms;
        uint32_t ih = ctx ? ctx->impact_damp.damp_hits : 0u;
        g_twk_bb_hook(&snap, &susp_tr, ih, is_240hz_active());
    }

    if (ctx && trace_active()) {
        ULONGLONG tick_ms = __atomic_load_n(&g_phys_tick_ms, __ATOMIC_RELAXED);
        ULONGLONG lt = __atomic_load_n(&ctx->trace.last_trace_ms, __ATOMIC_RELAXED);
        int skip_lock = (tick_ms != 0 && lt != 0 && tick_ms >= lt && (tick_ms - lt) < (ULONGLONG)g_trace_interval);
        if (!skip_lock) {
            ULONGLONG now = (tick_ms != 0) ? tick_ms : GetTickCount64();
            float tire_k = 1.0f, low_mult = 1.0f, tc_ratio = 1.0f, tc_sr = 1.0f;
            float steer_s = 1.0f, artic_s = 1.0f, slip_mu = 1.0f, slip_s = 1.0f;
            int has_steer = 0, has_artic = 0, has_slip = 0, do_emit = 0;

            spin_lock_acquire(&ctx->lock);
            if (ctx->trace.last_ms == 0ULL) {
                ctx->trace.tire_k = 1.0f;
                ctx->trace.low_mult = 1.0f;
                ctx->trace.tc_ratio = 1.0f;
                ctx->trace.tc_sr = 1.0f;
                ctx->trace.steer_s = 1.0f;
                ctx->trace.artic_s = 1.0f;
                ctx->trace.slip_mu = 1.0f;
                ctx->trace.slip_s = 1.0f;
            }
            ctx->trace.last_ms = now;
            if (now >= ctx->trace.last_trace_ms && (now - ctx->trace.last_trace_ms) >= (ULONGLONG)g_trace_interval) {
                int gear_fresh =
                    (ctx->trace.gear_ms != 0 && now >= ctx->trace.gear_ms && (now - ctx->trace.gear_ms) <= 1000ULL);
                int has_tire = gear_fresh && (ctx->trace.tire_k > 1.001f);
                int has_low = gear_fresh && (ctx->trace.low_mult > 1.001f);
                int has_tc = gear_fresh && (ctx->trace.tc_ratio > 1.005f);
                int parked = (snap.has_body && snap.spd_3d < 0.05f && throttle < 0.01f && brake < 0.01f);
                int active_hit;
                has_steer =
                    (ctx->trace.steer_ms != 0 && now >= ctx->trace.steer_ms && (now - ctx->trace.steer_ms) <= 1000ULL);
                has_artic =
                    (ctx->trace.artic_ms != 0 && now >= ctx->trace.artic_ms && (now - ctx->trace.artic_ms) <= 1000ULL);
                has_slip =
                    (ctx->trace.slip_ms != 0 && now >= ctx->trace.slip_ms && (now - ctx->trace.slip_ms) <= 260ULL);
                active_hit =
                    parked ? (sf_ay > 0.01f || susp_tr.sky_hit || susp_tr.lvl_hit ||
                              (susp_tr.frame_hit && fabsf(susp_tr.fdyn_diff) > 1.5f) || eb_dw > 0.001f ||
                              awd_dw > 1e-4f || diff_dw > 1e-4f)
                           : (has_tire || has_low || has_tc || eb_dw > 0.001f || drag_a > 0.01f || sf_ay > 0.01f ||
                              wcap_dw > 0.001f || awd_dw > 1e-4f || diff_dw > 1e-4f || susp_tr.susp_hit ||
                              susp_tr.frame_hit || susp_tr.sky_hit || susp_tr.lvl_hit || susp_tr.flow_a_hit ||
                              susp_tr.flow_b_hit || susp_tr.flow_bot_hit || has_steer || has_artic || has_slip);
                if (active_hit) {
                    ctx->trace.last_trace_ms = now;
                    tire_k = has_tire ? ctx->trace.tire_k : 1.0f;
                    low_mult = has_low ? ctx->trace.low_mult : 1.0f;
                    tc_ratio = has_tc ? ctx->trace.tc_ratio : 1.0f;
                    tc_sr = has_tc ? ctx->trace.tc_sr : 1.0f;
                    steer_s = has_steer ? ctx->trace.steer_s : 1.0f;
                    artic_s = has_artic ? ctx->trace.artic_s : 1.0f;
                    slip_mu = has_slip ? ctx->trace.slip_mu : 1.0f;
                    slip_s = has_slip ? ctx->trace.slip_s : 1.0f;
                    if (has_slip) {
                        ctx->trace.slip_ms = 0;
                        ctx->trace.slip_mu = 1.0f;
                        ctx->trace.slip_s = 1.0f;
                    }
                    do_emit = 1;
                }
            }
            spin_lock_release(&ctx->lock);

            if (do_emit) {
                LONG seq = InterlockedIncrement(&g_trace_lines);
                if (g_trace_max == 0 || seq <= (LONG)g_trace_max) {
                    int32_t gear = snap.gear;
                    float kmh = snap.has_body ? (snap.spd_3d * 3.6f) : trace_wheel_speed_kmh_fallback(truck);
                    char line[640], *p = line;
                    p = ps(p, "[TRACE] truck=");
                    p = px(p, (unsigned int)(truck >> 32), 8);
                    *p++ = ':';
                    p = px(p, (unsigned int)truck, 8);
                    p = ps(p, " spd=");
                    p = pf2(p, kmh);
                    p = ps(p, "km/h");
                    p = ps(p, " thr=");
                    p = pf2(p, throttle);
                    p = ps(p, " brk=");
                    p = pf2(p, brake);
                    p = ps(p, " gear=");
                    if (gear < 0) {
                        *p++ = '-';
                        p = pu(p, (unsigned int)(-gear));
                    } else {
                        p = pu(p, (unsigned int)gear);
                    }
                    p = ps(p, " |");
                    if (tire_k > 1.001f) {
                        p = ps(p, " TIRE(k=");
                        p = pf2(p, tire_k);
                        *p++ = ')';
                    }
                    if (low_mult > 1.001f) {
                        p = ps(p, " LOW(x");
                        p = pf2(p, low_mult);
                        *p++ = ')';
                    }
                    if (tc_ratio > 1.005f) {
                        p = ps(p, " TC(r=");
                        p = pf2(p, tc_ratio);
                        p = ps(p, ",sr=");
                        p = pf2(p, tc_sr);
                        *p++ = ')';
                    }
                    if (eb_dw > 0.001f) {
                        p = ps(p, " EB(dw=");
                        p = pf2(p, eb_dw);
                        *p++ = ')';
                    }
                    if (drag_a > 0.01f) {
                        p = ps(p, " DRAG(a=");
                        p = pf2(p, drag_a);
                        *p++ = ')';
                    }
                    if (sf_ay > 0.01f) {
                        p = ps(p, " SFLOAT(c=");
                        p = pf2(p, sf_clear);
                        p = ps(p, ",ay=");
                        p = pf2(p, sf_ay);
                        *p++ = ')';
                    }
                    if (wcap_dw > 0.001f) {
                        p = ps(p, " WCAP(dw=");
                        p = pf2(p, wcap_dw);
                        *p++ = ')';
                    }
                    if (awd_dw > 1e-4f) {
                        p = ps(p, awd_mode == 1 ? " AWD(PT,dw=" : " AWD(FT,dw=");
                        p = pf2(p, awd_dw);
                        *p++ = ')';
                    }
                    if (diff_dw > 1e-4f) {
                        p = ps(p, diff_type == 0 ? " DIFF(H,dw=" : (diff_type == 2 ? " DIFF(A,dw=" : " DIFF(LSD,dw="));
                        p = pf2(p, diff_dw);
                        *p++ = ')';
                    }
                    if (susp_tr.susp_hit) {
                        p = ps(p, " SUSP(k=");
                        p = pf2(p, susp_tr.k_max);
                        p = ps(p, ",d=");
                        p = pf2(p, (susp_tr.d_max - 1.0f >= 1.0f - susp_tr.d_min) ? susp_tr.d_max : susp_tr.d_min);
                        if (susp_tr.sway_max > 1.03f) {
                            p = ps(p, ",sway=");
                            p = pf2(p, susp_tr.sway_max);
                        }
                        if (susp_tr.zener_max > 0.005f) {
                            p = ps(p, ",zy=");
                            p = pf2(p, susp_tr.zener_max);
                        }
                        *p++ = ')';
                    }
                    if (susp_tr.frame_hit) {
                        p = ps(p, " FRAME(eq=");
                        p = pf2(p, susp_tr.fdyn_eq);
                        p = ps(p, "deg) FRAME_ANGLE(");
                        p = pf2(p, susp_tr.fdyn_angle);
                        p = ps(p, "deg) FRAME_DIFF(");
                        p = pf2(p, susp_tr.fdyn_diff);
                        p = ps(p, "deg)");
                    }
                    if (susp_tr.sky_hit) {
                        p = ps(p, " SKY(r=");
                        p = pf2(p, susp_tr.sky_r);
                        p = ps(p, ",p=");
                        p = pf2(p, susp_tr.sky_p);
                        *p++ = ')';
                    }
                    if (susp_tr.lvl_hit) {
                        p = ps(p, " LVL(a=");
                        p = pf2(p, susp_tr.lvl_a);
                        p = ps(p, ",th=");
                        p = pf2(p, susp_tr.lvl_th);
                        p = ps(p, "deg,tr=");
                        p = pf2(p, susp_tr.lvl_tr);
                        *p++ = ')';
                    }
                    if (susp_tr.flow_a_hit || susp_tr.flow_b_hit || susp_tr.flow_bot_hit) {
                        int first_f = 1;
                        p = ps(p, " FLOW(");
                        if (susp_tr.flow_b_hit) {
                            p = ps(p, "dv=");
                            p = pf2(p, susp_tr.flow_dv);
                            first_f = 0;
                        }
                        if (susp_tr.flow_a_hit) {
                            if (!first_f) *p++ = ',';
                            p = ps(p, "fl=");
                            p = pf2(p, susp_tr.flow_floor_k);
                            first_f = 0;
                        }
                        if (susp_tr.flow_bot_hit) {
                            if (!first_f) *p++ = ',';
                            p = ps(p, "bot=1");
                            first_f = 0;
                        }
                        if (susp_tr.flow_wall) {
                            if (!first_f) *p++ = ',';
                            p = ps(p, "w=1");
                        }
                        *p++ = ')';
                    }
                    if (has_steer) {
                        p = ps(p, " STEER(s=");
                        p = pf2(p, steer_s);
                        *p++ = ')';
                    }
                    if (has_artic) {
                        p = ps(p, " ARTIC(s=");
                        p = pf2(p, artic_s);
                        *p++ = ')';
                    }
                    if (has_slip) {
                        p = ps(p, " SLIP(lat=");
                        p = pf2(p, slip_mu);
                        p = ps(p, "G,s=");
                        p = pf2(p, slip_s);
                        *p++ = ')';
                    }
                    *p = 0;
                    log_line(line);
                }
            }
        }
    }

    if (ctx) twk_truck_ctx_release(ctx);
}

TWK_HOOK_WRAP_VOID(difflock_step_hook, (void *action, float throttle, float brake, float dt),
                   (action, throttle, brake, dt))
