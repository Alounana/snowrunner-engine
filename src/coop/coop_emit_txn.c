#include "coop_internal.h"

/* ------------------------------------------------------------------ */
/* Cave emission & transactional patching                             */
/* ------------------------------------------------------------------ */
extern const uint8_t g_coop_cave_blob_begin[];
extern const uint8_t g_coop_cave_descs_begin[];
extern const uint8_t g_coop_cave_descs_end[];
extern const uint8_t g_coop_cave_relocs_begin[];
extern const uint8_t g_coop_cave_relocs_end[];

static const SrCaveTable g_coop_cave_tbl = { g_coop_cave_blob_begin, g_coop_cave_descs_begin, g_coop_cave_descs_end,
                                             g_coop_cave_relocs_begin, g_coop_cave_relocs_end };

static const void *coop_resolve_target(void *user_ctx, uint8_t tid, const void *t0, const void *t1)
{
    (void)user_ctx;
    switch (tid) {
    case COOPCT_T0: return t0;
    case COOPCT_T1: return t1;
    case COOPCT_FN_TS_SLEW: return (const void *)&coop_timesync_slew_hook;
    case COOPCT_FN_INTERP: return (const void *)&coop_truck_interp_hook;
    case COOPCT_FN_BRAKE_UNLOCK: return (const void *)&coop_remote_brake_unlock_hook;
    case COOPCT_FN_SESS_DISCONN: return (const void *)&coop_probe_sess_disconn;
    case COOPCT_FN_OWN_ACK: return (const void *)&coop_probe_own_ack;
    case COOPCT_FN_REPL_CLIENT_CONN: return (const void *)&coop_probe_repl_client_conn;
    case COOPCT_FN_MESH_CONN_FAIL: return (const void *)&coop_probe_mesh_conn_fail;
    case COOPCT_FN_RS_ALERT_HUB: return (const void *)&coop_probe_rs_alert_hub;
    case COOPCT_FN_OWN_DEADLOCK: return (const void *)&coop_own_inflight_track_hook;
    case COOPCT_FN_OWN_ACQUIRE: return (const void *)&coop_own_acquire_hook;
    case COOPCT_FN_OWN_HOLD: return (const void *)&coop_own_should_hold_hook;
    case COOPCT_FN_REPL_DEDUP: return (const void *)&coop_repl_is_pass1_eid_hook;
    case COOPCT_FN_TRAILER_STIFF: return (const void *)&coop_trailer_stiff_hook;
    case COOPCT_FN_RS_MQ1_GATE: return (const void *)&coop_rs_mq1_gate_hook;
    case COOPCT_FN_MM_JOIN_WARN: return (const void *)&coop_probe_mm_join_warn;
    case COOPCT_FN_PARTY_MM_STATE: return (const void *)&coop_probe_party_mm_state;
    case COOPCT_GAME_GEAR_CNT: return (const void *)g_coop_gear_cnt_fn;
    case COOPCT_GAME_COPY_STATE: return (const void *)g_coop_copy_state_fn;
    case COOPCT_GAME_ENTITY_ACTIVATE: return (const void *)g_coop_entity_activate_fn;
    case COOPCT_PTR_SKIPS: return (const void *)&g_coop_drive_skips;
    case COOPCT_PTR_CASE5_PEER: return (const void *)&g_dp_case5_sender_peer;
    case COOPCT_PTR_TP_BLOCK: return (const void *)&g_coop_tp_block;
    case COOPCT_PTR_WHEEL_SKIPS: return (const void *)&g_coop_wheel_sleep_skips;
    case COOPCT_PTR_5B_SAVED: return (const void *)&g_coop_5b_saved;
    case COOPCT_PTR_REPL_P1_CNT: return (const void *)&g_repl_p1_cnt;
    case COOPCT_PTR_UPSTREAM_DELAY: return (const void *)&g_coop_eff_upstream_delay_ms;
    default: return NULL;
    }
}

void coop_fill_consts(CoopMem *m)
{
    CoopConsts *cc = coop_consts(m);
    cc->reserved = 0u;
    coop_auto_buffer_sync_cfg();
}

