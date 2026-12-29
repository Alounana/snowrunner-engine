/* Exercise both hook ABIs, row advances, stale runtime exclusion and per-step reset. */
static uintptr_t saddle_test_image;
static unsigned saddle_mode;
static unsigned saddle_messages;
static char saddle_line[768];
static void saddle_sink(int trace, int ts, const char *s, unsigned n)
{
    (void)ts;
    if (strstr(s, "[SADDLE")) ++saddle_messages;
    if (trace && n < sizeof saddle_line && strstr(s, "[SADDLE]")) {
        memcpy(saddle_line, s, n);
        saddle_line[n] = 0;
    }
}
static uintptr_t __fastcall saddle_fake_export(uintptr_t info, uintptr_t src, uintptr_t row, uintptr_t bodies)
{
    (void)info;
    (void)bodies;
    uintptr_t rt = sr_rd_ptr(row, 8);
    for (unsigned i = 0; i < 3; i++)
        *(float *)(rt + 120 + i * 8) = sr_rd_f32(src, i * 4);
    if (saddle_mode == 4) *(float *)(rt + 120) = 0;
    return 123;
}
static uintptr_t __fastcall saddle_fake_world(uintptr_t world, uintptr_t queue, uintptr_t pool, float dt)
{
    (void)queue;
    (void)pool;
    uintptr_t truck[512] = { 0 }, tr[512] = { 0 }, inst[16] = { 0 }, link[12] = { 0 }, data[60] = { 0 },
              body[100] = { 0 }, other[100] = { 0 };
    uintptr_t model[2][100] = { { 0 } }, wheel[2][16] = { { 0 } }, wb[2][64] = { { 0 } }, models[2], rt[22] = { 0 },
              contact[2][16] = { { 0 } };
    uintptr_t rows[64] = { 0 };
    float values[5] = { 10, 20, -30, 12, 15 };
    TruckFrameSnapshot s = { .truck = (uintptr_t)truck,
                             .action = (uintptr_t)truck,
                             .is_player = 1,
                             .has_body = 1,
                             .main_body = (uintptr_t)body,
                             .dt = dt,
                             .fwd = { 1, 0, 0 },
                             .wheels_beg = (uintptr_t)models,
                             .n_wheels = 2 };
    body[2] = world;
    truck[0x7d8 / 8] = (uintptr_t)tr;
    tr[0x7d0 / 8] = s.truck;
    *(uint32_t *)((char *)tr + 0xe14) = 1;
    tr[0x808 / 8] = (uintptr_t)inst;
    inst[2] = world;
    inst[3] = (uintptr_t)data;
    inst[5] = (uintptr_t)other;
    inst[6] = (uintptr_t)body;
    inst[7] = 1;
    inst[12] = (uintptr_t)link;
    link[0] = (uintptr_t)inst;
    link[1] = inst[5];
    link[2] = inst[6];
    link[7] = (uintptr_t)rt;
    data[0] = saddle_test_image + 0x23daab8;
    ((unsigned char *)data)[0x192] = 1;
    rows[0] = 0x801;
    rows[1] = (uintptr_t)rt;
    rows[2] = (uintptr_t)inst;
    rows[4] = 3ull + (15ull << 32);
    for (unsigned i = 0; i < 3; i++) {
        unsigned char *r = (unsigned char *)rows + 48 + 48 * i;
        ((float *)r)[i] = 1;
        r[0] = i == 1 ? 6 : 5;
    }
    for (unsigned i = 0; i < 2; i++) {
        models[i] = (uintptr_t)model[i];
        model[i][OFF_WMODEL_WHEEL / 8] = (uintptr_t)wheel[i];
        wheel[i][3] = (uintptr_t)wb[i];
        *(float *)((char *)wb[i] + OFF_BODY_POS) = i ? -2 : 2;
        contact[i][5 + i] = (uintptr_t)wb[i];
        contact[i][6 - i] = world;
        uintptr_t *h = rows + 24 + i * 10;
        h[0] = 0x2001;
        h[1] = (uintptr_t)rt;
        h[2] = (uintptr_t)contact[i];
        h[4] = 0x14;
        *((float *)(h + 4) + 1) = i ? -1 : 1;
    }
    if (saddle_mode == 5) data[0] = saddle_test_image + 0x23cc8f0;
    saddle_action(&s);
    if (saddle_mode == 3) return 0;
    for (unsigned i = 0; i < (saddle_mode == 1 ? 2u : 1u); i++)
        if (saddle_export_hook(world + 0x2b0, (uintptr_t)values, (uintptr_t)rows, 0) != 123) return 99;
    return saddle_mode == 2 ? 1 : 0;
}
static float saddle_imp[4];
static void saddle_fake_apply(void *motion, const float *imp)
{
    (void)motion;
    memcpy(saddle_imp, imp, sizeof saddle_imp);
}
static int test_saddle_trial(void)
{
    uintptr_t body[100] = { 0 }, vt[32] = { 0 };
    float clock_data[180] = { 0 };
    unsigned status = 0;
    body[2] = (uintptr_t)clock_data;
    body[OFF_BODY_MOTION / 8] = (uintptr_t)vt;
    vt[OFF_MOTION_VT_APPLY_ANG / 8] = (uintptr_t)saddle_fake_apply;
    SaddleKey k = { .world = body[2], .truck = 0x20000, .b = (uintptr_t)body, .seq = 1 };
    TruckFrameSnapshot s = { .truck = k.truck,
                             .main_body = k.b,
                             .gear = 1,
                             .v_fwd = 1,
                             .throttle = 1,
                             .is_player = 1,
                             .dt = 1.f / 240,
                             .fwd = { 1, 0, 0 } };
    float n[3] = { 0, 1, 0 }, j[3] = { 600, 400, 20 };
    for (unsigned i = 0; i < 24; i++) {
        saddle_trial_record(k, s.dt, 0, 400, n, s.fwd, j, 1);
        k.seq++;
        float m = saddle_trial_apply(k, &s, s.dt, &status);
        if (i < 11 && m != 0) return 1;
        if (i >= 11 && (!(m > 0) || saddle_imp[0] != 0 || saddle_imp[1] != 0 || saddle_imp[2] != -m)) return 1;
    }
    if (fabsf(saddle_imp[2] + 100000 * s.dt) > .01f) return 1;
    /* Single-step rear contact solver dip (<=20 kN while still grounded and 50 ms avg >35 kN)
     * must not reset the ramp. */
    if (saddle_trial_record(k, s.dt, 0, 10000 * s.dt, n, s.fwd, j, 1) != SADDLE_READY) return 1;
    k.seq++;
    if (fabsf(saddle_trial_apply(k, &s, s.dt, &status) - 100000 * s.dt) > .01f || status != SADDLE_APPLIED) return 1;
    if (saddle_trial_apply(k, &s, s.dt, &status) != 0) return 1;
    /* Keep the ramp through standstill and creep, allow slight rollback and reject sustained reverse travel. */
    const float speeds[] = { 0, .073f, .2f, -.001f, -.3f };
    for (unsigned i = 0; i < 5; ++i) {
        TruckFrameSnapshot start = s;
        start.v_fwd = speeds[i];
        if (saddle_trial_record(k, s.dt, 0, 400, n, s.fwd, j, 1) != SADDLE_READY) return 1;
        ++k.seq;
        float m = saddle_trial_apply(k, &start, s.dt, &status);
        if (i == 4) {
            if (m != 0 || status != SADDLE_INPUT) return 1;
        } else {
            float expected = 100000 * s.dt * s.dt / .05f * (i + 1);
            if (status != (i == 3 ? SADDLE_RESTART : SADDLE_APPLIED) || fabsf(m - expected) > .001f) return 1;
        }
    }
    for (unsigned mode = 0; mode < 14; mode++) {
        k.seq += 2;
        for (unsigned i = 0; i < 12; i++) {
            saddle_trial_record(k, s.dt, mode == 0 ? 100 : 0, mode == 1 ? 50 : 400, n, s.fwd, j, .2f);
            ++k.seq;
        }
        TruckFrameSnapshot a = s;
        a.v_fwd = 0;
        if (mode == 2) a.v_fwd = -1;
        if (mode == 3) a.brake = 1;
        if (mode == 4) a.is_remote = 1;
        if (mode == 5) k.inst++;
        if (mode == 6) k.seq++;
        if (mode == 7) a.handbrake = 1;
        if (mode == 8) a.throttle = 0;
        if (mode == 9) a.gear = 0;
        if (mode == 10) a.dt *= 2;
        if (mode == 11) k.base++;
        if (mode == 12) a.is_trailer = 1;
        float m = saddle_trial_apply(k, &a, s.dt, &status);
        if (mode == 13 ? fabsf(m - 600 * .2f * s.dt / .05f) > .001f : m != 0) return 1;
    }
    /* Reverse braking with upward pitch, then forward drive during residual rollback. */
    k.seq += 2;
    TruckFrameSnapshot turn = s;
    turn.gear = -1;
    turn.v_fwd = -.29f;
    turn.angvel[2] = .3f;
    for (unsigned i = 0; i < 140; ++i) {
        saddle_trial_record(k, s.dt, 0, 400, n, s.fwd, j, 1);
        ++k.seq;
        turn.throttle = i == 12 ? 0 : 1;
        turn.brake = i == 12 ? 1 : 0;
        if (i >= 14) turn.gear = 1;
        turn.v_fwd = i == 15 ? -.5f : i == 16 ? -.65f : -.29f;
        float amount = saddle_trial_apply(k, &turn, s.dt, &status);
        if (i == 11 || i == 13) {
            if (!(amount > 0 && status == SADDLE_REVERSE && saddle_imp[2] == -amount)) return 1;
        } else if (i == 12) {
            if (!(amount > 0 && status == SADDLE_STOPPING)) return 1;
        } else if (i == 14 || i == 15) {
            if (!(amount > 0 && status == SADDLE_RESTART)) return 1;
        } else if ((i < 14 || i == 16 || i >= 134) && amount != 0)
            return 1;
    }
    k.seq += 2;
    turn = s;
    turn.gear = -1;
    for (unsigned i = 0; i < 40; ++i) {
        turn.v_fwd = i == 38 ? .6f : i % 2 ? -.01f : .01f;
        if (i == 39) { turn.v_fwd = .01f; turn.throttle = 0; turn.angvel[2] = .2f; }
        saddle_trial_record(k, s.dt, 0, 400, n, s.fwd, j, 1);
        ++k.seq;
        float out = saddle_trial_apply(k, &turn, s.dt, &status);
        if (i >= 23 && i <= 38 && fabsf(out - 100000 * s.dt) > .01f) return 1;
        if (i == 39 && out != 0) return 1;
    }
    /* Reverse start, powered travel and rising coasting retain the nose-down sign.
     * Do not apply to forward drift, falling coast, brakes or trailer push. */
    for (unsigned mode = 0; mode < 8; ++mode) {
        k.seq += 2;
        turn = s;
        turn.gear = -1;
        turn.v_fwd = mode == 0 ? 0 : mode == 3 ? .601f : -3.6f;
        turn.throttle = mode == 2 || mode == 4 ? 0 : 1;
        turn.angvel[2] = mode == 2 ? .06f : -.02f;
        turn.handbrake = mode == 5;
        turn.brake = mode == 6 ? 1 : 0;
        float slots_r[3] = { mode == 7 ? -600 : 600, 400, 20 };
        for (unsigned i = 0; i < 12; ++i) {
            saddle_trial_record(k, s.dt, 0, 400, n, s.fwd, slots_r, 1);
            ++k.seq;
        }
        float amount = saddle_trial_apply(k, &turn, s.dt, &status);
        if (mode < 3 ? !(amount > 0 && status == SADDLE_REVERSE && saddle_imp[2] == -amount) : amount != 0) return 1;
    }
    turn = s;
    turn.fwd[1] = .2f;
    turn.fwd[0] = sqrtf(.96f);
    turn.angvel[2] = .1f;
    for (int mode = 0; mode < 3; ++mode) {
        k.seq += 2;
        turn.angvel[2] = mode == 2 ? -.1f : .1f;
        for (unsigned i = 0; i < 12; ++i) {
            float load = mode == 1 ? 10000 : 11000 - 100 * i;
            saddle_trial_record(k, s.dt, load * s.dt, 400, n, turn.fwd, j, 1);
            ++k.seq;
        }
        float amount = saddle_trial_apply(k, &turn, s.dt, &status);
        if (mode == 0 ? !(amount > 0 && status == SADDLE_EARLY) : amount != 0) return 1;
    }
    /* Warm up and wrap the history at each supported frequency. */
    const unsigned rates[] = { 60, 120, 180, 240, 300, 360 };
    for (unsigned hz = 0; hz < 6; ++hz) {
        TruckFrameSnapshot pull = s;
        pull.throttle = .20f;
        pull.dt = 1.f / rates[hz];
        k.seq += 2;
        for (unsigned i = 0; i < rates[hz] / 20 + 24; ++i) {
            unsigned r = saddle_trial_record(k, pull.dt, 0, 90000 * pull.dt, n, pull.fwd, j, 1);
            if (r != (i + 1 < rates[hz] / 20 ? SADDLE_WARMUP : SADDLE_READY)) return 1;
            ++k.seq;
        }
        if (!(saddle_trial_apply(k, &pull, pull.dt, &status) > 0 && status == SADDLE_APPLIED)) return 1;
    }
    /* Real slope sample 61117, tested with both sides of a float time boundary. */
    const float times[] = { 32, 64, 128, 192, 255, 256, 300 };
    const float slope[] = { -.5505f, .8348f, 0 }, slots[] = { 158.62f, 398.41f, 5.97f };
    s.fwd[0] = .7343f;
    s.fwd[1] = .6764f;
    s.fwd[2] = .0578f;
    const float nominal = s.dt;
    for (unsigned m = 0; m < sizeof times / sizeof times[0]; m++) {
        k.seq += 2;
        clock_data[0x2a0 / 4] = times[m];
        s.dt = (times[m] + nominal) - times[m];
        if (fabsf(s.dt - nominal) < 1e-6f || !saddle_step_matches(nominal, s.dt, times[m])) return 1;
        for (unsigned i = 0; i < 12; i++) {
            unsigned r = saddle_trial_record(k, nominal, 0, 383.64f, slope, s.fwd, slots, 1.287f);
            if (r != (i < 11 ? SADDLE_WARMUP : SADDLE_READY)) return 1;
            ++k.seq;
        }
        float impulse = saddle_trial_apply(k, &s, nominal, &status);
        if (!(impulse > 0 && status == SADDLE_APPLIED && saddle_imp[2] < 0)) return 1;
        saddle_trial_record(k, nominal, 0, 383.64f, slope, s.fwd, slots, 1.287f);
        ++k.seq;
        if (saddle_trial_apply(k, &s, nominal * 2, &status) != 0 || status != SADDLE_GAP) return 1;
    }
    if (saddle_step_matches(nominal, nominal + .0001f, 128) || saddle_step_matches(nominal, NAN, 32)) return 1;
    printf("[unit] saddle MT nominal vs quantized action dt PASS\n");
    s.dt = nominal;
    s.fwd[0] = 1;
    s.fwd[1] = s.fwd[2] = 0;
    for (unsigned mode = 0; mode < 3; mode++) {
        j[0] = mode == 0 ? -100 : mode == 1 ? 0 : 200;
        if (mode == 2) n[1] = 0;
        saddle_trial_record(k, s.dt, 0, 400, n, s.fwd, j, 1);
        ++k.seq;
        if (saddle_trial_apply(k, &s, s.dt, &status) != 0) return 1;
    }
    return 0;
}

