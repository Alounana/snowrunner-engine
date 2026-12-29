#include "tweaks_internal.h"

/* ------------------------------------------------------------------ */
/* Core & optional PE pattern scanner + optional module location      */
/* ------------------------------------------------------------------ */

int twk_site_unavailable(const Locate *L, int i)
{
    return !L->s[i].found &&
           (i == S_CURB_FIRST || i == S_CURB_BATCH || i == S_GEAR_COAST || i == S_LOW_DRIVE || i == S_SADDLE_WORLD ||
            i == S_SADDLE_EXPORT || i == S_DMG || i == S_DMG_COUPLED || i == S_RECOVER || i == S_RECOVER_UNPACKED ||
            (i >= S_SOIL_WHEEL && i <= S_MUD_CONTACT) || (i >= S_REF_BEGIN && i <= S_REF_SLOT) || i == S_MATERIAL_CB);
}

int find_core(unsigned char *base, unsigned int img, Locate *L, char *err, unsigned int errn)
{
    static const int idx[] = { S_TILT_UNPACK,        S_TILT_STALL,
                               S_AUTO_DOWNSHIFT,     S_AUTO_STEP_UP,
                               S_FUEL_RATE,          S_FUEL_HUD,
                               S_WATER_DMG,          S_WATER_PADDLE,
                               S_GEAR_PARAMS,        S_ANGVEL_TRUNC,
                               S_CRANE_IK,           S_QUICK_WINCH,
                               S_DIFFLOCK_STEP,      S_OPENDIFF_FLOOR,
                               S_AWD_FUEL,           S_CAM_SPRING_ARM,
                               S_SMART_SHIFT,        S_TOW_STUCK,
                               S_TOW_PULL,           S_DEBRIS_IMP,
                               S_WHEEL_SOFT,         S_TOW_SNAP,
                               S_TOW_SNAP_GRACE,     S_TOW_STEER_TRAIL,
                               S_OPEN_OVERSPEED,     S_HGEAR_STALL,
                               S_PUSH_SHARE,         S_WHEEL_DIG_FPS,
                               S_WHEEL_STATIC_SOFT,  S_SHIFT_TIRE_SCALE,
                               S_COCKPIT_VEL,        S_WHEEL_SOFT_CB,
                               S_HIGHWAY_FRIC,       S_STEER,
                               S_TIRE_FRIC,          S_ARTIC_STEER,
                               S_SCOUT_SNORKEL,      S_WATER_AABB_FIX,
                               S_WATER_BODY_RAMP,    S_CONTACT_HARD_CAP,
                               S_CONTACT_ANISO,      S_MUD_THRUST_GATE,
                               S_DEACT_CMP_ST,       S_DEACT_CMP_MT1,
                               S_DEACT_CMP_MT2,      S_DEACT_CMP_JOB,
                               S_DEACT_CMP_SP1,      S_PHYS_ACT_MARGIN,
                               S_CARGO_WAKE_ENTRY,   S_WHEEL_TERRAIN_TOI,
                               S_SHIFT_TORQUE,       S_SHIFT_HANDOVER,
                               S_TRAILER_BREAK_RAMP, S_TRAILER_BREAK_REMOTE,
                               S_TRAILER_BREAK_SET,  S_SOIL_WHEEL,
                               S_SOIL_GATE,          S_SOIL_END,
                               S_WHEEL_DAMAGE,       S_MUD_CONTACT,
                               S_SADDLE_WORLD,       S_SADDLE_EXPORT,
                               S_LOW_DRIVE,          S_GEAR_COAST,
                               S_CURB_FIRST,         S_CURB_BATCH };
    static const char *desc_fn_pat_str =
        "48 83 EC 28 4C 8B C1 48 8D 54 24 38 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
        "48 8B 44 24 38 48 3B 05 ?? ?? ?? ?? 74 1B 48 83 C0 30 74 15 8B 00 48 69 C0 88 02 00 00";
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat bpats[80];
    unsigned char *bhits[80];
    int bcnts[80];
    unsigned int k, n_idx = (unsigned int)(sizeof(idx) / sizeof(idx[0]));

    _Static_assert(sizeof(idx) / sizeof(idx[0]) + 1 <= sizeof(bpats) / sizeof(bpats[0]), "batch capacity");
    if (!text_range(base, &text, &tlen)) {
        err[0] = 0;
        (void)errn;
        return 0;
    }
    for (k = 0; k < n_idx; k++) {
        if (!pat_parse(g_twk_sites[idx[k]].pat, &bpats[k])) return 0;
    }
    if (!pat_parse(desc_fn_pat_str, &bpats[n_idx])) return 0;
    pat_find_batch(bpats, (int)(n_idx + 1u), text, tlen, bhits, bcnts);

    for (k = 0; k < n_idx; k++) {
        int i = idx[k];
        if (bcnts[k] != 1) {
            L->s[i] = (Found){ 0 };
            if (twk_site_unavailable(L, i)) continue;
            char *p = err;
            p = ps(p, "pattern ");
            p = ps(p, g_twk_sites[i].name);
            p = ps(p, " matched ");
            p = pu(p, (unsigned int)bcnts[k]);
            p = ps(p, " times (need exactly 1)");
            *p = 0;
            return 0;
        }
        L->s[i].site = bhits[k] + g_twk_sites[i].off;
        L->s[i].found = 1;
    }

    Found *first = &L->s[S_CURB_FIRST], *batch = &L->s[S_CURB_BATCH];
    if (first->found && (first->site != base + 0x194b660 || !hexcmp(first->site, "488bc448895808", 7)))
        *first = (Found){ 0 };
    if (batch->found && (batch->site != base + 0x196db00 || !hexcmp(batch->site, "4889542410", 5)))
        *batch = (Found){ 0 };
    if (first->found) first->state = ST_OLD;
    if (batch->found) batch->state = ST_OLD;
    L->curb = curb_requested() && first->found && batch->found;
    Found *low = &L->s[S_LOW_DRIVE];
    if (low->found) {
        if (low->site != base + 0xc42b2d || !hexcmp(base + 0xc41cb0, "e85b000000", 5) ||
            !hexcmp(base + 0xc41d1e, "488da8b8feffff4881ec10020000", 14))
            *low = (Found){ 0 };
        else
            low->state = hexcmp(low->site, "488b5f18488bcb", 7) ? ST_OLD : low->site[0] == 0xe9 ? ST_NEW : ST_BAD;
    }
    Found *coast = &L->s[S_GEAR_COAST];
    if (coast->found) {
        if (!low->found || coast->site != base + 0xc42d5b)
            *coast = (Found){ 0 };
        else
            coast->state = hexcmp(coast->site, "488b5f18488bcb", 7) ? ST_OLD : coast->site[0] == 0xe9 ? ST_NEW : ST_BAD;
    }
    Found *world = &L->s[S_SADDLE_WORLD], *export_site = &L->s[S_SADDLE_EXPORT];
    if (world->found)
        world->state = hexcmp(world->site, "48895c2408", 5) ? ST_OLD : world->site[0] == 0xe9 ? ST_NEW : ST_BAD;
    if (export_site->found)
        export_site->state = hexcmp(export_site->site, "488bc44c894820", 7) ? ST_OLD
                             : export_site->site[0] == 0xe9                 ? ST_NEW
                                                                            : ST_BAD;
    L->saddle =
        world->found && export_site->found && world->site == base + 0x193c4d0 && export_site->site == base + 0x3c7290;
    Found *mud = &L->s[S_MUD_CONTACT];
    if (mud->found) {
        unsigned char *p = mud->site;
        if ((SIZE_T)(p - text) < 52 || !hexcmp(p - 48, "837e3c69752a", 6) || !hexcmp(p - 52, "410f28f2", 4))
            *mud = (Found){ 0 };
        else
            mud->state = hexcmp(p, "f3440f119778010000", 9) ? ST_OLD : p[0] == 0xe9 ? ST_NEW : ST_BAD;
    }
    /* Only the wheel queue, after its directional correction. Verify the
     * stack event and wheel body source as well as the overwritten load. */
    Found *damage = &L->s[S_WHEEL_DAMAGE];
    if (damage->found) {
        unsigned char *p = damage->site;
        if ((SIZE_T)(p - text) < 0x1e3u || !hexcmp(p - 0x1e3, "488b5218488d4c2460e8", 10) ||
            !hexcmp(p - 0x2f, "f30f1045880f2fc2", 8) || !hexcmp(p, "4c8ba7b8000000", 7))
            *damage = (Found){ 0 };
        else
            damage->state = ST_OLD;
    }
    /* Optional, indivisible diagnostic. Only the verified frame layout is supported.
     * In particular, leave the adjacent 240Hz body path completely independent. */
    Found *wheel = &L->s[S_SOIL_WHEEL], *gate = &L->s[S_SOIL_GATE], *end = &L->s[S_SOIL_END];
    wheel->state = gate->state = end->state = ST_BAD;
    if (img > 0xd414e0 && wheel->site == base + 0xd413ed && gate->site == base + 0xd13861 &&
        end->site == base + 0xd13af3 && hexcmp(base + 0xd414d5, "e8361dfdff488b7c2470", 10) &&
        hexcmp(base + 0xd13210, "488bc448895010488948085556574154415541564157488d68a84881ec20010000", 33) &&
        hexcmp(base + 0xd13282, "488d0577eed8014889442468", 12)) {
        if (hexcmp(wheel->site, "0f28d5488d542440488bce", 11) && hexcmp(gate->site, "f30f2cc03bf0", 6) &&
            hexcmp(end->site, "488d0d06e6d801", 7))
            wheel->state = gate->state = end->state = ST_OLD;
        else if (wheel->site[0] == 0xe9 && gate->site[0] == 0xe9 && end->site[0] == 0xe9)
            wheel->state = gate->state = end->state = ST_NEW;
    }
    if (!wheel->state || !gate->state || !end->state) {
        *wheel = *gate = *end = (Found){ 0 };
    }
    L->s[S_TILT_UNPACK].state = state_disp_u32(base, img, L->s[S_TILT_UNPACK].site, FB_050, 0, 0, 1);
    L->s[S_TILT_STALL].state = state_disp_u32(base, img, L->s[S_TILT_STALL].site, FB_010, 0, 0, 1);

    if (hexcmp(L->s[S_AUTO_DOWNSHIFT].site, "8bd5", 2))
        L->s[S_AUTO_DOWNSHIFT].state = ST_OLD;
    else if (hexcmp(L->s[S_AUTO_DOWNSHIFT].site, "8bd6", 2))
        L->s[S_AUTO_DOWNSHIFT].state = ST_NEW;
    else
        L->s[S_AUTO_DOWNSHIFT].state = ST_BAD;

    g_set_gear_fn = NULL;
    if (hexcmp(L->s[S_AUTO_STEP_UP].site, "8bd3488bcf", 5) && L->s[S_AUTO_STEP_UP].site[5] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        m_copy(&rel, L->s[S_AUTO_STEP_UP].site + 6, 4);
        tgt = L->s[S_AUTO_STEP_UP].site + 10 + rel;
        if (image_ok(base, img, tgt, 8) && hexcmp(tgt, "4889742410", 5)) {
            g_set_gear_fn = tgt;
            L->s[S_AUTO_STEP_UP].state = ST_OLD;
        } else {
            L->s[S_AUTO_STEP_UP].state = ST_BAD;
        }
    } else if (L->s[S_AUTO_STEP_UP].site[0] == 0xE9) {
        L->s[S_AUTO_STEP_UP].state = ST_NEW;
    } else {
        L->s[S_AUTO_STEP_UP].state = ST_BAD;
    }

    L->s[S_FUEL_RATE].state = state_disp_u32(base, img, L->s[S_FUEL_RATE].site, FB_1_60, 0, 0, 1);
    L->s[S_FUEL_HUD].state = state_disp_u32(base, img, L->s[S_FUEL_HUD].site, FB_60, 0, 0, 1);
    L->s[S_WATER_DMG].state = state_disp_u32(base, img, L->s[S_WATER_DMG].site, FB_80, 0, 0, 1);

    if (hexcmp(L->s[S_WATER_PADDLE].site, "f30f59c8f30f598fa0000000", 12))
        L->s[S_WATER_PADDLE].state = ST_OLD;
    else if (L->s[S_WATER_PADDLE].site[0] == 0xE9)
        L->s[S_WATER_PADDLE].state = ST_NEW;
    else
        L->s[S_WATER_PADDLE].state = ST_BAD;

    if (hexcmp(L->s[S_GEAR_PARAMS].site, "48895c2408", 5))
        L->s[S_GEAR_PARAMS].state = ST_OLD;
    else if (L->s[S_GEAR_PARAMS].site[0] == 0xE9)
        L->s[S_GEAR_PARAMS].state = ST_NEW;
    else
        L->s[S_GEAR_PARAMS].state = ST_BAD;

    if (hexcmp(L->s[S_ANGVEL_TRUNC].site, "f30f2cc0660f6ec80f5bc9", 11))
        L->s[S_ANGVEL_TRUNC].state = ST_OLD;
    else if (hexcmp(L->s[S_ANGVEL_TRUNC].site, "0f28c89090909090909090", 11))
        L->s[S_ANGVEL_TRUNC].state = ST_NEW;
    else
        L->s[S_ANGVEL_TRUNC].state = ST_BAD;

    if (hexcmp(L->s[S_CRANE_IK].site, "488bc448894808", 7))
        L->s[S_CRANE_IK].state = ST_OLD;
    else if (L->s[S_CRANE_IK].site[0] == 0xE9)
        L->s[S_CRANE_IK].state = ST_NEW;
    else
        L->s[S_CRANE_IK].state = ST_BAD;

    g_qw_plants_beg_ptr = NULL;
    g_qw_plants_end_ptr = NULL;
    {
        unsigned char *qs = L->s[S_QUICK_WINCH].site;
        if (hexcmp(qs, "f30f58e048be6766666666666666", 14))
            L->s[S_QUICK_WINCH].state = ST_OLD;
        else if (qs[0] == 0xE9)
            L->s[S_QUICK_WINCH].state = ST_NEW;
        else
            L->s[S_QUICK_WINCH].state = ST_BAD;

        if (L->s[S_QUICK_WINCH].state != ST_BAD) {
            if (image_ok(base, img, qs + 0x2A, 17) && hexcmp(qs + 0x2A, "4c8b1d", 3) &&
                hexcmp(qs + 0x34, "488b1d", 3)) {
                int32_t d_end, d_beg;
                uintptr_t *p_end, *p_beg;
                m_copy(&d_end, qs + 0x2D, 4);
                m_copy(&d_beg, qs + 0x37, 4);
                p_end = (uintptr_t *)(qs + 0x2A + 7 + d_end);
                p_beg = (uintptr_t *)(qs + 0x34 + 7 + d_beg);
                if (image_ok(base, img, (unsigned char *)p_end, sizeof(uintptr_t)) &&
                    image_ok(base, img, (unsigned char *)p_beg, sizeof(uintptr_t))) {
                    g_qw_plants_end_ptr = p_end;
                    g_qw_plants_beg_ptr = p_beg;
                } else {
                    L->s[S_QUICK_WINCH].state = ST_BAD;
                }
            } else {
                L->s[S_QUICK_WINCH].state = ST_BAD;
            }
        }
    }

    g_orig_brake_step = NULL;
    if (L->s[S_DIFFLOCK_STEP].site[0] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        m_copy(&rel, L->s[S_DIFFLOCK_STEP].site + 1, 4);
        tgt = L->s[S_DIFFLOCK_STEP].site + 5 + rel;
        if (image_ok(base, img, tgt, 8)) {
            g_orig_brake_step = (brake_step_fn)(void *)tgt;
            L->s[S_DIFFLOCK_STEP].state = ST_OLD;
        } else {
            L->s[S_DIFFLOCK_STEP].state = ST_NEW;
        }
    } else {
        L->s[S_DIFFLOCK_STEP].state = ST_BAD;
    }

    if (hexcmp(L->s[S_OPENDIFF_FLOOR].site, "0f28e3", 3))
        L->s[S_OPENDIFF_FLOOR].state = ST_OLD;
    else if (hexcmp(L->s[S_OPENDIFF_FLOOR].site, "909090", 3))
        L->s[S_OPENDIFF_FLOOR].state = ST_NEW;
    else
        L->s[S_OPENDIFF_FLOOR].state = ST_BAD;

    if (hexcmp(L->s[S_AWD_FUEL].site, "7408f30f59b3400e0000", 10))
        L->s[S_AWD_FUEL].state = ST_OLD;
    else if (L->s[S_AWD_FUEL].site[0] == 0xE9)
        L->s[S_AWD_FUEL].state = ST_NEW;
    else
        L->s[S_AWD_FUEL].state = ST_BAD;

    g_cam_raycast_fn = NULL;
    g_get_phys_mgr_fn = NULL;
    g_world_cast_ray_fn = NULL;
    g_orig_cam_add_hit = NULL;
    g_orig_cam_dtor = NULL;
    g_static_cam_vft[0] = NULL;
    g_static_cam_vft[1] = NULL;
    if (hexcmp(L->s[S_CAM_SPRING_ARM].site, "f30f108390010000", 8)) {
        unsigned char *s = L->s[S_CAM_SPRING_ARM].site;
        if (image_ok(base, img, s + 0x103, 5) && s[0x103] == 0xE8) {
            int32_t rel1, rel2;
            unsigned char *fn1, *fn2;
            m_copy(&rel1, s + 0x104, 4);
            fn1 = s + 0x108 + rel1;
            if (image_ok(base, img, fn1 + 0x111, 5) && fn1[0x111] == 0xE8) {
                m_copy(&rel2, fn1 + 0x112, 4);
                fn2 = fn1 + 0x116 + rel2;
                if (image_ok(base, img, fn2, 0xD0) && hexcmp(fn2, "4055488d6c24b94881ece0000000", 14)) {
                    g_cam_raycast_fn = (cam_raycast_fn)(void *)fn2;
                    if (fn2[0x6D] == 0xE8 && fn2[0xA4] == 0x48 && fn2[0xA5] == 0x8D && fn2[0xA6] == 0x05 &&
                        fn2[0xC8] == 0xE8) {
                        int32_t rel_pm, disp_vft, rel_cast;
                        unsigned char *pm_ea, *vft_ea, *cast_ea;
                        m_copy(&rel_pm, fn2 + 0x6E, 4);
                        m_copy(&disp_vft, fn2 + 0xA7, 4);
                        m_copy(&rel_cast, fn2 + 0xC9, 4);
                        pm_ea = fn2 + 0x72 + rel_pm;
                        vft_ea = fn2 + 0xAB + disp_vft;
                        cast_ea = fn2 + 0xCD + rel_cast;
                        if (image_ok(base, img, pm_ea, 4) && image_ok(base, img, vft_ea, 16) &&
                            image_ok(base, img, cast_ea, 4)) {
                            void *vft0 = NULL, *vft1 = NULL;
                            m_copy(&vft0, vft_ea, 8);
                            m_copy(&vft1, vft_ea + 8, 8);
                            if (vft0 && vft1) {
                                g_get_phys_mgr_fn = (get_phys_mgr_fn)(void *)pm_ea;
                                g_orig_cam_add_hit = (cam_add_hit_fn)vft0;
                                g_orig_cam_dtor = vft1;
                                g_world_cast_ray_fn = (world_cast_ray_fn)(void *)cast_ea;
                            }
                        }
                    }
                    L->s[S_CAM_SPRING_ARM].state = ST_OLD;
                } else
                    L->s[S_CAM_SPRING_ARM].state = ST_BAD;
            } else
                L->s[S_CAM_SPRING_ARM].state = ST_BAD;
        } else
            L->s[S_CAM_SPRING_ARM].state = ST_BAD;
    } else if (L->s[S_CAM_SPRING_ARM].site[0] == 0xE9) {
        L->s[S_CAM_SPRING_ARM].state = ST_NEW;
    } else {
        L->s[S_CAM_SPRING_ARM].state = ST_BAD;
    }

    if (hexcmp(L->s[S_SHIFT_HANDOVER].site, "4489aeb4000000", 7))
        L->s[S_SHIFT_HANDOVER].state = ST_OLD;
    else if (L->s[S_SHIFT_HANDOVER].site[0] == 0xE9)
        L->s[S_SHIFT_HANDOVER].state = ST_NEW;
    else
        L->s[S_SHIFT_HANDOVER].state = ST_BAD;
    if (hexcmp(L->s[S_SHIFT_TORQUE].site, "410f28c2410f54c0", 8))
        L->s[S_SHIFT_TORQUE].state = ST_OLD;
    else if (L->s[S_SHIFT_TORQUE].site[0] == 0xE9)
        L->s[S_SHIFT_TORQUE].state = ST_NEW;
    else
        L->s[S_SHIFT_TORQUE].state = ST_BAD;
    if (hexcmp(L->s[S_SMART_SHIFT].site, "8b87e00000003bc6", 8))
        L->s[S_SMART_SHIFT].state = ST_OLD;
    else if (L->s[S_SMART_SHIFT].site[0] == 0xE9)
        L->s[S_SMART_SHIFT].state = ST_NEW;
    else
        L->s[S_SMART_SHIFT].state = ST_BAD;

    if (hexcmp(L->s[S_TOW_STUCK].site, "f30f108590000000", 8))
        L->s[S_TOW_STUCK].state = ST_OLD;
    else if (L->s[S_TOW_STUCK].site[0] == 0xE9)
        L->s[S_TOW_STUCK].state = ST_NEW;
    else
        L->s[S_TOW_STUCK].state = ST_BAD;

    {
        float neg_pull = -g_tow_pull_throttle, cur_pull = 0.0f;
        unsigned int u_pull = 0, u_cur = 0;
        m_copy(&u_pull, &neg_pull, 4);
        rd_u32(L->s[S_TOW_PULL].site, &u_cur);
        m_copy(&cur_pull, &u_cur, 4);
        if (u_cur == 0xBE99999Au)
            L->s[S_TOW_PULL].state = ST_OLD;
        else if (u_cur == u_pull || (isfinite(cur_pull) && cur_pull <= -0.30f && cur_pull >= -1.0f))
            L->s[S_TOW_PULL].state = ST_NEW;
        else
            L->s[S_TOW_PULL].state = ST_BAD;
    }

    if (hexcmp(L->s[S_DEBRIS_IMP].site, "488bc34c8d9c2480000000", 11))
        L->s[S_DEBRIS_IMP].state = ST_OLD;
    else if (L->s[S_DEBRIS_IMP].site[0] == 0xE9)
        L->s[S_DEBRIS_IMP].state = ST_NEW;
    else
        L->s[S_DEBRIS_IMP].state = ST_BAD;

    if (hexcmp(L->s[S_WHEEL_SOFT].site, "410f2ff20f838d000000", 10))
        L->s[S_WHEEL_SOFT].state = ST_OLD;
    else if (L->s[S_WHEEL_SOFT].site[0] == 0xE9)
        L->s[S_WHEEL_SOFT].state = ST_NEW;
    else
        L->s[S_WHEEL_SOFT].state = ST_BAD;

    {
        float f_snap = 2.5f * g_tow_snap_mult;
        unsigned int u_snap = 0;
        m_copy(&u_snap, &f_snap, 4);
        L->s[S_TOW_SNAP].state = state_disp_u32(base, img, L->s[S_TOW_SNAP].site, 0x40200000u, u_snap, 1, 1);
    }

    if (hexcmp(L->s[S_TOW_SNAP_GRACE].site, "f3440f58c60f28b42450010000450f2fd0", 17))
        L->s[S_TOW_SNAP_GRACE].state = ST_OLD;
    else if (L->s[S_TOW_SNAP_GRACE].site[0] == 0xE9)
        L->s[S_TOW_SNAP_GRACE].state = ST_NEW;
    else
        L->s[S_TOW_SNAP_GRACE].state = ST_BAD;

    if (hexcmp(L->s[S_TOW_STEER_TRAIL].site, "f30f118590000000f30f118d94000000", 16))
        L->s[S_TOW_STEER_TRAIL].state = ST_OLD;
    else if (L->s[S_TOW_STEER_TRAIL].site[0] == 0xE9)
        L->s[S_TOW_STEER_TRAIL].state = ST_NEW;
    else
        L->s[S_TOW_STEER_TRAIL].state = ST_BAD;

    if (hexcmp(L->s[S_OPEN_OVERSPEED].site, "f30f104c2454f3410f5ccd", 11))
        L->s[S_OPEN_OVERSPEED].state = ST_OLD;
    else if (hexcmp(L->s[S_OPEN_OVERSPEED].site, "0f28c89090909090909090", 11))
        L->s[S_OPEN_OVERSPEED].state = ST_NEW;
    else
        L->s[S_OPEN_OVERSPEED].state = ST_BAD;

    g_dmg_stall_flag_ptr = NULL;
    {
        unsigned char *hs = L->s[S_HGEAR_STALL].site;
        if (hexcmp(hs, "0f2f0d", 3) && hexcmp(hs + 7, "0f86", 2))
            L->s[S_HGEAR_STALL].state = ST_OLD;
        else if (hs[0] == 0xE9)
            L->s[S_HGEAR_STALL].state = ST_NEW;
        else
            L->s[S_HGEAR_STALL].state = ST_BAD;

        if (L->s[S_HGEAR_STALL].state != ST_BAD) {
            if (image_ok(base, img, hs - 0x55, 8) && hexcmp(hs - 0x55, "f30f1005", 4)) {
                int32_t d;
                const float *fp;
                m_copy(&d, hs - 0x55 + 4, 4);
                fp = (const float *)(hs - 0x55 + 8 + d);
                if (image_ok(base, img, (unsigned char *)fp, 4))
                    g_dmg_stall_flag_ptr = fp;
                else
                    L->s[S_HGEAR_STALL].state = ST_BAD;
            } else {
                L->s[S_HGEAR_STALL].state = ST_BAD;
            }
        }
    }

    if (hexcmp(L->s[S_PUSH_SHARE].site, "0f28c60fc6c000", 7))
        L->s[S_PUSH_SHARE].state = ST_OLD;
    else if (L->s[S_PUSH_SHARE].site[0] == 0xE9)
        L->s[S_PUSH_SHARE].state = ST_NEW;
    else
        L->s[S_PUSH_SHARE].state = ST_BAD;

    if (hexcmp(L->s[S_WHEEL_DIG_FPS].site, "b9feff0000662188d4010000", 12))
        L->s[S_WHEEL_DIG_FPS].state = ST_OLD;
    else if (L->s[S_WHEEL_DIG_FPS].site[0] == 0xE9)
        L->s[S_WHEEL_DIG_FPS].state = ST_NEW;
    else
        L->s[S_WHEEL_DIG_FPS].state = ST_BAD;

    L->s[S_WHEEL_STATIC_SOFT].state = state_disp_u32(base, img, L->s[S_WHEEL_STATIC_SOFT].site, 0x41200000u, 0, 0, 1);

    if (hexcmp(L->s[S_SHIFT_TIRE_SCALE].site, "f3440f1005", 5))
        L->s[S_SHIFT_TIRE_SCALE].state = ST_OLD;
    else if (L->s[S_SHIFT_TIRE_SCALE].site[0] == 0xE9)
        L->s[S_SHIFT_TIRE_SCALE].state = ST_NEW;
    else
        L->s[S_SHIFT_TIRE_SCALE].state = ST_BAD;

    if (L->s[S_COCKPIT_VEL].site[0] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        m_copy(&rel, L->s[S_COCKPIT_VEL].site + 1, 4);
        tgt = L->s[S_COCKPIT_VEL].site + 5 + rel;
        L->s[S_COCKPIT_VEL].state = image_ok(base, img, tgt, 8) ? ST_OLD : ST_NEW;
    } else {
        L->s[S_COCKPIT_VEL].state = ST_BAD;
    }

    g_orig_soft_contact_cb = NULL;
    if (L->s[S_WHEEL_SOFT_CB].site[0] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        m_copy(&rel, L->s[S_WHEEL_SOFT_CB].site + 1, 4);
        tgt = L->s[S_WHEEL_SOFT_CB].site + 5 + rel;
        if (image_ok(base, img, tgt, 16) && hexcmp(tgt, "4883ec38488b4118", 8)) {
            L->s[S_WHEEL_SOFT_CB].state = ST_OLD;
            g_orig_soft_contact_cb = (soft_contact_cb_fn)(void *)tgt;
        } else if (!image_ok(base, img, tgt, 8)) {
            L->s[S_WHEEL_SOFT_CB].state = ST_NEW;
        } else {
            L->s[S_WHEEL_SOFT_CB].state = ST_BAD;
        }
    } else {
        L->s[S_WHEEL_SOFT_CB].state = ST_BAD;
    }

    if (hexcmp(L->s[S_HIGHWAY_FRIC].site, "f30f59d6410f28cc", 8))
        L->s[S_HIGHWAY_FRIC].state = ST_OLD;
    else if (L->s[S_HIGHWAY_FRIC].site[0] == 0xE9)
        L->s[S_HIGHWAY_FRIC].state = ST_NEW;
    else
        L->s[S_HIGHWAY_FRIC].state = ST_BAD;

    g_steer_set_fn = NULL;
    if (hexcmp(L->s[S_STEER].site, "488b4f280f28ce", 7) && L->s[S_STEER].site[7] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        m_copy(&rel, L->s[S_STEER].site + 8, 4);
        tgt = L->s[S_STEER].site + 12 + rel;
        if (image_ok(base, img, tgt, 8) && hexcmp(tgt, "488bc4", 3)) {
            g_steer_set_fn = tgt;
            L->s[S_STEER].state = ST_OLD;
        } else {
            L->s[S_STEER].state = ST_BAD;
        }
    } else if (L->s[S_STEER].site[0] == 0xE9) {
        L->s[S_STEER].state = ST_NEW;
    } else {
        L->s[S_STEER].state = ST_BAD;
    }

    g_set_fric_fn = NULL;
    if (hexcmp(L->s[S_TIRE_FRIC].site, "488b4f18", 4) && L->s[S_TIRE_FRIC].site[4] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        m_copy(&rel, L->s[S_TIRE_FRIC].site + 5, 4);
        tgt = L->s[S_TIRE_FRIC].site + 9 + rel;
        if (image_ok(base, img, tgt, 9) && hexcmp(tgt, "f30f1189cc000000c3", 9)) {
            g_set_fric_fn = tgt;
            L->s[S_TIRE_FRIC].state = ST_OLD;
        } else {
            L->s[S_TIRE_FRIC].state = ST_BAD;
        }
    } else if (L->s[S_TIRE_FRIC].site[0] == 0xE9) {
        L->s[S_TIRE_FRIC].state = ST_NEW;
    } else {
        L->s[S_TIRE_FRIC].state = ST_BAD;
    }

    if (hexcmp(L->s[S_ARTIC_STEER].site, "f3410f10442440", 7))
        L->s[S_ARTIC_STEER].state = ST_OLD;
    else if (L->s[S_ARTIC_STEER].site[0] == 0xE9)
        L->s[S_ARTIC_STEER].state = ST_NEW;
    else
        L->s[S_ARTIC_STEER].state = ST_BAD;

    if (hexcmp(L->s[S_SCOUT_SNORKEL].site, "f30f58f3f30f117510", 9))
        L->s[S_SCOUT_SNORKEL].state = ST_OLD;
    else if (L->s[S_SCOUT_SNORKEL].site[0] == 0xE9)
        L->s[S_SCOUT_SNORKEL].state = ST_NEW;
    else
        L->s[S_SCOUT_SNORKEL].state = ST_BAD;

    {
        const unsigned char *s = L->s[S_WATER_AABB_FIX].site;
        if (s[0] == 0x74 && s[0x13] == 0x75 && s[0x1C] == 0x74 && s[0x3D] == 0x74) {
            if (s[1] == 0x56 && s[0x14] == 0x43 && s[0x1D] == 0x3A && s[0x3E] == 0x19)
                L->s[S_WATER_AABB_FIX].state = ST_OLD;
            else if (s[1] == 0x47 && s[0x14] == 0x34 && s[0x1D] == 0x2B && s[0x3E] == 0x0A)
                L->s[S_WATER_AABB_FIX].state = ST_NEW;
            else
                L->s[S_WATER_AABB_FIX].state = ST_BAD;
        } else {
            L->s[S_WATER_AABB_FIX].state = ST_BAD;
        }
    }

    if (hexcmp(L->s[S_WATER_BODY_RAMP].site, "f30f1045800fc6c0000f59e00f296540", 16))
        L->s[S_WATER_BODY_RAMP].state = ST_OLD;
    else if (L->s[S_WATER_BODY_RAMP].site[0] == 0xE9)
        L->s[S_WATER_BODY_RAMP].state = ST_NEW;
    else
        L->s[S_WATER_BODY_RAMP].state = ST_BAD;

    if (hexcmp(L->s[S_CONTACT_HARD_CAP].site, "0f2fe97608f30f5ce5f30f58dd", 13))
        L->s[S_CONTACT_HARD_CAP].state = ST_OLD;
    else if (L->s[S_CONTACT_HARD_CAP].site[0] == 0xE9)
        L->s[S_CONTACT_HARD_CAP].state = ST_NEW;
    else
        L->s[S_CONTACT_HARD_CAP].state = ST_BAD;

    if (hexcmp(L->s[S_WHEEL_TERRAIN_TOI].site, "48896c2410488974241848897c2420", 15))
        L->s[S_WHEEL_TERRAIN_TOI].state = ST_OLD;
    else if (L->s[S_WHEEL_TERRAIN_TOI].site[0] == 0xE9)
        L->s[S_WHEEL_TERRAIN_TOI].state = ST_NEW;
    else
        L->s[S_WHEEL_TERRAIN_TOI].state = ST_BAD;
    g_terrain_base = (img > 0x23C60D0u) ? (uintptr_t)base : 0;

    if (hexcmp(L->s[S_CONTACT_ANISO].site, "488bc4488958184c894820", 11))
        L->s[S_CONTACT_ANISO].state = ST_OLD;
    else if (L->s[S_CONTACT_ANISO].site[0] == 0xE9)
        L->s[S_CONTACT_ANISO].state = ST_NEW;
    else
        L->s[S_CONTACT_ANISO].state = ST_BAD;

    g_mud_thrust_skip_target = NULL;
    if (hexcmp(L->s[S_MUD_THRUST_GATE].site, "0f2f87100100000f83", 9)) {
        int32_t jnb_disp;
        unsigned char *tgt;
        m_copy(&jnb_disp, L->s[S_MUD_THRUST_GATE].site + 9, 4);
        tgt = L->s[S_MUD_THRUST_GATE].site + 13 + jnb_disp;
        if (image_ok(base, img, tgt, 8)) {
            g_mud_thrust_skip_target = tgt;
            L->s[S_MUD_THRUST_GATE].state = ST_OLD;
        } else {
            L->s[S_MUD_THRUST_GATE].state = ST_BAD;
        }
    } else if (L->s[S_MUD_THRUST_GATE].site[0] == 0xE9) {
        L->s[S_MUD_THRUST_GATE].state = ST_NEW;
    } else {
        L->s[S_MUD_THRUST_GATE].state = ST_BAD;
    }

    {
        Pat sp_pat;
        const unsigned char *text_end = text + tlen;
        unsigned char *win1, *win2, *hit2 = NULL, *hit3 = NULL;
        SIZE_T win1_len, win2_len;
        int cnt2, cnt3;

        if (!pat_parse(g_twk_sites[S_DEACT_CMP_SP2].pat, &sp_pat)) return 0;

        win1 = L->s[S_DEACT_CMP_SP1].site + 0x100;
        if (win1 >= text_end) {
            err[0] = 0;
            return 0;
        }
        win1_len = (SIZE_T)(text_end - win1);
        if (win1_len > 0x300u) win1_len = 0x300u;
        cnt2 = pat_find(&sp_pat, win1, win1_len, &hit2);
        if (cnt2 != 1) {
            char *p = err;
            p = ps(p, "pattern ");
            p = ps(p, g_twk_sites[S_DEACT_CMP_SP2].name);
            p = ps(p, " matched ");
            p = pu(p, (unsigned int)cnt2);
            p = ps(p, " times (need exactly 1)");
            *p = 0;
            return 0;
        }
        L->s[S_DEACT_CMP_SP2].site = hit2 + g_twk_sites[S_DEACT_CMP_SP2].off;
        L->s[S_DEACT_CMP_SP2].found = 1;

        win2 = L->s[S_DEACT_CMP_SP2].site + 0x100;
        if (win2 >= text_end) {
            err[0] = 0;
            return 0;
        }
        win2_len = (SIZE_T)(text_end - win2);
        if (win2_len > 0x500u) win2_len = 0x500u;
        cnt3 = pat_find(&sp_pat, win2, win2_len, &hit3);
        if (cnt3 != 1) {
            char *p = err;
            p = ps(p, "pattern ");
            p = ps(p, g_twk_sites[S_DEACT_CMP_SP3].name);
            p = ps(p, " matched ");
            p = pu(p, (unsigned int)cnt3);
            p = ps(p, " times (need exactly 1)");
            *p = 0;
            return 0;
        }
        L->s[S_DEACT_CMP_SP3].site = hit3 + g_twk_sites[S_DEACT_CMP_SP3].off;
        L->s[S_DEACT_CMP_SP3].found = 1;
    }

    {
        static const int deact_ids[7] = { S_DEACT_CMP_ST,  S_DEACT_CMP_MT1, S_DEACT_CMP_MT2, S_DEACT_CMP_JOB,
                                          S_DEACT_CMP_SP1, S_DEACT_CMP_SP2, S_DEACT_CMP_SP3 };
        int di;
        for (di = 0; di < 7; di++) {
            int sid = deact_ids[di];
            unsigned char v = L->s[sid].site[0];
            L->s[sid].state = (v == 5u) ? ST_OLD : ((v >= 6u && v <= 62u) ? ST_NEW : ST_BAD);
        }
    }

    L->s[S_PHYS_ACT_MARGIN].state = state_disp_u32(base, img, L->s[S_PHYS_ACT_MARGIN].site, 0x40800000u, 0, 0, 1);
    L->s[S_TRAILER_BREAK_RAMP].state = state_disp_u32(base, img, L->s[S_TRAILER_BREAK_RAMP].site, 0x467A0000u, 0, 0, 1);
    L->s[S_TRAILER_BREAK_REMOTE].state =
        state_disp_u32(base, img, L->s[S_TRAILER_BREAK_REMOTE].site, 0x467A0000u, 0, 0, 1);
    L->s[S_TRAILER_BREAK_SET].state = state_disp_u32(base, img, L->s[S_TRAILER_BREAK_SET].site, 0x467A0000u, 0, 0, 1);
    {
        unsigned char b = L->s[S_CARGO_WAKE_ENTRY].site[0];
        L->s[S_CARGO_WAKE_ENTRY].state = (b == 0xD5u) ? ST_OLD : ((b == 0xD4u) ? ST_NEW : ST_BAD);
    }

    g_find_truck_desc = (bcnts[n_idx] == 1) ? (find_truck_desc_fn)(void *)bhits[n_idx] : NULL;

    for (k = 0; k < sizeof(idx) / sizeof(idx[0]); k++) {
        int i = idx[k];
        if (twk_site_unavailable(L, i)) continue;
        if (L->s[i].state == ST_BAD) {
            char *p = err;
            p = ps(p, "site ");
            p = ps(p, g_twk_sites[i].name);
            p = ps(p, " has unexpected bytes at RVA 0x");
            p = px(p, (unsigned int)(L->s[i].site - base), 8);
            *p = 0;
            return 0;
        }
    }
    if (L->s[S_DEACT_CMP_SP2].state == ST_BAD || L->s[S_DEACT_CMP_SP3].state == ST_BAD) {
        int bad_i = (L->s[S_DEACT_CMP_SP2].state == ST_BAD) ? S_DEACT_CMP_SP2 : S_DEACT_CMP_SP3;
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[bad_i].name);
        p = ps(p, " has unexpected bytes at RVA 0x");
        p = px(p, (unsigned int)(L->s[bad_i].site - base), 8);
        *p = 0;
        return 0;
    }
    return 1;
}

