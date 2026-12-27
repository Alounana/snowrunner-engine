/* Exercise the production hinge entry and read back the actual motor writes.
 * Synthetic single-axis rig, no Havok contacts or wheel forces. */
typedef struct {
    float first, at50, steady, peak, end;
} FrameRateResult;

enum FrameRateCase { FRAME_STEP, FRAME_PULSE, FRAME_EXP, FRAME_BLIND };

static int run_frame_rate(int hz, enum FrameRateCase mode, FrameRateResult *out)
{
    _Alignas(16) Rig rig = { 0 };
    setup_frame_rig(&rig, 0);
    rig.h[0xd2] = 1;
    F(float, rig.h, 0xd8) = -.174533f;
    F(float, rig.h, 0xdc) = .174533f;
    F(float, rig.m, 32) = 525000;
    F(float, rig.m, 36) = 52500;
    frame_skyhook_reset();
    TruckFrameSnapshot sn = { 0 };
    uintptr_t bodies[] = { (uintptr_t)rig.a, (uintptr_t)rig.b };
    float dt = 1.f / hz, alpha = dt / (.015f + dt);
    float angle = 0, speed = 0, filtered = 0, ref_d = 0;
    int bad = 0;
    for (int i = 0; i < hz; ++i) {
        /* STEP isolates velocity at fixed pose. EXP injects the velocity
         * that yields an exponential 15 ms update through the stock filter.
         * Integration and the motor torque always use the physical speed. */
        float input = mode == FRAME_STEP ? .35f : speed;
        if (mode == FRAME_BLIND) input = 0; /* Hide speed from controller only. */
        float gain = mode == FRAME_EXP ? 1.f - expf(-dt / .015f) : alpha;
        F(float, rig.a, 0x240) = mode == FRAME_EXP ? filtered + (input - filtered) * gain / alpha : input;
        filtered += gain * (input - filtered);
        F(float, rig.b, 388) = F(float, rig.b, 408) = cosf(angle);
        F(float, rig.b, 392) = -sinf(angle);
        F(float, rig.b, 404) = sinf(angle);
        SuspTraceInfo tr = { 0 };
        int flag = 0;
        float aa = 0, eq = 0, k = 0, d = 0;
        frame_hinge_step(&sn, bodies, 2, 0, 1, 0, 1, 1, dt, 4, .5f, 0, 1000 + i * 1000 / hz, &tr, &flag, &aa, &eq, &k,
                         &d);
        float target = F(float, rig.h, 0xb0);
        bad |= !flag || !isfinite(aa) || !isfinite(eq) || !isfinite(target) || !isfinite(k) || !isfinite(d) ||
               k != F(float, rig.m, 32) || d != F(float, rig.m, 36) || fabsf(aa - angle * 57.29578f) > .001f ||
               fabsf(eq - target * 57.29578f) > .001f;
        if (mode == FRAME_STEP) {
            double u = 1. - pow(.015 * hz / (1 + .015 * hz), i + 1);
            float want = (float)(52500 + 10500 * u * u / (1 + u * u));
            ref_d = i ? ref_d + (want - ref_d) / (1 + .030f * hz) : want;
            bad |= fabsf(d - ref_d) > .1f;
            if (!i) out->first = d;
            if (i + 1 == hz / 20) out->at50 = d;
            out->steady = d;
            continue;
        }
        /* Fixed 3600 Hz semi-implicit Euler, I=5000 kg m^2, 60 kNm for 200 ms.
         * Hold only K, D and target between controller calls. */
        for (int j = 0; j < 3600 / hz; ++j) {
            float torque = i < hz / 5 ? 60000.f : 0.f;
            speed += (torque - k * (angle - target) - d * speed) / (5000.f * 3600.f);
            angle += speed / 3600.f;
            if (fabsf(angle) > out->peak) out->peak = fabsf(angle);
        }
        bad |= !isfinite(angle) || !isfinite(speed) || fabsf(angle) >= .174533f;
    }
    out->peak *= 57.29578f;
    out->end = angle * 57.29578f;
    frame_restore_all_live();
    bad |= F(float, rig.m, 32) != 525000 || F(float, rig.m, 36) != 52500 || F(float, rig.h, 0xb0) != 0;
    frame_skyhook_reset();
    return bad;
}

static int test_frame_rates(void)
{
    float visco = g_frame_visco_gain, hold = g_frame_hold_time;
    g_frame_visco_gain = 2.2f;
    g_frame_hold_time = .45f;
    int bad = 0;
    for (int hz = 60; hz <= 360; hz += 60) {
        FrameRateResult step = { 0 }, pulse = { 0 }, alt = { 0 }, blind = { 0 };
        bad |= run_frame_rate(hz, FRAME_STEP, &step);
        bad |= run_frame_rate(hz, FRAME_PULSE, &pulse);
        bad |= run_frame_rate(hz, FRAME_EXP, &alt);
        bad |= run_frame_rate(hz, FRAME_BLIND, &blind);
        printf("[unit] frame %dHz D(first/50ms/1s)=%.2f/%.2f/%.2f twist=%.5f exp=%.5f blind=%.5f end=%.5f\n", hz,
               step.first, step.at50, step.steady, pulse.peak, alt.peak, blind.peak, pulse.end);
        bad |= fabsf(step.steady - 57750) > .1f || pulse.peak < 4.9f || pulse.peak > 5.2f || fabsf(pulse.end) > .16f ||
               fabsf(pulse.peak - alt.peak) > .01f || blind.peak <= pulse.peak;
        if (hz == 60) bad |= fabsf(pulse.peak - 4.937f) > .002f;
        if (hz == 360) bad |= fabsf(pulse.peak - 5.14445f) > .002f;
    }
    g_frame_visco_gain = visco;
    g_frame_hold_time = hold;
    return bad;
}
