#include "../../src/tweaks/tweaks_internal.h"

static int ut_count_char(const char *s, char c)
{
    int cnt = 0;
    while (*s) {
        if (*s == c) cnt++;
        s++;
    }
    return cnt;
}

typedef struct {
    float dx, dz, saw;
    int bad, reads;
} TestHeights;

static float __fastcall test_height(uintptr_t obj, int x, int z)
{
    TestHeights *p = (TestHeights *)obj;
    if (x < 0 || x > 48 || z < 0 || z > 48) p->bad = 1;
    p->reads++;
    return p->dx * (float)x + p->dz * (float)z + ((x & 1) ? p->saw : -p->saw);
}

static int test_offroad_gradient(void)
{
    TestHeights p = { 0 };
    float scale[3] = { 0.5f, 1.0f, 0.25f }, grad[2];
    if (!terrain_gradient((uintptr_t)&p, test_height, scale, 1.25f, 2.125f, 0.6f, grad) || grad[0] != 0.0f ||
        grad[1] != 0.0f || p.reads != 16)
        return 1;
    p.dx = 0.125f;
    p.dz = -0.0625f;
    for (int i = 0; i < 4; i++) {
        if (!terrain_gradient((uintptr_t)&p, test_height, scale, i & 1 ? -0.5f : 24.2f, i & 2 ? 12.8f : -1.0f, 1.6f,
                              grad) ||
            fabsf(grad[0] - 0.25f) > 1e-5f || fabsf(grad[1] + 0.25f) > 1e-5f || p.bad)
            return 1;
    }
    p.saw = 0.1f;
    if (!terrain_gradient((uintptr_t)&p, test_height, scale, 3.24f, 2.16f, 0.6f, grad) ||
        fabsf(grad[0] - 0.25f) > 1e-5f || fabsf(grad[1] + 0.25f) > 1e-5f || p.bad)
        return 1;
    g_terrain_seam_guard = 1;
    if (terrain_gradient((uintptr_t)&p, test_height, scale, 3.24f, 2.16f, .6f, grad) != 2) return 1;
    p.saw = .002f;
    if (terrain_gradient((uintptr_t)&p, test_height, scale, 3.24f, 2.16f, .6f, grad) != 1) return 1;
    g_terrain_seam_guard = 0;
    p.saw = .1f;
    p.dx = 1.0f;
    if (!terrain_gradient((uintptr_t)&p, test_height, scale, 3.0f, 2.0f, 0.6f, grad) ||
        terrain_blend_weight(grad[0], 0.0f) != 0.0f || terrain_blend_weight(0.0f, 0.25f) != 0.0f ||
        terrain_blend_weight(0.3f, 0.05f) != 1.0f || terrain_blend_weight(0.9f, 0.15f) <= 0.0f ||
        terrain_blend_weight(0.9f, 0.15f) >= 1.0f)
        return 1;
    /* A/B reversal, angular velocity and deep penetration. */
    for (int sign = -1; sign <= 1; sign += 2) {
        float body[160] = { 0 }, wheel[160] = { 0 }, sep = 0;
        float point[8] = { 1, 0, 0, 0, 0.6f * sign, 0.8f * sign, 0, -0.01f };
        body[OFF_BODY_XFORM_C0 / 4] = body[OFF_BODY_XFORM_C1 / 4 + 1] = body[OFF_BODY_XFORM_C2 / 4 + 2] = 1;
        wheel[OFF_BODY_LINVEL / 4 + 1] = -5;
        wheel[OFF_BODY_ANGVEL / 4 + 2] = 2;
        grad[0] = grad[1] = 0;
        if (terrain_apply_gradient((uintptr_t)body, (uintptr_t)wheel, point, &sep, 1, (float)sign, grad, 1) != 2 ||
            point[5] != (float)sign || point[4] != 0 || sep != -3)
            return 1;
        g_terrain_seam_guard = 1;
        point[4] = .6f * sign;
        point[5] = .8f * sign;
        if (terrain_apply_gradient((uintptr_t)body, (uintptr_t)wheel, point, &sep, 1, (float)sign, grad, 1) != 2 ||
            point[7] != -.01f || sep != -3)
            return 1;
        point[4] = .2f * sign;
        point[5] = sqrtf(.96f) * sign;
        if (terrain_apply_gradient((uintptr_t)body, (uintptr_t)wheel, point, &sep, 1, (float)sign, grad, 0) != 2 ||
            point[7] != -.01f)
            return 1;
        point[4] = .2f * sign;
        point[5] = sqrtf(.96f) * sign;
        if (terrain_apply_gradient((uintptr_t)body, (uintptr_t)wheel, point, &sep, 1, (float)sign, grad, 1) != 2 ||
            fabsf(point[7] + .01f * sqrtf(.96f)) > 1e-6f || sep != -3)
            return 1;
        g_terrain_seam_guard = 0;
        point[7] = -0.30f;
        grad[0] = 0.25f;
        if (terrain_apply_gradient((uintptr_t)body, (uintptr_t)wheel, point, &sep, 1, (float)sign, grad, 1) != 1 ||
            point[5] != (float)sign || sep != -3)
            return 1;
    }
    scale[0] = 0.0f;
    return terrain_gradient((uintptr_t)&p, test_height, scale, 0, 0, 1, grad);
}