void twk_locate_research_probes(unsigned char *base, unsigned int img, Locate *L)
{
    static const int idx[] = {
        S_REF_BEGIN, S_REF_LOAD, S_REF_DRAW, S_REF_END, S_REF_UPLOAD, S_REF_SLOT, S_MATERIAL_CB
    };
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat bpats[7];
    unsigned char *bhits[7];
    int bcnts[7];
    unsigned int k, n_idx = (unsigned int)(sizeof(idx) / sizeof(idx[0]));

    if (!base || !L || !text_range(base, &text, &tlen)) return;
    for (k = 0; k < n_idx; k++) {
        if (!pat_parse(g_twk_sites[idx[k]].pat, &bpats[k])) return;
    }
    pat_find_batch(bpats, (int)n_idx, text, tlen, bhits, bcnts);
    for (k = 0; k < n_idx; k++) {
        int i = idx[k];
        if (bcnts[k] == 1) {
            L->s[i].site = bhits[k] + g_twk_sites[i].off;
            L->s[i].found = 1;
        } else {
            L->s[i] = (Found){ 0 };
        }
    }
    ref_validate_sites(base, img, L);
    material_validate(base, img, L);
}

int find_dmg(unsigned char *base, Locate *L, char *err)
{
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *site;
    int cnt;

    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(g_twk_sites[S_DMG].pat, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern ");
        p = ps(p, g_twk_sites[S_DMG].name);
        p = ps(p, " matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    site = hit + g_twk_sites[S_DMG].off;
    if (hexcmp(site, "4c8b7c24304c897d97488b442438488945a7", 18)) {
        L->s[S_DMG].site = site;
        L->s[S_DMG].found = 1;
        L->s[S_DMG].state = ST_OLD;
        return 1;
    }
    if (site[0] == 0xE9 && site[5] == 0x90) {
        L->s[S_DMG].site = site;
        L->s[S_DMG].found = 1;
        L->s[S_DMG].state = ST_NEW;
        return 1;
    }
    L->s[S_DMG].site = NULL;
    L->s[S_DMG].found = 0;
    L->s[S_DMG].state = ST_BAD;
    {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_DMG].name);
        p = ps(p, " has unexpected bytes at RVA 0x");
        p = px(p, (unsigned int)(site - base), 8);
        *p = 0;
    }
    return 0;
}

