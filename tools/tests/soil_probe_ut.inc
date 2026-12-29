/* Native stand-in executes the two lock-side callbacks, with an unrelated
 * nested frame and fixed grid changes. Exercise the native minimum and lock-side correction. */
static unsigned soil_calls, soil_lines, soil_mode;
static int soil_permission;
static int soil_quiet(void)
{
    return soil_permission > 0 && --soil_permission >= 0;
}
static char soil_csv[768];
static void soil_capture(int channel, int ts, const char *line, unsigned n)
{
    if (channel != 5 || ts || n >= sizeof(soil_csv)) return;
    memcpy(soil_csv, line, n);
    soil_csv[n] = 0;
    ++soil_lines;
}

static unsigned char soil_fake(uintptr_t b, const float *point, float d)
{
    uintptr_t frame[48] = { 0 }, unrelated[48] = { 0 };
    float weights[4] = { .25f, .75f, 0, 0 };
    frame[0x160 / 8] = b;
    frame[0x168 / 8] = (uintptr_t)point;
    memcpy(frame + 0x80 / 8, weights, sizeof(weights));
    SoilGate gate = { 10.75f / 49, 20.25f / 49, .2f, 42, 17, 1 };
    if (soil_mode >= 5) {
        gate.cover = 0;
        gate.limited = 0;
    }
    ++soil_calls;
    soil_gate_hook((const unsigned char *)unrelated, 10, 20, &gate);
    soil_gate_hook((const unsigned char *)frame, soil_mode == 3 ? 0 : 10, 20, &gate);
    if (soil_mode != 5) soil_end_hook((const unsigned char *)unrelated, 1);
    if (soil_mode == 1 || soil_mode >= 5) {
        unsigned char *q = (unsigned char *)sr_rd_ptr(b, 0x118) + 20 * 49 + 10;
        q[0] += (unsigned char)d;
        q[1]++;
        q[-49] += 3;
        q[-48] += 4;
    }
    if (soil_mode == 4) ((uintptr_t *)b)[0x118 / 8] = 0;
    soil_end_hook((const unsigned char *)frame, soil_mode != 0);
    return (unsigned char)(soil_mode != 0);
}

