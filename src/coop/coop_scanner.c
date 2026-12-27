#include "coop_internal.h"

/* ------------------------------------------------------------------ */
/* Pattern scanner                                                    */
/* ------------------------------------------------------------------ */
int coop_find_core(unsigned char *base, unsigned int img, Locate *L, char *err, unsigned int errn)
{
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat bpats[S_COUNT];
    unsigned char *bhits[S_COUNT];
    int bcnts[S_COUNT];
    unsigned int k;

    if (!text_range(base, &text, &tlen)) {
        if (err && errn) err[0] = 0;
        return 0;
    }
    for (k = 0; k < (unsigned int)S_COUNT; k++) {
        if (!pat_parse(g_coop_sites[k].pat, &bpats[k])) return 0;
    }
    pat_find_batch(bpats, (int)S_COUNT, text, tlen, bhits, bcnts);

    for (k = 0; k < (unsigned int)S_COUNT; k++) {
        if (bcnts[k] != 1) {
            if (err && errn) {
                char *p = err;
                p = ps(p, "pattern ");
                p = ps(p, g_coop_sites[k].name);
                p = ps(p, " matched ");
                p = pu(p, (unsigned int)bcnts[k]);
                p = ps(p, " times (need exactly 1)");
                *p = 0;
            }
            return 0;
        }
        L->s[k].site = bhits[k] + g_coop_sites[k].off;
        L->s[k].found = 1;
    }

    if (L->s[S_COOP_TS_RECV].site[0] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        coop_m_copy(&rel, L->s[S_COOP_TS_RECV].site + 1, 4);
        tgt = L->s[S_COOP_TS_RECV].site + 5 + rel;
        L->s[S_COOP_TS_RECV].state = image_ok(base, img, tgt, 8) ? ST_OLD : ST_NEW;
    } else {
        L->s[S_COOP_TS_RECV].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_TS_SLEW].site, "8b42048b4a08", 6))
        L->s[S_COOP_TS_SLEW].state = ST_OLD;
    else if (L->s[S_COOP_TS_SLEW].site[0] == 0xE9)
        L->s[S_COOP_TS_SLEW].state = ST_NEW;
    else
        L->s[S_COOP_TS_SLEW].state = ST_BAD;

    g_orig_coop_send_fn = NULL;
    if (L->s[S_COOP_SEND_RATE].site[0] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        coop_m_copy(&rel, L->s[S_COOP_SEND_RATE].site + 1, 4);
        tgt = L->s[S_COOP_SEND_RATE].site + 5 + rel;
        if (image_ok(base, img, tgt, 16) && hexcmp(tgt, "488bc4574154", 6)) {
            L->s[S_COOP_SEND_RATE].state = ST_OLD;
            g_orig_coop_send_fn = (coop_send_fn)(void *)tgt;
        } else if (!image_ok(base, img, tgt, 8)) {
            L->s[S_COOP_SEND_RATE].state = ST_NEW;
        } else {
            L->s[S_COOP_SEND_RATE].state = ST_BAD;
        }
    } else {
        L->s[S_COOP_SEND_RATE].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_BUDGET_P1].site, "41c7431c", 4)) {
        uint32_t imm;
        coop_m_copy(&imm, L->s[S_COOP_BUDGET_P1].site + 4, 4);
        if (imm == 0x00080000u)
            L->s[S_COOP_BUDGET_P1].state = ST_OLD;
        else if (imm >= 0x00080000u && imm <= 0x00400000u)
            L->s[S_COOP_BUDGET_P1].state = ST_NEW;
        else
            L->s[S_COOP_BUDGET_P1].state = ST_BAD;
    } else {
        L->s[S_COOP_BUDGET_P1].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_BUDGET_P2].site, "41c7431c", 4)) {
        uint32_t imm;
        coop_m_copy(&imm, L->s[S_COOP_BUDGET_P2].site + 4, 4);
        if (imm == 0x00040000u)
            L->s[S_COOP_BUDGET_P2].state = ST_OLD;
        else if (imm >= 0x00040000u && imm <= 0x00200000u)
            L->s[S_COOP_BUDGET_P2].state = ST_NEW;
        else
            L->s[S_COOP_BUDGET_P2].state = ST_BAD;
    } else {
        L->s[S_COOP_BUDGET_P2].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_DELAY_UP].site, "448d75df4403f0", 7))
        L->s[S_COOP_DELAY_UP].state = ST_OLD;
    else if (L->s[S_COOP_DELAY_UP].site[0] == 0xE9)
        L->s[S_COOP_DELAY_UP].state = ST_NEW;
    else
        L->s[S_COOP_DELAY_UP].state = ST_BAD;

    if (hexcmp(L->s[S_COOP_TELEPORT_GUARD].site, "84db741484c07410", 8))
        L->s[S_COOP_TELEPORT_GUARD].state = ST_OLD;
    else if (hexcmp(L->s[S_COOP_TELEPORT_GUARD].site, "9090909084c07410", 8) ||
             (L->s[S_COOP_TELEPORT_GUARD].site[0] == 0xE9 && hexcmp(L->s[S_COOP_TELEPORT_GUARD].site + 5, "909090", 3)))
        L->s[S_COOP_TELEPORT_GUARD].state = ST_NEW;
    else
        L->s[S_COOP_TELEPORT_GUARD].state = ST_BAD;

    if (hexcmp(L->s[S_COOP_CARGO_TELEPORT].site, "0fb695b8090000", 7))
        L->s[S_COOP_CARGO_TELEPORT].state = ST_OLD;
    else if (L->s[S_COOP_CARGO_TELEPORT].site[0] == 0xE9)
        L->s[S_COOP_CARGO_TELEPORT].state = ST_NEW;
    else
        L->s[S_COOP_CARGO_TELEPORT].state = ST_BAD;

    if (hexcmp(L->s[S_COOP_OWN_SEQ_OLD].site, "81f9ff7f00000f8d", 8))
        L->s[S_COOP_OWN_SEQ_OLD].state = ST_OLD;
    else if (hexcmp(L->s[S_COOP_OWN_SEQ_OLD].site, "6681f9ff7f900f83", 8))
        L->s[S_COOP_OWN_SEQ_OLD].state = ST_NEW;
    else
        L->s[S_COOP_OWN_SEQ_OLD].state = ST_BAD;

    if (hexcmp(L->s[S_COOP_OWN_SEQ_NEW].site, "81f9ff7f00007d", 7))
        L->s[S_COOP_OWN_SEQ_NEW].state = ST_OLD;
    else if (hexcmp(L->s[S_COOP_OWN_SEQ_NEW].site, "6681f9ff7f9073", 7))
        L->s[S_COOP_OWN_SEQ_NEW].state = ST_NEW;
    else
        L->s[S_COOP_OWN_SEQ_NEW].state = ST_BAD;

    g_coop_gear_cnt_fn = NULL;
    if (L->s[S_COOP_REMOTE_DRIVE].site[0] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        coop_m_copy(&rel, L->s[S_COOP_REMOTE_DRIVE].site + 1, 4);
        tgt = L->s[S_COOP_REMOTE_DRIVE].site + 5 + rel;
        if (image_ok(base, img, tgt, 8)) {
            g_coop_gear_cnt_fn = tgt;
            L->s[S_COOP_REMOTE_DRIVE].state = ST_OLD;
        } else if (!image_ok(base, img, tgt, 1)) {
            L->s[S_COOP_REMOTE_DRIVE].state = ST_NEW;
        } else {
            L->s[S_COOP_REMOTE_DRIVE].state = ST_BAD;
        }
    } else {
        L->s[S_COOP_REMOTE_DRIVE].state = ST_BAD;
    }

    g_coop_copy_state_fn = NULL;
    g_coop_interp_ms_fn = NULL;
    g_coop_copy_ms_fn = NULL;
    g_coop_free_arr_fn = NULL;
    if (L->s[S_COOP_ADDON_INTERP].site[0] == 0xE8) {
        unsigned char *csite = L->s[S_COOP_ADDON_INTERP].site;
        int32_t rel;
        unsigned char *tgt;
        coop_m_copy(&rel, csite + 1, 4);
        tgt = csite + 5 + rel;
        if (image_ok(base, img, tgt, 8)) {
            unsigned char *c_interp = csite - 0x11C;
            unsigned char *c_copy = csite - 0x10F;
            unsigned char *c_free = csite - 0xEB;
            int helpers_ok = 0;
            if (image_ok(base, img, c_interp, 5) && c_interp[0] == 0xE8 && image_ok(base, img, c_copy, 5) &&
                c_copy[0] == 0xE8 && image_ok(base, img, c_free, 5) && c_free[0] == 0xE8) {
                int32_t r1, r2, r3;
                unsigned char *t1, *t2, *t3;
                coop_m_copy(&r1, c_interp + 1, 4);
                t1 = c_interp + 5 + r1;
                coop_m_copy(&r2, c_copy + 1, 4);
                t2 = c_copy + 5 + r2;
                coop_m_copy(&r3, c_free + 1, 4);
                t3 = c_free + 5 + r3;
                if (image_ok(base, img, t1, 8) && image_ok(base, img, t2, 8) && image_ok(base, img, t3, 8)) {
                    g_coop_interp_ms_fn = (PFN_CoopInterpMS)(void *)t1;
                    g_coop_copy_ms_fn = (PFN_CoopCopyMS)(void *)t2;
                    g_coop_free_arr_fn = (PFN_CoopFreeArr)(void *)t3;
                    helpers_ok = 1;
                }
            }
            if (helpers_ok) {
                g_coop_copy_state_fn = tgt;
                L->s[S_COOP_ADDON_INTERP].state = ST_OLD;
            } else {
                L->s[S_COOP_ADDON_INTERP].state = ST_BAD;
            }
        } else if (!image_ok(base, img, tgt, 1)) {
            L->s[S_COOP_ADDON_INTERP].state = ST_NEW;
        } else {
            L->s[S_COOP_ADDON_INTERP].state = ST_BAD;
        }
    } else {
        L->s[S_COOP_ADDON_INTERP].state = ST_BAD;
    }

    if (L->s[S_COOP_DELAY_TRUCK].site[0] == 0x83 && L->s[S_COOP_DELAY_TRUCK].site[1] == 0xEF) {
        unsigned char d = L->s[S_COOP_DELAY_TRUCK].site[2];
        L->s[S_COOP_DELAY_TRUCK].state = (d == 0x21u) ? ST_OLD : ((d >= 33u && d <= 120u) ? ST_NEW : ST_BAD);
    } else {
        L->s[S_COOP_DELAY_TRUCK].state = ST_BAD;
    }
    if (L->s[S_COOP_DELAY_PHYS1].site[0] == 0x83 && L->s[S_COOP_DELAY_PHYS1].site[1] == 0xEA) {
        unsigned char d = L->s[S_COOP_DELAY_PHYS1].site[2];
        L->s[S_COOP_DELAY_PHYS1].state = (d == 0x21u) ? ST_OLD : ((d >= 33u && d <= 120u) ? ST_NEW : ST_BAD);
    } else {
        L->s[S_COOP_DELAY_PHYS1].state = ST_BAD;
    }
    if (L->s[S_COOP_DELAY_PHYS2].site[0] == 0x83 && L->s[S_COOP_DELAY_PHYS2].site[1] == 0xEA) {
        unsigned char d = L->s[S_COOP_DELAY_PHYS2].site[2];
        L->s[S_COOP_DELAY_PHYS2].state = (d == 0x21u) ? ST_OLD : ((d >= 33u && d <= 120u) ? ST_NEW : ST_BAD);
    } else {
        L->s[S_COOP_DELAY_PHYS2].state = ST_BAD;
    }

    if (L->s[S_COOP_REMOTE_SHIFT].site[0] == 0xE8) {
        int32_t rel;
        unsigned char *tgt;
        coop_m_copy(&rel, L->s[S_COOP_REMOTE_SHIFT].site + 1, 4);
        tgt = L->s[S_COOP_REMOTE_SHIFT].site + 5 + rel;
        if (g_coop_gear_cnt_fn && tgt == g_coop_gear_cnt_fn) {
            L->s[S_COOP_REMOTE_SHIFT].state = ST_OLD;
        } else if (!image_ok(base, img, tgt, 1)) {
            L->s[S_COOP_REMOTE_SHIFT].state = ST_NEW;
        } else {
            L->s[S_COOP_REMOTE_SHIFT].state = ST_BAD;
        }
    } else {
        L->s[S_COOP_REMOTE_SHIFT].state = ST_BAD;
    }

    g_coop_pin_is_enabled_fn = NULL;
    g_coop_pin_disable_fn = NULL;
    if (hexcmp(L->s[S_COOP_REMOTE_BRAKE].site, "8b9068070000", 6)) {
        unsigned char *bsite = L->s[S_COOP_REMOTE_BRAKE].site;
        unsigned char *c_isen = bsite + 0x288;
        unsigned char *c_dis = bsite + 0x299;
        unsigned char *epil = bsite + 0x2EA;
        int ok_b = 0;
        if (image_ok(base, img, c_isen, 5) && c_isen[0] == 0xE8 && image_ok(base, img, c_dis, 5) && c_dis[0] == 0xE8 &&
            image_ok(base, img, epil, 3) && hexcmp(epil, "0f28b4", 3)) {
            int32_t r1, r2;
            unsigned char *t1, *t2;
            coop_m_copy(&r1, c_isen + 1, 4);
            t1 = c_isen + 5 + r1;
            coop_m_copy(&r2, c_dis + 1, 4);
            t2 = c_dis + 5 + r2;
            if (image_ok(base, img, t1, 8) && image_ok(base, img, t2, 8)) {
                g_coop_pin_is_enabled_fn = (PFN_CoopPinIsEnabled)(void *)t1;
                g_coop_pin_disable_fn = (PFN_CoopPinDisable)(void *)t2;
                ok_b = 1;
            }
        }
        L->s[S_COOP_REMOTE_BRAKE].state = ok_b ? ST_OLD : ST_BAD;
    } else if (L->s[S_COOP_REMOTE_BRAKE].site[0] == 0xE9) {
        L->s[S_COOP_REMOTE_BRAKE].state = ST_NEW;
    } else {
        L->s[S_COOP_REMOTE_BRAKE].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_RS_UDROP_GUARD].site, "418b8608141000", 7)) {
        L->s[S_COOP_RS_UDROP_GUARD].state = ST_OLD;
    } else if (L->s[S_COOP_RS_UDROP_GUARD].site[0] == 0xE9) {
        L->s[S_COOP_RS_UDROP_GUARD].state = ST_NEW;
    } else {
        L->s[S_COOP_RS_UDROP_GUARD].state = ST_BAD;
    }

    g_coop_entity_activate_fn = NULL;
    if (hexcmp(L->s[S_COOP_REMOTE_WHEEL_SLEEP].site, "488bcbe8", 4)) {
        int32_t rel = 0;
        unsigned char *tgt;
        coop_m_copy(&rel, L->s[S_COOP_REMOTE_WHEEL_SLEEP].site + 4, 4);
        tgt = L->s[S_COOP_REMOTE_WHEEL_SLEEP].site + 8 + rel;
        if (image_ok(base, img, tgt, 8)) {
            g_coop_entity_activate_fn = tgt;
            L->s[S_COOP_REMOTE_WHEEL_SLEEP].state = ST_OLD;
        } else {
            L->s[S_COOP_REMOTE_WHEEL_SLEEP].state = ST_BAD;
        }
    } else if (L->s[S_COOP_REMOTE_WHEEL_SLEEP].site[0] == 0xE9) {
        L->s[S_COOP_REMOTE_WHEEL_SLEEP].state = ST_NEW;
    } else {
        L->s[S_COOP_REMOTE_WHEEL_SLEEP].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_NULL_SLOT_5B_GUARD].site, "4869c8d4000000", 7)) {
        L->s[S_COOP_NULL_SLOT_5B_GUARD].state = ST_OLD;
    } else if (L->s[S_COOP_NULL_SLOT_5B_GUARD].site[0] == 0xE9) {
        L->s[S_COOP_NULL_SLOT_5B_GUARD].state = ST_NEW;
    } else {
        L->s[S_COOP_NULL_SLOT_5B_GUARD].state = ST_BAD;
    }

    if (L->s[S_COOP_PEER_OOB_5C_GUARD].site[0] == 0x7Du && L->s[S_COOP_PEER_OOB_5C_GUARD].site[1] == 0x20u) {
        L->s[S_COOP_PEER_OOB_5C_GUARD].state = ST_OLD;
    } else if (L->s[S_COOP_PEER_OOB_5C_GUARD].site[0] == 0x7Du && L->s[S_COOP_PEER_OOB_5C_GUARD].site[1] == 0x42u) {
        L->s[S_COOP_PEER_OOB_5C_GUARD].state = ST_NEW;
    } else {
        L->s[S_COOP_PEER_OOB_5C_GUARD].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_OWN_DEADLOCK].site, "4c89442418", 5)) {
        L->s[S_COOP_OWN_DEADLOCK].state = ST_OLD;
    } else if (L->s[S_COOP_OWN_DEADLOCK].site[0] == 0xE9u) {
        L->s[S_COOP_OWN_DEADLOCK].state = ST_NEW;
    } else {
        L->s[S_COOP_OWN_DEADLOCK].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_OWN_ACQUIRE].site, "4055535657", 5)) {
        L->s[S_COOP_OWN_ACQUIRE].state = ST_OLD;
    } else if (L->s[S_COOP_OWN_ACQUIRE].site[0] == 0xE9u) {
        L->s[S_COOP_OWN_ACQUIRE].state = ST_NEW;
    } else {
        L->s[S_COOP_OWN_ACQUIRE].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_OWN_HOLD].site, "8b4a088bc183e01f", 8)) {
        L->s[S_COOP_OWN_HOLD].state = ST_OLD;
    } else if (L->s[S_COOP_OWN_HOLD].site[0] == 0xE9u) {
        L->s[S_COOP_OWN_HOLD].state = ST_NEW;
    } else {
        L->s[S_COOP_OWN_HOLD].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_REPL_FAIR_Q].site, "4438a4fe100100000f8512040000", 14)) {
        L->s[S_COOP_REPL_FAIR_Q].state = ST_OLD;
    } else if (L->s[S_COOP_REPL_FAIR_Q].site[0] == 0xE9u) {
        L->s[S_COOP_REPL_FAIR_Q].state = ST_NEW;
    } else {
        L->s[S_COOP_REPL_FAIR_Q].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_REPL_DEDUP].site, "4d85c90f84db040000", 9)) {
        L->s[S_COOP_REPL_DEDUP].state = ST_OLD;
    } else if (L->s[S_COOP_REPL_DEDUP].site[0] == 0xE9u) {
        L->s[S_COOP_REPL_DEDUP].state = ST_NEW;
    } else {
        L->s[S_COOP_REPL_DEDUP].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_TRAILER_STIFF].site, "4584e4480f45c1f30f1030", 11)) {
        L->s[S_COOP_TRAILER_STIFF].state = ST_OLD;
    } else if (L->s[S_COOP_TRAILER_STIFF].site[0] == 0xE9u) {
        L->s[S_COOP_TRAILER_STIFF].state = ST_NEW;
    } else {
        L->s[S_COOP_TRAILER_STIFF].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_RS_MQ1_FLAG].site, "f6470460741a", 6)) {
        L->s[S_COOP_RS_MQ1_FLAG].state = ST_OLD;
    } else if (L->s[S_COOP_RS_MQ1_FLAG].site[0] == 0xE9u) {
        L->s[S_COOP_RS_MQ1_FLAG].state = ST_NEW;
    } else {
        L->s[S_COOP_RS_MQ1_FLAG].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_RS_MQ2_FLAG].site, "f6470460741b", 6)) {
        L->s[S_COOP_RS_MQ2_FLAG].state = ST_OLD;
    } else if (L->s[S_COOP_RS_MQ2_FLAG].site[0] == 0xE9u) {
        L->s[S_COOP_RS_MQ2_FLAG].state = ST_NEW;
    } else {
        L->s[S_COOP_RS_MQ2_FLAG].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_RS_MQ_HAS_UNSENT].site, "f64304607424", 6)) {
        L->s[S_COOP_RS_MQ_HAS_UNSENT].state = ST_OLD;
    } else if (L->s[S_COOP_RS_MQ_HAS_UNSENT].site[0] == 0xE9u) {
        L->s[S_COOP_RS_MQ_HAS_UNSENT].state = ST_NEW;
    } else {
        L->s[S_COOP_RS_MQ_HAS_UNSENT].state = ST_BAD;
    }

    if (hexcmp(L->s[S_COOP_RS_MQ1_GATE].site, "498d8eb8120000", 7)) {
        L->s[S_COOP_RS_MQ1_GATE].state = ST_OLD;
    } else if (L->s[S_COOP_RS_MQ1_GATE].site[0] == 0xE9u) {
        L->s[S_COOP_RS_MQ1_GATE].state = ST_NEW;
    } else {
        L->s[S_COOP_RS_MQ1_GATE].state = ST_BAD;
    }

    g_coop_get_own_pol_fn = NULL;
    {
        unsigned char *pol_call =
            coop_rs_find_unique(text, tlen, "49 8D 8E A0 00 00 00 E8 ?? ?? ?? ?? 41 8B 17 48 8B C8");
        if (pol_call && pol_call[7] == 0xE8u) {
            int32_t rel = 0;
            unsigned char *tgt;
            coop_m_copy(&rel, pol_call + 8, 4);
            tgt = pol_call + 12 + rel;
            if (image_ok(base, img, tgt, 16)) {
                g_coop_get_own_pol_fn = (PFN_CoopGetOwnPol)(void *)tgt;
            }
        }
    }

    for (k = 0; k < (unsigned int)S_COUNT; k++) {
        if (L->s[k].state == ST_BAD) {
            if (err && errn) {
                char *p = err;
                p = ps(p, "unexpected bytes at ");
                p = ps(p, g_coop_sites[k].name);
                p = ps(p, " @ RVA 0x");
                p = px(p, (unsigned int)(L->s[k].site - base), 8);
                *p = 0;
            }
            return 0;
        }
    }
    return 1;
}