int coop_emit_all_caves_ex(const Locate *L, const LocateDiag *LD, CoopMem *m, CoopCaveSet *C, CoopDiagCaveSet *DC,
                           unsigned int *out_used, char *err, unsigned int errn)
{
    unsigned char *c = m->code;
    unsigned char *code_end = m->code + m->code_size;
    CoopConsts *cc = coop_consts(m);
    int cave_err = 0;

    memset(C, 0, sizeof(*C));
    if (DC) memset(DC, 0, sizeof(*DC));
    __atomic_store_n(&g_coop_inflight_ptr, m->state ? &coop_state(m)->hook_inflight : NULL, __ATOMIC_RELEASE);

    if (g_on[G_COOP_NET] && L->s[S_COOP_TS_RECV].found) {
        C->cCOOP_TS_RECV = sr_lde_emit_detour_stub(&c, code_end, (const void *)&coop_timesync_recv_hook);
        if (!C->cCOOP_TS_RECV) cave_err = 1;
    }
    if (g_on[G_COOP_NET] && L->s[S_COOP_TS_SLEW].found) {
        C->cCOOP_TS_SLEW = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_TS_SLEW, coop_resolve_target, cc,
                                        L->s[S_COOP_TS_SLEW].site + 0x34, NULL, &cave_err);
    }
    if (g_on[G_COOP_NET] && L->s[S_COOP_SEND_RATE].found && g_orig_coop_send_fn) {
        C->cCOOP_SEND_RATE = sr_lde_emit_detour_stub(&c, code_end, (const void *)&coop_send_throttle_hook);
        if (!C->cCOOP_SEND_RATE) cave_err = 1;
    }
    if (g_on[G_COOP_NET] && L->s[S_COOP_DELAY_UP].found) {
        C->cCOOP_DELAY_UP = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_DELAY_UP, coop_resolve_target, cc,
                                         L->s[S_COOP_DELAY_UP].site + 7, NULL, &cave_err);
    }
    if (g_on[G_COOP_NET] && g_coop_strict_teleport && L->s[S_COOP_TELEPORT_GUARD].found) {
        unsigned char *site = L->s[S_COOP_TELEPORT_GUARD].site;
        C->cCOOP_STRICT_TP = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_STRICT_TP, coop_resolve_target, cc,
                                          site + 24, site + 19, &cave_err);
    }
    if (g_on[G_COOP_NET] && L->s[S_COOP_CARGO_TELEPORT].found) {
        C->cCOOP_CARGO_TELEPORT = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_CARGO_TP, coop_resolve_target,
                                               cc, L->s[S_COOP_CARGO_TELEPORT].site + 7, NULL, &cave_err);
    }
    if (g_on[G_COOP_NET] && g_coop_keep_unreliable_queue && L->s[S_COOP_RS_UDROP_GUARD].found) {
        C->cCOOP_RS_UDROP_GUARD =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_RS_UDROP_GUARD, coop_resolve_target, cc,
                         L->s[S_COOP_RS_UDROP_GUARD].site + 7, L->s[S_COOP_RS_UDROP_GUARD].site + 0x20, &cave_err);
    }
    if (g_on[G_COOP_NET] && g_coop_null_slot_5b_fix && L->s[S_COOP_NULL_SLOT_5B_GUARD].found) {
        C->cCOOP_NULL_SLOT_5B_GUARD = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_NULL_SLOT_5B_GUARD,
                                                   coop_resolve_target, cc, L->s[S_COOP_NULL_SLOT_5B_GUARD].site + 7,
                                                   L->s[S_COOP_NULL_SLOT_5B_GUARD].site + 0x2A2, &cave_err);
    }
    if (g_on[G_COOP_NET] && g_coop_own_timeout_ms > 0 && g_coop_get_own_pol_fn && L->s[S_COOP_OWN_DEADLOCK].found) {
        C->cCOOP_OWN_DEADLOCK = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_OWN_DEADLOCK, coop_resolve_target,
                                             cc, L->s[S_COOP_OWN_DEADLOCK].site + 5, NULL, &cave_err);
    }
    if (g_on[G_COOP_NET] && g_coop_own_hold_ms > 0 && L->s[S_COOP_OWN_ACQUIRE].found && L->s[S_COOP_OWN_HOLD].found) {
        C->cCOOP_OWN_ACQUIRE = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_OWN_ACQUIRE, coop_resolve_target,
                                            cc, L->s[S_COOP_OWN_ACQUIRE].site + 5, NULL, &cave_err);
        C->cCOOP_OWN_HOLD = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_OWN_HOLD, coop_resolve_target, cc,
                                         L->s[S_COOP_OWN_HOLD].site + 8, L->s[S_COOP_OWN_HOLD].site + 0x4C5, &cave_err);
    }
    if (g_on[G_COOP_NET] && g_coop_repl_fair_queue && L->s[S_COOP_REPL_FAIR_Q].found && L->s[S_COOP_REPL_DEDUP].found) {
        C->cCOOP_REPL_FAIR_Q =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_REPL_FAIR_Q, coop_resolve_target, cc,
                         L->s[S_COOP_REPL_FAIR_Q].site + 14, L->s[S_COOP_REPL_FAIR_Q].site + 0x420, &cave_err);
        C->cCOOP_REPL_DEDUP =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_REPL_DEDUP, coop_resolve_target, cc,
                         L->s[S_COOP_REPL_DEDUP].site + 9, L->s[S_COOP_REPL_DEDUP].site + 0x4E4, &cave_err);
    }
    if (g_on[G_COOP_NET] && g_coop_fix_mq1_spin && L->s[S_COOP_RS_MQ1_FLAG].found && L->s[S_COOP_RS_MQ2_FLAG].found &&
        L->s[S_COOP_RS_MQ_HAS_UNSENT].found && L->s[S_COOP_RS_MQ1_GATE].found) {
        C->cCOOP_RS_MQ1_FLAG =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_RS_MQ_FLAG_RDI, coop_resolve_target, cc,
                         L->s[S_COOP_RS_MQ1_FLAG].site + 0x20, L->s[S_COOP_RS_MQ1_FLAG].site + 6, &cave_err);
        C->cCOOP_RS_MQ2_FLAG =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_RS_MQ_FLAG_RDI, coop_resolve_target, cc,
                         L->s[S_COOP_RS_MQ2_FLAG].site + 0x21, L->s[S_COOP_RS_MQ2_FLAG].site + 6, &cave_err);
        C->cCOOP_RS_MQ_HAS_UNSENT =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_RS_MQ_FLAG_RBX, coop_resolve_target, cc,
                         L->s[S_COOP_RS_MQ_HAS_UNSENT].site + 0x2A, L->s[S_COOP_RS_MQ_HAS_UNSENT].site + 6, &cave_err);
        C->cCOOP_RS_MQ1_GATE =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_RS_MQ1_GATE, coop_resolve_target, cc,
                         L->s[S_COOP_RS_MQ1_GATE].site + 0x67, L->s[S_COOP_RS_MQ1_GATE].site + 7, &cave_err);
    }

    if (g_on[G_COOP_SYNC] && g_coop_gear_cnt_fn && L->s[S_COOP_REMOTE_DRIVE].found) {
        C->cCOOP_REMOTE_DRIVE = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_REMOTE_DRIVE, coop_resolve_target,
                                             cc, NULL, NULL, &cave_err);
    }
    if (g_on[G_COOP_SYNC] && g_coop_copy_state_fn && g_coop_interp_ms_fn && g_coop_copy_ms_fn && g_coop_free_arr_fn &&
        L->s[S_COOP_ADDON_INTERP].found) {
        C->cCOOP_ADDON_INTERP = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_ADDON_INTERP, coop_resolve_target,
                                             cc, NULL, NULL, &cave_err);
    }
    if (g_on[G_COOP_SYNC] && g_coop_pin_is_enabled_fn && g_coop_pin_disable_fn && L->s[S_COOP_REMOTE_BRAKE].found) {
        C->cCOOP_REMOTE_BRAKE =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_REMOTE_BRAKE, coop_resolve_target, cc,
                         L->s[S_COOP_REMOTE_BRAKE].site + 6, L->s[S_COOP_REMOTE_BRAKE].site + 0x2EA, &cave_err);
    }
    if (g_on[G_COOP_SYNC] && g_coop_remote_wheel_sleep && g_coop_entity_activate_fn &&
        L->s[S_COOP_REMOTE_WHEEL_SLEEP].found) {
        C->cCOOP_REMOTE_WHEEL_SLEEP = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_REMOTE_WHEEL_SLEEP,
                                                   coop_resolve_target, cc, L->s[S_COOP_REMOTE_WHEEL_SLEEP].site + 8,
                                                   L->s[S_COOP_REMOTE_WHEEL_SLEEP].site + 0x1C, &cave_err);
    }
    if (g_on[G_COOP_SYNC] && g_coop_trailer_stiff_fix && L->s[S_COOP_TRAILER_STIFF].found) {
        C->cCOOP_TRAILER_STIFF =
            sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_TRAILER_STIFF, coop_resolve_target, cc,
                         L->s[S_COOP_TRAILER_STIFF].site + 11, NULL, &cave_err);
    }

    if (g_on[G_COOP_DIAG] && LD && DC) {
        unsigned int k;
        for (k = 0u; k < (unsigned int)DP_COUNT; k++) {
            const DiagFound *df = &LD->d[k];
            const CoopProbeDesc *pd = &g_diag_probes[k];
            if (!df->found || df->state != ST_OLD) continue;
            if (k == DP_MESH_CASE5_CALL) {
                DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_MESH_CASE5_CALL, coop_resolve_target,
                                        cc, df->orig_fn, NULL, &cave_err);
            } else if (k == DP_SESS_DISCONN) {
                DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_SESS_DISCONN, coop_resolve_target, cc,
                                        df->patch_addr + 5, NULL, &cave_err);
            } else if (k == DP_OWN_ACK) {
                DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_OWN_ACK, coop_resolve_target, cc,
                                        df->patch_addr + 5, NULL, &cave_err);
            } else if (k == DP_REPL_CLIENT_CONN) {
                DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_REPL_CLIENT_CONN, coop_resolve_target,
                                        cc, df->patch_addr + 6, NULL, &cave_err);
            } else if (k == DP_MESH_CONN_FAIL) {
                DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_MESH_CONN_FAIL, coop_resolve_target,
                                        cc, df->patch_addr + 5, NULL, &cave_err);
            } else if (k == DP_RS_ALERT_HUB) {
                DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_RS_ALERT_HUB, coop_resolve_target, cc,
                                        df->patch_addr + 8, NULL, &cave_err);
            } else if (k == DP_MM_JOIN_WARN) {
                DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_MM_JOIN_WARN, coop_resolve_target, cc,
                                        df->patch_addr + 5, NULL, &cave_err);
            } else if (k == DP_PARTY_MM_STATE) {
                DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_PARTY_MM_STATE, coop_resolve_target,
                                        cc, df->patch_addr + 8, NULL, &cave_err);
            } else if (pd->kind == DPK_CALL5) {
                const void *wp = dp_wrap_ptr((int)k);
                if (wp) {
                    DC->c[k] = sr_cave_emit(&g_coop_cave_tbl, &c, code_end, COOPCAVE_JMP_ABS64, coop_resolve_target, cc,
                                            wp, NULL, &cave_err);
                }
            }
        }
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

