/* Measured coast endpoints and synthetic gear bands. The legacy profiler
 * cannot reconstruct tire settings or per-step engine commands. */
static int test_shift_observer(void)
{
    ShiftBand bands[] = { { 0 }, {4,3,9}, {6,5,13}, {9,8,19}, {12,11,25}, {15,14,31} };
    int bad = 0;
    for (int hz = 60; hz <= 360; hz += 60) {
        TruckFrameSnapshot s = { .action = 1, .is_player = 1, .is_auto = 1, .flags = 0x201, .dt = 1.0f / (float)hz };
        TwkShiftMemory m = { 0 };
        ShiftObservation o = { 0 };
        for (int i = 0; i < 2; ++i) {
            s.gear = i ? 4 : 5;
            float from = i ? 44.01f : 35.80f, to = i ? 21.78f : 15.22f;
            int n = (int)((i ? 1.928f : 2.508f) * (float)hz);
            for (int j = 0; j <= n; ++j) {
                s.v_fwd = (from + (to - from) * (float)j / (float)n) / 3.6f;
                o = (ShiftObservation){ .grounded = 4, .driven = 4, .rim = s.v_fwd };
                shift_predict(&m, &s, bands, &o);
                if (o.suggested <= 1 || (o.reason != SHIFT_COAST && o.reason != SHIFT_UNDERSPEED)) bad = 1;
            }
        }
        for (int test = 0; test < 3; ++test) {
            m = (TwkShiftMemory){ 0 };
            s.gear = 5;
            s.throttle = 1;
            s.fwd[1] = test == 1 ? 0.2f : 0.0f;
            float decel = test == 1 ? 0.32f : 6.5f;
            for (int j = 0; j < hz / 2; ++j) {
                s.v_fwd = 11 - decel * (float)j * s.dt;
                o = (ShiftObservation){ .grounded = 4, .driven = 4, .rim = s.v_fwd + (test == 2 ? 2 : 0),
                                        .mud = test == 2 ? 0.22f : 0.0f, .pending = (j % 4) + 1 };
                shift_predict(&m, &s, bands, &o);
                if (j < hz / 10 && o.suggested != 5 && !o.remaining) bad = 1;
            }
            if (o.reason != SHIFT_PULL + test || o.remaining || o.suggested <= 1 || o.suggested >= 5) {
                printf("[shift] pull hz=%d test=%d reason=%d gear=%d left=%.3f\n",hz,test,o.reason,o.suggested,o.remaining);
                bad = 1;
            }
            s.throttle = 0;
            shift_predict(&m, &s, bands, &o);
            if (m.wait > s.dt || (o.suggested != 5 && !o.remaining) || o.reason != SHIFT_COAST) {
                printf("[shift] lift hz=%d test=%d v=%.4f wait=%.4f reason=%d gear=%d\n",
                       hz, test, s.v_fwd, m.wait, o.reason, o.suggested);
                bad = 1;
            }
            o.rim = s.v_fwd;
            for (int j = 0; j < hz * 3 / 5; ++j) shift_predict(&m, &s, bands, &o);
            if (test != 1) { /* rapid loss ends below the usable slow-speed range */
                if (o.reason != SHIFT_UNDERSPEED || o.suggested != 4 || o.remaining) bad = 1;
            } else if (o.suggested != 5 || m.wait) {
                bad = 1;
            }
        }
        s.v_fwd = 0.25f;
        o.rim = 20;
        shift_predict(&m, &s, bands, &o);
        if (o.suggested == 1) bad = 1;
        o.rim = 0.25f;
        shift_predict(&m, &s, bands, &o);
        if (o.reason != SHIFT_STOP || o.suggested != 1) bad = 1;
        s.throttle = 1;
        o.rim = 20;
        shift_predict(&m, &s, bands, &o);
        if (m.wait || o.reason != SHIFT_SPIN) bad = 1;
        o.grounded = 0;
        shift_predict(&m, &s, bands, &o);
        if (m.wait || o.reason != SHIFT_AIR) bad = 1;
        s.brake = 1;
        shift_predict(&m, &s, bands, &o);
        if (m.wait || o.reason != SHIFT_BRAKE) bad = 1;
        s.brake = 0;
        o.cut = 0.1f;
        shift_predict(&m, &s, bands, &o);
        if (m.wait || o.reason != SHIFT_CUT) bad = 1;
        s.is_auto = 0;
        shift_predict(&m, &s, bands, &o);
        if (m.action) bad = 1;
    }

    /* Feed the real capture wrapper with a mock action. No writes to the
     * game object, no stale or incomplete wheel sum reported as a zero. */
    uint64_t truck[512] = { 0 }, act[64] = { 0 }, before[64], model[96] = { 0 }, wheel[64] = { 0 };
    uintptr_t wheels[] = { (uintptr_t)model, (uintptr_t)model };
    float ratios[] = { 2, 3, 6, 10, 12 };
    TruckFrameSnapshot s = { .action = (uintptr_t)act, .truck = (uintptr_t)truck, .flags = 0x201,
        .is_player = 1, .is_auto = 1, .gear = 3, .throttle = 1, .v_fwd = 5, .dt = 0.01f,
        .wheels_beg = (uintptr_t)wheels, .wheels_end = (uintptr_t)(wheels + 2), .n_wheels = 2 };
    *(uint32_t *)(s.truck + OFF_TRUCK_FLAGS) = s.flags;
    *(uintptr_t *)(s.action + OFF_ACT_TRUCK) = s.truck;
    *(unsigned char *)(s.action + OFF_ACT_IS_AUTO) = 1;
    *(int *)(s.action + OFF_ACT_GEAR) = 3;
    *(uintptr_t *)(s.action + OFF_ACT_GEARS_BEG) = (uintptr_t)ratios;
    *(uintptr_t *)(s.action + OFF_ACT_GEARS_END) = (uintptr_t)(ratios + 5);
    *(float *)(s.action + OFF_ACT_SHIFT_CUT) = 0.15f;
    *(uintptr_t *)((uintptr_t)model + OFF_WMODEL_WHEEL) = (uintptr_t)wheel;
    *(float *)((uintptr_t)wheel + OFF_WHEEL_TORQUE) = 0.5f;
    *(float *)((uintptr_t)wheel + OFF_WHEEL_RADIUS) = 0.8f;
    *(unsigned char *)((uintptr_t)wheel + OFF_WHEEL_GROUNDED) = 1;
    memcpy(before, act, sizeof(act));
    int saved = g_offroad_prof;
    g_offroad_prof = 1;
    TruckContext *ctx = twk_truck_ctx_acquire(s.truck, 0, 0, GetTickCount64(), 1);
    if (!ctx) bad = 1;
    else {
        ShiftObservation o;
        shift_torque_hook(s.action, 0);
        shift_torque_hook(s.action, 0);
        shift_observe(ctx, &s, &o);
        if (o.sampled != 2 || o.torque != 0 || o.reason != SHIFT_CUT || fabsf(o.up - 8.8f) > 0.001f) bad = 1;
        shift_torque_hook(s.action, 0);
        shift_observe(ctx, &s, &o);
        if (!isnan(o.torque)) bad = 1;
        shift_torque_hook(s.action, 450);
        shift_torque_hook(s.action, 175);
        shift_observe(ctx, &s, &o);
        if (o.torque != 625 || memcmp(before, act, sizeof(act))) bad = 1;
        twk_truck_ctx_release(ctx);
    }
    g_offroad_prof = saved;
    twk_truck_ctx_reset_all();
    return bad;
}
