static int test_coop_capacity(void)
{
    static _Alignas(16) unsigned char channels[65][0x1400], node[65][32];
    int bad = 0;
    coop_reset_runtime_state();
    coop_cfg_reset_defaults();
    g_on[G_COOP_NET] = 1;
    g_on[G_COOP_DIAG] = 0;
    g_coop_fix_mq1_spin = 1;
    for (int i = 0; i < 65; i++) {
        unsigned char *q = channels[i] + 0x1280;
        *(int32_t *)(q + 0x40) = 1;
        *(uintptr_t *)(q + 0x58) = (uintptr_t)node[i];
        node[i][4] = 4;
    }
    for (int n = 17; n <= 65; n += 48) {
        int first = 0, repeat = 0;
        for (int i = 0; i < n; i++)
            first += coop_rs_mq1_gate_hook(channels[i], 0);
        for (int i = 0; i < n; i++)
            repeat += coop_rs_mq1_gate_hook(channels[i], 1);
        bad |= first != n || repeat != (n > 64);
    }
    unsigned char *q = channels[64] + 0x1280;
    *(int32_t *)(q + 0x40) = 0;
    bad |= !coop_rs_mq1_gate_hook(channels[64], 1);
    *(int32_t *)(q + 0x40) = 1;
    bad |= !coop_rs_mq1_gate_hook(channels[64], 1);
    bad |= coop_rs_mq1_gate_hook(channels[64], 1);
    static volatile int32_t ping;
    coop_redstone_reset();
    g_enabled = 1;
    g_rs_cong_ping = &ping;
    ping = 400;
    g_coop_cong_ping_ms = 0;
    coop_apply_redstone_overrides(1);
    ping = 650;
    coop_recheck_redstone_overrides(1);
    bad |= ping != 650;
    g_coop_cong_ping_ms = 1200;
    coop_apply_redstone_overrides(1);
    bad |= ping != 1200;
    ping = 660;
    coop_apply_redstone_overrides(0);
    bad |= ping != 660;
    coop_apply_redstone_overrides(1);
    ping = 670;
    coop_recheck_redstone_overrides(1);
    bad |= ping != 1200;
    g_coop_cong_ping_ms = 0;
    coop_apply_redstone_overrides(1);
    bad |= ping != 670;
    coop_reset_runtime_state();
    coop_cfg_reset_defaults();
    printf("[unit] MQ1 interleaving and Redstone ownership: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
