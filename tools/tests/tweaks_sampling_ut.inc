static int seen_bad_dt, seen_bad_body;
static void record_rejected_frame(const TruckFrameSnapshot *sn, const SuspTraceInfo *tr, uint32_t hits, int high)
{
    (void)tr;
    (void)hits;
    (void)high;
    if (!isfinite(sn->dt) || sn->dt == 0.f || sn->dt > .1f) ++seen_bad_dt;
    if (sn->main_body && !sn->has_body) ++seen_bad_body;
}

static int test_rejected_frames(void)
{
    static _Alignas(16) unsigned char action[8192], truck[16384], ch[4096], body[4096];
    TwkBlackboxFn saved = g_twk_bb_hook;
    twk_reset_runtime_state();
    twk_cfg_reset_defaults();
    memset(g_on, 0, sizeof(g_on));
    g_trace_log = g_event_log = g_tflow_on = g_chassis_skid_on = 0;
    *(void **)(action + OFF_ACT_TRUCK) = truck;
    *(void **)(truck + OFF_TRUCK_CHASSIS) = ch;
    *(void **)(ch + OFF_CHASSIS_MAIN_BODY) = body;
    *(uint32_t *)(truck + OFF_TRUCK_FLAGS) = 0x200;
    twk_set_blackbox_hook(record_rejected_frame);
    seen_bad_dt = seen_bad_body = 0;
    difflock_step_hook(action, 0, 0, 0.f);
    difflock_step_hook(action, 0, 0, .101f);
    difflock_step_hook(action, 0, 0, NAN);
    *(float *)(body + OFF_BODY_LINVEL) = NAN;
    difflock_step_hook(action, 0, 0, 1.f / 240);
    truck[OFF_TRUCK_IS_REMOTE] = 1;
    difflock_step_hook(action, 0, 0, 0.f);
    truck[OFF_TRUCK_IS_REMOTE] = 0;
    twk_set_blackbox_hook(saved);
    twk_cfg_reset_defaults();
    printf("[unit] rejected frame observations: dt=%d body=%d\n", seen_bad_dt,seen_bad_body);
    return seen_bad_dt != 3 || seen_bad_body != 1;
}

