/* Synthetic Havok motion methods. A point impulse changes both linear and
 * angular velocity, so a second wheel sees the first wheel's work. */
#define R3F(p, offset) (*(float *)((uintptr_t)(p) + (offset)))
#define R3P(p, offset) (*(uintptr_t *)((uintptr_t)(p) + (offset)))
#define R3_CHECK(expr)                                                                                                 \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            printf("[unit] R3 FAIL line %d: %s\n", __LINE__, #expr);                                                   \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
static _Alignas(16) unsigned char rally_bodies[4][1024];
static uintptr_t rally_vtable[32];
static int rally_singular, rally_points, rally_lines;
static float rally_sum_y;
static uintptr_t rally_body(unsigned i)
{
    return (uintptr_t)rally_bodies[i];
}

static void rally_mock_tensor(void *motion, float *m)
{
    (void)motion;
    m[0] = m[5] = m[10] = rally_singular ? 0 : 2000;
}
static void rally_mock_linear(void *motion, const float *imp)
{
    uintptr_t b = (uintptr_t)motion - OFF_BODY_MOTION;
    rally_sum_y += imp[1];
    rally_lines++;
    for (int i = 0; i < 3; ++i)
        R3F(b, OFF_BODY_LINVEL + 4 * i) += imp[i] * R3F(b, OFF_BODY_INV_MASS);
}
static void rally_mock_point(void *motion, const float *imp, const float *point)
{
    uintptr_t b = (uintptr_t)motion - OFF_BODY_MOTION;
    rally_mock_linear(motion, imp);
    rally_points++;
    R3F(b, OFF_BODY_ANGVEL) -= point[2] * imp[1] / 2000;
    R3F(b, OFF_BODY_ANGVEL + 8) += point[0] * imp[1] / 2000;
}
static void rally_fixture(float kg)
{
    memset(rally_bodies, 0, sizeof(rally_bodies));
    rally_points = rally_lines = rally_singular = 0;
    rally_sum_y = 0;
    rally_vtable[OFF_MOTION_VT_INERTIA / 8] = (uintptr_t)rally_mock_tensor;
    rally_vtable[OFF_MOTION_VT_APPLY_LIN / 8] = (uintptr_t)rally_mock_linear;
    rally_vtable[OFF_MOTION_VT_APPLY_POINT / 8] = (uintptr_t)rally_mock_point;
    for (int i = 0; i < 4; ++i) {
        uintptr_t b = rally_body(i);
        R3P(b, OFF_BODY_MOTION) = (uintptr_t)rally_vtable;
        R3F(b, OFF_BODY_INV_MASS) = 1 / (i < 2 ? kg : kg / 20);
        R3F(b, OFF_BODY_XFORM_C0) = R3F(b, OFF_BODY_XFORM_C1 + 4) = R3F(b, OFF_BODY_XFORM_C2 + 8) = 1;
        if (i >= 2) R3F(b, OFF_BODY_COM + 8) = R3F(b, OFF_BODY_POS + 8) = i == 2 ? 1 : -1;
    }
}

