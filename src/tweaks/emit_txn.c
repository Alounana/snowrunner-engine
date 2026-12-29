/*
 * emit_txn.c — SR_Tweaks code-cave relocation emitter & transactional patcher
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Note: S_PUSH_SHARE (high-speed chassis phantom-thrust mitigation) draws design
 * inspiration from Next Gen Gameplay by andizla
 * (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only).
 */
#include "tweaks_internal.h"

/* ------------------------------------------------------------------ */
/* Cave relocation emitter & transactional patch engine               */
/* ------------------------------------------------------------------ */
extern const uint8_t g_twk_cave_blob_begin[];
extern const uint8_t g_twk_cave_descs_begin[];
extern const uint8_t g_twk_cave_descs_end[];
extern const uint8_t g_twk_cave_relocs_begin[];
extern const uint8_t g_twk_cave_relocs_end[];

static const SrCaveTable g_twk_cave_tbl = { g_twk_cave_blob_begin, g_twk_cave_descs_begin, g_twk_cave_descs_end,
                                            g_twk_cave_relocs_begin, g_twk_cave_relocs_end };

static float angle_deg_to_cos(float deg)
{
    if (deg >= 179.9f) return -1.1f;
    if (deg <= 0.1f) return 1.1f;
    return cosf(deg * (3.14159265358979323846f / 180.0f));
}

static const void *twk_resolve_target(void *user_ctx, uint8_t tid, const void *t0, const void *t1)
{
    const TweaksConsts *tc = (const TweaksConsts *)user_ctx;
    switch (tid) {
    case TWCT_T0: return t0;
    case TWCT_T1: return t1;
    case TWCT_CST_WPAD_DEEP: return tc ? (const void *)&tc->water_paddle_deep : NULL;
    case TWCT_CST_WPAD_THRUST: return tc ? (const void *)&tc->water_paddle_thrust : NULL;
    case TWCT_CST_AWD_FLOOR: return tc ? (const void *)&tc->awd_idle_floor : NULL;
    case TWCT_CST_AWD_SPAN: return tc ? (const void *)&tc->awd_idle_span : NULL;
    case TWCT_CST_TOW_ASSIST: return tc ? (const void *)&tc->tow_assist_throttle : NULL;
    case TWCT_CST_INV_DEBRIS: return tc ? (const void *)&tc->inv_debris_max_mass : NULL;
    case TWCT_CST_STAT_IMP_CAP: return tc ? (const void *)&tc->wheel_stat_imp_cap : NULL;
    case TWCT_CST_TERR_CAP: return tc ? (const void *)&tc->impact_wheel_terr_cap : NULL;
    case TWCT_CST_PUSH_SHARE: return tc ? (const void *)&tc->push_share : NULL;
    case TWCT_CST_INV_WDEPTH: return tc ? (const void *)&tc->inv_water_depth : NULL;
    case TWCT_CST_WRAMP_FLOOR: return tc ? (const void *)&tc->water_ramp_floor : NULL;
    case TWCT_CST_WRAMP_SPAN: return tc ? (const void *)&tc->water_ramp_span : NULL;
    case TWCT_CST_THREE: return tc ? (const void *)&tc->f_three : NULL;
    case TWCT_CST_TWO: return tc ? (const void *)&tc->f_two : NULL;
    case TWCT_CST_HARD_CAP: return tc ? (const void *)&tc->impact_hard_pen_cap : NULL;

    case TWCT_FN_DMG_REBUILD: return (const void *)&dmg_rebuild_hook;
    case TWCT_FN_DAMAGE_STORE: return (const void *)&damage_store_hook;
    case TWCT_FN_WHEEL_DAMAGE: return (const void *)&wheel_damage_hook;
    case TWCT_FN_DMG_COUPLED: return (const void *)&dmg_coupled_hook;
    case TWCT_FN_RECOVER_CARGO: return (const void *)&recover_cargo_decide;
    case TWCT_FN_RECOVER_UNPACKED: return (const void *)&recover_unpacked_keep;
    case TWCT_FN_QUICK_WINCH: return (const void *)&quick_winch_score_hook;
    case TWCT_FN_DIFFLOCK_STEP: return (const void *)&difflock_step_hook;
    case TWCT_FN_CAM_ARM: return (const void *)&camera_spring_arm_hook;
    case TWCT_FN_SHIFT_HANDOVER: return (const void *)&shift_handover_hook;
    case TWCT_FN_SHIFT_TORQUE: return (const void *)&shift_torque_hook;
    case TWCT_FN_SOIL_WHEEL: return (const void *)&soil_wheel_hook;
    case TWCT_FN_SOIL_GATE: return (const void *)&soil_gate_hook;
    case TWCT_FN_SOIL_END: return (const void *)&soil_end_hook;
    case TWCT_FN_SMART_SHIFT: return (const void *)&smart_autoshift_hook;
    case TWCT_FN_DEBRIS_IMP: return (const void *)&debris_impact_hook;
    case TWCT_FN_TOW_SNAP_GRACE: return (const void *)&tow_snap_grace_hook;
    case TWCT_FN_TOW_STEER_TRAIL: return (const void *)&tow_steer_trail_hook;
    case TWCT_FN_HGEAR_STALL: return (const void *)&hgear_stall_blend_hook;
    case TWCT_FN_WHEEL_DIG: return (const void *)&wheel_dig_fps_hook;
    case TWCT_FN_SHIFT_TIRE: return (const void *)&shift_upshift_mult_hook;
    case TWCT_FN_COCKPIT_VEL: return (const void *)&cockpit_cam_vel_hook;
    case TWCT_FN_HIGHWAY_FRIC: return (const void *)&highway_friction_hook;
    case TWCT_FN_STEER_LIMIT: return (const void *)&steer_limit_hook;
    case TWCT_FN_TIRE_FRIC: return (const void *)&tire_friction_hook;
    case TWCT_FN_ARTIC_STEER: return (const void *)&artic_steer_hook;
    case TWCT_FN_SCOUT_SNORKEL: return (const void *)&scout_snorkel_probe_hook;
    case TWCT_FN_GEAR_COAST: return (const void *)&gear_coast_hook;
    case TWCT_FN_LOW_DRIVE: return (const void *)&low_drive_hook;
    case TWCT_FN_ICE_DRIVE: return (const void *)&ice_drive_hook;
    case TWCT_FN_MUD_CONTACT: return (const void *)&mud_contact_block_hook;
    case TWCT_FN_MUD_THRUST_ALLOW: return (const void *)&mud_thrust_dir_allow_hook;

    case TWCT_GAME_SSL_VM_EXEC: return (const void *)g_ssl_vm_exec;
    case TWCT_GAME_RECOVER_THUNK: return (const void *)g_recover_thunk;
    case TWCT_GAME_SET_GEAR: return (const void *)g_set_gear_fn;
    case TWCT_GAME_ORIG_BRAKE: return (const void *)g_orig_brake_step;
    case TWCT_GAME_STEER_SET: return (const void *)g_steer_set_fn;
    case TWCT_GAME_SET_FRIC: return (const void *)g_set_fric_fn;

    case TWCT_PTR_HGEAR_SYNC: return (const void *)&g_hgear_ui_sync_pending;
    case TWCT_PTR_AWD_SYNC: return (const void *)&g_auto_awd_ui_sync_pending;
    case TWCT_PTR_DAMAGE_CLASS: return (const void *)&g_diag_damage_class;
    case TWCT_PTR_DIST_DESC: return (const void *)&g_dist_fn_desc;
    case TWCT_PTR_CHASSIS_XFORMS: return (const void *)&g_impact_chassis_xforms[0];
    case TWCT_PTR_WHEEL_XFORMS: return (const void *)&g_impact_wheel_xforms[0];
    default: return NULL;
    }
}

