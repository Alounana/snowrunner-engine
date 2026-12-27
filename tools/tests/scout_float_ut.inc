/* Round 4 #16. Capture the real float controller's impulses before constraints.
 * For the next sample, project onto a rigid assembly in heave and pitch. */
#define SF_AT(type, obj, off) (*(type *)((uintptr_t)(obj) + (off)))
#define SF_CHECK(expr)                                                                                                 \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            printf("[unit] float FAIL %d %s\n", __LINE__, #expr);                                                      \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

typedef struct {
    _Alignas(16) unsigned char body[1024];
    float mass, x, j;
} FloatPart;
static float float_right_j;

static void float_linear(void *motion, const float *imp)
{
    FloatPart *part = (FloatPart *)((uintptr_t)motion - OFF_BODY_MOTION);
    part->j += imp[1];
}

static void float_tensor(void *motion, float *out)
{
    (void)motion;
    memset(out, 0, 12 * sizeof(float));
    out[0] = out[5] = out[10] = 760;
}

static void float_angular(void *motion, const float *imp)
{
    (void)motion;
    float_right_j += imp[2];
}

typedef struct {
    float pitch, clear, speed, peak, main_a, total_a, end_pitch, end_clear, tail_speed;
} FloatResult;

static int float_run(int hz, float load, float x, int addon, int spread, FloatResult *result)
{
    FloatPart parts[] = { { .mass = 760, .x = .5f }, { .mass = 760, .x = -.5f }, { .mass = 75, .x = 1 },
                          { .mass = 75, .x = 1 },    { .mass = 75, .x = -1 },    { .mass = 75, .x = -1 },
                          { .mass = load, .x = x } };
    uintptr_t vt[32] = { 0 }, truck[80] = { 0 }, chassis[80] = { 0 }, model[80] = { 0 };
    uintptr_t wheel[4][64] = { 0 }, entry[4][96] = { 0 }, entries[4];
    uintptr_t cargo[] = { (uintptr_t)&parts[6] }, addons[] = { (uintptr_t)model };
    vt[OFF_MOTION_VT_APPLY_LIN / 8] = (uintptr_t)float_linear;
    vt[OFF_MOTION_VT_INERTIA / 8] = (uintptr_t)float_tensor;
    vt[OFF_MOTION_VT_APPLY_ANG / 8] = (uintptr_t)float_angular;
    TruckContext ctx = { 0 };
    ctx.is_scout = 1;
    ctx.scout.snorkel_cnt = 1;
    TruckFrameSnapshot s = { .flags = 0x200,
                             .has_body = 1,
                             .dt = 1.f / hz,
                             .truck = (uintptr_t)truck,
                             .chassis = (uintptr_t)chassis,
                             .main_body = (uintptr_t)parts,
                             .n_wheels = 4,
                             .wheels_beg = (uintptr_t)entries };
    float mass = 1820 + load, center = load * x / mass, inertia = 0;
    int count = load > 0 ? 7 : 6;
    for (int i = 0; i < count; ++i) {
        FloatPart *p = &parts[i];
        SF_AT(uintptr_t, p, OFF_BODY_MOTION) = (uintptr_t)vt;
        SF_AT(float, p, OFF_BODY_INV_MASS) = 1 / p->mass;
        p->x -= center;
        inertia += p->mass * (1 + p->x * p->x);
    }
    for (int i = 0; i < 4; ++i) {
        entries[i] = (uintptr_t)entry[i];
        SF_AT(uintptr_t, entry[i], OFF_WMODEL_WHEEL) = (uintptr_t)wheel[i];
        SF_AT(uintptr_t, wheel[i], OFF_WHEEL_CHASSIS_BODY) = (uintptr_t)&parts[i / 2];
        SF_AT(uintptr_t, wheel[i], OFF_WHEEL_WHEEL_BODY) = (uintptr_t)&parts[i + 2];
        SF_AT(float, wheel[i], OFF_WHEEL_AVG_MASS) = mass / 4;
        SF_AT(float, wheel[i], OFF_WHEEL_WATER_DEPTH) = .5f;
    }
    if (addon) {
        SF_AT(uintptr_t, truck, OFF_TRUCK_ADDONS_BEG) = (uintptr_t)addons;
        SF_AT(uintptr_t, truck, OFF_TRUCK_ADDONS_END) = (uintptr_t)(addons + 1);
        SF_AT(uintptr_t, model, OFF_CHASSIS_MB_BEG) = (uintptr_t)cargo;
        SF_AT(uintptr_t, model, OFF_CHASSIS_MB_END) = (uintptr_t)(cargo + 1);
    }
    float angle = 0, omega = 0, y = -.05f, v = 0;
    *result = (FloatResult){ 0 };
    for (int t = 0; t < 10 * hz; ++t) {
        float c = cosf(angle), sn = sinf(angle);
        for (int i = 0; i < count; ++i) {
            parts[i].j = 0;
            SF_AT(float, &parts[i], OFF_BODY_LINVEL + 4) = v + omega * parts[i].x * c;
        }
        s.up[0] = -sn;
        s.up[1] = c;
        s.fwd[0] = c;
        s.fwd[1] = sn;
        s.angvel[2] = omega;
        s.float_righting = 0;
        ctx.scout.snorkel_y = .30f + y + (.5f - center) * sn;
        ctx.scout.last_ms = GetTickCount64();
        float ay, clear;
        float_right_j = 0;
        scout_float_step(&ctx, &s, &ay, &clear);
        SF_CHECK(fabsf(clear - ctx.scout.snorkel_y) < 1e-5f || (ctx.scout.snorkel_y >= .45f && ay == 0));
        float base = ay * s.dt;
        for (int i = 0; i < count; ++i) {
            float expected = parts[i].mass;
            if (!addon && i == 0) expected += load;
            if (!addon && i == 6) expected = 0;
            SF_CHECK(fabsf(parts[i].j - expected * base) < .001f);
        }
        /* Counterfactual only: distribute the residual over collected bodies. */
        if (spread) {
            parts[0].j -= load * base;
            for (int i = 0; i < 6; ++i)
                parts[i].j += load * base * parts[i].mass / 1820;
        }
        float j = 0, moment = float_right_j;
        for (int i = 0; i < count; ++i) {
            j += parts[i].j;
            moment += parts[i].j * parts[i].x * c;
        }
        SF_CHECK(fabsf(j / mass / s.dt - ay) < .0001f);
        if (!t) {
            result->main_a = parts[0].j / 760 / s.dt;
            result->total_a = j / mass / s.dt;
            SF_CHECK(fabsf(ay - 11.76f) < .0001f);
        }
        v += j / mass - 9.8f * s.dt;
        omega += moment / inertia;
        y += v * s.dt;
        angle += omega * s.dt;
        result->peak = fmaxf(result->peak, fabsf(angle));
        result->end_pitch = angle;
        result->end_clear = .30f + y + (.5f - center) * sinf(angle);
        if (t + 1 == hz) {
            result->pitch = angle;
            result->clear = result->end_clear;
            result->speed = v;
        }
        if (t >= 9 * hz) result->tail_speed = fmaxf(result->tail_speed, fabsf(v));
    }
    return 0;
}