int find_dmg_coupled(unsigned char *base, unsigned int img, Locate *L, char *err, unsigned char **out_vm_exec,
                     unsigned char **out_get_member, unsigned char **out_variant_dtor, unsigned char **out_push_frame,
                     unsigned char **out_pop_frame)
{
    static const char *pat_get_str = "41 C1 EE 08 45 8D 8E 00 00 80 FF 48 8D 45 18 48 89 44 24 20 49 8B D7 "
                                     "E8 ?? ?? ?? ?? 0F B6 D8 84 C0 0F 85 ?? ?? ?? ?? 48 8B 1E";
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat, pat_get;
    unsigned char *hit = NULL, *ghit = NULL, *site;
    unsigned char *vm_exec = NULL, *get_member, *var_dtor, *push_frame = NULL, *pop_frame = NULL;
    int32_t disp;
    int cnt;

    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(g_twk_sites[S_DMG_COUPLED].pat, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern ");
        p = ps(p, g_twk_sites[S_DMG_COUPLED].name);
        p = ps(p, " matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    site = hit + g_twk_sites[S_DMG_COUPLED].off;
    if (hexcmp(site, "488bd6488b4e10", 7) && site[7] == 0xE8) {
        m_copy(&disp, site + 8, 4);
        vm_exec = site + 12 + disp;
        if (!image_ok(base, img, vm_exec, 16) || !hexcmp(vm_exec, "4889542410", 5)) {
            char *p = err;
            p = ps(p, "site ");
            p = ps(p, g_twk_sites[S_DMG_COUPLED].name);
            p = ps(p, " VM exec target invalid");
            *p = 0;
            return 0;
        }
        L->s[S_DMG_COUPLED].state = ST_OLD;
    } else if (site[0] == 0xE9 && site[5] == 0x90) {
        L->s[S_DMG_COUPLED].state = ST_NEW;
    } else {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_DMG_COUPLED].name);
        p = ps(p, " has unexpected bytes at RVA 0x");
        p = px(p, (unsigned int)(site - base), 8);
        *p = 0;
        L->s[S_DMG_COUPLED].state = ST_BAD;
        return 0;
    }

    if ((size_t)(site - base) < 0x2Fu || site[-0x2F] != 0xE8 || site[0x12] != 0xE8) {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_DMG_COUPLED].name);
        p = ps(p, " push/pop frame call sites not found");
        *p = 0;
        return 0;
    }
    m_copy(&disp, site - 0x2E, 4);
    push_frame = (site - 0x2F) + 5 + disp;
    m_copy(&disp, site + 0x13, 4);
    pop_frame = (site + 0x12) + 5 + disp;
    if (!image_ok(base, img, push_frame, 16) || !image_ok(base, img, pop_frame, 16)) {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_DMG_COUPLED].name);
        p = ps(p, " push/pop frame targets outside image");
        *p = 0;
        return 0;
    }

    if (!pat_parse(pat_get_str, &pat_get)) return 0;
    cnt = pat_find(&pat_get, text, tlen, &ghit);
    if (cnt != 1 || ghit[0x36] != 0xE8) {
        char *p = err;
        p = ps(p, "pattern DMG_ssl_get matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    m_copy(&disp, ghit + 0x18, 4);
    get_member = ghit + 0x1c + disp;
    m_copy(&disp, ghit + 0x37, 4);
    var_dtor = ghit + 0x3b + disp;
    if (!image_ok(base, img, get_member, 16) || !image_ok(base, img, var_dtor, 16)) {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_DMG_COUPLED].name);
        p = ps(p, " helper pointers outside image");
        *p = 0;
        return 0;
    }

    /* VM opcode 0x3b. Require the PC spill, current frame and assignment ABI. */
    L->s[S_DAMAGE_STORE] = (Found){ 0 };
    if (vm_exec && image_ok(base, img, vm_exec, 0x900) && hexcmp(vm_exec + 0x46, "4c8bfa", 3) &&
        hexcmp(vm_exec + 0x56, "498b4730", 4) && hexcmp(vm_exec + 0x91, "8985f0100000", 6) &&
        hexcmp(vm_exec + 0x41e, "8985f0100000", 6) && pat_parse(g_twk_sites[S_DAMAGE_STORE].pat, &pat) &&
        pat_find(&pat, vm_exec, 0x900, &hit) == 1 && hit == vm_exec + 0x8cc) {
        L->s[S_DAMAGE_STORE].found = 1;
        L->s[S_DAMAGE_STORE].state = ST_OLD;
        L->s[S_DAMAGE_STORE].site = hit;
    }
    L->s[S_DMG_COUPLED].site = site;
    L->s[S_DMG_COUPLED].found = 1;
    if (out_vm_exec && vm_exec) *out_vm_exec = vm_exec;
    if (out_get_member) *out_get_member = get_member;
    if (out_variant_dtor) *out_variant_dtor = var_dtor;
    if (out_push_frame) *out_push_frame = push_frame;
    if (out_pop_frame) *out_pop_frame = pop_frame;
    return 1;
}

