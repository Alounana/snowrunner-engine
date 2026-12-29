/* An interrupted 1->2 request must never execute on an unsafe step.
 * Resume only on an uphill pull with actual chassis speed in reserve. */
static int test_shift_climb(void)
{
    ShiftBand b[] = { { 0 }, { 2.24f, 1.18f, 5.3f }, { 3.f, 2.f, 7.f } };
    for (int hz = 60; hz <= 360; hz += 60) {
        for (int mode = 0; mode < 13; ++mode) {
            TruckFrameSnapshot s = {
                .action = 1, .is_player = 1, .is_auto = 1, .gear = 1, .flags = 0x201, .throttle = 1, .dt = 1.f / hz
            };
            TwkShiftMemory m = { 0 };
            s.fwd[1] = mode == 1 ? 0 : .2f;
            int confirmed = 0;
            for (int i = 0; i < 3 * hz; ++i) {
                float t = i * s.dt;
                int interrupted = t >= .55f && t < (mode == 2 || mode == 10 ? 1.1f : mode == 7 ? .95f : .6f);
                s.v_fwd = interrupted && mode == 6 ? 2.6f : 3.5f;
                s.throttle = interrupted && mode == 4 ? 0 : mode == 9 ? .4f : 1;
                s.brake = interrupted && mode == 5 ? .5f : 0;
                ShiftObservation o = { .grounded = 6, .driven = 6, .mud = .12f, .top_gear = 2, .rim = s.v_fwd };
                if (interrupted) {
                    if (mode == 3 || mode >= 10) {
                        o.grounded = mode == 3 || mode == 12 ? 2 : 0;
                        if (mode == 11) s.brake = .3f;
                        if (mode == 12) s.brake = .05f;
                    }
                    else if (mode == 7)
                        s.v_fwd -= .30f * (t - .55f);
                    else
                        o.rim += mode == 8 ? 4.f : 1.8f;
                }
                shift_predict(&m, &s, b, &o);
                if (interrupted && mode != 7 && o.suggested != 1) {
                    printf("[shift] unsafe climb request hz=%d mode=%d t=%.3f\n", hz, mode, t);
                    return 1;
                }
                if (o.suggested == 2 && o.remaining <= 0) {
                    if (o.reason != SHIFT_UP || o.wait < .899f) return 1;
                    confirmed = i;
                    break;
                }
            }
            float sec = confirmed * s.dt;
            if (!confirmed || (mode == 0 || mode == 3 || mode == 9 || mode == 12 ? sec < .9f || sec > 1.08f
                               : mode == 7 ? sec < 1.14f || sec > 1.57f
                                           : sec < 1.42f)) {
                printf("[shift] first climb hz=%d mode=%d time=%.3f\n", hz, mode, sec);
                return 1;
            }
        }
    }
    return 0;
}