static int test_awd_resume(void)
{
    static _Alignas(16) unsigned char action[8192], truck[16384], ch[4096], body[4096];
    int bad = 0;
    static _Alignas(16) unsigned char ent[2][1024], w[2][2048], flag;
    uintptr_t entries[2] = { (uintptr_t)ent[0], (uintptr_t)ent[1] };
    twk_reset_runtime_state();
    twk_cfg_reset_defaults();
    g_enabled = 1;
    g_on[G_AUTO_AWD] = 1;
    g_event_log = 0;
    for (int i = 0; i < 2; i++) {
        *(void **)(ent[i] + OFF_WMODEL_WHEEL) = w[i];
        *(int32_t *)(w[i] + OFF_WHEEL_TQ_TYPE) = i + 1;
        *(float *)(w[i] + OFF_WHEEL_MUD_DEPTH) = .2f;
        w[i][OFF_WHEEL_GROUNDED] = 1;
    }
    TruckFrameSnapshot snap = { 0 };
    snap.action = (uintptr_t)action;
    snap.truck = (uintptr_t)truck;
    snap.is_player = 1;
    snap.n_wheels = 2;
    snap.wheels_beg = (uintptr_t)entries;
    snap.gear = 2;
    snap.is_auto = 1;
    snap.flags = 0x201;
    snap.throttle = .8f;
    snap.dt = 1.f / 240;
    TruckContext *ctx = twk_truck_ctx_acquire(snap.truck, (uintptr_t)ch, (uintptr_t)body, GetTickCount64(), 1);
    if (!ctx) return 2;
    for (int gap = 4900; gap <= 5100; gap += 200) {
        memset(&ctx->auto_awd, 0, sizeof(ctx->auto_awd));
        action[OFF_ACT_AWD] = 1;
        auto_awd_step(ctx, &snap);
        action[OFF_ACT_AWD] = 0;
        auto_awd_step(ctx, &snap);
        float cd = ctx->auto_awd.manual_cd;
        ctx->auto_awd.last_ms = GetTickCount64() - gap;
        auto_awd_step(ctx, &snap);
        if (cd < 11.f || ctx->auto_awd.manual_cd < 11.f) bad = 1;
        for (int i = 0; i < 760; i++)
            auto_awd_step(ctx, &snap);
        if (action[OFF_ACT_AWD]) bad = 1;
    }
    for (int warm = 0; warm <= 1; warm++) {
        memset(&ctx->auto_awd, 0, sizeof(ctx->auto_awd));
        action[OFF_ACT_AWD] = 0;
        if (warm) {
            for (int i = 0; i < 696; i++)
                auto_awd_step(ctx, &snap);
            SrPatchTxn tx = { 0 };
            SrPatchRecord rec;
            TweaksTopology top;
            int ab = 0, dirty = 0;
            twk_capture_topology(&top);
            sr_txn_init(&tx, &rec, 1);
            tx.count = 1;
            rec.addr = &flag;
            rec.len = 1;
            rec.patched[0] = 1;
            if (!twk_txn_commit(&tx, 0)) return 3;
            twk_truck_ctx_release(ctx);
            for (int i = 0; i < 2; i++)
                if (!twk_hot_toggle_ab(NULL, NULL, &tx, &rec, 1, &top, &ab, &dirty, 0)) return 4;
            ctx = twk_truck_ctx_acquire(snap.truck, (uintptr_t)ch, (uintptr_t)body, GetTickCount64(), 1);
            if (!ctx) return 5;
        }
        int n = 0;
        while (!action[OFF_ACT_AWD] && n < 1000) {
            auto_awd_step(ctx, &snap);
            n++;
        }
        if (n < 719 || n > 722) bad = 1;
    }
    /* All six causes overlap. Every non-empty subset must engage; none must leave manual AWD alone. */
    *(uintptr_t *)(w[0] + OFF_WHEEL_CHASSIS_BODY) = (uintptr_t)body;
    *(float *)(body + 0x174u) = .4f;
    *(float *)(w[0] + OFF_WHEEL_ANGVEL) = 4;
    *(float *)(w[0] + OFF_WHEEL_WATER_DEPTH) = .3f;
    w[0][OFF_WHEEL_ON_ICE] = 1;
    g_auto_awd_engage_delay = 0;
    g_auto_awd_disengage_delay = .3f;
    for (unsigned mask = 0; mask < 64; mask++) {
        g_auto_awd_dirt_road = mask & 1;
        g_auto_awd_slope = (mask >> 1) & 1;
        g_auto_awd_mud = (mask >> 2) & 1;
        g_auto_awd_water = (mask >> 3) & 1;
        g_auto_awd_ice = (mask >> 4) & 1;
        g_auto_awd_slip = (mask >> 5) & 1;
        memset(&ctx->auto_awd, 0, sizeof(ctx->auto_awd));
        action[OFF_ACT_AWD] = 0;
        auto_awd_step(ctx, &snap);
        bad |= action[OFF_ACT_AWD] != (mask != 0);
    }
    g_auto_awd_dirt_road = g_auto_awd_mud = g_auto_awd_water = g_auto_awd_ice = g_auto_awd_slip = 0;
    g_auto_awd_slope_y = .5f;
    for (int i = 0; i < 80; ++i) auto_awd_step(ctx, &snap);
    bad |= action[OFF_ACT_AWD] != 0;
    g_auto_awd_slope = 0;
    memset(&ctx->auto_awd, 0, sizeof(ctx->auto_awd));
    action[OFF_ACT_AWD] = 1;
    for (int i = 0; i < 80; ++i) auto_awd_step(ctx, &snap);
    bad |= !action[OFF_ACT_AWD] || ctx->auto_awd.engage_t || ctx->auto_awd.disengage_t;
    twk_truck_ctx_release(ctx);
    twk_cfg_reset_defaults();
    printf("[unit] AWD resume and manual cooldown: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