int twk_can_call_game_code(const void *fn)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!fn || !VirtualQuery(fn, &mbi, sizeof(mbi))) return 0;
    return (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0u;
}

void twk_fill_consts(TwkMem *m)
{
    static const char *dtypes[5] = { "Engine", "FuelTank", "Gearbox", "Suspension", "Wheels" };
    if (!m || !m->consts) return;
    TweaksConsts *tc = twk_consts(m);
    uint32_t dbits = 0;
    int ti;

    __atomic_store_n(&g_twk_inflight_ptr, m->state ? &twk_state(m)->hook_inflight : NULL, __ATOMIC_RELEASE);

    tc->tilt_stall_cos = angle_deg_to_cos(g_engine_stall_angle);
    tc->tilt_unpack_cos = angle_deg_to_cos(g_cargo_unpack_angle);
    tc->fuel_rate = (1.0f / 60.0f) * g_fuel_mult;
    tc->fuel_hud = 60.0f * g_fuel_mult;
    tc->water_dmg = 80.0f * g_water_dmg_mult;
    tc->water_paddle_thrust = g_water_paddle_thrust;
    tc->water_paddle_deep = g_water_paddle_deep;
    tc->awd_idle_floor = g_awd_idle_fuel_floor;
    tc->awd_idle_span = 1.0f - g_awd_idle_fuel_floor;
    tc->tow_snap_slack = 2.5f * g_tow_snap_mult;
    tc->inv_debris_max_mass = 1.0f / g_debris_max_mass;
    tc->tow_assist_throttle = g_tow_assist_throttle;
    tc->push_share = g_push_share;
    tc->wheel_stat_soft = g_wheel_static_soft_mult;
    tc->wheel_stat_imp_cap = g_wheel_static_imp_cap;
    tc->impact_wheel_terr_cap = g_impact_wheel_terr_cap;
    tc->f_one = 1.0f;
    tc->f_zero = 0.0f;
    tc->inv_water_depth = 1.0f / g_water_body_ramp_depth;
    tc->water_ramp_floor = g_water_body_ramp_floor;
    tc->water_ramp_span = 1.0f - g_water_body_ramp_floor;
    tc->f_three = 3.0f;
    tc->f_two = 2.0f;
    tc->impact_hard_pen_cap = g_impact_hard_pen_cap;
    tc->phys_act_margin = (g_wake_margin < 4.0f) ? 4.0f : ((g_wake_margin > 35.0f) ? 35.0f : g_wake_margin);
    tc->trailer_break_thresh =
        (isfinite(g_trailer_detach_threshold) && g_trailer_detach_threshold > 0.0f) ? g_trailer_detach_threshold : 0.0f;

    m_copy(&dbits, &g_dmg, 4);
    for (ti = 0; ti < 5; ti++) {
        uint8_t *t = tc->dmg_tpl + ti * 0x28;
        int len = 0;
        memset(t, 0, 0x28);
        m_copy(t + 0, "\x01\x00\x00\x00", 4);
        while (dtypes[ti][len])
            len++;
        m_copy(t + 8, &len, 4);
        m_copy(t + 12, "\x01\x00\x00\x00", 4);
        m_copy(t + 16, dtypes[ti], (unsigned int)len);
        m_copy(t + 0x20, &dbits, 4);
    }
    g_tpl = tc->dmg_tpl;

    if (twk_can_call_game_code((const void *)g_ufloat8_from_float)) {
        unsigned char u8 = 0;
        g_ufloat8_from_float(&u8, &g_chassis_skid_fric);
        g_chassis_skid_fric_u8 = (u8 != 0u) ? u8 : 10u;
        u8 = 0;
        g_ufloat8_from_float(&u8, &g_impact_chassis_fric);
        g_impact_chassis_fric_u8 = (u8 != 0u) ? u8 : 68u;
    }

    if (g_on[G_DAMAGE]) {
        if (g_dist_fn_desc == 1u) {
            g_dist_fn_desc = 0;
            g_coupled_cached = 0;
        }
    } else if (g_dist_fn_desc == 0u) {
        g_dist_fn_desc = 1u;
    }
}

