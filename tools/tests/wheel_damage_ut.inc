static int test_wheel_damage_curve(void)
{
    TwkCfg saved = g_twk_cfg;
    uintptr_t model[96] = { 0 }, wheel[96] = { 0 }, body[8] = { 0 }, foreign[96] = { 0 };
    uintptr_t wheels[] = { (uintptr_t)model };
    *(uintptr_t *)((uintptr_t)model + OFF_WMODEL_WHEEL) = (uintptr_t)wheel;
    *(uintptr_t *)((uintptr_t)wheel + OFF_WHEEL_WHEEL_BODY) = (uintptr_t)body;
    *(uintptr_t *)((uintptr_t)foreign + OFF_WHEEL_WHEEL_BODY) = (uintptr_t)foreign;
    TruckFrameSnapshot snap = { 0 };
    snap.is_player = 1;
    snap.truck = (uintptr_t)&snap;
    snap.wheels_beg = (uintptr_t)wheels;
    snap.wheels_end = snap.wheels_beg + sizeof(wheels);
    offroad_prof_reset();
    snap.now_ms = GetTickCount64();
    g_enabled = g_on[G_DAMAGE] = 1;
    g_offroad_prof = 0;
    g_wheel_damage_full_speed = 24;
    offroad_prof_register_player(&snap);
    int bad = 0;
    static const struct {
        float speed, in, out;
    } cases[] = {
        { 7, 1, 1 }, { 8, 1, 1 }, { 8.01f, 1, 0.000000390625f }, { 12, 1, 0.0625f },
        { 16, 1, 0.25f }, { 20, 2, 1.125f }, { 24, 1, 1 }, { 30, 1, 1 }, { 12, 0, 0 },
    };
    unsigned char ev[72] __attribute__((aligned(8))) = { 0 }, expected[72];
    ev[0x3a] = 1;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        memcpy(ev + 0x28, &cases[i].speed, 4);
        memcpy(ev + 0x34, &cases[i].in, 4);
        memcpy(expected, ev, sizeof(ev));
        wheel_damage_hook((uintptr_t)wheel, ev);
        float out;
        memcpy(&out, ev + 0x34, 4);
        bad |= !(fabsf(out - cases[i].out) < 1e-8f);
        memcpy(ev + 0x34, &cases[i].in, 4);
        bad |= memcmp(ev, expected, sizeof(ev)) != 0;
    }
    float speed = 16, mult = 1;
    memcpy(ev + 0x28, &speed, 4);
    memcpy(ev + 0x34, &mult, 4);
    wheel_damage_hook((uintptr_t)foreign, ev);
    ev[0x3a] = 0;
    wheel_damage_hook((uintptr_t)wheel, ev);
    ev[0x3a] = 1;
    g_on[G_DAMAGE] = 0;
    wheel_damage_hook((uintptr_t)wheel, ev);
    g_on[G_DAMAGE] = 1;
    g_wheel_damage_full_speed = 0;
    wheel_damage_hook((uintptr_t)wheel, ev);
    bad |= memcmp(ev + 0x34, &mult, 4) != 0;
    offroad_prof_reset();
    g_twk_cfg = saved;
    printf("[unit] wheel collision damage curve: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
