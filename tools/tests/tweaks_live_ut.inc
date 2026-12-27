/* One live site, then a topology change with no writable cave region. */
static int fail_live_repatch(void)
{
    static unsigned char flag;
    if (!g_enabled) return 1;
    SrPatchTxn tx;
    SrPatchRecord rec;
    TweaksTopology top;
    TwkMem mem = { 0 };
    int ab = 0, dirty = 0;
    twk_capture_topology(&top);
    top.on[G_FUEL] = !top.on[G_FUEL];
    sr_txn_init(&tx, &rec, 1);
    tx.count = 1;
    rec.addr = &flag;
    rec.len = 1;
    rec.patched[0] = 1;
    if (!twk_txn_commit(&tx, 0)) return 1;
    return twk_hot_apply_config(NULL, &mem, &tx, &rec, 1, &top, &ab, &dirty, 0) != TWK_HR_FAIL ||
           flag || tx.applied || !dirty;
}

#define LIVE_FIELD(T, body_b, o) (*(T *)((body_b) + (o)))
static _Alignas(16) unsigned char body_a[1024], body_b[1024], joint_entry[128], hinge_atoms[256], hinge_motor[128];
static int run_hinge(int dyn, int now)
{
    TruckFrameSnapshot snap = { 0 };
    SuspTraceInfo tr = { 0 };
    uintptr_t bodies[] = { (uintptr_t)body_a, (uintptr_t)body_b };
    int flag = 0;
    float aa, eq, k, d;
    frame_hinge_step(&snap, bodies, 2, 0, 1, 0, 1, dyn, 1.f / 240, 4, .5f, 0, now, &tr, &flag, &aa, &eq, &k, &d);
    return flag;
}

