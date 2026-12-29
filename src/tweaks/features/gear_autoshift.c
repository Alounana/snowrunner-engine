#include "../tweaks_internal.h"

static volatile LONG g_hgear_nonzero_lug = 0;

static uint32_t g_awd_epoch;

/* Called after detaching the step hook. Invalidate conditions, not driver intent. */
void twk_end_sampling(void)
{
    shift_control_reset();
    __atomic_store_n(&g_phys_tick_ms, 0ULL, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_awd_epoch, 1u, __ATOMIC_RELEASE);
    InterlockedExchange(&g_auto_awd_ui_sync_pending, 0);
}

void gear_autoshift_reset(void)
{
    g_hgear_nonzero_lug = 0;
}

/* ------------------------------------------------------------------ */
/* High-gear (H) anti-stall auto-downshift to Auto 1st gear           */
/* ------------------------------------------------------------------ */
static float hgear_update_timer(TruckContext *ctx, ULONGLONG now_ms, float dt, int mode)
{
    float cur;
    if (!ctx) return 0.0f;
    if (mode == 1 && __atomic_load_n(&g_hgear_nonzero_lug, __ATOMIC_ACQUIRE) == 0 && ctx->hgear.lug_time <= 0.0f) {
        return 0.0f;
    }
    spin_lock_acquire(&ctx->lock);
    if (ctx->hgear.last_ms != 0ULL && (now_ms < ctx->hgear.last_ms || (now_ms - ctx->hgear.last_ms) > 5000ULL)) {
        ctx->hgear.lug_time = 0.0f;
        ctx->hgear.clear_vanilla = 0;
    }
    if (mode == 1) {
        ctx->hgear.lug_time = 0.0f;
    } else if (mode == 2) {
        ctx->hgear.lug_time -= dt * 0.5f;
        if (ctx->hgear.lug_time < 0.0f) ctx->hgear.lug_time = 0.0f;
    } else {
        ctx->hgear.lug_time += dt;
        ctx->hgear.clear_vanilla = 0;
    }
    ctx->hgear.last_ms = now_ms;
    cur = ctx->hgear.lug_time;
    if (cur > 0.0f) {
        __atomic_store_n(&g_hgear_nonzero_lug, 1, __ATOMIC_RELEASE);
    }
    spin_lock_release(&ctx->lock);
    return cur;
}

static void hgear_mark_cleared(TruckContext *ctx, ULONGLONG now_ms)
{
    if (!ctx) return;
    spin_lock_acquire(&ctx->lock);
    ctx->hgear.last_ms = now_ms;
    ctx->hgear.lug_time = 0.0f;
    ctx->hgear.clear_vanilla = 1;
    spin_lock_release(&ctx->lock);
}

static float hgear_stall_blend_hook_impl(void *truck, float vanilla_t)
{
    float dmg_flag = 0.0f;
    uintptr_t tp = (uintptr_t)truck;
    ULONGLONG now_ms;
    int is_h_gear = 0;
    TruckContext *ctx;

    if (!isfinite(vanilla_t) || vanilla_t < 0.0f) vanilla_t = 0.0f;

    if (!ptr_ok(tp) || twk_truck_is_remote(tp) != 0u) return (vanilla_t > 1.3999f) ? -1.0f : vanilla_t;

    if (g_dmg_stall_flag_ptr) {
        float df = *g_dmg_stall_flag_ptr;
        if (isfinite(df)) dmg_flag = df;
    }
    if (dmg_flag > 0.0f) return (vanilla_t > 1.3999f) ? -1.0f : vanilla_t;

    {
        uintptr_t act = twk_truck_action(tp);
        if (ptr_ok(act)) {
            unsigned char is_auto = sr_rd_u8(act, OFF_ACT_IS_AUTO);
            int32_t gear = twk_act_gear(act);
            uintptr_t gears_beg = sr_rd_ptr(act, OFF_ACT_GEARS_BEG);
            uintptr_t gears_end = sr_rd_ptr(act, OFF_ACT_GEARS_END);
            if (ptr_ok(gears_beg) && ptr_ok(gears_end) && gears_end > gears_beg &&
                ((gears_end - gears_beg) & 3u) == 0u) {
                int n_gears = (int)((gears_end - gears_beg) >> 2);
                if (n_gears >= 3 && is_auto == 0 && gear == n_gears - 1) is_h_gear = 1;
            }
        }
    }

    now_ms = phys_now_ms();
    ctx = twk_truck_ctx_acquire(tp, 0u, 0u, 0ULL, 0);
    if (ctx) {
        int cleared = 0;
        spin_lock_acquire(&ctx->lock);
        if (ctx->hgear.last_ms == 0ULL || now_ms < ctx->hgear.last_ms || (now_ms - ctx->hgear.last_ms) > 5000ULL) {
            ctx->hgear.lug_time = 0.0f;
            ctx->hgear.clear_vanilla = 0;
        } else if (ctx->hgear.clear_vanilla != 0) {
            ctx->hgear.clear_vanilla = 0;
            ctx->hgear.lug_time = 0.0f;
            cleared = 1;
        } else if (is_h_gear && ctx->hgear.lug_time > 0.0f && g_hgear_delay > 0.05f) {
            float h_t = (ctx->hgear.lug_time / g_hgear_delay) * 1.40f;
            if (h_t > 1.40f) h_t = 1.40f;
            if (h_t > vanilla_t) vanilla_t = h_t;
        }
        spin_lock_release(&ctx->lock);
        twk_truck_ctx_release(ctx);
        if (cleared) return 0.0f;
    }

    if (!is_h_gear) return (vanilla_t > 1.3999f) ? -1.0f : vanilla_t;

    if (vanilla_t > 1.40f) vanilla_t = 1.40f;
    return vanilla_t;
}

