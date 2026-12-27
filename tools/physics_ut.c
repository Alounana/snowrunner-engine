/*
 * Offline unit & multi-Hz physics regression suite for SR_Tweaks
 * Links standalone against physics_math.c and truck_ctx.c (zero Win32 hooks / zero game EXE).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../src/tweaks/physics_math.h"
#include "../src/tweaks/truck_ctx.h"

static int g_pass = 0;
static int g_fail = 0;

static void chk_true(const char *name, int cond)
{
    if (cond) {
        g_pass++;
    } else {
        printf("FAIL: %s\n", name);
        g_fail++;
    }
}

static void chk_near(const char *name, float got, float want, float tol)
{
    float diff = fabsf(got - want);
    if (isfinite(got) && diff <= tol) {
        g_pass++;
    } else {
        printf("FAIL: %s (got=%.6f want=%.6f tol=%.6f diff=%.6f)\n", name, got, want, tol, diff);
        g_fail++;
    }
}

static void test_susp_curves(void)
{
    TwkSuspDamperParams dp = { 0.85f, 1.35f, 0, 1.10f, 1.65f, 1, 0.15f };
    TwkSuspZoneParams zp = { 1, 0.20f, 0.85f, 0.80f, 1.40f, 1.50f, 0.60f };
    float g_comp_lo = twk_math_damper_gain(0.08f, &dp);
    float g_comp_hi = twk_math_damper_gain(1.20f, &dp);
    float g_reb_lo = twk_math_damper_gain(-0.08f, &dp);
    float g_reb_hi = twk_math_damper_gain(-1.20f, &dp);
    float g_zero = twk_math_damper_gain(0.0f, &dp);
    float sp0, sp1_lo, sp1_hi, sp2_lo, sp2_hi;
    float z_soft, z_firm, z_bump;

    chk_near("damper_comp_low", g_comp_lo, 0.85f, 1e-4f);
    chk_true("damper_comp_rises", g_comp_hi > g_comp_lo && g_comp_hi < 1.35f);
    chk_near("damper_reb_low", g_reb_lo, 1.10f, 1e-4f);
    chk_true("damper_reb_rises", g_reb_hi > g_reb_lo && g_reb_hi < 1.65f);
    chk_near("damper_zero_mid", g_zero, 0.5f * (0.85f + 1.10f), 1e-4f);

    for (int i = 0; i < 2; i++) {
        float load = i ? .78f : .4f;
        float shift = twk_math_susp_preload_target(load, .3f, 0, 3, .62f, 1.8f, .5f, 1);
        float k = twk_math_spring_curve_area(load, 3, .62f, 1.8f, .5f) / load;
        chk_near("progressive_static_balance", k * (load + shift / .3f), load, .00001f);
    }
    float last_force = 0;
    for (int i = 1; i <= 1000; i++) {
        float x = i * .001f, force = twk_math_spring_curve_area(x, 3, .62f, 1.8f, .5f);
        chk_true("progressive_slope", force > last_force && force - last_force < .00181f);
        last_force = force;
    }
    chk_near("progressive_full_load", last_force, 1.092f, .00001f);
    sp0 = twk_math_spring_curve_area(0.5f, 0, 0.7f, 1.5f, 0.5f);
    sp1_lo = twk_math_spring_curve_area(0.25f, 1, 0.7f, 1.5f, 0.5f) / 0.25f;
    sp1_hi = twk_math_spring_curve_area(0.90f, 1, 0.7f, 1.5f, 0.5f) / 0.90f;
    sp2_lo = twk_math_spring_curve_area(0.25f, 2, 0.7f, 1.5f, 0.5f) / 0.25f;
    sp2_hi = twk_math_spring_curve_area(0.90f, 2, 0.7f, 1.5f, 0.5f) / 0.90f;

    chk_near("spring_linear", sp0, 0.5f, 1e-5f);
    chk_true("spring_prog_monotonic", sp1_hi > sp1_lo && sp1_lo >= 0.70f);
    chk_true("spring_dual_monotonic", sp2_hi > sp2_lo && sp2_lo >= 0.69f);

    z_soft = twk_math_zone_factor(0.15f, 0.30f, 1, 0.0f, 0.0f, &zp);
    z_firm = twk_math_zone_factor(0.90f, 0.30f, 1, 0.0f, 0.0f, &zp);
    z_bump = twk_math_zone_factor(0.90f, 0.30f, 1, 0.80f, 0.50f, &zp);
    chk_near("zone_soft_entry", z_soft, 0.80f, 1e-4f);
    chk_near("zone_firm_exit", z_firm, 1.40f, 1e-4f);
    chk_true("zone_bump_boost", z_bump > z_firm);
}

static float sim_zener_at_hz(int hz, float total_t, float tau)
{
    float dt = 1.0f / (float)hz;
    int steps = (int)lroundf(total_t * (float)hz);
    float y = 0.0f;
    int i;
    for (i = 0; i < steps; i++) {
        twk_math_zener_step(&y, 1.0f, dt, tau);
    }
    return y;
}

static void test_zener_multihz(void)
{
    const float tau = 0.25f;
    const float T = 0.50f;
    float exact = 1.0f - expf(-T / tau);
    float y60 = sim_zener_at_hz(60, T, tau);
    float y120 = sim_zener_at_hz(120, T, tau);
    float y240 = sim_zener_at_hz(240, T, tau);
    float y360 = sim_zener_at_hz(360, T, tau);

    chk_near("zener_60hz_exact", y60, exact, 0.005f);
    chk_near("zener_120hz_exact", y120, exact, 0.005f);
    chk_near("zener_240hz_exact", y240, exact, 0.005f);
    chk_near("zener_360hz_exact", y360, exact, 0.005f);
    chk_near("zener_240_vs_60", y240, y60, 0.02f);
    chk_near("zener_360_vs_120", y360, y120, 0.02f);
}

static float sim_steer_at_hz(int hz, float total_t, float req_ang, float spd_ms, float relief)
{
    float dt = 1.0f / (float)hz;
    int steps = (int)lroundf(total_t * (float)hz);
    float ang = 0.0f, sc = 1.0f;
    int i;
    for (i = 0; i < steps; i++) {
        ang = twk_math_steer_slew_step(ang, req_ang, spd_ms, relief, dt, 18.0f, 72.0f, 0.45f, 0.60f, &sc);
    }
    return ang;
}

static void test_steer_slew_multihz(void)
{
    float w_lo = twk_math_speed_steer_weight(3.0f, 18.0f, 72.0f);
    float w_mid = twk_math_speed_steer_weight(45.0f / 3.6f, 18.0f, 72.0f);
    float w_hi = twk_math_speed_steer_weight(25.0f, 18.0f, 72.0f);
    float a60, a120, a240, a360, c60, c240, sc = 1.0f;

    chk_near("steer_weight_lo", w_lo, 0.0f, 1e-5f);
    chk_near("steer_weight_mid", w_mid, 0.5f, 1e-3f);
    chk_near("steer_weight_hi", w_hi, 1.0f, 1e-5f);

    a60 = sim_steer_at_hz(60, 0.30f, 0.55f, 15.0f, 0.0f);
    a120 = sim_steer_at_hz(120, 0.30f, 0.55f, 15.0f, 0.0f);
    a240 = sim_steer_at_hz(240, 0.30f, 0.55f, 15.0f, 0.0f);
    a360 = sim_steer_at_hz(360, 0.30f, 0.55f, 15.0f, 0.0f);
    chk_near("steer_slew_120_vs_60", a120, a60, 0.02f);
    chk_near("steer_slew_240_vs_60", a240, a60, 0.02f);
    chk_near("steer_slew_360_vs_120", a360, a120, 0.02f);

    /* Counter-steer reversal uses 3x slew rate regardless of Hz */
    c60 = twk_math_steer_slew_step(0.25f, -0.40f, 15.0f, 0.5f, 1.0f / 60.0f, 18.0f, 72.0f, 0.45f, 0.60f, &sc);
    c240 = twk_math_steer_slew_step(0.25f, -0.40f, 15.0f, 0.5f, 1.0f / 240.0f, 18.0f, 72.0f, 0.45f, 0.60f, &sc);
    chk_true("steer_counter_direction", c60 < 0.25f && c240 < 0.25f && c60 < c240);
}

