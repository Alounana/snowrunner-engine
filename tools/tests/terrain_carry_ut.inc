/* Exercise the same speed and direction functions used in the player step. */
static int test_carry_pulse(float dt)
{
    TwkCarryState c = { 0 };
    float sum = 0, peak = 0;
    for (float t = 0; t < 0.38f; t += dt) {
        float dv = terrain_carry_release(&c, t == 0 ? 2.5f : 0, 0, 2.5f - sum, 0.78f, dt);
        if (dv < 0 || dv > 14.001f * dt) return 1;
        if (!t && (dv <= 0 || dv > 90.01f * dt * dt)) return 1;
        if (dv > peak) peak = dv;
        sum += dv;
    }
    if (sum < 1.93f || sum > 1.951f || peak <= 0) return 1;
    terrain_carry_release(&c, 5, 0, 2, 0.8f, dt);
    if (terrain_carry_release(&c, 1, 0, 0, 1, dt) || c.remaining || c.rate) return 1;
    float dv = terrain_carry_release(&c, 5, 1, 0.0001f, 0.8f, dt);
    if (!(dv > 0 && dv <= 0.0001f && c.remaining >= 0) || fabsf(dv + c.remaining - 0.0001f) > 1e-8f) return 1;
    if (terrain_carry_release(&c, 0, 0, 0, 0.8f, dt) || c.remaining || c.rate) return 1;
    return 0;
}

static int test_carry_direction(float dt, float sign)
{
    float action[128] = { 0 };
    TruckFrameSnapshot snap = { 0 };
    snap.action = (uintptr_t)action;
    snap.dt = dt;
    SuspTraceInfo tr = { 0 };
    tr.grounded_wheels = 2;
    TwkCarryState c = { 0 };
    float lv[3] = { 10, 0, 0 }, av[3] = { 0 }, up[3] = { 0, 1, 0 }, f[3] = { 1, 0, 0 };
    terrain_carry_direction(&c, &snap, &tr, 0, 1, lv, av, f, up);
    f[0] = 0.995f;
    f[2] = 0.1f * sign;
    lv[0] = 8;
    lv[2] = 0.8f * sign;
    av[1] = -0.4f * sign;
    float first = lv[2];
    for (float t = 0; t < 0.10f; t += dt) {
        CarryDirection cmd = terrain_carry_direction(&c, &snap, &tr, 1, 1, lv, av, f, up);
        if (fabsf(cmd.z) > 0.001f || fabsf(cmd.x - 1) > 0.001f || cmd.side * lv[2] > 0 || cmd.yaw * av[1] > 0 ||
            fabsf(cmd.side) > 4.501f * dt || fabsf(cmd.yaw) > 3.501f * dt) return 1;
        lv[2] += cmd.side;
        av[1] += cmd.yaw;
    }
    if (lv[2] * first < 0 || fabsf(lv[2]) >= 0.5f || fabsf(av[1]) >= 0.18f) return 1;
    action[OFF_ACT_STEER_IN / 4] = sign * .20f;
    action[OFF_ACT_STEER_RAD / 4] = sign * .105f;
    CarryDirection light = terrain_carry_direction(&c, &snap, &tr, 1, 1, lv, av, f, up);
    if (!c.active || light.yaw * av[1] >= 0) return 1;
    for (int test = 0; test < 6; test++) {
        action[OFF_ACT_STEER_IN / 4] = test == 0 ? sign * 0.4f : 0;
        action[OFF_ACT_STEER_RAD / 4] = test == 1 ? sign * 0.22f : 0;
        tr.grounded_wheels = test == 2 ? 0 : 2;
        tr.avg_mud = test == 3 ? 0.4f : 0;
        tr.grip.drift = test == 5 ? 1.f : 0;
        c.ready = c.active = 1;
        CarryDirection cmd = terrain_carry_direction(&c, &snap, &tr, 1, test != 4, lv, av, f, up);
        if (cmd.side || cmd.yaw || c.active || c.ready) return 1;
    }
    return 0;
}

