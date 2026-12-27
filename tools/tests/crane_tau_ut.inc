/* Round 4 #17. Compare the hook output with two offline controls at fixed
 * torque. Positive displacement is down. This is not Havok's motor solver. */
typedef struct {
    double sag, rise, peak, tail, tension;
    int limited;
} CraneResponse;

static CraneResponse crane_response(int hz, double tau, double torque)
{
    const double arm = 6, inertia = 24000, mass = 2000, gravity = 9.8;
    const double stiffness = 200000, damping = 20000;
    const int rate = 3600, stride = rate / hz;
    double theta = 0, omega = 0, y = 0, v = 0, start = 0;
    CraneResponse r = { 0 };
    for (int i = 0; i < 5 * rate; ++i) {
        if (i == rate) {
            r.sag = arm * theta;
            start = y;
        }
        if (i == 3 * rate) r.rise = start - y;
        if (i % stride == 0) {
            /* Seek a fraction of the remaining angle per controller step. */
            double requested = inertia * (-tau * theta * hz - omega);
            double limit = torque / hz;
            if (fabs(requested) > limit) r.limited++;
            omega += fmax(-limit, fmin(requested, limit)) / inertia;
        }
        /* Initially taut at static tension. Shorten by 1 m over 2 s,
         * with continuous velocity at both ends. */
        double u = fmin(1, fmax(0, (i / (double)rate - 1) * .5));
        double reel = u * u * (3 - 2 * u), speed = 3 * u * (1 - u);
        double stretch = y - arm * theta + reel;
        double tension = fmax(0, mass * gravity + stiffness * stretch + damping * (v - arm * omega + speed));
        r.tension = fmax(r.tension, tension);
        omega += arm * tension / (inertia * rate);
        v += (gravity - tension / mass) / rate;
        theta += omega / rate;
        y += v / rate;
        r.peak = fmax(r.peak, fabs(arm * theta));
        if (i >= 4 * rate) r.tail = fmax(r.tail, fabs(y - (r.sag - 1)));
    }
    return r;
}

/* Reuse the ownership fixture before the eviction and reload tests. */
static int test_crane_tau(void)
{
    int bad = 0;
    const float originals[] = { .02f, .4f, .7f, .9f };
    int m = 543;
    for (unsigned i = 0; i < sizeof(originals) / sizeof(originals[0]); ++i) {
        float original = originals[i];
        TAU(m) = original;
        FORCE(m) = 400000;
        for (int hz = 60; hz <= 360; hz += 60) {
            float floor_tau = 30.f / hz;
            g_last_phys_dt = 1.f / hz;
            /* Deliberately supply a different IK tick from the physics tick. */
            P(data, 200, mot[m]);
            crane_ik_hook(ctrl, ad, 0, NULL, 1.f / 30, 1);
            float actual = TAU(m);
            bad |= FORCE(m) != 800000 || fabsf(actual - fmaxf(original, floor_tau)) > 1e-6f;
            CraneResponse live = crane_response(hz, actual, FORCE(m));
            CraneResponse raw = crane_response(hz, original, FORCE(m));
            CraneResponse scaled = crane_response(hz, floor_tau, FORCE(m));
            bad |= !isfinite(live.sag + live.peak + live.rise + live.tail + live.tension);
            bad |= live.limited || raw.limited || scaled.limited;
            bad |= !(live.sag > 0 && live.sag <= raw.sag + 1e-7 && live.sag <= scaled.sag + 1e-7);
            bad |= !(fabs(live.rise - 1) < .05 && live.tail < .02 && live.peak < .1);
            if (original > floor_tau) bad |= actual != original || !(live.sag < scaled.sag);
            if (original < floor_tau) bad |= !(live.sag < raw.sag);
            printf("[unit] crane %dHz %.2f->%.4f sag mm actual/raw/scaled %.4f/%.4f/%.4f rise mm %.3f/%.3f/%.3f "
                   "tail mm %.4f/%.4f/%.4f peakN %.1f/%.1f/%.1f\n",
                   hz, original, actual, live.sag * 1000, raw.sag * 1000, scaled.sag * 1000, live.rise * 1000,
                   raw.rise * 1000, scaled.rise * 1000, live.tail * 1000, raw.tail * 1000, scaled.tail * 1000,
                   live.tension, raw.tension, scaled.tension);
        }
        update_crane(m, 0);
        bad |= TAU(m) != original || FORCE(m) != 400000;
    }
    /* At constant force, accept an external tau change and restore its value. */
    TAU(m) = .02f;
    update_crane(m, 1);
    TAU(m) = .7f;
    update_crane(m, 1);
    bad |= TAU(m) != .7f || FORCE(m) != 800000;
    TAU(m) = .04f;
    update_crane(m, 1);
    bad |= fabsf(TAU(m) - 1.f / 12) > 1e-6f;
    update_crane(m, 0);
    bad |= TAU(m) != .04f || FORCE(m) != 400000;
    TAU(m) = .02f;
    FORCE(m) = 1000;
    crane_winch_reset();
    return bad;
}