int find_force_gear_reset(unsigned char *base, unsigned int img)
{
    static const char *pat_str = "48 8B 4F 30 33 D2 E8 ?? ?? ?? ?? 48 8B 4F 30 E8 ?? ?? ?? ??";
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *fn;
    int32_t disp;

    g_force_gear_reset_fn = NULL;
    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(pat_str, &pat)) return 0;
    if (pat_find(&pat, text, tlen, &hit) != 1) return 0;
    m_copy(&disp, hit + 16, 4);
    fn = hit + 20 + disp;
    if (!image_ok(base, img, fn, 16) || !hexcmp(fn, "488bc4", 3)) return 0;
    g_force_gear_reset_fn = fn;
    return 1;
}

int find_recover(unsigned char *base, unsigned int img, Locate *L, char *err)
{
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *fn, *site;
    int32_t disp;
    int cnt;

    g_recover_thunk = NULL;
    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(g_twk_sites[S_RECOVER].pat, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern ");
        p = ps(p, g_twk_sites[S_RECOVER].name);
        p = ps(p, " matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    m_copy(&disp, hit + 10, 4);
    fn = hit + 14 + disp;
    if (!image_ok(base, img, fn, 0x68)) {
        char *p = err;
        p = ps(p, "recover hook: handler address out of range");
        *p = 0;
        return 0;
    }
    if (!hexcmp(fn, "48895c2410564883ec20", 10) || !hexcmp(fn + 0x2c, "f6421001", 4) ||
        !hexcmp(fn + 0x5d, "488bcf", 3)) {
        char *p = err;
        p = ps(p, "recover hook: unexpected handler layout");
        *p = 0;
        return 0;
    }
    site = fn + 0x60;
    L->s[S_RECOVER].site = site;
    if (hexcmp(site, "9090909090", 5)) {
        L->s[S_RECOVER].found = 1;
        L->s[S_RECOVER].state = ST_NEW;
        return 1;
    }
    if (site[0] == 0xE8) {
        int32_t rel;
        unsigned char *thunk;
        m_copy(&rel, site + 1, 4);
        thunk = site + 5 + rel;
        if (!image_ok(base, img, thunk, 1)) {
            L->s[S_RECOVER].found = 1;
            L->s[S_RECOVER].state = ST_NEW;
            return 1;
        }
        if (image_ok(base, img, thunk, 7) && thunk[0] == 0xB2 && thunk[1] == 0x01 && thunk[2] == 0xE9) {
            g_recover_thunk = thunk;
            L->s[S_RECOVER].found = 1;
            L->s[S_RECOVER].state = ST_OLD;
            return 1;
        }
    }
    L->s[S_RECOVER].found = 0;
    L->s[S_RECOVER].state = ST_BAD;
    {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_RECOVER].name);
        p = ps(p, " has unexpected bytes at RVA 0x");
        p = px(p, (unsigned int)(site - base), 8);
        *p = 0;
    }
    return 0;
}

