static int low_local_test(void)
{
    return 1;
}
static unsigned char low_params_test(void *t, int gear, float *tq, float *min_w, float *opt, float *max_w, float *up)
{
    (void)t;
    (void)tq;
    (void)min_w;
    (void)opt;
    *up = 3.0f;
    *max_w = 8.9f;
    return gear != 0;
}

static int test_low_pass(void)
{
    static unsigned char truck[4096], act[512], model[2][768], wheel[2][512], body[2][640], stack[1024];
    uintptr_t t = (uintptr_t)truck, a = (uintptr_t)act, sp = (uintptr_t)stack;
    uintptr_t slots[2] = { (uintptr_t)model[0], (uintptr_t)model[1] };
    *(uintptr_t *)(t + OFF_TRUCK_ACTION) = a;
    *(unsigned *)(t + OFF_TRUCK_FLAGS) = 0x201;
    *(uintptr_t *)(t + OFF_TRUCK_WHEELS_BEG) = (uintptr_t)slots;
    *(uintptr_t *)(t + OFF_TRUCK_WHEELS_END) = (uintptr_t)(slots + 2);
    *(uintptr_t *)(a + OFF_ACT_TRUCK) = t;
    *(int *)(a + OFF_ACT_GEAR) = 1;
    act[OFF_ACT_DIFFLOCK] = 1;
    sr_wr_f32(a, OFF_ACT_LOW_MULT, .2f);
    sr_wr_f32(sp, 0x7c, 1);
    for (unsigned i = 0; i < 2; i++) {
        uintptr_t w = (uintptr_t)wheel[i];
        *(uintptr_t *)(slots[i] + OFF_WMODEL_WHEEL) = w;
        *(uintptr_t *)(w + OFF_WHEEL_WHEEL_BODY) = (uintptr_t)body[i];
        *(int *)(w + OFF_WHEEL_TQ_TYPE) = 1;
        wheel[i][OFF_WHEEL_GROUNDED] = 1;
        sr_wr_f32(w, OFF_WHEEL_RADIUS, .6f);
        sr_wr_f32(w, OFF_WHEEL_AXLE, 1);
        sr_wr_f32((uintptr_t)body[i], OFF_BODY_ANGVEL, 4);
    }
    int bad = 0, enable = g_enabled, cap = g_on[G_LOW_RANGE_CAP], tire = g_on[G_TIRE_RADIUS];
    get_gear_params_fn orig = g_orig_gear_params;
    g_orig_gear_params = low_params_test;
    g_enabled = g_on[G_LOW_RANGE_CAP] = 1;
    g_on[G_TIRE_RADIUS] = 0;
    TruckFrameSnapshot s = { .truck = t, .action = a, .gear = 1, .is_player = 1, .n_wheels = 2 };
    for (unsigned test = 0; test < 5; test++) {
        low_trial_configure(test == 1 ? NULL : low_local_test, 3);
        wheel[1][OFF_WHEEL_GROUNDED] = test != 2;
        act[OFF_ACT_DIFFLOCK] = test != 3;
        sr_wr_f32(a, OFF_ACT_LOW_MULT, test == 4 ? 0 : .2f);
        for (unsigned i = 0; i < 2; i++) {
            sr_wr_f32(sp, 0x90, 10);
            sr_wr_f32(sp, 0xf0, 2);
            low_drive_hook(a, (uintptr_t)wheel[i], i, sp);
            if (sr_rd_f32(sp, 0x90) != (test ? 10 : 0) || sr_rd_f32(sp, 0xf0) != (test ? 2 : 0)) bad = 1;
        }
        LowControl c;
        low_finish(&s, &c);
        if (c.mode != (test ? 0u : 3u)) bad = 1;
        low_finish(&s, &c);
        if (c.mode) bad = 1;
    }
    /* Unlocked, turning, split traction, different radii, airborne fast wheel. */
    low_trial_configure(low_local_test, 4);
    act[OFF_ACT_DIFFLOCK] = 0;
    sr_wr_f32(a, OFF_ACT_STEER_IN, .8f);
    wheel[1][OFF_WHEEL_GROUNDED] = 0;
    sr_wr_f32((uintptr_t)wheel[1], OFF_WHEEL_RADIUS, .8f);
    for (unsigned k = 0; k < 8; k++) {
        int gear = k < 4 ? 1 : k == 4 ? 3 : k == 5 ? 6 : k == 6 ? -1 : 0;
        s.gear = gear;
        s.is_auto = k == 3 || k == 4;
        act[OFF_ACT_IS_AUTO] = s.is_auto;
        *(int *)(a + OFF_ACT_GEAR) = gear;
        sr_wr_f32(a, OFF_ACT_LOW_MULT, k == 0 ? .2f : k == 1 ? .45f : 1);
        float dir = gear < 0 ? -1.f : 1.f;
        for (unsigned i = 0; i < 2; i++) {
            sr_wr_f32((uintptr_t)wheel[i], OFF_WHEEL_TORQUE, .5f);
            sr_wr_f32((uintptr_t)body[i], OFF_BODY_ANGVEL, dir * (i ? 15 : .5f));
        }
        for (unsigned i = 0; i < 2; i++) {
            sr_wr_f32(sp, 0x90, dir * 10);
            sr_wr_f32(sp, 0xf0, dir * 2);
            low_drive_hook(a, (uintptr_t)wheel[i], i, sp);
            if (sr_rd_f32(sp, 0x90) != (i && gear ? 0 : dir * 10) || sr_rd_f32(sp, 0xf0) != (i && gear ? 0 : dir * 2))
                bad = 1;
        }
        LowControl c;
        low_finish(&s, &c);
        if (c.mode != (gear ? 4u : 0u)) bad = 1;
        if (gear && (c.drive[0].scale != 1 || c.drive[1].scale != 0 || c.drive[1].ground)) bad = 1;
        if (s.is_auto && (fabsf(c.up - 3.f / .7f) > .001f || c.start < c.up * 1.12f)) bad = 1;
        if (gear < 0) {
            float axis[3] = { 1 }, ang[3] = { 2 }, lin[3] = { 1 };
            low_scale(&c, 1, axis, ang, lin);
            if (ang[0] != 2 || lin[0] != 1) bad = 1;
            ang[0] = 0;
            low_scale(&c, 1, axis, ang, lin);
            if (lin[0] != 0) bad = 1;
        }
    }
    /* H is the last slot. Ownership must survive coasting, braking and speed changes. */
    float gears[8] = { 0 };
    *(uintptr_t *)(a + OFF_ACT_GEARS_BEG) = (uintptr_t)gears;
    *(uintptr_t *)(a + OFF_ACT_GEARS_END) = (uintptr_t)(gears + 8);
    s.gear = 7;
    s.is_auto = 0;
    *(int *)(a + OFF_ACT_GEAR) = 7;
    for (unsigned step = 0; step < 9; step++) {
        sr_wr_f32((uintptr_t)body[0], OFF_BODY_ANGVEL, step == 3 ? 2.f : 20.f);
        act[OFF_ACT_HANDBRAKE] = step == 4;
        *(uintptr_t *)(a + OFF_ACT_GEARS_END) = (uintptr_t)(gears + (step == 2 ? 7 : 8));
        sr_wr_f32(sp, 0x3b0, step == 5 ? .1f : 0);
        sr_wr_f32(sp, 0x7c, step == 6 ? 0 : 1);
        act[OFF_ACT_IS_AUTO] = s.is_auto = step == 7;
        for (unsigned i = 0; i < 2; i++) {
            sr_wr_f32(sp, 0x90, 10);
            low_drive_hook(a, (uintptr_t)wheel[i], i, sp);
            float extra = i ? 2 : -10;
            sr_wr_f32(sp, 0x90, extra);
            gear_coast_hook(a, (uintptr_t)wheel[i], 1 - i, sp);
            if (sr_rd_f32(sp, 0x90) != extra) bad = 1;
            gear_coast_hook(a, (uintptr_t)wheel[i], i, sp);
            float expected = i ? 2 : (step == 2) ? -10 : 0;
            if (fabsf(sr_rd_f32(sp, 0x90) - expected) > .001f) bad = 1;
        }
        LowControl out;
        low_finish(&s, &out);
        if (step == 0 && (out.coast != 1 || out.drive[0].extra != -10 || out.drive[0].extra_sent != 0)) bad = 1;
    }
    for (int gear = -1; gear <= 6; gear++) {
        for (int state = 0; state < 4; state++) {
            s.gear = gear;
            *(int *)(a + OFF_ACT_GEAR) = gear;
            act[OFF_ACT_IS_AUTO] = s.is_auto = gear == 1 ? state == 0 : gear != 0;
            sr_wr_f32(a, OFF_ACT_LOW_MULT, state == 1 ? .2f : state == 2 ? .45f : 1);
            sr_wr_f32(sp, 0x7c, state == 1 ? 0 : 1);
            sr_wr_f32(sp, 0x3b0, state == 2 ? .3f : 0);
            act[OFF_ACT_HANDBRAKE] = state == 3;
            float dir = gear < 0 ? -1 : 1;
            for (unsigned i = 0; i < 2; i++) {
                sr_wr_f32(sp, 0x90, dir * 10);
                low_drive_hook(a, (uintptr_t)wheel[i], i, sp);
                float extra = dir * (i ? 2 : -10);
                sr_wr_f32(sp, 0x90, extra);
                gear_coast_hook(a, (uintptr_t)wheel[i], i, sp);
                if (sr_rd_f32(sp, 0x90) != (gear && !i ? 0 : extra)) bad = 1;
            }
            LowControl out;
            low_finish(&s, &out);
            if (gear &&
                (out.mode != 4 || out.coast != 1 || out.drive[0].extra != -10 * dir || out.drive[0].extra_sent != 0))
                bad = 1;
        }
    }
    printf("  [GearCoast] L, A1-A6, R, neutral, pedals and direction %s\n", bad ? "FAIL" : "PASS");
    *(uintptr_t *)(a + OFF_ACT_GEARS_BEG) = *(uintptr_t *)(a + OFF_ACT_GEARS_END) = 0;
    printf("  [H] continuous H, pedals, gear identity and direction %s\n", bad ? "FAIL" : "PASS");
    printf("  [LOW-04] all gears, split traction, reverse, upshift reserve %s\n", bad ? "FAIL" : "PASS");
    low_trial_configure(NULL, 0);
    g_orig_gear_params = orig;
    g_enabled = enable;
    g_on[G_LOW_RANGE_CAP] = cap;
    g_on[G_TIRE_RADIUS] = tire;
    printf("  [LOW-02] drive loop and fallback %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_low_governor(void)
{
    if (test_low_pass()) return 1;
    LowControl c = { 0 };
    float axis[] = { 0, 0, 1 }, a[] = { 0, 0, 10 }, b[] = { 3, 4, 0 };
    float speeds[] = { 4.227f, 4.448f, 4.198f, 4.254f, 4.148f, 4.148f };
    if (!low_curve(speeds, 6, 1.96f, &c) || c.fraction != 0 || fabsf(c.feedback - 4.2125f) > .001f) return 1;
    for (unsigned mode = 1; mode <= 3; mode++) {
        c.mode = mode;
        low_scale(&c, 0, axis, a, b);
        if (c.drive[0].sent != (mode == 3 ? 0 : 10) || c.drive[0].pushed != (mode == 3 ? 0 : 5)) return 1;
    }
    float pair[] = { 1.9f, 1.7f };
    if (!low_curve(pair, 2, 2, &c) || fabsf(c.fraction - .5f) > .0001f) return 1;
    a[2] = 10;
    b[0] = 4;
    low_scale(&c, 0, axis, a, b);
    if (fabsf(a[2] - 5) > .001f || fabsf(b[0] - 2) > .001f) return 1;
    a[2] = -10;
    low_scale(&c, 0, axis, a, b);
    if (a[2] != -10) return 1;
    c.mode = 4;
    c.direction = 1;
    c.drive[0].scale = .5f;
    a[2] = -1e-7f;
    low_scale(&c, 0, axis, a, b);
    if (fabsf(b[0] - 1) > .001f) return 1;
    a[2] = -.1f;
    low_scale(&c, 0, axis, a, b);
    if (fabsf(b[0] - 1) > .001f || a[2] != -.1f) return 1;
    pair[0] = pair[1] = 1.6f;
    if (!low_curve(pair, 2, 2, &c) || c.fraction != 1) return 1;
    pair[1] = 8;
    if (low_curve(pair, 2, 2, &c) || low_curve(pair, 1, 2, &c) || low_curve(pair, 2, 0, &c)) return 1;
    printf("  [LOW-02] median, rejection, A/B/C, paired impulses PASS\n");
    return 0;
}