static int rally_motion_test(void)
{
    TwkSuspDamperParams dp = { 1, 1, 0, 1, 1, 0, .1f };
    TwkSuspZoneParams zp = { .bump_damping = 3 };
    RallyWheel a = { .wb = rally_body(2),
                     .index = 0,
                     .mate = 1,
                     .grounded = 1,
                     .u = .5f,
                     .travel = .3f,
                     .sign = 1,
                     .damage = 1,
                     .terrain = 1,
                     .articulation = 1,
                     .turn = 1 };
    RallyWheel b = a;
    b.wb = rally_body(3);
    b.index = 1;
    b.mate = 0;
    uintptr_t front = rally_body(0), rear = rally_body(1), bodies[2] = { front, rear };
    const int rates[] = { 60, 120, 240, 360 };
    for (int heavy = 0; heavy <= 1; ++heavy) {
        for (int i = 0; i < 4; ++i) {
            rally_fixture(heavy ? 30000 : 2000);
            RallyStep step = { 0 };
            SuspTraceInfo tr = { .rally_mask = 2 };
            float dt = 1.f / rates[i];
            R3F(a.wb, OFF_BODY_LINVEL + 4) = 1;
            R3_CHECK(rally_prepare(&step, a, rear));
            R3_CHECK(!rally_prepare(&step, a, rear));
            for (int t = 0; t < rates[i] / 10; ++t) {
                rally_dispatch(&step, dt, &dp, &zp, bodies, 2, &tr);
                R3_CHECK(tr.rally_roll[0] == 0 && tr.rally_roll[1] < 0 && tr.rally_pitch[1] == 0);
            }
            float relative =
                R3F(a.wb, OFF_BODY_LINVEL + 4) - R3F(rear, OFF_BODY_LINVEL + 4) + R3F(rear, OFF_BODY_ANGVEL);
            R3_CHECK(fabsf(relative - expf(-1.8f)) < .00001f);
            R3_CHECK(rally_sum_y == 0 && rally_lines == 2 * rally_points && R3F(front, OFF_BODY_LINVEL + 4) == 0);
            R3_CHECK(!tr.rally.stops && !tr.rally.bars && tr.rally.damper_j > 0);
        }
    }
    /* R4.12: compression, release and re-entry at identical geometry. */
    float rebound_ref = 0;
    for (int mode = 0; mode < 4; mode++) {
        g_susp_split_damping = mode & 1;
        g_susp_energy_stop = mode >> 1;
        for (int phase = 0; phase < 3; phase++) {
            rally_fixture(2000);
            RallyStep step = { 0 };
            RallyReport report = { 0 };
            RideSample sample = { 0 };
            uint64_t data[48] = { 0 };
            RallyWheel w = a;
            w.constraint = (uintptr_t)data;
            w.sample = &sample;
            w.u = .8f;
            data[4] = 2;
            data[22] = 9;
            data[24] = 8;
            R3F(data, OFF_CON_AXIS + 4) = -1;
            R3F(data, OFF_CON_SMIN) = -.3f;
            R3F(w.wb, OFF_BODY_POS + 4) = R3F(w.wb, OFF_BODY_COM + 4) = .24f;
            float speed = phase == 1 ? -3.6f : 3.6f;
            R3F(w.wb, OFF_BODY_LINVEL + 4) = speed;
            R3_CHECK(rally_prepare(&step, w, front));
            rally_apply(&step, 1.f / 240, &dp, &zp, &report);
            R3_CHECK(sample.post_comp * speed > 0 && fabsf(sample.post_comp) < fabsf(speed) && rally_sum_y == 0);
            if (phase == 1) {
                R3_CHECK(report.stop_j == 0);
                if (!mode) rebound_ref = sample.transfer_j;
                if (mode & 1) R3_CHECK(sample.transfer_j > rebound_ref);
            } else if (mode & 2)
                R3_CHECK(sample.fast_j > 0);
        }
    }
    /* Recreate the 45 mm / 7.318 m/s approach. The old energy cap
     * requests 0.5 m/s at 240 Hz, the new road law requests 1 m/s. */
    for (int h = 0; h < 4; h++) {
        for (int road = 0; road < 2; road++) {
            rally_fixture(9729);
            RallyStep step = { 0 };
            RallyReport report = { 0 };
            RideSample sample = { 0 };
            uint64_t data[48] = { 0 };
            RallyWheel w = a;
            w.constraint = (uintptr_t)data;
            w.sample = &sample;
            w.u = .85f;
            w.road_weight = (float)road;
            data[4] = 2;
            data[22] = 9;
            data[24] = 8;
            R3F(data, OFF_CON_AXIS + 4) = -1;
            R3F(data, OFF_CON_SMIN) = -.3f;
            R3F(w.wb, OFF_BODY_POS + 4) = R3F(w.wb, OFF_BODY_COM + 4) = .255f;
            R3F(w.wb, OFF_BODY_LINVEL + 4) = 7.318f;
            R3_CHECK(rally_prepare(&step, w, front));
            rally_apply(&step, 1.f / rates[h], &dp, &zp, &report);
            R3_CHECK(fabsf(sample.comp - sample.post_comp - (road ? 240.f : 120.f) / rates[h]) < .0001f);
            R3_CHECK((report.landing > .8f) == road && rally_sum_y == 0 && sample.post_comp > 0);
        }
    }
    g_susp_split_damping = g_susp_energy_stop = 0;
    /* Compare the two stop laws on identical bodies, with and without a
     * profiler, for both axis signs. No rebound or stop beyond the limit. */
    int saved_brake = g_susp_travel_brake;
    for (int i = 0; i < 4; ++i) {
        for (int mode = 0; mode < 8; ++mode) {
            float dt = 1.f/rates[i], before = 0, changed = 0;
            for (int pass = 0; pass < 3; ++pass) {
                g_susp_travel_brake = pass != 0;
                rally_fixture(i%2 ? 30000 : 2000);
                RallyStep step = {0};
                RallyReport report = {0};
                RideSample sample = {0};
                uint64_t data[48] = {0};
                RallyWheel w = a;
                w.sample = pass == 2 ? NULL : &sample;
                w.sign = mode == 1 ? -1 : 1;
                w.constraint = (uintptr_t)data;
                data[4] = mode == 4 ? 0 : 2;
                data[22] = 9;
                data[24] = 8;
                R3F(data,OFF_CON_AXIS+4) = -w.sign;
                R3F(data,OFF_CON_SMIN) = -.3f;
                float margin = mode==2 ? .18f : mode==3 ? -.02f : .06f;
                R3F(w.wb,OFF_BODY_POS+4) = R3F(w.wb,OFF_BODY_COM+4) = (.3f-margin)*w.sign;
                w.u = clampf_s(1-margin/.3f,0,1);
                float speed = mode==5 ? .4f : mode==6 ? -2.f : 2.5f;
                if (mode==7) w.damage = .45f;
                R3F(w.wb,OFF_BODY_LINVEL+4) = speed*w.sign;
                R3_CHECK(rally_prepare(&step,w,front));
                rally_apply(&step,dt,&dp,&zp,&report);
                float j = report.stop_j+report.damper_j;
                R3_CHECK(rally_points==1 && rally_sum_y==0 && j>0 && j<=80.001f*dt*step.wheels[0].mass);
                if (pass==0) before=j;
                if (pass==1) {
                    changed=j;
                    R3_CHECK((sample.brake_j>0)==(mode<2 || mode==7));
                    R3_CHECK(fabsf(j-before-sample.brake_j)<.002f && sample.stop_j==report.stop_j);
                    R3_CHECK(sample.post_comp*speed>0 && fabsf(sample.post_comp)<fabsf(speed));
                }
                if (pass==2) R3_CHECK(j==changed);
            }
        }
    }
    g_susp_travel_brake = saved_brake;
    /* Recreate the fast rear approach and verify the extra term against
     * R4.8 on the identical state. Exercise both signs and logging off. */
    int saved_fast = g_susp_fast_compression;
    for (int i=0;i<4;i++) {
        float dt=1.f/rates[i];
        for (int mode=0;mode<10;mode++) {
            float old=0, changed=0;
            for(int pass=0;pass<3;pass++) {
                rally_fixture(4000);
                g_susp_fast_compression = pass!=0;
                g_susp_travel_brake = mode!=8;
                RallyStep step={0};
                RallyReport report={0};
                RideSample sample={0};
                uint64_t data[48]={0};
                RallyWheel w=a;
                w.sample=pass==2 ? NULL : &sample;
                w.sign=mode==1 ? -1.f : 1.f;
                w.fast_weight=mode==7 ? 0 : 1;
                w.constraint=(uintptr_t)data;
                w.travel=.25f;
                data[4]=mode==6 ? 0 : 2;
                data[22]=9;
                data[24]=8;
                R3F(data,OFF_CON_AXIS+4)=-w.sign;
                R3F(data,OFF_CON_SMIN)=-w.travel;
                float margin=mode==1 ? .120f : mode==2 ? -.005f : mode==3 ? .20f : .068f;
                float speed=mode==4 ? -3 : mode==5 ? 1.5f : 7.269f;
                if (mode==9) w.damage=.5f;
                w.u=clampf_s(1-margin/w.travel,0,1);
                R3F(w.wb,OFF_BODY_POS+4)=R3F(w.wb,OFF_BODY_COM+4)=(w.travel-margin)*w.sign;
                R3F(w.wb,OFF_BODY_LINVEL+4)=speed*w.sign;
                R3_CHECK(rally_prepare(&step,w,rear));
                rally_apply(&step,dt,&dp,&zp,&report);
                float j=report.damper_j+report.stop_j;
                float mass=step.wheels[0].mass;
                R3_CHECK(rally_points==1 && rally_lines==2 && rally_sum_y==0 && j<=128.001f*dt*mass);
                if(pass==0) old=j;
                if(pass==1) {
                    changed=j;
                    R3_CHECK((sample.fast_j>0)==(mode<2 || mode==5 || mode==9));
                    R3_CHECK(fabsf(changed-old-sample.fast_j)<.002f && sample.fast_j<=sample.brake_j+.001f);
                    R3_CHECK(sample.fast_j<=48.001f*dt*mass*w.damage && sample.post_comp*speed>0);
                    if(mode==0) R3_CHECK(sample.fast_j>40*dt*mass);
                }
                if(pass==2) R3_CHECK(changed==j);
            }
        }
    }
    g_susp_fast_compression=saved_fast;
    g_susp_travel_brake=saved_brake;
    /* Deep, supported extension only. Both axle orientations must lose
     * relative energy, with zero net impulse and no independent stop. */
    for (int i = 0; i < 4; ++i) {
        float dt = 1.f / rates[i];
        for (int mode = 0; mode < 6; ++mode) {
            rally_fixture(4000);
            RallyStep step = { 0 };
            RallyReport report = { 0 };
            RallyWheel w = a;
            RideSample sample = { 0 };
            w.sample = &sample;
            w.u = mode == 2 ? .52f : .99f;
            w.sign = mode == 1 ? -1 : 1;
            w.grounded = mode != 3;
            float speed = mode == 4 ? .9f : 3.f;
            if (mode == 5) w.damage = .5f;
            R3F(w.wb, OFF_BODY_LINVEL + 4) = -speed * w.sign;
            R3_CHECK(rally_prepare(&step, w, front));
            rally_apply(&step, dt, &dp, &zp, &report);
            float dv = report.damper_j / step.wheels[0].mass;
            R3_CHECK(sample.measured && sample.grounded == (unsigned)w.grounded && sample.comp == -speed);
            R3_CHECK(sample.extra_j == report.rebound_j && fabsf(sample.transfer_j - report.damper_j) < .001f);
            float base = fminf(speed * (1 - expf(-18 * w.damage * dt)), 36 * dt);
            R3_CHECK((report.rebounds > 0) == (mode < 2 || mode == 5));
            R3_CHECK(fabsf(dv - base - report.rebound_j / step.wheels[0].mass) < 1e-5f);
            R3_CHECK(!report.stops && rally_sum_y == 0 && dv > 0 && dv < speed && dv <= 52 * dt + 1e-5f);
            R3_CHECK(R3F(front, OFF_BODY_LINVEL + 4) * w.sign < 0);
        }
    }
    for (int mode = 0; mode < 7; ++mode) {
        rally_fixture(4000);
        RallyStep step = { 0 };
        RallyReport report = { 0 };
        RallyWheel w = a;
        w.u = .995f;
        if (mode == 2) w.sign = -1;
        if (mode == 3) w.damage = .25f;
        if (mode == 5) w.damage = 0;
        if (mode == 6) rally_singular = 1;
        R3F(w.wb, OFF_BODY_LINVEL + 4) = mode == 1 ? -1 : mode == 4 ? 0 : 1;
        R3_CHECK(rally_prepare(&step, w, front) == (mode < 5));
        rally_apply(&step, 1.f / 240, &dp, &zp, &report);
        R3_CHECK(report.stops == (mode == 0 || mode == 3));
        R3_CHECK((report.stop_j > 0) == (report.stops > 0));
        R3_CHECK(rally_points == (mode < 4) && rally_sum_y == 0);
        if (mode == 3) R3_CHECK(report.damper_j + report.stop_j < .1f * step.wheels[0].mass);
    }
    for (int mode = 0; mode < 9; ++mode) {
        rally_fixture(4000);
        RallyStep step = { 0 };
        RallyReport report = { 0 };
        RallyWheel l = a, r = b;
        if (mode != 1) l.u = .8f;
        if (mode == 2) r.grounded = 0;
        if (mode == 3) r.mate = -1;
        if (mode == 4) r.articulation = 0;
        if (mode == 5) l.terrain = 0;
        if (mode == 6) R3F(l.wb, OFF_BODY_LINVEL + 4) = 2;
        R3_CHECK(rally_prepare(&step, l, rear) && rally_prepare(&step, r, mode == 7 ? front : rear));
        rally_apply(&step, mode == 8 ? .1f : 1.f / 240, &dp, &zp, &report);
        R3_CHECK(report.bars == (mode == 0) && rally_sum_y == 0);
        if (!mode)
            R3_CHECK(R3F(rear, OFF_BODY_LINVEL + 4) == 0 && R3F(rear, OFF_BODY_ANGVEL) < 0 &&
                     R3F(l.wb, OFF_BODY_LINVEL + 4) == -R3F(r.wb, OFF_BODY_LINVEL + 4));
    }
    rally_fixture(4000);
    RallyStep step = { 0 };
    rally_vtable[OFF_MOTION_VT_APPLY_POINT / 8] = 0;
    R3_CHECK(!rally_prepare(&step, a, front) && !step.count && !rally_points && !rally_lines);
    return 0;
}