__attribute__((unused)) int coop_emit_all_caves(const Locate *L, CoopMem *m, CoopCaveSet *C, unsigned int *out_used,
                                                char *err, unsigned int errn)
{
    return coop_emit_all_caves_ex(L, NULL, m, C, NULL, out_used, err, errn);
}

int coop_txn_prepare(const Locate *L, CoopMem *m, const CoopCaveSet *C, SrPatchTxn *txn, SrPatchRecord *recs,
                     unsigned int cap)
{
    unsigned int skipped = 0;
    int ok = 1;
    (void)m;

    sr_txn_init(txn, recs, cap);

    if (g_on[G_COOP_NET]) {
        uint32_t b1 = 0x00080000u * (uint32_t)g_coop_budget_mult;
        uint32_t b2 = 0x00040000u * (uint32_t)g_coop_budget_mult;
        static const unsigned char nop4[4] = { 0x90, 0x90, 0x90, 0x90 };
        static const unsigned char seq_old_u16[8] = { 0x66, 0x81, 0xF9, 0xFF, 0x7F, 0x90, 0x0F, 0x83 };
        static const unsigned char seq_new_u16[7] = { 0x66, 0x81, 0xF9, 0xFF, 0x7F, 0x90, 0x73 };
        ok &= sr_txn_add_imm4(txn, S_COOP_BUDGET_P1, L->s[S_COOP_BUDGET_P1].site + 4, b1);
        ok &= sr_txn_add_imm4(txn, S_COOP_BUDGET_P2, L->s[S_COOP_BUDGET_P2].site + 4, b2);
        if (g_coop_strict_teleport) {
            if (!C->cCOOP_STRICT_TP) return 0;
            ok &= sr_txn_add_rel32(txn, S_COOP_TELEPORT_GUARD, L->s[S_COOP_TELEPORT_GUARD].site, 8u, C->cCOOP_STRICT_TP,
                                   0);
        } else {
            ok &= sr_txn_add_inline(txn, S_COOP_TELEPORT_GUARD, L->s[S_COOP_TELEPORT_GUARD].site, nop4, 4u);
        }
        ok &= sr_txn_add_inline(txn, S_COOP_OWN_SEQ_OLD, L->s[S_COOP_OWN_SEQ_OLD].site, seq_old_u16, 8u);
        ok &= sr_txn_add_inline(txn, S_COOP_OWN_SEQ_NEW, L->s[S_COOP_OWN_SEQ_NEW].site, seq_new_u16, 7u);
        if (g_coop_peer_oob_5c_fix) {
            unsigned char jge_skip = 0x42u;
            ok &= sr_txn_add_inline(txn, S_COOP_PEER_OOB_5C_GUARD, L->s[S_COOP_PEER_OOB_5C_GUARD].site + 1, &jge_skip,
                                    1u);
        } else {
            skipped++;
        }
    } else {
        skipped += 6u;
    }

    if (C->cCOOP_TS_RECV)
        ok &= sr_txn_add_rel32(txn, S_COOP_TS_RECV, L->s[S_COOP_TS_RECV].site, 5u, C->cCOOP_TS_RECV, 1);
    else
        skipped++;
    if (C->cCOOP_TS_SLEW)
        ok &= sr_txn_add_rel32(txn, S_COOP_TS_SLEW, L->s[S_COOP_TS_SLEW].site, 6u, C->cCOOP_TS_SLEW, 0);
    else
        skipped++;
    if (C->cCOOP_SEND_RATE)
        ok &= sr_txn_add_rel32(txn, S_COOP_SEND_RATE, L->s[S_COOP_SEND_RATE].site, 5u, C->cCOOP_SEND_RATE, 1);
    else
        skipped++;
    if (C->cCOOP_DELAY_UP)
        ok &= sr_txn_add_rel32(txn, S_COOP_DELAY_UP, L->s[S_COOP_DELAY_UP].site, 7u, C->cCOOP_DELAY_UP, 0);
    else
        skipped++;
    if (C->cCOOP_CARGO_TELEPORT)
        ok &= sr_txn_add_rel32(txn, S_COOP_CARGO_TELEPORT, L->s[S_COOP_CARGO_TELEPORT].site, 7u,
                               C->cCOOP_CARGO_TELEPORT, 0);
    else
        skipped++;
    if (C->cCOOP_RS_UDROP_GUARD)
        ok &= sr_txn_add_rel32(txn, S_COOP_RS_UDROP_GUARD, L->s[S_COOP_RS_UDROP_GUARD].site, 7u,
                               C->cCOOP_RS_UDROP_GUARD, 0);
    else
        skipped++;
    if (C->cCOOP_NULL_SLOT_5B_GUARD)
        ok &= sr_txn_add_rel32(txn, S_COOP_NULL_SLOT_5B_GUARD, L->s[S_COOP_NULL_SLOT_5B_GUARD].site, 7u,
                               C->cCOOP_NULL_SLOT_5B_GUARD, 0);
    else
        skipped++;
    if (C->cCOOP_OWN_DEADLOCK)
        ok &= sr_txn_add_rel32(txn, S_COOP_OWN_DEADLOCK, L->s[S_COOP_OWN_DEADLOCK].site, 5u, C->cCOOP_OWN_DEADLOCK, 0);
    else
        skipped++;
    if (C->cCOOP_OWN_ACQUIRE)
        ok &= sr_txn_add_rel32(txn, S_COOP_OWN_ACQUIRE, L->s[S_COOP_OWN_ACQUIRE].site, 5u, C->cCOOP_OWN_ACQUIRE, 0);
    else
        skipped++;
    if (C->cCOOP_OWN_HOLD)
        ok &= sr_txn_add_rel32(txn, S_COOP_OWN_HOLD, L->s[S_COOP_OWN_HOLD].site, 8u, C->cCOOP_OWN_HOLD, 0);
    else
        skipped++;
    if (C->cCOOP_REPL_FAIR_Q)
        ok &= sr_txn_add_rel32(txn, S_COOP_REPL_FAIR_Q, L->s[S_COOP_REPL_FAIR_Q].site, 14u, C->cCOOP_REPL_FAIR_Q, 0);
    else
        skipped++;
    if (C->cCOOP_REPL_DEDUP)
        ok &= sr_txn_add_rel32(txn, S_COOP_REPL_DEDUP, L->s[S_COOP_REPL_DEDUP].site, 9u, C->cCOOP_REPL_DEDUP, 0);
    else
        skipped++;
    if (C->cCOOP_RS_MQ1_FLAG)
        ok &= sr_txn_add_rel32(txn, S_COOP_RS_MQ1_FLAG, L->s[S_COOP_RS_MQ1_FLAG].site, 6u, C->cCOOP_RS_MQ1_FLAG, 0);
    else
        skipped++;
    if (C->cCOOP_RS_MQ2_FLAG)
        ok &= sr_txn_add_rel32(txn, S_COOP_RS_MQ2_FLAG, L->s[S_COOP_RS_MQ2_FLAG].site, 6u, C->cCOOP_RS_MQ2_FLAG, 0);
    else
        skipped++;
    if (C->cCOOP_RS_MQ_HAS_UNSENT)
        ok &= sr_txn_add_rel32(txn, S_COOP_RS_MQ_HAS_UNSENT, L->s[S_COOP_RS_MQ_HAS_UNSENT].site, 6u,
                               C->cCOOP_RS_MQ_HAS_UNSENT, 0);
    else
        skipped++;
    if (C->cCOOP_RS_MQ1_GATE)
        ok &= sr_txn_add_rel32(txn, S_COOP_RS_MQ1_GATE, L->s[S_COOP_RS_MQ1_GATE].site, 7u, C->cCOOP_RS_MQ1_GATE, 0);
    else
        skipped++;

    if (g_on[G_COOP_SYNC]) {
        if (C->cCOOP_REMOTE_DRIVE) {
            ok &= sr_txn_add_rel32(txn, S_COOP_REMOTE_DRIVE, L->s[S_COOP_REMOTE_DRIVE].site, 5u, C->cCOOP_REMOTE_DRIVE,
                                   1);
            ok &= sr_txn_add_rel32(txn, S_COOP_REMOTE_SHIFT, L->s[S_COOP_REMOTE_SHIFT].site, 5u, C->cCOOP_REMOTE_DRIVE,
                                   1);
        } else {
            skipped += 2u;
        }
        if (C->cCOOP_REMOTE_BRAKE) {
            ok &= sr_txn_add_rel32(txn, S_COOP_REMOTE_BRAKE, L->s[S_COOP_REMOTE_BRAKE].site, 6u, C->cCOOP_REMOTE_BRAKE,
                                   0);
        } else {
            skipped++;
        }
        if (C->cCOOP_ADDON_INTERP) {
            ok &= sr_txn_add_rel32(txn, S_COOP_ADDON_INTERP, L->s[S_COOP_ADDON_INTERP].site, 5u, C->cCOOP_ADDON_INTERP,
                                   1);
        } else {
            skipped++;
        }
        if (g_coop_interp_delay_ms != 33) {
            unsigned char dly = (unsigned char)g_coop_interp_delay_ms;
            ok &= sr_txn_add_inline(txn, S_COOP_DELAY_TRUCK, L->s[S_COOP_DELAY_TRUCK].site + 2, &dly, 1u);
            ok &= sr_txn_add_inline(txn, S_COOP_DELAY_PHYS1, L->s[S_COOP_DELAY_PHYS1].site + 2, &dly, 1u);
            ok &= sr_txn_add_inline(txn, S_COOP_DELAY_PHYS2, L->s[S_COOP_DELAY_PHYS2].site + 2, &dly, 1u);
        } else {
            skipped += 3u;
        }
        if (C->cCOOP_REMOTE_WHEEL_SLEEP) {
            ok &= sr_txn_add_rel32(txn, S_COOP_REMOTE_WHEEL_SLEEP, L->s[S_COOP_REMOTE_WHEEL_SLEEP].site, 8u,
                                   C->cCOOP_REMOTE_WHEEL_SLEEP, 0);
        } else {
            skipped++;
        }
        if (C->cCOOP_TRAILER_STIFF) {
            ok &= sr_txn_add_rel32(txn, S_COOP_TRAILER_STIFF, L->s[S_COOP_TRAILER_STIFF].site, 11u,
                                   C->cCOOP_TRAILER_STIFF, 0);
        } else {
            skipped++;
        }
    } else {
        skipped += 9u;
    }

    txn->skipped = skipped;
    return ok ? 1 : 0;
}