static void test_highway_and_corner_slip(void)
{
    const float wup[3] = { 0.0f, 1.0f, 0.0f };
    const float wfwd[3] = { 1.0f, 0.0f, 0.0f };
    const float wlv_f[3] = { 10.0f, 6.0f, 0.0f }; /* large vertical bounce ignored in 2D align */
    const float wlv_s[3] = { 0.0f, 0.0f, 10.0f }; /* pure sideways slide */
    float a2d_fwd, a2d_lat, mu_fwd, mu_lat, mu_off, cs_lo, cs_hi, cs_clamp;

    a2d_fwd = twk_math_align_2d(wlv_f, wfwd, wup, 0.5f);
    a2d_lat = twk_math_align_2d(wlv_s, wfwd, wup, 0.5f);
    chk_near("align_2d_forward_ignores_vy", a2d_fwd, 1.0f, 1e-4f);
    chk_near("align_2d_sideways", a2d_lat, 0.0f, 1e-4f);

    mu_fwd = twk_math_highway_friction(1.2f, 1.0f, a2d_fwd, 1.8f, 2.5f, 0.35f);
    mu_lat = twk_math_highway_friction(1.2f, 1.0f, a2d_lat, 1.8f, 2.5f, 0.35f);
    mu_off = twk_math_highway_friction(1.2f, 0.0f, a2d_fwd, 1.8f, 2.5f, 0.35f);
    chk_near("hwy_fric_peak", mu_fwd, 2.16f, 1e-4f);
    chk_near("hwy_fric_slip_floor", mu_lat, 1.2f + (2.16f - 1.2f) * 0.35f, 1e-4f);
    chk_near("hwy_fric_blend_zero", mu_off, 1.2f, 1e-4f);

    cs_lo = twk_math_corner_slip_lat_scale(0.10f, 0.25f, 0.70f, 0.28f, 0.55f);
    cs_hi = twk_math_corner_slip_lat_scale(0.80f, 0.25f, 0.70f, 0.28f, 0.55f);
    cs_clamp = twk_math_corner_slip_lat_scale(0.95f, 0.20f, 0.60f, 0.70f, 0.55f);
    chk_near("corner_slip_below_start", cs_lo, 1.0f, 1e-4f);
    chk_near("corner_slip_full_drop", cs_hi, 0.72f, 1e-4f);
    chk_near("corner_slip_min_clamp", cs_clamp, 0.55f, 1e-4f);
}