static int test_offroad_window(void)
{
    for (int hz = 60; hz <= 360; hz += 60) {
        OffroadWindow w = { 0 };
        float a, j, dt = 1.0f / (float)hz;
        float v[3] = { 0 };
        for (int i = 0; i < hz; i++) {
            v[1] = (i & 1) ? 0.04f : -0.04f;
            offroad_window_push(&w, v, dt, &a, &j);
            if (!(a < 0.30f && j < 1.0f)) return 1;
        }
        memset(&w, 0, sizeof(w));
        for (int i = 0; i <= hz; i++) {
            float t = (float)i * dt;
            v[1] = 10.0f * t * t;
            offroad_window_push(&w, v, dt, &a, &j);
        }
        if (!(fabsf(a - 19.0f) < 0.01f && fabsf(j - 20.0f) < 0.02f)) return 1;
        v[1] -= 4.0f;
        for (int i = 0; i < hz / 20; i++)
            offroad_window_push(&w, v, dt, &a, &j);
        if (!(a > 30.0f && j > 220.0f)) return 1;
        offroad_window_push(&w, v, 0.5f, &a, &j);
        if (w.count || a != 0.0f || j != 0.0f) return 1;
    }
    return 0;
}

static int test_toi_forwarded;
static void __fastcall test_forward_toi(void *sim, void *result, void *agent, void *lock)
{
    if (sim == result && agent && !lock) test_toi_forwarded++;
}