static int test_float_load(void)
{
    twk_cfg_reset_defaults();
    g_scout_float_margin = .30f;
    g_scout_float_damping = 6;
    g_scout_float_righting = 1;
    for (int hz = 60; hz <= 360; hz += 60) {
        FloatResult empty, attached, mid, front, rear, distributed, distributed_front;
        SF_CHECK(!float_run(hz, 0, 0, 0, 0, &empty));
        SF_CHECK(!float_run(hz, 1000, 0, 1, 0, &attached));
        SF_CHECK(!float_run(hz, 1000, 0, 0, 0, &mid));
        SF_CHECK(!float_run(hz, 1000, .5f, 0, 0, &front));
        SF_CHECK(!float_run(hz, 1000, -.5f, 0, 0, &rear));
        SF_CHECK(!float_run(hz, 1000, 0, 0, 1, &distributed));
        SF_CHECK(!float_run(hz, 1000, .5f, 0, 1, &distributed_front));
        SF_CHECK(fabsf(mid.main_a - 11.76f * 1760 / 760) < .001f && fabsf(mid.total_a - empty.total_a) < .001f);
        SF_CHECK(fabsf(attached.main_a - empty.main_a) < .001f && fabsf(attached.clear - empty.clear) < .0001f);
        SF_CHECK(empty.peak < .0001f && attached.peak < .0001f && front.peak < .0001f && distributed.peak < .0001f);
        SF_CHECK(mid.pitch > .1f && rear.pitch > mid.pitch && distributed_front.pitch < -.1f);
        SF_CHECK(mid.speed < -.3f && fabsf(empty.speed) < .02f && mid.clear > empty.clear);
        SF_CHECK(empty.tail_speed < .002f && attached.tail_speed < .002f);
        printf("[unit] float tail %dHz deg empty/mid/rear %.3f/%.3f/%.3f clear %.4f/%.4f/%.4f maxVy %.5f/%.5f/%.5f\n",
               hz, empty.end_pitch * 57.29578f, mid.end_pitch * 57.29578f, rear.end_pitch * 57.29578f, empty.end_clear,
               mid.end_clear, rear.end_clear, empty.tail_speed, mid.tail_speed, rear.tail_speed);
        printf("[unit] float %dHz main/total %.3f/%.3f pitch deg mid/rear/spreadFront %.3f/%.3f/%.3f clear empty/mid "
               "%.4f/%.4f vy %.4f/%.4f\n",
               hz, mid.main_a, mid.total_a, mid.pitch * 57.29578f, rear.pitch * 57.29578f,
               distributed_front.pitch * 57.29578f, empty.clear, mid.clear, empty.speed, mid.speed);
    }
    twk_cfg_reset_defaults();
    return 0;
}
#undef SF_AT
#undef SF_CHECK