int coop_diag_txn_prepare(const LocateDiag *LD, const CoopDiagCaveSet *DC, SrPatchTxn *diag_txn,
                          SrPatchRecord *diag_recs, unsigned int cap)
{
    unsigned int k, skipped = 0u;
    int ok = 1;

    sr_txn_init(diag_txn, diag_recs, cap);
    if (!g_on[G_COOP_DIAG] || !LD || !DC) {
        diag_txn->skipped = (unsigned int)DP_COUNT;
        return 1;
    }

    for (k = 0u; k < (unsigned int)DP_COUNT; k++) {
        const DiagFound *df = &LD->d[k];
        const CoopProbeDesc *pd = &g_diag_probes[k];
        if (!df->found || df->state != ST_OLD) {
            skipped++;
            continue;
        }
        if (pd->kind == DPK_CALL5) {
            if (DC->c[k]) {
                ok &= sr_txn_add_rel32(diag_txn, (int)k, df->patch_addr, 5u, DC->c[k], 1);
            } else {
                skipped++;
            }
        } else if (pd->kind == DPK_JMP5_PROLOG) {
            if (DC->c[k]) {
                const char *expect_hex = NULL;
                unsigned int patch_len = 5u;
                dp_prolog_info(pd->id, &expect_hex, &patch_len);
                (void)expect_hex;
                ok &= sr_txn_add_rel32(diag_txn, (int)k, df->patch_addr, patch_len, DC->c[k], 0);
            } else {
                skipped++;
            }
        } else if (pd->kind == DPK_VTABLE8) {
            const void *wp = dp_wrap_ptr((int)k);
            if (wp) {
                ok &= sr_txn_add_vtbl64(diag_txn, (int)k, df->patch_addr, (uint64_t)(uintptr_t)wp);
            } else {
                skipped++;
            }
        }
    }

    diag_txn->skipped = skipped;
    return ok ? 1 : 0;
}

