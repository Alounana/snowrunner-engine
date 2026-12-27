/* Synthetic bends and matched controls. Inputs use chassis-local yaw,
 * independent of the profiler. Check first committed gear, not candidates. */
static int test_shift_turns(void)
{
    const ShiftBand b[] = { {0}, {4,3,9}, {6,5,13}, {9,8,19}, {12,11,25}, {15,14,31} };
    for (int hz = 60; hz <= 360; hz += 60) {
        TruckFrameSnapshot bend = { .action=1, .is_player=1, .flags=1, .is_auto=1, .gear=2,
                                    .dt=1.f/hz, .throttle=1, .v_fwd=9, .up={0,1,0}, .angvel={0,.1f,0} };
        ShiftObservation obs = { .driven=4, .grounded=2, .top_gear=5, .steer_rad=.14f, .rim=9 };
        TwkShiftMemory mem = {0};
        for (int i=0; i<hz/4; i++) shift_predict(&mem,&bend,b,&obs);
        float earned = mem.wait;
        if (!mem.turn_left || !earned) return 1;
        obs.grounded=1;
        for (int i=0; i<hz/5; i++) {
            shift_predict(&mem,&bend,b,&obs);
            if (obs.suggested!=2 || obs.reason!=SHIFT_AIR || mem.wait!=earned || !mem.turn_left) return 1;
        }
        obs.grounded=2;
        shift_predict(&mem,&bend,b,&obs);
        if (mem.wait<=earned || !mem.turn_left) return 1;
        for (int k=0; k<16; ++k) {
            TruckFrameSnapshot s = { .action=1, .is_player=1, .flags=0x201, .is_auto=1,
                                     .gear=4, .dt=1.0f/(float)hz, .throttle=1 };
            TwkShiftMemory m = {0};
            int reason = 0, picked = 4;
            int expect = 4, why = SHIFT_TURN_HOLD;
            for (int j=0; j<2*hz; ++j) {
                float t = (float)j*s.dt;
                float ramp = fminf(0.60f, fmaxf(0,t-0.2f));
                ShiftObservation o = { .driven=4, .grounded=4, .top_gear=5, .steer_rad=0.14f };
                /* A tilted truck uses its own up axis, not world Y. */
                s.up[0]=0.6f; s.up[1]=0.8f;
                s.angvel[0]=-0.06f; s.angvel[1]=-0.08f;
                s.v_fwd = 8.7f - 1.25f*ramp;
                switch(k) {
                case 0: /* still above the new rolling match point */
                    s.v_fwd=13.7f-1.25f*ramp; break;
                case 1: /* yaw without steering */
                    o.steer_rad=0; expect=3; why=SHIFT_PULL; break;
                case 2: /* steering with pure roll */
                    s.angvel[0]=0.8f; s.angvel[1]=-0.6f; expect=3; why=SHIFT_PULL; break;
                case 3: /* short bump during steady drive */
                    if (t>0.05f) o.steer_rad=0;
                    expect=3; why=SHIFT_PULL; break;
                case 4: /* suppress a marginal upshift */
                    s.v_fwd=12.6f; break;
                case 5: /* long arc with useful acceleration */
                    s.v_fwd=15.8f+2.0f*t; expect=5; why=SHIFT_UP; break;
                case 6: /* uphill */
                    s.fwd[1]=0.20f; expect=3; why=SHIFT_HILL; break;
                case 7: /* mud */
                    o.mud=0.3f; expect=3; why=SHIFT_MUD; break;
                case 8: /* sustained spin */
                    s.v_fwd=7.7f; o.rim=13; expect=3; why=SHIFT_SPIN; break;
                case 9: /* tightening left turn on throttle */
                case 10: /* tightening right turn on coast */
                    o.steer_rad=k==9 ? -0.52f : 0.52f;
                    s.angvel[1]=k==9 ? 0.38f : -0.38f;
                    s.v_fwd=8.6f-3.0f*ramp;
                    s.throttle=k==9 ? 1 : 0;
                    expect=3; why=SHIFT_TURN_DOWN; break;
                case 11: /* unwind, then reapply throttle */
                    s.v_fwd=7.15f;
                    if (t>0.4f) o.steer_rad=0;
                    s.throttle=t>0.6f ? 1 : 0;
                    expect=3; why=SHIFT_TURN_EXIT; break;
                case 12: /* brake still permits a skip */
                    s.v_fwd=3; s.brake=1; s.throttle=0;
                    expect=2; why=SHIFT_BRAKE; break;
                case 13: /* safe tire speed remains mandatory */
                    s.v_fwd=5; o.rim=20; why=SHIFT_OVERSPEED; break;
                case 14: /* timed out after exit */
                    s.v_fwd=7.15f; s.throttle=t>1.3f ? 1 : 0;
                    if (t>0.4f) o.steer_rad=0;
                    why=SHIFT_NORMAL; break;
                case 15: /* an ordinary bend can still take one lower gear */
                    s.v_fwd=8.1f-4.0f*ramp; expect=3; why=SHIFT_TURN_DOWN; break;
                }
                if (!o.rim) o.rim=s.v_fwd;
                shift_predict(&m,&s,b,&o);
                reason=o.reason;
                if (o.suggested != s.gear && !o.remaining) {
                    picked=o.suggested;
                    break;
                }
            }
            if (picked!=expect || reason!=why) {
                printf("[shift] turn hz=%d case=%d got %d/%d expected %d/%d\n",hz,k,picked,reason,expect,why);
                return 1;
            }
        }
    }
    return 0;
}
