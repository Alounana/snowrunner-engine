/* Exercise both live entry points without the profiler. Supply only the
 * game's commit and cooldown between the decision and the drive loop. */
/* Regression shapes from ShiftStock. Keep the initial gear until the
 * first confirmed change, without replaying the old gearbox's cooldown. */
static int test_shift_traces(void)
{
    static const struct {
        int azov, gear, expected;
        float start, finish, rim, grade, mud, throttle;
    } cases[] = {
        {0, 6, 5, 30.82f, 19.68f, 24.65f, 0.33f, 0.4f, 1},
        {0, 5, 4, 25.47f, 13.35f, 23.26f, 0.01f, 0.6f, 1},
        {1, 4, 3, 28.09f, 16.81f, 17.5f, 0, 0, 0},
        {0, 6, 7, 30.45f, 47.82f, 49.0f, 0.34f, 0, 1},
        {1, 4, 2, 7.38f, 7.38f, 20.75f, 0.52f, 0.91f, 1},
        {1, 4, 2, 1.13f, 1.13f, 29.73f, 0, 0.85f, 1}
    };
    float actros[] = {0,2.247f,2.746f,3.575f,4.722f,6.225f,8.046f,10.207f};
    float azov[] = {0,2.28f,4.44f,5.52f,7.68f};
    for (int k = 0; k < 6; ++k) {
        int top = cases[k].azov ? 4 : 7;
        float r = cases[k].azov ? 0.6f : 0.59f;
        ShiftBand b[8] = {0};
        for (int i = 1; i <= top; ++i) {
            b[i].up = (cases[k].azov ? azov : actros)[i];
            b[i].peak = (b[i].up - 2*r)/0.9f;
            b[i].limit = 2*b[i].peak + 5*r;
        }
        for (int hz = 60; hz <= 360; hz += 60) {
            TruckFrameSnapshot s = { .action=1, .flags=0x201, .is_player=1, .is_auto=1, .dt=1.0f/(float)hz,
                                     .gear=cases[k].gear, .throttle=cases[k].throttle };
            s.fwd[1] = cases[k].grade;
            TwkShiftMemory m = {0};
            int picked = s.gear;
            for (int j = 0; j < 3*hz; ++j) {
                float sec = (float)j*s.dt;
                float x = fminf(1,sec/(k == 3 ? 2.8f : 0.8f));
                s.v_fwd = (cases[k].start + x*(cases[k].finish-cases[k].start))/3.6f;
                if (k==3) s.v_fwd += 0.08f*sinf(20*sec);
                ShiftObservation o = { .top_gear=top, .grounded=4, .driven=4,
                    .mud=cases[k].mud, .rim=fmaxf(s.v_fwd, cases[k].rim/3.6f) };
                if (k==3) o.rim=s.v_fwd;
                shift_predict(&m,&s,b,&o);
                if (o.suggested!=s.gear && !o.remaining) {
                    picked=o.suggested;
                    break;
                }
            }
            if (picked!=cases[k].expected) {
                printf("[shift] case=%d hz=%d picked=%d expected=%d\n",k+1,hz,picked,cases[k].expected);
                return 1;
            }
        }
    }
    return 0;
}

/* Azov 670963N, ShiftCoast segments 6 and 11. Feed the selected
 * ratio back with the game's 100 ms cooldown between adjacent gears. */
static int test_coast_steps(void)
{
    ShiftBand b[] = { {0}, {1.77f, 1, 5}, {2.281f, 1.5f, 6},
                      {2.734f, 2, 7}, {3.358f, 2.5f, 8}, {4.038f, 3, 9} };
    for (int hz = 60; hz <= 360; hz += 60) {
        for (int fast = 0; fast <= 1; ++fast) {
            TwkShiftMemory m = {0};
            TruckFrameSnapshot s = { .action=1, .flags=0x201, .is_player=1, .is_auto=1,
                                     .gear=5, .dt=1.0f/(float)hz };
            float cut = 0;
            for (int j = 0; j <= 3*hz; ++j) {
                float t = (float)j*s.dt;
                s.v_fwd = (fast ? 20.45f - 7.74f*t : 12.30f - 2.39f*t)/3.6f;
                if (s.v_fwd < (fast ? 3.0f : 6.25f)/3.6f) break;
                cut = fmaxf(0,cut-s.dt);
                ShiftObservation o = { .grounded=8, .driven=8, .rim=s.v_fwd, .cut=cut, .top_gear=5 };
                shift_predict(&m,&s,b,&o);
                if (o.suggested == s.gear || o.remaining > 0) continue;
                if (cut > 0 || o.suggested != s.gear - 1 || o.reason != SHIFT_UNDERSPEED ||
                    (s.gear == 5 && (o.wait >= 0.45f || s.v_fwd < (fast ? 3.36f : 2.85f)))) {
                    printf("[shift] coast hz=%d fast=%d from=%d to=%d v=%.3f wait=%.3f\n",hz,fast,s.gear,o.suggested,s.v_fwd,o.wait);
                    return 1;
                }
                s.gear = o.suggested;
                cut = 0.10f;
            }
            if (s.gear != (fast ? 1 : 2)) {
                printf("[shift] coast hz=%d fast=%d end=%d\n",hz,fast,s.gear);
                return 1;
            }
        }
    }
    return 0;
}