int twk_emit_all_caves(const Locate *L, TwkMem *m, TwkCaveSet *C, unsigned int *out_used, char *err, unsigned int errn)
{
    TweaksConsts *tc = twk_consts(m);
    unsigned char *c = m->code;
    const unsigned char *code_end = m->code + m->code_size;
    int cave_err = 0;
    int need_difflock, need_wheel_contact, need_aniso;

    memset(C, 0, sizeof(*C));
    memset(m->code, 0xCC, m->code_size);
    if (err && errn) err[0] = 0;

    if (g_on[G_DAMAGE] && L->s[S_DMG].found) {
        C->cDMG = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_DMG, twk_resolve_target, tc, L->s[S_DMG].site + 18,
                               NULL, &cave_err);
    }
    if ((g_on[G_DAMAGE] || (g_on[G_HIGH_GEAR_DOWNSHIFT] && g_force_gear_reset_fn) || g_on[G_AUTO_AWD]) &&
        L->s[S_DMG_COUPLED].found && g_ssl_strpool_ptr && g_ssl_vm_exec) {
        if (g_on[G_DAMAGE] && L->s[S_DAMAGE_STORE].found)
            C->cDAMAGE_STORE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_DAMAGE_STORE, twk_resolve_target, tc,
                                            L->s[S_DAMAGE_STORE].site + 7, NULL, &cave_err);
        C->cDMG_COUPLED = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_DMG_COUPLED, twk_resolve_target, tc,
                                       L->s[S_DMG_COUPLED].site + 12, NULL, &cave_err);
    }
    if (g_on[G_RECOVER] && L->s[S_RECOVER].found && g_recover_thunk && g_ssl_strpool_ptr) {
        C->cRECOVER =
            sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_RECOVER, twk_resolve_target, tc, NULL, NULL, &cave_err);
    }
    if (g_on[G_RECOVER_UNPACKED] && L->s[S_RECOVER_UNPACKED].found && g_ssl_strpool_ptr) {
        C->cRECOVER_LOOSE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_RECOVER_LOOSE, twk_resolve_target, tc,
                                         L->s[S_RECOVER_UNPACKED].site + 6, NULL, &cave_err);
    }
    if (g_on[G_AUTO_STEP_UP] && g_set_gear_fn && L->s[S_AUTO_STEP_UP].found) {
        C->cAUTO_STEP_UP = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_AUTO_STEP_UP, twk_resolve_target, tc,
                                        L->s[S_AUTO_STEP_UP].site + 10, NULL, &cave_err);
    }
    if (g_on[G_WATER_PADDLE] && L->s[S_WATER_PADDLE].found) {
        C->cWATER_PADDLE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_WATER_PADDLE, twk_resolve_target, tc,
                                        L->s[S_WATER_PADDLE].site + 17, NULL, &cave_err);
    }

    if ((g_on[G_TIRE_RADIUS] || g_on[G_LOW_GEAR_TORQUE] || g_on[G_TORQUE_CONV] || g_on[G_LOW_RANGE_CAP]) &&
        L->s[S_GEAR_PARAMS].found) {
        unsigned char *tramp = NULL;
        if (!sr_lde_emit_trampoline(&c, code_end, L->s[S_GEAR_PARAMS].site, 5u, &C->gear_len, &tramp)) {
            cave_err = 1;
        } else {
            g_orig_gear_params = (get_gear_params_fn)(void *)tramp;
            C->cGEAR_PARAMS = sr_lde_emit_detour_stub(&c, code_end, (const void *)&gear_params_hook);
            if (!C->cGEAR_PARAMS) cave_err = 1;
        }
    } else if (L->s[S_GEAR_PARAMS].found && L->s[S_GEAR_PARAMS].state == ST_OLD) {
        g_orig_gear_params = (get_gear_params_fn)(void *)L->s[S_GEAR_PARAMS].site;
    }

    if (g_on[G_CRANE_LIFT] && L->s[S_CRANE_IK].found) {
        unsigned char *tramp = NULL;
        if (!sr_lde_emit_trampoline(&c, code_end, L->s[S_CRANE_IK].site, 7u, &C->crane_len, &tramp)) {
            cave_err = 1;
        } else {
            g_orig_crane_ik = (crane_ik_update_fn)(void *)tramp;
            C->cCRANE_IK = sr_lde_emit_detour_stub(&c, code_end, (const void *)&crane_ik_hook);
            if (!C->cCRANE_IK) cave_err = 1;
        }
    } else {
        g_orig_crane_ik = NULL;
    }

    if (g_on[G_QUICK_WINCH] && L->s[S_QUICK_WINCH].found && g_qw_plants_beg_ptr && g_qw_plants_end_ptr) {
        C->cQUICK_WINCH = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_QUICK_WINCH, twk_resolve_target, tc,
                                       L->s[S_QUICK_WINCH].site + 14, NULL, &cave_err);
    }

    if (g_on[G_DAMAGE] && L->s[S_WHEEL_DAMAGE].found && g_orig_brake_step && L->s[S_DIFFLOCK_STEP].found) {
        C->cWHEEL_DAMAGE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_WHEEL_DAMAGE, twk_resolve_target, tc,
                                        L->s[S_WHEEL_DAMAGE].site + 7, NULL, &cave_err);
    }
    if (L->curb && L->s[S_CURB_FIRST].found && L->s[S_CURB_BATCH].found) {
        unsigned char *first = NULL, *batch = NULL;
        unsigned n = 0;
        if (!sr_lde_emit_trampoline(&c, code_end, L->s[S_CURB_FIRST].site, 7, &n, &first) || n != 7 ||
            !sr_lde_emit_trampoline(&c, code_end, L->s[S_CURB_BATCH].site, 5, &n, &batch) || n != 5)
            cave_err = 1;
        else {
            curb_first_orig = (CurbFirst)(void *)first;
            curb_batch_orig = (CurbBatch)(void *)batch;
            C->curb_first = sr_lde_emit_detour_stub(&c, code_end, (const void *)&curb_first_hook);
            C->curb_batch = sr_lde_emit_detour_stub(&c, code_end, (const void *)&curb_batch_hook);
            if (!C->curb_first || !C->curb_batch) cave_err = 1;
        }
    }
    if (saddle_requested() && L->saddle && L->s[S_SADDLE_WORLD].state == ST_OLD &&
        L->s[S_SADDLE_EXPORT].state == ST_OLD) {
        unsigned char *w = NULL, *e = NULL;
        unsigned int n = 0;
        if (!sr_lde_emit_trampoline(&c, code_end, L->s[S_SADDLE_WORLD].site, 5, &n, &w) || n != 5 ||
            !sr_lde_emit_trampoline(&c, code_end, L->s[S_SADDLE_EXPORT].site, 7, &n, &e) || n != 7)
            cave_err = 1;
        else {
            saddle_image = (uintptr_t)L->s[S_SADDLE_WORLD].site - 0x193c4d0;
            saddle_world_orig = (SaddleWorldFn)(void *)w;
            saddle_export_orig = (SaddleExportFn)(void *)e;
            C->saddle_world = sr_lde_emit_detour_stub(&c, code_end, (const void *)&saddle_world_hook);
            C->saddle_export = sr_lde_emit_detour_stub(&c, code_end, (const void *)&saddle_export_hook);
            if (!C->saddle_world || !C->saddle_export) cave_err = 1;
        }
    }
    need_difflock =
        C->saddle_world || C->cWHEEL_DAMAGE || g_on[G_DIFFLOCK] || g_on[G_HIGH_GEAR_DOWNSHIFT] ||
        g_on[G_ENGINE_BRAKE] || g_on[G_REAL_AWD] || g_on[G_AUTO_AWD] || g_on[G_ROAD_LOAD] || g_on[G_SCOUT_FLOAT] ||
        g_on[G_AIR_STEER] || g_on[G_LOW_RANGE_CAP] || g_on[G_TORQUE_CONV] || g_on[G_STEER] || g_on[G_CRANE_LIFT] ||
        g_on[G_SMART_SHIFT] || g_on[G_IMPACT_RESHAPE] || g_chassis_skid_on || g_on[G_CORNER_SLIP] ||
        g_on[G_MUD_THRUST_FIX] || g_tflow_on || g_on[G_TERRAIN_SMOOTH] || g_on[G_TERRAIN_TOI] || g_on[G_WATER_ENTRY] ||
        g_on[G_MUD_ENTRY] || g_on[G_MUD_CONTACT] || g_offroad_prof ||
        (g_wheel_vtbl &&
         (g_on[G_SUSP_DYN] || g_skyhook_on || g_level_assist_on || g_frame_dynamic || g_frame_torsion_damping > 0.0f));
    if (need_difflock && L->s[S_DIFFLOCK_STEP].found && g_orig_brake_step) {
        C->cDIFFLOCK_STEP = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_DIFFLOCK_STEP, twk_resolve_target, tc,
                                         NULL, NULL, &cave_err);
    }
    if (C->cDIFFLOCK_STEP && C->cGEAR_PARAMS && low_trial_armed() && g_on[G_LOW_RANGE_CAP] && L->s[S_LOW_DRIVE].found) {
        C->cLOW_DRIVE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_LOW_DRIVE, twk_resolve_target, tc,
                                     L->s[S_LOW_DRIVE].site + 7, NULL, &cave_err);
    }
    if (C->cLOW_DRIVE && L->s[S_GEAR_COAST].found)
        C->cGEAR_COAST = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_GEAR_COAST, twk_resolve_target, tc,
                                      L->s[S_GEAR_COAST].site + 7, NULL, &cave_err);
    if (g_on[G_REAL_AWD] && g_awd_load_fuel && L->s[S_AWD_FUEL].found) {
        C->cAWD_FUEL = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_AWD_FUEL, twk_resolve_target, tc,
                                    L->s[S_AWD_FUEL].site + 10, NULL, &cave_err);
    }
    if (g_on[G_CAM_SPRING_ARM] && L->s[S_CAM_SPRING_ARM].found && g_cam_raycast_fn) {
        C->cCAM_SPRING_ARM = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_CAM_SPRING_ARM, twk_resolve_target, tc,
                                          L->s[S_CAM_SPRING_ARM].site + 0x285, NULL, &cave_err);
    }
    if (g_on[G_SMART_SHIFT] && g_shift_handover && L->s[S_SHIFT_HANDOVER].found) {
        unsigned char *site = L->s[S_SHIFT_HANDOVER].site;
        C->cSHIFT_HANDOVER = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_SHIFT_HANDOVER, twk_resolve_target, tc,
                                          site + 7, site + 12, &cave_err);
    }
    if ((g_offroad_prof || (g_soil_rut_limit && g_on[G_TERRAIN_SMOOTH])) && L->s[S_SOIL_WHEEL].state == ST_OLD &&
        L->s[S_SOIL_GATE].state == ST_OLD && L->s[S_SOIL_END].state == ST_OLD) {
        unsigned char *gate = L->s[S_SOIL_GATE].site;
        C->cSOIL_WHEEL = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_SOIL_WHEEL, twk_resolve_target, tc,
                                      L->s[S_SOIL_WHEEL].site + 0xed, gate - 0x651, &cave_err);
        C->cSOIL_GATE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_SOIL_GATE, twk_resolve_target, tc, gate + 6,
                                     NULL, &cave_err);
        C->cSOIL_END = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_SOIL_END, twk_resolve_target, tc,
                                    L->s[S_SOIL_END].site + 7, NULL, &cave_err);
    }
    if (g_offroad_prof && g_on[G_SMART_SHIFT] && L->s[S_SHIFT_TORQUE].found) {
        C->cSHIFT_TORQUE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_SHIFT_TORQUE, twk_resolve_target, tc,
                                        L->s[S_SHIFT_TORQUE].site + 8, NULL, &cave_err);
    }
    if (g_on[G_SMART_SHIFT] && L->s[S_SMART_SHIFT].found) {
        C->cSMART_SHIFT = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_SMART_SHIFT, twk_resolve_target, tc,
                                       L->s[S_SMART_SHIFT].site + 0x47, NULL, &cave_err);
    }
    if (g_on[G_TOW_ASSIST] && L->s[S_TOW_STUCK].found) {
        C->cTOW_STUCK = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_TOW_STUCK, twk_resolve_target, tc,
                                     L->s[S_TOW_STUCK].site + 14, NULL, &cave_err);
    }
    if (g_on[G_DEBRIS_IMPACT] && L->s[S_DEBRIS_IMP].found) {
        C->cDEBRIS_IMP = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_DEBRIS_IMP, twk_resolve_target, tc,
                                      L->s[S_DEBRIS_IMP].site + 11, NULL, &cave_err);
    }
    if ((g_on[G_WHEEL_SOFT_CLAMP] || g_on[G_IMPACT_RESHAPE]) && L->s[S_WHEEL_SOFT].found) {
        uint16_t ws_id = (g_on[G_WHEEL_SOFT_CLAMP] && g_on[G_IMPACT_RESHAPE])
                             ? TWCAVE_WHEEL_SOFT_BOTH
                             : (g_on[G_WHEEL_SOFT_CLAMP] ? TWCAVE_WHEEL_SOFT_CLAMP : TWCAVE_WHEEL_SOFT_RESHAPE);
        C->cWHEEL_SOFT = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, ws_id, twk_resolve_target, tc,
                                      L->s[S_WHEEL_SOFT].site + 10, L->s[S_WHEEL_SOFT].site + 0x97, &cave_err);
    }
    if (g_on[G_TOW_SNAP] && L->s[S_TOW_SNAP_GRACE].found) {
        C->cTOW_SNAP_GRACE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_TOW_SNAP_GRACE, twk_resolve_target, tc,
                                          NULL, NULL, &cave_err);
    }
    if (g_on[G_TOW_STEER_TRAIL] && L->s[S_TOW_STEER_TRAIL].found) {
        C->cTOW_STEER_TRAIL = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_TOW_STEER_TRAIL, twk_resolve_target,
                                           tc, L->s[S_TOW_STEER_TRAIL].site + 16, NULL, &cave_err);
    }
    if (g_on[G_HIGH_GEAR_DOWNSHIFT] && L->s[S_HGEAR_STALL].found) {
        C->cHGEAR_STALL = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_HGEAR_STALL, twk_resolve_target, tc,
                                       L->s[S_HGEAR_STALL].site + 13, L->s[S_HGEAR_STALL].site + 0x23A, &cave_err);
    }
    /* High-speed chassis phantom-thrust split (PushShare; credit: andizla / Next Gen Gameplay, GPL-3.0-only). */
    if (g_on[G_PUSH_SHARE] && L->s[S_PUSH_SHARE].found) {
        C->cPUSH_SHARE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_PUSH_SHARE, twk_resolve_target, tc,
                                      L->s[S_PUSH_SHARE].site + 0x32, NULL, &cave_err);
    }
    if (g_on[G_WHEEL_DIG_FPS] && L->s[S_WHEEL_DIG_FPS].found) {
        C->cWHEEL_DIG_FPS = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_WHEEL_DIG_FPS, twk_resolve_target, tc,
                                         L->s[S_WHEEL_DIG_FPS].site + 12, NULL, &cave_err);
    }
    if (g_on[G_TIRE_RADIUS] && L->s[S_SHIFT_TIRE_SCALE].found) {
        C->cSHIFT_TIRE_SCALE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_SHIFT_TIRE_SCALE, twk_resolve_target,
                                            tc, L->s[S_SHIFT_TIRE_SCALE].site + 9, NULL, &cave_err);
    }
    if (g_on[G_COCKPIT_SPEED_SHIFT] && L->s[S_COCKPIT_VEL].found) {
        C->cCOCKPIT_VEL = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_COCKPIT_VEL, twk_resolve_target, tc, NULL,
                                       NULL, &cave_err);
    }
    need_wheel_contact = g_on[G_FALLEN_TREE] || g_on[G_TIRE_PROG] || g_on[G_SEAM_WELD] || g_on[G_ASPHALT_SUPPORT] ||
                         g_on[G_IMPACT_RESHAPE] || g_on[G_STATIC_SURF] || g_on[G_WHEEL_SOFT_CLAMP] ||
                         g_chassis_skid_on || g_tflow_on || g_on[G_TERRAIN_SMOOTH] || g_offroad_prof;
    if (need_wheel_contact && L->s[S_WHEEL_SOFT_CB].found && g_orig_soft_contact_cb) {
        C->cWHEEL_CONTACT = sr_lde_emit_detour_stub(&c, code_end, (const void *)&wheel_contact_hook);
        if (!C->cWHEEL_CONTACT) cave_err = 1;
    }
    if (g_on[G_HIGHWAY_FRIC] && L->s[S_HIGHWAY_FRIC].found) {
        C->cHIGHWAY_FRIC = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_HIGHWAY_FRIC, twk_resolve_target, tc,
                                        L->s[S_HIGHWAY_FRIC].site + 0x20, NULL, &cave_err);
    }
    if (g_on[G_STEER] && g_steer_set_fn && L->s[S_STEER].found) {
        C->cSTEER = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_STEER, twk_resolve_target, tc,
                                 L->s[S_STEER].site + 12, NULL, &cave_err);
    }

    /* Function entry: like CONTACT_aniso, tail-jump into a Win64 C wrapper, no extra call frame. */
    g_orig_add_toi = NULL;
    if ((g_on[G_TERRAIN_TOI] || g_offroad_prof) && L->s[S_WHEEL_TERRAIN_TOI].found) {
        unsigned char *tramp = NULL;
        if (!sr_lde_emit_trampoline(&c, code_end, L->s[S_WHEEL_TERRAIN_TOI].site, 15u, &C->toi_len, &tramp) ||
            C->toi_len != 15u) {
            cave_err = 1;
        } else {
            g_orig_add_toi = (add_toi_fn)(void *)tramp;
            C->cWHEEL_TERRAIN_TOI = sr_lde_emit_detour_stub(&c, code_end, (const void *)&add_toi_filter_hook);
            if (!C->cWHEEL_TERRAIN_TOI) cave_err = 1;
        }
    }
    need_aniso =
        g_on[G_CORNER_SLIP] || (g_on[G_MUD_THRUST_FIX] && (g_mud_fric_rhs_cap > 0.0f || g_mud_fric_tau_floor > 0.01f));
    if (need_aniso && L->s[S_CONTACT_ANISO].found) {
        unsigned char *tramp = NULL;
        if (!sr_lde_emit_trampoline(&c, code_end, L->s[S_CONTACT_ANISO].site, 11u, &C->aniso_len, &tramp)) {
            cave_err = 1;
        } else {
            g_orig_contact_build_jac = (contact_build_jac_fn)(void *)tramp;
            C->cCONTACT_ANISO = sr_lde_emit_detour_stub(&c, code_end, (const void *)&contact_aniso_build_hook);
            if (!C->cCONTACT_ANISO) cave_err = 1;
        }
    } else {
        g_orig_contact_build_jac = NULL;
    }
    if (g_on[G_CORNER_SLIP] && !C->cCONTACT_ANISO && g_set_fric_fn && L->s[S_TIRE_FRIC].found) {
        C->cTIRE_FRIC = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_TIRE_FRIC, twk_resolve_target, tc,
                                     L->s[S_TIRE_FRIC].site + 9, NULL, &cave_err);
    }
    if (g_on[G_MUD_CONTACT] && L->s[S_MUD_CONTACT].found) {
        C->cMUD_CONTACT = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_MUD_CONTACT, twk_resolve_target, tc,
                                       L->s[S_MUD_CONTACT].site + 9, NULL, &cave_err);
    }
    if (g_on[G_MUD_THRUST_FIX] && L->s[S_MUD_THRUST_GATE].found && g_mud_thrust_skip_target) {
        C->cMUD_THRUST_GATE = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_MUD_THRUST_GATE, twk_resolve_target,
                                           tc, L->s[S_MUD_THRUST_GATE].site + 13, g_mud_thrust_skip_target, &cave_err);
    }
    if (g_on[G_ARTIC_STEER] && L->s[S_ARTIC_STEER].found) {
        C->cARTIC_STEER = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_ARTIC_STEER, twk_resolve_target, tc,
                                       L->s[S_ARTIC_STEER].site + 7, NULL, &cave_err);
    }
    if (g_on[G_SCOUT_FLOAT] && L->s[S_SCOUT_SNORKEL].found && g_find_truck_desc) {
        C->cSCOUT_SNORKEL = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_SCOUT_SNORKEL, twk_resolve_target, tc,
                                         L->s[S_SCOUT_SNORKEL].site + 9, NULL, &cave_err);
    }
    if (g_on[G_WATER_ENTRY] && g_water_body_ramp && L->s[S_WATER_BODY_RAMP].found) {
        C->cWATER_BODY_RAMP = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_WATER_BODY_RAMP, twk_resolve_target,
                                           tc, L->s[S_WATER_BODY_RAMP].site + 16, NULL, &cave_err);
    }
    if (g_on[G_IMPACT_RESHAPE] && L->s[S_CONTACT_HARD_CAP].found) {
        C->cCONTACT_HARD_CAP = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_CONTACT_HARD_CAP, twk_resolve_target,
                                            tc, L->s[S_CONTACT_HARD_CAP].site + 13, NULL, &cave_err);
    }

    if (material_ready(L)) {
        C->material_cb = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_MATERIAL_CB, twk_resolve_target, tc,
                                      (const void *)&material_cb_hook, NULL, &cave_err);
        if (!C->material_cb) return 0;
    }
    if (ref_ready(L)) {
        if (ref_trial_active()) {
            C->ref_slot = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_REF_SLOT, twk_resolve_target, tc,
                                       (const void *)&ref_slot_hook, L->s[S_REF_SLOT].site - 0x75fe, &cave_err);
            if (!C->ref_slot) return 0;
        }
        C->ref_begin = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_REF_CALL, twk_resolve_target, tc,
                                    (const void *)&ref_begin_hook, NULL, &cave_err);
        C->ref_load = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_REF_CALL, twk_resolve_target, tc,
                                   (const void *)&ref_load_hook, NULL, &cave_err);
        C->ref_draw = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_REF_CALL, twk_resolve_target, tc,
                                   (const void *)&ref_draw_hook, NULL, &cave_err);
        C->ref_end = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_REF_CALL, twk_resolve_target, tc,
                                  (const void *)&ref_end_hook, NULL, &cave_err);
        C->ref_upload = sr_cave_emit(&g_twk_cave_tbl, &c, code_end, TWCAVE_REF_UPLOAD, twk_resolve_target, tc,
                                     (const void *)&ref_upload_hook, (const void *)&g_ref_active, &cave_err);
        if (!C->ref_begin || !C->ref_load || !C->ref_draw || !C->ref_end || !C->ref_upload) return 0;
    }
    if (out_used) *out_used = (unsigned int)(c - m->code);
    if (cave_err || c > code_end) {
        if (err && errn) {
            char *p = err;
            p = ps(p, "cave emit/overflow err (used=");
            p = pu(p, (unsigned int)(c - m->code));
            p = ps(p, "/");
            p = pu(p, (unsigned int)m->code_size);
            p = ps(p, ")");
            *p = 0;
        }
        return 0;
    }
    return 1;
}

