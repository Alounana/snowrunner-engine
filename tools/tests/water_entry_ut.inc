/* Synthetic local truck, including the actual observer path and a split chassis budget. */
static int test_water_entry(void)
{
    int bad = 0, enabled = g_enabled, on = g_on[G_WATER_ENTRY], prof = g_offroad_prof;
    int base = g_offroad_prof_baseline;
    float relief = g_water_entry_relief, lift = g_water_entry_lift;
    g_enabled = g_on[G_WATER_ENTRY] = 1;
    g_offroad_prof_baseline = 0;
    g_water_entry_relief = 0.38f;
    g_water_entry_lift = 1.35f;
    uintptr_t wh[96] = { 0 }, wm[96] = { 0 }, wheels[] = { (uintptr_t)wm };
    *(uintptr_t *)((uintptr_t)wm + OFF_WMODEL_WHEEL) = (uintptr_t)wh;
    float *mass = (float *)((uintptr_t)wh + OFF_WHEEL_AVG_MASS);
    TruckFrameSnapshot s = { 0 };
    s.truck = s.main_body = (uintptr_t)&s;
    s.now_ms = GetTickCount64();
    s.is_player = s.has_body = 1;
    s.fwd[0] = s.up[1] = 1;
    s.n_wheels = 1;
    s.wheels_beg = (uintptr_t)wheels;
    s.wheels_end = s.wheels_beg + sizeof(wheels);
    for (int hz = 60; hz <= 360; hz += 60) {
        float steady = 0;
        for (int scenario = 0; scenario <= 16; scenario++) {
            g_water_entry_lift = scenario == 9 ? 0 : 1.35f;
            g_water_entry_relief = scenario == 10 || scenario >= 14 ? 0 : 0.38f;
            offroad_prof_reset();
            g_offroad_prof = scenario != 7;
            *mass = scenario == 1 ? 25699 : 9719;
            s.linvel[0] = s.v_fwd = scenario == 2 ? 2 : 13;
            s.dt = 1.0f / (float)hz;
            if (scenario == 3) twk_offroad_prof_toggle_baseline();
            offroad_prof_register_player(&s);
            OffroadDragRow row = { 0 };
            if (g_offroad_prof) offroad_drag_step(&s, 0, &row);
            for (int i = 0; i < (scenario == 11 ? 0 : hz / 4); i++)
                water_entry_step(&s);
            float sum = 0, min_scale = 1;
            for (int i = 0; i < hz; i++) {
                water_entry_step(&s);
                float t = (float)(i + 1) * s.dt;
                float depth = scenario == 11 ? 1.4f : minf_s(t * 3, 1.4f);
                if (scenario == 0 && i == hz / 10) depth = (float)i * s.dt * 3;
                if (scenario == 12 && t > 0.6f) depth -= (i % 2) ? 0.02f : 0;
                if (scenario >= 14) depth = .15f - (scenario == 15 && (i % 2) ? .0001f :
                                                  scenario == 16 && i >= 1 ? .04f : 0);
                float step = 0;
                for (int k = 0; k < 8; k++) {
                    float sample[] = { scenario == 5 ? 100 : -100, 7, 0, depth, scenario == 6 ? 0.4f : -2, 15, 1, 0 };
                    /* Identical opposing deceleration at all rates. */
                    if (scenario == 0 || scenario == 1 || scenario >= 13)
                        sample[0] = -(*mass) * s.dt * (scenario == 13 ? 7.0f : 26.0f) / 8.0f;
                    offroad_fluid_hook(scenario == 8 ? (uintptr_t)wm : s.main_body, scenario == 4 ? 0x68 : 0x69, sample,
                                       0);
                    min_scale = minf_s(min_scale, sample[6]);
                    step += sample[7] * 15;
                    if (sample[6] > 1 || sample[6] < 0.619f || sample[7] < 0 || (t > 0.96f && sample[6] != 1) ||
                        (t > 0.65f && sample[7] != 0))
                        bad = 1;
                    if (t > 0.56f && t < 0.59f &&
                        ((scenario == 0 && sample[6] > 0.80f) || ((scenario == 1 || scenario >= 13) && sample[6] != 1)))
                        bad = 1;
                }
                if (step > *mass * s.dt * (scenario == 1 ? 1.35f : 1.053f) + 0.01f) bad = 1;
                if (scenario == 0 && i == hz / 10 + 1 && !(step > 0)) bad = 1;
                if (scenario == 16 && i >= 2 && step > 0) bad = 1;
                sum += step;
            }
            if (scenario == 14) steady = sum;
            if (scenario == 15 && fabsf(sum - steady) > steady * .02f) bad = 1;
            int expect_drag =
                scenario == 0 || scenario == 6 || scenario == 7 || scenario == 9 || scenario == 12 || scenario == 13;
            int expect_lift =
                scenario == 0 || scenario == 1 || scenario == 7 || scenario == 10 || scenario == 12 || scenario >= 13;
            if ((min_scale < 0.8f) != expect_drag || (sum > 0) != expect_lift || (!expect_drag && min_scale != 1))
                bad = 1;
            if (g_offroad_prof) {
                offroad_drag_finish(&s, &row);
                if ((scenario == 0 && row.medium[1].hold_j <= 0) ||
                    ((scenario == 13 || scenario == 1) && row.medium[1].hold_j != 0) ||
                    row.medium[1].hold_j > row.medium[1].relief_j + 1)
                    bad = 1;
                if ((row.medium[1].relief_j > 0) != expect_drag || fabsf(row.medium[1].lift_j - sum) > 1.5f) bad = 1;
            }
            if (bad) printf("[water] hz=%d scenario=%d scale=%.3f impulse=%.3f\n", hz, scenario, min_scale, sum);
        }
    }
    g_enabled = enabled;
    g_on[G_WATER_ENTRY] = on;
    g_offroad_prof = prof;
    g_offroad_prof_baseline = base;
    g_water_entry_relief = relief;
    g_water_entry_lift = lift;
    offroad_prof_reset();
    return bad;
}