/* TurnSpeed regression: upshift recommendations are not mechanical
 * limits. Changing only the lower gear's recommendation must not move
 * a downshift, and a wheel over the limit must still veto it. */
static int test_shift_match(void)
{
    for (int mode = 0; mode < 4; ++mode) {
        int baseline = -1;
        for (int pass = 0; pass < 3; ++pass) {
            ShiftBand bands[] = { {0}, {2.28f,1.2f,5.4f}, {4.44f,3.6f,10.2f},
                                  {5.52f,4.8f,12.6f}, {7.68f,7.2f,17.4f} };
            if (pass == 1) bands[3].up = 1.0f;
            if (pass == 2) bands[3].up = 20.0f;
            TruckFrameSnapshot s = { .action=1, .flags=0x201, .is_player=1, .is_auto=1,
                                     .gear=4, .dt=0.01f, .throttle=mode==2 ? 1 : 0 };
            TwkShiftMemory m = {0};
            s.up[1]=1;
            s.angvel[1]=mode==1 ? -0.3f : 0;
            int first=-1;
            for (int j=0;j<220;++j) {
                s.v_fwd=9.0f-0.015f*(float)j;
                ShiftObservation o = { .grounded=4, .driven=4, .top_gear=4, .steer_rad=mode==1 ? 0.5f : 0,
                                       .rim=mode==3 ? 12.0f : s.v_fwd, .mud=mode==2 ? 0.2f : 0 };
                shift_predict(&m,&s,bands,&o);
                if (o.suggested == 4 || o.remaining > 0) continue;
                if (o.suggested != 3 || s.v_fwd <= 5.52f) return 1;
                first = j;
                break;
            }
            if ((mode == 3) != (first < 0) || (pass && first != baseline)) return 1;
            baseline = first;
            if (mode != 2) continue;
            s.gear=3;
            for (int j=0;j<150;++j) {
                ShiftObservation o = { .grounded=4, .driven=4, .top_gear=4, .rim=s.v_fwd,
                                       .cut=j<10 ? 0.1f : 0 };
                shift_predict(&m,&s,bands,&o);
                if (o.suggested != 3) return 1;
            }
        }
    }
    return 0;
}

#include "shift_turn_ut.inc"
#include "shift_climb_ut.inc"

