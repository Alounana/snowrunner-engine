#define F(T, b, o) (*(T *)((b) + (o)))
#define P(b, o, v) F(void *, b, o) = (v)
static void mock_crane_ik(void *a, void *b, int c, void *d, float e, unsigned char f)
{
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    (void)e;
    (void)f;
}
static int __attribute__((aligned(16))) mock_constraint_kind(void *x)
{
    (void)x;
    return 2;
}
static _Alignas(16) unsigned char ctrl[32], ad[1024], ent[160], ik[192], slot[16], ci[128], data[224], vt[256],
    info[48], base[1024], mot[544][64];
static void update_crane(int i, int on)
{
    P(data, 200, mot[i]);
    crane_ik_hook(ctrl, ad, 0, NULL, g_last_phys_dt, on);
}
#define FORCE(i) F(float, mot[i], 28)
#define TAU(i) F(float, mot[i], 32)
#include "crane_tau_ut.inc"

static int test_crane_restore(void)
{
    int bad = 0;
    g_orig_crane_ik = mock_crane_ik;
    g_crane_force_mult = 2;
    g_crane_min_tau = .5f;
    g_on[G_CRANE_LIFT] = 1;
    P(ad, 856, ent);
    P(ad, 864, ent + 160);
    P(ent, 32, ik);
    P(ik, 160, slot);
    P(ik, 168, slot + 16);
    P(slot, 8, ci);
    P(ci, 24, data);
    P(ci, 96, info);
    P(info, 8, base);
    P(data, 0, vt);
    P(vt, 32, mock_constraint_kind);
    for (int i = 0; i < 544; i++) {
        mot[i][16] = 1;
        FORCE(i) = 1000;
        TAU(i) = .02f;
    }
    bad |= test_crane_tau();
    for (int hz = 60; hz <= 360; hz += 60) {
        g_last_phys_dt = 1.f / hz;
        update_crane(0, 1);
        bad |= FORCE(0) != 2000 || fabsf(TAU(0) - 30.f / hz) > 1e-5f;
    }
    g_last_phys_dt = 1.f / 240;
    update_crane(0, 1);
    TwkMem mem = { 0 };
    static TweaksConsts tc;
    mem.consts = (void *)&tc;
    SrPatchTxn txn = { 0 };
    txn.committed = 1;
    txn.count = txn.applied = 1;
    int bypass = 0, dirty = 0;
    TweaksTopology old;
    twk_capture_topology(&old);
    g_crane_min_tau = 0;
    int rc = twk_hot_apply_config(NULL, &mem, &txn, NULL, 0, &old, &bypass, &dirty, 0);
    update_crane(0, 1);
    bad |= rc != TWK_HR_FAST_CONSTS || TAU(0) != .02f;
    TAU(0) = .33f;
    bad |= fail_live_repatch();
    bad |= FORCE(0) != 1000 || TAU(0) != .33f;
    crane_winch_reset();
    g_crane_min_tau = .5f;
    update_crane(1, 1);
    FORCE(1) = 1777;
    TAU(1) = .33f;
    update_crane(1, 0);
    bad |= FORCE(1) != 1777 || TAU(1) != .33f;
    crane_winch_reset();
    /* Same motor and same values, but the old chain disappeared before reload. */
    update_crane(515, 1);
    P(ad, 864, ent);
    int stale = crane_restore_tau_live();
    stale += crane_restore_all_live();
    printf("[unit] crane detached writes=%d force=%.0f tau=%.3f\n", stale, FORCE(515), TAU(515));
    bad |= stale != 0 || FORCE(515) != 2000 || TAU(515) != .125f;
    P(ad, 864, ent + 160);

    static _Alignas(16) unsigned char trucks[2][2048];
    P(ctrl, 8, trucks[0]);
    update_crane(518, 1);
    P(ctrl, 8, trucks[1]);
    bad |= crane_restore_all_live() != 0 || FORCE(518) != 2000 || TAU(518) != .125f;
    update_crane(519, 1);
    trucks[1][OFF_TRUCK_IS_REMOTE] = 1;
    bad |= crane_restore_all_live() != 0 || FORCE(519) != 2000 || TAU(519) != .125f;
    P(ctrl, 8, NULL);

    /* Rebuilt constraint under the same addon. */
    static _Alignas(16) unsigned char replacement[224];
    update_crane(516, 1);
    memcpy(replacement, data, sizeof(data));
    P(ci, 24, replacement);
    crane_ik_hook(ctrl, ad, 0, NULL, g_last_phys_dt, 1);
    bad |= FORCE(516) != 4000;
    crane_ik_hook(ctrl, ad, 0, NULL, g_last_phys_dt, 0);
    bad |= FORCE(516) != 2000 || TAU(516) != .125f;
    P(ci, 24, data);
    update_crane(517, 1);
    FORCE(517) = 1777;
    crane_restore_all_live();
    bad |= FORCE(517) != 1777 || TAU(517) != .02f;
    crane_winch_reset();

    static _Alignas(16) unsigned char other_addon[1024];
    memcpy(other_addon, ad, sizeof(ad));
    update_crane(520, 1);
    crane_ik_hook(ctrl, other_addon, 0, NULL, g_last_phys_dt, 0);
    bad |= crane_restore_all_live() != 0 || FORCE(520) != 2000 || TAU(520) != .125f;

    /* Keep all 513 ownership paths live during eviction. */
    static _Alignas(16) struct {
        unsigned char addon[1024], entry[160], chain[192], link[16], constraint[128], payload[224];
    } owners[515];
    for (int i = 2; i < 515; i++) {
        P(owners[i].addon, 856, owners[i].entry);
        P(owners[i].addon, 864, owners[i].entry + 160);
        P(owners[i].entry, 32, owners[i].chain);
        P(owners[i].chain, 160, owners[i].link);
        P(owners[i].chain, 168, owners[i].link + 16);
        P(owners[i].link, 8, owners[i].constraint);
        P(owners[i].constraint, 24, owners[i].payload);
        P(owners[i].constraint, 96, info);
        P(owners[i].payload, 0, vt);
        P(owners[i].payload, 200, mot[i]);
        crane_ik_hook(ctrl, owners[i].addon, 0, NULL, g_last_phys_dt, 1);
        bad |= FORCE(i) != 2000;
    }
    crane_restore_all_live();
    for (int i = 2; i < 515; i++)
        bad |= FORCE(i) != 1000 || TAU(i) != .02f;
    g_orig_crane_ik = NULL;
    return bad;
}
typedef struct {
    unsigned char a[1024], b[1024], e[128], h[256], m[128];
} Rig;
static _Alignas(16) Rig rigs[65];
static void setup_frame_rig(Rig *r, float angle)
{
    unsigned char *a = r->a, *b = r->b, *e = r->e, *h = r->h, *m = r->m;
    P(a, 248, e);
    F(uint16_t, a, 256) = 1;
    P(e, 8, a);
    P(e, 16, b);
    P(e, 24, h);
    F(uint16_t, e, 32) = 256;
    F(uint16_t, h, 0) = 2;
    F(uint16_t, h, 160) = 18;
    h[162] = 1;
    P(h, 168, m);
    F(uint16_t, h, 208) = 14;
    for (int j = 0; j < 3; j++)
        F(float, h, 16 + 20 * j) = F(float, h, 80 + 20 * j) = F(float, a, 368 + 20 * j) = F(float, b, 368 + 20 * j) = 1;
    F(float, b, 388) = F(float, b, 408) = cosf(angle);
    F(float, b, 392) = -sinf(angle);
    F(float, b, 404) = sinf(angle);
    m[16] = 3;
    F(float, m, 32) = 100000;
    F(float, m, 36) = 500;
}
#include "tweaks_frame_rate_ut.inc"