static int dp_find_rdata_range(unsigned char *base, unsigned int img, unsigned char **out_start, SIZE_T *out_len,
                               uint64_t *out_pref_base)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    const IMAGE_NT_HEADERS64 *nt;
    const IMAGE_SECTION_HEADER *sh;
    WORD i;
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (const IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    *out_pref_base = nt->OptionalHeader.ImageBase;
    sh = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sh++) {
        if (memcmp(sh->Name, ".rdata", 6) == 0 && sh->Name[6] == 0) {
            unsigned int sz = sh->Misc.VirtualSize ? sh->Misc.VirtualSize : sh->SizeOfRawData;
            if (sh->VirtualAddress < img && sz <= img - sh->VirtualAddress) {
                *out_start = base + sh->VirtualAddress;
                *out_len = sz;
                return 1;
            }
        }
    }
    return 0;
}

void dp_prolog_info(int id, const char **out_expect_hex, unsigned int *out_patch_len)
{
    switch (id) {
    case DP_OWN_ACK:
        *out_expect_hex = "4c894c2420";
        *out_patch_len = 5u;
        break;
    case DP_REPL_CLIENT_CONN:
        *out_expect_hex = "405556574154";
        *out_patch_len = 6u;
        break;
    case DP_MESH_CONN_FAIL:
        *out_expect_hex = "48895c2410";
        *out_patch_len = 5u;
        break;
    case DP_RS_ALERT_HUB:
        *out_expect_hex = "49895bd849897bd0";
        *out_patch_len = 8u;
        break;
    case DP_MM_JOIN_WARN:
        *out_expect_hex = "8954241053";
        *out_patch_len = 5u;
        break;
    case DP_PARTY_MM_STATE:
        *out_expect_hex = "405355564883ec70";
        *out_patch_len = 8u;
        break;
    default:
        *out_expect_hex = "48894c2408";
        *out_patch_len = 5u;
        break;
    }
}