static float sim_exp_at_hz(int hz, float total_t, float tau)
{
    float dt = 1.0f / (float)hz;
    int steps = (int)lroundf(total_t * (float)hz);
    float val = 0.0f;
    int i;
    for (i = 0; i < steps; i++) {
        val = twk_math_exp_approach(val, 1.0f, dt, tau);
    }
    return val;
}

static void test_drivetrain_multihz(void)
{
    float r_stall = twk_math_tc_ratio(0.0f, 2.1f, 0.80f, 0.90f);
    float r_mid = twk_math_tc_ratio(0.40f, 2.1f, 0.80f, 0.90f);
    float r_cpl = twk_math_tc_ratio(0.85f, 2.1f, 0.80f, 0.90f);
    float rl_zero = twk_math_road_load_accel(0.0f, 10000.0f, 4.5f, 1.225f, 0.015f, 2.0f);
    float rl_20 = twk_math_road_load_accel(20.0f, 10000.0f, 4.5f, 1.225f, 0.015f, 2.0f);
    float rl_cap = twk_math_road_load_accel(90.0f, 4000.0f, 10.0f, 1.225f, 0.05f, 0.80f);
    float e60, e240, e360;

    chk_near("tc_stall", r_stall, 2.1f, 1e-4f);
    chk_near("tc_mid", r_mid, 1.55f, 1e-4f);
    chk_near("tc_coupled", r_cpl, 1.0f, 1e-4f);

    chk_near("road_load_zero", rl_zero, 0.0f, 1e-5f);
    chk_true("road_load_pos", rl_20 > 0.1f && rl_20 < 2.0f);
    chk_near("road_load_capped", rl_cap, 0.80f, 1e-5f);

    chk_near("eb_smoothstep_0", twk_math_eb_smoothstep(0.2f, 0.8f, 0.1f), 0.0f, 1e-5f);
    chk_near("eb_smoothstep_half", twk_math_eb_smoothstep(0.2f, 0.8f, 0.5f), 0.5f, 1e-5f);
    chk_near("eb_smoothstep_1", twk_math_eb_smoothstep(0.2f, 0.8f, 0.9f), 1.0f, 1e-5f);

    e60 = sim_exp_at_hz(60, 0.40f, 0.20f);
    e240 = sim_exp_at_hz(240, 0.40f, 0.20f);
    e360 = sim_exp_at_hz(360, 0.40f, 0.20f);
    chk_near("exp_approach_240_vs_60", e240, e60, 0.02f);
    chk_near("exp_approach_360_vs_240", e360, e240, 0.02f);
}

