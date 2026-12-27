/* A steep incoming normal can agree with the smoothed slope enough to
 * pass the dot test even at the old 0.20 wall threshold. */
static int test_ride_lip(void)
{
    float body[160] = { 0 }, wb[160] = { 0 }, grad[2] = { -0.7f, 0 };
    body[OFF_BODY_XFORM_C0 / 4] = body[OFF_BODY_XFORM_C1 / 4 + 1] = body[OFF_BODY_XFORM_C2 / 4 + 2] = 1;
    wb[OFF_BODY_LINVEL / 4] = 3;
    wb[OFF_BODY_LINVEL / 4 + 1] = -4;
    for (int sign = -1; sign <= 1; sign += 2) {
        float last = 0;
        for (int j = 0; j <= 300; ++j) {
            float y = 0.19f + (float)j * 0.001f, x = sqrtf(1 - y * y), sep = 77;
            float cp[8] = { 0, 0, 0, 0, x * sign, y * sign, 0, -0.01f };
            int rc = terrain_apply_gradient((uintptr_t)body, (uintptr_t)wb, cp, &sep, 0.5f, (float)sign, grad, 1);
            if (y <= 0.20f && (rc != 1 || cp[5] != y * sign || sep != 77)) return 1;
            if (rc == 2 && fabsf(sep - sign * (3 * cp[4] - 4 * cp[5])) > 1e-5f) return 1;
            if (j && fabsf(cp[5] * sign - last) > 0.01f) return 1;
            last = cp[5] * sign;
        }
        if (fabsf(last - 1 / sqrtf(1.49f)) > 0.0001f) return 1;
    }
    return 0;
}

static int test_ride_damping(void)
{
    /* Exercise soft and firm suspensions on both sides of the old switches. */
    for (int i = 0; i <= 2; ++i) {
        float soft = i * 0.5f, base = i ? 0.025f : 0.12f;
        float last = 0;
        for (int j = -600; j <= 600; ++j) {
            float v = j * 0.0001f;
            float g = ride_compression_gain(2, v, soft) * ride_rebound_gain(v, 2 * base, base);
            if (j > -600 && fabsf(g - last) > 0.005f) return 1;
            last = g;
        }
        if (fabsf(ride_rebound_gain(-1, base * 2, base) - sqrtf(2)) > 1e-5f) return 1;
        if (ride_rebound_gain(1, base * 2, base) != 1 || ride_rebound_gain(-1, 1, 0) != 1) return 1;
        if (ride_rebound_gain(-2, base * 6, base) > 1.8501f) return 1;
        if (fabsf(ride_rebound_gain(-1, base * 1.04999f, base) -
                  ride_rebound_gain(-1, base * 1.05001f, base)) > 0.0001f) return 1;
        if (fabsf(ride_compression_gain(2, 0.6f, soft) - (2 - 0.325f * soft)) > 1e-5f) return 1;
    }
    return fabsf(ride_compression_gain(0.2f, 2, 1) - 0.48f) > 1e-5f;
}

static int test_ride_pairing(void)
{
    SuspTraceInfo tr = { 0 };
    RideWindow r = { 0 };
    float a[3] = { 0.6f, 0.8f, 0 }, b[3] = { 0, 1, 0 };
    offroad_prof_reset();
    ride_bind(0, 111);
    ride_bind(3, 222);
    tr.ride[0] = (RideSample){ .wheel_body=111, .constraint=11, .d=.48f, .u=.1f, .v=-.1f };
    tr.ride[3] = (RideSample){ .wheel_body=222, .constraint=22, .d=1.51f, .u=.98f, .v=.3f };
    ride_step(&tr, 0, 1, &r);
    /* Whole-vehicle extreme flips from 0.48 to 1.53 despite tiny individual
     * changes. The deep wheel isn't the low-damping one. */
    tr.ride[3].d = 1.53f;
    ride_contact(111, a, b);
    ride_contact(222, b, b);
    RideLinks links = ride_step(&tr, 1, 2, &r);
    if (links.linked != 9u || links.terrain != 9u) return 1;
    if (r.pairs != 2 || r.index != 3 || fabsf(r.jump - 0.02f) > 1e-5f || r.deep || r.risk ||
        r.terrain != 2 || r.changed != 1 || r.degrees != 0 || !r.on_terrain) return 1;
    tr.ride[0].d = 2.5f;
    ride_contact(111, a, b);
    ride_contact(111, b, b);
    ride_step(&tr, 1, 3, &r);
    if (r.risk != 1 || r.index || r.tick != 3 || fabsf(r.degrees - 36.87f) > 0.01f || r.terrain != 3) return 1;
    OffroadWinRow row = { 0 };
    row.ride = r;
    char line[SR_OFFROAD_LINE_CAP];
    row.rally.rebounds = 3;
    row.rally.rebound_j = 7.25f;
    unsigned n = offroad_prof_format_row(line, sizeof(line), &row);
    if (n < 7 || ut_count_char(line, ',') != 218 || strcmp(line + n - 7, ",3,7.25")) return 1;
    ride_contact(111, a, b);
    ride_bind(0, 333);
    tr.ride[0].wheel_body = 333;
    tr.ride[3].constraint++;
    r = (RideWindow){ 0 };
    links = ride_step(&tr, 1, 4, &r);
    if (links.linked || links.terrain) return 1;
    if (r.pairs) return 1;
    tr.ride[3].d = 0.5f;
    ride_step(&tr, 1, 5, &r);
    if (r.pairs != 2 || r.deep != 1 || r.risk != 1 || r.terrain) return 1;
    r = (RideWindow){ 0 };
    ride_step(NULL, 1, 6, &r);
    ride_step(&tr, 1, 7, &r);
    ride_step(&tr, 0, 8, &r);
    offroad_prof_reset();
    return r.pairs != 0;
}

static int test_ride_response(void)
{
    int lip = test_ride_lip(), damping = test_ride_damping(), pairing = test_ride_pairing();
    printf("[unit] ride response: lip=%d damping=%d pairing=%d\n", lip, damping, pairing);
    return lip || damping || pairing;
}