unsigned int find_diag_probes(unsigned char *base, unsigned int img, LocateDiag *LD)
{
    unsigned char *text = NULL, *rdata = NULL;
    SIZE_T tlen = 0, rlen = 0;
    uint64_t pref_base = 0ULL;
    Pat pats[DP_COUNT];
    unsigned char *hits[DP_COUNT];
    int cnts[DP_COUNT];
    unsigned char *vt_fn[DP_COUNT];
    uint64_t vt_live[DP_COUNT];
    uint64_t vt_raw[DP_COUNT];
    unsigned char *vt_slot[DP_COUNT];
    int vt_cnt[DP_COUNT];
    unsigned int k;
    int any_vt = 0;

    memset(LD, 0, sizeof(*LD));
    dp_reset_originals();
    if (!text_range(base, &text, &tlen)) return 0u;

    for (k = 0u; k < (unsigned int)DP_COUNT; k++) {
        if (!pat_parse(g_diag_probes[k].pat, &pats[k])) return 0u;
        vt_fn[k] = NULL;
        vt_slot[k] = NULL;
        vt_cnt[k] = 0;
    }
    pat_find_batch(pats, (int)DP_COUNT, text, tlen, hits, cnts);

    for (k = 0u; k < (unsigned int)DP_COUNT; k++) {
        const CoopProbeDesc *pd = &g_diag_probes[k];
        if (cnts[k] != 1) {
            LD->d[k].state = ST_BAD;
            continue;
        }
        if (pd->kind == DPK_CALL5) {
            unsigned char *site = hits[k] + pd->off;
            if (image_ok(base, img, site, 5u) && site[0] == 0xE8u) {
                int32_t rel = 0;
                unsigned char *tgt;
                coop_m_copy(&rel, site + 1, 4u);
                tgt = site + 5 + rel;
                LD->d[k].patch_addr = site;
                if (image_ok(base, img, tgt, 4u)) {
                    LD->d[k].orig_fn = tgt;
                    LD->d[k].found = 1;
                    LD->d[k].state = ST_OLD;
                    dp_assign_orig((int)k, tgt);
                    LD->ok_cnt++;
                } else if (!image_ok(base, img, tgt, 1u)) {
                    LD->d[k].state = ST_NEW;
                } else {
                    LD->d[k].state = ST_BAD;
                }
            } else {
                LD->d[k].state = ST_BAD;
            }
        } else if (pd->kind == DPK_JMP5_PROLOG) {
            unsigned char *site = hits[k] + pd->off;
            const char *expect_hex = NULL;
            unsigned int patch_len = 5u;
            dp_prolog_info(pd->id, &expect_hex, &patch_len);
            LD->d[k].patch_addr = site;
            if (image_ok(base, img, site, patch_len) && hexcmp(site, expect_hex, (int)patch_len)) {
                LD->d[k].orig_fn = site;
                LD->d[k].found = 1;
                LD->d[k].state = ST_OLD;
                LD->ok_cnt++;
            } else if (image_ok(base, img, site, patch_len) && site[0] == 0xE9u) {
                LD->d[k].state = ST_NEW;
            } else {
                LD->d[k].state = ST_BAD;
            }
        } else if (pd->kind == DPK_VTABLE8) {
            unsigned char *fn = hits[k] + pd->off;
            vt_fn[k] = fn;
            vt_live[k] = (uint64_t)(uintptr_t)fn;
            any_vt = 1;
        }
    }

    if (any_vt && dp_find_rdata_range(base, img, &rdata, &rlen, &pref_base)) {
        SIZE_T off;
        for (k = 0u; k < (unsigned int)DP_COUNT; k++) {
            if (vt_fn[k]) {
                vt_raw[k] = pref_base + (uint64_t)(vt_fn[k] - base);
            }
        }
        for (off = 0u; off + 8u <= rlen; off += 8u) {
            uint64_t qv = 0ULL;
            coop_m_copy(&qv, rdata + off, 8u);
            for (k = 0u; k < (unsigned int)DP_COUNT; k++) {
                if (!vt_fn[k]) continue;
                if (qv == vt_live[k] || qv == vt_raw[k]) {
                    vt_slot[k] = rdata + off;
                    vt_cnt[k]++;
                }
            }
        }
        for (k = 0u; k < (unsigned int)DP_COUNT; k++) {
            if (!vt_fn[k]) continue;
            if (vt_cnt[k] == 1 && vt_slot[k]) {
                LD->d[k].patch_addr = vt_slot[k];
                LD->d[k].orig_fn = vt_fn[k];
                LD->d[k].found = 1;
                LD->d[k].state = ST_OLD;
                dp_assign_orig((int)k, vt_fn[k]);
                LD->ok_cnt++;
            } else {
                LD->d[k].state = ST_BAD;
            }
        }
    }

    return LD->ok_cnt;
}