static void test_truck_ctx_lifecycle(void)
{
    TruckContext *c0, *c1, *c_aba, *c_body;
    unsigned int k;
    float thr = 0.0f, brk = 0.0f;

    twk_truck_ctx_reset_all();

    c0 = twk_truck_ctx_acquire((uintptr_t)0x10000100u, (uintptr_t)0x20000100u, (uintptr_t)0x30000100u, 1000ULL, 1);
    chk_true("ctx_alloc_nonnull", c0 != NULL);
    chk_true("ctx_pinned_1", c0 && c0->pin_cnt == 1);
    chk_true("ctx_lookup_hit", twk_truck_ctx_acquire((uintptr_t)0x10000100u, 0u, 0u, 1010ULL, 0) == c0);
    chk_true("ctx_lookup_by_body", twk_truck_ctx_acquire_by_body((uintptr_t)0x30000100u, 1015ULL) == c0);
    /* release extra two lookup pins + keep initial pin for eviction test */
    twk_truck_ctx_release(c0);
    twk_truck_ctx_release(c0);
    chk_true("ctx_pin_restored_to_1", c0 && c0->pin_cnt == 1);

    /* Fill remaining 31 slots and release each so only slot 0 stays pinned with oldest timestamp */
    for (k = 1u; k < TWK_TRUCK_CTX_CAP; k++) {
        TruckContext *ck =
            twk_truck_ctx_acquire((uintptr_t)(0x10000100u + k * 0x100u), (uintptr_t)(0x20000100u + k * 0x100u),
                                  (uintptr_t)(0x30000100u + k * 0x100u), 2000ULL + (ULONGLONG)k, 1);
        chk_true("ctx_fill_nonnull", ck != NULL);
        twk_truck_ctx_release(ck);
    }

    /* Acquire 33rd truck: must evict an unpinned slot (slot 1), NEVER pinned slot 0 */
    c1 = twk_truck_ctx_acquire((uintptr_t)0x90000100u, (uintptr_t)0xA0000100u, (uintptr_t)0xB0000100u, 3000ULL, 1);
    chk_true("ctx_33rd_evicted_unpinned", c1 != NULL && c1 != c0);
    twk_truck_ctx_release(c1);

    c_body = twk_truck_ctx_acquire((uintptr_t)0x10000100u, 0u, 0u, 3010ULL, 0);
    chk_true("ctx_pinned_survives_eviction", c_body == c0);
    twk_truck_ctx_release(c_body);

    /* Dirty slot 0 substate, release, then trigger ABA reset by changing chassis_model */
    c0->tflow.valid = 1;
    c0->is_scout = 1;
    twk_truck_ctx_release(c0);
    chk_true("ctx_slot0_unpinned", c0->pin_cnt == 0);

    c_aba = twk_truck_ctx_acquire((uintptr_t)0x10000100u, (uintptr_t)0x20009999u, (uintptr_t)0x30009999u, 3050ULL, 1);
    chk_true("ctx_aba_reuses_same_slot", c_aba == c0);
    chk_true("ctx_aba_clears_tflow", c_aba && c_aba->tflow.valid == 0);
    chk_true("ctx_aba_clears_scout", c_aba && c_aba->is_scout == -1);
    chk_true("ctx_aba_updates_body", c_aba && c_aba->main_body == (uintptr_t)0x30009999u);
    twk_truck_ctx_release(c_aba);

    /* Cross-hook helpers */
    twk_tctx_set_throttle((uintptr_t)0x10000100u, 0.85f, 0.10f, 4000ULL);
    twk_tctx_get_throttle_brake((uintptr_t)0x10000100u, 4050ULL, &thr, &brk);
    chk_near("tctx_throttle_get", thr, 0.85f, 1e-4f);
    chk_near("tctx_brake_get", brk, 0.10f, 1e-4f);

    c_aba = twk_truck_ctx_acquire((uintptr_t)0x10000100u, 0u, 0u, 4060ULL, 0);
    twk_tctx_set_tc_load(c_aba, 0.64f, 4060ULL);
    c_aba->aniso.drift_relief = 0.75f;
    c_aba->aniso.last_ms = 4060ULL;
    twk_truck_ctx_release(c_aba);
    chk_near("tctx_tc_load_get", twk_tctx_get_tc_load((uintptr_t)0x10000100u, 4100ULL), 0.64f, 1e-4f);
    chk_near("tctx_drift_fresh", twk_tctx_get_drift_relief((uintptr_t)0x30009999u, 4150ULL), 0.75f, 1e-4f);
    chk_near("tctx_drift_stale", twk_tctx_get_drift_relief((uintptr_t)0x30009999u, 4500ULL), 0.0f, 1e-5f);

    chk_true("tctx_trace_due_initial", twk_tctx_trace_due((uintptr_t)0x10000100u, 5000ULL, 100u) == 1);

    twk_truck_ctx_reset_all();
}

