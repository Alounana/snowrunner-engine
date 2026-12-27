/*
 * engine_brake.c — Engine braking, aerodynamic road load, and low-range wheel speed cap
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   - Aerodynamic road-load drag (road_load_step / RoadLoad) and low-range wheel
 *     speed limiting (low_range_cap_step / WheelCap, LowRangeSlip) are inspired by
 *     and adapted from concepts in Next Gen Gameplay by andizla
 *     (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only).
 *   - Independently re-implemented and modified in SR_Engine to operate directly on
 *     live Havok rigid-body horizontal velocity and cargo-inclusive inverse mass
 *     across 60–360 Hz physics rates without baseline-learning state.
 */
#include "../tweaks_internal.h"

static volatile LONG g_eb_coast_active = 0;

void engine_brake_reset(void)
{
    g_eb_coast_active = 0;
}

void low_range_cap_step(const TruckFrameSnapshot *snap, float *out_dw)
{
    float low_mult, abs_thr, raw_max_w = 0.0f, gear_max_w, w_cap_base, w_lplus, dir, v_h = 0.0f, alpha;
    float tr_max_dw = 0.0f;
    size_t i;

    if (out_dw) *out_dw = 0.0f;
    if (!snap || snap->n_wheels < 1u) return;

    LowDiagFrame frame;
    low_finish(snap, &frame.control);
    int sample = low_diag_begin(snap, &frame);
    abs_thr = fabsf(snap->throttle);
    if ((snap->flags & 1u) == 0u || snap->handbrake != 0 || snap->brake >= 0.05f || abs_thr <= 0.05f) return;
    if (!((snap->gear == 1 && snap->is_auto == 0) || snap->gear < 0) && !(sample && frame.control.mode == 4)) return;
    if (frame.control.mode == 4 && !sample) return;

    low_mult = sr_rd_f32(snap->action, OFF_ACT_LOW_MULT);
    if (snap->gear == 1 && snap->is_auto == 0) {
        if (!isfinite(low_mult) || low_mult <= 0.0f || low_mult > 1.0f)
            low_mult = 1.0f;
        else if (low_mult < 0.05f)
            low_mult = 0.05f;
    } else {
        low_mult = 1.0f;
    }

    {
        float gp_tq = 0.0f, tmp_min = 0.0f, tmp_opt = 0.0f, tmp_max = 0.0f, tmp_up = 0.0f;
        if (get_tire_comp_gear_params((void *)snap->truck, snap->gear, &gp_tq, &tmp_min, &tmp_opt, &tmp_max, &tmp_up,
                                      NULL)) {
            if (isfinite(tmp_max) && tmp_max > 0.5f) raw_max_w = tmp_max;
        }
    }
    if (!isfinite(raw_max_w) || raw_max_w <= 0.5f) return;

    gear_max_w = (snap->gear == 1 && snap->is_auto == 0) ? (raw_max_w * low_mult) : raw_max_w;
    if (gear_max_w < 0.5f) gear_max_w = 0.5f;

    w_cap_base = g_wheel_cap * gear_max_w;
    if (snap->gear == 1 && snap->is_auto == 0 && low_mult < 0.999f)
        w_lplus = raw_max_w * g_wheel_cap;
    else if (snap->gear < 0)
        w_lplus = gear_max_w * g_wheel_cap * 1.4f;
    else
        w_lplus = w_cap_base;

    dir = (snap->gear < 0) ? -1.0f : 1.0f;

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        uintptr_t w, cbody;
        const float *lv, *c0;
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        cbody = sr_rd_ptr(w, OFF_WHEEL_CHASSIS_BODY);
        if (!ptr_ok(cbody)) continue;
        lv = twk_body_linvel(cbody);
        c0 = (const float *)(cbody + OFF_BODY_XFORM_C0);
        if (isfinite(lv[0]) && isfinite(lv[1]) && isfinite(lv[2])) {
            float v3_sq = lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2];
            if (isfinite(v3_sq) && v3_sq >= 0.0f && v3_sq < 10000.0f) {
                if (isfinite(c0[0]) && isfinite(c0[1]) && isfinite(c0[2])) {
                    float c0_sq = c0[0] * c0[0] + c0[1] * c0[1] + c0[2] * c0[2];
                    if (isfinite(c0_sq) && c0_sq > 0.5f && c0_sq < 1.5f) {
                        float v_proj = dir * (lv[0] * c0[0] + lv[1] * c0[1] + lv[2] * c0[2]) / sqrtf(c0_sq);
                        v_h = (v_proj > 0.0f) ? v_proj : 0.0f;
                        break;
                    }
                }
                v_h = sqrtf(v3_sq);
                break;
            }
        }
    }

    alpha = 1.0f - expf(-45.0f * snap->dt);
    if (!isfinite(alpha) || alpha < 0.0f) alpha = 0.0f;
    if (alpha > 0.65f) alpha = 0.65f;

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent, w, body, motion, vtable, fn_inertia, fn_impulse;
        int32_t tq_type;
        const float *axle, *angvel;
        float radius, ax_len, ax0, ax1, ax2, omega_i, abs_w;
        float w_gnd, t_close, w_slip_allow, w_cap, excess, dw, I_i, u0, u1, u2, J_mag;
        __attribute__((aligned(16))) float mat[12];
        __attribute__((aligned(16))) float imp[4];
        hk_get_inertia_fn get_inertia;
        hk_apply_imp_fn apply_imp;

        ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
        if (tq_type == 0 || (tq_type == 2 && snap->awd == 0)) continue;

        radius = sr_rd_f32(w, OFF_WHEEL_RADIUS);
        if (!isfinite(radius) || radius < 0.15f || radius > 3.0f) continue;

        body = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(body)) continue;
        motion = body + OFF_BODY_MOTION;
        vtable = *(const uintptr_t *)motion;
        if (!ptr_ok(vtable)) continue;
        fn_inertia = sr_rd_ptr(vtable, OFF_MOTION_VT_INERTIA);
        fn_impulse = sr_rd_ptr(vtable, OFF_MOTION_VT_APPLY_ANG);
        if (!ptr_ok(fn_inertia) || !ptr_ok(fn_impulse)) continue;

        axle = (const float *)(w + OFF_WHEEL_AXLE);
        angvel = twk_body_angvel(body);
        if (!isfinite(axle[0]) || !isfinite(axle[1]) || !isfinite(axle[2])) continue;
        if (!isfinite(angvel[0]) || !isfinite(angvel[1]) || !isfinite(angvel[2])) continue;

        ax_len = sqrtf(axle[0] * axle[0] + axle[1] * axle[1] + axle[2] * axle[2]);
        if (!isfinite(ax_len) || ax_len < 0.1f) continue;
        ax0 = axle[0] / ax_len;
        ax1 = axle[1] / ax_len;
        ax2 = axle[2] / ax_len;

        omega_i = angvel[0] * ax0 + angvel[1] * ax1 + angvel[2] * ax2;
        if (!isfinite(omega_i)) continue;
        abs_w = dir * omega_i;
        if (abs_w <= 0.1f && !sample) continue;

        w_gnd = v_h / radius;
        t_close = twk_smoothstep(0.75f * gear_max_w, 1.10f * gear_max_w, w_gnd);
        w_slip_allow = w_cap_base + g_low_range_slip * ((w_lplus > w_cap_base) ? (w_lplus - w_cap_base) : 0.0f);
        w_cap = w_slip_allow * (1.0f - t_close) + w_cap_base * t_close;
        float candidate = w_cap;
        if (w_gnd * 1.05f > w_cap) w_cap = w_gnd * 1.05f;

        LowWheelSample *row = NULL;
        if (sample && frame.count < 32u) {
            row = &frame.rows[frame.count++];
            *row = (LowWheelSample){ (unsigned)i, w,       radius, sr_rd_f32(w, OFF_WHEEL_MUD_DEPTH),
                                     omega_i,     omega_i, w_gnd,  candidate,
                                     w_cap,       0.0f,    0.0f };
        }
        if (frame.control.mode >= 2 || abs_w <= 0.1f) continue;

        if (abs_w <= w_cap) continue;
        excess = abs_w - w_cap;
        dw = excess * alpha;
        if (dw <= 1e-4f) continue;

        get_inertia = (hk_get_inertia_fn)fn_inertia;
        get_inertia((void *)motion, mat);
        u0 = ax0 * mat[0] + ax1 * mat[4] + ax2 * mat[8];
        u1 = ax0 * mat[1] + ax1 * mat[5] + ax2 * mat[9];
        u2 = ax0 * mat[2] + ax1 * mat[6] + ax2 * mat[10];
        I_i = ax0 * u0 + ax1 * u1 + ax2 * u2;
        if (!isfinite(I_i) || I_i <= 1e-3f || I_i >= 1e7f) continue;

        J_mag = I_i * dw;
        if (dw > tr_max_dw) tr_max_dw = dw;

        imp[0] = -dir * J_mag * ax0;
        imp[1] = -dir * J_mag * ax1;
        imp[2] = -dir * J_mag * ax2;
        imp[3] = 0.0f;
        apply_imp = (hk_apply_imp_fn)fn_impulse;
        apply_imp((void *)motion, imp);
        if (row) {
            const float *post = twk_body_angvel(body);
            row->after = post[0] * ax0 + post[1] * ax1 + post[2] * ax2;
            row->dw = dw;
            row->impulse = J_mag;
        }
    }
    if (sample) low_diag_emit(snap, &frame, low_mult, raw_max_w, w_cap_base, v_h);

    if (out_dw) *out_dw = tr_max_dw;
}

