#ifndef HZ240_SCANNER_H
#define HZ240_SCANNER_H

/* ------------------------------------------------------------------ */
/* site validation & batch locate (core engine in sr_pe_scan.h)        */
/* ------------------------------------------------------------------ */
static int state_p1(unsigned char *base, unsigned int img, unsigned char *site)
{
    return state_disp_u32(base, img, site, FB_1_60, FB_1_240, 1, 1);
}

static int state_bytes(const unsigned char *p, const char *oldhex, const char *newhex, int n)
{
    if (hexcmp(p, newhex, n)) return ST_NEW;
    if (hexcmp(p, oldhex, n)) return ST_OLD;
    return ST_BAD;
}

static int state_hook_site(const unsigned char *p, const char *oldhex, int n, unsigned char patched_op)
{
    if (hexcmp(p, oldhex, n)) return ST_OLD;
    if (p[0] == patched_op) return ST_NEW;
    return ST_BAD;
}

/* core sites: everything except P4 (P4 is required only when the exe is
 * still pristine; a statically patched exe is detected via the rest). */
static int find_core(unsigned char *base, unsigned int img, Locate *L, char *err, unsigned int errn)
{
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat upats[S_COUNT];
    unsigned char *uhits[S_COUNT];
    int ucnts[S_COUNT];
    const char *upat_str[S_COUNT];
    int site_to_u[S_COUNT];
    int n_unique = 0;
    unsigned int k;

    if (!text_range(base, &text, &tlen)) {
        err[0] = 0;
        (void)errn;
        return 0;
    }
    for (k = 0; k < S_COUNT; k++) {
        const char *psrc;
        int u, found_u = -1;
        if (g_sites[k].flags & SFLAG_P4_ONLY) {
            site_to_u[k] = -1;
            continue;
        }
        psrc = g_sites[k].pattern;
        for (u = 0; u < n_unique; u++) {
            if (strcmp(psrc, upat_str[u]) == 0) {
                found_u = u;
                break;
            }
        }
        if (found_u < 0) {
            if (!pat_parse(psrc, &upats[n_unique])) return 0;
            upat_str[n_unique] = psrc;
            found_u = n_unique++;
        }
        site_to_u[k] = found_u;
    }
    pat_find_batch(upats, n_unique, text, tlen, uhits, ucnts);

    for (k = 0; k < S_COUNT; k++) {
        int cnt;
        if (g_sites[k].flags & SFLAG_P4_ONLY) continue;
        cnt = ucnts[site_to_u[k]];
        if (cnt != 1) {
            char *p = err;
            p = ps(p, "pattern ");
            p = ps(p, g_sites[k].name);
            p = ps(p, " matched ");
            p = pu(p, (unsigned int)cnt);
            p = ps(p, " times (need exactly 1)");
            *p = 0;
            return 0;
        }
        L->s[k].site = uhits[site_to_u[k]] + g_sites[k].pat_off;
        L->s[k].found = 1;
    }

    L->s[S_P1].state = state_p1(base, img, L->s[S_P1].site);
    L->s[S_B1].state = state_bytes(L->s[S_B1].site, "f30f1183bc000000", "e96d5c5901909090", 8);
    L->s[S_B2].state = state_bytes(L->s[S_B2].site, "f30f1183c0000000", "e95e5c5901909090", 8);
    L->s[S_ENG].state = state_bytes(L->s[S_ENG].site, "f30f118780000000", "e9df4fb8ffcccccc", 8);
    L->s[S_WINCH].state = state_bytes(L->s[S_WINCH].site, "f30f114304", "e82ae55701", 5);
    L->s[S_WINCH_REEL].state = state_hook_site(L->s[S_WINCH_REEL].site, "f30f100d", 4, 0xE9);
    if (hexcmp(L->s[S_HB].site, "e8315a5901", 5)) {
        L->s[S_HB].state = ST_NEW;
    } else if (L->s[S_HB].site[0] == 0xE8) {
        int32_t d;
        unsigned char *t;
        memcpy(&d, L->s[S_HB].site + 1, 4);
        t = L->s[S_HB].site + 5 + d;
        L->s[S_HB].state = image_ok(base, img, t, 4) ? ST_OLD : ST_NEW;
    } else {
        L->s[S_HB].state = ST_BAD;
    }
    if (hexcmp(L->s[S_WATER].site, "440f2835", 4)) {
        int32_t d;
        unsigned char *t;
        unsigned int fb = 0;
        memcpy(&d, L->s[S_WATER].site + 4, 4);
        t = L->s[S_WATER].site + 8 + d;
        L->s[S_WATER].state = (image_ok(base, img, t, 4) && rd_u32(t, &fb) && fb == 0x42700000u) ? ST_OLD : ST_BAD;
    } else if (L->s[S_WATER].site[0] == 0xE8 || L->s[S_WATER].site[0] == 0xE9) {
        L->s[S_WATER].state = ST_NEW;
    } else {
        L->s[S_WATER].state = ST_BAD;
    }

    L->s[S_HYD].state = state_hook_site(L->s[S_HYD].site, "f3410f11771c", 6, 0xE9);
    L->s[S_FRIC_BUILD_ROLL].state = state_hook_site(L->s[S_FRIC_BUILD_ROLL].site, "f3410f594618", 6, 0xE9);
    L->s[S_FRIC_BUILD_2D3D].state = state_hook_site(L->s[S_FRIC_BUILD_2D3D].site, "f3450f594e18", 6, 0xE9);
    L->s[S_FRIC_2D_S1].state = state_hook_site(L->s[S_FRIC_2D_S1].site, "0f28de0f59de", 6, 0xE9);
    L->s[S_FRIC_3D_S1].state = state_hook_site(L->s[S_FRIC_3D_S1].site, "410f28c80f28df", 7, 0xE9);
    L->s[S_FRIC_2D_S2].state = state_hook_site(L->s[S_FRIC_2D_S2].site, "0f28de0f59de", 6, 0xE9);
    L->s[S_FRIC_3D_S2].state = state_hook_site(L->s[S_FRIC_3D_S2].site, "410f28c8410f59c8", 8, 0xE9);
    L->s[S_FRIC_2D_S3].state = state_hook_site(L->s[S_FRIC_2D_S3].site, "0f28df0f59df", 6, 0xE9);
    L->s[S_FRIC_3D_S3].state = state_hook_site(L->s[S_FRIC_3D_S3].site, "410f28c8410f59c8", 8, 0xE9);
    L->s[S_FRIC_ROLL].state = state_hook_site(L->s[S_FRIC_ROLL].site, "0f28c50f59c5", 6, 0xE9);
    L->s[S_BRAKE].state = state_hook_site(L->s[S_BRAKE].site, "0f28cff30f5cce488bcb", 10, 0xE9);
    if (hexcmp(L->s[S_HB_BRAKE].site, "488b01488d15", 6) && hexcmp(L->s[S_HB_BRAKE].site + 10, "ff90a0000000", 6))
        L->s[S_HB_BRAKE].state = ST_OLD;
    else if (L->s[S_HB_BRAKE].site[0] == 0xE9)
        L->s[S_HB_BRAKE].state = ST_NEW;
    else
        L->s[S_HB_BRAKE].state = ST_BAD;
    L->s[S_BRAKE_LOCK].state = state_hook_site(L->s[S_BRAKE_LOCK].site, "488b8f080100004885c9", 10, 0xE9);
    L->s[S_DRIVE_DT].state = state_hook_site(L->s[S_DRIVE_DT].site, "f3440f5915", 5, 0xE9);
    L->s[S_DRIVE_REACTION].state = state_hook_site(L->s[S_DRIVE_REACTION].site, "f30f591d", 4, 0xE9);
    L->s[S_DRIVE_OVERSPEED].state = state_hook_site(L->s[S_DRIVE_OVERSPEED].site, "f30f5905", 4, 0xE9);
    L->s[S_CONTACT_RHS].state = state_hook_site(L->s[S_CONTACT_RHS].site, "f3410f595e20", 6, 0xE9);
    L->s[S_LIMIT_RHS].state = state_hook_site(L->s[S_LIMIT_RHS].site, "f30f105a20", 5, 0xE9);
    L->s[S_LIMIT_BOUNDS].state = state_hook_site(L->s[S_LIMIT_BOUNDS].site, "f30f59c2f30f59ca", 8, 0xE9);
    L->s[S_ANG_LIMIT_RHS].state =
        state_hook_site(L->s[S_ANG_LIMIT_RHS].site, "f30f104d50f30f105554f30f105e08", 15, 0xE9);
    L->s[S_ANG_FRIC_RHS].state =
        state_hook_site(L->s[S_ANG_FRIC_RHS].site, "0f2852e0f30f104620f3430f105c02f4", 16, 0xE9);
    L->s[S_SOFT_EFF].state = state_hook_site(L->s[S_SOFT_EFF].site, "f30f1005", 4, 0xE9);
    L->s[S_SOFT_RHS].state = state_hook_site(L->s[S_SOFT_RHS].site, "f30f105a20440f59c7", 9, 0xE9);
    L->s[S_SUB_BODY_DT].state = state_disp_u32(base, img, L->s[S_SUB_BODY_DT].site, FB_1_60, FB_1_240, 1, 1);
    L->s[S_SUB_OBJ_DT].state = state_disp_u32(base, img, L->s[S_SUB_OBJ_DT].site, FB_1_60, FB_1_240, 1, 1);
    L->s[S_WHEEL_SUB_ANG].state = state_hook_site(L->s[S_WHEEL_SUB_ANG].site, "440f591d", 4, 0xE8);
    L->s[S_BODY_SUPPORT].state = state_hook_site(L->s[S_BODY_SUPPORT].site, "f30f584d44", 5, 0xE8);
    L->s[S_WHEEL_SUPPORT].state = state_hook_site(L->s[S_WHEEL_SUPPORT].site, "f30f584c2434", 6, 0xE8);
    L->s[S_WHEEL_SUB_LIN].state = state_hook_site(L->s[S_WHEEL_SUB_LIN].site, "0f5905", 3, 0xE8);
    L->s[S_ACTIVE_SUSP].state = state_hook_site(L->s[S_ACTIVE_SUSP].site, "f30f1081e00d0000", 8, 0xE9);
    L->s[S_ACTIVE_SUSP2].state = state_hook_site(L->s[S_ACTIVE_SUSP2].site, "f30f1081e00d0000", 8, 0xE9);
    /* PostSolve calls this exact setter with the live constraint and norm.
     * Fail open to ordinary breakable logic if either instruction changes. */
    unsigned char *br = L->s[S_BREAKABLE].site;
    L->ice_set_broken = NULL;
    if (br >= base + 0x3e9 && image_ok(base, img, br, 0x61) && hexcmp(br + 0x5c, "e8b6fbffff", 5) &&
        hexcmp(br - 0x3e9, "4883ec58488b42604533c9440fb75140", 16))
        L->ice_set_broken = br - 0x3e9;
    L->s[S_BREAKABLE].state = state_hook_site(L->s[S_BREAKABLE].site, "f30f107f44", 5, 0xE9);
    L->s[S_CAM_FP].state = state_hook_site(L->s[S_CAM_FP].site, "f3440f58a360020000", 9, 0xE9);

    /* Camera smoothing disp32 constants inside combineDriveCameraAction::applyAction. */
    L->s[S_CAM_ORI_K].state = state_disp_u32(base, img, L->s[S_CAM_ORI_K].site, 0x3A51B717u, 0x3851B717u, 1, 1);
    L->s[S_CAM_ORI_SMOOTH].state =
        state_disp_u32(base, img, L->s[S_CAM_ORI_SMOOTH].site, 0x424C14E6u, 0x414C14E6u, 1, 1);
    L->s[S_CAM_ORI_DAMP].state = state_disp_u32(base, img, L->s[S_CAM_ORI_DAMP].site, 0x3F75C28Fu, 0x3F7D6693u, 1, 1);
    L->s[S_CAM_ORI_DEAD].state = state_disp_u32(base, img, L->s[S_CAM_ORI_DEAD].site, 0x3F19999Au, 0x3F614F01u, 1, 1);
    L->s[S_CAM_POSX_SMOOTH].state =
        state_disp_u32(base, img, L->s[S_CAM_POSX_SMOOTH].site, 0x431C4000u, 0x421C4000u, 1, 1);
    L->s[S_CAM_POSY_SMOOTH].state =
        state_disp_u32(base, img, L->s[S_CAM_POSY_SMOOTH].site, 0x42C80000u, 0x41C80000u, 1, 1);
    L->s[S_CAM_POSZ_SMOOTH].state =
        state_disp_u32(base, img, L->s[S_CAM_POSZ_SMOOTH].site, 0x431C4000u, 0x421C4000u, 1, 1);
    L->s[S_CAM_POS_K].state = state_disp_u32(base, img, L->s[S_CAM_POS_K].site, 0x3A51B717u, 0x3851B717u, 1, 1);
    L->s[S_CAM_POS_DAMP].state = state_disp_u32(base, img, L->s[S_CAM_POS_DAMP].site, 0x3F7AE148u, 0x3F7EB5D5u, 1, 1);
    L->s[S_CAM_POS_DEAD].state = state_disp_u32(base, img, L->s[S_CAM_POS_DEAD].site, 0x3F333333u, 0x3F6A2934u, 1, 1);

    /* Wheel & Addon per-step maxImpulsePerStep disp32 constants inside combineWheelListener / combineTruckAddonContactListener. */
    {
        float f50 = 50.0f * g_wheel_impulse_scale, f500 = 500.0f * g_wheel_impulse_scale, f420 = 420.0f * 0.25f;
        unsigned int u50, u500, u420;
        memcpy(&u50, &f50, 4);
        memcpy(&u500, &f500, 4);
        memcpy(&u420, &f420, 4);
        L->s[S_WHEEL_IMP_50].state = state_disp_u32(base, img, L->s[S_WHEEL_IMP_50].site, 0x42480000u, u50, 1, 1);
        L->s[S_WHEEL_IMP_500].state = state_disp_u32(base, img, L->s[S_WHEEL_IMP_500].site, 0x43FA0000u, u500, 1, 1);
        L->s[S_ADDON_IMP].state = state_disp_u32(base, img, L->s[S_ADDON_IMP].site, 0x43D20000u, u420, 1, 1);
    }

    /* CABIN_dt @ 0xA18447 & CLIENT_move_dt @ 0xA18310: 1/60 -> 1/240. */
    L->s[S_CABIN_DT].state = state_p1(base, img, L->s[S_CABIN_DT].site);
    L->s[S_CLIENT_MOVE_DT].state = state_p1(base, img, L->s[S_CLIENT_MOVE_DT].site);
    L->s[S_PHYS_STEP_TICK].state = state_hook_site(L->s[S_PHYS_STEP_TICK].site, "41ffc6498b4f20", 7, 0xE9);
    L->s[S_BODY_DIG].state = state_hook_site(L->s[S_BODY_DIG].site, "488b4d08488d542430", 9, 0xE9);
    L->s[S_SUB_BODY_ANG].state = state_hook_site(L->s[S_SUB_BODY_ANG].site, "f30f58c0f3410f5dc2f3440f5cd0", 14, 0xE9);
    L->s[S_WHEEL_SUB_THRUST].state = state_hook_site(L->s[S_WHEEL_SUB_THRUST].site, "0f59dc0f28442430", 8, 0xE9);

    /* Per-substep EMA 240Hz normalization disp32 sites inside combineTruckAction / FUN_140c41d10. */
    L->s[S_EMA_LOAD_KEEP].state = state_disp_u32(base, img, L->s[S_EMA_LOAD_KEEP].site, 0x3F19999Au, 0x3F614F01u, 1, 1);
    L->s[S_EMA_LOAD_NEW].state = state_disp_u32(base, img, L->s[S_EMA_LOAD_NEW].site, 0x3ECCCCCDu, 0x3DF587FAu, 1, 1);
    L->s[S_EMA_DW_NEW].state = state_disp_u32(base, img, L->s[S_EMA_DW_NEW].site, 0x3F333333u, 0x3F8513DEu, 1, 1);
    L->s[S_EMA_DW_KEEP].state = state_disp_u32(base, img, L->s[S_EMA_DW_KEEP].site, 0x3E99999Au, 0x3F3D7611u, 1, 1);
    L->s[S_EMA_TQ_KEEP].state = state_disp_u32(base, img, L->s[S_EMA_TQ_KEEP].site, 0x3F4CCCCDu, 0x3F721C1Fu, 1, 1);
    L->s[S_EMA_TQ_NEW].state = state_disp_u32(base, img, L->s[S_EMA_TQ_NEW].site, 0x3E4CCCCDu, 0x3D5E3E0Cu, 1, 1);

    L->s[S_DEACT_MT].state = state_hook_site(L->s[S_DEACT_MT].site, "0fb681ef030000", 7, 0xE9);
    L->s[S_DEACT_ST].state = state_hook_site(L->s[S_DEACT_ST].site, "0fb681ef030000", 7, 0xE9);
    L->s[S_DEACT_INTEG_S].state = state_hook_site(L->s[S_DEACT_INTEG_S].site, "0fb64311ffc0884311", 9, 0xE9);
    L->s[S_DEACT_INTEG_M].state = state_hook_site(L->s[S_DEACT_INTEG_M].site, "0fb64711ffc0884711", 9, 0xE9);

    /* 1st-person speed lead 0.025f @ 0xA188BE: keep net cabin-to-camera offset equal to 60Hz (-8.33ms * v). */
    {
        float f_lead = 0.0178552f;
        unsigned int u_lead;
        memcpy(&u_lead, &f_lead, 4);
        L->s[S_CAM_FP_LEAD].state = state_disp_u32(base, img, L->s[S_CAM_FP_LEAD].site, 0x3CCCCCCDu, u_lead, 1, 1);
    }

    L->s[S_FRAME_DT_CAP].state = state_hook_site(L->s[S_FRAME_DT_CAP].site, "0f28ce498b4f20", 7, 0xE9);
    L->s[S_WHEEL_VFWD].state = state_hook_site(L->s[S_WHEEL_VFWD].site, "f30f589370010000f30f5915", 12, 0xE9);
    L->s[S_WHEEL_WET_DRY].state = state_disp_u32(base, img, L->s[S_WHEEL_WET_DRY].site, 0x3DAAAAABu, 0x3CAAAAABu, 1, 1);
    L->s[S_WHEEL_MUD_SHED].state =
        state_disp_u32(base, img, L->s[S_WHEEL_MUD_SHED].site, 0x3CCCCCCEu, 0x3BCCCCCEu, 1, 1);
    L->s[S_WHEEL_MUD_GAIN].state =
        state_disp_u32(base, img, L->s[S_WHEEL_MUD_GAIN].site, 0x3C03126Fu, 0x3B03126Fu, 1, 1);
    L->s[S_WHEEL_MUD_WASH].state =
        state_disp_u32(base, img, L->s[S_WHEEL_MUD_WASH].site, 0x3B03126Fu, 0x3A03126Fu, 1, 1);
    L->s[S_ICE_ENTER].state = state_hook_site(L->s[S_ICE_ENTER].site, "488b593080794800", 8, 0xE9);
    L->s[S_ICE_SAMPLE].state = state_hook_site(L->s[S_ICE_SAMPLE].site, "ff97f0000000", 6, 0xE9);
    L->s[S_ICE_LINEAR].state = state_hook_site(L->s[S_ICE_LINEAR].site, "ff9098000000", 6, 0xE9);
    L->s[S_ICE_ANGULAR].state = state_hook_site(L->s[S_ICE_ANGULAR].site, "ff90a0000000", 6, 0xE9);
    L->s[S_ICE_EXIT].state = state_hook_site(L->s[S_ICE_EXIT].site, "4c8d9c24b0000000", 8, 0xE9);
    L->s[S_ICE_IDLE].state = state_hook_site(L->s[S_ICE_IDLE].site, "80781a007549", 6, 0xE9);
    L->s[S_ICE_POSE].state = state_hook_site(L->s[S_ICE_POSE].site, "498b4c3618", 5, 0xE9);
    L->s[S_ICE_LIST].state = state_hook_site(L->s[S_ICE_LIST].site, "4d8b87a8000000", 7, 0xE9);
    L->s[S_ICE_UNLOAD].state = state_hook_site(L->s[S_ICE_UNLOAD].site, "4584f6740a", 5, 0xE9);
    L->s[S_ICE_RETIRED].state = state_hook_site(L->s[S_ICE_RETIRED].site, "48897c2428", 5, 0xE9);
    L->s[S_ICE_CREATED].state = state_hook_site(L->s[S_ICE_CREATED].site, "488946184885c0", 7, 0xE9);
    L->s[S_ICE_OCC].state = state_hook_site(L->s[S_ICE_OCC].site, "488b48784885c9", 7, 0xE9);
    L->s[S_MUD_SURFACE].state = state_hook_site(L->s[S_MUD_SURFACE].site, "4c89642420", 5, 0xE9);
    L->s[S_MUD_TERRAIN].state = state_hook_site(L->s[S_MUD_TERRAIN].site, "4889742420", 5, 0xE9);
    L->s[S_ICE50_PHYS].state = state_hook_site(L->s[S_ICE50_PHYS].site, "48895c2408", 5, 0xE9);
    L->s[S_ICE50_PRE].state = state_hook_site(L->s[S_ICE50_PRE].site, "488bc44156", 5, 0xE9);
    L->s[S_ICE50_DONE].state = state_hook_site(L->s[S_ICE50_DONE].site, "c64610014c8d5c2450", 9, 0xE9);
    L->s[S_ICE50_SAVE_IN].state = state_hook_site(L->s[S_ICE50_SAVE_IN].site, "488bc44c894018", 7, 0xE9);
    L->s[S_ICE50_READ_IN].state = state_hook_site(L->s[S_ICE50_READ_IN].site, "44894c2420", 5, 0xE9);
    L->s[S_ICE50_SAVE_OUT].state = state_hook_site(L->s[S_ICE50_SAVE_OUT].site, "0f28b424d0010000", 8, 0xE9);
    L->s[S_ICE50_READ_OUT].state = state_hook_site(L->s[S_ICE50_READ_OUT].site, "488b9c24b0140000", 8, 0xE9);
    L->s[S_ICE50_REPLAY].state = state_hook_site(L->s[S_ICE50_REPLAY].site, "498b5638488b8e18010000", 11, 0xE9);
    L->s[S_ICE50_LIST].state = state_hook_site(L->s[S_ICE50_LIST].site, "4c8b40084c2b00", 7, 0xE9);
    L->s[S_ICE50_TICK].state = state_hook_site(L->s[S_ICE50_TICK].site, "488b4c2460", 5, 0xE9);
    L->s[S_ICE50_RAW].state = state_hook_site(L->s[S_ICE50_RAW].site, "488b5530498bce", 7, 0xE9);
    L->s[S_ICE50_PARSE].state = state_hook_site(L->s[S_ICE50_PARSE].site, "4c8bc5488bd6", 6, 0xE9);
    L->s[S_ICE50_LOAD].state = state_hook_site(L->s[S_ICE50_LOAD].site, "4c8d4508498bd6", 7, 0xE9);
    L->s[S_ICE50_OPEN].state = state_hook_site(L->s[S_ICE50_OPEN].site, "418bf0448bf24c8bf9", 9, 0xE9);
    L->s[S_ICE50_SKIPPED].state = state_hook_site(L->s[S_ICE50_SKIPPED].site, "84c00f845a010000", 8, 0xE9);
    L->s[S_ICE50_REFRESH].state = state_hook_site(L->s[S_ICE50_REFRESH].site, "488bcee8784dffff", 8, 0xE9);
    L->s[S_ICE50_CLOSE].state = state_hook_site(L->s[S_ICE50_CLOSE].site, "488b1f488b0b", 6, 0xE9);
    L->s[S_MUD_QUEUE].state = state_hook_site(L->s[S_MUD_QUEUE].site, "4889442420", 5, 0xE9);
    L->s[S_MUD_ALT].state = state_hook_site(L->s[S_MUD_ALT].site, "4889442420", 5, 0xE9);
    L->s[S_MUD_START].state = state_hook_site(L->s[S_MUD_START].site, "80bedd00000000", 7, 0xE9);
    L->s[S_MUD_MODEL].state = state_hook_site(L->s[S_MUD_MODEL].site, "4533c9448b442454", 8, 0xE9);
    L->s[S_MUD_TREAD].state = state_hook_site(L->s[S_MUD_TREAD].site, "488b465848394650", 8, 0xE9);
    L->s[S_MUD_END].state = state_hook_site(L->s[S_MUD_END].site, "80bd9001000000", 7, 0xE9);
    L->s[S_MUD_WHEEL].state = state_hook_site(L->s[S_MUD_WHEEL].site, "440f2fab70010000", 8, 0xE9);
    L->s[S_MUD_FINISH].state = state_hook_site(L->s[S_MUD_FINISH].site, "ff9090030000", 6, 0xE9);
    L->s[S_MUD_EXEC].state = state_hook_site(L->s[S_MUD_EXEC].site, "ff90d0010000", 6, 0xE9);
    L->s[S_Z_TRUCK].state = state_hook_site(L->s[S_Z_TRUCK].site, "498b8fe8010000", 7, 0xE9);
    L->s[S_Z_AREA].state = state_hook_site(L->s[S_Z_AREA].site, "498b4d30488bb9a8000000", 11, 0xE9);
    L->s[S_Z_MAIN].state = state_hook_site(L->s[S_Z_MAIN].site, "0f1083cc000000", 7, 0xE9);
    L->s[S_Z_BREAK].state = state_hook_site(L->s[S_Z_BREAK].site, "0f1087cc000000", 7, 0xE9);
    L->s[S_Z_ADDON].state = state_hook_site(L->s[S_Z_ADDON].site, "0f1087cc000000", 7, 0xE9);
    L->s[S_Z_BEGIN].state = state_hook_site(L->s[S_Z_BEGIN].site, "ba01000000", 5, 0xE9);
    L->s[S_Z_INST].state = state_hook_site(L->s[S_Z_INST].site, "e8727f3900", 5, 0xE9);
    L->s[S_Z_DRAW].state = state_hook_site(L->s[S_Z_DRAW].site, "e8d27d3900", 5, 0xE9);
    L->s[S_SEAM_IN].state = state_hook_site(L->s[S_SEAM_IN].site, "48c744247800000000", 9, 0xE9);
    L->s[S_SEAM_OUT].state = state_hook_site(L->s[S_SEAM_OUT].site, "ffc7418b4704", 6, 0xE9);
    L->s[S_Z_DONE].state = state_hook_site(L->s[S_Z_DONE].site, "488d8db0020000", 7, 0xE9);

    L->s[S_MUD_COPY].state = state_hook_site(L->s[S_MUD_COPY].site, "e862f81401", 5, 0xE9);
    L->s[S_ICE_IMPRINT].state = state_hook_site(L->s[S_ICE_IMPRINT].site, "450fb6879c010000", 8, 0xE9);
    unsigned char *area = L->s[S_ICE_NEAR].site;
    L->s[S_ICE_NEAR].state =
        image_ok(base, img, area, 0xdd + 19) && hexcmp(area + 0xdd, "c6458001498b56084939561074150f10442470", 19)
            ? state_hook_site(area, "8b8668070000", 6, 0xE9)
            : ST_BAD;
    L->s[S_ICE_REMOVED].state = state_hook_site(L->s[S_ICE_REMOVED].site, "e8ee4b1800", 5, 0xE9);
    L->s[S_ICE_SHOW].state = state_hook_site(L->s[S_ICE_SHOW].site, "e8ba9febff", 5, 0xE9);
    L->s[S_ICE_HIDE].state = state_hook_site(L->s[S_ICE_HIDE].site, "488bde488b5528", 7, 0xE9);
    L->s[S_ICE_APPLY].state = state_hook_site(L->s[S_ICE_APPLY].site, "498b07f3420f100cb0", 9, 0xE9);
    L->s[S_ICE_EXTRA].state = state_hook_site(L->s[S_ICE_EXTRA].site, "ff90c8000000", 6, 0xE9);
    L->s[S_ICE_VIEW].state = state_hook_site(L->s[S_ICE_VIEW].site, "498b4f10f30f104108", 9, 0xE9);
    L->s[S_ICE_BLOCK].state = state_hook_site(L->s[S_ICE_BLOCK].site, "41837f6000", 5, 0xE9);
    L->s[S_ICE_REPLAYED].state = state_hook_site(L->s[S_ICE_REPLAYED].site, "41ffc6488b4618", 7, 0xE9);
    L->s[S_ICE_REPLAY].state = state_hook_site(L->s[S_ICE_REPLAY].site, "488b4b30482b4b28", 8, 0xE9);
    L->s[S_ICE_MOTION].state = state_hook_site(L->s[S_ICE_MOTION].site, "4584c9eb04", 5, 0xE9);
    L->s[S_ICE_BREAK].state = state_hook_site(L->s[S_ICE_BREAK].site, "488b41084c8b4828", 8, 0xE9);
    L->s[S_PLANT_CHECK].state = state_hook_site(L->s[S_PLANT_CHECK].site, "0f2f80a8000000", 7, 0xE9);
    L->s[S_PLANT_DMG].state = state_hook_site(L->s[S_PLANT_DMG].site, "f30f58b0a8000000", 8, 0xE9);
    L->s[S_CLIENT_MOVE_POS].state =
        state_hook_site(L->s[S_CLIENT_MOVE_POS].site, "0f296424700f29a42480000000", 13, 0xE9);
    L->s[S_LAUNCH_RAMP].state = state_hook_site(L->s[S_LAUNCH_RAMP].site, "f3440f5996cc000000", 9, 0xE9);
    L->s[S_SHIFT_KICK].state = state_hook_site(L->s[S_SHIFT_KICK].site, "f30f117c2450c6855001000001", 13, 0xE9);

    /* 4 soft hkpMalleableConstraintData::setStrength @ 0x1944120 calls (5B E8 call).
     * Target body is movss [rcx+0x40], xmm1; ret (F3 0F 11 49 40 C3). */
    for (k = 0; k < 4; k++) {
        int midx = S_MALLEABLE_COOP_WINCH + (int)k;
        unsigned char *msite = L->s[midx].site;
        if (msite[0] == 0xE8) {
            int32_t rel;
            unsigned char *tgt;
            memcpy(&rel, msite + 1, 4);
            tgt = msite + 5 + rel;
            if (image_ok(base, img, tgt, 6) && hexcmp(tgt, "f30f114940c3", 6)) {
                L->s[midx].state = ST_OLD;
            } else if (!image_ok(base, img, tgt, 1)) {
                L->s[midx].state = ST_NEW;
            } else {
                L->s[midx].state = ST_BAD;
            }
        } else {
            L->s[midx].state = ST_BAD;
        }
    }

    /* Soft/hard split for SoftContact v49 penetration decay & vel cap (hard: 0.05/N & 1.0f; soft: 0.05 & N). */
    L->s[S_CONTACT_PEN_VEL].state =
        state_hook_site(L->s[S_CONTACT_PEN_VEL].site, "f30f100541636502f30f101535636502", 16, 0xE9);
    L->s[S_CONTACT_PEN_VEL2].state =
        state_disp_u32(base, img, L->s[S_CONTACT_PEN_VEL2].site, 0x3F800000u, 0x40800000u, 1, 1);

    for (k = 0; k < S_COUNT; k++) {
        if (g_sites[k].flags & SFLAG_P4_ONLY) continue;
        if (L->s[k].state == ST_BAD) {
            char *p = err;
            p = ps(p, "site ");
            p = ps(p, g_sites[k].name);
            p = ps(p, " has unexpected bytes at RVA 0x");
            p = px(p, (unsigned int)(L->s[k].site - base), 8);
            if (image_ok(base, img, L->s[k].site, 8)) {
                int bi;
                p = ps(p, " bytes=");
                for (bi = 0; bi < 8; bi++) {
                    if (bi) *p++ = ' ';
                    p = px(p, L->s[k].site[bi], 2);
                }
            }
            *p = 0;
            return 0;
        }
    }
    return 1;
}

static int find_p4(unsigned char *base, Locate *L, char *err)
{
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL;
    int cnt;
    if (!text_range(base, &text, &tlen)) return 0;
    if (!pat_parse(g_sites[S_P4].pattern, &pat)) return 0;
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1) {
        char *p = err;
        p = ps(p, "pattern ");
        p = ps(p, g_sites[S_P4].name);
        p = ps(p, " matched ");
        p = pu(p, (unsigned int)cnt);
        p = ps(p, " times (exe already patched or unsupported build)");
        *p = 0;
        return 0;
    }
    L->s[S_P4].site = hit + g_sites[S_P4].pat_off;
    L->s[S_P4].found = 1;
    L->s[S_P4].state = hexcmp(L->s[S_P4].site, "04000000", 4) ? ST_OLD : ST_BAD;
    return (L->s[S_P4].state == ST_OLD);
}

#endif /* HZ240_SCANNER_H */