void log_diag_probe_status(unsigned char *base, const LocateDiag *LD)
{
    char line[256], *p;
    unsigned int k;
    p = line;
    p = ps(p, "[COOP.DIAG] probes ready=");
    p = pu(p, LD->ok_cnt);
    p = ps(p, "/");
    p = pu(p, (unsigned int)DP_COUNT);
    p = ps(p, " on=");
    p = pu(p, (unsigned int)g_on[G_COOP_DIAG]);
    p = ps(p, " level=");
    p = pu(p, (unsigned int)g_coop_diag_level);
    p = ps(p, " mask=");
    p = pu(p, (unsigned int)g_coop_diag_mask);
    *p = 0;
    coop_log_line(line);

    if (g_coop_diag_level < 2) return;
    for (k = 0u; k < (unsigned int)DP_COUNT; k++) {
        p = line;
        p = ps(p, "  probe ");
        p = ps(p, g_diag_probes[k].name);
        if (LD->d[k].found) {
            p = ps(p, " @ RVA 0x");
            p = px(p, (unsigned int)(LD->d[k].patch_addr - base), 8);
            p = ps(p, "  (ok)");
        } else {
            p = ps(p, LD->d[k].state == ST_NEW ? "  (already patched)" : "  (OPTIONAL_SKIP)");
        }
        coop_log_write(line, (unsigned int)(p - line));
    }
}