int locate_mr_destroy(unsigned char *base, unsigned int img, char *err, unsigned char **out_fn,
                      uintptr_t **out_strpool_ptr)
{
    static unsigned char *s_cached_base = NULL;
    static unsigned int s_cached_img = 0;
    static unsigned char *s_cached_fn = NULL;
    static uintptr_t *s_cached_pool = NULL;
    static int s_cached_ok = 0;
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *fn, *err_fn;
    int32_t disp, jdisp, sdisp;
    uintptr_t *strpool_ptr;
    int cnt;

    if (base == s_cached_base && img == s_cached_img) {
        if (!s_cached_ok) return 0;
        if (out_fn) *out_fn = s_cached_fn;
        if (out_strpool_ptr) *out_strpool_ptr = s_cached_pool;
        return 1;
    }

    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(g_twk_sites[S_RECOVER_UNPACKED].pat, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern ");
        p = ps(p, g_twk_sites[S_RECOVER_UNPACKED].name);
        p = ps(p, " matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    m_copy(&disp, hit + 21, 4);
    fn = hit + 25 + disp;
    if (!image_ok(base, img, fn, 0x64) || !hexcmp(fn + 6, "498bd9418bc04183f8017412", 12) || fn[0x1f] != 0xE9 ||
        fn[0x24] != 0xE8 || fn[0x4e] != 0xE8 || fn[0x63] != 0xC3) {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_RECOVER_UNPACKED].name);
        p = ps(p, " wrapper shape mismatch");
        *p = 0;
        return 0;
    }
    m_copy(&jdisp, fn + 0x20, 4);
    err_fn = fn + 0x24 + jdisp;
    if (!image_ok(base, img, err_fn, 0x70) || !hexcmp(err_fn + 0x5f, "498b46488b481848030d", 10)) {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_RECOVER_UNPACKED].name);
        p = ps(p, " string-pool lookup mismatch");
        *p = 0;
        return 0;
    }
    m_copy(&sdisp, err_fn + 0x69, 4);
    strpool_ptr = (uintptr_t *)(err_fn + 0x6d + sdisp);
    if (!image_ok(base, img, (unsigned char *)strpool_ptr, sizeof(uintptr_t))) {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_RECOVER_UNPACKED].name);
        p = ps(p, " string-pool ptr outside image");
        *p = 0;
        return 0;
    }

    s_cached_base = base;
    s_cached_img = img;
    s_cached_fn = fn;
    s_cached_pool = strpool_ptr;
    s_cached_ok = 1;
    if (out_fn) *out_fn = fn;
    if (out_strpool_ptr) *out_strpool_ptr = strpool_ptr;
    return 1;
}