static unsigned char twk_sleep_thresh(void)
{
    int t = (int)floorf(6.0f * g_sleep_time_scale + 0.5f) - 1;
    if (t < 5) t = 5;
    if (t > 62) t = 62;
    return (unsigned char)t;
}

int twk_txn_prepare(const Locate *L, TwkMem *m, const TwkCaveSet *C, SrPatchTxn *txn, SrPatchRecord *recs,
                    unsigned int cap)
{
    TweaksConsts *tc = twk_consts(m);
    unsigned int skipped = 0;
    int ok = 1;

    sr_txn_init(txn, recs, cap);

    if (g_on[G_TILT_UNPACK]) {
        ok &= sr_txn_add_disp32(txn, S_TILT_UNPACK, L->s[S_TILT_UNPACK].site, &tc->tilt_unpack_cos);
    } else
        skipped++;
    if (g_on[G_TILT_STALL]) {
        ok &= sr_txn_add_disp32(txn, S_TILT_STALL, L->s[S_TILT_STALL].site, &tc->tilt_stall_cos);
    } else
        skipped++;
    if (g_on[G_AUTO_DOWNSHIFT]) {
        static const unsigned char b[2] = { 0x8B, 0xD6 };
        ok &= sr_txn_add_inline(txn, S_AUTO_DOWNSHIFT, L->s[S_AUTO_DOWNSHIFT].site, b, 2u);
    } else
        skipped++;
    if (g_on[G_FUEL]) {
        ok &= sr_txn_add_disp32(txn, S_FUEL_RATE, L->s[S_FUEL_RATE].site, &tc->fuel_rate);
        ok &= sr_txn_add_disp32(txn, S_FUEL_HUD, L->s[S_FUEL_HUD].site, &tc->fuel_hud);
    } else
        skipped += 2u;
    if (g_on[G_WATER_DMG]) {
        ok &= sr_txn_add_disp32(txn, S_WATER_DMG, L->s[S_WATER_DMG].site, &tc->water_dmg);
    } else
        skipped++;
    if (g_on[G_TOW_SNAP]) {
        ok &= sr_txn_add_disp32(txn, S_TOW_SNAP, L->s[S_TOW_SNAP].site, &tc->tow_snap_slack);
    } else
        skipped++;
    if (g_on[G_TOW_ASSIST]) {
        float neg_pull = -g_tow_pull_throttle;
        unsigned char pull_bytes[4];
        m_copy(pull_bytes, &neg_pull, 4u);
        ok &= sr_txn_add_inline(txn, S_TOW_PULL, L->s[S_TOW_PULL].site, pull_bytes, 4u);
    } else
        skipped++;
    if (g_on[G_WHEEL_SOFT_CLAMP]) {
        ok &= sr_txn_add_disp32(txn, S_WHEEL_STATIC_SOFT, L->s[S_WHEEL_STATIC_SOFT].site, &tc->wheel_stat_soft);
    } else
        skipped++;

    if (C->cDMG)
        ok &= sr_txn_add_rel32(txn, S_DMG, L->s[S_DMG].site, 18u, C->cDMG, 0);
    else
        skipped++;
    if (C->cDAMAGE_STORE)
        ok &= sr_txn_add_rel32(txn, S_DAMAGE_STORE, L->s[S_DAMAGE_STORE].site, 7u, C->cDAMAGE_STORE, 0);
    else
        skipped++;
    if (C->cWHEEL_DAMAGE)
        ok &= sr_txn_add_rel32(txn, S_WHEEL_DAMAGE, L->s[S_WHEEL_DAMAGE].site, 7u, C->cWHEEL_DAMAGE, 0);
    else
        skipped++;
    if (C->cDMG_COUPLED)
        ok &= sr_txn_add_rel32(txn, S_DMG_COUPLED, L->s[S_DMG_COUPLED].site, 12u, C->cDMG_COUPLED, 0);
    else
        skipped++;
    if (C->cRECOVER)
        ok &= sr_txn_add_rel32(txn, S_RECOVER, L->s[S_RECOVER].site, 5u, C->cRECOVER, 1);
    else
        skipped++;
    if (C->cRECOVER_LOOSE)
        ok &= sr_txn_add_rel32(txn, S_RECOVER_UNPACKED, L->s[S_RECOVER_UNPACKED].site, 6u, C->cRECOVER_LOOSE, 0);
    else
        skipped++;
    if (C->cAUTO_STEP_UP)
        ok &= sr_txn_add_rel32(txn, S_AUTO_STEP_UP, L->s[S_AUTO_STEP_UP].site, 10u, C->cAUTO_STEP_UP, 0);
    else
        skipped++;
    if (C->cWATER_PADDLE)
        ok &= sr_txn_add_rel32(txn, S_WATER_PADDLE, L->s[S_WATER_PADDLE].site, 17u, C->cWATER_PADDLE, 0);
    else
        skipped++;
    if (C->cGEAR_PARAMS)
        ok &= sr_txn_add_rel32(txn, S_GEAR_PARAMS, L->s[S_GEAR_PARAMS].site, C->gear_len, C->cGEAR_PARAMS, 0);
    else
        skipped++;

    if (g_on[G_TIRE_RADIUS] && L->s[S_ANGVEL_TRUNC].found) {
        static const unsigned char movaps_nop[11] = {
            0x0F, 0x28, 0xC8, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
        };
        ok &= sr_txn_add_inline(txn, S_ANGVEL_TRUNC, L->s[S_ANGVEL_TRUNC].site, movaps_nop, 11u);
    } else
        skipped++;

    if (C->cSHIFT_TIRE_SCALE)
        ok &= sr_txn_add_rel32(txn, S_SHIFT_TIRE_SCALE, L->s[S_SHIFT_TIRE_SCALE].site, 9u, C->cSHIFT_TIRE_SCALE, 0);
    else
        skipped++;
    if (C->cCRANE_IK)
        ok &= sr_txn_add_rel32(txn, S_CRANE_IK, L->s[S_CRANE_IK].site, C->crane_len, C->cCRANE_IK, 0);
    else
        skipped++;
    if (C->cQUICK_WINCH)
        ok &= sr_txn_add_rel32(txn, S_QUICK_WINCH, L->s[S_QUICK_WINCH].site, 14u, C->cQUICK_WINCH, 0);
    else
        skipped++;

    if (g_on[G_DIFFLOCK] && g_difflock_unify_open && L->s[S_OPENDIFF_FLOOR].found) {
        static const unsigned char nop3[3] = { 0x90, 0x90, 0x90 };
        ok &= sr_txn_add_inline(txn, S_OPENDIFF_FLOOR, L->s[S_OPENDIFF_FLOOR].site, nop3, 3u);
    } else
        skipped++;

    if (C->cGEAR_COAST) ok &= sr_txn_add_rel32(txn, S_GEAR_COAST, L->s[S_GEAR_COAST].site, 7u, C->cGEAR_COAST, 0);
    if (C->cLOW_DRIVE) ok &= sr_txn_add_rel32(txn, S_LOW_DRIVE, L->s[S_LOW_DRIVE].site, 7u, C->cLOW_DRIVE, 0);
    if (C->cDIFFLOCK_STEP)
        ok &= sr_txn_add_rel32(txn, S_DIFFLOCK_STEP, L->s[S_DIFFLOCK_STEP].site, 5u, C->cDIFFLOCK_STEP, 1);
    else
        skipped++;
    if (C->cAWD_FUEL)
        ok &= sr_txn_add_rel32(txn, S_AWD_FUEL, L->s[S_AWD_FUEL].site, 10u, C->cAWD_FUEL, 0);
    else
        skipped++;
    if (C->cCAM_SPRING_ARM)
        ok &= sr_txn_add_rel32(txn, S_CAM_SPRING_ARM, L->s[S_CAM_SPRING_ARM].site, 8u, C->cCAM_SPRING_ARM, 0);
    else
        skipped++;
    if (C->cSHIFT_HANDOVER)
        ok &= sr_txn_add_rel32(txn, S_SHIFT_HANDOVER, L->s[S_SHIFT_HANDOVER].site, 7u, C->cSHIFT_HANDOVER, 0);
    if (C->cSOIL_WHEEL) {
        ok &= sr_txn_add_rel32(txn, S_SOIL_GATE, L->s[S_SOIL_GATE].site, 6u, C->cSOIL_GATE, 0);
        ok &= sr_txn_add_rel32(txn, S_SOIL_END, L->s[S_SOIL_END].site, 7u, C->cSOIL_END, 0);
        ok &= sr_txn_add_rel32(txn, S_SOIL_WHEEL, L->s[S_SOIL_WHEEL].site, 11u, C->cSOIL_WHEEL, 0);
    }
    if (C->cSHIFT_TORQUE)
        ok &= sr_txn_add_rel32(txn, S_SHIFT_TORQUE, L->s[S_SHIFT_TORQUE].site, 8u, C->cSHIFT_TORQUE, 0);
    if (C->cSMART_SHIFT)
        ok &= sr_txn_add_rel32(txn, S_SMART_SHIFT, L->s[S_SMART_SHIFT].site, 8u, C->cSMART_SHIFT, 0);
    else
        skipped++;
    if (C->cTOW_STUCK)
        ok &= sr_txn_add_rel32(txn, S_TOW_STUCK, L->s[S_TOW_STUCK].site, 14u, C->cTOW_STUCK, 0);
    else
        skipped++;
    if (C->cDEBRIS_IMP)
        ok &= sr_txn_add_rel32(txn, S_DEBRIS_IMP, L->s[S_DEBRIS_IMP].site, 11u, C->cDEBRIS_IMP, 0);
    else
        skipped++;
    if (C->cWHEEL_SOFT)
        ok &= sr_txn_add_rel32(txn, S_WHEEL_SOFT, L->s[S_WHEEL_SOFT].site, 10u, C->cWHEEL_SOFT, 0);
    else
        skipped++;
    if (C->cTOW_SNAP_GRACE)
        ok &= sr_txn_add_rel32(txn, S_TOW_SNAP_GRACE, L->s[S_TOW_SNAP_GRACE].site, 17u, C->cTOW_SNAP_GRACE, 0);
    else
        skipped++;
    if (C->cTOW_STEER_TRAIL)
        ok &= sr_txn_add_rel32(txn, S_TOW_STEER_TRAIL, L->s[S_TOW_STEER_TRAIL].site, 16u, C->cTOW_STEER_TRAIL, 0);
    else
        skipped++;

    if (g_on[G_ENGINE_BRAKE] && g_fix_open_overspeed && L->s[S_OPEN_OVERSPEED].found) {
        static const unsigned char open_fix_bytes[11] = { 0x0F, 0x28, 0xC8, 0x90, 0x90, 0x90,
                                                          0x90, 0x90, 0x90, 0x90, 0x90 };
        ok &= sr_txn_add_inline(txn, S_OPEN_OVERSPEED, L->s[S_OPEN_OVERSPEED].site, open_fix_bytes, 11u);
    } else
        skipped++;

    if (C->cHGEAR_STALL)
        ok &= sr_txn_add_rel32(txn, S_HGEAR_STALL, L->s[S_HGEAR_STALL].site, 13u, C->cHGEAR_STALL, 0);
    else
        skipped++;
    if (C->cPUSH_SHARE)
        ok &= sr_txn_add_rel32(txn, S_PUSH_SHARE, L->s[S_PUSH_SHARE].site, 7u, C->cPUSH_SHARE, 0);
    else
        skipped++;
    if (C->cWHEEL_DIG_FPS)
        ok &= sr_txn_add_rel32(txn, S_WHEEL_DIG_FPS, L->s[S_WHEEL_DIG_FPS].site, 12u, C->cWHEEL_DIG_FPS, 0);
    else
        skipped++;
    if (C->cCOCKPIT_VEL)
        ok &= sr_txn_add_rel32(txn, S_COCKPIT_VEL, L->s[S_COCKPIT_VEL].site, 5u, C->cCOCKPIT_VEL, 1);
    else
        skipped++;
    if (C->cWHEEL_CONTACT)
        ok &= sr_txn_add_rel32(txn, S_WHEEL_SOFT_CB, L->s[S_WHEEL_SOFT_CB].site, 5u, C->cWHEEL_CONTACT, 1);
    else
        skipped++;
    if (C->cHIGHWAY_FRIC)
        ok &= sr_txn_add_rel32(txn, S_HIGHWAY_FRIC, L->s[S_HIGHWAY_FRIC].site, 8u, C->cHIGHWAY_FRIC, 0);
    else
        skipped++;
    if (C->cSTEER)
        ok &= sr_txn_add_rel32(txn, S_STEER, L->s[S_STEER].site, 12u, C->cSTEER, 0);
    else
        skipped++;
    if (C->curb_first && C->curb_batch) {
        ok &= sr_txn_add_rel32(txn, S_CURB_FIRST, L->s[S_CURB_FIRST].site, 7, C->curb_first, 0);
        ok &= sr_txn_add_rel32(txn, S_CURB_BATCH, L->s[S_CURB_BATCH].site, 5, C->curb_batch, 0);
    }
    if (C->saddle_world && C->saddle_export) {
        ok &= sr_txn_add_rel32(txn, S_SADDLE_EXPORT, L->s[S_SADDLE_EXPORT].site, 7, C->saddle_export, 0);
        ok &= sr_txn_add_rel32(txn, S_SADDLE_WORLD, L->s[S_SADDLE_WORLD].site, 5, C->saddle_world, 0);
    }
    if (C->cWHEEL_TERRAIN_TOI)
        ok &= sr_txn_add_rel32(txn, S_WHEEL_TERRAIN_TOI, L->s[S_WHEEL_TERRAIN_TOI].site, C->toi_len,
                               C->cWHEEL_TERRAIN_TOI, 0);
    if (C->cCONTACT_ANISO)
        ok &= sr_txn_add_rel32(txn, S_CONTACT_ANISO, L->s[S_CONTACT_ANISO].site, C->aniso_len, C->cCONTACT_ANISO, 0);
    else
        skipped++;
    if (C->cTIRE_FRIC)
        ok &= sr_txn_add_rel32(txn, S_TIRE_FRIC, L->s[S_TIRE_FRIC].site, 9u, C->cTIRE_FRIC, 0);
    else
        skipped++;
    if (C->cMUD_CONTACT) ok &= sr_txn_add_rel32(txn, S_MUD_CONTACT, L->s[S_MUD_CONTACT].site, 9u, C->cMUD_CONTACT, 0);
    if (C->cMUD_THRUST_GATE)
        ok &= sr_txn_add_rel32(txn, S_MUD_THRUST_GATE, L->s[S_MUD_THRUST_GATE].site, 13u, C->cMUD_THRUST_GATE, 0);
    else
        skipped++;
    if (C->cARTIC_STEER)
        ok &= sr_txn_add_rel32(txn, S_ARTIC_STEER, L->s[S_ARTIC_STEER].site, 7u, C->cARTIC_STEER, 0);
    else
        skipped++;

    if (C->cSCOUT_SNORKEL)
        ok &= sr_txn_add_rel32(txn, S_SCOUT_SNORKEL, L->s[S_SCOUT_SNORKEL].site, 9u, C->cSCOUT_SNORKEL, 0);
    else
        skipped++;

    if (g_on[G_WATER_ENTRY] && g_water_corner_sampling && L->s[S_WATER_AABB_FIX].found) {
        static const unsigned char j1 = 0x47, j2 = 0x34, j3 = 0x2B, j4 = 0x0A;
        unsigned char *s = L->s[S_WATER_AABB_FIX].site;
        ok &= sr_txn_add_inline(txn, S_WATER_AABB_FIX, s + 1, &j1, 1u);
        ok &= sr_txn_add_inline(txn, S_WATER_AABB_FIX, s + 0x14, &j2, 1u);
        ok &= sr_txn_add_inline(txn, S_WATER_AABB_FIX, s + 0x1D, &j3, 1u);
        ok &= sr_txn_add_inline(txn, S_WATER_AABB_FIX, s + 0x3E, &j4, 1u);
    } else
        skipped++;

    if (C->cWATER_BODY_RAMP)
        ok &= sr_txn_add_rel32(txn, S_WATER_BODY_RAMP, L->s[S_WATER_BODY_RAMP].site, 16u, C->cWATER_BODY_RAMP, 0);
    else
        skipped++;
    if (C->cCONTACT_HARD_CAP)
        ok &= sr_txn_add_rel32(txn, S_CONTACT_HARD_CAP, L->s[S_CONTACT_HARD_CAP].site, 13u, C->cCONTACT_HARD_CAP, 0);
    else
        skipped++;

    if ((g_chassis_skid_on || g_on[G_IMPACT_RESHAPE] || g_on[G_FALLEN_TREE]) && g_addon_contact_vtbl &&
        g_orig_addon_contact_cb) {
        ok &= sr_txn_add_vtbl64(txn, S_VT_ADDON_CONTACT, (void *)g_addon_contact_vtbl,
                                (uint64_t)(uintptr_t)&truck_body_contact_hook);
    } else
        skipped++;
    if ((g_on[G_IMPACT_RESHAPE] || g_on[G_FALLEN_TREE] || g_chassis_skid_on) && g_addon_contact_vtbl &&
        g_orig_addon_added_cb && g_ufloat8_from_float) {
        ok &= sr_txn_add_vtbl64(txn, S_VT_ADDON_TOI, (void *)(g_addon_contact_vtbl + 0x20),
                                (uint64_t)(uintptr_t)&truck_body_toi_added_hook);
    } else
        skipped++;
    if ((g_on[G_IMPACT_RESHAPE] || g_on[G_FALLEN_TREE] || g_offroad_prof) && g_wheel_contact_vtbl &&
        g_orig_wheel_added_cb) {
        ok &= sr_txn_add_vtbl64(txn, S_VT_WHEEL_TOI, (void *)(g_wheel_contact_vtbl + 0x20),
                                (uint64_t)(uintptr_t)&wheel_toi_added_hook);
    } else
        skipped++;

    {
        static const int deact_ids[7] = { S_DEACT_CMP_ST,  S_DEACT_CMP_MT1, S_DEACT_CMP_MT2, S_DEACT_CMP_JOB,
                                          S_DEACT_CMP_SP1, S_DEACT_CMP_SP2, S_DEACT_CMP_SP3 };
        unsigned char thresh = twk_sleep_thresh();
        int di;
        if (g_on[G_SLEEP_DELAY] && thresh > 5u) {
            for (di = 0; di < 7; di++) {
                int sid = deact_ids[di];
                if (L->s[sid].found)
                    ok &= sr_txn_add_inline(txn, sid, L->s[sid].site, &thresh, 1u);
                else
                    skipped++;
            }
        } else {
            skipped += 7u;
        }
    }

    if (g_on[G_WAKE_RADIUS] && L->s[S_PHYS_ACT_MARGIN].found) {
        ok &= sr_txn_add_disp32(txn, S_PHYS_ACT_MARGIN, L->s[S_PHYS_ACT_MARGIN].site, &tc->phys_act_margin);
    } else
        skipped++;

    if (g_on[G_WAKE_RADIUS] && L->s[S_CARGO_WAKE_ENTRY].found) {
        static const unsigned char d4 = 0xD4u;
        ok &= sr_txn_add_inline(txn, S_CARGO_WAKE_ENTRY, L->s[S_CARGO_WAKE_ENTRY].site, &d4, 1u);
    } else
        skipped++;

    if (g_on[G_TRAILER_DETACH] && L->s[S_TRAILER_BREAK_RAMP].found && L->s[S_TRAILER_BREAK_REMOTE].found &&
        L->s[S_TRAILER_BREAK_SET].found) {
        ok &= sr_txn_add_disp32(txn, S_TRAILER_BREAK_RAMP, L->s[S_TRAILER_BREAK_RAMP].site, &tc->trailer_break_thresh);
        ok &= sr_txn_add_disp32(txn, S_TRAILER_BREAK_REMOTE, L->s[S_TRAILER_BREAK_REMOTE].site,
                                &tc->trailer_break_thresh);
        ok &= sr_txn_add_disp32(txn, S_TRAILER_BREAK_SET, L->s[S_TRAILER_BREAK_SET].site, &tc->trailer_break_thresh);
    } else
        skipped += 3u;

    if (C->material_cb)
        ok &= sr_txn_add_rel32(txn, S_MATERIAL_CB, L->s[S_MATERIAL_CB].site, 5u, C->material_cb, 1);
    else
        skipped++;
    if (C->ref_begin) {
        if (C->ref_slot) ok &= sr_txn_add_rel32(txn, S_REF_SLOT, L->s[S_REF_SLOT].site, 5u, C->ref_slot, 1);
        ok &= sr_txn_add_rel32(txn, S_REF_UPLOAD, L->s[S_REF_UPLOAD].site, 7u, C->ref_upload, 1);
        ok &= sr_txn_add_rel32(txn, S_REF_END, L->s[S_REF_END].site, 5u, C->ref_end, 1);
        ok &= sr_txn_add_rel32(txn, S_REF_LOAD, L->s[S_REF_LOAD].site, 5u, C->ref_load, 1);
        ok &= sr_txn_add_rel32(txn, S_REF_DRAW, L->s[S_REF_DRAW].site, 5u, C->ref_draw, 1);
        ok &= sr_txn_add_rel32(txn, S_REF_BEGIN, L->s[S_REF_BEGIN].site, 5u, C->ref_begin, 1);
    } else
        skipped += 5u;
    txn->skipped = skipped;
    if (!ok) return 0;
    return 1;
}