TWK_HOOK_WRAP(float, hgear_stall_blend_hook, (void *truck, float vanilla_t), (truck, vanilla_t))

void high_gear_downshift_step(TruckContext *ctx, const TruckFrameSnapshot *snap)
{
    unsigned char *act;
    unsigned char prev_auto;
    uintptr_t gears_beg, gears_end;
    int n_gears;
    size_t i, n_driven = 0;
    float w_min = 1e30f, w_max = -1e30f, sum_w = 0.0f, w_mid, w_avg, w_eff;
    float min_w = 0.35f, q_min_w = 0.0f, q_opt_w = 0.0f, thresh, lug_t;

    if (!ctx || !snap || !g_set_gear_fn) return;
    if ((snap->flags & 0x201u) != 0x201u || snap->is_trailer != 0u) return;

    act = (unsigned char *)snap->action;
    gears_beg = sr_rd_ptr(snap->action, OFF_ACT_GEARS_BEG);
    gears_end = sr_rd_ptr(snap->action, OFF_ACT_GEARS_END);

    if (!ptr_ok(gears_beg) || !ptr_ok(gears_end) || gears_end <= gears_beg || ((gears_end - gears_beg) & 3u) != 0u) {
        hgear_update_timer(ctx, snap->now_ms, 0.0f, 1);
        return;
    }
    n_gears = (int)((gears_end - gears_beg) >> 2);
    if (n_gears < 3 || snap->is_auto != 0 || snap->gear != n_gears - 1) {
        hgear_update_timer(ctx, snap->now_ms, 0.0f, 1);
        return;
    }

    if (snap->handbrake != 0 || snap->throttle <= 0.20f || snap->brake > 0.05f || snap->n_wheels == 0u) {
        hgear_update_timer(ctx, snap->now_ms, 0.0f, 1);
        return;
    }

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        uintptr_t w;
        int32_t tq_type;
        float w_i;
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
        if (tq_type == 0 || (tq_type == 2 && snap->awd == 0)) continue;
        w_i = sr_rd_f32(w, OFF_WHEEL_ANGVEL);
        if (!isfinite(w_i)) continue;
        if (w_i < 0.0f) w_i = 0.0f;
        if (w_i < w_min) w_min = w_i;
        if (w_i > w_max) w_max = w_i;
        sum_w += w_i;
        n_driven++;
    }
    if (n_driven == 0) {
        hgear_update_timer(ctx, snap->now_ms, 0.0f, 1);
        return;
    }

    w_mid = 0.5f * (w_min + w_max);
    w_avg = sum_w / (float)n_driven;
    w_eff = fminf(w_mid, w_avg);
    if (get_tire_comp_gear_params((void *)snap->truck, snap->gear, NULL, &q_min_w, &q_opt_w, NULL, NULL, NULL) &&
        isfinite(q_min_w) && q_min_w > 0.05f && q_min_w < 5.0f) {
        min_w = q_min_w;
    }
    thresh = min_w + g_hgear_margin;
    if (isfinite(q_opt_w) && q_opt_w > 0.5f && q_opt_w < 30.0f) {
        float opt_thresh = q_opt_w * 0.25f;
        if (opt_thresh > thresh) thresh = opt_thresh;
    }
    if (w_eff > thresh * 1.5f) {
        hgear_update_timer(ctx, snap->now_ms, 0.0f, 1);
        return;
    }
    if (w_eff > thresh) {
        hgear_update_timer(ctx, snap->now_ms, snap->dt, 2);
        return;
    }

    lug_t = hgear_update_timer(ctx, snap->now_ms, snap->dt, 0);
    if (lug_t < g_hgear_delay) return;

    hgear_update_timer(ctx, snap->now_ms, 0.0f, 1);
    prev_auto = act[OFF_ACT_IS_AUTO];
    act[OFF_ACT_IS_AUTO] = 1;
    if (!((set_gear_fn)(void *)g_set_gear_fn)((void *)snap->truck, 1)) {
        act[OFF_ACT_IS_AUTO] = prev_auto;
        return;
    }
    hgear_mark_cleared(ctx, snap->now_ms);
    if (g_on[G_SMART_SHIFT]) shift_leave_auto(ctx, NULL); /* Forced A1 already supplies its own cut. */
    *(float *)(act + 0xDC) = 0.0f;
    *(int32_t *)(act + 0xE0) = 1;
    *(float *)(act + 0xD8) = *(const float *)(act + 0xC0);
    if (act[OFF_ACT_DIFFLOCK] != 0 && sr_rd_i32(snap->truck, OFF_TRUCK_DIFF_TYPE) == 0) act[OFF_ACT_DIFFLOCK] = 0;

    if (g_force_gear_reset_fn && g_ssl_vm_exec) {
        ULONGLONG now;
        spin_lock_acquire(&g_hgear_ui_lock);
        now = GetTickCount64();
        g_hgear_sync_truck = snap->truck;
        g_hgear_ui_sync_ms = now;
        g_hgear_sync_alive_ms = now;
        spin_lock_release(&g_hgear_ui_lock);
        InterlockedExchange(&g_hgear_ui_sync_pending, 1);
        ((force_gear_reset_fn)(void *)g_force_gear_reset_fn)((void *)snap->truck);
    }

    if (g_event_log) {
        LONG idx = InterlockedIncrement(&g_hgear_log_count) - 1;
        if (idx < 16) {
            char line[160], *p = line;
            p = ps(p, "[HgearDownshift] #");
            p = pu(p, (unsigned int)(idx + 1));
            p = ps(p, " -> Auto 1 (w_eff=");
            p = pf2(p, w_eff);
            p = ps(p, " <= thresh=");
            p = pf2(p, thresh);
            p = ps(p, ")");
            *p = 0;
            log_line(line);
        }
    }
}

