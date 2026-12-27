const char sr_trial_schema[65] = "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF";
int hz_test_terrain(void);
int twk_test_terrain(void);
int twk_test_rescue_switches(void);
void hz_test_mask_probe(int *enabled, int *drive, int *core, int *ice_load, int *winch);
void twk_test_mask_probe(int *enabled, int *engine_brake, int *susp_dyn, int *tflow, float *torsion, int *quick_winch);
void coop_test_mask_probe(int *enabled, int *net, int *sync, int *diag);

static int test_rescue_config(void)
{
    SrEngineHost host = { .offline_test = 1 };
    int bad = 0;
    sr_defaults_disable_mask = 0u;
    for (int i = 0; i < 5; ++i) {
        sr_defaults_mode = i % 4;
        bad |= g_mod_hz240.init_config(&host) != SR_MOD_OK || g_mod_tweaks.init_config(&host) != SR_MOD_OK;
        bad |= !twk_test_rescue_switches();
        bad |= hz_test_terrain() != !sr_defaults_mode || twk_test_terrain() != !sr_defaults_mode;
    }

    /* Module bits (0..2) turn off all features inside that module without disabling the module itself. */
    sr_defaults_mode = SR_STANDARD;
    {
        int en = 0, drv = 0, core = 0, ice = 0, winch = 0;
        int ten = 0, eb = 0, susp = 0, tflow = 0, qw = 0;
        float tors = -1.0f;
        int cen = 0, cnet = 0, csync = 0, cdiag = 0;

        /* Bit 0 (240Hz): all 240Hz features OFF, Enabled stays 1, SR_Tweaks/SR_Coop untouched */
        sr_defaults_disable_mask = 1u;
        bad |= g_mod_hz240.init_config(&host) != SR_MOD_OK || g_mod_tweaks.init_config(&host) != SR_MOD_OK ||
               g_mod_coop.init_config(&host) != SR_MOD_OK;
        hz_test_mask_probe(&en, &drv, &core, &ice, &winch);
        twk_test_mask_probe(&ten, &eb, &susp, &tflow, &tors, &qw);
        coop_test_mask_probe(&cen, &cnet, &csync, &cdiag);
        bad |= !en || drv || core || ice || winch || !ten || !eb || !susp || !qw || !cen || !cnet || !cdiag;

        /* Bit 1 (SR_Tweaks): all SR_Tweaks features OFF (including tflow & torsion damping), Enabled stays 1 */
        sr_defaults_disable_mask = 2u;
        bad |= g_mod_hz240.init_config(&host) != SR_MOD_OK || g_mod_tweaks.init_config(&host) != SR_MOD_OK ||
               g_mod_coop.init_config(&host) != SR_MOD_OK;
        hz_test_mask_probe(&en, &drv, &core, &ice, &winch);
        twk_test_mask_probe(&ten, &eb, &susp, &tflow, &tors, &qw);
        coop_test_mask_probe(&cen, &cnet, &csync, &cdiag);
        bad |= !en || !drv || !core || !ten || eb || susp || tflow || tors != 0.0f || qw || !cen || !cnet;

        /* Bit 2 (SR_Coop): all SR_Coop features OFF, Enabled stays 1, 240Hz/SR_Tweaks untouched */
        sr_defaults_disable_mask = 4u;
        bad |= g_mod_hz240.init_config(&host) != SR_MOD_OK || g_mod_tweaks.init_config(&host) != SR_MOD_OK ||
               g_mod_coop.init_config(&host) != SR_MOD_OK;
        hz_test_mask_probe(&en, &drv, &core, &ice, &winch);
        twk_test_mask_probe(&ten, &eb, &susp, &tflow, &tors, &qw);
        coop_test_mask_probe(&cen, &cnet, &csync, &cdiag);
        bad |= !en || !drv || !ten || !eb || !cen || cnet || csync || cdiag;

        /* Category [101] (page 0, bit 8): disables Drive & EngineBrake across 240Hz + SR_Tweaks, keeps Core/Susp/Winch/Coop */
        sr_defaults_disable_mask = 1u << 8u;
        bad |= g_mod_hz240.init_config(&host) != SR_MOD_OK || g_mod_tweaks.init_config(&host) != SR_MOD_OK ||
               g_mod_coop.init_config(&host) != SR_MOD_OK;
        hz_test_mask_probe(&en, &drv, &core, &ice, &winch);
        twk_test_mask_probe(&ten, &eb, &susp, &tflow, &tors, &qw);
        coop_test_mask_probe(&cen, &cnet, &csync, &cdiag);
        bad |= !en || drv || !core || !winch || !ten || eb || !susp || !qw || !cen || !cnet || !cdiag;

        /* Category [103] (page 2, bit 10): disables SuspDynamic + TerrainFlow + FrameTorsionDamping, keeps Drive/EngineBrake/Winch */
        sr_defaults_disable_mask = 1u << 10u;
        bad |= g_mod_hz240.init_config(&host) != SR_MOD_OK || g_mod_tweaks.init_config(&host) != SR_MOD_OK ||
               g_mod_coop.init_config(&host) != SR_MOD_OK;
        hz_test_mask_probe(&en, &drv, &core, &ice, &winch);
        twk_test_mask_probe(&ten, &eb, &susp, &tflow, &tors, &qw);
        bad |= !en || !drv || !core || !winch || !ten || !eb || susp || tflow || tors != 0.0f || !qw;

        /* Category [107] (page 6, bit 14): disables all SR_Coop groups, leaves 240Hz & SR_Tweaks untouched */
        sr_defaults_disable_mask = 1u << 14u;
        bad |= g_mod_hz240.init_config(&host) != SR_MOD_OK || g_mod_tweaks.init_config(&host) != SR_MOD_OK ||
               g_mod_coop.init_config(&host) != SR_MOD_OK;
        hz_test_mask_probe(&en, &drv, &core, &ice, &winch);
        twk_test_mask_probe(&ten, &eb, &susp, &tflow, &tors, &qw);
        coop_test_mask_probe(&cen, &cnet, &csync, &cdiag);
        bad |= !en || !drv || !ten || !eb || !cen || cnet || csync || cdiag;
    }

    /* Verify SR666V4 decode reads disable_mask accurately */
    {
        char v4[361] = "SR666V4:S0123456789abcdef0123456789abcdef";
        uint32_t expected_mask = (1u << 1u) | (1u << 10u);
        v4[49] = v4[65] = 1;
        memcpy(v4 + 69, &expected_mask, sizeof(expected_mask));
        sr_defaults_disable_mask = 0u;
        bad |= !sr_sha256(v4, 329, (BYTE *)v4 + 329) || sr_defaults_decode(v4, 361) != SR_STANDARD ||
               sr_defaults_disable_mask != expected_mask;
    }

    sr_defaults_mode = 0u;
    sr_defaults_disable_mask = 0u;
    g_mod_hz240.init_config(&host);
    g_mod_tweaks.init_config(&host);
    g_mod_coop.init_config(&host);
    printf("[unit] standard rescue module config: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

void coop_test_terrain_sample(const void *mesh, int32_t peers);

static int test_terrain_gate(void)
{
    uint32_t mesh[32] = { 0 };
    mesh[0x40 / 4] = 2;
    mesh[0x68 / 4] = 1;
    coop_test_terrain_sample(mesh, 1);
    int bad = !sr_engine_terrain_trial_allowed() || !sr_engine_ice_allowed();
    coop_test_terrain_sample(mesh, 0);
    bad |= sr_engine_terrain_trial_allowed() || sr_engine_ice_allowed();
    coop_test_terrain_sample(mesh, 1);
    bad |= !sr_engine_ice_allowed() || sr_engine_local_trial_allowed();
    for (unsigned pair = 0; pair < 4; ++pair) {
        int ice = pair & 1u, rut = pair >> 1;
        sr_defaults_mode = SR_STANDARD;
        bad |= !sr_defaults_mode || sr_engine_ice_allowed() || sr_engine_terrain_trial_allowed();
        bad |= sr_terrain_setting(ice) || sr_terrain_setting(rut);
        sr_defaults_mode = 0;
        bad |= sr_terrain_setting(ice) != ice || sr_terrain_setting(rut) != rut;
    }
    char detail[361] = "SR666V3:E0123456789abcdef0123456789abcdef";
    ULONGLONG until = 36000000001ULL;
    memcpy(detail + 41, &until, sizeof(until));
    detail[49] = detail[65] = 1;
    bad |= !sr_sha256(detail, 329, (BYTE *)detail + 329);
    bad |= sr_defaults_decode(detail, 361) != SR_STANDARD || !sr_detail_valid(detail, 49, 1) || sr_detail_valid(detail, 49, until) ||
           sr_detail_valid(detail, 48, 1);
    detail[10] = '/';
    bad |= sr_defaults_decode(detail, 361);
    detail[10] = 'a';
    detail[8] = 'C';
    memset(detail + 41, 0, 8);
    bad |= !sr_sha256(detail, 329, (BYTE *)detail + 329) || sr_defaults_decode(detail, 361) != SR_CAUTIOUS;
    detail[8] = 'N';
    memcpy(detail + 73, sr_trial_schema, 64);
    memset(detail + 137, 'A', 192);
    bad |= !sr_sha256(detail, 329, (BYTE *)detail + 329) || sr_defaults_decode(detail, 361) != SR_NORMAL;
    detail[73] ^= 1;
    bad |= !sr_sha256(detail, 329, (BYTE *)detail + 329) || sr_defaults_decode(detail, 361);
    bad |= sr_defaults_decode("SR666V1:3", 9) || sr_defaults_decode("SR666V2:Sx", 10) ||
           sr_defaults_decode("SR666V2:3", 9);
    mesh[0x40 / 4] = 1;
    coop_test_terrain_sample(mesh, 1);
    bad |= !sr_engine_terrain_trial_allowed() || !sr_engine_ice_allowed();
    sr_defaults_mode = 1;
    bad |= sr_engine_terrain_trial_allowed() || sr_engine_ice_allowed();
    sr_defaults_mode = 0;
    mesh[0x40 / 4] = UINT32_MAX;
    coop_test_terrain_sample(mesh, 1);
    bad |= sr_engine_terrain_trial_allowed();
    printf("[unit] terrain rescue gate: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