void engine_brake_step(TruckContext *ctx, const TruckFrameSnapshot *snap, float *out_dw)
{
    float low_mult, abs_thr;
    float max_w = 12.0f, tmp_tq = 0.0f, dir, gear_ratio_norm, ret_boost;
    float t_coast, t_over_thr, tq_scale, eng_health, base_eng_tq;
    float T_drive_total, T_ret_total, w_pedal, T_jake_base, T_ret_base;
    float tr_max_dw = 0.0f;
    float coast_s = 0.0f, coast_grace = 1.0f;
    size_t n_driven = 0, i;
    int has_gear_tq = 0, reset_coast;
    float eb_cap_gnd, eb_cap_air;

    if (out_dw) *out_dw = 0.0f;
    if (!ctx || !snap) return;
    if ((snap->flags & 0x201u) != 0x201u || snap->is_trailer != 0u) return;

    low_mult = sr_rd_f32(snap->action, OFF_ACT_LOW_MULT);
    abs_thr = fabsf(snap->throttle);

    reset_coast = (snap->handbrake != 0 || snap->gear == 0 || abs_thr >= 0.15f);
    if (!(reset_coast && __atomic_load_n(&g_eb_coast_active, __ATOMIC_ACQUIRE) == 0 && ctx->eb_coast.coast_s <= 0.0f)) {
        ULONGLONG now_ms = snap->now_ms;
        if (reset_coast) {
            ctx->eb_coast.coast_s = 0.0f;
            ctx->eb_coast.last_ms = now_ms;
        } else {
            if (ctx->eb_coast.last_ms == 0ULL || now_ms < ctx->eb_coast.last_ms ||
                (now_ms - ctx->eb_coast.last_ms) > 400ULL) {
                ctx->eb_coast.coast_s = 0.0f;
            }
            ctx->eb_coast.coast_s += snap->dt;
            if (ctx->eb_coast.coast_s > 10.0f) ctx->eb_coast.coast_s = 10.0f;
            ctx->eb_coast.last_ms = now_ms;
            coast_s = ctx->eb_coast.coast_s;
            if (coast_s > 0.0f) __atomic_store_n(&g_eb_coast_active, 1, __ATOMIC_RELEASE);
        }
    }

    if (snap->handbrake != 0 || snap->gear == 0 || abs_thr >= 0.50f || snap->n_wheels < 1u) return;
    if (g_eng_brake_strength <= 0.001f && g_retarder_strength <= 0.001f) return;

    coast_grace = (snap->brake >= 0.05f) ? 1.0f : twk_smoothstep(0.28f, 0.65f, coast_s);
    t_coast = (1.0f - twk_smoothstep(0.0f, 0.15f, abs_thr)) * coast_grace;
    t_over_thr = 1.0f - twk_smoothstep(0.0f, 0.50f, abs_thr);

    {
        float gp_tq = 0.0f, tmp_min = 0.0f, tmp_opt = 0.0f, tmp_max = 0.0f, tmp_up = 0.0f;
        if (get_tire_comp_gear_params((void *)snap->truck, snap->gear, &gp_tq, &tmp_min, &tmp_opt, &tmp_max, &tmp_up,
                                      NULL)) {
            if (isfinite(tmp_max) && tmp_max > 0.5f) max_w = tmp_max;
            if (isfinite(gp_tq) && gp_tq > 0.0f) tmp_tq = gp_tq;
        }
    }
    if (snap->gear == 1 && snap->is_auto == 0 && isfinite(low_mult) && low_mult > 0.0f && low_mult < 0.999f) {
        float lm = (low_mult < 0.05f) ? 0.05f : low_mult;
        float low_tq_mult = powf(1.0f / lm, 0.75f);
        if (low_tq_mult < 1.0f) low_tq_mult = 1.0f;
        if (low_tq_mult > 2.5f) low_tq_mult = 2.5f;
        max_w *= lm;
        tmp_tq *= low_tq_mult;
    }
    if (max_w < 2.0f) max_w = 2.0f;

    tq_scale = sr_rd_f32(snap->action, OFF_ACT_TQ_SCALE);
    if (!isfinite(tq_scale) || tq_scale <= 0.01f || tq_scale > 20.0f) tq_scale = 1.0f;
    eng_health = sr_rd_f32(snap->action, OFF_ACT_ENG_HEALTH);
    if (!isfinite(eng_health)) eng_health = 1.0f;
    if (eng_health < 0.0f) eng_health = 0.0f;
    if (eng_health > 1.5f) eng_health = 1.5f;
    if (eng_health <= 0.001f) return;
    has_gear_tq = (tmp_tq > 1.0f);
    base_eng_tq = sr_rd_f32(snap->action, OFF_ACT_BASE_TQ);
    if (!isfinite(base_eng_tq) || base_eng_tq <= 1.0f || base_eng_tq > 1e7f) base_eng_tq = tmp_tq;

    T_drive_total = tq_scale * eng_health * tmp_tq;
    T_ret_total = tq_scale * eng_health * base_eng_tq;
    w_pedal = max_w * (0.15f + 0.85f * abs_thr);

    dir = (snap->gear < 0) ? -1.0f : 1.0f;
    gear_ratio_norm = twk_clampf(12.0f / max_w, 0.4f, 4.0f);
    ret_boost = (snap->brake > 0.05f) ? 3.5f : 1.0f;

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        uintptr_t w;
        int32_t tq_type;
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
        if (tq_type == 0 || (tq_type == 2 && snap->awd == 0)) continue;
        n_driven++;
    }
    if (n_driven == 0) return;

    eb_cap_gnd = twk_clampf(1.0f - expf(-113.83f * snap->dt), 0.0f, 0.95f);
    eb_cap_air = twk_clampf(1.0f - expf(-25.85f * snap->dt), 0.0f, 0.95f);
    T_jake_base = has_gear_tq ? (T_drive_total / (float)n_driven) : 0.0f;
    T_ret_base = (T_ret_total > 0.0f) ? (T_ret_total / (float)n_driven) : 0.0f;

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent, w, body, motion, vtable, fn_inertia, fn_impulse;
        int32_t tq_type;
        unsigned char grounded, ice, ignore_ice;
        const float *axle, *angvel;
        float I_i, omega_i, u0, u1, u2, abs_w, rpm_frac, t_overrun, engage;
        float ax_len, ax0, ax1, ax2, radius, abs_scale, J_mag, cap_frac, J_cap;
        __attribute__((aligned(16))) float mat[12];
        __attribute__((aligned(16))) float imp[4];
        hk_get_inertia_fn get_inertia;
        hk_apply_imp_fn apply_imp;

        ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
        if (tq_type == 0 || (tq_type == 2 && snap->awd == 0)) continue;
        body = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(body)) continue;
        motion = body + OFF_BODY_MOTION;
        vtable = *(const uintptr_t *)motion;
        if (!ptr_ok(vtable)) continue;
        fn_inertia = sr_rd_ptr(vtable, OFF_MOTION_VT_INERTIA);
        fn_impulse = sr_rd_ptr(vtable, OFF_MOTION_VT_APPLY_ANG);
        if (!ptr_ok(fn_inertia) || !ptr_ok(fn_impulse)) continue;

        axle = (const float *)(w + OFF_WHEEL_AXLE);
        angvel = twk_body_angvel(body);
        if (!isfinite(axle[0]) || !isfinite(axle[1]) || !isfinite(axle[2])) continue;
        if (!isfinite(angvel[0]) || !isfinite(angvel[1]) || !isfinite(angvel[2])) continue;

        ax_len = sqrtf(axle[0] * axle[0] + axle[1] * axle[1] + axle[2] * axle[2]);
        if (!isfinite(ax_len) || ax_len < 0.1f) continue;
        ax0 = axle[0] / ax_len;
        ax1 = axle[1] / ax_len;
        ax2 = axle[2] / ax_len;

        omega_i = angvel[0] * ax0 + angvel[1] * ax1 + angvel[2] * ax2;
        if (!isfinite(omega_i)) continue;
        abs_w = dir * omega_i;
        if (abs_w <= 0.3f) continue;

        t_overrun = (t_over_thr > 0.001f) ? (twk_smoothstep(0.5f, 2.5f, abs_w - w_pedal) * t_over_thr) : 0.0f;
        engage = (t_coast > t_overrun) ? t_coast : t_overrun;
        if (engage <= 0.001f) continue;

        get_inertia = (hk_get_inertia_fn)fn_inertia;
        get_inertia((void *)motion, mat);
        u0 = ax0 * mat[0] + ax1 * mat[4] + ax2 * mat[8];
        u1 = ax0 * mat[1] + ax1 * mat[5] + ax2 * mat[9];
        u2 = ax0 * mat[2] + ax1 * mat[6] + ax2 * mat[10];
        I_i = ax0 * u0 + ax1 * u1 + ax2 * u2;
        if (!isfinite(I_i) || I_i <= 1e-3f || I_i >= 1e7f) continue;

        rpm_frac = twk_clampf(abs_w / max_w, 0.0f, 1.5f);

        if (has_gear_tq) {
            float w_ret = (abs_w > 25.0f) ? 25.0f : abs_w;
            float T_jake = T_jake_base * 0.024f * g_eng_brake_strength * (0.25f + 0.75f * rpm_frac);
            float T_ret = T_ret_base * 0.015f * g_retarder_strength * ret_boost * (w_ret / 15.0f) * (w_ret / 15.0f);
            J_mag = (T_jake + T_ret) * engage * snap->dt;
        } else {
            float w_ret = (abs_w > 25.0f) ? 25.0f : abs_w;
            float decel_jake = 0.45f * g_eng_brake_strength * gear_ratio_norm * (0.25f + 0.75f * rpm_frac);
            float decel_ret = 0.45f * g_retarder_strength * ret_boost * (w_ret / 15.0f) * (w_ret / 15.0f);
            J_mag = I_i * eng_health * (decel_jake + decel_ret) * engage * snap->dt;
        }

        grounded = sr_rd_u8(w, OFF_WHEEL_GROUNDED);
        radius = sr_rd_f32(w, OFF_WHEEL_RADIUS);
        ice = sr_rd_u8(w, OFF_WHEEL_ON_ICE);
        ignore_ice = sr_rd_u8(w, OFF_WHEEL_IGNORE_ICE);

        abs_scale = 1.0f;
        if (grounded != 0 && isfinite(radius) && radius >= 0.15f && radius <= 3.0f) {
            const float *linvel = twk_body_linvel(body);
            if (isfinite(linvel[0]) && isfinite(linvel[1]) && isfinite(linvel[2])) {
                float v_wheel = sqrtf(linvel[0] * linvel[0] + linvel[1] * linvel[1] + linvel[2] * linvel[2]);
                if (v_wheel > 1.5f) {
                    float ratio = (abs_w * radius) / v_wheel;
                    if (ratio < 0.90f) abs_scale = 0.08f + 0.92f * twk_smoothstep(0.72f, 0.90f, ratio);
                }
            }
        }
        if (ice != 0 && ignore_ice == 0) abs_scale *= 0.35f;
        J_mag *= abs_scale;

        cap_frac = (grounded != 0) ? eb_cap_gnd : eb_cap_air;
        J_cap = I_i * (abs_w - 0.3f) * cap_frac;
        if (J_mag > J_cap) J_mag = J_cap;
        if (J_mag <= 1e-4f) continue;

        {
            float dw_eb = J_mag / I_i;
            if (dw_eb > tr_max_dw) tr_max_dw = dw_eb;
        }
        imp[0] = -dir * J_mag * ax0;
        imp[1] = -dir * J_mag * ax1;
        imp[2] = -dir * J_mag * ax2;
        imp[3] = 0.0f;
        apply_imp = (hk_apply_imp_fn)fn_impulse;
        apply_imp((void *)motion, imp);
    }
    if (out_dw) *out_dw = tr_max_dw;
}

