/* Replay the native comparison after the observation cave. */
__attribute__((naked)) static int ice_cmp_enter(void *entry, void *ctx, void *key, float sq)
{
    __asm__ volatile("push %rdi\n push %rbx\n sub $24,%rsp\n movaps %xmm7,(%rsp)\n"
                     "mov %r8,%rdi\n mov %r8,%rbx\n xorps %xmm4,%xmm4\n jmp *%rcx\n");
}

__attribute__((naked)) static void ice_cmp_resume(void)
{
    __asm__ volatile("mulss %xmm7,%xmm7\n ucomiss %xmm7,%xmm3\n seta %al\n movzbl %al,%eax\n"
                     "movaps (%rsp),%xmm7\n add $24,%rsp\n pop %rbx\n pop %rdi\n ret\n");
}

#include "hz240_fluid_ut.inc"

static int test_txn_roundtrip(void)
{
    int bad = 0, i;
    unsigned int img = 0;
    unsigned char *base = map_exe("build/pristine_reconstructed.exe", &img);
    unsigned char *orig_img = NULL;
    Locate L;
    CaveSet C;
    HzMem mem;
    PatchTxn txn;
    char err[512] = "";
    unsigned int used = 0;
    int saved_on[G_COUNT];
    int saved_solo = ice_solo, saved50 = ice50_armed;
    int saved_mud_on = g_mud_on;
    int saved_substeps = g_max_substeps;
    float saved_brake_v = g_brake_lock_v;
    volatile uint32_t *saved_step_ptr = g_phys_step_ptr;

    if (!base) {
        printf("[unit] test_txn_roundtrip: map_exe FAIL\n");
        return 1;
    }
    orig_img = (unsigned char *)malloc(img);
    if (!orig_img) {
        VirtualFree(base, 0, MEM_RELEASE);
        printf("[unit] test_txn_roundtrip: malloc FAIL\n");
        return 1;
    }
    memcpy(orig_img, base, img);

    memcpy(saved_on, g_on, sizeof(saved_on));
    for (i = 0; i < G_COUNT; i++) g_on[i] = 1;
    g_mud_on = 1;
    g_max_substeps = 8;
    g_brake_lock_v = 3.0f;

    memset(&L, 0, sizeof(L));
    memset(&mem, 0, sizeof(mem));
    if (!find_core(base, img, &L, err, sizeof(err)) || !find_p4(base, &L, err)) {
        printf("  [TXN] locate failed: %s\n", err);
        bad = 1;
        goto cleanup;
    }
    if (!alloc_hz_mem(base, &L, &mem)) {
        printf("  [TXN] alloc_hz_mem failed\n");
        bad = 1;
        goto cleanup;
    }
    /* All combinations must prepare the same sites they actually emit, before RX sealing. */
    HzCfg saved_cfg = g_hz_cfg;
    for (unsigned mask = 0; mask < 16; ++mask) {
        g_winch_strength_fix = mask & 1;
        g_winch_reel_control = (mask >> 1) & 1;
        g_wheel_water_fix = (mask >> 2) & 1;
        g_wheel_mud_fix = (mask >> 3) & 1;
        fill_shared_consts(&mem);
        int wheel = (mask & 12) != 0;
        if (!emit_all_caves(&mem, &L, &C, &used) || !patch_txn_prepare(&L, &mem, &C, &txn) ||
            !!C.WINCH != g_winch_strength_fix || !!C.WINCH_REEL != g_winch_reel_control ||
            !!C.WHEEL_SUPPORT != wheel || !!C.WHEEL_SUB_LIN != wheel ||
            !!C.WHEEL_SUB_ANG != wheel || !!C.WHEEL_SUB_THRUST != wheel) {
            printf("[unit] split physics emit/prepare mask=%u failed\n", mask);
            bad = 1;
        }
    }
    g_hz_cfg = saved_cfg;
    g_physics_hz = 240;
    for (unsigned mask = 0; mask < 16; ++mask) {
        int fp = g_camera_first_person_smooth = mask & 1;
        int follow = g_camera_follow_smooth = (mask >> 1) & 1;
        int objects = g_breakable_impulse_fix = (mask >> 2) & 1;
        int plants = g_plant_damage_fix = (mask >> 3) & 1;
        unsigned int used_quiet = 0, used_trace = 0;
        g_trace_log = 0;
        fill_shared_consts(&mem);
        if (!emit_all_caves(&mem, &L, &C, &used_quiet) || !patch_txn_prepare(&L, &mem, &C, &txn) ||
            !!C.CAM_FP != fp || !!C.BREAKABLE != objects || !!C.PLANT_DMG != plants || !!C.PLANT_CHECK != 0 ||
            site_is_enabled(S_CAM_FP) != fp || !site_is_enabled(S_CAM_FP_LEAD) ||
            site_is_enabled(S_BREAKABLE) != objects || site_is_enabled(S_PLANT_DMG) != plants ||
            site_is_enabled(S_PLANT_CHECK) != 0 ||
            fabsf(mem.consts->cam_fp_lead - (fp ? .0178552f : 0)) > .00001f) bad = 1;
        g_trace_log = 1;
        if (!emit_all_caves(&mem, &L, &C, &used_trace) || !patch_txn_prepare(&L, &mem, &C, &txn) ||
            !!C.PLANT_DMG != plants || !!C.PLANT_CHECK != plants || site_is_enabled(S_PLANT_CHECK) != plants ||
            (plants && used_quiet >= used_trace))
            bad = 1;
        g_trace_log = 0;
        for (int j = S_CAM_ORI_K; j <= S_CAM_POS_DEAD; ++j)
            if (site_is_enabled(j) != follow) bad = 1;
    }
    g_on[G_CAMERA] = g_on[G_BREAKABLE] = 0;
    bad |= site_is_enabled(S_CAM_FP) || site_is_enabled(S_CAM_POS_K) || !site_is_enabled(S_CAM_FP_LEAD) ||
           site_is_enabled(S_PLANT_DMG) || site_is_enabled(S_PLANT_CHECK) || site_is_enabled(S_BREAKABLE);
    g_hz_cfg = saved_cfg;
    fill_shared_consts(&mem);
    if (!emit_all_caves(&mem, &L, &C, &used) || !protect_hz_code_rx(&mem)) {
        printf("  [TXN] emit/protect failed\n");
        bad = 1;
        goto cleanup;
    }

    bad |= test_fluid_templates(&mem, base, &L);

    ice_solo = 0;
    unsigned optional = 0;
    for (i = 0; i < S_COUNT; ++i) {
        if (!(g_sites[i].flags & SFLAG_ICE_SOLO)) continue;
        ++optional;
        bad |= site_is_enabled(i);
    }
    bad |= !optional || !patch_txn_prepare(&L, &mem, &C, &txn) || txn.skipped != optional + 1u ||
           txn.count + txn.skipped != S_COUNT;
    ice_solo = 1;

    ice50_armed = 0;
    bad |= site_is_enabled(S_ICE50_PHYS) || site_is_enabled(S_ICE50_PRE) || site_is_enabled(S_ICE50_DONE);
    ice50_armed = 1;
    bad |= site_is_enabled(S_ICE50_PHYS) || site_is_enabled(S_ICE50_PRE) || site_is_enabled(S_ICE50_DONE) ||
           site_is_enabled(S_MUD_SURFACE) || site_is_enabled(S_MUD_QUEUE) || site_is_enabled(S_MUD_EXEC) ||
           !site_is_enabled(S_ICE50_REFRESH) || !site_is_enabled(S_ICE50_SAVE_IN) || !site_is_enabled(S_ICE_IDLE) ||
           !site_is_enabled(S_ICE50_TICK) || !site_is_enabled(S_ICE_REPLAY);
    bad |= site_is_enabled(S_ICE_RETIRED) || site_is_enabled(S_ICE_ENTER) || site_is_enabled(S_ICE_BREAK) ||
           site_is_enabled(S_Z_DRAW) || !site_is_enabled(S_ICE_LINEAR) || !site_is_enabled(S_ICE_ANGULAR);
    unsigned expected = 0;
    for (i = 0; i < S_COUNT; ++i) expected += !!site_is_enabled(i);
    /* Subtest A: Prepare + Commit + Verify + Unpatch -> 100% bit-identical pristine restore */
    if (!patch_txn_prepare(&L, &mem, &C, &txn) || txn.count != expected || txn.skipped != S_COUNT - expected) {
        printf("  [TXN] prepare failed (count=%u skipped=%u)\n", txn.count, txn.skipped);
        bad = 1;
        goto cleanup;
    }
    {
        int seen_code = 0;
        unsigned int k;
        for (k = 0u; k < txn.count; k++) {
            int is_data = (g_sites[txn.recs[k].site_idx].flags & SFLAG_DATA_PASS) ? 1 : 0;
            if (!is_data) seen_code = 1;
            else if (seen_code) {
                printf("  [TXN] pass ordering violated at %u (%s)\n", k, g_sites[txn.recs[k].site_idx].name);
                bad = 1;
            }
        }
    }
    if (!patch_txn_commit(base, &L, &txn, 1) || txn.applied != expected || txn.failed != 0u) {
        printf("  [TXN] commit failed (applied=%u failed=%u)\n", txn.applied, txn.failed);
        bad = 1;
        goto cleanup;
    }
    {
        unsigned int k;
        for (k = 0u; k < txn.count; k++) {
            if (memcmp(txn.recs[k].addr, txn.recs[k].patched, txn.recs[k].len) != 0) {
                printf("  [TXN] patched bytes mismatch at %s\n", g_sites[txn.recs[k].site_idx].name);
                bad = 1;
                break;
            }
        }
        if (memcmp(base, orig_img, img) == 0) {
            printf("  [TXN] image unexpectedly unchanged after commit\n");
            bad = 1;
        }
    }
    if (!patch_txn_unpatch(&txn, &mem, 1) || txn.applied != 0u) {
        printf("  [TXN] unpatch failed (applied=%u)\n", txn.applied);
        bad = 1;
    } else if (memcmp(base, orig_img, img) != 0) {
        printf("  [TXN] image not restored bit-identically after unpatch\n");
        bad = 1;
    }

    /* Subtest B: Forced mid-transaction failure on last record -> full atomic rollback */
    if (!patch_txn_prepare(&L, &mem, &C, &txn) || txn.count != expected) {
        printf("  [TXN] prepare B failed\n");
        bad = 1;
        goto cleanup;
    }
    txn.recs[txn.count - 1u].len = 65u; /* > sizeof(chk) in write_mem -> guaranteed failure on 84th write */
    if (patch_txn_commit(base, &L, &txn, 0) != 0 || txn.applied != 0u || txn.failed != 1u) {
        printf("  [TXN] rollback commit did not fail cleanly (applied=%u failed=%u)\n", txn.applied, txn.failed);
        bad = 1;
    } else if (memcmp(base, orig_img, img) != 0) {
        printf("  [TXN] image not rolled back bit-identically after mid-txn failure\n");
        bad = 1;
    }

cleanup:
    g_phys_step_ptr = saved_step_ptr;
    memcpy(g_on, saved_on, sizeof(saved_on));
    ice50_armed = saved50;
    ice_solo = saved_solo;
    g_mud_on = saved_mud_on;
    g_max_substeps = saved_substeps;
    g_brake_lock_v = saved_brake_v;
    free_hz_mem(&mem);
    VirtualFree(base, 0, MEM_RELEASE);
    free(orig_img);
    printf("[unit] test_txn_roundtrip: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

typedef void (*malleable_fn_t)(void *obj, float scale);

static int test_cave_exec(void)
{
    int bad = 0, err = 0;
    size_t desc_bytes = (size_t)(g_cave_descs_end - g_cave_descs_begin);
    size_t rel_bytes  = (size_t)(g_cave_relocs_end - g_cave_relocs_begin);
    uint16_t id;
    Locate zero_loc;
    HzMem mem;
    unsigned char *c, *fn_ptr;
    struct { unsigned char pad[0x40]; float scale; } obj;
    malleable_fn_t fn;

    memset(&zero_loc, 0, sizeof(zero_loc));
    if (desc_bytes != (size_t)CAVE_TOTAL_COUNT * sizeof(CaveDesc)) {
        printf("  [Cave] desc count mismatch (%zu vs %zu)\n", desc_bytes, (size_t)CAVE_TOTAL_COUNT * sizeof(CaveDesc));
        bad = 1;
    }
    if (rel_bytes == 0u || (rel_bytes % sizeof(CaveReloc)) != 0u) {
        printf("  [Cave] reloc table invalid (%zu bytes)\n", rel_bytes);
        bad = 1;
    }
    for (id = 1u; id <= CAVE_TOTAL_COUNT; id++) {
        CaveDesc d;
        if (!find_cave_desc(id, &d) || d.size == 0u) {
            printf("  [Cave] missing descriptor #%u\n", (unsigned int)id);
            bad = 1;
        }
    }

    if (!alloc_hz_mem((unsigned char *)(void *)GetModuleHandleW(NULL), &zero_loc, &mem)) {
        printf("[unit] test_cave_exec: alloc_hz_mem FAIL\n");
        return 1;
    }
    fill_shared_consts(&mem);
    c = mem.code;
    unsigned char *observe = emit_cave(&c, mem.code + mem.code_cap, CAVE_ICE_OBSERVE, &mem,
                                       (void *)(uintptr_t)ice_cmp_resume, NULL, &err);
    fn_ptr = emit_cave(&c, mem.code + mem.code_cap, CAVE_MALLEABLE_SCALE, &mem, NULL, NULL, &err);
    {
        unsigned char *bp = emit_cave(&c, mem.code + mem.code_cap, CAVE_BRAKE_POW, &mem, mem.code, NULL, &err);
        if (!bp) {
            printf("  [Cave] emit CAVE_BRAKE_POW failed\n");
            bad = 1;
        }
    }
    if (!observe || !fn_ptr || err || !protect_hz_code_rx(&mem)) {
        printf("  [Cave] emit_cave / RX protect failed (err=%d)\n", err);
        free_hz_mem(&mem);
        return 1;
    }

    uintptr_t ctx[16] = {0};
    float key[20] = {0};
    key[17] = 100.0f;
    bad |= ice_cmp_enter(observe, ctx, key, 3600.0f) != 0;
    bad |= ice_cmp_enter(observe, ctx, key, 10000.0f) != 0;
    bad |= ice_cmp_enter(observe, ctx, key, 10001.0f) != 1;
    fn = (malleable_fn_t)(void *)fn_ptr;
    memset(&obj, 0, sizeof(obj));
    fn(&obj, 0.5f);
    if (!feq(obj.scale, 0.125f, 1e-6f)) {
        printf("  [Cave] MALLEABLE 0.5f -> %.5f (want 0.125)\n", obj.scale);
        bad = 1;
    }
    fn(&obj, 1.5f);
    if (!feq(obj.scale, 1.5f, 1e-6f)) {
        printf("  [Cave] MALLEABLE 1.5f -> %.5f (want 1.5)\n", obj.scale);
        bad = 1;
    }
    fn(NULL, 0.5f);

    free_hz_mem(&mem);
    printf("[unit] test_cave_exec: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_physics_hz(void)
{
    static const int hz_list[6] = { 60, 120, 180, 240, 300, 360 };
    static SharedConsts K;
    static RuntimeState S;
    HzMem mem = { NULL, NULL, &K, &S, 0, 0 };
    volatile uint32_t *saved_step_ptr = g_phys_step_ptr;
    int saved_evt = g_event_log;
    int bad = 0, hi;

    cfg_reset_defaults();
    for (hi = 0; hi < 6; hi++) {
        int hz = hz_list[hi];
        int n = hz / 60;
        int micro = (n >= 2) ? 2 : 4;
        float inv_n = 1.0f / (float)n;
        float dt = 1.0f / (float)hz;
        float rhs = 4.0f / (float)(n * micro);
        float cb = rhs * rhs;
        float bp;

        g_physics_hz = hz;
        g_on[G_CORE] = 1;
        g_on[G_CONTACT_REC] = 1;
        g_on[G_CAMERA] = 1;
        g_on[G_BREAKABLE] = 1;
        g_hyd_scale = 1.0f;
        g_breakable_scale = 1.0f;
        memset(&K, 0, sizeof(K));
        memset(&S, 0, sizeof(S));
        fill_shared_consts(&mem);

        if (K.substep_n != (uint32_t)n || active_microsteps() != micro) {
            printf("  [Hz %d] substep_n=%u micro=%d failed\n", hz, K.substep_n, active_microsteps());
            bad = 1;
        }
        {
            float eff_mult = (float)(n * micro) / 4.0f;
            float stiff_ratio = eff_mult * eff_mult * K.soft_rhs_norm * K.soft_rhs_norm;
            float damp_ratio = eff_mult * K.soft_rhs_norm;
            float want_b2_cap = (n <= 1) ? 10.0f : (0.95f / rhs);
            if (!feq(K.soft_rhs_norm, rhs, 1e-6f) || !feq(stiff_ratio, 1.0f, 1e-5f) ||
                !feq(damp_ratio, 1.0f, 1e-5f) || !feq(K.b2_cap, want_b2_cap, 1e-5f)) {
                printf("  [Hz %d] soft/b2 parity mismatch (soft=%.4f stiff=%.4f damp=%.4f b2=%.4f)\n",
                       hz, K.soft_rhs_norm, stiff_ratio, damp_ratio, K.b2_cap);
                bad = 1;
            }
        }
        if (!feq(K.dt_step, dt, 1e-6f) || !feq(K.inv_substeps, inv_n, 1e-6f) ||
            !feq(K.rhs_norm, rhs, 1e-6f) || !feq(K.contact_bounce, cb, 1e-6f) ||
            !feq(K.limit_bounce, rhs, 1e-6f) || !feq(K.limit_ratio, 1.0f, 1e-6f) ||
            !feq(K.contact_pen_vel, (float)n, 1e-6f) ||
            !feq(K.hyd_scale, (4.0f / (float)micro) * g_hyd_scale, 1e-6f) ||
            !feq(K.plant_dmg, inv_n / g_breakable_scale, 1e-6f)) {
            printf("  [Hz %d] base scaling mismatch\n", hz);
            bad = 1;
        }
        bp = brake_pow_hook(0.5f);
        if (!feq(powf(bp, (float)n), 0.5f, 1e-5f)) {
            printf("  [Hz %d] brake_pow_hook(0.5)^%d = %.6f\n", hz, n, powf(bp, (float)n));
            bad = 1;
        }
        if (hz == 60) {
            if (!feq(K.cam_fp_lead, 0.025f, 1e-6f) || !feq(K.ema_dw_new, 0.70f, 1e-6f) ||
                !feq(K.contact_bounce, 1.0f, 1e-6f) || !feq(K.wheel_vfwd_keep, 0.50f, 1e-6f)) {
                printf("  [Hz 60] vanilla parity failed\n");
                bad = 1;
            }
        }
        if (hz == 240) {
            if (!feq(K.cam_ori_k, f32_from_bits(0x3851B717u), 1e-8f) ||
                !feq(K.cam_ori_smooth, f32_from_bits(0x414C14E6u), 1e-5f) ||
                !feq(K.cam_ori_damp, f32_from_bits(0x3F7D6693u), 1e-5f) ||
                !feq(K.cam_ori_dead, f32_from_bits(0x3F614F01u), 1e-5f) ||
                !feq(K.cam_posxz_smooth, f32_from_bits(0x421C4000u), 1e-5f) ||
                !feq(K.cam_posy_smooth, f32_from_bits(0x41C80000u), 1e-5f) ||
                !feq(K.cam_pos_damp, f32_from_bits(0x3F7EB5D5u), 1e-5f) ||
                !feq(K.cam_pos_dead, f32_from_bits(0x3F6A2934u), 1e-5f) ||
                !feq(K.cam_fp_lead, 0.0178552f, 1e-5f) ||
                !feq(K.ema_load_keep, f32_from_bits(0x3F614F01u), 1e-5f) ||
                !feq(K.ema_dw_new, f32_from_bits(0x3F8513DEu), 1e-5f) ||
                !feq(K.ema_tq_keep, f32_from_bits(0x3F721C1Fu), 1e-5f) ||
                !feq(K.wheel_vfwd_keep, f32_from_bits(0x3F5744FDu), 1e-5f) ||
                !feq(K.wheel_wet_dry, f32_from_bits(0x3CAAAAABu), 1e-7f) ||
                !feq(K.wheel_mud_shed, f32_from_bits(0x3BCCCCCEu), 1e-7f) ||
                !feq(K.wheel_mud_gain, f32_from_bits(0x3B03126Fu), 1e-7f) ||
                !feq(K.wheel_mud_wash, f32_from_bits(0x3A03126Fu), 1e-7f)) {
                printf("  [Hz 240] legacy parity failed\n");
                bad = 1;
            }
        }
    }

    /* Scaling & Group-independence regression guards */
    {
        g_physics_hz = 240;
        g_on[G_CORE] = 1;
        g_on[G_CONTACT_REC] = 0;
        g_on[G_CAMERA] = 0;
        g_on[G_BREAKABLE] = 1;
        g_hyd_scale = 1.5f;
        g_breakable_scale = 2.0f;
        memset(&K, 0, sizeof(K));
        fill_shared_consts(&mem);
        if (!feq(K.hyd_scale, 3.0f, 1e-6f) ||
            !feq(K.plant_dmg, 0.125f, 1e-6f) ||
            !feq(K.cam_fp_lead, 0.0f, 1e-6f) ||
            !feq(K.b2_cap, 0.95f, 1e-6f)) {
            printf("  [RegGuard 240/Cam0] hyd=%.4f plant=%.4f lead=%.6f b2=%.4f\n",
                   K.hyd_scale, K.plant_dmg, K.cam_fp_lead, K.b2_cap);
            bad = 1;
        }

        g_physics_hz = 60;
        g_hyd_scale = 1.0f;
        g_breakable_scale = 1.0f;
        memset(&K, 0, sizeof(K));
        fill_shared_consts(&mem);
        if (!feq(K.cam_fp_lead, 0.025f, 1e-6f)) {
            printf("  [RegGuard 60/Cam0] lead=%.6f (want 0.025)\n", K.cam_fp_lead);
            bad = 1;
        }
    }

    /* Window scaling check at PhysicsHz=180 (N=3) */
    {
        uint32_t step = 0u;
        uint8_t ev[64], terr[0x200];
        void *obj = (void *)(uintptr_t)0x20009000u;
        g_physics_hz = 180;
        g_on[G_CORE] = 1;
        g_breakable_scale = 1.0f;
        g_event_log = 0;
        g_phys_step_ptr = &step;
        memset(g_body_dig_buckets, 0, sizeof(g_body_dig_buckets));
        memset(g_breakable_buckets, 0, sizeof(g_breakable_buckets));
        memset(ev, 0, sizeof(ev));
        memset(terr, 0, sizeof(terr));
        *(uintptr_t *)(ev + OFF_CONTEV_BODY0) = 0x10000100u;
        *(uintptr_t *)(ev + OFF_CONTEV_BODY1) = 0x10000200u;
        *(uintptr_t *)(terr + OFF_TERRAIN_BODY0) = 0x10000200u;
        *(uintptr_t *)(terr + OFF_TERRAIN_BODY1) = 0x10000300u;

        step = 0u;
        if (body_dig_allow_hook(ev, terr, 0.1f) != 1) { printf("  [Hz 180] BodyDig step0 failed\n"); bad = 1; }
        step = 1u;
        if (body_dig_allow_hook(ev, terr, 0.1f) != 0) { printf("  [Hz 180] BodyDig step1 failed\n"); bad = 1; }
        step = 2u;
        if (body_dig_allow_hook(ev, terr, 0.1f) != 0) { printf("  [Hz 180] BodyDig step2 failed\n"); bad = 1; }
        step = 3u;
        if (body_dig_allow_hook(ev, terr, 0.1f) != 1) { printf("  [Hz 180] BodyDig step3 failed\n"); bad = 1; }

        step = 10u;
        if (test_breakable_eval(obj, 3600.0f, 100.0f) < 1e17f) { printf("  [Hz 180] Breakable prime1 failed\n"); bad = 1; }
        step = 12u;
        if (!feq(test_breakable_eval(obj, 3600.0f, 100.0f), 40.0f, 1e-3f)) { printf("  [Hz 180] Breakable span2 break failed\n"); bad = 1; }
        step = 20u;
        if (test_breakable_eval(obj, 3600.0f, 100.0f) < 1e17f) { printf("  [Hz 180] Breakable prime2 failed\n"); bad = 1; }
        step = 23u;
        if (test_breakable_eval(obj, 3600.0f, 100.0f) < 1e17f) { printf("  [Hz 180] Breakable N=3 expiry failed\n"); bad = 1; }
    }

    cfg_reset_defaults();
    g_event_log = saved_evt;
    g_phys_step_ptr = saved_step_ptr;
    printf("[unit] test_physics_hz: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_hot_reload(void)
{
    int bad = 0, ab_bypassed = 0, dirty_bypass = 0, r;
    unsigned int img = 0, used = 0;
    unsigned char *base = map_exe("build/pristine_reconstructed.exe", &img);
    unsigned char *orig_img = NULL;
    Locate L;
    CaveSet C;
    HzMem mem;
    PatchTxn txn;
    PatchTopology cur_topo;
    MEMORY_BASIC_INFORMATION mbi;
    char err[512] = "";
    volatile uint32_t *saved_step_ptr = g_phys_step_ptr;

    if (!base) {
        printf("[unit] test_hot_reload: map_exe FAIL\n");
        return 1;
    }
    orig_img = (unsigned char *)malloc(img);
    if (!orig_img) {
        VirtualFree(base, 0, MEM_RELEASE);
        printf("[unit] test_hot_reload: malloc FAIL\n");
        return 1;
    }
    memcpy(orig_img, base, img);

    cfg_reset_defaults();
    memset(&L, 0, sizeof(L));
    memset(&mem, 0, sizeof(mem));
    memset(&txn, 0, sizeof(txn));
    if (!find_core(base, img, &L, err, sizeof(err)) || !find_p4(base, &L, err)) {
        printf("  [Hot] locate failed: %s\n", err);
        bad = 1;
        goto cleanup;
    }
    if (!alloc_hz_mem(base, &L, &mem)) {
        printf("  [Hot] alloc_hz_mem failed\n");
        bad = 1;
        goto cleanup;
    }
    fill_shared_consts(&mem);
    if (!emit_all_caves(&mem, &L, &C, &used) || !protect_hz_code_rx(&mem) ||
        !patch_txn_prepare(&L, &mem, &C, &txn) || !patch_txn_commit(base, &L, &txn, 0)) {
        printf("  [Hot] initial patch failed\n");
        bad = 1;
        goto cleanup;
    }
    capture_topology(&cur_topo);

    /* Restore all but the final site, then reload the same topology. */
    {
        unsigned int expected = txn.count;
        SrPatchTxn raw = hz_txn_view(&txn);
        sr_txn_restore(&raw, expected ? expected - 1u : 0u);
        hz_txn_sync(&txn, &raw);
        if (expected < 2u || txn.applied != 1u ||
            hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) != HR_REPATCHED ||
            txn.count != expected || txn.applied != expected) {
            printf("[unit] hz240 partial unload reload: %u/%u\n", txn.applied, expected);
            bad = 1;
        }
        for (unsigned int i = 0; i < txn.count; i++) {
            const SrPatchRecord *rec = &txn.recs[i];
            if (!rec->applied || memcmp(rec->addr, rec->patched, rec->len)) bad = 1;
        }
    }

    /* 1. Fast-path const update (topology unchanged) */
    mem.state->phys_step = 77u;
    g_water_drag = 2.0f;
    g_drive_torque_scale = 1.5f;
    r = hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0);
    if (r != HR_FAST_CONSTS || !feq(mem.consts->water_vec[0], 30.0f, 1e-4f) ||
        !feq(mem.consts->drive_dt, (1.0f / 240.0f) * 1.5f, 1e-6f) ||
        mem.state->phys_step != 77u ||
        !VirtualQuery(mem.code, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_EXECUTE_READ) {
        printf("  [Hot] fast const path failed (r=%d water=%.2f step=%u)\n",
               r, mem.consts->water_vec[0], mem.state->phys_step);
        bad = 1;
    }

    /* Force emission failure after the old sites are restored and code becomes RW. */
    {
        SIZE_T capacity = mem.code_cap;
        MEMORY_BASIC_INFORMATION page = { 0 };
        int previous = g_physics_hz;
        g_physics_hz = 180;
        mem.code_cap = 1;
        if (hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) != HR_FAIL ||
            txn.applied || !VirtualQuery(mem.code, &page, sizeof(page)) || page.Protect != PAGE_READWRITE ||
            !hot_toggle_ab(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) || !ab_bypassed) {
            printf("[unit] hz emission failure setup failed\n");
            bad = 1;
        }
        if (hot_toggle_ab(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) || !ab_bypassed ||
            txn.applied || memcmp(base, orig_img, img)) {
            printf("[unit] hz unsafe resume: applied=%u dirty=%d\n", txn.applied, dirty_bypass);
            bad = 1;
        }
        mem.code_cap = capacity;
        if (!hot_toggle_ab(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) || ab_bypassed || dirty_bypass ||
            !txn.applied || txn.applied != txn.count ||
            !VirtualQuery(mem.code, &page, sizeof(page)) || page.Protect != PAGE_EXECUTE_READ) {
            printf("[unit] hz rebuild retry failed\n");
            bad = 1;
        }
        g_physics_hz = previous;
        if (hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) != HR_REPATCHED) bad = 1;
    }

    /* 2. Topology repatch (180Hz + BrakeLockMaxSpeed) */
    g_physics_hz = 180;
    g_brake_lock_v = 3.0f;
    r = hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0);
    if (r != HR_REPATCHED || mem.consts->substep_n != 3u ||
        !feq(mem.consts->dt_step, 1.0f / 180.0f, 1e-6f) ||
        !feq(mem.consts->brake_lock_v2, 9.0f, 1e-4f) ||
        !VirtualQuery(mem.code, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_EXECUTE_READ ||
        txn.applied == 0u) {
        printf("  [Hot] topology repatch failed (r=%d n=%u applied=%u)\n",
               r, mem.consts->substep_n, txn.applied);
        bad = 1;
    }

    /* 3. A/B toggle OFF -> ON + live hkpWorld microsteps 2 <-> 4 sync */
    {
        uint8_t fake_world[0x400];
        int prev_micro = 0;
        memset(fake_world, 0, sizeof(fake_world));
        *(int32_t *)(fake_world + 0x3DC) = 2;
        *(float *)(fake_world + 0x3E8) = 0.5f;
        mem.state->world_ptr = (uintptr_t)fake_world;
        g_winch_win[0].action = 1;
        g_body_dig_buckets[0].slots[0].body = 1;
        g_breakable_buckets[0].slots[0].key = 1;

        if (!hot_toggle_ab(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            ab_bypassed != 1 || txn.applied != 0u || memcmp(base, orig_img, img) != 0 ||
            *(int32_t *)(fake_world + 0x3DC) != 4 || !feq(*(float *)(fake_world + 0x3E8), 0.25f, 1e-6f)) {
            printf("  [Hot] A/B OFF failed (ab=%d applied=%u micro=%d inv=%.4f)\n",
                   ab_bypassed, txn.applied, *(int32_t *)(fake_world + 0x3DC), *(float *)(fake_world + 0x3E8));
            bad = 1;
        }
        if (!hot_toggle_ab(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            ab_bypassed != 0 || txn.applied == 0u || memcmp(base, orig_img, img) == 0 ||
            *(int32_t *)(fake_world + 0x3DC) != 2 || !feq(*(float *)(fake_world + 0x3E8), 0.5f, 1e-6f)) {
            printf("  [Hot] A/B ON failed (ab=%d applied=%u micro=%d inv=%.4f)\n",
                   ab_bypassed, txn.applied, *(int32_t *)(fake_world + 0x3DC), *(float *)(fake_world + 0x3E8));
            bad = 1;
        }

        if (g_winch_win[0].action || g_body_dig_buckets[0].slots[0].body || g_breakable_buckets[0].slots[0].key)
            bad = 1;

        /* 3b. PhysicsHz=60 <-> 240 live microstep sync + corrupted/unmapped world_ptr guard */
        g_physics_hz = 60;
        r = hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0);
        if (r != HR_REPATCHED || *(int32_t *)(fake_world + 0x3DC) != 4 ||
            !feq(*(float *)(fake_world + 0x3E8), 0.25f, 1e-6f)) {
            printf("  [Hot] Hz=60 live micro sync failed (r=%d micro=%d)\n", r, *(int32_t *)(fake_world + 0x3DC));
            bad = 1;
        }
        g_physics_hz = 240;
        r = hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0);
        if (r != HR_REPATCHED || *(int32_t *)(fake_world + 0x3DC) != 2 ||
            !feq(*(float *)(fake_world + 0x3E8), 0.5f, 1e-6f)) {
            printf("  [Hot] Hz=240 live micro sync failed (r=%d micro=%d)\n", r, *(int32_t *)(fake_world + 0x3DC));
            bad = 1;
        }

        *(int32_t *)(fake_world + 0x3DC) = 7;
        *(float *)(fake_world + 0x3E8) = 0.5f;
        if (sync_live_world_microsteps(&mem, 4, 0, &prev_micro) != 0 || *(int32_t *)(fake_world + 0x3DC) != 7) {
            printf("  [Hot] corrupted microsteps value was not rejected\n");
            bad = 1;
        }
        *(int32_t *)(fake_world + 0x3DC) = 2;
        *(float *)(fake_world + 0x3E8) = 0.9f;
        if (sync_live_world_microsteps(&mem, 4, 0, &prev_micro) != 0 || *(int32_t *)(fake_world + 0x3DC) != 2) {
            printf("  [Hot] mismatched inv_microsteps was not rejected\n");
            bad = 1;
        }
        *(float *)(fake_world + 0x3E8) = NAN;
        if (sync_live_world_microsteps(&mem, 4, 0, &prev_micro) || *(int32_t *)(fake_world + 0x3DC) != 2) bad = 1;
        mem.state->world_ptr = 0x10000000ULL;
        if (sync_live_world_microsteps(&mem, 4, 0, &prev_micro) != 0) {
            printf("  [Hot] unmapped world_ptr was not rejected\n");
            bad = 1;
        }
        *(int32_t *)(fake_world + 0x3DC) = 2;
        *(float *)(fake_world + 0x3E8) = 0.5f;
        mem.state->world_ptr = (uintptr_t)fake_world;

        /* Force emission failure, then reject a P4 write after P1 succeeds. */
        HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READONLY, 0, 4096, NULL);
        unsigned char *ro = section ? MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0) : NULL;
        if (!ro) bad = 1;
        for (int stage = 0; stage < 3 && ro; stage++) {
            SIZE_T cap = mem.code_cap;
            unsigned char *site = L.s[S_P4].site;
            g_physics_hz = 180;
            if (stage == 1) L.s[S_P4].site = ro;
            else mem.code_cap = 1;
            if (stage == 2) *(float *)(fake_world + 0x3E8) = .501f;
            r = hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0);
            if (r != HR_FAIL || txn.applied || !dirty_bypass || memcmp(base, orig_img, img) ||
                (stage == 1 && (!txn.failed || txn.failed_site_idx != S_P4)) ||
                *(int32_t *)(fake_world + 0x3DC) != (stage == 2 ? 2 : 4) ||
                *(float *)(fake_world + 0x3E8) != (stage == 2 ? .501f : .25f)) {
                printf("  [Hot] failed repatch stage=%d micro=%d inv=%.4f failed=%u\n", stage,
                       *(int32_t *)(fake_world + 0x3DC), *(float *)(fake_world + 0x3E8), txn.failed);
                bad = 1;
            }
            L.s[S_P4].site = site;
            mem.code_cap = cap;
            g_physics_hz = 240;
            if (stage == 2) *(float *)(fake_world + 0x3E8) = .5f;
            if (hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) != HR_REPATCHED ||
                *(int32_t *)(fake_world + 0x3DC) != 2 || *(float *)(fake_world + 0x3E8) != .5f) bad = 1;
        }
        if (ro) UnmapViewOfFile(ro);
        if (section) CloseHandle(section);

        /* 4. Deferred topology change staged while A/B OFF -> applied on A/B ON */
        if (!hot_toggle_ab(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) || ab_bypassed != 1) {
            printf("  [Hot] A/B OFF #2 failed\n");
            bad = 1;
        }
        g_physics_hz = 120;
        r = hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0);
        if (r != HR_BYPASSED_DEFERRED || dirty_bypass != 1) {
            printf("  [Hot] deferred config stage failed (r=%d dirty=%d)\n", r, dirty_bypass);
            bad = 1;
        }
        if (!hot_toggle_ab(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            ab_bypassed != 0 || dirty_bypass != 0 || mem.consts->substep_n != 2u ||
            !VirtualQuery(mem.code, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_EXECUTE_READ ||
            txn.applied == 0u || *(int32_t *)(fake_world + 0x3DC) != 2) {
            printf("  [Hot] deferred A/B ON failed (ab=%d dirty=%d n=%u micro=%d)\n",
                   ab_bypassed, dirty_bypass, mem.consts->substep_n, *(int32_t *)(fake_world + 0x3DC));
            bad = 1;
        }

        /* 5. A/B OFF -> Enabled=0 unpatches cleanly, syncs microsteps=4, clears A/B state, blocks toggle */
        *(int32_t *)(fake_world + 0x3DC) = 2;
        *(float *)(fake_world + 0x3E8) = 0.5f;
        g_enabled = 0;
        r = hot_apply_config(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0);
        if (r != HR_REPATCHED || txn.applied != 0u || txn.count != 0u ||
            ab_bypassed != 0 || memcmp(base, orig_img, img) != 0 ||
            *(int32_t *)(fake_world + 0x3DC) != 4 || !feq(*(float *)(fake_world + 0x3E8), 0.25f, 1e-6f)) {
            printf("  [Hot] Enabled=0 unpatch/micro failed (r=%d applied=%u cnt=%u ab=%d micro=%d)\n",
                   r, txn.applied, txn.count, ab_bypassed, *(int32_t *)(fake_world + 0x3DC));
            bad = 1;
        }
        mem.state->world_ptr = 0u;
    }
    if (hot_toggle_ab(base, &L, &mem, &txn, &cur_topo, &ab_bypassed, &dirty_bypass, 0) != 0 ||
        txn.applied != 0u) {
        printf("  [Hot] hot_toggle_ab should fail when Enabled=0 (applied=%u)\n", txn.applied);
        bad = 1;
    }

cleanup:
    cfg_reset_defaults();
    g_phys_step_ptr = saved_step_ptr;
    free_hz_mem(&mem);
    VirtualFree(base, 0, MEM_RELEASE);
    free(orig_img);
    printf("[unit] test_hot_reload: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_hz_cfg_schema_roundtrip(void)
{
    int bad = 0;
    HzCfg expected = g_hz_cfg_defaults;

    /* 1. Mutate fields then reset & parse g_default_ini -> must match schema defaults exactly */
    g_physics_hz = 120;
    g_water_drag = 9.0f;
    g_on[G_WINCH] = 0;
    hz_cfg_reset_defaults();
    hz_parse_ini(g_default_ini, (DWORD)(sizeof(g_default_ini) - 1));
    hz_cfg_apply_constraints();

    if (!g_water_buoyancy_set || !g_mud_support_set || !g_wheel_water_buoy_set || !g_wheel_mud_support_set) {
        printf("  [Schema] expected *_set=1 after default INI parse\n");
        bad = 1;
    }
    expected.water_buoyancy_set = 1;
    expected.mud_support_set = 1;
    expected.wheel_water_buoy_set = 1;
    expected.wheel_mud_support_set = 1;
    if (memcmp(&g_hz_cfg, &expected, sizeof(g_hz_cfg)) != 0) {
        printf("  [Schema] default INI roundtrip mismatch\n");
        bad = 1;
    }

    /* 2. Out-of-range rejection + ignored old names + follow propagation */
    {
        static const char custom[] =
            "PhysicsHz=144\r\n"
            "DriveTorque=99.0\r\n"
            "DriveTorqueScale=3.0\r\nDriveOverspeedScale=4.0\r\nWinchReelSpeedScale=2.0\r\n"
            "WaterDrag=2.50\r\n"
            "MudDrag=0.10\r\n";
        hz_cfg_reset_defaults();
        hz_parse_ini(custom, (DWORD)(sizeof(custom) - 1));
        hz_cfg_apply_constraints();
        if (g_physics_hz != 240 || !feq(g_drive_torque_scale, 1.0f, 1e-6f)) {
            printf("  [Schema] out-of-range values were not rejected\n");
            bad = 1;
        }
        if (!feq(g_drive_overspeed_scale, 2.00f, 1e-4f) ||
            !feq(g_winch_reel_max_speed, 1.30f, 1e-4f) ||
            !feq(g_water_buoyancy, 2.50f, 1e-4f) ||
            !feq(g_mud_support, 0.20f, 1e-4f)) {
            printf("  [Schema] obsolete key/follow failed (reel=%.2f buoy=%.2f msup=%.2f)\n",
                   g_winch_reel_max_speed, g_water_buoyancy, g_mud_support);
            bad = 1;
        }
    }

    /* 3. Clean reset restores exact g_hz_cfg_defaults */
    hz_cfg_reset_defaults();
    if (memcmp(&g_hz_cfg, &g_hz_cfg_defaults, sizeof(g_hz_cfg)) != 0) {
        printf("  [Schema] reset_defaults did not restore exact defaults\n");
        bad = 1;
    }
    printf("[unit] test_hz_cfg_schema_roundtrip: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_hooks_runtime_invariants(void)
{
    static const int hz_list[6] = { 60, 120, 180, 240, 300, 360 };
    static const float brk_xs[5] = { 0.10f, 0.25f, 0.50f, 0.80f, 0.99f };
    static SharedConsts K;
    static RuntimeState S;
    HzMem mem = { NULL, NULL, &K, &S, 0, 0 };
    volatile uint32_t *saved_step_ptr = g_phys_step_ptr;
    int bad = 0, hi, xi, step_i, vec_i;
    uint32_t nan_bits = 0x7FC00000u, inf_bits = 0x7F800000u;
    float nan_v, inf_v;

    memcpy(&nan_v, &nan_bits, 4);
    memcpy(&inf_v, &inf_bits, 4);
    cfg_reset_defaults();
    g_hook_inflight = 0;

    /* 1. brake_pow_hook edge guards across 60..360Hz */
    for (hi = 0; hi < 6; hi++) {
        int n = hz_list[hi] / 60;
        float prev = 0.0f;
        g_physics_hz = hz_list[hi];
        fill_shared_consts(&mem);

        if (!feq(brake_pow_hook(0.0f), 0.0f, 1e-6f) || !feq(brake_pow_hook(-0.5f), 0.0f, 1e-6f) ||
            !feq(brake_pow_hook(nan_v), 0.0f, 1e-6f) || !feq(brake_pow_hook(inf_v), 0.0f, 1e-6f) ||
            !feq(brake_pow_hook(1.0f), 1.0f, 1e-6f) || !feq(brake_pow_hook(1.5f), 1.5f, 1e-6f)) {
            printf("  [HooksInv Hz=%d] brake_pow edge guard failed\n", hz_list[hi]);
            bad = 1;
        }
        for (xi = 0; xi < 5; xi++) {
            float y = brake_pow_hook(brk_xs[xi]);
            if (!(y > prev && y <= 1.0f) || !feq(powf(y, (float)n), brk_xs[xi], 1e-4f)) {
                printf("  [HooksInv Hz=%d] brake_pow(%.2f)=%.6f ^%d=%.6f\n",
                       hz_list[hi], brk_xs[xi], y, n, powf(y, (float)n));
                bad = 1;
            }
            prev = y;
        }
    }

    /* 2. cam_fp_smooth_hook multi-Hz ZOH equivalence: N substeps of step(0 -> target) converges to 0.5*target */
    for (hi = 0; hi < 6; hi++) {
        int n = hz_list[hi] / 60;
        uint8_t a1[0x300], sp[0x80];
        const float target[3] = { 10.0f, -20.0f, 30.0f };
        float *cur_pos = (float *)(sp + OFF_CAM_SP_POS);
        float *cur_tgt = (float *)(sp + OFF_CAM_SP_TGT);
        float *cur_up = (float *)(sp + OFF_CAM_SP_UP);
        float *st_pos = (float *)(a1 + OFF_CAM_ST_POS);
        float *st_tgt = (float *)(a1 + OFF_CAM_ST_TGT);
        float *st_up = (float *)(a1 + OFF_CAM_ST_UP);

        g_physics_hz = hz_list[hi];
        fill_shared_consts(&mem);
        memset(a1, 0, sizeof(a1));
        memset(sp, 0, sizeof(sp));
        for (vec_i = 0; vec_i < 3; vec_i++) {
            cur_pos[vec_i] = target[vec_i];
            cur_tgt[vec_i] = target[vec_i] * 0.5f;
            cur_up[vec_i] = (vec_i == 1) ? 1.0f : 0.0f;
        }
        for (step_i = 0; step_i < n; step_i++) {
            cam_fp_smooth_hook(a1, sp);
        }
        for (vec_i = 0; vec_i < 3; vec_i++) {
            if (!feq(st_pos[vec_i], target[vec_i] * 0.5f, 1e-4f) ||
                !feq(st_tgt[vec_i], target[vec_i] * 0.25f, 1e-4f) ||
                !feq(st_up[vec_i], (vec_i == 1) ? 0.5f : 0.0f, 1e-4f)) {
                printf("  [HooksInv Hz=%d] cam_fp step parity failed at [%d]\n", hz_list[hi], vec_i);
                bad = 1;
            }
        }
        /* Steady-state fixed point preservation */
        for (vec_i = 0; vec_i < 3; vec_i++) {
            st_pos[vec_i] = cur_pos[vec_i];
            st_tgt[vec_i] = cur_tgt[vec_i];
            st_up[vec_i] = cur_up[vec_i];
        }
        cam_fp_smooth_hook(a1, sp);
        for (vec_i = 0; vec_i < 3; vec_i++) {
            if (!feq(st_pos[vec_i], cur_pos[vec_i], 1e-5f) || !feq(st_tgt[vec_i], cur_tgt[vec_i], 1e-5f) ||
                !feq(st_up[vec_i], cur_up[vec_i], 1e-5f)) {
                printf("  [HooksInv Hz=%d] cam_fp steady-state drift at [%d]\n", hz_list[hi], vec_i);
                bad = 1;
            }
        }
    }

    if (g_hook_inflight != 0) {
        printf("  [HooksInv] g_hook_inflight leaked (%ld)\n", (long)g_hook_inflight);
        bad = 1;
    }

    cfg_reset_defaults();
    g_phys_step_ptr = saved_step_ptr;
    printf("[unit] test_hooks_runtime_invariants: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