static int rally_assist_test(void)
{
    uintptr_t f = rally_body(0);
    g_skyhook_roll = 3;
    g_skyhook_min_kmh = 0;
    g_level_strength = 1.8f;
    g_level_max_accel = 3.5f;
    g_offroad_prof = 1;
    rally_fixture(4000);
    {
        TruckFrameSnapshot snap = { .main_body = f };
        SuspTraceInfo tr = {0};
        SuspAvWrite writes[8];
        unsigned char grounded = 1;
        int n = 0;
        float u = .55f, zero = 0, old_lift = g_tflow_nose_lift;
        g_tflow_nose_lift = 2;
        R3F(f, OFF_BODY_LINVEL) = .8f;
        susp_level_skyhook_step(NULL, &snap, &f, &grounded, &u, &zero, 1, 1, 0, 0, 1, 0, 0, 1, 1,
                                1.f / 240, .05f, 0, 100, &tr, writes, &n, &zero, &zero, &zero);
        g_tflow_nose_lift = old_lift;
        R3_CHECK(n == 1 && writes[0].dive > 0);
        tr.forces.nose_dw = writes[0].dive;
        R3_CHECK(rally_lift_remaining(&snap,&tr,2*writes[0].dive) == writes[0].dive);
        R3_CHECK(!rally_lift_remaining(&snap,&tr,.5f*writes[0].dive));
    }
    TwkLoadSample a = {0}, b = {0};
    twk_load_sample(&a, 1, .5f, .6f, .4f, .01f);
    twk_load_sample(&a, 1, .8f, 3, 1, .01f);
    twk_load_sample(&b, 1, .5f, -.6f, .6f, .01f);
    R3_CHECK(a.left > 0 && b.left > 0 && a.value + b.value == 1);
    for (int k = 0; k < 35; ++k) twk_load_sample(&a, 1, .8f, 3, 1, .01f);
    R3_CHECK(!a.left && twk_grade_rise(-7, -.25f) == 1.75f && !twk_grade_rise(-7, .25f));
    float full = 0;
    for (int mode = 0; mode < 10; ++mode) {
        rally_fixture(4000);
        TruckContext ctx = { 0 };
        TruckFrameSnapshot snap = { 0 };
        SuspTraceInfo tr = { .rally_mask = 1 };
        SuspAvWrite writes[8];
        unsigned char grounded = mode != 5;
        int n = 0;
        float zero = 0, tilt = mode == 0 ? .08f : .4f;
        ctx.level.last_ray_ms = ctx.level.last_step_ms = 100;
        ctx.level.has_smooth = ctx.level.has_mid = 1;
        ctx.level.n_mid[1] = ctx.level.n_smooth[1] = 1;
        R3F(f, OFF_BODY_XFORM_C1 + 4) = R3F(f, OFF_BODY_XFORM_C2 + 8) = cosf(tilt);
        R3F(f, OFF_BODY_XFORM_C1 + 8) = sinf(tilt);
        R3F(f, OFF_BODY_XFORM_C2 + 4) = -sinf(tilt);
        R3F(f, OFF_BODY_LINVEL) = 10;
        R3F(f, OFF_BODY_ANGVEL) = mode == 0 ? .1f : 2;
        if (mode == 2) tr.rally_roll[0] = -.08f;
        if (mode == 3) tr.rally_roll[0] = .08f;
        if (mode == 4) snap.float_righting = 1;
        if (mode == 7) R3F(f, OFF_BODY_LINVEL) = .6f;
        if (mode == 8) tr.rally_roll[0] = -.5f * full;
        if (mode == 9) R3F(f, OFF_BODY_ANGVEL) = -2;
        susp_level_skyhook_step(&ctx, &snap, &f, &grounded, &zero, &zero, 1, grounded, mode != 6, 1, 0, 0, 0, 1, 1,
                                1.f / 240, 0, 0, 100, &tr, writes, &n, &zero, &zero, &zero);
        R3_CHECK(!tr.sky_lvl_conflict);
        if (mode == 0 || mode == 2 || mode == 4 || mode == 9)
            R3_CHECK(!n);
        else
            R3_CHECK(n == 1 && writes[0].av[0] < 2 && writes[0].av[0] > 1.9f);
        if (mode == 1) full = 2 - writes[0].av[0];
        if (mode == 8) R3_CHECK(fabsf(2 - writes[0].av[0] - .5f * full) < 1e-6f);
        R3_CHECK(tr.rally.level_shared == (mode == 2 || mode == 8) && tr.rally.water_shared == (mode == 4));
        R3_CHECK(tr.sky_hit == (mode == 5 || mode == 6));
        R3_CHECK(tr.lvl_hit == (mode == 1 || mode == 3 || mode == 7 || mode == 8));
    }
    return 0;
}

