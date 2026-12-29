/*
 * physics_math.c — Pure-math suspension, drivetrain, steering & road-load kernels
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   - Suspension damper velocity curves (twk_math_damper_side_gain / twk_math_damper_gain),
 *     progressive spring area integrals (twk_math_spring_curve_area), travel damping zones
 *     (twk_math_zone_factor), torque-converter multiplication (twk_math_tc_ratio), and
 *     road-load drag math (twk_math_road_load_accel) are inspired by and adapted from
 *     Next Gen Gameplay by andizla
 *     (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only).
 *   - Modified in SR_Engine to split compression/rebound curves, add smooth zero-crossing
 *     blending, Zener viscoelastic relaxation, and multi-Hz step invariance.
 */
#include "physics_math.h"

float twk_math_damper_side_gain(float speed, float low_g, float high_g, int raw_curve, float knee)
{
    int curve = (raw_curve >= 0 && raw_curve <= 2) ? raw_curve : 0;
    float eff_knee = (knee > 0.01f) ? knee : 0.10f;
    float u = speed / eff_knee;
    float g;
    if (speed < 0.005f || u <= 1.0f) return low_g;
    if (curve == 0) {
        g = (low_g + high_g * (u - 1.0f)) / u;
    } else if (curve == 1) {
        if (low_g < high_g) {
            g = low_g + (high_g - low_g) * (1.0f - 1.0f / powf(u, 0.6f));
        } else {
            g = (low_g + high_g * (powf(u, 0.6f) - 1.0f)) / u;
            if (g < high_g) g = high_g;
        }
    } else {
        float t = 1.0f - 1.0f / powf(u, 1.6f);
        g = low_g + (high_g - low_g) * t;
    }
    return g;
}

float twk_math_damper_gain(float v, const TwkSuspDamperParams *p)
{
    float knee = (p && p->knee > 0.01f) ? p->knee : 0.10f;
    float band = 0.05f;
    float speed = twk_absf(v);
    float g_comp, g_reb, t, w;
    if (!p) return 1.0f;
    if (v >= band) return twk_math_damper_side_gain(speed, p->comp_low, p->comp_high, p->comp_curve, knee);
    if (v <= -band) return twk_math_damper_side_gain(speed, p->reb_low, p->reb_high, p->reb_curve, knee);
    g_comp = twk_math_damper_side_gain(speed, p->comp_low, p->comp_high, p->comp_curve, knee);
    g_reb = twk_math_damper_side_gain(speed, p->reb_low, p->reb_high, p->reb_curve, knee);
    t = (v + band) / (2.0f * band);
    w = t * t * (3.0f - 2.0f * t);
    return g_reb + w * (g_comp - g_reb);
}

float twk_math_ramp_area(float u, float a, float b)
{
    if (u <= a) return 0.0f;
    if (b <= a) return u - a;
    if (u <= b) return (u - a) * (u - a) / (2.0f * (b - a));
    return 0.5f * (b - a) + (u - b);
}

float twk_math_spring_curve_area(float u, int curve, float init_k, float rise_k, float cross)
{
    float k0 = twk_clampf(init_k, 0.25f, 1.50f);
    float dk = rise_k - k0;
    /* Integral of k0 + dk * u^3 (4 - 3u). Zero slope of stiffness at both ends. */
    if (curve == 3) return k0 * u + dk * u * u * u * u * (1 - .6f * u);
    if (curve == 1) return k0 * u + dk * (u * u * u) / 3.0f;
    if (curve == 2) {
        float c = twk_clampf(cross, 0.20f, 0.80f);
        return k0 * u + dk * twk_math_ramp_area(u, c - 0.025f, c + 0.025f);
    }
    return u;
}

float twk_math_zone_factor(float u, float v, int has_bump, float s_ahead, float s_cur, const TwkSuspZoneParams *p)
{
    float bc = 1.0f;
    float br = 1.0f;
    int has_comp_zone;
    int has_bump_d;
    float t, w_comp;

    if (!p) return 1.0f;
    has_comp_zone = p->damping_zones;
    has_bump_d = (has_bump && p->bump_damping > 1.0f);
    if (!has_comp_zone && !has_bump_d && p->deep_reb_lock <= 0.0f) return 1.0f;

    t = twk_clampf((v + 0.05f) / 0.10f, 0.0f, 1.0f);
    w_comp = t * t * (3.0f - 2.0f * t);
    if (has_comp_zone) {
        float lo = twk_clampf(p->zone_from, 0.0f, 0.90f);
        float hi = twk_clampf(p->zone_to, lo + 0.05f, 1.00f);
        float tz = twk_clampf((u - lo) / (hi - lo), 0.0f, 1.0f);
        bc *= p->zone_soft + (p->zone_firm - p->zone_soft) * tz;
    }
    if (has_bump_d) {
        if (s_ahead > 0.0f) bc *= 1.0f + (p->bump_damping - 1.0f) * (s_ahead * s_ahead);
        if (s_cur > 0.0f) br *= 1.0f + 0.35f * (p->bump_damping - 1.0f) * (s_cur * s_cur);
    }
    if (p->deep_reb_lock > 0.0f && u > 0.50f) {
        float td = twk_clampf((u - 0.50f) / 0.40f, 0.0f, 1.0f);
        float du_deep = td * td * (3.0f - 2.0f * td);
        br *= 1.0f + p->deep_reb_lock * du_deep;
    }
    return br + w_comp * (bc - br);
}