int locate_wheel_vtable(unsigned char *base, unsigned int img, char *err, uintptr_t *out_vtbl)
{
    static const char *pat_vtbl = "C7 41 08 01 00 FF FF 33 D2 48 8D 05 ?? ?? ?? ?? "
                                  "48 89 01 48 89 51 10 B8 02 00 00 00 0F 57 D2 66 89 41 20 "
                                  "B8 09 00 00 00 66 89 81 B0 00 00 00";
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *vt;
    int32_t disp;
    int cnt;

    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(pat_vtbl, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern wheel_vtbl matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    m_copy(&disp, hit + 12, 4);
    vt = hit + 16 + disp;
    if (!image_ok(base, img, vt, 16)) {
        char *p = err;
        p = ps(p, "wheel_vtbl pointer outside image");
        *p = 0;
        return 0;
    }
    if (out_vtbl) *out_vtbl = (uintptr_t)vt;
    return 1;
}

int locate_soft_eff_site(unsigned char *base, unsigned int img, char *err, const unsigned char **out_site)
{
    static const char *pat_soft_eff =
        "48 8B 42 30 4C 8B 4A 38 ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 09 4D 8B 10 F3 0F 11 44 24 40";
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *site;
    int cnt;

    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(pat_soft_eff, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern soft_eff_site matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    site = hit + 8;
    if (!image_ok(base, img, site, 8)) {
        char *p = err;
        p = ps(p, "soft_eff_site outside image");
        *p = 0;
        return 0;
    }
    if (out_site) *out_site = (const unsigned char *)site;
    return 1;
}

int locate_addon_contact_vtable(unsigned char *base, unsigned int img, char *err, uintptr_t *out_vtbl,
                                uintptr_t *out_cb, uintptr_t *out_ufloat8, uintptr_t *out_added_cb)
{
    static const char *pat_vtbl = "48 85 C0 74 ?? 48 8D 05 ?? ?? ?? ?? 48 89 03 48 89 73 08 48 8B D3 48 8B CE E8";
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *vt, *cb = NULL, *added_cb = NULL, *ufloat8;
    int32_t disp, rel32;
    uint64_t raw_cb = 0, raw_added = 0, pref_base = 0;
    const IMAGE_DOS_HEADER *dos;
    const IMAGE_NT_HEADERS64 *nt;
    int cnt;

    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(pat_vtbl, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern addon_vtbl matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    m_copy(&disp, hit + 8, 4);
    vt = hit + 12 + disp;
    if (!image_ok(base, img, vt, 0x28)) {
        char *p = err;
        p = ps(p, "addon_vtbl pointer outside image");
        *p = 0;
        return 0;
    }
    dos = (const IMAGE_DOS_HEADER *)base;
    nt = (const IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    pref_base = nt->OptionalHeader.ImageBase;
    m_copy(&raw_cb, vt, 8);
    if (raw_cb >= (uint64_t)(uintptr_t)base && raw_cb < (uint64_t)(uintptr_t)base + img) {
        cb = (unsigned char *)(uintptr_t)raw_cb;
    } else if (raw_cb >= pref_base && raw_cb < pref_base + img) {
        cb = base + (size_t)(raw_cb - pref_base);
    }
    if (!cb || !image_ok(base, img, cb, 0x90)) {
        char *p = err;
        p = ps(p, "addon_contact_cb outside image");
        *p = 0;
        return 0;
    }
    if (cb[0x76] != 0xE8u || cb[0x87] != 0x80u || cb[0x88] != 0x61u || cb[0x89] != 0x13u || cb[0x8A] != 0xFDu ||
        cb[0x8B] != 0x88u || cb[0x8C] != 0x41u || cb[0x8D] != 0x12u) {
        char *p = err;
        p = ps(p, "addon_contact_cb prologue/hkUFloat8 signature mismatch");
        *p = 0;
        return 0;
    }
    m_copy(&raw_added, vt + 0x20, 8);
    if (raw_added >= (uint64_t)(uintptr_t)base && raw_added < (uint64_t)(uintptr_t)base + img) {
        added_cb = (unsigned char *)(uintptr_t)raw_added;
    } else if (raw_added >= pref_base && raw_added < pref_base + img) {
        added_cb = base + (size_t)(raw_added - pref_base);
    }
    if (!added_cb || !image_ok(base, img, added_cb, 3)) {
        char *p = err;
        p = ps(p, "addon_contact_added_cb outside image");
        *p = 0;
        return 0;
    }
    m_copy(&rel32, cb + 0x77, 4);
    ufloat8 = cb + 0x7B + rel32;
    if (!image_ok(base, img, ufloat8, 16)) {
        char *p = err;
        p = ps(p, "hkUFloat8 helper outside image");
        *p = 0;
        return 0;
    }
    if (out_vtbl) *out_vtbl = (uintptr_t)vt;
    if (out_cb) *out_cb = (uintptr_t)cb;
    if (out_ufloat8) *out_ufloat8 = (uintptr_t)ufloat8;
    if (out_added_cb) *out_added_cb = (uintptr_t)added_cb;
    return 1;
}

int locate_wheel_contact_vtable(unsigned char *base, unsigned int img, char *err, uintptr_t *out_vtbl,
                                uintptr_t *out_cb, uintptr_t *out_added_cb)
{
    static const char *pat_vtbl = "48 8D 05 ?? ?? ?? ?? 48 89 07 48 8D 05 ?? ?? ?? ?? 48 89 47 10 "
                                  "48 8D 05 ?? ?? ?? ?? 48 89 47 18 48 8D 4F 38 33 D2 E8";
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *vt, *cb = NULL, *added_cb = NULL;
    int32_t disp;
    uint64_t raw_cb = 0, raw_added = 0, pref_base = 0;
    const IMAGE_DOS_HEADER *dos;
    const IMAGE_NT_HEADERS64 *nt;
    int cnt;

    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(pat_vtbl, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern wheel_contact_vtbl matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    m_copy(&disp, hit + 13, 4);
    vt = hit + 17 + disp;
    if (!image_ok(base, img, vt, 0x28)) {
        char *p = err;
        p = ps(p, "wheel_contact_vtbl outside image");
        *p = 0;
        return 0;
    }
    dos = (const IMAGE_DOS_HEADER *)base;
    nt = (const IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    pref_base = nt->OptionalHeader.ImageBase;
    m_copy(&raw_cb, vt, 8);
    if (raw_cb >= (uint64_t)(uintptr_t)base && raw_cb < (uint64_t)(uintptr_t)base + img) {
        cb = (unsigned char *)(uintptr_t)raw_cb;
    } else if (raw_cb >= pref_base && raw_cb < pref_base + img) {
        cb = base + (size_t)(raw_cb - pref_base);
    }
    if (!cb || !image_ok(base, img, cb, 16) || !hexcmp(cb, "488bc4555356574154", 9)) {
        char *p = err;
        p = ps(p, "wheel_contact_cb signature mismatch");
        *p = 0;
        return 0;
    }
    m_copy(&raw_added, vt + 0x20, 8);
    if (raw_added >= (uint64_t)(uintptr_t)base && raw_added < (uint64_t)(uintptr_t)base + img) {
        added_cb = (unsigned char *)(uintptr_t)raw_added;
    } else if (raw_added >= pref_base && raw_added < pref_base + img) {
        added_cb = base + (size_t)(raw_added - pref_base);
    }
    if (!added_cb || !image_ok(base, img, added_cb, 3)) {
        char *p = err;
        p = ps(p, "wheel_contact_added_cb outside image");
        *p = 0;
        return 0;
    }
    if (out_vtbl) *out_vtbl = (uintptr_t)vt;
    if (out_cb) *out_cb = (uintptr_t)cb;
    if (out_added_cb) *out_added_cb = (uintptr_t)added_cb;
    return 1;
}

int find_recover_unpacked(unsigned char *base, unsigned int img, Locate *L, char *err, uintptr_t **out_strpool_ptr)
{
    unsigned char *fn = NULL;

    if (!locate_mr_destroy(base, img, err, &fn, out_strpool_ptr)) return 0;
    L->s[S_RECOVER_UNPACKED].site = fn;
    if (hexcmp(fn, "40534883ec30", 6)) {
        L->s[S_RECOVER_UNPACKED].found = 1;
        L->s[S_RECOVER_UNPACKED].state = ST_OLD;
        return 1;
    }
    if (fn[0] == 0xE9 && fn[5] == 0x90) {
        L->s[S_RECOVER_UNPACKED].found = 1;
        L->s[S_RECOVER_UNPACKED].state = ST_NEW;
        return 1;
    }
    L->s[S_RECOVER_UNPACKED].found = 0;
    L->s[S_RECOVER_UNPACKED].state = ST_BAD;
    {
        char *p = err;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[S_RECOVER_UNPACKED].name);
        p = ps(p, " has unexpected bytes at RVA 0x");
        p = px(p, (unsigned int)(fn - base), 8);
        *p = 0;
    }
    return 0;
}

int find_qw_helpers(unsigned char *base, unsigned int img, char *err, xml_child_fn *out_child, xml_float_fn *out_float)
{
    static const char *pat_qw_xml = "49 8B CF E8 ?? ?? ?? ?? 48 8B 08 48 89 4D 7F 4C 8D 05 ?? ?? ?? ?? "
                                    "48 8D 55 67 48 8D 4D 7F E8 ?? ?? ?? ?? 48 8D 4D 67 E8 ?? ?? ?? ?? "
                                    "48 85 C0 0F 84 ?? ?? ?? ?? 45 33 C9 0F 57 D2 48 8D 15 ?? ?? ?? ?? "
                                    "48 8D 4D 67 E8 ?? ?? ?? ??";
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL, *fn_child, *fn_float;
    int32_t d1, d2;
    int cnt;

    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(pat_qw_xml, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern quick_winch XML helpers matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (need exactly 1)");
        *p = 0;
        return 0;
    }
    m_copy(&d1, hit + 31, 4);
    m_copy(&d2, hit + 71, 4);
    fn_child = hit + 35 + d1;
    fn_float = hit + 75 + d2;
    if (!image_ok(base, img, fn_child, 16) || !image_ok(base, img, fn_float, 16)) {
        char *p = err;
        p = ps(p, "quick_winch XML helper addresses outside image");
        *p = 0;
        return 0;
    }
    if (out_child) *out_child = (xml_child_fn)(void *)fn_child;
    if (out_float) *out_float = (xml_float_fn)(void *)fn_float;
    return 1;
}

void twk_locate_optional(unsigned char *base, unsigned int img, Locate *L)
{
    char line[1024], *p;
    unsigned char *vm_exec = NULL, *get_member = NULL, *var_dtor = NULL, *push_frame = NULL, *pop_frame = NULL;
    int need_susp = g_on[G_SUSP_DYN] || g_skyhook_on || g_level_assist_on || g_tflow_on || g_frame_dynamic ||
                    g_frame_torsion_damping > 0.0f;

    p = line;
    p = ps(p, "cam_spring_arm: on=");
    p = pu(p, (unsigned int)g_on[G_CAM_SPRING_ARM]);
    p = ps(p, " min_d=");
    p = pf2(p, g_cam_arm_min_dist);
    p = ps(p, " margin=");
    p = pf2(p, g_cam_arm_margin);
    p = ps(p, " rad=");
    p = pf2(p, g_cam_arm_radius);
    p = ps(p, " in=");
    p = pf2(p, g_cam_arm_in_time);
    p = ps(p, " out=");
    p = pf2(p, g_cam_arm_out_time);
    p = ps(p, " hold=");
    p = pf2(p, g_cam_arm_hold_time);
    p = ps(p, " static_filter=");
    p = pu(p, (unsigned int)(g_get_phys_mgr_fn && g_world_cast_ray_fn && g_orig_cam_add_hit));
    p = ps(p, "  cockpit_vel_fix=");
    p = pu(p, (unsigned int)g_on[G_COCKPIT_SPEED_SHIFT]);
    log_write(line, (unsigned int)(p - line));

    if (!locate_wheel_vtable(base, img, line, &g_wheel_vtbl)) {
        if (need_susp) {
            log_line(line);
            log_line("susp_dyn hook: wheel vtable not found; "
                     "SuspDynamic/FrameDynamic/Skyhook/LevelAssist/TerrainFlow/DiagLog disabled this run.");
            g_on[G_SUSP_DYN] = 0;
            g_skyhook_on = 0;
            g_level_assist_on = 0;
            g_tflow_on = 0;
            g_frame_dynamic = 0;
            g_frame_torsion_damping = 0.0f;
        }
    } else if (need_susp) {
        p = line;
        p = ps(p, g_on[G_SUSP_DYN] ? "susp_dyn: wheel_vtbl @ RVA 0x" : "susp_hook: wheel_vtbl @ RVA 0x");
        p = px(p, (unsigned int)(g_wheel_vtbl - (uintptr_t)base), 8);
        *p = 0;
        log_line(line);
    }

    if (locate_soft_eff_site(base, img, line, &g_soft_eff_site)) {
        if (g_on[G_SUSP_DYN]) {
            p = line;
            p = ps(p, "susp_dyn: soft_eff_site @ RVA 0x");
            p = px(p, (unsigned int)((uintptr_t)g_soft_eff_site - (uintptr_t)base), 8);
            p = ps(p, (g_soft_eff_site[0] == 0xE9u) ? " (240Hz patched)" : " (pristine)");
            *p = 0;
            log_line(line);
        }
    } else if (g_on[G_SUSP_DYN]) {
        log_line(line);
        log_line("susp_dyn: soft_eff_site not found; using conservative d_cap=0.78.");
    }

    p = line;
    p = ps(p, "susp_dyn: on=");
    p = pu(p, (unsigned int)g_on[G_SUSP_DYN]);
    p = ps(p, "  comp=");
    p = pf2(p, g_susp_comp_low);
    p = ps(p, "/");
    p = pf2(p, g_susp_comp_high);
    p = ps(p, "  reb=");
    p = pf2(p, g_susp_reb_low);
    p = ps(p, "/");
    p = pf2(p, g_susp_reb_high);
    p = ps(p, "  init=");
    p = pf2(p, g_susp_spring_init);
    p = ps(p, "  rise=");
    p = pf2(p, g_susp_spring_rise);
    p = ps(p, "  hyst=");
    p = pf2(p, g_susp_spring_hyst);
    p = ps(p, "  preload=");
    p = pf2(p, g_susp_preload);
    p = ps(p, "  zener=");
    p = pu(p, (unsigned int)g_susp_zener);
    p = ps(p, "  sway=");
    p = pf2(p, g_susp_sway_bar);
    log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "frame_dyn: on=");
    p = pu(p, (unsigned int)g_frame_dynamic);
    p = ps(p, " visco=");
    p = pf2(p, g_frame_visco_gain);
    p = ps(p, " hold=");
    p = pf2(p, g_frame_hold_time);
    p = ps(p, " damp=");
    p = pf2(p, g_frame_torsion_damping);
    p = ps(p, "  skyhook: on=");
    p = pu(p, (unsigned int)g_skyhook_on);
    p = ps(p, " roll=");
    p = pf2(p, g_skyhook_roll);
    p = ps(p, " pitch=");
    p = pf2(p, g_skyhook_pitch);
    p = ps(p, " min_kmh=");
    p = pf2(p, g_skyhook_min_kmh);
    log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "level_assist: on=");
    p = pu(p, (unsigned int)g_level_assist_on);
    p = ps(p, " str=");
    p = pf2(p, g_level_strength);
    p = ps(p, " slope_boost=");
    p = pf2(p, g_level_slope_boost);
    p = ps(p, " dead_deg=");
    p = pf2(p, g_level_deadzone_deg);
    p = ps(p, " max_a=");
    p = pf2(p, g_level_max_accel);
    log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "terrain_flow: on=");
    p = pu(p, (unsigned int)g_tflow_on);
    p = ps(p, " carry=");
    p = pf2(p, g_tflow_carry);
    p = ps(p, " anti_stub=");
    p = pf2(p, g_tflow_anti_stub);
    p = ps(p, " soft_floor=");
    p = pf2(p, g_tflow_soft_floor);
    p = ps(p, " nose_lift=");
    p = pf2(p, g_tflow_nose_lift);
    log_write(line, (unsigned int)(p - line));

    {
        uintptr_t addon_cb_addr = 0, ufloat8_addr = 0, addon_added_addr = 0;
        int need_addon = g_chassis_skid_on || g_on[G_IMPACT_RESHAPE] || g_on[G_FALLEN_TREE] || g_on[G_STATIC_SURF];
        if (locate_addon_contact_vtable(base, img, line, &g_addon_contact_vtbl, &addon_cb_addr, &ufloat8_addr,
                                        &addon_added_addr)) {
            unsigned char u8 = 0;
            g_orig_addon_contact_cb = (addon_contact_cb_fn)addon_cb_addr;
            g_orig_addon_added_cb = (contact_added_cb_fn)addon_added_addr;
            g_ufloat8_from_float = (hk_ufloat8_fn)ufloat8_addr;
            if (twk_can_call_game_code((const void *)g_ufloat8_from_float)) {
                g_ufloat8_from_float(&u8, &g_chassis_skid_fric);
                g_chassis_skid_fric_u8 = (u8 != 0u) ? u8 : 10u;
                u8 = 0;
                g_ufloat8_from_float(&u8, &g_impact_chassis_fric);
                g_impact_chassis_fric_u8 = (u8 != 0u) ? u8 : 68u;
            }
            if (need_addon) {
                p = line;
                p = ps(p, "addon_contact: vtbl @ RVA 0x");
                p = px(p, (unsigned int)(g_addon_contact_vtbl - (uintptr_t)base), 8);
                p = ps(p, " cb @ RVA 0x");
                p = px(p, (unsigned int)(addon_cb_addr - (uintptr_t)base), 8);
                p = ps(p, " added @ RVA 0x");
                p = px(p, (unsigned int)(addon_added_addr - (uintptr_t)base), 8);
                p = ps(p, " ufloat8 @ RVA 0x");
                p = px(p, (unsigned int)(ufloat8_addr - (uintptr_t)base), 8);
                *p = 0;
                log_line(line);
            }
        } else if (need_addon) {
            log_line(line);
            log_line("addon_contact: vtable not found; ChassisSkid & addon contact/TOI hooks disabled this run.");
            g_chassis_skid_on = 0;
        }
    }

    {
        uintptr_t wheel_cb_addr = 0, wheel_added_addr = 0;
        if (locate_wheel_contact_vtable(base, img, line, &g_wheel_contact_vtbl, &wheel_cb_addr, &wheel_added_addr)) {
            g_orig_wheel_added_cb = (contact_added_cb_fn)wheel_added_addr;
            if (g_on[G_IMPACT_RESHAPE] || g_on[G_FALLEN_TREE]) {
                p = line;
                p = ps(p, "wheel_contact: vtbl @ RVA 0x");
                p = px(p, (unsigned int)(g_wheel_contact_vtbl - (uintptr_t)base), 8);
                p = ps(p, " cb @ RVA 0x");
                p = px(p, (unsigned int)(wheel_cb_addr - (uintptr_t)base), 8);
                p = ps(p, " added @ RVA 0x");
                p = px(p, (unsigned int)(wheel_added_addr - (uintptr_t)base), 8);
                *p = 0;
                log_line(line);
            }
        } else if (g_on[G_IMPACT_RESHAPE] || g_on[G_FALLEN_TREE]) {
            log_line(line);
            log_line("wheel_contact: vtable not found; wheel TOI hook disabled this run.");
        }
    }

    p = line;
    p = ps(p, "chassis_skid: on=");
    p = pu(p, (unsigned int)g_chassis_skid_on);
    p = ps(p, " allow=");
    p = pf2(p, g_chassis_floor_allow);
    p = ps(p, " fric=");
    p = pf2(p, g_chassis_skid_fric);
    p = ps(p, " lift=");
    p = pf2(p, g_chassis_skid_lift);
    log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "impact_reshape: on=");
    p = pu(p, (unsigned int)g_on[G_IMPACT_RESHAPE]);
    p = ps(p, " hard_cap=");
    p = pf2(p, g_impact_hard_pen_cap * 1000.0f);
    p = ps(p, "mm");
    p = ps(p, " vy_th=");
    p = pf2(p, g_impact_launch_vy_thresh);
    p = ps(p, " ang_th=");
    p = pf2(p, g_impact_launch_ang_thresh);
    p = ps(p, " damp=");
    p = pf2(p, g_impact_launch_damp);
    p = ps(p, " reb_damp=");
    p = pf2(p, g_impact_rebound_damp);
    p = ps(p, " fric=");
    p = pf2(p, g_impact_chassis_fric);
    p = ps(p, " wterr_cap=");
    p = pf2(p, g_impact_wheel_terr_cap);
    log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "mud_thrust_fix: on=");
    p = pu(p, (unsigned int)g_on[G_MUD_THRUST_FIX]);
    p = ps(p, " rhs_cap=");
    p = pf2(p, g_mud_fric_rhs_cap);
    p = ps(p, " tau_floor=");
    p = pf2(p, g_mud_fric_tau_floor);
    if (g_mud_thrust_skip_target) {
        p = ps(p, " skip_rva=0x");
        p = px(p, (unsigned int)(g_mud_thrust_skip_target - base), 8);
    }
    log_write(line, (unsigned int)(p - line));

    if (find_force_gear_reset(base, img)) {
        if (g_on[G_HIGH_GEAR_DOWNSHIFT]) {
            p = line;
            p = ps(p, "hgear_ui_sync: force_reset @ RVA 0x");
            p = px(p, (unsigned int)(g_force_gear_reset_fn - base), 8);
            *p = 0;
            log_line(line);
        }
    } else if (g_on[G_HIGH_GEAR_DOWNSHIFT]) {
        log_line("hgear_ui_sync: FireOnGearForcedReset not found; HUD will keep H indicator on auto downshift.");
    }

    if (g_on[G_SCOUT_FLOAT]) {
        if (g_find_truck_desc) {
            p = line;
            p = ps(p, "scout_float: find_truck_desc @ RVA 0x");
            p = px(p, (unsigned int)((uintptr_t)(const void *)g_find_truck_desc - (uintptr_t)base), 8);
            *p = 0;
            log_line(line);
        } else {
            log_line("scout_float: find_truck_desc not found; ScoutFloat disabled this run.");
        }
    }

    if (g_on[G_DAMAGE] && (!L->s[S_WHEEL_DAMAGE].found || !g_orig_brake_step))
        log_line("wheel damage curve unavailable, keeping original wheel event multiplier.");
    if (!find_dmg(base, L, line) && g_on[G_DAMAGE]) {
        log_line(line);
        log_line("damage hook: rebuild pattern not found; DamageMultiplier disabled this run.");
        g_on[G_DAMAGE] = 0;
    }

    if (!find_dmg_coupled(base, img, L, line, &vm_exec, &get_member, &var_dtor, &push_frame, &pop_frame)) {
        if (g_on[G_DAMAGE] || (g_on[G_HIGH_GEAR_DOWNSHIFT] && g_force_gear_reset_fn) || g_on[G_AUTO_AWD]) {
            log_line(line);
            log_line("damage hook: coupled wheel->suspension pattern not found; coupled/UI-sync SSL hook disabled.");
        }
    } else if (!locate_mr_destroy(base, img, line, NULL, &g_ssl_strpool_ptr)) {
        if (g_on[G_DAMAGE] || (g_on[G_HIGH_GEAR_DOWNSHIFT] && g_force_gear_reset_fn) || g_on[G_AUTO_AWD]) {
            log_line(line);
            log_line("damage hook: SSL string-pool not found; coupled/UI-sync SSL hook disabled.");
        }
        L->s[S_DMG_COUPLED].found = 0;
        L->s[S_DMG_COUPLED].site = NULL;
    } else {
        if (g_on[G_DAMAGE] && !L->s[S_DAMAGE_STORE].found)
            log_line("DMG_store layout mismatch, direct collision filtering unavailable.");
        g_ssl_vm_exec = vm_exec;
        g_ssl_get_member = get_member;
        g_variant_dtor = var_dtor;
        g_ssl_push_frame = push_frame;
        g_ssl_pop_frame = pop_frame;
        if (!g_on[G_DAMAGE]) g_dist_fn_desc = 1;
    }

    if (!find_recover(base, img, L, line)) {
        if (g_on[G_RECOVER]) {
            log_line(line);
            log_line("recover hook: pattern not found; RecoverKeepCargo disabled this run.");
            g_on[G_RECOVER] = 0;
        }
    } else if (!g_ssl_strpool_ptr && !locate_mr_destroy(base, img, line, NULL, &g_ssl_strpool_ptr)) {
        if (g_on[G_RECOVER]) {
            log_line(line);
            log_line("recover hook: SSL string-pool not found; RecoverKeepCargo disabled this run.");
            g_on[G_RECOVER] = 0;
        }
    }

    if (!find_recover_unpacked(base, img, L, line, &g_ssl_strpool_ptr) && g_on[G_RECOVER_UNPACKED]) {
        log_line(line);
        log_line("recover unpacked hook: pattern not found; RecoverKeepUnpackedCargo disabled this run.");
        g_on[G_RECOVER_UNPACKED] = 0;
    }

    if (!find_qw_helpers(base, img, line, &g_qw_xml_child, &g_qw_xml_float) && g_on[G_QUICK_WINCH]) {
        log_line(line);
        log_line("quick_winch hook: XML helper pattern not found; QuickWinchSmart disabled this run.");
        g_on[G_QUICK_WINCH] = 0;
    }
}
