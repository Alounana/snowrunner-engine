static int test_release_config(void)
{
    int bad = 0;
    /* Prior test scenarios can inject these outside the INI configuration. */
    g_offroad_prof = g_offroad_prof_baseline = g_trace_log = g_diag_log = 0;
    static const char old[] = "Enabled=1\n"
        "SuspDamperCurve=2\n"
        "OffroadProf=1\n"
        "OffroadProfBaseline=1\n"
        "TraceLog=1\n"
        "DiagLog=1\n";
    twk_cfg_reset_defaults();
    TweaksTopology before, after;
    twk_capture_topology(&before);
    static const char water[] = "WaterBodyRamp=0\nWaterCornerSampling=0\nWaterEntryLift=1.5\n";
    bad |= !twk_parse_hot_ini(water, sizeof water - 1);
    twk_capture_topology(&after);
    bad |= twk_topology_equal(&before, &after) || g_water_body_ramp || g_water_corner_sampling ||
           !g_on[G_WATER_ENTRY] || g_water_entry_lift != 1.5f;
    static const char split[] = "StaticSurfFrictionFix=0\nStaticSurfRestitutionFix=0\n"
                                "SteerAngleLimit=0\nSteerRateLimit=0\nSteerHighRate=1.25\n";
    bad |= !twk_parse_hot_ini(split, sizeof split - 1) || g_static_surf_friction_fix ||
           g_static_surf_restitution_fix || g_steer_angle_limit || g_steer_rate_limit || g_steer_high_rate != 1.25f;
    bad |= !twk_parse_hot_ini(old, sizeof old - 1) || !g_static_surf_friction_fix ||
           !g_static_surf_restitution_fix || !g_steer_angle_limit || !g_steer_rate_limit;
    static const char custom[] =
        "ChassisSkid=0\nDirtSlopeYaw=0\nDirtSlopeSide=0\nDirtSlopeLift=0\nDirtSlopeCarry=0\nDirtSlopeRollback=0\n"
        "DirtSlopeYawScale=5\nDirtSlopeYawScale=6\nDirtSlopeSideScale=5\nDirtSlopeCarryScale=5\nDirtSlopeLiftScale=3\nDirtSlopeLiftScale=4\nDirtSlopeRollbackRatio=1\n"
        "ImpactRotation=0\nImpactRotationScale=5\nImpactSideFriction=0\nAutoAwdSlopeY=0.95\n"
        "AutoAwdSlopeThrottle=0.99\nAutoAwdSlopeWheelSpeed=24\n";
    twk_parse_ini(custom, sizeof custom - 1);
    bad |= g_chassis_skid_on || g_dirt_slope_yaw || g_dirt_slope_side || g_dirt_slope_lift ||
           g_dirt_slope_carry || g_dirt_slope_rollback || g_impact_rotation || g_impact_side_friction;
    bad |= g_dirt_slope_yaw_scale != 5 || g_dirt_slope_side_scale != 5 || g_dirt_slope_lift_scale != 3 ||
           g_dirt_slope_carry_scale != 5 || g_dirt_slope_rollback_ratio != 1 || g_impact_rotation_scale != 5 ||
           g_auto_awd_slope_y != .95f || g_auto_awd_slope_throttle != .99f || g_auto_awd_slope_wheel_speed != 24;
    bad |= !twk_parse_hot_ini(old, sizeof old - 1);
    bad |= !g_chassis_skid_on || !g_dirt_slope_yaw || !g_dirt_slope_side || !g_dirt_slope_lift ||
           !g_dirt_slope_carry || !g_dirt_slope_rollback || !g_impact_rotation || !g_impact_side_friction ||
           g_dirt_slope_rollback_ratio != .95f || g_impact_rotation_scale != 1;
    bad |= !g_all_gear_governor || !g_saddle_assist;
    for (unsigned mask = 0; mask < 4; mask++) {
        char ini[512];
        int len = snprintf(ini, sizeof ini, "%sAllGearGovernor=%u\nSaddleAssist=%u\n", old, (mask >> 0) & 1u, (mask >> 1) & 1u);
        if (len <= 0 || (size_t)len >= sizeof ini) return 1;
        twk_cfg_reset_defaults();
        twk_parse_ini(ini, (DWORD)len);
        for (int hot = 0; hot < 2; hot++) {
            if (hot) bad |= !twk_parse_hot_ini(old, sizeof old - 1);
            unsigned current = ((unsigned)g_all_gear_governor << 0) | ((unsigned)g_saddle_assist << 1);
            unsigned expected = hot ? 3u : mask;
            bad |= g_susp_comp_curve != 1 || g_susp_reb_curve != 1;
            bad |= current != expected || g_offroad_prof || g_offroad_prof_baseline || g_trace_log || g_diag_log;
        }
    }
    twk_cfg_reset_defaults();
    printf("[unit] twk release migration and restart: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