static int test_shift_control(void)
{
    uint64_t truck[512] = {0}, act[64] = {0}, chassis[128] = {0}, body[128] = {0};
    uint64_t model[96] = {0}, wheel[64] = {0};
    uintptr_t wheels[] = {(uintptr_t)model};
    uintptr_t a = (uintptr_t)act, t = (uintptr_t)truck;
    float ratios[] = {2, 3, 6, 10, 12};
    *(uint32_t *)(t + OFF_TRUCK_FLAGS) = 0x201;
    *(uintptr_t *)(t + OFF_TRUCK_ACTION) = a;
    *(uintptr_t *)(t + OFF_TRUCK_CHASSIS) = (uintptr_t)chassis;
    *(uintptr_t *)((uintptr_t)chassis + OFF_CHASSIS_MAIN_BODY) = (uintptr_t)body;
    *(float *)((uintptr_t)body + OFF_BODY_XFORM_C0) = 1;
    float *speed = (float *)((uintptr_t)body + OFF_BODY_LINVEL);
    *(uintptr_t *)(t + OFF_TRUCK_WHEELS_BEG) = (uintptr_t)wheels;
    *(uintptr_t *)(t + OFF_TRUCK_WHEELS_END) = (uintptr_t)(wheels + 1);
    *(uintptr_t *)(a + OFF_ACT_TRUCK) = t;
    *(uintptr_t *)(a + OFF_ACT_GEARS_BEG) = (uintptr_t)ratios;
    *(uintptr_t *)(a + OFF_ACT_GEARS_END) = (uintptr_t)(ratios + 5);
    *(uintptr_t *)((uintptr_t)model + OFF_WMODEL_WHEEL) = (uintptr_t)wheel;
    *(float *)((uintptr_t)wheel + OFF_WHEEL_TORQUE) = 1;
    *(float *)((uintptr_t)wheel + OFF_WHEEL_RADIUS) = 0.8f;
    *(unsigned char *)((uintptr_t)wheel + OFF_WHEEL_GROUNDED) = 1;
    float *omega = (float *)((uintptr_t)wheel + OFF_WHEEL_ANGVEL);
    float *cut = (float *)(a + OFF_ACT_SHIFT_CUT), *load = (float *)(a + OFF_ACT_DRIVE_LOAD);
    int *gear = (int *)(a + OFF_ACT_GEAR);
    *(float *)(a + OFF_ACT_SHIFT_BASE) = 0.1f;
    TwkCfg saved = g_twk_cfg;
    g_offroad_prof = 0;
    g_event_log = 0;
    g_shift_down_delay = 0.55f;
    g_shift_up_delay = 0.9f;
    int bad = test_shift_traces() | test_coast_steps() | test_shift_turns() | test_shift_match();
    bad |= test_shift_climb();
    /* H -> matched A2 gets exactly one base cut. Never infer a shift from low, stale or cancelled H. */
    for (int i = 0; i < 7; ++i) {
        twk_truck_ctx_reset_all();
        TruckFrameSnapshot h = { 0 };
        h.action = a;
        h.flags = 0x201;
        h.is_player = 1;
        h.gear = i == 1 ? 1 : 4;
        h.now_ms = i == 2 ? 0 : GetTickCount64();
        TruckContext *ctx = twk_truck_ctx_acquire(t, 0, 0, h.now_ms, 1);
        if (!ctx) return 1;
        shift_leave_auto(ctx, &h);
        if (i == 3) shift_leave_auto(ctx, NULL);
        if (i == 4) shift_control_reset();
        twk_truck_ctx_release(ctx);
        *(unsigned char *)(a + OFF_ACT_IS_AUTO) = 1;
        *gear = 2;
        *speed = 5;
        *omega = 6.25f;
        *cut = i == 5 ? 0.03f : i == 6 ? .00001f : 0;
        float expected = i == 0 || i == 6 ? 0.1f : *cut;
        int matched = smart_autoshift_hook((unsigned char *)act, 2, 3, 0.01f, 1, 0);
        if (matched != 2 || *cut != expected) {
            printf("[unit] H to A case %d matched %d cut %.3f expected %.3f\n", i, matched, *cut, expected);
            bad = 1;
        }
        *cut = 0;
        smart_autoshift_hook((unsigned char *)act, 2, 2, 0.01f, 1, 0);
        if (*cut != 0) bad = 1;
    }
    for (int i = 0; i < 11; ++i) {
        twk_truck_ctx_reset_all();
        *(float *)(a + OFF_ACT_SHIFT_BASE) = i == 10 ? .4f : .1f;
        g_shift_handover = i != 1;
        *(unsigned char *)(a + OFF_ACT_IS_AUTO) = 1;
        *gear = 3;
        *cut = 0;
        *load = 0.8f;
        *speed = 5;
        *omega = 6.25f;
        for (int j = 0; j < 160; ++j)
            if (smart_autoshift_hook((unsigned char *)act, 3, 1, 0.01f, 0, 0) != 3) bad = 1;
        int target = 3;
        for (int j = 0; j < 55; ++j) {
            *speed = i == 2 ? 4 : 5 - 0.04f * (float)j;
            *omega = i == 2 ? 10 : *speed / 0.8f;
            target = smart_autoshift_hook((unsigned char *)act, 3, 3, 0.01f, 1, i == 8 ? .001f : i == 9 ? .02f : 0);
            if (target != 3 && !sr_rd_f32(a, OFF_ACT_SHIFT_TIMER)) break;
        }
        if (target != 2 || sr_rd_f32(a, OFF_ACT_SHIFT_TIMER) > 0) bad = 1;
        *gear = i == 3 ? 1 : target;
        *cut = i == 4 ? 0.3f : i == 10 ? .4f : i >= 8 ? .09985f : 0.1f;
        if (i == 5) shift_control_reset();
        if (i == 6) *(unsigned char *)(a + OFF_ACT_IS_AUTO) = 0;
        int ok = shift_handover_hook(a, i == 7 ? 0 : 1);
        if (ok != (i == 0 || i == 2 || i >= 8) || (!ok && *load != 0.8f)) bad = 1;
        if (!ok) continue;
        if (i == 10) {
            unsigned char *contact = (unsigned char *)((uintptr_t)wheel + OFF_WHEEL_GROUNDED);
            for (int k = 1; k <= 23; ++k) {
                *cut = .4f - k * .01f;
                *contact = k == 23;
                smart_autoshift_hook((unsigned char *)act, 2, 1, .01f, 1, 0);
                if (shift_handover_hook(a, 1)) bad = 1;
            }
            continue;
        }
        if (*load <= 0 || *load > (i == 2 ? 0.35f : 0.7f) || *cut != (i >= 8 ? .09985f : .1f)) bad = 1;
        *cut = 0.09f;
        *load = 0.1f;
        smart_autoshift_hook((unsigned char *)act, 2, 1, 0.01f, 1, 0);
        if (!shift_handover_hook(a, 1) || *load != 0.1f) bad = 1;
        smart_autoshift_hook((unsigned char *)act, 2, 1, 0.01f, .997f, .001f);
        if (!shift_handover_hook(a, .997f)) bad = 1;
        if (i == 9) {
            smart_autoshift_hook((unsigned char *)act, 2, 1, 0.01f, 1, 0);
            if (shift_handover_hook(a, 1)) bad = 1;
            continue;
        }
        *cut = .085f;
        smart_autoshift_hook((unsigned char *)act, 2, 1, 0.01f, 1, 0);
        if (!shift_handover_hook(a, 1)) bad = 1;
        unsigned char *ground = (unsigned char *)((uintptr_t)wheel + OFF_WHEEL_GROUNDED);
        *cut = .08f;
        smart_autoshift_hook((unsigned char *)act, 2, 1, .01f, .9f, 0);
        if (!shift_handover_hook(a, .9f)) bad = 1;
        *cut = .07f;
        *ground = i == 2;
        float pedal = i == 2 ? .6f : 1;
        smart_autoshift_hook((unsigned char *)act, 2, 1, .01f, pedal, 0);
        if (shift_handover_hook(a, pedal)) bad = 1;
        *load = 0; /* native clear on the paused step */
        *ground = 1;
        *cut = i == 8 ? .075f : .06f;
        smart_autoshift_hook((unsigned char *)act, 2, 1, .01f, 1, 0);
        if (shift_handover_hook(a, 1) != (i != 8) || *load != 0) bad = 1;
        for (int k = 0; k < 2; k++) {
            *cut -= .01f;
            smart_autoshift_hook((unsigned char *)act, 2, 1, .01f, 1, k ? 0 : 1);
            if (shift_handover_hook(a, 1)) bad = 1;
        }
    }
    *(float *)(a + OFF_ACT_SHIFT_BASE) = .1f;
    /* Actual action angle and body angular velocity must reach the
     * controller with recording disabled. Recenter to allow the upshift. */
    twk_truck_ctx_reset_all();
    *cut = 0;
    *gear = 2;
    *speed = 6.4f;
    *omega = 8;
    *(unsigned char *)(a + OFF_ACT_IS_AUTO) = 1;
    *(float *)(a + OFF_ACT_STEER_RAD) = 0.18f;
    *(float *)((uintptr_t)body + OFF_BODY_XFORM_C1 + sizeof(float)) = 1;
    *(float *)((uintptr_t)body + OFF_BODY_ANGVEL + sizeof(float)) = -0.22f;
    for (int j = 0; j < 160; ++j) {
        int target = smart_autoshift_hook((unsigned char *)act, 2, 3, 0.01f, 1, 0);
        if (j >= 10 && target != 2) bad = 1;
    }
    *(float *)(a + OFF_ACT_STEER_RAD) = 0;
    for (int j = 0; j < 140; ++j)
        smart_autoshift_hook((unsigned char *)act, 2, 2, 0.01f, 1, 0);
    if (sr_rd_i32(a, OFF_ACT_PENDING_GEAR) != 3 || sr_rd_f32(a, OFF_ACT_SHIFT_TIMER) > 0) bad = 1;
    g_twk_cfg = saved;
    twk_truck_ctx_reset_all();
    return bad;
}
