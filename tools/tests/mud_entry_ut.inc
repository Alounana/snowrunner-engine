/* Exercise actual registration, sampling and Havok dispatch with a synthetic motion. */
static struct {
    float wheel, body;
    int wrong;
} mud_ut;

static void mud_ut_linear(void *m, const float *j)
{
    if (!m || j[1] || j[2] || j[3]) mud_ut.wrong = 1;
    mud_ut.wheel += j[0];
}

static void mud_ut_point(void *m, const float *j, const float *p)
{
    if (!m || j[1] || j[2] || j[3] || p[0] != 1 || p[1] != -1 || p[2] != 2) mud_ut.wrong = 1;
    mud_ut.body += j[0];
}

static int test_mud_entry(void)
{
    int enabled = g_enabled, on = g_on[G_MUD_ENTRY], prof = g_offroad_prof, base = g_offroad_prof_baseline, bad = 0;
    float wheel = g_mud_wheel_entry_relief, body = g_mud_body_skim_relief;
    uintptr_t vt[32] = { 0 }, wb[96] = { 0 }, cb[96] = { 0 }, wh[96] = { 0 }, wm[96] = { 0 },
              list[] = { (uintptr_t)wm };
    vt[OFF_MOTION_VT_APPLY_LIN / 8] = (uintptr_t)mud_ut_linear;
    vt[OFF_MOTION_VT_APPLY_POINT / 8] = (uintptr_t)mud_ut_point;
    wb[OFF_BODY_MOTION / 8] = cb[OFF_BODY_MOTION / 8] = (uintptr_t)vt;
    *(float *)((uintptr_t)wb + OFF_BODY_INV_MASS) = 0.002f;
    *(float *)((uintptr_t)cb + OFF_BODY_INV_MASS) = 0.0001f;
    *(float *)((uintptr_t)wb + OFF_BODY_LINVEL) = *(float *)((uintptr_t)cb + OFF_BODY_LINVEL) = 12;
    wh[OFF_WHEEL_WHEEL_BODY / 8] = (uintptr_t)wb;
    wm[OFF_WMODEL_WHEEL / 8] = (uintptr_t)wh;
    TruckFrameSnapshot s = { 0 };
    s.truck = s.main_body = (uintptr_t)cb;
    s.wheels_beg = (uintptr_t)list;
    s.wheels_end = s.wheels_beg + 8;
    s.n_wheels = s.is_player = s.has_body = 1;
    s.fwd[0] = s.up[1] = 1;
    g_enabled = 1;
    g_offroad_prof_baseline = 0;
    g_mud_wheel_entry_relief = 0.55f;
    g_mud_body_skim_relief = 0.85f;
    for (int hz = 60; hz <= 360; hz += 60) {
        s.dt = 1.0f / (float)hz;
        for (int test = 0; test <= 40; ++test) {
            g_on[G_MUD_ENTRY] = test != 9;
            g_offroad_prof = test != 10 && test != 35;
            offroad_prof_reset();
            if (test == 8) twk_offroad_prof_toggle_baseline();
            memset(&mud_ut, 0, sizeof(mud_ut));
            s.now_ms = GetTickCount64();
            s.v_fwd = s.linvel[0] = test == 7 ? 0.2f : 12;
            s.brake = test == 5 ? 1 : 0;
            s.handbrake = test == 6;
            offroad_prof_register_player(&s);
            for (int i = 0; i < (test == 11 ? 1 : hz / 4); i++)
                mud_entry_step(&s, NULL);
            float v[24] = { 0 }, p[24] = { 0 };
            v[3] = 1;
            v[4] = test == 15 ? 8 : -8;
            v[6] = 6;
            v[8] = v[14] = 1;
            v[16] = test == 12 ? 1.1f : 0.3f;
            v[17] = 0.6f;
            v[18] = 20;
            v[19] = 10;
            v[20] = 10;
            v[21] = 1.25f;
            p[0] = test == 15 ? 10 : -10;
            p[3] = test == 3 ? 0.26f : 0.02f;
            p[8] = 1;
            p[9] = -1;
            p[10] = 2;
            p[12] = test == 4 ? 28 : (test == 24 ? 8 : 4);
            p[17] = 2;
            uint32_t grid[] = { 0, test == 2 ? 1u : 5u, test == 2 ? 1u : 2u, test != 14 };
            memcpy(p + 20, grid, sizeof(grid));
            memcpy(v + 23, grid + 3, 4);
            /* One small bumper cell, or a single broad belly cell. */
            if (test == 21 || test == 22) {
                uint32_t one[] = { 1, 1 };
                memcpy(p + 21, one, sizeof(one));
                p[12] = test == 21 ? 0.4f : 2.0f;
                p[17] = 1;
            }
            if (test == 23) { /* Oblique projected axle, measured X contains 3 lateral units. */
                v[12] = 0.4f;
                v[14] = 0.8f;
                v[4] = -5;
            }
            if (test == 13) p[12] = NAN;
            if (test == 16) v[14] = 0;
            int points = test == 1 ? 7 : (test == 17 ? 2 : (test == 18 ? 0 : 1));
            if (test >= 25) {
                /* Split the same 2 m² patch across 2, 3, 4 or 16 cells.
                 * Total drag and application point stay fixed. */
                points = test == 25 ? 2 : (test == 26 ? 3 : (test == 28 ? 16 : 4));
                if (test == 29) points = 17; /* never apply only the stored prefix */
                if (test == 30 || test == 35) points = 3;
                if (test == 32) points = 9;
                p[0] = -24.0f / (float)points;
                p[3] = test == 34 ? 0.17f : 0.05f;
                p[12] = 8;
                grid[1] = (uint32_t)points;
                grid[2] = 8;
                if ((test >= 30 && test <= 32) || test == 35) {
                    /* Azov, 27 cells across a face, about 0.684 m² each. */
                    p[12] = 9.24f;
                    grid[1] = 9;
                    grid[2] = 3;
                }
                memcpy(p + 20, grid, sizeof(grid));
            }
            if (test >= 36) {
                /* Brake for .6 s, 1 s, or 1.5 s. Compare handbrake and stopped entry. */
                int n = test == 36 ? hz * 3 / 5 : test == 38 ? hz * 3 / 2 : hz;
                for (int i = 0; i <= n; ++i) {
                    s.handbrake = test == 39 && i < n;
                    s.brake = i < n && test != 39 ? .021f : 0;
                    s.v_fwd = s.linvel[0] = test == 40 && i < n ? 0 : 12;
                    offroad_fluid_hook((uintptr_t)wb, 0x68, v, 6);
                    mud_entry_step(&s, NULL);
                    if (i < n && mud_ut.wheel != 0) bad = 1;
                }
                float want = test == 36 ? 4.4f : test == 37 ?
                    4.4f * (1 - eb_smoothstep(.12f, .65f, .35f + .5f * s.dt)) : 0;
                if (fabsf(mud_ut.wheel - want) > .001f) {
                    printf("[mud] brake hz=%d test=%d got=%.6f want=%.6f\n", hz, test, mud_ut.wheel, want);
                    bad = 1;
                }
                continue;
            }
            if (test != 19) offroad_fluid_hook((uintptr_t)wb, 0x68, v, 6);
            for (int i = 0; i < points; i++) {
                if (test == 33 && i == points - 1) p[3] = 0.26f;
                offroad_fluid_hook((uintptr_t)cb, 0x68, p, 5);
            }
            if (test == 19) offroad_fluid_hook((uintptr_t)wb, 0x68, v, 6);
            if (test == 24) { /* Late hits across several faces must veto the entire batch. */
                for (uint32_t face = 1; face <= 3; face++) {
                    memcpy(p + 20, &face, 4);
                    offroad_fluid_hook((uintptr_t)cb, 0x68, p, 5);
                }
            }
            if (test == 20) s.now_ms += 300;
            MudStep step = { 0 };
            mud_entry_step(&s, g_offroad_prof ? &step : NULL);
            MudReport m;
            mud_entry_drain(&m);
            int positive =
                test == 0 || test == 10 || test == 17 || test == 18 || test == 19 || test == 21 || test == 23;
            float expect_w = positive ? 4.4f : 0;
            float expect_b = (positive || test == 11 || test == 12) ? 8.5f * (float)points : 0;
            if (test == 21) {
                float f = 1 - eb_smoothstep(0.25f, 0.65f, 0.4f / 3);
                expect_w *= f;
                expect_b *= f;
                if (m.cover_pk != 1 || m.blocked_n) bad = 1;
            }
            if (test == 24 && (m.faces_pk != 4 || m.points_pk != 4 || m.blocked_n != 1)) bad = 1;
            if (test == 17) {
                float f = (1 - eb_smoothstep(0.25f, 0.65f, 0.2f)) * (1 - eb_smoothstep(1.5f, 4.5f, 1.6f));
                expect_w *= f;
                expect_b *= (1 - eb_smoothstep(0.25f, 0.65f, 0.2f)) *
                            (1 - eb_smoothstep(sqrtf(1.5f), sqrtf(5.5f), sqrtf(1.6f)));
            }
            if (test >= 25) {
                int veto = test == 29 || test == 32 || test == 33;
                float area = (test >= 30 && test <= 32) || test == 35 ? 18.48f * (float)points / 27 : 2;
                float depth = test == 34 ? 0.5f : 1;
                expect_b = veto ? 0 : 24 * 0.85f * (1 - eb_smoothstep(sqrtf(1.5f), sqrtf(5.5f), sqrtf(area))) * depth;
                expect_w = veto ? 0 : 4.4f * (1 - eb_smoothstep(0.06f, 0.26f, p[3])) *
                    (1 - eb_smoothstep(1.5f, 4.5f, area));
                if (g_offroad_prof && (m.blocked_n != (unsigned)veto || m.body_fix_n != (veto ? 0u : (unsigned)points))) bad = 1;
                if (test == 30 && !(mud_ut.body / 24 > 0.76f && mud_ut.body / 24 < 0.79f)) bad = 1;
                if (test == 31 && !(mud_ut.body / 24 > 0.56f && mud_ut.body / 24 < 0.59f)) bad = 1;
            }
            if (g_offroad_prof && (step.blocked != m.blocked_n ||
                fabsf(step.wheel_return - mud_ut.wheel) > 0.001f || fabsf(step.body_return - mud_ut.body) > 0.001f ||
                (test == 0 && (step.body_x != -10 || step.wheel_x != -8 || step.points != 1 || step.wheels != 1)) ||
                (test == 24 && (step.points != 4 || step.body_x != -40 || !step.blocked)))) bad = 1;
            if (mud_ut.wrong || fabsf(mud_ut.wheel - expect_w) > 0.001f || fabsf(mud_ut.body - expect_b) > 0.001f ||
                (g_offroad_prof &&
                 (fabsf(m.wheel_relief_j - mud_ut.wheel) > 0.001f || fabsf(m.body_relief_j - mud_ut.body) > 0.001f)) ||
                (test >= 1 && test <= 4 && m.blocked_n != 1) ||
                (test == 0 && (m.pure_n != 1 || m.cap_n != 1 || m.cells_pk != 10 || m.faces_pk != 1 || m.pure_j != -8 ||
                               m.lateral_abs_j != 6 || m.slip_pk != 2 || m.paddle_min != 1 || m.mult_pk != 1 ||
                               m.invalid_n || fabsf(m.area_pk - 0.8f) > 0.001f || fabsf(m.cover_pk - 0.1f) > 0.001f))) {
                printf("[mud] hz=%d test=%d got=%.3f/%.3f expected=%.3f/%.3f\n", hz, test, mud_ut.wheel, mud_ut.body,
                       expect_w, expect_b);
                bad = 1;
            }
            if (test == 0) {
                /* Low-speed body skim (1.0 & 1.5 m/s) and 14 cm shallow belly still return relief. */
                float ls_speeds[] = { 1.0f, 1.5f };
                for (int si = 0; si < 2; ++si) {
                    memset(&mud_ut, 0, sizeof(mud_ut));
                    s.v_fwd = s.linvel[0] = ls_speeds[si];
                    *(float *)((uintptr_t)cb + OFF_BODY_LINVEL) = ls_speeds[si];
                    float lp[24] = { 0 };
                    lp[0] = -10;
                    lp[3] = 0.14f;
                    lp[8] = 1;
                    lp[9] = -1;
                    lp[10] = 2;
                    lp[12] = 4;
                    lp[17] = 2;
                    uint32_t lg[] = { 0, 5u, 2u, 1u };
                    memcpy(lp + 20, lg, sizeof(lg));
                    offroad_fluid_hook((uintptr_t)cb, 0x68, lp, 5);
                    mud_entry_step(&s, NULL);
                    float w_d = 1 - eb_smoothstep(0.08f, 0.26f, 0.14f);
                    float w_v = eb_smoothstep(0.25f, 1.5f, ls_speeds[si]);
                    float exp_ls = 10 * 0.85f * w_d * w_v;
                    if (fabsf(mud_ut.body - exp_ls) > 0.002f || !(mud_ut.body > 4.0f)) {
                        printf("[mud] low-speed hz=%d v=%.1f got=%.4f exp=%.4f\n", hz, ls_speeds[si], mud_ut.body,
                               exp_ls);
                        bad = 1;
                    }
                }
                *(float *)((uintptr_t)cb + OFF_BODY_LINVEL) = 12;
            }
            if (test == 18) {
                for (int i = 1; i < hz; i++) {
                    offroad_fluid_hook((uintptr_t)wb, 0x68, v, 6);
                    mud_entry_step(&s, NULL);
                }
                /* Integral of the symmetric time ramp is (0.12+0.65)/2 s. */
                if (fabsf(mud_ut.wheel / (float)hz - 4.4f * 0.385f) > 0.002f) bad = 1;
                mud_entry_drain(&m);
                offroad_fluid_hook((uintptr_t)wb, 0x68, v, 6);
                mud_entry_step(&s, NULL);
                mud_entry_drain(&m);
                if (m.wheel_fix_n) bad = 1;
                /* A brief hole does not rearm the wheel, a dry approach does. */
                for (int i = 0; i < hz / 20; i++)
                    mud_entry_step(&s, NULL);
                offroad_fluid_hook((uintptr_t)wb, 0x68, v, 6);
                mud_entry_step(&s, NULL);
                mud_entry_drain(&m);
                if (m.wheel_fix_n) bad = 1;
                for (int i = 0; i < hz / 5; i++)
                    mud_entry_step(&s, NULL);
                offroad_fluid_hook((uintptr_t)wb, 0x68, v, 6);
                mud_entry_step(&s, NULL);
                mud_entry_drain(&m);
                if (m.wheel_fix_n != 1 || fabsf(m.wheel_relief_j - 4.4f) > 0.001f) bad = 1;
            }
        }
    }
    g_enabled = enabled;
    g_on[G_MUD_ENTRY] = on;
    g_offroad_prof = prof;
    g_offroad_prof_baseline = base;
    g_mud_wheel_entry_relief = wheel;
    g_mud_body_skim_relief = body;
    offroad_prof_reset();
    printf("[unit] mud wheel entry, skim and broad-contact veto: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