static int test_frame_transition(void)
{
    int bad = 0;
    twk_cfg_reset_defaults();
    g_enabled = 1;
    LIVE_FIELD(float, hinge_atoms, 176) = .012f;
    LIVE_FIELD(void *, body_a, 248) = joint_entry;
    LIVE_FIELD(uint16_t, body_a, 256) = 1;
    LIVE_FIELD(void *, joint_entry, 8) = body_a;
    LIVE_FIELD(void *, joint_entry, 16) = body_b;
    LIVE_FIELD(void *, joint_entry, 24) = hinge_atoms;
    LIVE_FIELD(uint16_t, joint_entry, 32) = 256;
    LIVE_FIELD(uint16_t, hinge_atoms, 0) = 2;
    LIVE_FIELD(uint16_t, hinge_atoms, 160) = 18;
    hinge_atoms[162] = 1;
    LIVE_FIELD(void *, hinge_atoms, 168) = hinge_motor;
    LIVE_FIELD(uint16_t, hinge_atoms, 208) = 14;
    for (int i = 0; i < 3; i++)
        LIVE_FIELD(float, hinge_atoms, 16 + 20 * i) = LIVE_FIELD(float, hinge_atoms, 80 + 20 * i) =
            LIVE_FIELD(float, body_a, 368 + 20 * i) = LIVE_FIELD(float, body_b, 368 + 20 * i) = 1;
    hinge_motor[16] = 3;
    LIVE_FIELD(float, hinge_motor, 32) = 100000;
    LIVE_FIELD(float, hinge_motor, 36) = 500;
    g_frame_dynamic = 1;
    g_frame_torsion_damping = .1f;
    g_frame_visco_gain = .6f;
    frame_skyhook_reset();
    if (!run_hinge(1, 1000)) bad = 1;
    TwkMem mem = { 0 };
    static TweaksConsts tc;
    mem.consts = (void *)&tc;
    SrPatchTxn txn = { 0 };
    txn.committed = 1;
    txn.count = txn.applied = 1;
    int bypass = 0, dirty = 0;
    TweaksTopology old;
    twk_capture_topology(&old);
    g_frame_dynamic = 0;
    if (twk_hot_apply_config(NULL, &mem, &txn, NULL, 0, &old, &bypass, &dirty, 0) != TWK_HR_FAST_CONSTS) bad = 1;
    run_hinge(0, 1010);
    if (LIVE_FIELD(float, hinge_motor, 32) != 100000 || LIVE_FIELD(float, hinge_motor, 36) != 10000 ||
        LIVE_FIELD(float, hinge_atoms, 176) != .012f)
        bad = 1;
    g_frame_torsion_damping = .05f;
    run_hinge(0, 1020);
    if (LIVE_FIELD(float, hinge_motor, 36) != 5000) bad = 1;
    g_frame_dynamic = 1;
    if (!run_hinge(1, 1030)) bad = 1;
    LIVE_FIELD(float, hinge_motor, 36) = 1111;
    bad |= fail_live_repatch();
    if (LIVE_FIELD(float, hinge_motor, 32) != 100000 || LIVE_FIELD(float, hinge_motor, 36) != 1111 ||
        LIVE_FIELD(float, hinge_atoms, 176) != .012f)
        bad = 1;
    twk_cfg_reset_defaults();
    printf("[unit] frame mode changes: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static void test_bb_sink(const TruckFrameSnapshot *s, const SuspTraceInfo *tr, uint32_t hits, int high)
{
    (void)s;
    (void)tr;
    (void)hits;
    (void)high;
}
static int test_susp_transition(float stiff, float travel)
{
    int bad = 0;
    uintptr_t saved_vtbl = g_wheel_vtbl;
    static _Alignas(16) unsigned char trk[8192], act[4096], wm[2048], wh[2048], con[1024], wb[1024], body[1024];
    static _Alignas(16) unsigned char rear_model[2048], rear_wheel[2048], rear_con[1024], rear_wb[1024],
        rear_frame[1024];
    uintptr_t vec[2] = { (uintptr_t)wm, (uintptr_t)rear_model };
    TruckFrameSnapshot sn = { 0 };
    SuspTraceInfo trace = { 0 };
    TruckContext tc = { 0 };
    twk_cfg_reset_defaults();
    susp_chassis_reset();
    TwkBlackboxFn saved_bb = g_twk_bb_hook;
    twk_set_blackbox_hook(test_bb_sink);
    g_trace_log = 0;
    g_skyhook_on = 0;
    g_level_assist_on = 0;
    g_event_log = 0;
    g_wheel_vtbl = (uintptr_t)wm;
    g_susp_zener = 0;
    g_susp_preload = 1.f;
    g_tflow_on = 1;
    g_on[G_SUSP_DYN] = 1;
    sn.truck = (uintptr_t)trk;
    sn.action = (uintptr_t)act;
    sn.wheels_beg = (uintptr_t)vec;
    sn.wheels_end = (uintptr_t)(vec + 1);
    sn.dt = 1.f / 240;
    LIVE_FIELD(void *, wm, OFF_WMODEL_WHEEL) = wh;
    LIVE_FIELD(void *, wh, OFF_WHEEL_CONSTRAINT) = con;
    LIVE_FIELD(uintptr_t, con, 0) = g_wheel_vtbl;
    LIVE_FIELD(void *, wh, OFF_WHEEL_CHASSIS_BODY) = body;
    LIVE_FIELD(void *, wh, OFF_WHEEL_WHEEL_BODY) = wb;
    LIVE_FIELD(float, wh, OFF_WHEEL_BASE_K) = LIVE_FIELD(float, con, OFF_CON_K) = stiff;
    LIVE_FIELD(float, wh, OFF_WHEEL_BASE_D) = LIVE_FIELD(float, con, OFF_CON_D) = .1f;
    LIVE_FIELD(float, con, OFF_CON_SMIN) = -travel;
    LIVE_FIELD(float, con, OFF_CON_SMAX) = .1f;
    LIVE_FIELD(float, con, OFF_CON_ATT1) = 0;
    LIVE_FIELD(float, con, OFF_CON_AXIS + 4) = 1;
    LIVE_FIELD(float, body, OFF_BODY_XFORM_C1 + 4) = 1;
    LIVE_FIELD(float, wb, OFF_BODY_POS + 4) = -travel * .38f;
    sn.now_ms = 10000;
    for (int round = 0; round < 3; round++) {
        if (round == 1) g_on[G_SUSP_DYN] = 0;
        if (round == 2) susp_restore_all_live();
        for (int i = 0; i < 480; i++) {
            sn.now_ms += 4;
            susp_chassis_step(&tc, &sn, &trace);
        }
        if (!round && trace.k_max == 1.f && trace.d_max == 1.f && trace.d_min == 1.f) bad = 1;
        if (!round && LIVE_FIELD(float, con, OFF_CON_ATT1) <= .0001f) bad = 1;
        if (!round) {
            bad |= fail_live_repatch();
            if (LIVE_FIELD(float, con, OFF_CON_ATT1) != 0 || LIVE_FIELD(float, con, OFF_CON_K) != stiff ||
                LIVE_FIELD(float, con, OFF_CON_D) != .1f || LIVE_FIELD(float, con, OFF_CON_SMIN) != -travel ||
                LIVE_FIELD(float, con, OFF_CON_SMAX) != .1f) bad = 1;
        }
        if (round && (LIVE_FIELD(float, con, OFF_CON_ATT1) != 0.f || LIVE_FIELD(float, con, OFF_CON_SMIN) != -travel ||
                      LIVE_FIELD(float, con, OFF_CON_SMAX) != .1f))
            bad = 1;
    }
    /* The rear frame uses its own attachment origin. Its axle still belongs in u_r_max. */
    memcpy(rear_model, wm, sizeof(wm));
    memcpy(rear_wheel, wh, sizeof(wh));
    memcpy(rear_con, con, sizeof(con));
    memcpy(rear_frame, body, sizeof(body));
    memcpy(rear_wb, wb, sizeof(wb));
    LIVE_FIELD(void *, rear_model, OFF_WMODEL_WHEEL) = rear_wheel;
    LIVE_FIELD(void *, rear_wheel, OFF_WHEEL_CONSTRAINT) = rear_con;
    LIVE_FIELD(void *, rear_wheel, OFF_WHEEL_CHASSIS_BODY) = rear_frame;
    LIVE_FIELD(void *, rear_wheel, OFF_WHEEL_WHEEL_BODY) = rear_wb;
    LIVE_FIELD(float, rear_wb, OFF_BODY_POS + 4) = -travel * .76f;
    sn.wheels_end = (uintptr_t)(vec + 2);
    g_tflow_on = 0;
    g_offroad_prof = 1;
    sn.now_ms += 4;
    susp_chassis_step(&tc, &sn, &trace); /* First observation seeds the rear geometry cache. */
    sn.now_ms += 4;
    susp_chassis_step(&tc, &sn, &trace);
    if (fabsf(trace.u_front_max - .38f) > .001f || fabsf(trace.u_rear_max - .76f) > .001f) {
        printf("[unit] multi-body suspension trace failed: front=%.3f rear=%.3f\n", trace.u_front_max,
               trace.u_rear_max);
        bad = 1;
    }
    susp_chassis_reset();
    twk_set_blackbox_hook(saved_bb);
    g_wheel_vtbl = saved_vtbl;
    twk_cfg_reset_defaults();
    printf("[unit] suspension transition (K=%.3f): %s\n", stiff, bad ? "FAIL" : "PASS");
    return bad;
}
static unsigned char test_desc_buf[0x110] __attribute__((aligned(8)));
static void *test_lookup_desc(const void *s)
{
    (void)s;
    return test_desc_buf;
}
static unsigned int loose_captured;
static void capture_loose_diag(int trace, int ts, const char *s, unsigned n)
{
    (void)trace;
    (void)ts;
    (void)n;
    if (strstr(s, "allowed MrDestroyTerrainModel") && strstr(s, "reason=no-context")) ++loose_captured;
}
static int test_scout_and_loose(void)
{
    int bad = 0;
    unsigned char ch[0x5b0] __attribute__((aligned(8))) = { 0 };
    char name[48], type[48];
    find_truck_desc_fn saved = g_find_truck_desc;
    g_find_truck_desc = test_lookup_desc;
    LIVE_FIELD(uint64_t, ch, 0x598) = 4;
    LIVE_FIELD(uint64_t, ch, 0x5a0) = 31;
    LIVE_FIELD(uint64_t, test_desc_buf, 0xf8) = 5;
    LIVE_FIELD(uint64_t, test_desc_buf, 0x100) = 31;
    for (int i = 0; i < 4; ++i) {
        LIVE_FIELD(void *, ch, 0x588) = name + i;
        LIVE_FIELD(void *, test_desc_buf, 0xe8) = type + i;
        memcpy(name + i, "name", 5);
        memcpy(type + i, "SCOUT", 6);
        if (!query_truck_is_scout((uintptr_t)ch)) bad = 1;
        memcpy(type + i, "HEAVY", 6);
        if (query_truck_is_scout((uintptr_t)ch)) bad = 1;
    }
    g_find_truck_desc = saved;
    int saved_log = g_log_on, saved_event = g_event_log;
    twk_set_log_sink(capture_loose_diag);
    g_log_on = g_event_log = 1;
    for (int i = 0; i < 20; ++i)
        if (recover_unpacked_keep(NULL)) bad = 1;
    if (loose_captured != 16) bad = 1;
    twk_set_log_sink(NULL);
    g_log_on = saved_log;
    g_event_log = saved_event;
    printf("[unit] external scout strings and loose cargo diagnostics: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
#undef LIVE_FIELD

static int test_contact_rates(void)
{
    int bad = 0;
    float old_dt = g_last_phys_dt;
    int old_have = g_have_phys_dt;
    g_have_phys_dt = 1;
    for (int hz = 60; hz <= 360; hz += 60) {
        g_last_phys_dt = 1.0f / (float)hz;
        if (is_240hz_active() != (hz > 60) || fabsf(420.0f * twk_contact_step_scale() * hz - 25200.0f) > 0.01f) bad = 1;
    }
    g_last_phys_dt = NAN;
    if (is_240hz_active() || twk_contact_step_scale() != 1.0f) bad = 1;
    g_have_phys_dt = old_have;
    g_last_phys_dt = old_dt;
    printf("[unit] contact rate scaling: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