float twk_math_exp_approach(float cur, float target, float dt, float tau_s)
{
    float alpha;
    if (!(dt > 0.0f) || !isfinite(dt)) return cur;
    if (tau_s <= 1e-4f) return target;
    alpha = 1.0f - expf(-dt / tau_s);
    alpha = twk_clampf(alpha, 0.0f, 1.0f);
    return cur + alpha * (target - cur);
}

float twk_math_zener_step(float *y_state, float u_now, float dt, float tau_s)
{
    float alpha;
    if (!y_state) return u_now;
    if (!(dt > 0.0f) || !isfinite(dt)) return *y_state;
    if (tau_s <= 1e-4f) {
        *y_state = u_now;
        return *y_state;
    }
    alpha = 1.0f - expf(-dt / tau_s);
    alpha = twk_clampf(alpha, 0.0005f, 1.0f);
    *y_state += alpha * (u_now - *y_state);
    return *y_state;
}

float twk_math_susp_soft_weight(float base_k, float travel)
{
    float soft_k = 1.0f - twk_smoothstep(0.045f, 0.11f, base_k);
    float short_t = (travel > 0.0f) ? (1.0f - twk_smoothstep(0.26f, 0.42f, travel)) : 0.0f;
    return (soft_k > short_t) ? soft_k : short_t;
}

float twk_math_susp_preload_target(float ul_raw, float travel, float soft_w, int curve, float init_k, float rise_k,
                                   float cross, float preload_gain)
{
    float ul, sp_ul, sw, tl, wl, gain_eff, d_frac, cap_frac;
    if (!(preload_gain > 0.001f) || !(travel > 0.01f) || !isfinite(ul_raw)) return 0.0f;
    ul = twk_clampf(ul_raw, 0.0f, 0.95f);
    if (ul <= 0.18f) return 0.0f;
    sp_ul = twk_math_spring_curve_area(ul, curve, init_k, rise_k, cross) / ul;
    sw = twk_clampf(soft_w, 0.0f, 1.0f);
    if (sw > 0.001f && sp_ul < 1.0f) {
        sp_ul += sw * 0.85f * (1.0f - sp_ul);
    }
    if (!(sp_ul > 0.20f && sp_ul < 0.995f)) return 0.0f;
    tl = twk_clampf((ul - 0.18f) / 0.17f, 0.0f, 1.0f);
    wl = tl * tl * (3.0f - 2.0f * tl);
    gain_eff = (preload_gain > 1.0f) ? (1.0f + (preload_gain - 1.0f) * (1.0f - sw)) : preload_gain;
    d_frac = ul * (1.0f / sp_ul - 1.0f) * wl * gain_eff;
    cap_frac = 0.08f + 0.37f * (1.0f - sw);
    return twk_clampf(travel * d_frac, 0.0f, cap_frac * travel);
}

float twk_math_susp_zener_yield(float d, float preload_m, float zener_x1, float k0, float k_tot, float travel,
                                float soft_w)
{
    float k1, sw, y_eq, y_static, soft_zy_dyn_cap, max_eq;
    if (!(k_tot > 1e-6f) || !(k_tot > k0)) return 0.0f;
    k1 = k_tot - k0;
    sw = twk_clampf(soft_w, 0.0f, 1.0f);
    y_eq = (k1 / k_tot) * (preload_m + zener_x1);
    y_static = (k1 / k_tot) * (preload_m + d);
    soft_zy_dyn_cap = (0.04f + 0.21f * (1.0f - sw)) * travel;
    max_eq = d + preload_m;
    if (max_eq > y_static + soft_zy_dyn_cap) max_eq = y_static + soft_zy_dyn_cap;
    return twk_clampf(y_eq, 0.0f, max_eq);
}

