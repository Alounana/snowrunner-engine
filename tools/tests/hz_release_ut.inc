static int test_split_physics_options(void)
{
    int bad = 0;
    SharedConsts k = { 0 };
    RuntimeState state = { 0 };
    HzMem mem = { .consts = &k, .state = &state };
    PatchTopology old, next;
    cfg_reset_defaults();
    hz_capture_topology(&old);
    static const char third[] = "CameraFirstPersonSmooth=0\nCameraFollowSmooth=0\n"
                                "BreakableImpulseFix=0\nPlantDamageFix=0\n";
    bad |= !hz_parse_hot_ini(third, sizeof third - 1);
    hz_capture_topology(&next);
    bad |= hz_topology_equal(&old, &next) || g_camera_first_person_smooth || g_camera_follow_smooth ||
           g_breakable_impulse_fix || g_plant_damage_fix;
    cfg_reset_defaults();
    static const char off[] = "WinchReelControl=0\nWinchStrengthFix=0\nWheelWaterFix=0\nWheelMudFix=0\n";
    bad |= !hz_parse_hot_ini(off, sizeof off - 1);
    hz_capture_topology(&next);
    bad |= hz_topology_equal(&old, &next) || g_winch_reel_control || g_winch_strength_fix ||
           g_wheel_water_fix || g_wheel_mud_fix;
    for (int m = 0; m < 32; ++m) {
        int core = g_on[G_CORE] = m & 1;
        int parent = g_on[G_WINCH] = g_on[G_WHEEL_SUB] = (m >> 1) & 1;
        int first = g_winch_reel_control = g_wheel_water_fix = (m >> 2) & 1;
        int second = g_winch_strength_fix = g_wheel_mud_fix = (m >> 3) & 1;
        g_winch_strength_scale = (m & 16) ? 2 : 1;
        bad |= site_is_enabled(S_WINCH) != (parent && second && (core || (m & 16)));
        bad |= site_is_enabled(S_WINCH_REEL) != (core && parent && first);
        int active = core && parent && (first || second);
        bad |= site_is_enabled(S_WHEEL_SUPPORT) != active || site_is_enabled(S_WHEEL_SUB_ANG) != active ||
               site_is_enabled(S_WHEEL_SUB_LIN) != active || site_is_enabled(S_WHEEL_SUB_THRUST) != active;
    }
    g_mud_on = g_on[G_WATER] = 1;
    g_wheel_water_scale = 2;
    g_wheel_water_buoy = 4;
    g_wheel_water_thrust = 3;
    g_wheel_mud_scale = 3;
    g_wheel_mud_support = 2;
    g_wheel_mud_thrust = 6;
    for (int n = 1; n <= 6; ++n) {
        g_physics_hz = n * 60;
        for (int mask = 0; mask < 4; ++mask) {
            int water = g_wheel_water_fix = mask & 1;
            int mud = g_wheel_mud_fix = mask >> 1;
            update_shared_consts_only(&mem);
            float s = 60.f * (1.f / n);
            bad |= k.wwat_lin[0] != (water ? 2*s : 60) || k.wwat_lin[1] != (water ? 4*s : 60) ||
                   k.wwat_ang[0] != k.wwat_lin[0] || k.wwat_thrust[0] != (water ? 1.5f : 1) ||
                   k.wwat_thrust[1] != (water ? .75f : 1) || k.wheel_water_active != (unsigned)water;
            bad |= k.wmud_lin[0] != (mud ? 3*s : 60) || k.wmud_lin[1] != (mud ? 2*s : 60) ||
                   k.wmud_ang[0] != k.wmud_lin[0] || k.wmud_thrust[0] != (mud ? 2 : 1) ||
                   k.wmud_thrust[1] != (mud ? 3 : 1) || k.wheel_mud_active != (unsigned)mud;
            bad |= !k.water_active || !k.mud_active;
        }
    }
    cfg_reset_defaults();
    update_shared_consts_only(&mem);
    printf("[unit] split winch and wheel media: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_release_config(void)
{
    int bad = test_split_physics_options();
    static const char old[] = "Enabled=1\n"
        "DriveTorqueScale=3\n"
        "DriveOverspeedScale=4\n"
        "WinchReelSpeedScale=2\n"
        "IceBearing=1\n"
        "IceRefreeze=1\n"
        "IceDriveAssist=1\n"
        "IceNearGuard=1\n"
        "IceNoImprint=1\n"
        "IceKeepHorizontal=1\n"
        "IceVerticalRotation=1\n"
        "IceCancelDrag=1\n"
        "IceDiagnostic=1\n"
        "TraceLog=1\n";
    cfg_reset_defaults();
    bad |= !g_manual_snapshot_hotkey;
    static const char no_key[] = "Enabled=0\nManualSnapshotHotkey=0\n";
    hz_parse_ini(no_key, sizeof no_key - 1);
    bad |= g_manual_snapshot_hotkey;
    bad |= !hz_parse_hot_ini(old, sizeof old - 1) || !g_manual_snapshot_hotkey;
    cfg_reset_defaults();
    bad |= !g_ice_terrain_restore || !g_ice_load_assist || !g_ice_ground_assist;
    for (unsigned mask = 0; mask < 8; mask++) {
        char ini[512];
        int len = snprintf(ini, sizeof ini,
                           "%sHistoryLimitMiB=512\nHistorySessions=12\nIncidentDays=30\n"
                           "IceTerrainRestore=%u\nIceLoadAssist=%u\nIceGroundAssist=%u\n",
                           old, (mask >> 0) & 1u, (mask >> 1) & 1u, (mask >> 2) & 1u);
        if (len <= 0 || (size_t)len >= sizeof ini) return 1;
        cfg_reset_defaults();
        hz_parse_ini(ini, (DWORD)len);
        for (int hot = 0; hot < 2; hot++) {
            if (hot) bad |= !hz_parse_hot_ini(old, sizeof old - 1);
            unsigned current = ((unsigned)g_ice_terrain_restore << 0) | ((unsigned)g_ice_load_assist << 1) | ((unsigned)g_ice_ground_assist << 2);
            unsigned expected = hot ? 7u : mask;
            bad |= g_drive_torque_scale != 1.0f || g_drive_overspeed_scale != 2.0f || g_winch_reel_max_speed != 1.3f;
            bad |= g_history_limit_mib != 512 || g_history_sessions != 12 || g_incident_days != 30;
            bad |= current != expected || g_ice_bearing || g_ice_refreeze || g_ice_drive_assist || g_ice_near_guard || g_ice_no_imprint || g_ice_keep_horizontal || g_ice_vertical_rotation || g_ice_cancel_drag || g_ice_diagnostic || g_trace_log;
        }
    }
    cfg_reset_defaults();
    printf("[unit] hz release migration and restart: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