int coop_txn_commit_labeled(SrPatchTxn *txn, int freeze_threads, int is_diag)
{
    if (!sr_txn_commit(txn, freeze_threads)) {
        char buf[160], *p = buf;
        const char *sname = "unknown";
        if (is_diag) {
            if (txn->failed_site_idx >= 0 && txn->failed_site_idx < DP_COUNT)
                sname = g_diag_probes[txn->failed_site_idx].name;
        } else {
            if (txn->failed_site_idx >= 0 && txn->failed_site_idx < S_COUNT)
                sname = g_coop_sites[txn->failed_site_idx].name;
        }
        p = ps(p, "[FAIL] txn commit failed at ");
        p = ps(p, sname);
        if (txn->applied) p = ps(p, " (rollback incomplete)");
        *p = 0;
        coop_log_line(buf);
        return 0;
    }
    return 1;
}

int coop_txn_commit(SrPatchTxn *txn, int freeze_threads)
{
    return coop_txn_commit_labeled(txn, freeze_threads, 0);
}

__attribute__((unused)) int coop_txn_unpatch(SrPatchTxn *txn, CoopMem *m, int freeze_threads)
{
    volatile LONG *inflight = (m && m->state) ? &coop_state(m)->hook_inflight : NULL;
    return sr_txn_unpatch(txn, m ? m->code : NULL, m ? m->code_size : 0u, inflight, freeze_threads);
}
