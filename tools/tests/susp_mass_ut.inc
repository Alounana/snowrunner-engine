/* Round 4 #15. Zero lever arm gives an upper bound for each mass pair.
 * XML inputs are proxies, not measured Havok masses or constraint limits. */
static int rally_mass_test(void)
{
    static const struct {
        float frame, wheel, travel;
    } cases[] = {
        { 760, 75, .30f },      /* TUZ 166 front */
        { 760, 75, .22f },      /* TUZ 166 rear */
        { 12750, 600, .20f },   /* CAT 770G front */
        { 12250, 1200, .10f },  /* CAT 770G rear */
        { 24500, 1200, .10f },  /* double the mounting mass only */
        { 5998, 5998, .10f },   /* 2999 kg */
        { 6000, 6000, .10f },   /* 3000 kg */
        { 6002, 6002, .10f },   /* 3001 kg */
        { 12000, 12000, .10f }, /* 6000 kg */
    };
    TwkSuspDamperParams dp = { 1, 1, 0, 1, 1, 0, .1f };
    TwkSuspZoneParams zp = { .bump_damping = 3 };
    uintptr_t body = rally_body(0), wheel = rally_body(2);
    g_susp_split_damping = g_susp_travel_brake = 0;
    g_susp_bump_zone = .1f;
    g_susp_bump_force = 2;
    for (int hz = 60; hz <= 360; hz += 60) {
        float dt = 1.f / hz;
        for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            float raw = 1.f / (1.f / cases[i].frame + 1.f / cases[i].wheel);
            float used = fminf(raw, 3000.f);
            float displacement[2] = { 0 };
            for (int control = 0; control < 2; ++control) {
                rally_fixture(cases[i].frame);
                R3F(wheel, OFF_BODY_COM + 8) = R3F(wheel, OFF_BODY_POS + 8) = 0;
                R3F(wheel, OFF_BODY_INV_MASS) = 1.f / cases[i].wheel;
                R3F(wheel, OFF_BODY_LINVEL + 4) = .8f;
                RallyReport report = { 0 };
                RideSample sample = { 0 };
                RallyWheel w = {
                    .wb = wheel, .mate = -1, .sign = 1, .damage = 1, .travel = cases[i].travel, .sample = &sample
                };
                for (int t = 0; t < hz / 10; ++t) {
                    RallyStep step = { 0 };
                    w.u = .4f + displacement[control] / w.travel;
                    R3_CHECK(rally_prepare(&step, w, body));
                    R3_CHECK(fabsf(step.wheels[0].mass - used) < .001f);
                    if (control) step.wheels[0].mass = raw;
                    rally_apply(&step, dt, &dp, &zp, &report);
                    if (!t) {
                        float dv = .8f * (1 - expf(-18 * dt));
                        R3_CHECK(fabsf(sample.transfer_j / raw - dv * (control ? 1 : used / raw)) < 1e-6f);
                    }
                    R3_CHECK(sample.post_comp > 0 && sample.post_comp < sample.comp && rally_sum_y == 0);
                    displacement[control] += .5f * (sample.comp + sample.post_comp) * dt;
                    R3_CHECK(displacement[control] < .6f * w.travel);
                }
                R3_CHECK(report.damped == (unsigned)(hz / 10));
                if (w.travel == .1f) R3_CHECK(report.stops > 0);
            }
            float diff = displacement[0] - displacement[1];
            if (raw <= 3000)
                R3_CHECK(fabsf(diff) < 1e-7f);
            else if (raw < 3002)
                R3_CHECK(diff > 0 && diff < .00002f);
            else {
                R3_CHECK(diff > .005f);
                printf("[unit] rally 6000kg %dHz capped/control mm %.4f/%.4f\n", hz, displacement[0] * 1000,
                       displacement[1] * 1000);
            }
        }
    }
    return 0;
}
