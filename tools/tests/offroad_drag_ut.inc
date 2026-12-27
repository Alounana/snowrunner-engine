static int test_offroad_drag(void)
{
    TruckFrameSnapshot s = { 0 };
    int bad = 0, prev = g_offroad_prof;
    g_offroad_prof = 1;
    offroad_prof_reset();
    s.throttle = s.fwd[0] = 1;
    s.gear = 4;
    /* Slow fall, interruption by either pedal, handbrake or a different drive segment. */
    for (int hz = 60; hz <= 360; hz += 60) {
        for (int scenario = 0; scenario <= 5; scenario++) {
            OffroadDragRow r = { 0 };
            int hits = 0;
            s.dt = 1.0f / (float)hz;
            for (int i = 0; i <= hz; i++) {
                int mid = i == hz / 4;
                s.v_fwd = 14.0f - (scenario == 5 ? 4.0f : 6.0f) * (float)i / (float)hz;
                s.throttle = scenario == 1 && mid ? 0.1f : 1.0f;
                s.brake = scenario == 2 && mid ? 0.2f : 0.0f;
                s.handbrake = scenario == 3 && mid;
                int trigger = offroad_drag_step(&s, i && !(scenario == 4 && mid), &r);
                hits += trigger;
                if (trigger && (r.drop_ms > 500.1f || r.drop_from - r.vfwd < 9.999f)) bad = 1;
                if (i == hz / 2 && hits != (scenario == 0)) bad = 1;
            }
            if (hits != (scenario != 5)) bad = 1;
        }
    }

    /* Exercise the real player filter and drain. Include a different vehicle, an
     * unsupported medium, a reverse impulse, and a carrier with one submerged wheel. */
    uintptr_t chassis[192] = { 0 }, wm[96] = { 0 }, wh[64] = { 0 }, wb[8] = { 0 };
    uintptr_t wheels[] = { (uintptr_t)wm };
    uintptr_t name = (uintptr_t)chassis + OFF_CHASSIS_MODEL_KEY;
    memcpy((void *)name, "test,car", 8);
    *(uint64_t *)(name + 16) = 8;
    *(uint64_t *)(name + 24) = 15;
    *(uintptr_t *)((uintptr_t)wm + OFF_WMODEL_WHEEL) = (uintptr_t)wh;
    *(uintptr_t *)((uintptr_t)wh + OFF_WHEEL_WHEEL_BODY) = (uintptr_t)wb;
    *(float *)((uintptr_t)wh + OFF_WHEEL_RADIUS) = 0.5f;
    *(float *)((uintptr_t)wh + OFF_WHEEL_MUD_DEPTH) = 0.14f;
    *(float *)((uintptr_t)wh + OFF_WHEEL_WATER_DEPTH) = 1.22f;
    *(float *)((uintptr_t)wh + OFF_WHEEL_AVG_MASS) = 1024;
    s.chassis = (uintptr_t)chassis;
    s.main_body = (uintptr_t)&s;
    s.n_wheels = 1;
    s.wheels_beg = (uintptr_t)wheels;
    s.wheels_end = s.wheels_beg + sizeof(wheels);
    s.is_player = s.has_body = 1;
    s.now_ms = GetTickCount64();
    s.truck = (uintptr_t)&s;
    offroad_prof_register_player(&s);
    int old_entry = g_on[G_MUD_ENTRY], old_enabled = g_enabled;
    float old_support = g_mud_body_shallow_support;
    g_offroad_prof = 0;
    for (int i = 0; i < 9; ++i) {
        g_enabled = i != 8;
        g_on[G_MUD_ENTRY] = i != 4;
        g_mud_body_shallow_support = i == 5 ? 1.0f : 0.2f;
        float p[] = { 10, -3, 1, i == 1 ? 0.35f : i == 2 ? 0.60f : i == 7 ? -1.0f : 0.10f };
        offroad_fluid_hook(i == 3 ? (uintptr_t)wb : s.main_body, i == 6 ? 0x69 : 0x68, p, 8);
        float want = i == 0 ? 0.2f : i == 1 ? 0.6f : 1.0f;
        if (twk_absf(p[2] - want) > 1e-5f || twk_absf(p[0] - 10 * want) > 1e-5f || p[1] != -3) bad = 1;
    }
    g_mud_body_shallow_support = old_support;
    g_on[G_MUD_ENTRY] = old_entry;
    g_enabled = old_enabled;
    g_offroad_prof = 1;
    OffroadDragRow r = { 0 };
    offroad_drag_step(&s, 0, &r);
    float drag[] = { -10.25f, 2.5f, 8, 0.75f, -2.0f, 15, 1, 0 }, push[] = { 4, 0, 0 };
    offroad_fluid_hook(s.main_body, 0x69, drag, 0);
    offroad_fluid_hook((uintptr_t)wb, 0x68, drag, 1);
    offroad_fluid_hook((uintptr_t)wb, 0x68, push, 2);
    offroad_fluid_hook((uintptr_t)wm, 0x68, push, 2);
    offroad_fluid_hook(s.main_body, 0x70, drag, 0);
    float split[] = { 4, -1.5f, 0 };
    offroad_fluid_hook(s.main_body, 0x69, split, 3);
    offroad_fluid_hook((uintptr_t)wb, 0x69, split, 4);
    offroad_fluid_hook((uintptr_t)wb, 0x69, drag, 1);
    offroad_fluid_hook((uintptr_t)wb, 0x69, split, 2);
    offroad_fluid_hook(s.main_body, 0x68, split, 3);
    offroad_fluid_hook((uintptr_t)wb, 0x68, split, 4);
    offroad_drag_finish(&s, &r);
    if (r.medium[0].buoy_j[0] != 4 || r.medium[0].y_j[1] != 2.5f || r.medium[0].split_n[1] != 1) bad = 1;
    const OffroadMedium *w = &r.medium[1];
    if (w->split_n[0] != 1 || w->split_n[1] != 1 || w->down_pk != 2 || w->y_j[0] != 2.5f || w->y_j[1] != 2.5f ||
        fabsf(w->y_j[2] + 1.5f) > 0.001f || w->buoy_j[0] != 4 || w->buoy_j[1] != 4 ||
        fabsf(w->drag_y_j[0] + 1.5f) > 0.001f || fabsf(w->drag_y_j[1] + 1.5f) > 0.001f)
        bad = 1;
    if (r.medium[0].wheel_n != 1 || r.medium[0].thrust_n != 1 || r.medium[0].body_n ||
        fabsf(r.medium[0].wheel_j + 14.25f) > 0.01f || fabsf(r.medium[0].thrust_j - 4) > 0.01f ||
        r.medium[1].body_n != 1 || fabsf(r.medium[1].depth_pk - 0.75f) > 0.001f ||
        fabsf(r.medium[1].body_j + 10.25f) > 0.01f || strcmp(r.model, "test_car") || strcmp(r.wheels, "500/140/1220") ||
        r.mass_kg != 1024 || r.wet != 1 || r.sunk != 1)
        bad = 1;
    offroad_fluid_hook(s.main_body, 0x69, drag, 0);
    OffroadDragRow switched = { 0 };
    offroad_drag_step(&s, 0, &switched);
    offroad_drag_finish(&s, &switched);
    if (switched.medium[1].body_n || r.segment == switched.segment) bad = 1;
    int enabled = g_enabled, mud = g_on[G_MUD_ENTRY], water = g_on[G_WATER_ENTRY];
    g_enabled = g_on[G_MUD_ENTRY] = g_on[G_WATER_ENTRY] = 1;
    g_offroad_prof = 0;
    s.up[1] = 1;
    s.linvel[0] = 12;
    for (int hz = 60; hz <= 360; hz += 60) {
        fluid_ramp_step(NULL);
        s.dt = 1.f / hz;
        fluid_ramp_step(&s);
        if (fluid_ramp_sample(RAMP_WATER_BODY, (uintptr_t)wb, .4f, -1, 0) != 1) bad = 1;
        for (int i = 0; i < hz / 2; i++) fluid_ramp_step(&s);
        for (int i = 0; i < 5 * hz; ++i) {
            float wheel[24] = { 0 };
            wheel[4] = -10;
            wheel[16] = .5f;
            wheel[23] = 1;
            offroad_fluid_hook((uintptr_t)wb, 0x69, wheel, 7);
            if (wheel[2] != .08f) bad = 1;
            fluid_ramp_step(&s);
        }
        float last = 0;
        for (int i = 0; i <= hz * 2 + 2; i++) {
            if (i) fluid_ramp_step(&s);
            if (i == hz / 2 + 1) {
                if (fluid_ramp_sample(RAMP_WATER_BODY, 0, .5f, 1, 0) != 1 ||
                    fluid_ramp_sample(RAMP_MUD_BODY, 0, .5f, 1, 0) != 1) bad = 1;
                for (int pause = 0; pause < hz * 3; ++pause) {
                    s.linvel[0] = pause < hz ? 0 : 12;
                    fluid_ramp_step(&s);
                    float drag_x = pause < hz ? -1 : 1;
                    if (fluid_ramp_sample(RAMP_WATER_BODY, 0, .5f, drag_x, 0) != 1 ||
                        fluid_ramp_sample(RAMP_MUD_BODY, 0, .5f, drag_x, 0) != 1) bad = 1;
                }
                fluid_ramp_step(&s);
            }
            float v[24] = { 0 };
            v[4] = -10;
            v[16] = .5f;
            v[23] = 1;
            offroad_fluid_hook((uintptr_t)wb, 0x69, v, 7);
            float k = v[2];
            if (k + .00001f < last || k > 1 || fabsf(v[4] + k * 10) > .0001f ||
                (!i && k != .08f) || (i == hz && fabsf(k - .2525f) > .0001f) ||
                (i > hz * 2 && k != 1) || fluid_ramp_sample(RAMP_WATER_WHEEL, (uintptr_t)wb, .5f, 1, 0) != 1)
                bad = 1;
            last = k;
            float p[24] = { -10, 8, 0, .5f };
            p[23] = 1;
            offroad_fluid_hook(s.main_body, 0x68, p, 5);
            if (p[6] != k || p[1] != 8 || fabsf(p[0] + k * 10) > .0001f) bad = 1;
            float body[] = { -10, 8, 0, .5f, 0, 1, 1, 0 };
            offroad_fluid_hook(s.main_body, 0x69, body, 0);
            if (body[6] != k) bad = 1;
        }
        for (int i = 0; i < hz / 2; i++) {
            fluid_ramp_step(&s);
            float k = fluid_ramp_sample(RAMP_WATER_WHEEL, (uintptr_t)wb, .5f, -1, 0);
            if (i > hz / 4 && k != .08f) bad = 1;
        }
        if (fluid_ramp_sample(RAMP_WATER_BODY, (uintptr_t)wb, .5f, -1, 0) != .08f) bad = 1;
        if (fluid_ramp_sample(RAMP_MUD_BODY, (uintptr_t)wb, .5f, -1, 0) != .08f) bad = 1;
        s.truck++;
        fluid_ramp_step(&s);
        if (fluid_ramp_sample(RAMP_MUD_BODY, (uintptr_t)wb, .5f, -1, 0) != 1 ||
            fluid_ramp_sample(RAMP_MUD_WHEEL, (uintptr_t)wb, .5f, -1, 0) != 1)
            bad = 1;
        for (int i = 0; i < hz / 2; ++i) fluid_ramp_step(&s);
        /* Wheels lead by one second. Drop each channel separately while the other stays immersed. */
        for (int i = 0; i <= 4 * hz; ++i) {
            if (i) fluid_ramp_step(&s);
            if (i <= 3 * hz || i >= 4 * hz) {
                float wheel[24] = { 0 };
                wheel[4] = -10;
                wheel[16] = .5f;
                wheel[23] = 1;
                offroad_fluid_hook((uintptr_t)wb, 0x68, wheel, 6);
                float k = wheel[2];
                if (((!i || i == 4 * hz) && k != .08f) || (i == hz && fabsf(k - .2525f) > .0001f) ||
                    (i >= 2 * hz && i <= 3 * hz && fabsf(k - 1) > .0001f) || fabsf(wheel[4] + k * 10) > .0001f)
                    bad = 1;
            }
            if (i == 2 * hz && fluid_ramp_sample(RAMP_MUD_WHEEL, (uintptr_t)wb + 1, .5f, -1, 0) != .08f) bad = 1;
            if (i < hz || (i > 2 * hz && i < 3 * hz)) continue;
            float p[24] = { -10, 8, 0, .5f };
            p[23] = 1;
            offroad_fluid_hook(s.main_body, 0x68, p, 5);
            if (((i == hz || i == 3 * hz) && p[6] != .08f) ||
                ((i == 2 * hz || i == 4 * hz) && fabsf(p[6] - .2525f) > .0001f))
                bad = 1;
        }
    }
    g_enabled = enabled;
    g_on[G_MUD_ENTRY] = mud;
    g_on[G_WATER_ENTRY] = water;
    offroad_prof_reset();
    g_offroad_prof = prev;
    return bad;
}
