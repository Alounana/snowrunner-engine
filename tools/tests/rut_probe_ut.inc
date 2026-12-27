/* Exercise the native observation path with local backing arrays. */
static char rut_ut_line[1024];
static unsigned rut_ut_lines;

static void rut_ut_capture(int channel, int timestamp, const char *s, unsigned n)
{
    if (channel != 4 || timestamp || n >= sizeof(rut_ut_line)) return;
    memcpy(rut_ut_line, s, n);
    rut_ut_line[n] = 0;
    rut_ut_lines++;
}

#define RP_CHECK(expr)                                                                                                 \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            printf("[unit] rut probe FAIL %d %s\n%s\n", __LINE__, #expr, rut_ut_line);                                 \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static int rut_probe_cases(void)
{
    uintptr_t hf[32] = { 0 }, block[48] = { 0 }, world[32] = { 0 }, desc[20] = { 0 };
    uintptr_t material[52] = { 0 };
    unsigned char grid[49 * 49] = { 0 };
    float scale[3] = { .5f, 1, .5f }, wheel[160] = { 0 }, body[160] = { 0 };
    hf[0x90 / 8] = (uintptr_t)block;
    block[0] = (uintptr_t)world;
    block[0x110 / 8] = 255;
    block[0x118 / 8] = (uintptr_t)grid;
    block[0x120 / 8] = 49ULL | (49ULL << 32);
    world[0x60 / 8] = (uintptr_t)material;
    world[0x68 / 8] = 1;
    ((unsigned char *)material)[36] = 1;
    grid[19 * 49 + 20] = 10;
    RutProbe probe = { .reason = RUT_AWAY, .sign = 1, .sz = 2, .turn = -.2f, .trough = .09f, .rise = .09f };
    RutContact c = { (uintptr_t)hf, (uintptr_t)wheel, (uintptr_t)body, rut_grid, scale, NULL, NULL, 10, 10, .02f, 1,
                     &probe };
    OffroadWinRow row = { .t_ms = 1250, .truck_lo = 0xABCDEF };
    row.drag.segment = 2;
    row.drag.sim_ms = 500;
    ride_bind(3, c.wb);
    g_terrain_base = (uintptr_t)rut_grid - 0xD47740;
    rut_probe_flush(NULL);
    rut_ut_lines = 0;
    rut_probe_contact(&c, 1, 2, 0, 0, 1234);
    rut_probe_flush(&row);
    RP_CHECK(rut_ut_lines == 1 &&
             strstr(rut_ut_line, "1250,2,500,00ABCDEF,0,3,1234,away,1,1,0,0,20,20,present,0,legacy,0,255,2,1,"));
    int commas = 0;
    for (char *p = rut_ut_line; *p; p++)
        commas += *p == ',';
    RP_CHECK(commas == 59 && strstr(rut_ut_line, ",0,,,,,,,0,0.00"));
    RP_CHECK(strstr(rut_ut_line, ",90.00,46.24,90.00,46.24,") && grid[19 * 49 + 20] == 10);

    /* One mixed material, two components, only one blocked. Do not
     * restore a base profile when the bitmap reader is active. */
    g_terrain_base = (uintptr_t)rut_grid - 0xD47570;
    world[0xa0 / 8] = 1;
    world[0x98 / 8] = (uintptr_t)desc;
    desc[2] = (uintptr_t)material;
    desc[3] = 2;
    ((unsigned char *)material)[157] = 1;
    grid[20 * 49 + 20] = 3;
    probe.reason = RUT_ROLL;
    rut_probe_contact(&c, 7, 2, 0, 0, 1235);
    probe.reason = RUT_AWAY;
    probe.blocked_relief = .015f;
    rut_probe_contact(&c, 7, 2, 0, 0, 1236);
    probe.blocked_relief = .023f;
    rut_probe_contact(&c, 7, 1, 0, .21f, 1237);
    probe.blocked_relief = 0;
    probe.steer_dir = -1;
    probe.source = (uintptr_t)world;
    ride_bind(1, probe.source);
    probe.distance = .125f;
    probe.lateral = .06f;
    probe.age_ms = 224;
    probe.trial = .23f;
    probe.lateral_trial = .26f;
    rut_probe_contact(&c, 7, 2, 0, .23f, 1238);
    ride_bind(1, 0);
    rut_probe_contact(&c, 7, 2, 1, .17f, 1239);
    rut_probe_flush(&row);
    RP_CHECK(rut_ut_lines == 2 && strstr(rut_ut_line, ",1238,direct,7,2,0,0,20,20,present,3,mix,0,255,2,1,"));
    RP_CHECK(strstr(rut_ut_line, ",90.00,,90.00,,") && strstr(rut_ut_line, ",23.00,2,"));
    RP_CHECK(strstr(rut_ut_line, ",1,0,0,0,0,1,0,0,1,1,1,-1,1,224,125.00,60.00,23.00,26.00,2,2.30"));

    block[0x120 / 8] = 48ULL | (49ULL << 32);
    rut_probe_contact(&c, 1, 1, 0, .2f, 1240);
    rut_probe_flush(&row);
    RP_CHECK(rut_ut_lines == 3 && strstr(rut_ut_line, ",reject,") && strstr(rut_ut_line, ",invalid,,mix,"));
    block[0x118 / 8] = 0;
    desc[3] = 17;
    rut_probe_contact(&c, 1, 2, 1, .2f, 1241);
    rut_probe_flush(&row);
    RP_CHECK(rut_ut_lines == 4 && strstr(rut_ut_line, ",trail,") && strstr(rut_ut_line, ",absent,,mix,0,255,,,"));
    rut_probe_contact(&c, 1, 2, 0, 0, 1242);
    rut_probe_flush(NULL);
    g_offroad_prof = 0;
    rut_probe_contact(&c, 1, 2, 0, 0, 1243);
    rut_probe_flush(&row);
    RP_CHECK(rut_ut_lines == 4);
    return 0;
}

static int test_rut_probe(void)
{
    int saved_log = g_log_on, saved_prof = g_offroad_prof;
    uintptr_t saved_base = g_terrain_base;
    g_log_on = g_offroad_prof = 1;
    twk_set_log_sink(rut_ut_capture);
    int bad = rut_probe_cases();
    twk_set_log_sink(NULL);
    ride_bind(3, 0);
    rut_probe_flush(NULL);
    g_terrain_base = saved_base;
    g_log_on = saved_log;
    g_offroad_prof = saved_prof;
    printf("[unit] rut probe samples and window counters: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
#undef RP_CHECK