static int test_offroad_toi_gate(void)
{
    uintptr_t vt[24] = { 0 }, body[80] = { 0 }, wb[80] = { 0 }, bv[12] = { 0 }, collection[12] = { 0 }, hf[22] = { 0 };
    uintptr_t wheel[128] = { 0 }, model[128] = { 0 }, wheels[] = { (uintptr_t)model };
    uintptr_t agent[5] = { 0, 0, 0, (uintptr_t)wb + 32, (uintptr_t)body + 32 };
    uintptr_t old_base = g_terrain_base;
    add_toi_fn old_fn = g_orig_add_toi;
    int enabled = g_enabled, on = g_on[G_TERRAIN_TOI], prof = g_offroad_prof;
    TruckFrameSnapshot snap = { 0 };
    int bad = 0;
    g_terrain_base = (uintptr_t)vt - 0x225CA38u;
    g_orig_add_toi = test_forward_toi;
    g_enabled = g_on[G_TERRAIN_TOI] = 1;
    g_offroad_prof = 0;
    *(int8_t *)((uintptr_t)wb + 64) = *(int8_t *)((uintptr_t)body + 64) = -32;
    *(uint32_t *)((uintptr_t)body + OFF_BODY_COLL_LAYER) = 1;
    body[4] = (uintptr_t)bv;
    bv[0] = g_terrain_base + 0x23C60C8u;
    bv[2] = 1031;
    bv[6] = (uintptr_t)collection;
    collection[0] = g_terrain_base + 0x23C5D78u;
    collection[6] = (uintptr_t)hf;
    hf[0] = (uintptr_t)vt;
    hf[2] = 1036;
    hf[18] = (uintptr_t)body;
    *(int *)((uintptr_t)hf + 0x3C) = 49;
    hf[8] = 49;
    vt[21] = g_terrain_base + 0xD47740u;
    *(uintptr_t *)((uintptr_t)model + OFF_WMODEL_WHEEL) = (uintptr_t)wheel;
    *(uintptr_t *)((uintptr_t)wheel + OFF_WHEEL_WHEEL_BODY) = (uintptr_t)wb;
    snap.wheels_beg = (uintptr_t)wheels;
    snap.wheels_end = snap.wheels_beg + sizeof(wheels);
    snap.is_player = 1;
    snap.truck = (uintptr_t)&snap;
    snap.now_ms = GetTickCount64();
    offroad_prof_reset();
    test_toi_forwarded = 0;
    add_toi_filter_hook(NULL, NULL, agent, NULL);
    offroad_prof_register_player(&snap);
    add_toi_filter_hook(NULL, NULL, agent, NULL);
    agent[3] = (uintptr_t)body + 32;
    agent[4] = (uintptr_t)wb + 32;
    *(uint32_t *)((uintptr_t)body + OFF_BODY_COLL_LAYER) = 7;
    add_toi_filter_hook(NULL, NULL, agent, NULL);
    if (test_toi_forwarded != 1) bad = 1;
    twk_offroad_prof_toggle_baseline();
    add_toi_filter_hook(NULL, NULL, agent, NULL);
    twk_offroad_prof_toggle_baseline();
    g_on[G_TERRAIN_TOI] = 0;
    add_toi_filter_hook(NULL, NULL, agent, NULL);
    g_on[G_TERRAIN_TOI] = 1;
    hf[2] = 0;
    add_toi_filter_hook(NULL, NULL, agent, NULL);
    hf[2] = 1036;
    bv[0] = 0;
    add_toi_filter_hook(NULL, NULL, agent, NULL);
    if (test_toi_forwarded != 5) bad = 1;
    g_enabled = enabled;
    g_on[G_TERRAIN_TOI] = on;
    g_offroad_prof = prof;
    g_terrain_base = old_base;
    g_orig_add_toi = old_fn;
    offroad_prof_reset();
    return bad;
}

#include "offroad_drag_ut.inc"
#include "water_entry_ut.inc"
#include "mud_entry_ut.inc"
#include "offroad_forces_ut.inc"
#include "offroad_stability_ut.inc"
#include "shift_observer_ut.inc"
#include "shift_control_ut.inc"