int twk_txn_commit(SrPatchTxn *txn, int freeze_threads)
{
    if (!sr_txn_commit(txn, freeze_threads)) {
        char buf[160], *p = buf;
        const char *sname = "unknown";
        if (txn->failed_site_idx >= 0 && txn->failed_site_idx < S_COUNT)
            sname = g_twk_sites[txn->failed_site_idx].name;
        else if (txn->failed_site_idx == S_VT_ADDON_CONTACT)
            sname = "VT_addon_contact";
        else if (txn->failed_site_idx == S_VT_ADDON_TOI)
            sname = "VT_addon_toi";
        else if (txn->failed_site_idx == S_VT_WHEEL_TOI)
            sname = "VT_wheel_toi";
        p = ps(p, "[FAIL] txn commit failed at ");
        p = ps(p, sname);
        if (txn->applied) p = ps(p, " (rollback incomplete)");
        *p = 0;
        log_line(buf);
        return 0;
    }
    return 1;
}

int twk_txn_unpatch(SrPatchTxn *txn, TwkMem *m, int freeze_threads)
{
    volatile LONG *inflight = (m && m->state) ? &twk_state(m)->hook_inflight : NULL;
    int attached = txn->applied != 0u;
    int ok = sr_txn_unpatch(txn, m ? m->code : NULL, m ? m->code_size : 0u, inflight, freeze_threads);
    if (attached && ok) twk_end_sampling();
    return ok;
}