void auto_awd_step(TruckContext *ctx, TruckFrameSnapshot *snap)
{
    unsigned char *act;
    unsigned char cur_awd;
    size_t i, n_rear = 0, n_front = 0, n_grounded = 0, n_asphalt = 0;
    float dir, sum_rear = 0.0f, sum_front = 0.0f, w_rear_avg, w_front_avg;
    float max_mud = 0.0f, max_water = 0.0f, fwd_y = 0.0f;
    int on_ice_no_chain = 0, got_fwd_y = 0, steep_climb = 0, on_dirt_road = 0;
    int need_awd = 0, safe_disengage = 0, log_event = 0;

    if (!ctx || !snap) return;
    if (g_in_awd_ssl_call) return;
    if (!snap->is_player || snap->is_trailer != 0u) return;
    if (snap->n_wheels < 2u) return;

    act = (unsigned char *)snap->action;
    dir = (snap->gear < 0) ? -1.0f : 1.0f;

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        uintptr_t w, chassis;
        int32_t tq_type;
        float w_fwd, mud, water;
        unsigned char ice, ignore_ice, grounded, asphalt;

        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;

        tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
        w_fwd = dir * sr_rd_f32(w, OFF_WHEEL_ANGVEL);
        if (!isfinite(w_fwd)) w_fwd = 0.0f;
        if (tq_type == 1) {
            sum_rear += (w_fwd > 0.0f) ? w_fwd : 0.0f;
            n_rear++;
        } else if (tq_type == 2) {
            sum_front += (w_fwd > 0.0f) ? w_fwd : 0.0f;
            n_front++;
        }

        mud = sr_rd_f32(w, OFF_WHEEL_MUD_DEPTH);
        water = sr_rd_f32(w, OFF_WHEEL_WATER_DEPTH);
        if (isfinite(mud) && mud > max_mud) max_mud = mud;
        if (isfinite(water) && water > max_water) max_water = water;
        ice = sr_rd_u8(w, OFF_WHEEL_ON_ICE);
        ignore_ice = sr_rd_u8(w, OFF_WHEEL_IGNORE_ICE);
        if (ice != 0 && ignore_ice == 0) on_ice_no_chain = 1;

        grounded = sr_rd_u8(w, OFF_WHEEL_GROUNDED);
        asphalt = sr_rd_u8(w, 0x1C8u);
        if (grounded != 0) {
            n_grounded++;
            if (asphalt != 0) n_asphalt++;
        }

        if (!got_fwd_y) {
            chassis = sr_rd_ptr(w, OFF_WHEEL_CHASSIS_BODY);
            if (ptr_ok(chassis)) {
                float fy = sr_rd_f32(chassis, 0x174u);
                if (isfinite(fy)) {
                    fwd_y = fy;
                    got_fwd_y = 1;
                }
            }
        }
    }

    if (n_rear == 0 || n_front == 0) return;

    w_rear_avg = sum_rear / (float)n_rear;
    w_front_avg = sum_front / (float)n_front;
    {
        float abs_thr = fabsf(snap->throttle);
        int on_asphalt_road = (n_grounded > 0 && n_asphalt * 2 >= n_grounded);
        float off_mud = fminf(g_auto_awd_mud_depth * 0.75f, g_auto_awd_mud_depth - 0.005f);
        int surface_clear, in_hazard_zone, terrain_need, slip_need, can_drive, in_low_or_rev;
        ULONGLONG now_ms;
        TwkAutoAwdState *st = &ctx->auto_awd;

        unsigned char mask = (unsigned char)(g_auto_awd_dirt_road | (g_auto_awd_slope << 1) | (g_auto_awd_ice << 2) |
                                             (g_auto_awd_mud << 3) | (g_auto_awd_water << 4) | (g_auto_awd_slip << 5));
        if (st->trigger_mask != mask) {
            st->trigger_mask = mask;
            st->engage_t = st->disengage_t = st->reengage_cd = 0;
        }
        if (!g_auto_awd_ice) on_ice_no_chain = 0;
        if (!g_auto_awd_water) max_water = 0;
        if (!g_auto_awd_mud) max_mud = 0;
        steep_climb = g_auto_awd_slope && got_fwd_y && (dir * fwd_y) > g_auto_awd_slope_y &&
                      abs_thr > g_auto_awd_slope_throttle && w_rear_avg < g_auto_awd_slope_wheel_speed;
        on_dirt_road = (g_auto_awd_dirt_road != 0 && n_grounded > 0 && n_asphalt == 0);
        if (off_mud < 0.01f) off_mud = 0.01f;
        surface_clear = g_auto_awd_dirt_road ? (on_asphalt_road && max_mud < 0.03f) : (max_mud < off_mud);
        in_hazard_zone = (max_mud >= g_auto_awd_mud_depth) || (max_water >= g_auto_awd_water_depth) ||
                         on_ice_no_chain || on_dirt_road;
        terrain_need = in_hazard_zone || steep_climb;
        slip_need = g_auto_awd_slip && (w_rear_avg > 1.0f && (w_rear_avg - w_front_avg) > g_auto_awd_slip_thresh);
        can_drive = (snap->handbrake == 0 && snap->gear != 0 && (snap->flags & 1u) != 0u && abs_thr > 0.05f);
        in_low_or_rev = (snap->gear < 0) || (snap->is_auto == 0 && snap->gear == 1);

        need_awd = can_drive && (terrain_need || slip_need);
        safe_disengage = (snap->handbrake == 0 && snap->gear != 0 && (snap->flags & 1u) != 0u && surface_clear &&
                          max_water < 0.05f && !on_ice_no_chain && !in_low_or_rev && snap->difflock == 0 &&
                          (!g_auto_awd_slip || (w_rear_avg - w_front_avg) < 0.8f));

        now_ms = GetTickCount64();
        if (g_in_awd_ssl_call) return;
        cur_awd = act[OFF_ACT_AWD];

        uint32_t epoch = __atomic_load_n(&g_awd_epoch, __ATOMIC_ACQUIRE);
        if (st->epoch != epoch || (st->last_ms && (now_ms < st->last_ms || now_ms - st->last_ms > 5000ULL))) {
            st->epoch = epoch;
            st->engage_t = 0.0f;
            st->disengage_t = 0.0f;
            /* Manual cooldown counts observed physics time, including after a pause. */
            st->reengage_cd = 0.0f;
        }
        st->last_ms = now_ms;

        if (!st->inited) {
            st->inited = 1;
            st->last_awd = cur_awd;
        } else if (cur_awd != st->last_awd) {
            st->engage_t = 0.0f;
            st->disengage_t = 0.0f;
            st->manual_cd = g_auto_awd_manual_cooldown;
            st->reengage_cd = 0.0f;
            st->last_awd = cur_awd;
            return;
        }
        if (st->manual_cd > 0.0f) {
            st->manual_cd -= snap->dt;
            if (st->manual_cd < 0.0f) st->manual_cd = 0.0f;
            st->last_awd = cur_awd;
            return;
        }
        if (!mask) return;
        if (st->reengage_cd > 0.0f) {
            st->reengage_cd -= snap->dt;
            if (st->reengage_cd < 0.0f) st->reengage_cd = 0.0f;
        }

        if (cur_awd == 0) {
            int eff_need = can_drive && (terrain_need || (slip_need && st->reengage_cd <= 0.0f));
            if (eff_need) {
                st->engage_t += snap->dt;
                st->disengage_t = 0.0f;
                if (st->engage_t >= g_auto_awd_engage_delay) {
                    act[OFF_ACT_AWD] = 1;
                    snap->awd = 1;
                    st->last_awd = 1;
                    st->engage_t = 0.0f;
                    log_event = 1;
                }
            } else if (in_hazard_zone && snap->handbrake == 0 && snap->gear != 0) {
                /* Pause zone timer while lifting throttle inside mud/water/ice/dirt. */
            } else {
                st->engage_t -= snap->dt * 2.0f;
                if (st->engage_t < 0.0f) st->engage_t = 0.0f;
            }
        } else {
            if (safe_disengage && !need_awd) {
                st->disengage_t += snap->dt;
                st->engage_t = 0.0f;
                if (st->disengage_t >= g_auto_awd_disengage_delay) {
                    act[OFF_ACT_AWD] = 0;
                    snap->awd = 0;
                    st->last_awd = 0;
                    st->disengage_t = 0.0f;
                    st->reengage_cd = 2.0f;
                    log_event = 2;
                }
            } else if (need_awd || !surface_clear || max_water >= 0.05f || on_ice_no_chain || in_low_or_rev ||
                       snap->difflock != 0) {
                st->disengage_t = 0.0f;
            } else {
                st->disengage_t -= snap->dt * 2.0f;
                if (st->disengage_t < 0.0f) st->disengage_t = 0.0f;
            }
        }
        if (log_event != 0 && g_ssl_push_frame && g_ssl_pop_frame && g_ssl_vm_exec && snap->is_player) {
            spin_lock_acquire(&g_auto_awd_ui_lock);
            if (!g_in_awd_ssl_call) {
                g_auto_awd_sync_truck = snap->truck;
                g_auto_awd_sync_action = snap->action;
                g_auto_awd_sync_want = (log_event == 1) ? 1 : 0;
                g_auto_awd_sync_ms = GetTickCount64();
                g_auto_awd_sync_gen++;
                InterlockedExchange(&g_auto_awd_ui_sync_pending, 1);
            }
            spin_lock_release(&g_auto_awd_ui_lock);
        }
    }

    if (g_event_log && log_event && g_auto_awd_log_count < 16) {
        LONG idx = InterlockedIncrement(&g_auto_awd_log_count) - 1;
        if (idx < 16) {
            char line[192], *p = line;
            p = ps(p, "[AutoAWD] #");
            p = pu(p, (unsigned int)(idx + 1));
            p = ps(p, log_event == 1 ? ": ON (slip=" : ": OFF (slip=");
            p = pf2(p, w_rear_avg - w_front_avg);
            p = ps(p, " mud=");
            p = pf2(p, max_mud);
            p = ps(p, " water=");
            p = pf2(p, max_water);
            p = ps(p, " dirt=");
            p = pu(p, (unsigned int)(n_grounded > 0 && n_asphalt == 0 ? 1 : 0));
            p = ps(p, ")");
            *p = 0;
            log_line(line);
        }
    }
}