static void test_steep_slope_and_speculative_guards(void)
{
    float c1[3], c2[3];
    float nan_v;
    uint32_t nan_bits = 0x7FC00000u;
    memcpy(&nan_v, &nan_bits, 4);

    /* Level upright: not tipped */
    c1[0] = 0.0f;
    c1[1] = 1.0f;
    c1[2] = 0.0f;
    c2[0] = 0.0f;
    c2[1] = 0.0f;
    c2[2] = 1.0f;
    chk_true("tipped_upright_false", twk_is_tipped(c1, c2) == 0);

    /* 45 deg pitch climb (cos(45)=0.7071 < old 0.72 threshold, zero roll): NOT tipped */
    c1[0] = 0.0f;
    c1[1] = 0.7071f;
    c1[2] = 0.7071f;
    c2[0] = 0.0f;
    c2[1] = 0.0f;
    c2[2] = 1.0f;
    chk_true("tipped_45deg_pitch_false", twk_is_tipped(c1, c2) == 0);

    /* 55 deg pitch climb + mild 15 deg roll (c1.y=0.554, |c2.y|=0.258): NOT tipped */
    c1[0] = 0.0f;
    c1[1] = 0.554f;
    c1[2] = 0.832f;
    c2[0] = 0.0f;
    c2[1] = 0.258f;
    c2[2] = 0.966f;
    chk_true("tipped_55deg_pitch_mild_roll_false", twk_is_tipped(c1, c2) == 0);

    /* 55 deg lateral roll (c1.y=0.574 >= 0.45, |c2.y|=0.819 > 0.78): TIPPED */
    c1[0] = 0.0f;
    c1[1] = 0.574f;
    c1[2] = 0.0f;
    c2[0] = 0.0f;
    c2[1] = 0.819f;
    c2[2] = 0.574f;
    chk_true("tipped_55deg_roll_pos_true", twk_is_tipped(c1, c2) == 1);
    c2[1] = -0.819f;
    chk_true("tipped_55deg_roll_neg_true", twk_is_tipped(c1, c2) == 1);

    /* Extreme 65 deg pitch (c1.y=0.4226 < 0.45) and inverted (c1.y=-0.5): TIPPED */
    c1[1] = 0.4226f;
    c2[1] = 0.0f;
    chk_true("tipped_65deg_pitch_true", twk_is_tipped(c1, c2) == 1);
    c1[1] = -0.5f;
    c2[1] = 0.0f;
    chk_true("tipped_inverted_true", twk_is_tipped(c1, c2) == 1);

    /* NaN / NULL safety: TIPPED */
    c1[1] = nan_v;
    c2[1] = 0.0f;
    chk_true("tipped_nan_c1_true", twk_is_tipped(c1, c2) == 1);
    c1[1] = 1.0f;
    c2[1] = nan_v;
    chk_true("tipped_nan_c2_true", twk_is_tipped(c1, c2) == 1);
    chk_true("tipped_null_true", twk_is_tipped(NULL, c2) == 1);

    /* ChassisSkid speculative contact distance guard (Bug B):
     * positive old_d >= 0.0f must remain untouched (not clamped to 0.0f),
     * whereas penetrating old_d < 0.0f is relaxed by eff_allow and clamped <= 0.0f. */
    {
        float eff_allow = 0.04f;
        float pos_d = 0.09f;
        float neg_d = -0.06f;
        float neg_small_d = -0.01f;
        if (eff_allow > 0.002f && pos_d < 0.0f) pos_d = twk_minf(pos_d + eff_allow, 0.0f);
        if (eff_allow > 0.002f && neg_d < 0.0f) neg_d = twk_minf(neg_d + eff_allow, 0.0f);
        if (eff_allow > 0.002f && neg_small_d < 0.0f) neg_small_d = twk_minf(neg_small_d + eff_allow, 0.0f);
        chk_near("spec_dist_pos_preserved", pos_d, 0.09f, 1e-6f);
        chk_near("spec_dist_neg_relaxed", neg_d, -0.02f, 1e-6f);
        chk_near("spec_dist_neg_clamped_zero", neg_small_d, 0.0f, 1e-6f);
    }
}

