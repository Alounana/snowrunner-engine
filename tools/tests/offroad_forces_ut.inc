/* Exercise the same dispatch and history paths as the player step. */
static float force_ut_x, force_ut_y;

static void force_ut_apply(void *motion, const float *imp)
{
    (void)motion;
    force_ut_x += imp[0];
    force_ut_y += imp[1];
}

static int test_offroad_forces(void)
{
    uintptr_t truck[128] = { 0 }, body[128] = { 0 }, chassis[128] = { 0 }, vt[32] = { 0 };
    TruckFrameSnapshot s = { 0 };
    int bad = 0, on = g_tflow_on;
    float carry = g_tflow_carry, lift = g_tflow_nose_lift;
    int recovery = g_tflow_recovery;
    /* Reference trajectory predates the optional front/loss filters. */
    int front = g_tflow_front_only, loss = g_tflow_loss_only;
    g_tflow_front_only = g_tflow_loss_only = 0;
    float launch = g_impact_launch_damp, rebound = g_impact_rebound_damp;
    ULONGLONG tick = g_phys_tick_ms;
    g_tflow_on = 1;
    g_tflow_carry = 0.78f;
    g_tflow_nose_lift = 0;
    g_impact_launch_damp = 0;
    g_impact_rebound_damp = 0.5f;
    vt[OFF_MOTION_VT_APPLY_LIN / 8] = (uintptr_t)force_ut_apply;
    body[OFF_BODY_MOTION / 8] = (uintptr_t)vt;
    s.truck = s.action = (uintptr_t)truck;
    s.main_body = (uintptr_t)body;
    s.chassis = (uintptr_t)chassis;
    s.has_body = s.is_player = s.gear = 1;
    s.flags = 0x201;
    s.fwd[0] = s.up[1] = s.throttle = 1;
    *(float *)(s.main_body + OFF_BODY_XFORM_C0) = 1;
    *(float *)(s.main_body + OFF_BODY_XFORM_C1 + 4) = 1;
    *(float *)(s.main_body + OFF_BODY_XFORM_C2 + 8) = 1;
    *(float *)(s.main_body + OFF_BODY_INV_MASS) = 0.001f;
    float *lv = (float *)(s.main_body + OFF_BODY_LINVEL);
    for (int hz = 60; hz <= 360; hz += 60) {
        s.dt = 1.0f / (float)hz;
        float up = 0;
        for (int forward = 0; forward <= 1; ++forward) {
            terrain_flow_reset();
            TruckContext ctx = { 0 };
            SuspTraceInfo tr = { 0 };
            tr.forces.forward = forward;
            tr.grounded_wheels = 2;
            tr.u_front_max = 0.9f;
            lv[0] = 5;
            ctx.tflow.valid = 1;
            ctx.tflow.forward = forward;
            ctx.tflow.last_ms = GetTickCount64();
            ctx.tflow.prev_vfwd = ctx.tflow.ema_vfwd = 5.2f;
            ctx.tflow.carry_budget = 1;
            force_ut_x = force_ut_y = 0;
            terrain_flow_step(&ctx, &s, &tr);
            if (!(tr.forces.flow_candidate > 0 && force_ut_y > 0) || force_ut_y != tr.forces.flow_up_j ||
                force_ut_x != tr.forces.flow_j || (forward ? force_ut_x <= 0 : force_ut_x != 0) ||
                tr.flow_b_hit != forward || tr.flow_dv != (forward ? tr.forces.flow_candidate : 0) ||
                ctx.tflow.prev_vfwd != lv[0]+tr.flow_dv) bad = 1;
            if (!forward) up = force_ut_y;
            else if (up != force_ut_y) bad = 1;

            /* A mode change must discard the previous hold and speed target. */
            memset(&tr, 0, sizeof(tr));
            tr.forces.forward = !forward;
            tr.grounded_wheels = 2;
            lv[0] = 3;
            terrain_flow_step(&ctx, &s, &tr);
            if (tr.flow_dv || tr.forces.flow_candidate || ctx.tflow.carry_hold_s || ctx.tflow.ema_vfwd != 3) bad = 1;
            ctx.tflow.prev_vfwd = ctx.tflow.ema_vfwd = 4;
            ctx.tflow.carry_budget = 1;
            tr.u_front_max = 0.9f;
            g_phys_tick_ms = GetTickCount64();
            wheel_pit_record_hint(s.main_body, 0.3f, 0.1f);
            force_ut_x = force_ut_y = 0;
            terrain_flow_step(&ctx, &s, &tr);
            if (!tr.flow_pit_applied || !(force_ut_y > 0) || tr.forces.flow_up_j != force_ut_y ||
                force_ut_x || tr.forces.flow_j) bad = 1;

            for (int stop = 0; stop < 6; ++stop) {
                TruckFrameSnapshot stopped = s;
                SuspTraceInfo check = { 0 };
                check.forces.forward = ctx.tflow.forward;
                check.grounded_wheels = stop == 0 ? 0 : 2;
                check.forces.mud.blocked = stop == 1;
                check.u_front_max = 0.95f;
                if (stop == 2) stopped.brake = 0.5f;
                if (stop == 3) stopped.handbrake = 1;
                if (stop == 4) stopped.gear = -1;
                if (stop == 5) stopped.throttle = 0;
                ctx.tflow.carry.remaining = ctx.tflow.carry.rate = 1;
                ctx.tflow.carry_hold_s = 0.25f;
                ctx.tflow.carry_budget = 1;
                terrain_flow_step(&ctx, &stopped, &check);
                if (check.flow_dv || check.forces.flow_side_j || check.forces.flow_yaw ||
                    ctx.tflow.carry.remaining || ctx.tflow.carry.rate || ctx.tflow.carry_hold_s) bad = 1;
            }

            /* Rebound is signed along the recorded impact direction. */
            ctx.impact_damp.valid = 1;
            ctx.impact_damp.last_ms = GetTickCount64();
            ctx.impact_damp.rebound_guard_s = 0.2f;
            ctx.impact_damp.imp_dx = 1;
            lv[0] = -1;
            force_ut_x = force_ut_y = 0;
            impact_launch_damp_step(&ctx, &s, 0, &tr);
            if (!(force_ut_x > 0) || tr.forces.impact_x != force_ut_x || tr.forces.impact_y || force_ut_y) bad = 1;
        }
    }
    for (int hz=60; hz<=360; hz+=60) {
        float up = 0, base = 0;
        for (int mode=0; mode<4; mode++) {
            terrain_flow_reset();
            TruckContext ctx = {0};
            SuspTraceInfo tr = {0};
            g_tflow_recovery = mode!=0;
            s.dt = 1.f/hz;
            lv[0] = 5;
            tr.forces.forward = 1;
            tr.grounded_wheels = 2;
            tr.u_front_max = .9f;
            ctx.tflow.valid = ctx.tflow.forward = 1;
            ctx.tflow.last_ms = GetTickCount64();
            ctx.tflow.prev_vfwd = mode==3 ? 5.5f : mode==2 ? 5 : 5-30*s.dt;
            ctx.tflow.ema_vfwd = 7;
            ctx.tflow.carry_budget = ctx.tflow.carry.remaining = 1;
            ctx.tflow.carry_hold_s = .2f;
            ctx.tflow.carry.rate = 8;
            ctx.tflow.recovery_accel = mode==3 ? 12 : 0;
            force_ut_x=force_ut_y=0;
            terrain_flow_step(&ctx,&s,&tr);
            if (mode==0) {base=force_ut_x; up=force_ut_y;}
            if ((tr.flow_trim>0)!=(mode==1) || force_ut_y!=up || force_ut_x<=0 ||
                (mode==1 && force_ut_x>=base) || (mode!=1 && force_ut_x!=base) ||
                fabsf(tr.flow_dv+tr.flow_trim-tr.forces.flow_candidate)>1e-6f ||
                ctx.tflow.prev_vfwd!=5+tr.flow_dv || (mode==3 && ctx.tflow.recovery_accel!=0)) bad=1;
        }
    }
    int fast=g_tflow_fast_carry;
    for (int hz=60;hz<=360;hz+=60) {
        float old=0,remaining=0,budget=0;
        for (int mode=0;mode<13;mode++) {
            terrain_flow_reset();
            TruckContext ctx={0};
            SuspTraceInfo tr={0};
            TruckFrameSnapshot snap=s;
            snap.dt=1.f/hz;
            g_tflow_fast_carry=mode!=0;
            tr.forces.forward=mode!=2;
            tr.grounded_wheels=2;
            tr.u_front_max=.95f;
            tr.avg_mud=mode==3 ? .3f : 0;
            tr.avg_wat=mode==4 ? .4f : 0;
            snap.brake=mode==5 ? .7f : 0;
            snap.throttle=mode==6 ? 0 : 1;
            snap.float_righting=mode==7;
            tr.forces.mud.blocked=mode==8;
            tr.grip.drift=mode==9 ? .4f : 0;
            *(float *)(snap.action+OFF_ACT_STEER_IN)=mode==10 ? .5f : 0;
            lv[0]=mode==11 ? 5 : 12;
            ctx.tflow.valid=1;
            ctx.tflow.forward=tr.forces.forward;
            ctx.tflow.last_ms=GetTickCount64();
            ctx.tflow.prev_vfwd=lv[0]+(mode==12 ? -.1f : .5f);
            ctx.tflow.ema_vfwd=lv[0]+2;
            ctx.tflow.carry_budget=ctx.tflow.carry.remaining=1;
            ctx.tflow.carry.rate=8;
            ctx.tflow.carry_hold_s=.2f;
            force_ut_x=force_ut_y=0;
            terrain_flow_step(&ctx,&snap,&tr);
            if(mode==0) {
                old=tr.flow_dv;
                remaining=ctx.tflow.carry.remaining;
                budget=ctx.tflow.carry_budget;
            }
            if((tr.flow_boost>0)!=(mode==1 || mode==9)) bad=1;
            /* drift .4 is one quarter through the fade. Apply it exactly once. */
            if(mode==9 && (fabsf(tr.flow_boost-.25f*.84375f*old)>1e-6f ||
                            fabsf(tr.flow_dv-1.25f*.84375f*old)>1e-6f)) bad=1;
            if(mode==1 && (old<=0 || fabsf(tr.flow_dv-1.25f*old)>1e-6f || force_ut_y!=0 ||
                fabsf(tr.flow_boost+ctx.tflow.carry.remaining-remaining)>1e-6f ||
                fabsf(tr.flow_boost+ctx.tflow.carry_budget-budget)>1e-6f ||
                fabsf(tr.flow_dv*1000-force_ut_x)>.001f || ctx.tflow.prev_vfwd!=12+tr.flow_dv)) bad=1;
        }
    }
    g_tflow_fast_carry=fast;
    g_tflow_front_only = front;
    g_tflow_loss_only = loss;
    g_tflow_recovery = recovery;
    terrain_flow_reset();
    g_phys_tick_ms = tick;
    g_tflow_on = on;
    g_tflow_carry = carry;
    g_tflow_nose_lift = lift;
    g_impact_launch_damp = launch;
    g_impact_rebound_damp = rebound;
    return bad;
}