static float carry_ut_dv[3];

static void carry_ut_impulse(void *motion, const float *v)
{
    uintptr_t body = (uintptr_t)motion - OFF_BODY_MOTION;
    for (int k = 0; k < 3; k++) carry_ut_dv[k] += v[k] * sr_rd_f32(body, OFF_BODY_INV_MASS);
}

static void carry_ut_angular(void *motion, const float *v)
{
    uintptr_t body = (uintptr_t)motion - OFF_BODY_MOTION;
    memcpy((void *)(body + OFF_BODY_ANGVEL), v, 3 * sizeof(float));
}

static int test_carry_dispatch(float mass, int lift_mode)
{
    uintptr_t truck[128] = { 0 }, body[128] = { 0 }, chassis[128] = { 0 }, vt[32] = { 0 };
    TruckFrameSnapshot s = { 0 };
    TruckContext ctx = { 0 };
    SuspTraceInfo tr = { 0 };
    s.truck = s.action = (uintptr_t)truck;
    s.chassis = (uintptr_t)chassis;
    s.main_body = (uintptr_t)body;
    s.flags = 0x201;
    s.gear = s.is_player = s.has_body = 1;
    s.dt = 1.0f / 240;
    s.throttle = 1;
    vt[OFF_MOTION_VT_APPLY_LIN / 8] = (uintptr_t)carry_ut_impulse;
    vt[OFF_MOTION_VT_SET_AV / 8] = (uintptr_t)carry_ut_angular;
    body[OFF_BODY_MOTION / 8] = (uintptr_t)vt;
    *(float *)(s.main_body + OFF_BODY_INV_MASS) = 1 / mass;
    *(float *)(s.main_body + OFF_BODY_XFORM_C0) = 1;
    *(float *)(s.main_body + OFF_BODY_XFORM_C1 + 4) = 1;
    *(float *)(s.main_body + OFF_BODY_XFORM_C2 + 8) = 1;
    float *lv = (float *)(s.main_body + OFF_BODY_LINVEL);
    float *av = (float *)(s.main_body + OFF_BODY_ANGVEL);
    lv[0] = 12;
    tr.grounded_wheels = 2;
    tr.forces.forward = tr.veh_grounded = 1;
    terrain_flow_step(&ctx, &s, &tr);
    if (mass == 800 && !lift_mode) {
        int recovery = g_tflow_recovery, fast = g_tflow_fast_carry, loss = g_tflow_loss_only;
        g_tflow_recovery = g_tflow_fast_carry = g_tflow_loss_only = 1;
        for (int air = 0; air <= 1; ++air) {
            TruckContext x = { 0 };
            lv[0] = 12;
            for (int i = 0; i < 90; ++i) terrain_flow_step(&x, &s, &tr);
            x.tflow.carry_budget = .22f;
            float trimmed = 0, second = 0;
            for (int i = 0; i < 40; ++i) {
                SuspTraceInfo y = { 0 };
                y.forces.forward = y.veh_grounded = 1;
                y.grounded_wheels = air && i == 11 ? 0 : 2;
                y.u_max = y.u_front_max = .584f;
                if (i == 0 || i == 12) lv[0] -= 1;
                else if (i < 11) lv[0] += .06f;
                terrain_flow_step(&x, &s, &y);
                if (y.forces.flow_up_j != 0) return 1;
                if (i < 12) trimmed += y.flow_trim;
                else second += y.forces.flow_j / mass;
                lv[0] += y.forces.flow_j / mass;
            }
            printf("[unit] carry air=%d trimmed=%.5f second=%.5f\n", air, trimmed, second);
            if (trimmed < .04f || fabsf(second - (air ? .43000f : .46765f)) > .001f) return 1;
        }
        g_tflow_recovery = recovery;
        g_tflow_fast_carry = fast;
        g_tflow_loss_only = loss;
        lv[0] = 12;
    }
    /* Isolate the 8.40 -> 8.37 landing from ordinary traction. Feed only
     * the issued horizontal impulse back into the next speed sample. */
    if (!lift_mode) {
        enum { LAND, EMPTY, DOUBLE_HIT, PINNED, WALL, COAST, AIR, BRAKE, MUD, CHANGE, ORIGINAL };
        for (int mode = LAND; mode <= ORIGINAL; ++mode) {
            g_tflow_loss_only = mode != ORIGINAL && mode != CHANGE;
            TruckContext trial = { 0 };
            TruckFrameSnapshot snap = s;
            SuspTraceInfo hit = tr;
            lv[0] = 8.4f;
            terrain_flow_step(&trial, &snap, &hit);
            trial.tflow.ema_vfwd = 13.11f;
            trial.tflow.carry_budget = mode == EMPTY ? 0 : 2.183f;
            float sum = 0;
            for (int k = 0; k < 56; ++k) {
                hit = tr;
                hit.u_max = hit.u_front_max = .584f;
                if (k == 0 || (mode == DOUBLE_HIT && k == 20)) lv[0] -= .03f;
                if (mode == PINNED && !k) lv[0] = 7.9f;
                if (mode == CHANGE && k == 2) g_tflow_loss_only = 1;
                if (mode == WALL && k == 2) trial.tflow.wall_blocked = 1;
                if (mode == WALL && k == 3) trial.tflow.wall_blocked = 0;
                if (mode == COAST) snap.throttle = k >= 2 ? 0 : 1;
                if (mode == AIR && k == 2) hit.grounded_wheels = 0;
                if (mode == BRAKE) snap.brake = k == 2 ? .1f : 0;
                if (mode == MUD && k == 2) hit.forces.mud.blocked = 1;
                terrain_flow_step(&trial, &snap, &hit);
                float issued = hit.forces.flow_j / mass;
                if (k >= 2 && mode >= WALL && mode <= CHANGE && issued != 0) return 1;
                if (mode != PINNED) lv[0] += issued;
                sum += issued;
            }
            if (mass == 800 && (mode == LAND || mode == DOUBLE_HIT || mode == ORIGINAL || mode == EMPTY))
                printf("[unit] carry landing mode %d total=%.6f m/s\n", mode, sum);
            float limit = mode == DOUBLE_HIT ? .0468f : mode == PINNED ? .39f : .0234f;
            if ((mode == ORIGINAL && sum < 1) || (mode == EMPTY && sum != 0) ||
                (mode < ORIGINAL && sum > limit + .00001f) ||
                ((mode == LAND || mode == DOUBLE_HIT || mode == PINNED) && sum < .90f * limit)) {
                printf("[unit] landing mode %d: dv=%.6f limit=%.6f\n", mode, sum, limit);
                return 1;
            }
        }
        lv[0] = 12;
    }
    if (!lift_mode) {
        for (int hz = 60; hz <= 360; hz += 60) {
            for (int mode = 0; mode < 5; mode++) {
                TruckContext trial = { 0 };
                TruckFrameSnapshot snap = s;
                snap.dt = 1.f / hz;
                snap.throttle = .05f;
                SuspTraceInfo hit = tr;
                lv[0] = mode == 0 ? .65f : 1.5f;
                for (int k = 0; k < hz / 4; k++) terrain_flow_step(&trial, &snap, &hit);
                if (trial.tflow.carry_budget <= 0) return 1;
                hit.u_max = hit.u_front_max = .9f;
                hit.forces.mud = (MudStep){ .blocked=1, .points=mode == 1 ? 17 : 1,
                    .area=mode == 2 ? 1.5f : mode == 3 ? 5.5f : .03f,
                    .depth=mode == 1 || mode == 3 ? .04f : .26f, .coverage=mode == 4 ? .65f : .01f };
                lv[0] -= .1f;
                terrain_flow_step(&trial, &snap, &hit);
                if ((hit.forces.flow_j > 0) != (mode < 2) || !!trial.tflow.carry.active != (mode < 2)) {
                    printf("[carry] low speed hz=%d mode=%d j=%f\n", hz, mode, hit.forces.flow_j);
                    return 1;
                }
            }
        }
        lv[0] = 12;
    }
    if (!lift_mode) {
        for (int jump = 0; jump < 3; ++jump) {
            TruckContext test = {0};
            SuspTraceInfo hit = tr;
            lv[0] = 6;
            terrain_flow_step(&test, &s, &hit);
            test.tflow.carry_budget = test.tflow.carry.remaining = 1;
            hit.grounded_wheels = 0;
            for (int j = 0; j < (jump == 2 ? 100 : 1); ++j) terrain_flow_step(&test, &s, &hit);
            if (hit.forces.flow_j || test.tflow.carry.remaining || (test.tflow.carry_budget > 0) != (jump != 2)) return 1;
            hit.grounded_wheels = 2;
            hit.u_front_max = .9f;
            if (jump) lv[0] -= .5f;
            terrain_flow_step(&test, &s, &hit);
            if ((hit.forces.flow_j > 0) != (jump == 1)) return 1;
        }
        /* Brief non-braking throttle lift (<= 350 ms) pauses assist without wiping
         * queued recovery or budget; sustained lift (> 350 ms) clears both. */
        for (int hz = 60; hz <= 360; hz += 60) {
            for (int mode = 0; mode < 2; ++mode) {
                TruckContext test = { 0 };
                TruckFrameSnapshot snap = s;
                snap.dt = 1.f / (float)hz;
                SuspTraceInfo hit = tr;
                lv[0] = 10;
                for (int j = 0; j < hz / 4; ++j) terrain_flow_step(&test, &snap, &hit);
                hit.u_max = hit.u_front_max = .9f;
                lv[0] -= 2.f;
                terrain_flow_step(&test, &snap, &hit);
                lv[0] += hit.forces.flow_j / mass;
                if (!(hit.forces.flow_j > 0 && test.tflow.carry.remaining > .5f && test.tflow.carry_budget > 1))
                    return 1;
                snap.throttle = 0;
                int off_steps = mode == 0 ? (hz / 100 + 1) : (hz / 2);
                for (int j = 0; j < off_steps; ++j) {
                    SuspTraceInfo coast = tr;
                    terrain_flow_step(&test, &snap, &coast);
                    if (coast.forces.flow_j != 0) return 1;
                }
                if (mode == 0 && !(test.tflow.carry.remaining > .5f && test.tflow.carry_budget > 1)) return 1;
                if (mode == 1 && (test.tflow.carry.remaining != 0 || test.tflow.carry_budget != 0)) return 1;
                snap.throttle = 1;
                SuspTraceInfo resume = tr;
                terrain_flow_step(&test, &snap, &resume);
                if ((resume.forces.flow_j > 0) != (mode == 0)) return 1;
            }
        }
        lv[0] = 12;
    }
    /* Rear-only compression may trigger ordinary carry, never the front branch.
     * A real front hit persists briefly, then decays in simulation time. */
    if (!lift_mode) {
        for (int mode = 0; mode < 5; ++mode) {
            g_tflow_front_only = mode != 4;
            TruckContext trial = ctx;
            SuspTraceInfo hit = tr;
            hit.u_max = .848f;
            hit.u_front_max = mode && mode != 4 ? .848f : .05f;
            terrain_flow_step(&trial, &s, &hit);
            hit.u_front_max = .05f;
            if (mode == 2)
                for (int k = 0; k < 8; ++k) terrain_flow_step(&trial, &s, &hit);
            if (mode == 3) {
                trial.tflow.valid = 0;
                terrain_flow_step(&trial, &s, &hit);
            }
            trial.tflow.carry_budget = 3;
            lv[0] = 6;
            terrain_flow_step(&trial, &s, &hit);
            lv[0] = 12;
            if (!hit.carry_active || hit.flow_bot_hit != (mode == 1 || mode == 4)) {
                printf("[unit] rear/front carry mode %d: active=%d bottom=%d\n", mode, hit.carry_active, hit.flow_bot_hit);
                return 1;
            }
        }
    }
    if (!lift_mode && mass == 800) {
        const float slip[] = { 0, .0999f, .1f, .163084f, .2f, .6f, 1 };
        float base = 0, boost = 0;
        int fast = g_tflow_fast_carry;
        g_tflow_fast_carry = 1;
        *(float *)(s.action + OFF_ACT_STEER_IN) = .30f;
        for (int i = 0; i < 7; i++) {
            TruckContext trial = { 0 };
            SuspTraceInfo hit = tr;
            lv[0] = 13;
            lv[2] = 3;
            for (int j = 0; j < 50; j++) terrain_flow_step(&trial, &s, &hit);
            hit.grip.drift = slip[i];
            hit.u_front_max = .9f;
            lv[0] = 12;
            terrain_flow_step(&trial, &s, &hit);
            if (!i) {
                base = hit.forces.flow_candidate;
                boost = hit.flow_boost;
            }
            float weight = i == 6 ? 0 : i == 5 ? .5f : 1;
            if (!(base > 0 && boost > 0) || fabsf(hit.forces.flow_candidate - weight * base) > 1e-7f ||
                fabsf(hit.flow_boost - weight * boost) > 1e-7f) return 1;
        }
        *(float *)(s.action + OFF_ACT_STEER_IN) = 0;
        g_tflow_fast_carry = fast;
        lv[2] = 0;
    }
    ctx.tflow.carry_budget = 3;
    lv[0] = 6;
    lv[2] = 0.7f;
    av[1] = -0.3f;
    tr.u_front_max = 0.95f;
    tr.rally_main = lift_mode != 0;
    tr.rally_nose_dw = lift_mode == 2 ? .1f : 0;
    s.float_righting = lift_mode == 3 ? 1.f : 0;
    memset(carry_ut_dv, 0, sizeof(carry_ut_dv));
    terrain_flow_step(&ctx, &s, &tr);
    if (tr.nose_lift_applied != (lift_mode == 1) || (av[2] > 0) != (lift_mode == 1)) return 1;
    if (!(tr.carry_active && carry_ut_dv[0] > 0 && tr.flow_boost <= .25f * tr.forces.flow_candidate &&
          carry_ut_dv[0] <= 90.01f * s.dt * s.dt + tr.flow_boost &&
          carry_ut_dv[2] < 0 && av[1] > -.3f && av[1] < 0)) return 1;

    /* The skid path would request 8.64 m/s here. The wheel owns this step. */
    ctx.dirt_slope.valid = 1;
    ctx.dirt_slope.last_ms = GetTickCount64();
    ctx.dirt_slope.hold_s = 0.30f;
    ctx.dirt_slope.lock_vfwd = 12;
    ctx.dirt_slope.lock_hx = 1;
    ctx.dirt_slope.carry_budget = 2;
    memset(carry_ut_dv, 0, sizeof(carry_ut_dv));
    dirt_slope_heading_step(&ctx, &s, &tr);
    if (tr.forces.slope_dv || carry_ut_dv[0] || carry_ut_dv[2]) return 1;
    tr.carry_active = 0;
    tr.forces.forward = 0;
    dirt_slope_heading_step(&ctx, &s, &tr);
    if (tr.forces.slope_dv || carry_ut_dv[0]) return 1;
    tr.forces.forward = 1;
    dirt_slope_heading_step(&ctx, &s, &tr);
    if (!(tr.forces.slope_dv > 0 && carry_ut_dv[0] > 0)) return 1;
    if (!lift_mode && mass == 800) {
        TwkCfg saved = g_twk_cfg;
        TwkDirtSlopeState base = ctx.dirt_slope;
        base.slope_rate = 0;
        tr.nose_lift_applied = 0;
        for (unsigned mask = 0; mask < 32; ++mask) {
            g_dirt_slope_yaw = mask & 1;
            g_dirt_slope_side = (mask >> 1) & 1;
            g_dirt_slope_rollback = (mask >> 2) & 1;
            g_dirt_slope_lift = (mask >> 3) & 1;
            g_dirt_slope_carry = (mask >> 4) & 1;
            for (int reverse = 0; reverse < 2; ++reverse) {
                ctx.dirt_slope = base;
                ctx.dirt_slope.last_ms = GetTickCount64();
                lv[0] = reverse ? -1 : 6;
                av[1] = -.3f;
                av[2] = 0;
                memset(carry_ut_dv, 0, sizeof(carry_ut_dv));
                tr.nose_lift_applied = 0;
                dirt_slope_record_hint(s.main_body, .6f);
                dirt_slope_heading_step(&ctx, &s, &tr);
                if ((av[1] > -.3f) != g_dirt_slope_yaw || (carry_ut_dv[2] < 0) != g_dirt_slope_side ||
                    (carry_ut_dv[0] > 0) != (reverse ? g_dirt_slope_rollback : g_dirt_slope_carry) ||
                    (av[2] > 0) != g_dirt_slope_lift || (!g_dirt_slope_lift && carry_ut_dv[1]) ||
                    (!g_dirt_slope_carry && (ctx.dirt_slope.slope_rate || ctx.dirt_slope.carry_budget))) {
                    printf("[unit] slope mask=%u reverse=%d av=%g,%g dv=%g,%g,%g\n", mask, reverse,
                           av[1], av[2], carry_ut_dv[0], carry_ut_dv[1], carry_ut_dv[2]);
                    g_twk_cfg = saved;
                    return 1;
                }
            }
        }
        /* Same synthetic chassis, identical angular shock. Preserve yaw at every setting. */
        float roll[4];
        for (int j = 0; j < 4; ++j) {
            TruckContext hit = { 0 };
            SuspTraceInfo shock = { 0 };
            hit.impact_damp.valid = 1;
            hit.impact_damp.last_ms = GetTickCount64();
            av[0] = 2;
            av[1] = .3f;
            av[2] = 0;
            g_impact_rotation = j != 0;
            g_impact_rotation_scale = j == 1 ? 0 : j == 3 ? 5 : 1;
            g_impact_launch_damp = .75f;
            g_impact_launch_ang_thresh = .55f;
            impact_launch_damp_step(&hit, &s, 0, &shock);
            roll[j] = av[1] == .3f ? av[0] : -1;
        }
        g_twk_cfg = saved;
        if (roll[0] != 2 || roll[1] != 2 || !(roll[2] < 2 && roll[3] < roll[2] && roll[3] > 0)) return 1;
        av[0] = av[1] = 0;
        lv[0] = 6;
        /* Dirt slope dt-scaled yaw/side/pit-lift deadzone fix (240..360 Hz) & 15% brake hold. */
        {
            TwkCfg saved2 = g_twk_cfg;
            g_dirt_slope_yaw = g_dirt_slope_side = g_dirt_slope_lift = 1;
            g_dirt_slope_yaw_scale = g_dirt_slope_side_scale = 1;
            g_dirt_slope_lift_scale = .15f;
            g_dirt_slope_carry = 0;
            for (int hz = 240; hz <= 360; hz += 60) {
                TruckFrameSnapshot ds = s;
                ds.dt = 1.f / (float)hz;
                SuspTraceInfo dtr = tr;
                dtr.carry_active = 0;
                dtr.flow_pit_applied = 0;
                ctx.dirt_slope = base;
                ctx.dirt_slope.last_ms = GetTickCount64();
                ctx.dirt_slope.hold_s = .30f;
                lv[0] = 6;
                lv[1] = 0;
                lv[2] = .09f;
                av[1] = -.05f;
                *(float *)(ds.action + OFF_ACT_STEER_IN) = .18f;
                *(float *)(ds.action + OFF_ACT_STEER_RAD) = .02f;
                memset(carry_ut_dv, 0, sizeof(carry_ut_dv));
                wheel_pit_record_hint(ds.main_body, .30f, .70f);
                dirt_slope_heading_step(&ctx, &ds, &dtr);
                if (!(av[1] > -.05f && carry_ut_dv[2] < 0 && carry_ut_dv[1] > 0)) {
                    printf("[unit] slope dt-deadzone hz=%d av1=%g side=%g up=%g\n", hz, av[1], carry_ut_dv[2],
                           carry_ut_dv[1]);
                    *(float *)(ds.action + OFF_ACT_STEER_IN) = 0;
                    *(float *)(ds.action + OFF_ACT_STEER_RAD) = 0;
                    g_twk_cfg = saved2;
                    return 1;
                }
            }
            *(float *)(s.action + OFF_ACT_STEER_IN) = 0;
            *(float *)(s.action + OFF_ACT_STEER_RAD) = 0;
            TruckFrameSnapshot brk = s;
            brk.brake = .10f;
            ctx.dirt_slope = base;
            ctx.dirt_slope.last_ms = GetTickCount64();
            ctx.dirt_slope.hold_s = .30f;
            dirt_slope_heading_step(&ctx, &brk, &tr);
            if (!(ctx.dirt_slope.hold_s > .20f)) {
                g_twk_cfg = saved2;
                return 1;
            }
            brk.brake = .20f;
            dirt_slope_heading_step(&ctx, &brk, &tr);
            if (ctx.dirt_slope.hold_s != 0) {
                g_twk_cfg = saved2;
                return 1;
            }
            g_twk_cfg = saved2;
            lv[0] = 6;
            lv[2] = 0;
            av[1] = 0;
        }
        dirt_slope_reset();
        terrain_flow_reset();
    }
    ctx.tflow.wall_blocked = 1;
    ctx.tflow.last_ray_ms = GetTickCount64();
    tr.forces = (OffroadForces){ .forward = 1 };
    terrain_flow_step(&ctx, &s, &tr);
    return !tr.flow_wall || tr.forces.flow_j || tr.forces.flow_side_j || tr.forces.flow_yaw ||
           ctx.tflow.carry.remaining || ctx.tflow.carry.rate;
}