static void test_susp_light_car_ride_height(void)
{
    /* 1. Ultra-light scout (soft_w = 1.0): preload must follow soft_w-adjusted spring rate and clamp lift */
    {
        float travel = 0.30f;
        float base_k = 0.015f;
        float sw = twk_math_susp_soft_weight(base_k, travel);
        float ul = 0.45f;
        float sp_raw = twk_math_spring_curve_area(ul, 1, 0.62f, 1.80f, 0.50f) / ul;
        float sp_actual = sp_raw + sw * 0.85f * (1.0f - sp_raw);
        float p_10 = twk_math_susp_preload_target(ul, travel, sw, 1, 0.62f, 1.80f, 0.50f, 1.00f);
        float p_12 = twk_math_susp_preload_target(ul, travel, sw, 1, 0.62f, 1.80f, 0.50f, 1.20f);
        float u_eq_10 = ul / sp_actual - p_10 / travel;
        float u_eq_12 = ul / sp_actual - p_12 / travel;

        chk_near("light_soft_w_one", sw, 1.0f, 1e-5f);
        chk_true("light_preload_capped_8pct", p_10 <= 0.08f * travel + 1e-6f && p_12 <= 0.08f * travel + 1e-6f);
        chk_near("light_ride_height_10", u_eq_10, ul, 0.005f);
        chk_near("light_ride_height_12", u_eq_12, ul, 0.005f);
    }

    /* 2. Heavy truck (soft_w = 0.0): retains full preload compensation and user preload_gain > 1.0 */
    {
        float travel = 0.45f;
        float base_k = 0.14f;
        float sw = twk_math_susp_soft_weight(base_k, travel);
        float ul = 0.50f;
        float sp_raw = twk_math_spring_curve_area(ul, 1, 0.62f, 1.80f, 0.50f) / ul;
        float p_10 = twk_math_susp_preload_target(ul, travel, sw, 1, 0.62f, 1.80f, 0.50f, 1.00f);
        float p_12 = twk_math_susp_preload_target(ul, travel, sw, 1, 0.62f, 1.80f, 0.50f, 1.20f);
        float u_eq_10 = ul / sp_raw - p_10 / travel;

        chk_near("heavy_soft_w_zero", sw, 0.0f, 1e-5f);
        chk_near("heavy_ride_height_10", u_eq_10, ul, 0.005f);
        chk_true("heavy_preload_respects_12", p_12 > p_10 + 0.01f);
    }

    /* 3. Zener static equilibrium identity & dynamic rebound yield cap on light cars */
    {
        float travel = 0.30f;
        float d = 0.21f;
        float p = 0.006f;
        float k0 = 0.015f;
        float k_tot = k0 * 1.11f;
        float zy_stat = twk_math_susp_zener_yield(d, p, d, k0, k_tot, travel, 1.0f);
        float f_stat = k_tot * (d + p - zy_stat);
        float f_base = k0 * (d + p);
        float y_static = ((k_tot - k0) / k_tot) * (d + p);
        float zy_reb = twk_math_susp_zener_yield(d, p, d + 0.20f, k0, k_tot, travel, 1.0f);

        chk_near("light_zener_zero_static_lift", f_stat, f_base, 1e-6f);
        chk_true("light_zener_reb_yields_past_static", zy_reb > y_static + 1e-4f);
        chk_true("light_zener_reb_capped_above_static", zy_reb <= y_static + 0.04f * travel + 1e-6f);
        chk_true("light_zener_nonneg_support", zy_reb <= d + p + 1e-6f);
    }
}

#include "tests/air_steer_ut.inc"

int main(void)
{
    test_air_steer();
    test_susp_curves();
    test_zener_multihz();
    test_steer_slew_multihz();
    test_highway_and_corner_slip();
    test_drivetrain_multihz();
    test_truck_ctx_lifecycle();
    test_steep_slope_and_speculative_guards();
    test_susp_light_car_ride_height();

    printf("physics_ut: %d passed, %d failed\n", g_pass, g_fail);
    if (g_fail == 0) {
        printf("OVERALL: PASS\n");
        return 0;
    }
    printf("OVERALL: FAIL\n");
    return 1;
}