static int test_soil_probe(void)
{
    uintptr_t block[48] = { 0 }, world[32] = { 0 }, wheel[96] = { 0 }, body[64] = { 0 };
    unsigned char q[49 * 49] = { 0 };
    float pt[3] = { 0 };
    int old_log = g_log_on, old_prof = g_offroad_prof, bad = 0;
    g_log_on = g_offroad_prof = 1;
    twk_set_log_sink(soil_capture);
    soil_probe_flush(NULL);
    OffroadWinRow row = { .t_ms = 500, .truck_lo = 0x1234 };
    block[0] = (uintptr_t)world;
    world[0xa0 / 8] = 1;
    block[0x118 / 8] = (uintptr_t)q;
    block[0x120 / 8] = 49ULL | (49ULL << 32);
    wheel[OFF_WHEEL_WHEEL_BODY / 8] = (uintptr_t)body;
    q[20 * 49 + 10] = 8;
    ride_bind(2, (uintptr_t)body);
    soil_calls = soil_lines = 0;
    for (unsigned j = 0; j < 3; j++) {
        soil_mode = (j + 1) % 3;
        bad |= soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake) != (soil_mode != 0);
    }
    soil_probe_flush(&row);
    bad |= soil_lines != 1 || soil_calls != 3 || !strstr(soil_csv, ",10,20,250000,-250000,") ||
           !strstr(soil_csv, ",2000,2500,7500,0,0,42,17,1,1,1,8,0,0,0,2,1,3,4,1,1,1,1");
    if (bad) printf("soil first sample: %s\n", soil_csv);
    soil_mode = 0;
    soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake);
    soil_probe_flush(&row);
    bad |= soil_lines != 2 || !strstr(soil_csv, ",1,1,0,10,1,3,4,0,0,0,0,1,0,0,0");
    for (soil_mode = 3; soil_mode <= 4; soil_mode++)
        soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake);
    soil_mode = 2;
    soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake);
    soil_probe_flush(NULL);
    ride_bind(2, 0);
    soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake);
    soil_probe_flush(&row);
    bad |= soil_calls != 8 || soil_lines != 2;
    int prior_limit = g_soil_rut_limit;
    int enabled = g_enabled, smooth = g_on[G_TERRAIN_SMOOTH];
    g_enabled = g_on[G_TERRAIN_SMOOTH] = g_soil_rut_limit = 1;
    g_offroad_prof = g_log_on = 0;
    block[0x118 / 8] = (uintptr_t)q;
    ride_bind(2, (uintptr_t)body);
    /* No monitor, active network, and network detected during the native call. */
    for (int state = -1; state <= 1; state++) {
        soil_set_local_guard(state < 0 ? NULL : soil_quiet);
        soil_permission = state;
        memset(q, 0, sizeof(q));
        q[990] = 8;
        soil_mode = 5;
        bad |= !soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake);
        bad |= q[990] != 10;
    }
    soil_permission = 1000;
    for (int water = 0; water < 2; ++water) {
        const float depths[] = { .039f, .04f, .041f, .095f, .15f, .024f, .025f, .026f, .058f, .09f };
        for (int i = 0; i < 5; ++i) {
            memset(q, 0, sizeof(q));
            q[990] = 8;
            soil_mode = 5;
            sr_wr_f32((uintptr_t)wheel, OFF_WHEEL_MUD_DEPTH, water ? 0 : depths[i]);
            sr_wr_f32((uintptr_t)wheel, OFF_WHEEL_WATER_DEPTH, water ? depths[i+5] : 0);
            bad |= !soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake);
            bad |= q[990] != (i < 3 ? 9 : 10);
        }
    }
    sr_wr_f32((uintptr_t)wheel, OFF_WHEEL_WATER_DEPTH, 0);
    for (int mode = 0; mode < 8; mode++) {
        memset(q, 0, sizeof(q));
        unsigned char *p = q + 20 * 49 + 10;
        p[0] = mode == 1 ? 0 : mode == 2 ? 20 : 8;
        if (mode == 3) p[-1] = 10;
        sr_wr_f32((uintptr_t)wheel, OFF_WHEEL_MUD_DEPTH, mode == 4 ? .1f : mode == 6 ? .0001f : 0);
        soil_mode = mode == 5 ? 1 : mode == 7 ? 6 : 5;
        int d = mode == 6 ? 1 : 2, expected = p[0] + d - (mode == 0 || mode == 6);
        bad |= !soil_wheel_hook((uintptr_t)block, pt, (float)d, (uintptr_t)wheel, soil_fake);
        bad |= p[0] != expected || p[1] != 1 || p[-49] != 3 || p[-48] != 4;
    }
    /* Mud 14 cm, water 0, high strength 3, isolated spike reaching center cap 20 must remain reachable. */
    memset(q, 0, sizeof(q));
    q[20 * 49 + 10] = 17;
    sr_wr_f32((uintptr_t)wheel, OFF_WHEEL_MUD_DEPTH, .14f);
    sr_wr_f32((uintptr_t)wheel, OFF_WHEEL_WATER_DEPTH, 0);
    soil_mode = 5;
    bad |= !soil_wheel_hook((uintptr_t)block, pt, 3, (uintptr_t)wheel, soil_fake);
    bad |= q[20 * 49 + 10] != 19;
    sr_wr_f32((uintptr_t)wheel, OFF_WHEEL_MUD_DEPTH, 0);
    g_log_on = g_offroad_prof = 1;
    soil_mode = 5;
    memset(q, 0, sizeof(q));
    q[20 * 49 + 10] = 8;
    soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake);
    soil_wheel_hook((uintptr_t)block, pt, 2, (uintptr_t)wheel, soil_fake);
    soil_probe_flush(&row);
    bad |= soil_lines != 3 || !strstr(soil_csv, ",1,1,3,4,0,0,2,2,2,1");
    ride_bind(2, 0);
    g_enabled = enabled;
    g_on[G_TERRAIN_SMOOTH] = smooth;
    soil_set_local_guard(NULL);
    g_soil_rut_limit = prior_limit;
    twk_set_log_sink(NULL);
    g_log_on = old_log;
    g_offroad_prof = old_prof;
    printf("[unit] soil native forwarding, grid and generation: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