static void force_ut_sink(int channel, int timestamp, const char *s, unsigned n)
{
    if (channel == 3 && !timestamp) sr_log_push(SR_LOG_CH_STEPS, 1, s, n);
    if (channel == 4 && !timestamp) sr_log_push(SR_LOG_CH_RUTS, 1, s, n);
}

static void force_ut_emit(void)
{
    int log_on = g_log_on;
    g_log_on = 1;
    twk_set_log_sink(force_ut_sink);
    twk_rut_line("rut-test", 8);
    TruckFrameSnapshot s = { 0 };
    s.fwd[2] = 1;
    s.dt = 1.0f / 240;
    OffroadDragRow row = { .segment = 5, .sim_ms = 140 };
    OffroadForces a = { 0 };
    a.mud.points = 4;
    a.mud.blocked = 1;
    a.mud.body_z = -10;
    a.flow_candidate = 0.125f;
    a.impact_x = 6;
    a.impact_y = -4;
    a.impact_z = 2;
    SuspTraceInfo tr = { .forces = a };
    offroad_forces_log(&s, &tr, &row, 3, (RideLinks){ 0 });
    s.gear = 3;
    s.throttle = 1;
    a = (OffroadForces){ 0 };
    a.shift = (ShiftObservation){ .active = 1, .pending = 2, .base = 0.1f, .cut = 0.15f, .sampled = 6,
                                 .reason = SHIFT_CUT, .suggested = 3 };
    tr.forces = a;
    s.linvel[1] = -1.25f;
    tr.ride[2] = (RideSample){ .wheel_body = 1, .constraint = 2, .u = .90f, .grounded = 1, .measured = 1,
                               .comp = -2.5f, .transfer_j = 25, .extra_j = 4.25f };
    tr.ride[31] = (RideSample){ .wheel_body = 3, .constraint = 4, .u = .10f };
    offroad_forces_log(&s, &tr, &row, 3, (RideLinks){ 1u << 2, 0 });
    tr.forces = (OffroadForces){ 0 };
    s.v_fwd = 5;
    for (unsigned i = 0; i < 32; i++)
        tr.ride[i] = (RideSample){ .wheel_body = 1+i, .constraint = 32+i, .u = 1, .grounded = 1, .measured = 1,
                                   .comp = -100, .transfer_j = 3900, .extra_j = 1200 };
    offroad_forces_log(&s, &tr, &row, 3, (RideLinks){ ~0u, ~0u });
    twk_set_log_sink(NULL);
    g_log_on = log_on;
}