static int test_terrain_carry(void)
{
    int bad = 0;
    for (int hz = 60; hz <= 360; hz += 60) {
        float dt = 1.0f / hz;
        int pulse = test_carry_pulse(dt);
        int steer = test_carry_direction(dt, 1) | test_carry_direction(dt, -1);
        if (pulse || steer) {
            printf("[unit] terrain carry %d Hz pulse=%d steer=%d FAILED\n", hz, pulse, steer);
            bad = 1;
        }
    }
    int loss_only = g_tflow_loss_only;
    int front_only = g_tflow_front_only;
    int on = g_tflow_on, skid = g_chassis_skid_on;
    float carry = g_tflow_carry, lift = g_tflow_nose_lift;
    g_tflow_on = g_chassis_skid_on = 1;
    g_tflow_carry = 0.78f;
    g_tflow_nose_lift = 0;
    terrain_flow_reset();
    dirt_slope_reset();
    bad |= test_carry_dispatch(800, 0);
    bad |= test_carry_dispatch(55000, 0);
    g_tflow_nose_lift = 1.5f;
    for (int mode = 1; mode <= 3; ++mode) bad |= test_carry_dispatch(4000, mode);
    g_tflow_loss_only = loss_only;
    g_tflow_front_only = front_only;
    g_tflow_on = on;
    g_chassis_skid_on = skid;
    g_tflow_carry = carry;
    g_tflow_nose_lift = lift;
    printf("[unit] terrain carry ramp, direction and dispatch: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