static int rally_live_test(void)
{
    static _Alignas(16) unsigned char truck[8192], action[4096], model[2048], wheel[2048], con[1024];
    uintptr_t body = rally_body(0), wb = rally_body(2), vec[1] = { (uintptr_t)model };
    TruckFrameSnapshot sn = { 0 };
    TruckContext ctx = { 0 };
    SuspTraceInfo tr;
    rally_fixture(4000);
    susp_chassis_reset();
    g_enabled = g_susp_force = g_on[G_SUSP_DYN] = 1;
    g_skyhook_on = g_level_assist_on = g_tflow_on = g_susp_zener = g_diag_log = 0;
    g_wheel_vtbl = (uintptr_t)model;
    sn.truck = (uintptr_t)truck;
    sn.action = (uintptr_t)action;
    sn.main_body = body;
    sn.is_player = sn.has_body = 1;
    sn.wheels_beg = (uintptr_t)vec;
    sn.wheels_end = (uintptr_t)(vec + 1);
    sn.dt = 1.f / 240;
    sn.now_ms = 10000;
    R3P(model, OFF_WMODEL_WHEEL) = (uintptr_t)wheel;
    R3P(wheel, OFF_WHEEL_CONSTRAINT) = (uintptr_t)con;
    R3P(con, 0) = g_wheel_vtbl;
    R3P(wheel, OFF_WHEEL_CHASSIS_BODY) = body;
    R3P(wheel, OFF_WHEEL_WHEEL_BODY) = wb;
    R3F(wheel, OFF_WHEEL_BASE_K) = R3F(con, OFF_CON_K) = .035f;
    R3F(wheel, OFF_WHEEL_BASE_D) = R3F(con, OFF_CON_D) = .1f;
    R3F(con, OFF_CON_SMIN) = -.3f;
    R3F(con, OFF_CON_SMAX) = .1f;
    R3F(con, OFF_CON_AXIS + 4) = -1;
    R3F(wb, OFF_BODY_COM + 4) = R3F(wb, OFF_BODY_POS + 4) = .15f;
    R3F(wb, OFF_BODY_COM) = R3F(wb, OFF_BODY_POS) = 1.f;
    R3F(wb, OFF_BODY_LINVEL + 4) = 1;
    susp_chassis_step(&ctx, &sn, &tr);
    sn.now_ms += 4;
    susp_chassis_step(&ctx, &sn, &tr);
    R3_CHECK(tr.rally.damped == 1 && fabsf(R3F(con, OFF_CON_D) - .065f) < 1e-6f);
    R3_CHECK(tr.rally_main && tr.rally_nose_dw > 0 && tr.rally_nose_dw == R3F(body, OFF_BODY_ANGVEL + 8));
    R3_CHECK(susp_restore_rally_live() == 1 && fabsf(R3F(con, OFF_CON_D) - .1f) < 1e-6f);
    int calls = rally_points;
    for (int i = 0; i < 4; ++i) {
        sn.is_remote = i == 0;
        sn.is_trailer = i == 1;
        g_susp_force = i != 2;
        if (i == 3) twk_offroad_prof_toggle_baseline();
        sn.now_ms += 4;
        susp_chassis_step(&ctx, &sn, &tr);
        if (i == 3) twk_offroad_prof_toggle_baseline();
        R3_CHECK(!tr.rally.wheels && rally_points == calls && !susp_restore_rally_live());
    }
    /* Replay the rear wheel's three SMAX restores at 134.367, 135.629 and 136.729 s. */
    g_susp_force = 1;
    g_susp_preload = 1.f;
    g_susp_spring_curve = 1;
    for (int mode = 0; mode <= 7; ++mode) {
        g_susp_stock_return = mode != 1;
        rally_fixture(4000);
        susp_chassis_reset();
        R3F(con, OFF_CON_K) = .035f;
        R3F(con, OFF_CON_D) = .1f;
        R3F(con, OFF_CON_ATT1) = 0;
        R3F(con, OFF_CON_SMIN) = -.3f;
        R3F(con, OFF_CON_SMAX) = .1f;
        R3F(wb, OFF_BODY_POS + 4) = R3F(wb, OFF_BODY_COM + 4) = .114f;
        for (int k = -480; k <= (mode ? 5 : 900); ++k) {
            if (k == 0 || k == 303 || k == 567) {
                R3_CHECK(R3F(con, OFF_CON_SMAX) < .0997f);
                R3F(con, OFF_CON_SMAX) = mode == 2 ? .077f : .1f;
                if (mode == 3) R3F(con, OFF_CON_SMIN) = -.25f;
                if (mode == 4) R3F(con, OFF_CON_ATT1) = .02f;
                if (mode == 5) R3F(con, OFF_CON_K) = R3F(con, OFF_CON_D) = 0;
                if (mode == 6) *(uint32_t *)(wheel + OFF_WHEEL_ACT_STATE) = 3;
            }
            if ((!mode && k == 900) || (mode == 7 && k == 2)) R3F(con, OFF_CON_SMAX) = .08f;
            sn.now_ms += 4;
            susp_chassis_step(&ctx, &sn, &tr);
            if (k < 0) continue;
            int keep = (!mode && k < 900) || (mode == 7 && k < 2);
            R3_CHECK(tr.rally.wheels == keep);
            if (mode == 5) R3_CHECK(!R3F(con, OFF_CON_K) && !R3F(con, OFF_CON_D));
            if (mode == 2) R3_CHECK(R3F(con, OFF_CON_SMAX) == .077f);
            if (mode == 3) R3_CHECK(R3F(con, OFF_CON_SMIN) == -.25f);
            if (mode == 4) R3_CHECK(R3F(con, OFF_CON_ATT1) == .02f);
            if (!keep) continue;
            R3_CHECK(fabsf(R3F(con, OFF_CON_D) - .065f) < 1e-6f && R3F(con, OFF_CON_K) <= .14f);
            if (k < 121 || (k >= 303 && k < 424) || k >= 567) {
                R3_CHECK(R3F(con, OFF_CON_ATT1) == 0 && R3F(con, OFF_CON_SMIN) == -.3f &&
                         R3F(con, OFF_CON_SMAX) == .1f);
            }
            if (k == 121 || k == 424) R3_CHECK(R3F(con, OFF_CON_ATT1) < 0);
        }
        *(uint32_t *)(wheel + OFF_WHEEL_ACT_STATE) = 0;
    }
    /* Exercise the live dispatcher, including the zero-travel and rigid controls. */
    float init_saved = g_susp_spring_init, rise_saved = g_susp_spring_rise;
    /* Force the request above the cap instead of relying on a particular load curve. */
    g_susp_spring_init = g_susp_spring_rise = 1.5f;
    const float springs[] = { .14f, .1499f, .15f, .2f, .249f, .25f, .7f, .2f };
    for (int i = 0; i < 8; ++i) {
        rally_fixture(4000);
        susp_chassis_reset();
        R3F(wheel, OFF_WHEEL_BASE_K) = R3F(con, OFF_CON_K) = springs[i];
        R3F(con, OFF_CON_D) = .1f;
        R3F(con, OFF_CON_ATT1) = 0;
        R3F(con, OFF_CON_SMIN) = i == 7 ? 0 : -.3f;
        R3F(con, OFF_CON_SMAX) = .1f;
        R3F(wb, OFF_BODY_POS + 4) = R3F(wb, OFF_BODY_COM + 4) = .29f;
        for (int n = 0; n < 10; ++n) {
            sn.now_ms += 4;
            susp_chassis_step(&ctx, &sn, &tr);
        }
        R3_CHECK(tr.rally.wheels == (i < 5));
        if (i < 5) {
            R3_CHECK(fabsf(R3F(con, OFF_CON_D) - .065f) < 1e-6f);
            R3_CHECK(fabsf(R3F(con, OFF_CON_K) - fminf(.25f, 1.2f * springs[i])) < 1e-6f);
        }
    }
    g_susp_spring_init = init_saved;
    g_susp_spring_rise = rise_saved;
    R3F(wheel, OFF_WHEEL_BASE_K) = .035f;
    /* A repair may write stock K/D only once, after a hot-restore has
     * relinquished ownership. A partial or one-sided write is not a full repair. */
    enum { FULL, DIRECT, PARTIAL, ONLY_K, ONLY_D, EXTERNAL, NEAR_BASE, MIX_D, MIX_K, BOTH_NEAR, LEGACY };
    for (int repair = FULL; repair <= LEGACY; ++repair) {
        g_susp_repair_sync = repair != LEGACY;
        rally_fixture(4000);
        susp_chassis_reset();
        R3F(con, OFF_CON_K) = .035f;
        R3F(con, OFF_CON_D) = .1f;
        R3F(con, OFF_CON_ATT1) = 0;
        R3F(con, OFF_CON_SMIN) = -.3f;
        R3F(con, OFF_CON_SMAX) = .1f;
        R3F(wb, OFF_BODY_POS + 4) = R3F(wb, OFF_BODY_COM + 4) = .114f;
        for (int k = -480; k <= 240; ++k) {
            if (!k) {
                R3_CHECK(R3F(con, OFF_CON_SMAX) < .0997f);
                R3F(con, OFF_CON_K) = R3F(con, OFF_CON_D) = 0;
                if (repair == EXTERNAL) R3F(con, OFF_CON_SMAX) = .077f;
            }
            if (k == 4) {
                if (repair != DIRECT) susp_restore_all_live();
                R3F(con, OFF_CON_K) = repair == ONLY_D ? 0 : repair == PARTIAL ? .0175f : .035f;
                R3F(con, OFF_CON_D) = repair == ONLY_K ? 0 : repair == PARTIAL ? .05f : .1f;
                if (repair == MIX_D || repair == BOTH_NEAR) R3F(con, OFF_CON_D) = .0998f;
                if (repair == MIX_K || repair == BOTH_NEAR) R3F(con, OFF_CON_K) = .03493f;
                if (repair == NEAR_BASE) R3F(con, OFF_CON_K) = .03499f;
                if (repair == EXTERNAL) R3F(con, OFF_CON_SMAX) = .1f;
            }
            sn.now_ms += 4;
            susp_chassis_step(&ctx, &sn, &tr);
            if (k < 0) continue;
            if (repair != LEGACY && k < 4) {
                R3_CHECK(R3F(con, OFF_CON_ATT1) == 0 && R3F(con, OFF_CON_SMIN) == -.3f);
                R3_CHECK(R3F(con, OFF_CON_SMAX) == (repair == EXTERNAL ? .077f : .1f));
            }
            if (k < 4 || repair == ONLY_K || repair == ONLY_D || repair == LEGACY) {
                R3_CHECK(!tr.rally.wheels && !R3F(con, OFF_CON_K) && !R3F(con, OFF_CON_D));
            } else if (repair != EXTERNAL || k == 240) {
                R3_CHECK(tr.rally.wheels == 1 && R3F(con, OFF_CON_K) > 0);
                float expected = repair == PARTIAL ? .0325f : (repair == MIX_D || repair == BOTH_NEAR) ? .06487f : .065f;
                R3_CHECK(fabsf(R3F(con, OFF_CON_D) - expected) < 1e-6f);
            }
        }
    }
    return 0;
}
#include "susp_mass_ut.inc"

static int test_susp_rally(void)
{
    uintptr_t saved = g_wheel_vtbl;
    twk_cfg_reset_defaults();
    int bad = rally_mass_test();
    twk_cfg_reset_defaults();
    bad |= rally_motion_test();
    bad |= rally_assist_test();
    bad |= rally_live_test();
    susp_chassis_reset();
    g_wheel_vtbl = saved;
    twk_cfg_reset_defaults();
    printf("[unit] R3 paired suspension and righting coordination: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
#undef R3_CHECK
#undef R3F
#undef R3P