static int test_offroad_prof_and_lazy_log(void)
{
    int bad = 0;

    if (test_shift_control()) {
        printf("[unit] auto shift control FAILED\n");
        bad = 1;
    }
    if (test_shift_observer()) {
        printf("[unit] auto shift observer FAILED\n");
        bad = 1;
    }
    if (test_offroad_stability()) {
        printf("[unit] offroad suspension/roll/shift FAILED\n");
        bad = 1;
    }
    if (test_offroad_forces()) {
        printf("[unit] terrain flow split / impact impulses FAILED\n");
        bad = 1;
    }
    if (test_mud_entry()) {
        printf("[unit] mud_entry FAILED\n");
        bad = 1;
    }
    if (test_water_entry()) {
        printf("[unit] water_entry FAILED\n");
        bad = 1;
    }
    if (test_offroad_drag()) {
        printf("[unit] offroad auto-drop and fluid impulses FAILED\n");
        bad = 1;
    }
    if (test_offroad_gradient()) {
        printf("[unit] terrain gradient FAILED\n");
        bad = 1;
    }
    if (test_offroad_window()) {
        printf("[unit] window calibration FAILED\n");
        bad = 1;
    }
    if (test_offroad_toi_gate()) {
        printf("[unit] terrain TOI gate FAILED\n");
        bad = 1;
    }

    /* 1. Multi-Hz local-frame acceleration & jerk parity (60Hz vs 240Hz) */
    {
        float fwd[3] = { 1.0f, 0.0f, 0.0f };
        float up[3] = { 0.0f, 1.0f, 0.0f };
        float prev_lv[3] = { 10.0f, 0.0f, 0.0f };
        float prev_av[3] = { 0.0f, 0.0f, 0.0f };
        float prev_a0[3] = { 0.0f, 0.0f, 0.0f };
        float lv[3] = { 9.5f, 1.0f, 0.25f };
        float av[3] = { 0.2f, 0.0f, 0.1f };
        OffroadStepKin k240, k60;
        float dt240 = 1.0f / 240.0f;
        float dt60 = 1.0f / 60.0f;
        float lv60[3] = { 8.0f, 4.0f, 1.0f };
        float av60[3] = { 0.8f, 0.0f, 0.4f };

        if (!offroad_prof_compute_step_kinematics(lv, av, fwd, up, prev_lv, prev_av, prev_a0, 1, dt240, &k240) ||
            !offroad_prof_compute_step_kinematics(lv60, av60, fwd, up, prev_lv, prev_av, prev_a0, 1, dt60, &k60)) {
            printf("[unit] offroad_prof kinematics returned 0 FAILED\n");
            bad = 1;
        } else {
            if (fabsf(k240.a_local[0] - k60.a_local[0]) > 0.1f || fabsf(k240.a_local[2] - k60.a_local[2]) > 0.1f ||
                fabsf(k240.a_3d - k60.a_3d) > 0.1f || fabsf(k240.ang_acc - k60.ang_acc) > 0.1f) {
                printf("[unit] offroad_prof 60Hz/240Hz accel parity FAILED (a3d=%.2f vs %.2f)\n", k240.a_3d, k60.a_3d);
                bad = 1;
            }
            if (!(k240.jerk_up > 1000.0f) || !(k240.jerk_3d > k240.jerk_up)) {
                printf("[unit] offroad_prof jerk calculation FAILED (j3d=%.2f jup=%.2f)\n", k240.jerk_3d, k240.jerk_up);
                bad = 1;
            }
        }
    }

    /* 2. fight_mask bits 0..4 */
    {
        uint32_t m_all =
            offroad_prof_eval_fight_mask(1, 0.25f, 0.20f, 0.30f, 2u, 0.10f, 1u, 0.30f, 1, 15.0f, 0.20f);
        uint32_t m_none =
            offroad_prof_eval_fight_mask(0, 0.0f, 0.0f, 0.0f, 0u, 0.0f, 0u, 0.0f, 1, 30.0f, 0.0f);
        if (m_all != 0x1Fu || m_none != 0u) {
            printf("[unit] offroad_prof fight_mask FAILED (m_all=0x%X m_none=0x%X)\n", m_all, m_none);
            bad = 1;
        }
    }

    /* 3. Baseline toggle + user bookmark state */
    {
        offroad_prof_reset();
        if (twk_offroad_baseline_active() != 0) {
            printf("[unit] offroad baseline initial state != 0 FAILED\n");
            bad = 1;
        }
        if (twk_offroad_prof_toggle_baseline() != 1 || twk_offroad_baseline_active() != 1) {
            printf("[unit] offroad baseline toggle ON FAILED\n");
            bad = 1;
        }
        if (twk_offroad_prof_toggle_baseline() != 0 || twk_offroad_baseline_active() != 0) {
            printf("[unit] offroad baseline toggle OFF FAILED\n");
            bad = 1;
        }
        twk_offroad_prof_mark_user();
    }

    /* 4. CSV row formatting: extended CSV including drag diagnostics */
    {
        OffroadWinRow r;
        char row[SR_OFFROAD_LINE_CAP];
        unsigned int n;
        memset(&r, 0, sizeof(r));
        r.t_ms = 123456789ULL;
        r.dt_ms = 4.17f;
        r.truck_lo = 0x9343A660u;
        r.mods_mask = 3u;
        r.spd_kmh = 42.50f;
        r.mark_shock = 0x07u;
        r.a_fwd_pk = -18.25f;
        r.a_lat_pk = 6.50f;
        r.a_up_pk = 44.10f;
        r.a_3d_pk = 48.20f;
        r.jerk_3d_pk = 910.40f;
        r.jerk_up_pk = 850.00f;
        r.ang_acc_pk = 112.50f;
        r.dv_fwd_min = -1.85f;
        r.dv_up_max = 1.15f;
        r.w_mag_pk = 2.95f;
        r.w_toi_terr = 4u;
        r.w_man_add = 12u;
        r.w_toi_vn_pk = 12.10f;
        r.stub_miss_sw = 2u;
        r.w_pen_max = 0.24f;
        r.mud_avg = 0.12f;
        r.u_f_max = 0.92f;
        r.u_r_max = 0.78f;
        r.k_max = 2.80f;
        r.d_min = 0.48f;
        r.d_max = 3.20f;
        r.d_jump_max = 2.72f;
        r.fight_mask = 0x15u;

        n = offroad_prof_format_row(row, (unsigned int)sizeof(row), &r);
        if (n == 0u || n >= sizeof(row) || ut_count_char(row, ',') != 218) {
            printf("[unit] offroad_prof_format_row FAILED (len=%u commas=%d)\n", n, ut_count_char(row, ','));
            bad = 1;
        }
    }

    /* 5. Lazy SR_LOG_CH_OFFROAD file creation + auto CSV header */
    {
        const WCHAR *root = L"build\\tmp\\test_offroad_lazy_ut";
        WCHAR p_csv[MAX_PATH];
        rm_tree_recursive_w(root);
        CreateDirectoryW(L"build\\tmp", NULL);
        CreateDirectoryW(root, NULL);
        _snwprintf(p_csv, MAX_PATH, L"%ls\\SR_Logs\\latest\\offroad_prof.csv", root);

        if (!sr_log_init(root)) {
            printf("[unit] sr_log_init(offroad lazy) FAILED\n");
            bad = 1;
        } else {
            if (GetFileAttributesW(p_csv) != INVALID_FILE_ATTRIBUTES) {
                printf("[unit] offroad_prof.csv created eagerly before first push FAILED\n");
                bad = 1;
            }
            WCHAR steps[MAX_PATH];
            WCHAR ruts[MAX_PATH];
            _snwprintf(ruts, MAX_PATH, L"%ls\\SR_Logs\\latest\\offroad_ruts.csv", root);
            if (GetFileAttributesW(ruts) != INVALID_FILE_ATTRIBUTES) bad = 1;
            _snwprintf(steps, MAX_PATH, L"%ls\\SR_Logs\\latest\\offroad_steps.csv", root);
            if (GetFileAttributesW(steps) != INVALID_FILE_ATTRIBUTES) bad = 1;
            force_ut_emit();
            sr_log_push(SR_LOG_CH_OFFROAD, 1, "100,4.17,6F5DC400,3,30.00,1", 27u);
            char wide[SR_OFFROAD_LINE_CAP];
            OffroadWinRow full = { 0 };
            full.stability.pair_ok = full.stability.roll_ok = full.stability.action_ok = 1;
            full.stability.front[0].axis_ok = full.stability.front[1].axis_ok = 1;
            full.stability.front[1].torque = -1234.5f;
            memset(full.drag.wheels, '1', sizeof(full.drag.wheels) - 1);
            memcpy(full.drag.wheels + sizeof(full.drag.wheels) - 6, "9/876", 5);
            unsigned int len = offroad_prof_format_row(wide, sizeof(wide), &full);
            if (len <= 512 || ut_count_char(wide, ',') != 218 || offroad_prof_format_row(wide, 512, &full) != 0u)
                bad = 1;
            len = offroad_prof_format_row(wide, sizeof(wide), &full);
            sr_log_push(SR_LOG_CH_OFFROAD, 1, wide, len);
            sr_log_drain();
            sr_log_shutdown();
            if (!file_contains_ascii_w(ruts, "wheel_idx,sample_ms,reason,layer,reader_id") ||
                !file_contains_ascii_w(ruts, "reject_n,direct_n,trail_n") ||
                !file_contains_ascii_w(ruts, "steer_dir,source_idx,source_age_ms,source_mm,lateral_mm,trial_pct,"
                                             "lateral_trial_pct,trail_block_n,trail_block_peak_pct") ||
                !file_contains_ascii_w(ruts, "rut-test")) bad = 1;
            if (!file_contains_ascii_w(steps,"seq,segment,sim_ms,truck_lo") ||
                !file_contains_ascii_w(steps,"slope_dv,body_vy,ride_wheels") ||
                !file_contains_ascii_w(steps,"ride_body,ride_loads,ride_policy,flow_boost_e5,frame_points,frame_launch") ||
                !file_contains_ascii_w(steps,",-1.250,2/47/900/-2500/25000/4250|31/16/100") ||
                !file_contains_ascii_w(steps,"|31/111/1000/-100000/3900000/1200000") ||
                !file_contains_ascii_w(steps,"shift_reason,shift_suggest,shift_cut_active,shift_handover") ||
                !file_contains_ascii_w(steps,",3.000,2.000,0.000,100.000,150.000,0.000,0.000,6.000,1.000,") ||
                !file_contains_ascii_w(steps,",10.000,3.000,1.000") ||
                !file_contains_ascii_w(steps,",5,140,00000000,3,0,4.167,") ||
                !file_contains_ascii_w(steps,",1,0,0,-10.000,0.000,0.000,0.000,0.125,0.000,0.000,0.000,2.000,-6.000,-4.000,")) bad = 1;
            if (!file_contains_ascii_w(p_csv, "t_ms,dt_ms,truck_lo,mods_mask") ||
                !file_contains_ascii_w(p_csv, "ride_jump,ride_prev_d,ride_d,ride_u,ride_v,ride_hf_ok,ride_deg") ||
                !file_contains_ascii_w(p_csv, "r3_speed_pk,r3_level_shared_n,r3_water_shared_n") ||
                !file_contains_ascii_w(p_csv, "r4_applied_n,r4_angle_deg,r4_spin,r4_drift,r4_lat_cut") ||
                !file_contains_ascii_w(p_csv, "rut_pairs_n,rut_drops_n,rut_drop_mm,rut_lips_n,rut_yield_n,rut_follow_n,rut_relief_pct") ||
                !file_contains_ascii_w(p_csv, "rut_relief_pct,r3_rebound_n,r3_rebound_j") ||
                !file_contains_ascii_w(p_csv, "fight_mask,win_a_3d,win_jerk,toi_filtered,hf_smoothed") ||
                !file_contains_ascii_w(p_csv, "100,4.17,6F5DC400,3,30.00,1") ||
                !file_contains_ascii_w(p_csv, "water_thrust_j,wheel_rmw_mm") ||
                !file_contains_ascii_w(p_csv, "nz_omega,nz_torque,pitch_rate") || !file_contains_ascii_w(p_csv, "-1234.50") ||
                !file_contains_ascii_w(p_csv, "9/876")) {
                printf("[unit] offroad_prof.csv lazy header/row FAILED\n");
                bad = 1;
            }
        }
        rm_tree_recursive_w(root);
    }

    printf("[unit] test_offroad_prof_and_lazy_log: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