static int test_saddle(uintptr_t image)
{
    SaddleWorldFn w = saddle_world_orig;
    SaddleExportFn e = saddle_export_orig;
    int old = g_log_on, en = g_enabled, diag = saddle_diag_on, bad = 0;
    saddle_diag_on = 1;
    g_enabled = 1;
    g_log_on = 1;
    saddle_test_image = image;
    saddle_world_orig = saddle_fake_world;
    saddle_export_orig = saddle_fake_export;
    twk_set_log_sink(saddle_sink);
    const char *expect[] = { "/10000/0/7/1/", "/10000/2/7/2/",  "/10000/16/7/1/",
                             "/10000/4/0/0/", "/10000/64/7/1/", "/10000/12/0/0/" };
    for (saddle_mode = 0; saddle_mode < 6; saddle_mode++) {
        saddle_line[0] = 0;
        if (saddle_world_hook(image, 0, 0, .01f) != (saddle_mode == 2) || !strstr(saddle_line, expect[saddle_mode]) ||
            (!saddle_mode &&
             (!strstr(saddle_line, "/1000/2000/-3000/-1000/") || !strstr(saddle_line, "/1200/1500/3/1200/1500")))) {
            printf("[unit] saddle mode=%u %s\n", saddle_mode, saddle_line);
            bad = 1;
        }
    }
    if (!saddle_messages) bad = 1;
    saddle_diag_on = 0;
    saddle_messages = 0;
    saddle_mode = 0;
    if (saddle_world_hook(image, 0, 0, .01f) != 0) bad = 1;
    bad |= test_saddle_trial();
    if (saddle_messages) bad = 1;
    saddle_diag_on = diag;
    saddle_world_orig = w;
    saddle_export_orig = e;
    twk_set_log_sink(NULL);
    g_log_on = old;
    g_enabled = en;
    printf("[unit] saddle step/export %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