float twk_math_speed_steer_weight(float spd_ms, float low_kmh, float high_kmh)
{
    float v_lo = low_kmh / 3.6f;
    float v_hi = high_kmh / 3.6f;
    float t;
    if (v_hi < v_lo + 1.0f) v_hi = v_lo + 1.0f;
    t = twk_clampf((spd_ms - v_lo) / (v_hi - v_lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float twk_math_steer_slew_step(float cur_ang, float req_ang, float spd_ms, float drift_relief, float dt, float low_kmh,
                               float high_kmh, float high_max, float high_rate, float *out_ang_scale)
{
    float ws = twk_math_speed_steer_weight(spd_ms, low_kmh, high_kmh);
    float ang_scale = 1.0f - (1.0f - twk_clampf(high_max, 0.25f, 1.0f)) * ws;
    float target, diff, max_rate, max_delta;

    if (drift_relief > 0.001f) {
        float rel = twk_clampf(drift_relief, 0.0f, 1.0f);
        ang_scale = ang_scale + (1.0f - ang_scale) * (0.85f * rel);
    }
    if (out_ang_scale) *out_ang_scale = ang_scale;

    target = req_ang * ang_scale;
    if (ws <= 0.001f || !isfinite(cur_ang) || twk_absf(req_ang - cur_ang) > 1.5f) {
        return target;
    }

    diff = target - cur_ang;
    max_rate = twk_clampf(high_rate, 0.15f, 5.0f) / ws;
    if (twk_absf(target) < twk_absf(cur_ang) || (target * cur_ang < 0.0f)) {
        /* Straightening back or counter-steering stays crisp to catch slides. */
        max_rate *= 3.0f;
    } else if (drift_relief > 0.10f) {
        float rel = twk_clampf(drift_relief, 0.0f, 1.0f);
        max_rate *= (1.0f + 1.5f * rel);
    }
    max_delta = max_rate * dt;
    return cur_ang + twk_clampf(diff, -max_delta, max_delta);
}

float twk_math_align_2d(const float wlv[3], const float wfwd[3], const float wup[3], float fallback_align_3d)
{
    float ux, uy, uz, u2, v_up, vpx, vpy, vpz, vp2, align_2d;
    if (!wlv || !wfwd || !wup) return twk_clampf(fallback_align_3d, 0.0f, 1.0f);
    ux = wup[0];
    uy = wup[1];
    uz = wup[2];
    u2 = ux * ux + uy * uy + uz * uz;
    if (u2 >= 0.25f) {
        float inv_u = 1.0f / sqrtf(u2);
        ux *= inv_u;
        uy *= inv_u;
        uz *= inv_u;
    } else {
        ux = 0.0f;
        uy = 1.0f;
        uz = 0.0f;
    }
    v_up = wlv[0] * ux + wlv[1] * uy + wlv[2] * uz;
    vpx = wlv[0] - v_up * ux;
    vpy = wlv[1] - v_up * uy;
    vpz = wlv[2] - v_up * uz;
    vp2 = vpx * vpx + vpy * vpy + vpz * vpz;
    if (vp2 > 0.0625f) {
        float fdot = fabsf(vpx * wfwd[0] + vpy * wfwd[1] + vpz * wfwd[2]);
        align_2d = fdot / sqrtf(vp2);
    } else {
        align_2d = 1.0f;
    }
    if (!isfinite(align_2d)) align_2d = fallback_align_3d;
    return twk_clampf(align_2d, 0.0f, 1.0f);
}

float twk_math_highway_friction(float base_mu, float blend, float align_2d, float peak_mult, float peak_cap,
                                float slip_floor)
{
    float b = twk_clampf(blend, 0.0f, 1.0f);
    float a = twk_clampf(align_2d, 0.0f, 1.0f);
    float sf = twk_clampf(slip_floor, 0.0f, 1.0f);
    float mu_peak, k;
    if (!isfinite(base_mu)) return 1.0f;
    mu_peak = base_mu * peak_mult;
    if (mu_peak > peak_cap) mu_peak = peak_cap;
    if (mu_peak < base_mu) mu_peak = base_mu;
    k = b * (sf + (1.0f - sf) * a);
    return base_mu + (mu_peak - base_mu) * k;
}

float twk_math_corner_slip_lat_scale(float lat_g, float start_g, float full_g, float drop, float min_scale)
{
    float s = twk_smoothstep(start_g, full_g, twk_absf(lat_g));
    float ms = twk_clampf(min_scale, 0.10f, 1.0f);
    float sc = 1.0f - twk_clampf(drop, 0.0f, 0.90f) * s;
    return (sc < ms) ? ms : sc;
}

float twk_math_eb_smoothstep(float e0, float e1, float x)
{
    return twk_smoothstep(e0, e1, x);
}

float twk_math_tc_ratio(float sr, float stall_ratio, float coupling_sr, float lockup_sr)
{
    float c_sr = (coupling_sr > 0.05f) ? coupling_sr : 0.05f;
    float s_clamped = twk_clampf(sr, 0.0f, 1.0f);
    (void)lockup_sr; /* lockup speed ratio normalizes w_mean -> sr before calling */
    if (s_clamped >= c_sr || stall_ratio <= 1.0f) return 1.0f;
    return 1.0f + (stall_ratio - 1.0f) * (1.0f - s_clamped / c_sr);
}

float twk_math_road_load_accel(float v_ms, float mass_kg, float cda, float rho, float roll_crr, float max_decel)
{
    float eff_rho = (rho > 0.0f) ? rho : 1.225f;
    float f_aero, f_roll, decel;
    if (!(v_ms > 0.0f) || !(mass_kg >= 100.0f) || !isfinite(v_ms) || !isfinite(mass_kg)) return 0.0f;
    f_aero = 0.5f * eff_rho * ((cda > 0.0f) ? cda : 0.0f) * v_ms * v_ms;
    f_roll = (roll_crr > 0.0f) ? (roll_crr * mass_kg * 9.81f) : 0.0f;
    decel = (f_aero + f_roll) / mass_kg;
    if (!isfinite(decel) || decel < 0.0f) return 0.0f;
    if (max_decel > 0.0f && decel > max_decel) decel = max_decel;
    return decel;
}
