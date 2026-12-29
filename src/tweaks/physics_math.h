/*
 * physics_math.h — Pure-math physics kernels for SR_Tweaks
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   Suspension damper/spring/zone shaping, torque-converter ratio, and aerodynamic
 *   road-load concepts draw from Next Gen Gameplay by andizla
 *   (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only), modified and
 *   extended for SR_Engine with independent compression/rebound curve profiles,
 *   Zener viscoelastic stepping, and multi-Hz exact ZOH math.
 */
#ifndef TWEAKS_PHYSICS_MATH_H
#define TWEAKS_PHYSICS_MATH_H

/* ------------------------------------------------------------------ */
/* Pure-math physics kernels (zero Win32 / zero game-memory accesses)  */
/* Safe to compile & test standalone in offline multi-Hz suites.       */
/* ------------------------------------------------------------------ */

#include <stdint.h>
#include <math.h>

typedef struct {
    float value, left;
    int fresh;
} TwkLoadSample;

static inline void twk_load_sample(TwkLoadSample *sample, int valid, float u, float velocity, float load, float dt)
{
    sample->fresh = 0;
    if (!valid || !isfinite(load) || !isfinite(velocity) || !(u > .01f && u < .99f))
        sample->left = 0;
    else if (fabsf(velocity) < .75f)
        *sample = (TwkLoadSample){ load, .30f, 1 };
    else
        sample->left = fmaxf(0, sample->left - dt);
}

static inline float twk_grade_rise(float longitudinal, float pitch_sin)
{
    return fminf(8, fmaxf(0, longitudinal * pitch_sin));
}

typedef struct {
    float comp_low;
    float comp_high;
    int comp_curve;
    float reb_low;
    float reb_high;
    int reb_curve;
    float knee;
} TwkSuspDamperParams;

typedef struct {
    int damping_zones;
    float zone_from;
    float zone_to;
    float zone_soft;
    float zone_firm;
    float bump_damping;
    float deep_reb_lock;
} TwkSuspZoneParams;

static inline float twk_clampf(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float twk_absf(float v)
{
    return (v < 0.0f) ? -v : v;
}

static inline float twk_minf(float a, float b)
{
    return (a < b) ? a : b;
}

static inline float twk_maxf(float a, float b)
{
    return (a > b) ? a : b;
}

static inline int twk_is_tipped(const float *c1, const float *c2)
{
    if (!c1 || !c2 || !isfinite(c1[1]) || !isfinite(c2[1])) return 1;
    if (c1[1] < 0.45f) return 1;
    if (twk_absf(c2[1]) > 0.78f) return 1;
    return 0;
}

static inline float twk_smoothstep(float e0, float e1, float x)
{
    float t;
    if (e1 <= e0) return (x >= e1) ? 1.0f : 0.0f;
    t = twk_clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* Suspension curves & Zener viscoelastic step */
float twk_math_damper_side_gain(float speed, float low_g, float high_g, int raw_curve, float knee);
float twk_math_damper_gain(float v, const TwkSuspDamperParams *p);
float twk_math_ramp_area(float u, float a, float b);
float twk_math_spring_curve_area(float u, int curve, float init_k, float rise_k, float cross);
float twk_math_zone_factor(float u, float v, int has_bump, float s_ahead, float s_cur, const TwkSuspZoneParams *p);
float twk_math_zener_step(float *y_state, float u_now, float dt, float tau_s);
float twk_math_susp_soft_weight(float base_k, float travel);
float twk_math_susp_preload_target(float ul_raw, float travel, float soft_w, int curve, float init_k, float rise_k,
                                   float cross, float preload_gain);
float twk_math_susp_zener_yield(float d, float preload_m, float zener_x1, float k0, float k_tot, float travel,
                                float soft_w);

/* Exponential relaxation (exact ZOH alpha = 1 - exp(-dt / tau)) */
float twk_math_exp_approach(float cur, float target, float dt, float tau_s);

/* Steering taper & slew rate */
float twk_math_speed_steer_weight(float spd_ms, float low_kmh, float high_kmh);
float twk_math_steer_slew_step(float cur_ang, float req_ang, float spd_ms, float drift_relief, float dt, float low_kmh,
                               float high_kmh, float high_max, float high_rate, float *out_ang_scale);

/* Highway friction & Corner-slip */
float twk_math_align_2d(const float wlv[3], const float wfwd[3], const float wup[3], float fallback_align_3d);
float twk_math_highway_friction(float base_mu, float blend, float align_2d, float peak_mult, float peak_cap,
                                float slip_floor);
float twk_math_corner_slip_lat_scale(float lat_g, float start_g, float full_g, float drop, float min_scale);

/* Drivetrain / TC / Road load / Engine brake smoothstep */
float twk_math_eb_smoothstep(float e0, float e1, float x);
float twk_math_tc_ratio(float sr, float stall_ratio, float coupling_sr, float lockup_sr);
float twk_math_road_load_accel(float v_ms, float mass_kg, float cda, float rho, float roll_crr, float max_decel);

#endif /* TWEAKS_PHYSICS_MATH_H */