static int test_hinge(int i, int dyn, float angle, int parked)
{
    setup_frame_rig(rigs + i, angle);
    unsigned char *a = rigs[i].a, *b = rigs[i].b;
    TruckFrameSnapshot sn = { 0 };
    SuspTraceInfo tr = { 0 };
    uintptr_t bodies[] = { (uintptr_t)a, (uintptr_t)b };
    int flag = 0;
    float aa = 0, eq = 0, k, d;
    frame_hinge_step(&sn, bodies, 2, 0, !parked, 0, 1, dyn, 1.f / 240, 4, .5f, 0, 1000 + i, &tr, &flag, &aa, &eq, &k,
                     &d);
    return dyn && (!flag || !tr.frame_hit || fabsf(aa - 42.97f) > .01f || tr.fdyn_angle != aa || tr.fdyn_eq != eq ||
                   fabsf(tr.fdyn_diff - fabsf(aa - eq)) > .001f);
}
static float *seed_repatch_frame(void)
{
    float saved = g_frame_torsion_damping;
    frame_skyhook_reset();
    g_frame_torsion_damping = .1f;
    test_hinge(0, 0, 0, 0);
    g_frame_torsion_damping = saved;
    return &F(float, rigs[0].m, 36);
}

static int test_steering_reset(void)
{
    static _Alignas(16) unsigned char wheel[1024], action[4096], truck[8192], ch[2048], entry[512], body[1024], flag;
    g_enabled = 1;
    g_on[G_STEER] = 1;
    g_on[G_ARTIC_STEER] = 1;
    g_trace_log = 0;
    g_last_phys_dt = 1.f / 240;
    g_steer_high_rate = 1;
    g_steer_high_max = .5;
    g_steer_high_kmh = 60;
    g_steer_low_kmh = 20;
    P(action, OFF_ACT_TRUCK, truck);
    P(wheel, OFF_WHEEL_CHASSIS_BODY, body);
    P(truck, OFF_TRUCK_CHASSIS, ch);
    P(ch, OFF_CHASSIS_MAIN_BODY, body);
    F(unsigned, truck, OFF_TRUCK_FLAGS) = 0x200;
    F(float, body, OFF_BODY_LINVEL) = 20;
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
    if (!twk_txn_commit(&tx, 0)) return 1;
    steer_limit_reset();
    g_phys_tick_ms = 10000;
    for (int mask = 0; mask < 4; ++mask) {
        g_steer_angle_limit = mask & 1;
        g_steer_rate_limit = mask >> 1;
        steer_limit_reset();
        float initial = steer_limit_hook(wheel, .6f, action);
        float turned = steer_limit_hook(wheel, -.6f, action);
        float target = g_steer_angle_limit ? .3f : .6f;
        if (initial != target || (g_steer_rate_limit ? !(turned > 0 && turned < initial) : turned != -target) ||
            artic_steer_hook(truck, entry, .6f, g_last_phys_dt) != .3f) return 1;
        g_steer_rate_limit = 0;
        if (steer_limit_hook(wheel, -.6f, action) != -target) return 1;
        g_steer_rate_limit = 1;
        if (steer_limit_hook(wheel, .6f, action) >= 0) return 1;
    }
    steer_limit_reset();
    float before = steer_limit_hook(wheel, .6f, action), a = artic_steer_hook(truck, entry, .6f, g_last_phys_dt);
    for (int i = 0; i < 2; i++)
        if (!twk_hot_toggle_ab(NULL, NULL, &tx, &rec, 1, &top, &ab, &dirty, 0)) return 1;
    g_phys_tick_ms = 10200;
    float after = steer_limit_hook(wheel, -.6f, action), b = artic_steer_hook(truck, entry, -.6f, g_last_phys_dt);
    steer_limit_reset();
    float cold = steer_limit_hook(wheel, -.6f, action), c = artic_steer_hook(truck, entry, -.6f, g_last_phys_dt);
    steer_limit_reset();
    g_phys_tick_ms++;
    steer_limit_hook(wheel, .6f, action);
    artic_steer_hook(truck, entry, .6f, g_last_phys_dt);
    if (fail_live_repatch()) return 1;
    g_phys_tick_ms++;
    if (steer_limit_hook(wheel, -.6f, action) != cold || artic_steer_hook(truck, entry, -.6f, g_last_phys_dt) != c)
        return 1;
    return before <= 0 || a <= 0 || after != cold || b != c || cold >= 0 || c >= 0;
}
static int test_motor_transitions(void)
{
    twk_cfg_reset_defaults();
    g_enabled = 1;
    g_event_log = 0;
    int bad = test_crane_restore();
    g_trace_log = 1;
    g_frame_torsion_damping = .1f;
    bad |= test_frame_rates();
    g_frame_visco_gain = .6f;
    frame_skyhook_reset();
    for (int i = 0; i < 65; i++)
        test_hinge(i, 0, 0, 0);
    frame_restore_all_live();
    for (int i = 0; i < 65; i++)
        bad |= F(float, rigs[i].m, 36) != 500;
    for (int parked = 0; parked <= 1; parked++) {
        bad |= test_hinge(0, 1, .75f, parked);
        frame_restore_all_live();
    }
    int steering_bad = test_steering_reset();
    if (steering_bad) printf("[unit] steering reset failed\n");
    bad |= steering_bad;
    steer_limit_reset();
    twk_cfg_reset_defaults();
    printf("[unit] motor ownership, frame angles and steering reset: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
#undef F
#undef P
#undef FORCE
#undef TAU
