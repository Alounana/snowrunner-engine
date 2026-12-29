#define RUT_CHECK(q) do { if (!(q)) { printf("[unit] rut FAIL %d %s\n", __LINE__, #q); return 1; } } while (0)

typedef struct {
    int direction, bad;
    float depth, road, grade, delta, hump;
} RutFixture;

static float __fastcall rut_grid(uintptr_t hf, int x, int z)
{
    RutFixture *p = (RutFixture *)hf;
    if (x < 0 || z < 0 || x > 48 || z > 48) p->bad = 1;
    int s = (z - 20) * p->direction;
    return (x - 20) * .5f * p->grade + s * .5f * p->road - (s == -1 ? p->depth : 0) +
           (s == 1 ? p->hump : 0) - (s == 0 && x == 20 ? p->delta : 0);
}

static int rut_fixture_tests(int dir)
{
    RutFixture p = { dir, 0, .10f, .015f, .04f, 0, 0 };
    float action[64] = { 0 }, wheel[160] = { 0 }, front[160] = { 0 }, rear[160] = { 0 };
    float scale[3] = { .5f, 1, .5f }, c0[3] = { 1, 0, 0 }, c2[3] = { 0, 0, 1 };
    TruckFrameSnapshot snap = { 0 };
    snap.truck = (uintptr_t)&snap;
    snap.action = (uintptr_t)action;
    snap.fwd[0] = snap.up[1] = 1;
    snap.gear = snap.is_player = snap.has_body = 1;
    snap.v_fwd = front[OFF_BODY_LINVEL / 4] = rear[OFF_BODY_LINVEL / 4] = 9;
    action[OFF_ACT_STEER_IN / 4] = .6f * dir;
    wheel[OFF_WHEEL_FORWARD / 4] = .98f;
    float *turn = &wheel[OFF_WHEEL_FORWARD / 4 + 2];
    *turn = .2f * dir;
    RutProbe probe = { 0 };
    RutContact c = { (uintptr_t)&p, (uintptr_t)wheel, (uintptr_t)front, rut_grid, scale, c0, c2,
                     10, 10, .02f, 1, &probe };
    int follow;
    float g[2];
    RutReport r;
    rut_publish(NULL);
    rut_publish(&snap);
    rut_drain(NULL);
    RUT_CHECK(terrain_gradient(c.hf, c.height, scale, 10, 10, .6f, g));
    RUT_CHECK(fabsf(g[0] - p.grade) < 1e-5f && fabsf(g[1] * dir - .115f) < 1e-5f);
    float cut = rut_adjust(&c, g, 1000, &follow);
    RUT_CHECK(cut > .4f && cut < .53f && !follow && fabsf(g[0] - p.grade) < 1e-5f && g[1] * dir > p.road);
    rut_note_applied(cut, follow);
    float after = g[1] * dir;
    /* A repeated callback is not another axle. No feedback into itself. */
    *turn = 0;
    RUT_CHECK(!rut_adjust(&c, g, 1200, &follow));
    RUT_CHECK(probe.reason == RUT_PASSIVE);
    p.delta = .00486f;
    c.wb = (uintptr_t)rear;
    g[1] = .115f * dir;
    float rear_cut = rut_adjust(&c, g, 1400, &follow);
    RUT_CHECK(follow && rear_cut > .2f && rear_cut < cut && g[1] * dir > after);
    rut_note_applied(rear_cut, follow);
    rut_drain(&r);
    RUT_CHECK(r.pairs == 1 && r.drops == 1 && fabsf(r.drop_mm - 4.86f) < .01f);
    RUT_CHECK(r.yields == 2 && r.follows == 1 && r.relief_pct > 40);
    rut_drain(&r);
    RUT_CHECK(!r.pairs && !r.lips && !r.relief_pct);
    p.delta = 0;
    g[1] = .115f * dir;
    c.x = 11;
    RUT_CHECK(!rut_adjust(&c, g, 1500, &follow));
    c.x = 10;
    RUT_CHECK(!rut_adjust(&c, g, 4100, &follow));
    *turn = -.2f * dir;
    RUT_CHECK(!rut_adjust(&c, g, 4200, &follow));
    RUT_CHECK(probe.reason == RUT_AWAY);
    *turn = .2f * dir;
    g_offroad_prof = 0;
    RUT_CHECK(rut_adjust(&c, g, 4300, &follow) == cut);
    g_offroad_prof = 1;
    c.wb = (uintptr_t)front;
    *turn = 0;
    snap.truck++;
    rut_publish(&snap);
    g[1] = .115f * dir;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    *turn = .2f * dir;
    g_on[G_RUT_YIELD] = 0;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    RUT_CHECK(probe.reason == RUT_OFF);
    g_on[G_RUT_YIELD] = 1;
    action[OFF_ACT_STEER_IN / 4] = 0;
    rut_publish(&snap);
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    RUT_CHECK(probe.reason == RUT_ROLL);
    action[OFF_ACT_STEER_IN / 4] = .7f;
    snap.is_remote = 1;
    rut_publish(&snap);
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    RUT_CHECK(probe.reason == RUT_SKIP);
    snap.is_remote = 0;
    snap.gear = -1;
    rut_publish(&snap);
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    snap.gear = 1;
    rut_publish(&snap);
    /* Real cross slope, a lone mound, deep ditch, unknown block edge. */
    p.depth = 0;
    p.road = .115f;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    p.road = 0;
    p.hump = .10f;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    p.hump = 0;
    p.depth = .30f;
    RUT_CHECK(rut_adjust(&c, g, 4500, &follow) > 0 && !follow);
    g[1] = .115f * dir;
    p.depth = .55f;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    p.depth = .10f;
    c.z = .01f;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow) && !p.bad);
    c.z = 10;
    c.depth = .125f;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    c.depth = .02f;
    ((unsigned char *)wheel)[OFF_WHEEL_ASPHALT] = 1;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    ((unsigned char *)wheel)[OFF_WHEEL_ASPHALT] = 0;
    ((unsigned char *)wheel)[OFF_WHEEL_ON_ICE] = 1;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    ((unsigned char *)wheel)[OFF_WHEEL_ON_ICE] = 0;
    wheel[OFF_WHEEL_WATER_DEPTH / 4] = .1f;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    wheel[OFF_WHEEL_WATER_DEPTH / 4] = 0;
    wheel[OFF_WHEEL_MUD_DEPTH / 4] = .2f;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    wheel[OFF_WHEEL_MUD_DEPTH / 4] = 0;
    front[OFF_BODY_LINVEL / 4 + 1] = -5;
    RUT_CHECK(!rut_adjust(&c, g, 4500, &follow));
    front[OFF_BODY_LINVEL / 4 + 1] = 0;
    RUT_CHECK(g[1] == .115f * dir && !p.bad);
    /* Sweep actual contact points through the groove, retaining R1 longitudinal grade. */
    float prev = 0;
    int hits = 0;
    for (int k = -500; k <= 500; ++k) {
        c.z = 10 + dir * k * .001f;
        RUT_CHECK(terrain_gradient(c.hf, c.height, scale, 10, c.z, .6f, g));
        float before = g[1] * dir;
        float ratio = rut_adjust(&c, g, 5000, &follow);
        RUT_CHECK(fabsf(g[0] - p.grade) < 1e-5f && ratio <= .521f);
        if (ratio > 0) {
            RUT_CHECK(g[1] * dir >= 0 && g[1] * dir < before);
            hits++;
        }
        RUT_CHECK(!k || k == -500 || fabsf(prev - g[1]) < .003f);
        prev = g[1];
    }
    RUT_CHECK(hits > 100 && !p.bad);

    /* Same groove in both directions. One isolated stamp, half-way between
     * two vertices. Trial pressure is read-only, even on a displaced axle. */
    p.road = .015f;
    c.x = 10.25f;
    c.z = 10;
    snap.truck++;
    action[OFF_ACT_STEER_IN / 4] = .6f * dir;
    rut_publish(&snap);
    g[0] = p.grade;
    g[1] = .115f * dir;
    RUT_CHECK(rut_adjust(&c, g, 6000, &follow) == cut && !follow);
    c.wb = (uintptr_t)rear;
    *turn = 0;
    g[1] = .115f * dir;
    float center = rut_adjust(&c, g, 6200, &follow);
    RUT_CHECK(follow && center > 0 && probe.source == (uintptr_t)front && probe.steer_dir == dir);
    RUT_CHECK(probe.age_ms == 200 && probe.distance == 0 && fabsf(probe.trial - 1.5f * center) < 1e-5f);
    RUT_CHECK(!probe.blocked_relief && fabsf(center - .36f * cut) < 1e-5f);
    c.x += .5f;
    g[1] = .115f * dir;
    float offset = rut_adjust(&c, g, 6210, &follow);
    RUT_CHECK(follow && fabsf(offset - .5f * center) < 1e-5f && probe.distance == .5f && !probe.trial);
    RUT_CHECK(!probe.lateral && fabsf(probe.lateral_trial - 1.5f * offset) < 1e-5f);
    c.x -= .5f;
    c.z -= .125f * dir;
    g[1] = .115f * dir;
    RUT_CHECK(rut_adjust(&c, g, 6220, &follow) > 0 && follow && probe.lateral == .125f);
    RUT_CHECK(probe.lateral_trial == probe.trial && probe.trial > 0);
    c.z = 10;

    /* Sweep through center, then hold opposite lock on the old wall.
     * No reactivation on the far side of the input dead band. */
    float last = center;
    for (int step = 32; step >= -32; --step) {
        action[OFF_ACT_STEER_IN / 4] = .01f * step * dir;
        rut_publish(&snap);
        g[1] = .115f * dir;
        float ratio = rut_adjust(&c, g, 6300 - step, &follow);
        RUT_CHECK(ratio <= last && last - ratio < .02f && g[0] == p.grade);
        if (step <= 3) RUT_CHECK(!ratio && !follow && !probe.trial && !probe.lateral_trial && g[1] == .115f * dir);
        if (step < -4) RUT_CHECK(probe.steer_dir == -dir && probe.blocked_relief > 0);
        if (step >= 0) RUT_CHECK(!probe.blocked_relief);
        last = ratio;
    }
    RUT_CHECK(fabsf(probe.blocked_relief - center) < 1e-5f);
    c.probe = NULL;
    g_offroad_prof = 0;
    RUT_CHECK(!rut_adjust(&c, g, 6400, &follow) && !follow);
    *turn = .2f * dir;
    RUT_CHECK(rut_adjust(&c, g, 6410, &follow) == cut && !follow);
    c.probe = &probe;
    g_offroad_prof = 1;

    /* Opposite bend. A fresh stamp must still be passed to another axle.
     * A third, weakly turned wheel keeps its direct response on reversal. */
    p.direction = -dir;
    *turn = -.2f * dir;
    c.wb = (uintptr_t)front;
    g[1] = -.115f * dir;
    RUT_CHECK(rut_adjust(&c, g, 6500, &follow) == cut && !follow);
    *turn = 0;
    c.wb = (uintptr_t)rear;
    g[1] = -.115f * dir;
    RUT_CHECK(rut_adjust(&c, g, 6600, &follow) == center && follow && !probe.blocked_relief);
    float third[160] = { 0 };
    third[OFF_BODY_LINVEL / 4] = 9;
    c.wb = (uintptr_t)third;
    action[OFF_ACT_STEER_IN / 4] = .6f * dir;
    rut_publish(&snap);
    *turn = -.018f * dir;
    g[1] = -.115f * dir;
    float weak = rut_adjust(&c, g, 6700, &follow);
    RUT_CHECK(!follow && weak > 0 && weak < center && !probe.trail && probe.trial == weak);
    RUT_CHECK(fabsf(weak + probe.blocked_relief - center) < 1e-5f && !p.bad);

    /* Continuous wheel path. The strongest writes migrate to the vertices.
     * A radial distance cutoff can attenuate a perfectly aligned following
     * axle between vertices, even though the old response stays constant. */
    snap.truck++;
    rut_publish(&snap);
    p.direction = dir;
    for (int axle = 0; axle < 2; axle++) {
        c.wb = axle ? (uintptr_t)rear : (uintptr_t)front;
        *turn = axle ? 0 : .2f * dir;
        for (int k = 0; k <= 32; k++) {
            c.x = 10 + k / 32.f;
            RUT_CHECK(terrain_gradient(c.hf, c.height, scale, c.x, c.z, .6f, g));
            float ratio = rut_adjust(&c, g, 7000 + 400 * axle + 4 * k, &follow);
            RUT_CHECK(follow == axle && fabsf(ratio - (axle ? .72f : 1) * cut) < 1e-5f);
            if (!axle) continue;
            RUT_CHECK(probe.source == (uintptr_t)front && probe.trial <= ratio + 1e-5f);
            RUT_CHECK(!probe.lateral && fabsf(probe.lateral_trial - ratio) < 1e-5f);
            if (k % 16 == 0) RUT_CHECK(fabsf(probe.trial - ratio) < 1e-5f);
            if (k % 16 == 8) RUT_CHECK(fabsf(probe.trial - ratio * (20.f / 27)) < 1e-5f);
        }
    }
    RUT_CHECK(!p.bad);
    snap.truck++;
    snap.v_fwd = front[OFF_BODY_LINVEL / 4] = .45f;
    action[OFF_ACT_STEER_IN / 4] = .10f * dir;
    *turn = .05f * dir;
    c.wb = (uintptr_t)front;
    g[1] = .115f * dir;
    rut_publish(&snap);
    RUT_CHECK(rut_adjust(&c, g, 9000, &follow) > .08f && !follow);
    return 0;
}

static int test_rut_yield(void)
{
    int prof = g_offroad_prof, smooth = g_on[G_TERRAIN_SMOOTH], enabled = g_on[G_RUT_YIELD];
    int baseline = twk_offroad_baseline_active();
    if (baseline) twk_offroad_prof_toggle_baseline();
    g_offroad_prof = g_on[G_TERRAIN_SMOOTH] = g_on[G_RUT_YIELD] = 1;
    int bad = rut_fixture_tests(1) | rut_fixture_tests(-1);
    rut_publish(NULL);
    rut_drain(NULL);
    if (baseline) twk_offroad_prof_toggle_baseline();
    g_offroad_prof = prof;
    g_on[G_TERRAIN_SMOOTH] = smooth;
    g_on[G_RUT_YIELD] = enabled;
    printf("[unit] rut yield and height sampling: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
#undef RUT_CHECK
