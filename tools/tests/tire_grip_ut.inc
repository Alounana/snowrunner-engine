#define GRIP_CHECK(q)                                                                                                  \
    do {                                                                                                               \
        if (!(q)) {                                                                                                    \
            printf("[unit] R4 FAIL line %d %s\n", __LINE__, #q);                                                       \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
#define GRIP_F(b, o) (*(float *)((uintptr_t)(b) + (o)))
#define GRIP_P(b, o) (*(uintptr_t *)((uintptr_t)(b) + (o)))

static float grip_test_ratio(TireMotion m)
{
    return tire_ellipse_ratio(tire_grip_target(&m), 1, 1.55f);
}
static int grip_curves(void)
{
    TireMotion m = { .speed = 18, .forward = 18, .xml = 2, .upright = 1, .driven = 1, .throttle = 1 };
    float straight = grip_test_ratio(m);
    m.steer = .8f;
    m.yaw = .45f;
    m.beta = .23f;
    m.angle = .19f;
    float corner = grip_test_ratio(m);
    m.spin = .38f;
    float rear = grip_test_ratio(m);
    for (int kmh = 15; kmh <= 75; kmh += 15) {
        TireMotion t = m;
        t.speed = t.forward = kmh / 3.6f;
        float expected = kmh <= 30 ? 1 : kmh >= 60 ? rear : (1 + rear) * .5f;
        GRIP_CHECK(fabsf(grip_test_ratio(t) - expected) < 1e-6f);
    }
    TireMotion loaded = m;
    loaded.outward = .30f;
    TireGrip outside = tire_grip_target(&loaded);
    TireGrip settled = tire_grip_target(&m);
    GRIP_CHECK(fabsf(settled.blend - .92f) < .001f && outside.blend == 1);
    GRIP_CHECK(fabsf(tire_ellipse_ratio(settled, 1, 10) - .4664f) < .001f);
    loaded = m;
    loaded.handbrake = 1;
    GRIP_CHECK(tire_grip_target(&loaded).blend == 1);
    loaded.handbrake = 0;
    loaded.asphalt = 1;
    GRIP_CHECK(tire_grip_target(&loaded).blend == 1);
    m.front = 1;
    float front = grip_test_ratio(m);
    GRIP_CHECK(straight < 1 && straight > .85f && rear < corner && rear < front && front < straight);
    m.front = 0;
    m.asphalt = 1;
    m.xml = 1.5f;
    GRIP_CHECK(grip_test_ratio(m) > rear);
    m.asphalt = 0;
    m.xml = 2;
    m.scout = 1;
    float power = grip_test_ratio(m);
    GRIP_CHECK(power < rear);
    m.beta = .95f;
    GRIP_CHECK(grip_test_ratio(m) > power);
    m.beta = .23f;
    m.throttle = 0;
    GRIP_CHECK(grip_test_ratio(m) > power);
    m.handbrake = 1;
    GRIP_CHECK(grip_test_ratio(m) < rear);
    m.handbrake = 0;
    m.throttle = 1;
    m.scout = 0;
    for (int sweep = 0; sweep < 3; sweep++) {
        TireMotion t = m;
        float last = 0, biggest = 0;
        for (int i = 0; i <= 1000; i++) {
            if (sweep == 0) t.speed = t.forward = i * .020f;
            if (sweep == 1) t.mud = i * .00025f;
            if (sweep == 2) t.water = i * .0002f;
            float ratio = grip_test_ratio(t);
            GRIP_CHECK(ratio >= .249f && ratio <= 1);
            if (i) biggest = fmaxf(biggest, fabsf(last - ratio));
            last = ratio;
        }
        GRIP_CHECK(biggest < .009f);
        if (sweep) GRIP_CHECK(last == 1);
        printf("[unit] R4 sweep %d peak adjacent ratio delta %.6f\n", sweep, biggest);
    }
    TireGrip target = tire_grip_target(&m), reference = { 0 };
    GRIP_CHECK(tire_ellipse_ratio(target, 1, .15f) == 1);
    for (int hz = 60; hz <= 360; hz += 60) {
        TireGrip grip = { 0 };
        for (int i = 0; i < hz / 10; i++)
            grip = tire_grip_step(grip, target, 1.f / hz);
        TireMotion exit = m;
        exit.steer = exit.beta = exit.yaw = exit.angle = exit.throttle = exit.spin = 0;
        TireGrip recover = tire_grip_target(&exit);
        float before = tire_ellipse_ratio(grip, 1, 1.55f);
        for (int i = 0; i < hz / 10; i++) {
            grip = tire_grip_step(grip, recover, 1.f / hz);
            float after = tire_ellipse_ratio(grip, 1, 1.55f);
            GRIP_CHECK(after >= before && after - before < .10f);
            before = after;
        }
        if (hz == 60) reference = grip;
        GRIP_CHECK(fabsf(reference.mu - grip.mu) < 1e-5f && fabsf(reference.blend - grip.blend) < 1e-5f &&
                   fabsf(reference.drift - grip.drift) < 1e-5f);
        exit.water = .20f;
        GRIP_CHECK(tire_grip_step(grip, tire_grip_target(&exit), 1.f / hz).blend == 0);
    }
    printf("[unit] R4 normalized limits straight=%.3f turn=%.3f spinning rear=%.3f front=%.3f scout=%.3f\n", straight,
           corner, rear, front, power);
    return 0;
}

static int grip_soil(void)
{
    _Alignas(16) unsigned char wheel[1024] = { 0 }, body[1024] = { 0 };
    uintptr_t w = (uintptr_t)wheel, b = (uintptr_t)body;
    GRIP_F(w, OFF_WHEEL_FORWARD) = GRIP_F(w, OFF_WHEEL_AXLE + 8) = 1;
    GRIP_F(w, OFF_WHEEL_RADIUS_EFF) = .5f;
    GRIP_F(w, OFF_WHEEL_ANGVEL) = 20;
    GRIP_F(b, OFF_BODY_LINVEL) = 10;
    TireMotion m = { 0 };
    float fwd[3];
    GRIP_CHECK(tire_motion_sample(&m, w, b, fwd) && !m.spin && !m.angle);
    float soft = tire_soil_tau(w, b, .5f, .015f, .96f);
    GRIP_CHECK(fabsf(soft - .43f) < 1e-6f);
    GRIP_CHECK(tire_soil_tau(w, b, .5f, .10f, 1) == .5f && tire_soil_tau(w, b, .5f, .01f, .4f) == .5f);
    GRIP_F(b, OFF_BODY_LINVEL + 4) = 5;
    GRIP_CHECK(tire_motion_sample(&m, w, b, fwd) && !m.spin && !m.angle);
    GRIP_CHECK(tire_soil_tau(w, b, .5f, .01f, 1) == .5f);
    /* The same vertical speed is normal on an uphill track. */
    GRIP_F(w, OFF_WHEEL_UP) = -.4472136f;
    GRIP_F(w, OFF_WHEEL_UP + 4) = .8944272f;
    GRIP_CHECK(tire_soil_tau(w, b, .5f, .01f, .8944272f) < .5f);
    GRIP_F(w, OFF_WHEEL_UP) = 0;
    GRIP_F(w, OFF_WHEEL_UP + 4) = 1;
    GRIP_F(b, OFF_BODY_LINVEL + 4) = 0;
    GRIP_F(b, OFF_BODY_LINVEL + 8) = 2;
    GRIP_F(w, OFF_WHEEL_ANGVEL) = 30;
    GRIP_CHECK(tire_motion_sample(&m, w, b, fwd) && m.spin > .32f && m.angle > .18f);
    wheel[OFF_WHEEL_ASPHALT] = 1;
    GRIP_CHECK(tire_soil_tau(w, b, .5f, .01f, 1) == .5f);
    wheel[OFF_WHEEL_ASPHALT] = 0;
    wheel[OFF_WHEEL_ON_ICE] = 1;
    GRIP_CHECK(tire_soil_tau(w, b, .5f, .01f, 1) == .5f);
    wheel[OFF_WHEEL_ON_ICE] = 0;
    GRIP_F(w, OFF_WHEEL_MUD_DEPTH) = .1f;
    GRIP_CHECK(tire_soil_tau(w, b, .5f, .01f, 1) < .5f);
    GRIP_F(w, OFF_WHEEL_MUD_DEPTH) = .15f;
    GRIP_CHECK(tire_soil_tau(w, b, .5f, .01f, 1) == .5f);
    GRIP_F(w, OFF_WHEEL_AXLE + 8) = 0;
    GRIP_CHECK(!tire_motion_sample(&m, w, b, fwd));
    return 0;
}

/* Mock the existing 2D and 3D contact builder. Check the actual emitted
 * ellipse, not just the desired coefficients at the action step. */
static int grip_block_size;
static void *__fastcall grip_mock_build(void *atom, void *query, unsigned char header, void **out)
{
    (void)query;
    (void)header;
    unsigned char *p = *out;
    memset(p, 0, grip_block_size);
    float *rows = (float *)p;
    int is3 = grip_block_size == 160;
    rows[0] = rows[14] = 1;
    rows[3] = .12f;
    rows[15] = .18f;
    rows[is3 ? 33 : 25] = 1.55f;
    GRIP_P(p, is3 ? 144 : 104) = (uintptr_t)atom + 16;
    p[0] = is3 ? 27 : 26;
    *out = p + grip_block_size;
    return atom;
}
static int grip_solver(void)
{
    static _Alignas(16) unsigned char truck[8192], action[4096], chassis[4096], main[1024], model[2048], wheel[2048],
        wb[1024];
    _Alignas(16) unsigned char atom[128] = { 0 }, query[128] = { 0 }, output[160] = { 0 };
    _Alignas(16) float acc[32] = { 0 }, ground[32] = { 0 };
    uintptr_t vec[1] = { (uintptr_t)model };
    TruckFrameSnapshot sn = { 0 };
    TruckContext ctx = { 0 };
    GripReport report = { 0 };
    sn.truck = (uintptr_t)truck;
    sn.chassis = (uintptr_t)chassis;
    sn.main_body = (uintptr_t)main;
    sn.action = (uintptr_t)action;
    sn.wheels_beg = (uintptr_t)vec;
    sn.wheels_end = (uintptr_t)(vec + 1);
    sn.gear = sn.is_player = sn.has_body = 1;
    sn.flags = 0x200;
    sn.dt = 1.f / 240;
    sn.throttle = 1;
    GRIP_F(main, OFF_BODY_XFORM_C0) = GRIP_F(main, OFF_BODY_XFORM_C1 + 4) = 1;
    GRIP_F(main, OFF_BODY_LINVEL) = GRIP_F(wb, OFF_BODY_LINVEL) = 12;
    GRIP_F(main, OFF_BODY_LINVEL + 8) = GRIP_F(wb, OFF_BODY_LINVEL + 8) = 3;
    GRIP_F(action, OFF_ACT_STEER_IN) = .8f;
    GRIP_P(model, OFF_WMODEL_WHEEL) = (uintptr_t)wheel;
    GRIP_P(wheel, OFF_WHEEL_WHEEL_BODY) = (uintptr_t)wb;
    GRIP_F(wheel, OFF_WHEEL_FORWARD) = GRIP_F(wheel, OFF_WHEEL_AXLE + 8) = 1;
    wheel[OFF_WHEEL_GROUNDED] = 1;
    g_orig_contact_build_jac = grip_mock_build;
    g_on[G_CORNER_SLIP] = g_offroad_prof = 1;
    g_on[G_MUD_THRUST_FIX] = g_scout_drift_on = g_trace_log = 0;
    aniso_slip_reset();
    for (int i = 0; i < 100; i++)
        corner_slip_aniso_step(&ctx, &sn, &report);
    GRIP_CHECK(report.dirt == 100 && !report.road && report.drift > 0 && g_aniso_active_cnt == 1);
    float prior_drift = report.drift;
    wheel[OFF_WHEEL_GROUNDED] = 0;
    for (int i = 0; i < 4; ++i)
        corner_slip_aniso_step(&ctx, &sn, &report);
    GRIP_CHECK(g_aniso_active_cnt == 0);
    wheel[OFF_WHEEL_GROUNDED] = 1;
    report = (GripReport){ 0 };
    corner_slip_aniso_step(&ctx, &sn, &report);
    GRIP_CHECK(report.drift >= prior_drift && g_aniso_active_cnt == 1);
    *(uint16_t *)(atom + 4) = *(uint16_t *)(atom + 6) = 1;
    atom[10] = 16;
    GRIP_F(atom, 48 + 20) = GRIP_F(atom, 80) = 1;
    GRIP_F(query, 0x18) = GRIP_F(query, 0x24) = 1;
    acc[15] = .01f;
    for (int mode = 0; mode < 8; mode++) {
        int swap = mode == 1;
        grip_block_size = swap ? 160 : 112;
        GRIP_P(query, swap ? 0x48 : 0x40) = (uintptr_t)wb + OFF_BODY_XFORM_C0;
        GRIP_P(query, swap ? 0x40 : 0x48) = (uintptr_t)main + OFF_BODY_XFORM_C0;
        GRIP_P(query, swap ? 0x30 : 0x38) = (uintptr_t)ground;
        GRIP_P(query, swap ? 0x38 : 0x30) = (uintptr_t)acc;
        ground[15] = mode == 2 ? .01f : 0;
        GRIP_F(atom, 16 + 24) = mode == 3 ? .5f : mode == 1 ? .001f : 0;
        if (mode == 4) twk_offroad_prof_toggle_baseline();
        if (mode == 5) wheel[OFF_WHEEL_ON_ICE] = 1;
        if (mode == 6) {
            wheel[OFF_WHEEL_ON_ICE] = 0;
            sn.gear = -1;
        }
        if (mode == 7) {
            sn.gear = 1;
            GRIP_F(wheel, OFF_WHEEL_WATER_DEPTH) = .21f;
        }
        if (mode >= 5) corner_slip_aniso_step(&ctx, &sn, &report);
        void *out = output;
        void *ret = contact_aniso_build_hook(atom, query, 0, &out);
        if (mode == 4) twk_offroad_prof_toggle_baseline();
        GRIP_CHECK(ret == atom && out == output + grip_block_size);
        float *rows = (float *)output;
        GRIP_CHECK(output[0] == (swap ? 27 : 26) && rows[swap ? 33 : 25] == 1.55f);
        if (mode < 2) {
            GRIP_CHECK(rows[14] < -.4f && rows[14] > -.9f);
            GRIP_CHECK(fabsf(rows[3] - .12f) < 1e-5f && fabsf(rows[15] - .18f * rows[14]) < 1e-5f);
            GRIP_CHECK(fabsf(rows[19] * rows[14] * rows[14] - 100) < .01f);
        } else
            GRIP_CHECK(rows[14] == 1 && rows[15] == .18f);
    }
    tire_drain_contacts(&report);
    GRIP_CHECK(report.applied == 2 && report.reduction > .1f && report.reduction < .60f);
    GRIP_F(wheel, OFF_WHEEL_WATER_DEPTH) = 0;
    for (int i = 0; i < 100; i++)
        corner_slip_aniso_step(&ctx, &sn, &report);
    wheel[OFF_WHEEL_GROUNDED] = 0;
    for (int i = 0; i < 30; i++)
        corner_slip_aniso_step(&ctx, &sn, &report);
    wheel[OFF_WHEEL_GROUNDED] = 1;
    report = (GripReport){ 0 };
    corner_slip_aniso_step(&ctx, &sn, &report);
    GRIP_CHECK(report.drift > 0 && report.drift < prior_drift * .15f);
    GRIP_F(main, OFF_BODY_LINVEL) = 7;
    report = (GripReport){ 0 };
    corner_slip_aniso_step(&ctx, &sn, &report);
    GRIP_CHECK(report.drift == 0 && g_aniso_active_cnt == 0);
    return 0;
}
static int test_tire_grip(void)
{
    contact_build_jac_fn saved = g_orig_contact_build_jac;
    twk_cfg_reset_defaults();
    int bad = grip_curves();
    bad |= grip_soil();
    bad |= grip_solver();
    aniso_slip_reset();
    g_orig_contact_build_jac = saved;
    twk_cfg_reset_defaults();
    printf("[unit] R4 soil, combined slip and solver integration: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
#undef GRIP_F
#undef GRIP_P
#undef GRIP_CHECK