/* Aerodynamic road-load drag (inspired by andizla / Next Gen Gameplay, GPL-3.0-only;
 * re-implemented in SR_Engine using direct rigid-body velocity and cargo-inclusive mass). */
void road_load_step(const TruckFrameSnapshot *snap, float *out_decel)
{
    size_t i, n_bodies = 0;
    uintptr_t bodies[8];
    float masses[8], vxs[8], vzs[8];
    float m_total = 0.0f, sum_mvx = 0.0f, sum_mvz = 0.0f;
    float vx_avg, vz_avg, v_h, cda, decel, dv;

    if (out_decel) *out_decel = 0.0f;
    if (!snap || g_road_load_strength <= 0.001f || snap->n_wheels < 1u) return;

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        uintptr_t w, cbody;
        float inv_m, m_b;
        const float *lv;
        size_t j;
        int seen = 0;
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        cbody = sr_rd_ptr(w, OFF_WHEEL_CHASSIS_BODY);
        if (!ptr_ok(cbody)) continue;
        for (j = 0; j < n_bodies; j++) {
            if (bodies[j] == cbody) {
                seen = 1;
                break;
            }
        }
        if (seen) continue;
        if (n_bodies >= 8) break;
        inv_m = twk_body_inv_mass(cbody);
        if (!isfinite(inv_m) || inv_m <= 1e-7f || inv_m >= 0.1f) continue;
        lv = twk_body_linvel(cbody);
        if (!isfinite(lv[0]) || !isfinite(lv[2])) continue;
        m_b = 1.0f / inv_m;
        bodies[n_bodies] = cbody;
        masses[n_bodies] = m_b;
        vxs[n_bodies] = lv[0];
        vzs[n_bodies] = lv[2];
        n_bodies++;
        m_total += m_b;
        sum_mvx += m_b * lv[0];
        sum_mvz += m_b * lv[2];
    }

    if (n_bodies == 0 || m_total < 100.0f) return;

    vx_avg = sum_mvx / m_total;
    vz_avg = sum_mvz / m_total;
    v_h = sqrtf(vx_avg * vx_avg + vz_avg * vz_avg);
    if (!isfinite(v_h) || v_h < 2.0f || v_h > 80.0f) return;

    if (g_road_load_cda > 0.01f)
        cda = g_road_load_cda;
    else if (m_total <= 3500.0f)
        cda = 1.1f;
    else if (m_total <= 10000.0f)
        cda = 1.1f + (m_total - 3500.0f) * ((3.5f - 1.1f) / (10000.0f - 3500.0f));
    else if (m_total <= 20000.0f)
        cda = 3.5f + (m_total - 10000.0f) * ((6.0f - 3.5f) / (20000.0f - 10000.0f));
    else
        cda = 6.0f;

    decel = twk_math_road_load_accel(v_h, m_total, cda * g_road_load_strength, 1.225f, 0.0f, 0.0f);
    if (snap->is_trailer != 0u && ptr_ok(sr_rd_ptr(snap->truck, 0x7D0u))) {
        decel *= 0.25f;
    }
    dv = decel * snap->dt;
    /* Compare acceleration, not a per-step delta that shrinks at higher Hz. */
    if (!isfinite(dv) || dv <= 0.f || decel <= 60.f * 1e-6f) return;
    if (dv > 0.15f * v_h) dv = 0.15f * v_h;

    for (i = 0; i < n_bodies; i++) {
        uintptr_t b = bodies[i];
        uintptr_t motion = b + OFF_BODY_MOTION;
        uintptr_t vtable = *(const uintptr_t *)motion;
        uintptr_t fn_lin;
        float vx_b = vxs[i], vz_b = vzs[i];
        float v_b = sqrtf(vx_b * vx_b + vz_b * vz_b);
        float imp_mag;
        __attribute__((aligned(16))) float imp[4];
        hk_apply_imp_fn apply_lin;
        if (v_b <= 0.5f || !ptr_ok(vtable)) continue;
        fn_lin = sr_rd_ptr(vtable, OFF_MOTION_VT_APPLY_LIN);
        if (!ptr_ok(fn_lin)) continue;
        imp_mag = masses[i] * dv;
        imp[0] = -imp_mag * (vx_b / v_b);
        imp[1] = 0.0f;
        imp[2] = -imp_mag * (vz_b / v_b);
        imp[3] = 0.0f;
        apply_lin = (hk_apply_imp_fn)fn_lin;
        apply_lin((void *)motion, imp);
    }

    if (out_decel) *out_decel = dv / snap->dt;
}
