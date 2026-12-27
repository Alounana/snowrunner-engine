static float test_breakable_eval(void *data, float sq, float threshold)
{
    return breakable_eval_hook(data, sq, threshold, 0);
}

static int test_body_dig(void)
{
    int bad = 0;
    uint32_t step = 0;
    uint8_t ev[64], terr[0x200];
    int saved_evt = g_event_log;

    memset(g_body_dig_buckets, 0, sizeof(g_body_dig_buckets));
    memset(ev, 0, sizeof(ev));
    memset(terr, 0, sizeof(terr));
    *(uintptr_t *)(ev + OFF_CONTEV_BODY0) = 0x10000100u;
    *(uintptr_t *)(ev + OFF_CONTEV_BODY1) = 0x10000200u;
    *(uintptr_t *)(terr + OFF_TERRAIN_BODY0) = 0x10000200u;
    *(uintptr_t *)(terr + OFF_TERRAIN_BODY1) = 0x10000300u;

    g_event_log = 0;
    g_body_dig_impact_bypass = 2.0f;
    g_phys_step_ptr = &step;

    hz_reset_hook_hits();
    step = 0u;
    if (body_dig_allow_hook(ev, terr, 0.1f) != 1) { printf("  [BodyDig] step0 quiet failed\n"); bad = 1; }
    step = 1u;
    if (body_dig_allow_hook(ev, terr, 0.1f) != 0) { printf("  [BodyDig] step1 quiet failed\n"); bad = 1; }
    step = 4u;
    if (body_dig_allow_hook(ev, terr, 5.0f) != 1) { printf("  [BodyDig] step4 bypass 1st failed\n"); bad = 1; }
    if (body_dig_allow_hook(ev, terr, 5.0f) != 1) { printf("  [BodyDig] step4 bypass 2nd contact failed\n"); bad = 1; }
    step = 5u;
    if (body_dig_allow_hook(ev, terr, 5.0f) != 0) { printf("  [BodyDig] step5 cooldown failed\n"); bad = 1; }
    step = 8u;
    if (body_dig_allow_hook(ev, terr, 5.0f) != 1) { printf("  [BodyDig] step8 next 60Hz tick failed\n"); bad = 1; }

    if (g_dig_outcomes[DIG_REGULAR].hits != 4 || g_dig_outcomes[DIG_LIMIT].hits != 1 ||
        g_dig_outcomes[DIG_COOLDOWN].hits != 1) bad = 1;
    memset(g_body_dig_buckets, 0, sizeof(g_body_dig_buckets));
    step = 9u;
    for (unsigned i = 0; i <= BODY_DIG_WAYS; ++i) {
        *(uintptr_t *)(ev + OFF_CONTEV_BODY0) = 0x10000100u + i * 0x40000u;
        if (body_dig_allow_hook(ev, terr, 5.0f) != (i < BODY_DIG_WAYS)) bad = 1;
    }
    *(uintptr_t *)(ev + OFF_CONTEV_BODY0) = 0x10000100u;
    if (!body_dig_allow_hook(ev, terr, 5.0f)) bad = 1;
    step++;
    if (body_dig_allow_hook(ev, terr, 5.0f) || g_dig_outcomes[DIG_FULL].hits != 1 ||
        g_dig_outcomes[DIG_IMPACT].hits != BODY_DIG_WAYS + 1) bad = 1;
    uint32_t elapsed = 0;
    for (unsigned hz = 60; hz <= 360; hz += 60) {
        hz_account_steps(elapsed, hz);
        elapsed += hz;
    }
    hz_account_steps(elapsed, 360);
    if (g_sim_ticks != 6 * 3600) bad = 1;
    hz_reset_hook_hits();
    g_phys_step_ptr = NULL;
    g_event_log = saved_evt;
    printf("[unit] test_body_dig: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_ice_observe(void)
{
    IceLoadBucket b = { 0 };
    IceLoad a = { 1, 2, 3, 4, 5, 10, 60, 100 };
    float sum;
    int bad = ice_load_pair(&b, a, &sum);
    ++a.step;
    bad |= !ice_load_pair(&b, a, &sum) || sum != 120 || a.threshold != 100;
    a.step += 2;
    bad |= ice_load_pair(&b, a, &sum);
    ++a.step;
    ++a.plant;
    bad |= ice_load_pair(&b, a, &sum);
    ++a.step;
    ++a.ci;
    bad |= ice_load_pair(&b, a, &sum);
    int solo = ice_solo, core = g_on[G_CORE], br = g_on[G_BREAKABLE], diag = g_ice_diagnostic, hz = g_physics_hz;
    ice_solo = g_on[G_CORE] = 1;
    g_on[G_BREAKABLE] = 0;
    g_ice_diagnostic = 2;
    g_physics_hz = 120;
    bad |= !site_is_enabled(S_BREAKABLE) || site_is_enabled(S_PLANT_CHECK) || site_is_enabled(S_PLANT_DMG);
    g_physics_hz = 60;
    bad |= site_is_enabled(S_BREAKABLE);
    g_physics_hz = 120;
    ice_solo = 0;
    bad |= site_is_enabled(S_BREAKABLE);
    ice_solo = solo;
    g_on[G_CORE] = core;
    g_on[G_BREAKABLE] = br;
    g_ice_diagnostic = diag;
    g_physics_hz = hz;
    return bad;
}

static int test_breakable(void)
{
    int bad = test_ice_observe();
    uint32_t step = 100u;
    int saved_core = g_on[G_CORE];
    float saved_scale = g_breakable_scale;
    void *dummy = (void *)(uintptr_t)0x20001000u;
    void *wrap_obj = (void *)(uintptr_t)0x20002000u;
    float r;
    unsigned int i;

    memset(g_breakable_buckets, 0, sizeof(g_breakable_buckets));
    g_on[G_CORE] = 1;
    g_breakable_scale = 1.00f;
    g_phys_step_ptr = &step;

    /* Invalid / non-positive raw_thresh passes through unchanged */
    if (!feq(test_breakable_eval(dummy, 3600.0f, 0.0f), 0.0f, 1e-6f)) {
        printf("  [Breakable] zero raw_thresh failed\n"); bad = 1;
    }
    if (!feq(test_breakable_eval(dummy, 3600.0f, -5.0f), -5.0f, 1e-6f)) {
        printf("  [Breakable] negative raw_thresh failed\n"); bad = 1;
    }
    if (!isnan(test_breakable_eval(dummy, 3600.0f, (float)NAN))) {
        printf("  [Breakable] NaN raw_thresh failed\n"); bad = 1;
    }

    r = test_breakable_eval(dummy, 1e-10f, 100.0f);
    if (r < 1e17f) { printf("  [Breakable] quiet fast-path failed (%.3e)\n", r); bad = 1; }

    r = test_breakable_eval(dummy, 3600.0f, 100.0f);
    if (r < 1e17f) { printf("  [Breakable] first hit non-break failed (%.3e)\n", r); bad = 1; }

    /* Non-positive / NaN / tiny step_imp_sq while bucket is warm must not break or corrupt prev_sum */
    step = 101u;
    if (test_breakable_eval(dummy, 0.0f, 100.0f) < 1e17f) {
        printf("  [Breakable] warm zero imp failed\n"); bad = 1;
    }
    if (test_breakable_eval(dummy, -10.0f, 100.0f) < 1e17f) {
        printf("  [Breakable] warm negative imp failed\n"); bad = 1;
    }
    if (test_breakable_eval(dummy, (float)NAN, 100.0f) < 1e17f) {
        printf("  [Breakable] warm NaN imp failed\n"); bad = 1;
    }
    if (test_breakable_eval(dummy, 1e-10f, 100.0f) < 1e17f) {
        printf("  [Breakable] warm tiny imp failed\n"); bad = 1;
    }

    r = test_breakable_eval(dummy, 3600.0f, 100.0f);
    if (!feq(r, 40.0f, 1e-3f)) { printf("  [Breakable] accumulated break rem failed (%.3f)\n", r); bad = 1; }

    /* Breaking must clear the slot even within the 4-substep window */
    step = 102u;
    r = test_breakable_eval(dummy, 3600.0f, 100.0f);
    if (r < 1e17f) { printf("  [Breakable] post-break slot clear failed (%.3e)\n", r); bad = 1; }

    /* Exact 3-substep span (200 -> 203) still accumulates */
    step = 200u;
    r = test_breakable_eval(dummy, 1600.0f, 100.0f); /* 40.0f */
    if (r < 1e17f) { printf("  [Breakable] span3 prime failed (%.3e)\n", r); bad = 1; }
    step = 203u;
    r = test_breakable_eval(dummy, 4900.0f, 100.0f); /* 40 + 70 = 110 > 100 -> rem = 60 */
    if (!feq(r, 60.0f, 1e-3f)) { printf("  [Breakable] span3 break rem failed (%.3f)\n", r); bad = 1; }

    step = 210u;
    r = test_breakable_eval(dummy, 3600.0f, 100.0f);
    if (r < 1e17f) { printf("  [Breakable] window prime failed (%.3e)\n", r); bad = 1; }

    step = 214u; /* >= 4 substeps later: previous impulse must expire */
    r = test_breakable_eval(dummy, 3600.0f, 100.0f);
    if (r < 1e17f) { printf("  [Breakable] 4-substep window expiry failed (%.3e)\n", r); bad = 1; }

    /* Same-step second contact still accumulates against eff_thresh */
    r = test_breakable_eval(dummy, 3600.0f, 100.0f);
    if (!feq(r, 40.0f, 1e-3f)) { printf("  [Breakable] same-step break rem failed (%.3f)\n", r); bad = 1; }

    /* Cap clamping: j_step = 100.1f > eff_thresh = 100.0f -> rem clamped to j_step * 0.999f = 99.9999f */
    step = 220u;
    r = test_breakable_eval(dummy, 10020.01f, 100.0f);
    if (!(r < 100.0f && feq(r, 100.1f * 0.999f, 1e-3f))) {
        printf("  [Breakable] 0.999*j_step cap clamping failed (%.6f)\n", r); bad = 1;
    }

    /* Single huge hit: rem clamped to eff_thresh (100.0f < 200.0f * 0.999f) */
    step = 225u;
    r = test_breakable_eval(dummy, 40000.0f, 100.0f);
    if (!feq(r, 100.0f, 1e-3f)) { printf("  [Breakable] single-step break rem failed (%.3f)\n", r); bad = 1; }

    /* uint32_t cur_step wraparound: 0xFFFFFFFEu -> 0u accumulates, 0xFFFFFFFEu -> 2u expires */
    step = 0xFFFFFFFEu;
    if (test_breakable_eval(wrap_obj, 3600.0f, 100.0f) < 1e17f) {
        printf("  [Breakable] wrap prime failed\n"); bad = 1;
    }
    step = 0u;
    r = test_breakable_eval(wrap_obj, 3600.0f, 100.0f);
    if (!feq(r, 40.0f, 1e-3f)) { printf("  [Breakable] wrap accumulate failed (%.3f)\n", r); bad = 1; }
    step = 0xFFFFFFFEu;
    if (test_breakable_eval(wrap_obj, 3600.0f, 100.0f) < 1e17f) {
        printf("  [Breakable] wrap2 prime failed\n"); bad = 1;
    }
    step = 2u;
    if (test_breakable_eval(wrap_obj, 3600.0f, 100.0f) < 1e17f) {
        printf("  [Breakable] wrap expiry failed\n"); bad = 1;
    }

    /* Nine colliding keys must retain their first impulse across steps. */
    memset(g_breakable_buckets, 0, sizeof(g_breakable_buckets));
    for (step = 297u; step <= 298u; ++step) {
        for (i = 0; i < 9u; ++i) {
            void *k = (void *)(uintptr_t)(0x30000000u + (uintptr_t)i * 0x40000u);
            r = test_breakable_eval(k, 3600.f, 100.f);
            if (step == 298u && !feq(r, 40.f, 1e-3f)) bad = 1;
        }
    }

    /* One more key than the bucket capacity evicts slot zero. */
    memset(g_breakable_buckets, 0, sizeof(g_breakable_buckets));
    step = 300u;
    for (i = 0; i <= BREAKABLE_WAYS; i++) {
        void *k = (void *)(uintptr_t)(0x30000000u + (uintptr_t)i * 0x40000u);
        if (test_breakable_eval(k, 3600.0f, 100.0f) < 1e17f) {
            printf("  [Breakable] bucket fill failed at %u\n", i); bad = 1;
        }
    }
    step = 301u;
    /* Key 0 was evicted by the last key -> must not break on 3600 */
    if (test_breakable_eval((void *)(uintptr_t)0x30000000u, 3600.0f, 100.0f) < 1e17f) {
        printf("  [Breakable] bucket eviction check failed\n"); bad = 1;
    }
    /* Key 2 is still resident -> must break with rem = 40 */
    r = test_breakable_eval((void *)(uintptr_t)(0x30000000u + 2u * 0x40000u), 3600.0f, 100.0f);
    if (!feq(r, 40.0f, 1e-3f)) { printf("  [Breakable] bucket survivor failed (%.3f)\n", r); bad = 1; }

    /* Non-default g_breakable_scale (2.00 -> eff_thresh = 200.0f) */
    g_breakable_scale = 2.00f;
    step = 400u;
    if (test_breakable_eval(dummy, 10000.0f, 100.0f) < 1e17f) {
        printf("  [Breakable] scaled non-break failed\n"); bad = 1;
    }
    step = 401u;
    r = test_breakable_eval(dummy, 22500.0f, 100.0f); /* 100 + 150 = 250 > 200 -> rem = 100 */
    if (!feq(r, 100.0f, 1e-3f)) { printf("  [Breakable] scaled break rem failed (%.3f)\n", r); bad = 1; }
    g_breakable_scale = 1.00f;

    /* G_CORE disabled & NULL g_phys_step_ptr fallbacks return eff_thresh directly */
    g_on[G_CORE] = 0;
    r = test_breakable_eval(dummy, 3600.0f, 100.0f);
    if (!feq(r, 100.0f, 1e-3f)) { printf("  [Breakable] core-off fallback failed (%.3f)\n", r); bad = 1; }

    g_on[G_CORE] = 1;
    g_phys_step_ptr = NULL;
    r = test_breakable_eval(dummy, 3600.0f, 100.0f);
    if (!feq(r, 100.0f, 1e-3f)) { printf("  [Breakable] null step ptr fallback failed (%.3f)\n", r); bad = 1; }

    memset(g_breakable_buckets, 0, sizeof(g_breakable_buckets));
    g_on[G_CORE] = saved_core;
    g_breakable_scale = saved_scale;
    printf("[unit] test_breakable: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_winch_reel(void)
{
    int bad = 0;
    uint32_t step = 0xFFFFFFFEu;
    uint8_t act[0x90], step_info[16];
    float saved_vmax = g_winch_reel_max_speed;
    float r0, r1, r2, r_over = 0.0f, r_cut = 0.0f, r_rec = 0.0f;
    int k;

    memset(g_winch_win, 0, sizeof(g_winch_win));
    memset(act, 0, sizeof(act));
    memset(step_info, 0, sizeof(step_info));
    *(float *)(act + OFF_PULL_CUR_STRENGTH) = 1.0f;
    *(float *)(act + OFF_PULL_MAX_STRENGTH) = 10.0f;
    *(float *)(step_info + OFF_STEPINFO_DT) = 1.0f / 240.0f;

    g_winch_reel_max_speed = 2.0f;
    g_phys_step_ptr = &step;

    /* 1. Fresh start: stale delta spike must be ignored (no instant zero cut). */
    r0 = winch_reel_hook(act, step_info, 0.50f);
    *(float *)(act + OFF_PULL_CUR_STRENGTH) = r0;
    if (!(r0 > 1.0f && isfinite(r0))) { printf("  [Winch] fresh-start spike leaked (%.4f)\n", r0); bad = 1; }

    /* 2. Slow pull across 0xFFFFFFFF -> 0 wraparound ramps strength smoothly up. */
    step = 0u;
    r1 = winch_reel_hook(act, step_info, 0.001f);
    *(float *)(act + OFF_PULL_CUR_STRENGTH) = r1;
    step = 1u;
    r2 = winch_reel_hook(act, step_info, 0.001f);
    *(float *)(act + OFF_PULL_CUR_STRENGTH) = r2;
    if (!(r1 > r0 && isfinite(r1))) { printf("  [Winch] wraparound slow pull failed (%.4f <= %.4f)\n", r1, r0); bad = 1; }
    if (!(r2 > r1 && isfinite(r2))) { printf("  [Winch] slow pull ramp failed (%.4f <= %.4f)\n", r2, r1); bad = 1; }

    /* 3. Mild overspeed (2.4 m/s > 2.0 m/s): smoothly trims down WITHOUT hard zeroing. */
    for (k = 0; k < 4; k++) {
        step = (uint32_t)(2 + k);
        r_over = winch_reel_hook(act, step_info, 0.010f);
        *(float *)(act + OFF_PULL_CUR_STRENGTH) = r_over;
    }
    if (!(r_over > 0.1f && r_over < r2)) {
        printf("  [Winch] mild overspeed expected smooth backoff in (0.1, %.4f), got %.4f\n", r2, r_over);
        bad = 1;
    }

    /* 4. Severe overspeed (4.0 m/s) trims to 0, then resumes from preserved k_base once slowed. */
    for (k = 0; k < 4; k++) {
        step = (uint32_t)(6 + k);
        r_cut = winch_reel_hook(act, step_info, 0.016667f);
        *(float *)(act + OFF_PULL_CUR_STRENGTH) = r_cut;
    }
    for (k = 0; k < 4; k++) {
        step = (uint32_t)(10 + k);
        r_rec = winch_reel_hook(act, step_info, 0.0f);
        *(float *)(act + OFF_PULL_CUR_STRENGTH) = r_rec;
    }
    if (!feq(r_cut, 0.0f, 1e-4f)) { printf("  [Winch] severe overspeed trim failed (%.4f)\n", r_cut); bad = 1; }
    if (!(r_rec > 0.5f && isfinite(r_rec))) { printf("  [Winch] recovery from k_base failed (%.4f)\n", r_rec); bad = 1; }

    int old_hz = g_physics_hz, old_core = g_on[G_CORE];
    g_on[G_CORE] = 1;
    g_phys_step_ptr = &step;
    for (int hz = 60; hz <= 360; hz += 60) {
        g_physics_hz = hz;
        *(float *)(step_info + OFF_STEPINFO_DT) = 1.f / hz;
        float end[3], speed[] = { .5f, 2.4f, 4.f };
        for (int j = 0; j < 3; ++j) {
            memset(g_winch_win, 0, sizeof(g_winch_win));
            float force = 1.f;
            for (int i = 0; i < hz/2; ++i) {
                step = 0xfffffffeu + (uint32_t)i;
                *(float *)(act + OFF_PULL_CUR_STRENGTH) = force;
                force = winch_reel_hook(act, step_info, speed[j] / hz);
            }
            end[j] = force;
            step += 10;
            *(float *)(act + OFF_PULL_CUR_STRENGTH) = 1.f;
            if (!(winch_reel_hook(act, step_info, 1.f) > 1.f)) bad = 1;
        }
        if (!(end[0] > 1.f && end[1] > 0.f && end[1] < 1.f && end[2] == 0.f)) bad = 1;
    }
    g_phys_step_ptr = NULL;
    g_on[G_CORE] = old_core;
    g_physics_hz = old_hz;
    g_winch_reel_max_speed = saved_vmax;
    printf("[unit] test_winch_reel: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

typedef struct {
    float old[4];
    float jac_r;
    float du[4];
    float dv[4];
    float dw[4];
} FricTestState;

typedef void (*fric_test_fn_t)(FricTestState *st, const float *in_vec, float *old_ptr, const char *jac_base);

static unsigned char *eb(unsigned char *p, unsigned char b) { *p++ = b; return p; }

static unsigned char *emit_load_bcast(unsigned char *c, unsigned int reg, unsigned char off)
{
    if (reg >= 8u) {
        c = eb(c, 0xF3); c = eb(c, 0x44); c = eb(c, 0x0F); c = eb(c, 0x10);
        c = eb(c, (unsigned char)(0x42u | ((reg & 7u) << 3))); c = eb(c, off);
        c = eb(c, 0x45); c = eb(c, 0x0F); c = eb(c, 0xC6);
        c = eb(c, (unsigned char)(0xC0u | ((reg & 7u) << 3) | (reg & 7u))); c = eb(c, 0x00);
    } else {
        c = eb(c, 0xF3); c = eb(c, 0x0F); c = eb(c, 0x10);
        c = eb(c, (unsigned char)(0x42u | (reg << 3))); c = eb(c, off);
        c = eb(c, 0x0F); c = eb(c, 0xC6);
        c = eb(c, (unsigned char)(0xC0u | (reg << 3) | reg)); c = eb(c, 0x00);
    }
    return c;
}

static unsigned char *emit_save_vec_r12(unsigned char *c, unsigned int reg, uint32_t disp)
{
    c = eb(c, (reg >= 8u) ? 0x45 : 0x41);
    c = eb(c, 0x0F); c = eb(c, 0x11);
    c = eb(c, (unsigned char)(0x84u | ((reg & 7u) << 3)));
    c = eb(c, 0x24);
    memcpy(c, &disp, 4);
    return c + 4;
}

static fric_test_fn_t build_fric_2d_test(unsigned char *buf, unsigned int reg_u, unsigned int reg_v,
                                         unsigned int reg_r, int ptr_is_rax)
{
    unsigned char *c = buf, *p_emit, *stick_tgt, *merge_tgt;
    const unsigned char *c_end = buf + 512;
    uint16_t cid = ptr_is_rax ? CAVE_FRIC_2D_546_RAX : ((reg_u == 5u) ? CAVE_FRIC_2D_564_RDI : CAVE_FRIC_2D_674_RDI);
    int err = 0;
    /* push rbx; push rdi; push r12; sub rsp,0x20; movaps [rsp],xmm6; movaps [rsp+0x10],xmm7 */
    c = eb(c, 0x53); c = eb(c, 0x57); c = eb(c, 0x41); c = eb(c, 0x54);
    c = eb(c, 0x48); c = eb(c, 0x83); c = eb(c, 0xEC); c = eb(c, 0x20);
    c = eb(c, 0x0F); c = eb(c, 0x29); c = eb(c, 0x34); c = eb(c, 0x24);
    c = eb(c, 0x0F); c = eb(c, 0x29); c = eb(c, 0x7C); c = eb(c, 0x24); c = eb(c, 0x10);
    /* mov r12, rcx; mov rax/rdi, r8 */
    c = eb(c, 0x49); c = eb(c, 0x89); c = eb(c, 0xCC);
    if (ptr_is_rax) { c = eb(c, 0x4C); c = eb(c, 0x89); c = eb(c, 0xC0); }
    else            { c = eb(c, 0x4C); c = eb(c, 0x89); c = eb(c, 0xC7); }
    c = emit_load_bcast(c, reg_u, 0);
    c = emit_load_bcast(c, reg_v, 4);
    c = emit_load_bcast(c, reg_r, 12);

    p_emit = c;
    emit_cave(&c, c_end, cid, NULL, p_emit, p_emit, &err);
    stick_tgt = c;
    c = eb(c, 0xC7); c = eb(c, ptr_is_rax ? 0x40 : 0x47); c = eb(c, 0x08);
    c = eb(c, 0x00); c = eb(c, 0x00); c = eb(c, 0x80); c = eb(c, 0x3F); /* mov dword [ptr+8],1.0f */
    merge_tgt = c;
    c = emit_save_vec_r12(c, reg_u, (uint32_t)offsetof(FricTestState, du));
    c = emit_save_vec_r12(c, reg_v, (uint32_t)offsetof(FricTestState, dv));
    /* movaps xmm6,[rsp]; movaps xmm7,[rsp+0x10]; add rsp,0x20; pop r12; pop rdi; pop rbx; ret */
    c = eb(c, 0x0F); c = eb(c, 0x28); c = eb(c, 0x34); c = eb(c, 0x24);
    c = eb(c, 0x0F); c = eb(c, 0x28); c = eb(c, 0x7C); c = eb(c, 0x24); c = eb(c, 0x10);
    c = eb(c, 0x48); c = eb(c, 0x83); c = eb(c, 0xC4); c = eb(c, 0x20);
    c = eb(c, 0x41); c = eb(c, 0x5C); c = eb(c, 0x5F); c = eb(c, 0x5B); c = eb(c, 0xC3);

    {
        unsigned char *p2 = p_emit;
        emit_cave(&p2, c_end, cid, NULL, stick_tgt, merge_tgt, &err);
    }
    FlushInstructionCache(GetCurrentProcess(), buf, (SIZE_T)(c - buf));
    return (fric_test_fn_t)(void *)buf;
}

static fric_test_fn_t build_fric_3d_test(unsigned char *buf, unsigned int reg_u)
{
    unsigned char *c = buf, *p_emit, *stick_tgt, *merge_tgt;
    const unsigned char *c_end = buf + 512;
    uint16_t cid = (reg_u == 5u) ? CAVE_FRIC_3D_5 : CAVE_FRIC_3D_6;
    int err = 0;
    c = eb(c, 0x53); c = eb(c, 0x57); c = eb(c, 0x41); c = eb(c, 0x54);
    c = eb(c, 0x48); c = eb(c, 0x83); c = eb(c, 0xEC); c = eb(c, 0x30);
    c = eb(c, 0x0F); c = eb(c, 0x29); c = eb(c, 0x34); c = eb(c, 0x24);
    c = eb(c, 0x0F); c = eb(c, 0x29); c = eb(c, 0x7C); c = eb(c, 0x24); c = eb(c, 0x10);
    c = eb(c, 0x44); c = eb(c, 0x0F); c = eb(c, 0x29); c = eb(c, 0x44); c = eb(c, 0x24); c = eb(c, 0x20);
    /* mov r12, rcx; mov rdi, r8; mov rbx, r9 */
    c = eb(c, 0x49); c = eb(c, 0x89); c = eb(c, 0xCC);
    c = eb(c, 0x4C); c = eb(c, 0x89); c = eb(c, 0xC7);
    c = eb(c, 0x4C); c = eb(c, 0x89); c = eb(c, 0xCB);
    c = emit_load_bcast(c, reg_u, 0);
    c = emit_load_bcast(c, 7, 4);
    c = emit_load_bcast(c, 8, 8);
    c = emit_load_bcast(c, 4, 12);

    p_emit = c;
    emit_cave(&c, c_end, cid, NULL, p_emit, p_emit, &err);
    stick_tgt = c;
    c = eb(c, 0xC7); c = eb(c, 0x47); c = eb(c, 0x0C);
    c = eb(c, 0x00); c = eb(c, 0x00); c = eb(c, 0x80); c = eb(c, 0x3F); /* mov dword [rdi+0x0C],1.0f */
    merge_tgt = c;
    c = emit_save_vec_r12(c, reg_u, (uint32_t)offsetof(FricTestState, du));
    c = emit_save_vec_r12(c, 7, (uint32_t)offsetof(FricTestState, dv));
    c = emit_save_vec_r12(c, 8, (uint32_t)offsetof(FricTestState, dw));
    c = eb(c, 0x0F); c = eb(c, 0x28); c = eb(c, 0x34); c = eb(c, 0x24);
    c = eb(c, 0x0F); c = eb(c, 0x28); c = eb(c, 0x7C); c = eb(c, 0x24); c = eb(c, 0x10);
    c = eb(c, 0x44); c = eb(c, 0x0F); c = eb(c, 0x28); c = eb(c, 0x44); c = eb(c, 0x24); c = eb(c, 0x20);
    c = eb(c, 0x48); c = eb(c, 0x83); c = eb(c, 0xC4); c = eb(c, 0x30);
    c = eb(c, 0x41); c = eb(c, 0x5C); c = eb(c, 0x5F); c = eb(c, 0x5B); c = eb(c, 0xC3);

    {
        unsigned char *p2 = p_emit;
        emit_cave(&p2, c_end, cid, NULL, stick_tgt, merge_tgt, &err);
    }
    FlushInstructionCache(GetCurrentProcess(), buf, (SIZE_T)(c - buf));
    return (fric_test_fn_t)(void *)buf;
}

static int check_lanes4(const float *v, float want, float eps)
{
    int i;
    for (i = 0; i < 4; i++) {
        if (!feq(v[i], want, eps)) return 0;
    }
    return 1;
}

static int test_fric_accum(void)
{
    int bad = 0, ci;
    unsigned char *page = (unsigned char *)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    struct { unsigned int u, v, r; int rax; } cfg2d[3] = {
        { 5, 6, 4, 0 }, /* FRIC_2d_s1 / FRIC_2d_s2 */
        { 6, 7, 4, 0 }, /* FRIC_2d_s3 */
        { 5, 4, 6, 1 }  /* FRIC_roll */
    };
    unsigned int cfg3d[2] = { 5, 6 };

    if (!page) { printf("[unit] test_fric_accum: VirtualAlloc FAIL\n"); return 1; }

    /* Test all 3 2D variants across sticking, saturating+rotation, R=0, NaN */
    for (ci = 0; ci < 3; ci++) {
        fric_test_fn_t fn = build_fric_2d_test(page + ci * 512, cfg2d[ci].u, cfg2d[ci].v, cfg2d[ci].r, cfg2d[ci].rax);
        FricTestState st;
        float in_v[4];

        /* 1. Two-iteration sticking */
        memset(&st, 0, sizeof(st));
        in_v[0] = 3.0f; in_v[1] = 4.0f; in_v[2] = 0.0f; in_v[3] = 10.0f;
        fn(&st, in_v, st.old, NULL);
        if (!feq(st.old[2], 1.0f, 1e-5f) || !check_lanes4(st.du, 3.0f, 1e-5f) || !check_lanes4(st.dv, 4.0f, 1e-5f)) {
            printf("  [Fric2D #%d] iter1 stick failed stk=%.4f du=(%.3f,%.3f,%.3f,%.3f) dv=(%.3f,%.3f,%.3f,%.3f)\n",
                   ci, st.old[2], st.du[0], st.du[1], st.du[2], st.du[3], st.dv[0], st.dv[1], st.dv[2], st.dv[3]);
            bad = 1;
        }
        st.old[0] += st.du[0]; st.old[1] += st.dv[0];
        in_v[0] = 1.0f; in_v[1] = 1.0f;
        fn(&st, in_v, st.old, NULL);
        if (!feq(st.old[2], 1.0f, 1e-5f) || !check_lanes4(st.du, 1.0f, 1e-5f) || !check_lanes4(st.dv, 1.0f, 1e-5f)) {
            printf("  [Fric2D #%d] iter2 stick failed\n", ci); bad = 1;
        }

        /* 2. Two-iteration saturating + cone rotation: total must stay == R = 5.0 */
        memset(&st, 0, sizeof(st));
        in_v[0] = 6.0f; in_v[1] = 8.0f; in_v[2] = 0.0f; in_v[3] = 5.0f;
        fn(&st, in_v, st.old, NULL);
        if (!feq(st.old[2], 0.5f, 1e-5f) || !check_lanes4(st.du, 3.0f, 1e-4f) || !check_lanes4(st.dv, 4.0f, 1e-4f)) {
            printf("  [Fric2D #%d] iter1 clamp failed (stk=%.4f du=%.4f dv=%.4f)\n", ci, st.old[2], st.du[0], st.dv[0]); bad = 1;
        }
        st.old[0] += st.du[0]; st.old[1] += st.dv[0];
        in_v[0] = 5.0f; in_v[1] = 0.0f;
        fn(&st, in_v, st.old, NULL);
        {
            float jx = st.old[0] + st.du[0], jy = st.old[1] + st.dv[0];
            float jlen = sqrtf(jx * jx + jy * jy);
            float want_stk = 5.0f / sqrtf(80.0f);
            if (!feq(jlen, 5.0f, 1e-4f) || !feq(st.old[2], want_stk, 1e-4f) ||
                !check_lanes4(st.du, st.du[0], 1e-6f) || !check_lanes4(st.dv, st.dv[0], 1e-6f)) {
                printf("  [Fric2D #%d] iter2 total cap failed (|J|=%.5f stk=%.5f)\n", ci, jlen, st.old[2]); bad = 1;
            }
        }

        /* 3. Edge cases: R=0 zero & clamp, NaN delta */
        memset(&st, 0, sizeof(st));
        in_v[0] = 0.0f; in_v[1] = 0.0f; in_v[3] = 0.0f;
        fn(&st, in_v, st.old, NULL);
        if (!feq(st.old[2], 1.0f, 1e-5f) || !feq(st.du[0], 0.0f, 1e-5f)) {
            printf("  [Fric2D #%d] R=0 zero failed\n", ci); bad = 1;
        }
        st.old[0] = 1.0f; st.old[1] = 0.0f;
        in_v[0] = 1.0f; in_v[1] = 0.0f; in_v[3] = 0.0f;
        fn(&st, in_v, st.old, NULL);
        if (!feq(st.old[2], 0.0f, 1e-5f) || !check_lanes4(st.du, -1.0f, 1e-5f) || !check_lanes4(st.dv, 0.0f, 1e-5f)) {
            printf("  [Fric2D #%d] R=0 nonzero clamp failed (du=%.4f)\n", ci, st.du[0]); bad = 1;
        }
        {
            uint32_t nan_bits = 0x7FC00000u;
            memset(&st, 0, sizeof(st));
            memcpy(&in_v[0], &nan_bits, 4); in_v[1] = 0.0f; in_v[3] = 5.0f;
            fn(&st, in_v, st.old, NULL);
            if (!feq(st.old[2], 1.0f, 1e-5f)) {
                printf("  [Fric2D #%d] NaN guard failed\n", ci); bad = 1;
            }
        }
    }

    /* Test both 3D variants (reg_u=5, reg_u=6) with twist radius r = 0.5 */
    for (ci = 0; ci < 2; ci++) {
        fric_test_fn_t fn = build_fric_3d_test(page + 2048 + ci * 512, cfg3d[ci]);
        FricTestState st;
        float in_v[4];
        const char *jac_base;

        memset(&st, 0, sizeof(st));
        st.jac_r = 0.5f;
        jac_base = (const char *)&st.jac_r - 0x88;

        /* Iter 1 sticking */
        in_v[0] = 3.0f; in_v[1] = 4.0f; in_v[2] = 3.0f; in_v[3] = 10.0f;
        fn(&st, in_v, st.old, jac_base);
        if (!feq(st.old[3], 1.0f, 1e-5f) || !check_lanes4(st.du, 3.0f, 1e-5f) ||
            !check_lanes4(st.dv, 4.0f, 1e-5f) || !check_lanes4(st.dw, 3.0f, 1e-5f)) {
            printf("  [Fric3D #%d] iter1 stick failed\n", ci); bad = 1;
        }
        st.old[0] += st.du[0];
        st.old[1] += st.dv[0];
        st.old[2] += st.dw[0] * st.jac_r; /* [rdi+8] = 3.0 * 0.5 = 1.5 N*m*s */

        /* Iter 2 clamping: cand = (6, 4, 8), |cand| = sqrt(116) > 10 */
        in_v[0] = 3.0f; in_v[1] = 0.0f; in_v[2] = 5.0f; in_v[3] = 10.0f;
        fn(&st, in_v, st.old, jac_base);
        {
            float jx = st.old[0] + st.du[0];
            float jy = st.old[1] + st.dv[0];
            float jw = (st.old[2] + st.dw[0] * st.jac_r) / st.jac_r;
            float jlen = sqrtf(jx * jx + jy * jy + jw * jw);
            float want_stk = 10.0f / sqrtf(116.0f);
            if (!feq(jlen, 10.0f, 1e-4f) || !feq(st.old[3], want_stk, 1e-4f) ||
                !check_lanes4(st.du, st.du[0], 1e-6f) || !check_lanes4(st.dv, st.dv[0], 1e-6f) ||
                !check_lanes4(st.dw, st.dw[0], 1e-6f)) {
                printf("  [Fric3D #%d] iter2 clamp failed (|J|=%.5f stk=%.5f du=(%.3f,%.3f) dv=(%.3f,%.3f) dw=(%.3f,%.3f))\n",
                       ci, jlen, st.old[3], st.du[0], st.du[1], st.dv[0], st.dv[1], st.dw[0], st.dw[1]);
                bad = 1;
            }
        }

        /* 3. Edge cases: R=0 clamp & NaN delta in 3D */
        memset(&st, 0, sizeof(st));
        st.jac_r = 0.5f;
        st.old[0] = 1.0f; st.old[2] = 0.5f;
        in_v[0] = 1.0f; in_v[1] = 0.0f; in_v[2] = 1.0f; in_v[3] = 0.0f;
        fn(&st, in_v, st.old, jac_base);
        if (!feq(st.old[3], 0.0f, 1e-5f) || !check_lanes4(st.du, -1.0f, 1e-5f) ||
            !check_lanes4(st.dv, 0.0f, 1e-5f) || !check_lanes4(st.dw, -1.0f, 1e-5f)) {
            printf("  [Fric3D #%d] R=0 clamp failed\n", ci); bad = 1;
        }
        {
            uint32_t nan_bits = 0x7FC00000u;
            memset(&st, 0, sizeof(st));
            st.jac_r = 0.5f;
            memcpy(&in_v[0], &nan_bits, 4); in_v[1] = 0.0f; in_v[2] = 0.0f; in_v[3] = 5.0f;
            fn(&st, in_v, st.old, jac_base);
            if (!feq(st.old[3], 1.0f, 1e-5f)) {
                printf("  [Fric3D #%d] NaN guard failed\n", ci); bad = 1;
            }
        }
    }

    VirtualFree(page, 0, MEM_RELEASE);
    printf("[unit] test_fric_accum: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_substance_scale(void)
{
    int bad = 0, i;
    int saved_water_on = g_on[G_WATER];
    int saved_mud_on = g_mud_on;
    float saved_water_drag = g_water_drag;
    float saved_water_buoy = g_water_buoyancy;
    float saved_mud_drag = g_mud_drag;
    float saved_mud_sup = g_mud_support;
    volatile uint32_t *saved_step_ptr = g_phys_step_ptr;
    static SharedConsts test_consts;
    static RuntimeState test_state;
    HzMem mem = { NULL, NULL, &test_consts, &test_state, 0, 0 };

    memset(&test_consts, 0, sizeof(test_consts));
    memset(&test_state, 0, sizeof(test_state));
    g_on[G_WATER] = 1;
    g_mud_on = 1;
    g_water_drag = 1.00f;
    g_water_buoyancy = 2.00f;
    g_mud_drag = 1.00f;
    g_mud_support = 4.00f;
    fill_shared_consts(&mem);

    if (!feq(test_consts.water_vec[0], 15.0f, 1e-4f) || !feq(test_consts.water_vec[1], 30.0f, 1e-4f) ||
        !feq(test_consts.water_vec[2], 15.0f, 1e-4f) || !feq(test_consts.water_vec[3], 15.0f, 1e-4f)) {
        printf("  [Substance] water_vec mismatch (%.3f/%.3f/%.3f/%.3f)\n",
               test_consts.water_vec[0], test_consts.water_vec[1],
               test_consts.water_vec[2], test_consts.water_vec[3]);
        bad = 1;
    }
    if (!feq(test_consts.mud_vec[0], 15.0f, 1e-4f) || !feq(test_consts.mud_vec[1], 60.0f, 1e-4f) ||
        !feq(test_consts.mud_vec[2], 15.0f, 1e-4f) || !feq(test_consts.mud_vec[3], 15.0f, 1e-4f)) {
        printf("  [Substance] mud_vec mismatch (%.3f/%.3f/%.3f/%.3f)\n",
               test_consts.mud_vec[0], test_consts.mud_vec[1],
               test_consts.mud_vec[2], test_consts.mud_vec[3]);
        bad = 1;
    }

    g_on[G_WATER] = 0;
    g_mud_on = 0;
    fill_shared_consts(&mem);
    for (i = 0; i < 4; i++) {
        if (!feq(test_consts.water_vec[i], 60.0f, 1e-4f) || !feq(test_consts.mud_vec[i], 60.0f, 1e-4f)) {
            printf("  [Substance] disabled fallback mismatch lane %d (%.3f/%.3f)\n",
                   i, test_consts.water_vec[i], test_consts.mud_vec[i]);
            bad = 1;
        }
    }

    g_phys_step_ptr = saved_step_ptr;
    g_on[G_WATER] = saved_water_on;
    g_mud_on = saved_mud_on;
    g_water_drag = saved_water_drag;
    g_water_buoyancy = saved_water_buoy;
    g_mud_drag = saved_mud_drag;
    g_mud_support = saved_mud_sup;
    printf("[unit] test_substance_scale: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

typedef void(__stdcall *pen_vel_split_fn_t)(const void *r14_ptr, float out_vals[2]);

static int test_contact_pen_vel_split(void)
{
    int bad = 0, err = 0;
    int saved_hz = g_physics_hz;
    volatile uint32_t *saved_step_ptr = g_phys_step_ptr;
    Locate zero_loc;
    HzMem mem;
    unsigned char *c, *p_emit, *t0_tgt;
    const unsigned char *c_end;
    float fake_r14[16];
    float out_vals[2];
    pen_vel_split_fn_t fn;
    uint32_t nan_bits = 0x7FC00000u;

    memset(&zero_loc, 0, sizeof(zero_loc));
    if (!alloc_hz_mem((unsigned char *)(void *)GetModuleHandleW(NULL), &zero_loc, &mem)) {
        printf("[unit] test_contact_pen_vel_split: alloc_hz_mem FAIL\n");
        return 1;
    }

    /* Verify SharedConsts values at 120Hz (N=2) and 240Hz (N=4). */
    g_physics_hz = 120;
    fill_shared_consts(&mem);
    if (!feq(mem.consts->contact_pen_decay_soft, 0.05f, 1e-6f) ||
        !feq(mem.consts->contact_pen_decay_hard, 0.025f, 1e-6f) ||
        !feq(mem.consts->contact_pen_vel, 2.0f, 1e-6f)) {
        printf("  [PenVelSplit] 120Hz consts mismatch (soft=%.5f hard=%.5f vel=%.3f)\n",
               mem.consts->contact_pen_decay_soft, mem.consts->contact_pen_decay_hard, mem.consts->contact_pen_vel);
        bad = 1;
    }

    g_physics_hz = 240;
    fill_shared_consts(&mem);
    if (!feq(mem.consts->contact_pen_decay_soft, 0.05f, 1e-6f) ||
        !feq(mem.consts->contact_pen_decay_hard, 0.0125f, 1e-6f) ||
        !feq(mem.consts->contact_pen_vel, 4.0f, 1e-6f)) {
        printf("  [PenVelSplit] 240Hz consts mismatch (soft=%.5f hard=%.5f vel=%.3f)\n",
               mem.consts->contact_pen_decay_soft, mem.consts->contact_pen_decay_hard, mem.consts->contact_pen_vel);
        bad = 1;
    }

    c = mem.code;
    c_end = mem.code + mem.code_cap;
    /* push r14; mov r14, rcx */
    c = eb(c, 0x41); c = eb(c, 0x56);
    c = eb(c, 0x49); c = eb(c, 0x89); c = eb(c, 0xCE);
    p_emit = c;
    emit_cave(&c, c_end, CAVE_CONTACT_PEN_VEL, &mem, p_emit, NULL, &err);
    t0_tgt = c;
    /* movss [rdx], xmm0; movss [rdx+4], xmm2; pop r14; ret */
    c = eb(c, 0xF3); c = eb(c, 0x0F); c = eb(c, 0x11); c = eb(c, 0x02);
    c = eb(c, 0xF3); c = eb(c, 0x0F); c = eb(c, 0x11); c = eb(c, 0x52); c = eb(c, 0x04);
    c = eb(c, 0x41); c = eb(c, 0x5E);
    c = eb(c, 0xC3);
    {
        unsigned char *p2 = p_emit;
        emit_cave(&p2, c_end, CAVE_CONTACT_PEN_VEL, &mem, t0_tgt, NULL, &err);
    }
    if (err || !protect_hz_code_rx(&mem)) {
        printf("  [PenVelSplit] emit_cave / RX protect failed (err=%d)\n", err);
        free_hz_mem(&mem);
        g_phys_step_ptr = saved_step_ptr;
        g_physics_hz = saved_hz;
        return 1;
    }

    fn = (pen_vel_split_fn_t)(void *)mem.code;
    memset(fake_r14, 0, sizeof(fake_r14));

    /* Hard contact: [r14+0x24] = 1.0f -> decay=0.0125f, vel=1.0f */
    fake_r14[9] = 1.0f;
    out_vals[0] = out_vals[1] = -1.0f;
    fn(fake_r14, out_vals);
    if (!feq(out_vals[0], 0.0125f, 1e-6f) || !feq(out_vals[1], 1.0f, 1e-6f)) {
        printf("  [PenVelSplit] hard branch mismatch (decay=%.5f vel=%.3f)\n", out_vals[0], out_vals[1]);
        bad = 1;
    }

    /* Soft contact: [r14+0x24] = 0.65f -> decay=0.05f, vel=4.0f */
    fake_r14[9] = 0.65f;
    out_vals[0] = out_vals[1] = -1.0f;
    fn(fake_r14, out_vals);
    if (!feq(out_vals[0], 0.05f, 1e-6f) || !feq(out_vals[1], 4.0f, 1e-6f)) {
        printf("  [PenVelSplit] soft(0.65) branch mismatch (decay=%.5f vel=%.3f)\n", out_vals[0], out_vals[1]);
        bad = 1;
    }

    /* Soft boundary: [r14+0x24] = 0.998f -> decay=0.05f, vel=4.0f */
    fake_r14[9] = 0.998f;
    out_vals[0] = out_vals[1] = -1.0f;
    fn(fake_r14, out_vals);
    if (!feq(out_vals[0], 0.05f, 1e-6f) || !feq(out_vals[1], 4.0f, 1e-6f)) {
        printf("  [PenVelSplit] soft(0.998) branch mismatch (decay=%.5f vel=%.3f)\n", out_vals[0], out_vals[1]);
        bad = 1;
    }

    /* NaN guard: must fall back to soft branch (jb triggered when PF=1/CF=1). */
    memcpy(&fake_r14[9], &nan_bits, 4);
    out_vals[0] = out_vals[1] = -1.0f;
    fn(fake_r14, out_vals);
    if (!feq(out_vals[0], 0.05f, 1e-6f) || !feq(out_vals[1], 4.0f, 1e-6f)) {
        printf("  [PenVelSplit] NaN branch mismatch (decay=%.5f vel=%.3f)\n", out_vals[0], out_vals[1]);
        bad = 1;
    }

    free_hz_mem(&mem);
    g_phys_step_ptr = saved_step_ptr;
    g_physics_hz = saved_hz;
    printf("[unit] test_contact_pen_vel_split: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
