#include "tweaks_internal.h"

/* ------------------------------------------------------------------ */
/* Live INI hot-reload & Ctrl+F9 / Ctrl+F11 A/B toggle                */
/* ------------------------------------------------------------------ */

static void twk_restore_live_state(int restore_susp, int restore_frame, int restore_crane, int *out_s, int *out_f,
                                   int *out_c)
{
    int rs = restore_susp ? susp_restore_all_live() : (!g_susp_force ? susp_restore_rally_live() : 0);
    int rf = restore_frame ? frame_restore_all_live() : frame_sync_mode(g_frame_dynamic, g_frame_torsion_damping);
    int rc = restore_crane ? crane_restore_all_live() : 0;
    if (!restore_crane && g_crane_min_tau <= 0.f) rc = crane_restore_tau_live();
    if (out_s) *out_s = rs;
    if (out_f) *out_f = rf;
    if (out_c) *out_c = rc;
}

static char *twk_append_restore_tag(char *p, int rs, int rf, int rc)
{
    p = ps(p, ", live susp=");
    p = pu(p, (unsigned int)rs);
    p = ps(p, " frame=");
    p = pu(p, (unsigned int)rf);
    p = ps(p, " crane=");
    p = pu(p, (unsigned int)rc);
    return p;
}

int twk_hot_apply_config(const Locate *L, TwkMem *mem, SrPatchTxn *txn, SrPatchRecord *recs, unsigned int rec_cap,
                         TweaksTopology *cur_topo, int *ab_bypassed, int *dirty_bypass, int freeze_threads)
{
    TweaksTopology next_topo;
    char buf[320], *p;

    twk_capture_topology(&next_topo);

    if (!next_topo.enabled) {
        int rs = 0, rf = 0, rc = 0;
        if (txn->applied > 0u && !twk_txn_unpatch(txn, mem, freeze_threads)) {
            log_line("[HotReload] ABORT: unpatch failed for Enabled=0.");
            return TWK_HR_FAIL;
        }
        steer_limit_reset();
        twk_restore_live_state(1, 1, 1, &rs, &rf, &rc);
        *cur_topo = next_topo;
        *ab_bypassed = 0;
        txn->count = 0u;
        *dirty_bypass = 0;
        p = buf;
        p = ps(p, "[HotReload] Enabled=0 -> unpatched (vanilla restored");
        p = twk_append_restore_tag(p, rs, rf, rc);
        p = ps(p, ")");
        *p = 0;
        log_line(buf);
        return TWK_HR_REPATCHED;
    }

    if (*ab_bypassed) {
        twk_fill_consts(mem);
        if (!twk_topology_equal(cur_topo, &next_topo)) *dirty_bypass = 1;
        log_line("[HotReload] config staged while A/B OFF");
        return TWK_HR_BYPASSED_DEFERRED;
    }

    if (twk_topology_equal(cur_topo, &next_topo) && sr_txn_fully_applied(txn)) {
        int rs = 0, rf = 0, rc = 0;
        twk_fill_consts(mem);
        twk_restore_live_state(!g_on[G_SUSP_DYN], 0, !g_on[G_CRANE_LIFT], &rs, &rf, &rc);
        p = buf;
        p = ps(p, "[HotReload] fast consts updated (dmg=");
        p = pf2(p, g_dmg);
        p = ps(p, ", fuel=");
        p = pf2(p, g_fuel_mult);
        p = ps(p, ", susp=");
        p = pu(p, (unsigned int)g_on[G_SUSP_DYN]);
        p = ps(p, ", slip=");
        p = pu(p, (unsigned int)g_on[G_CORNER_SLIP]);
        if (rs + rf + rc > 0) p = twk_append_restore_tag(p, rs, rf, rc);
        p = ps(p, ")");
        *p = 0;
        log_line(buf);
        return TWK_HR_FAST_CONSTS;
    }

    if (txn->applied > 0u) {
        if (!twk_txn_unpatch(txn, mem, freeze_threads)) {
            log_line("[HotReload] ABORT: unpatch failed before repatch.");
            return TWK_HR_FAIL;
        }
        if (freeze_threads) Sleep(20);
    }

    if (cur_topo->on[G_STEER] != next_topo.on[G_STEER] || cur_topo->on[G_ARTIC_STEER] != next_topo.on[G_ARTIC_STEER])
        steer_limit_reset();
    /* RW transition erases the caves. Require a full rebuild on A/B resume until commit succeeds. */
    *dirty_bypass = 1;
    if (!sr_wx_unprotect_code_rw(mem)) {
        log_line("[HotReload] ABORT: VirtualProtect(RW) failed.");
        goto repatch_failed;
    }

    twk_fill_consts(mem);
    {
        TwkCaveSet C;
        unsigned int used = 0;
        char err[192] = "";
        int rs = 0, rf = 0, rc = 0;
        if (!twk_emit_all_caves(L, mem, &C, &used, err, sizeof(err)) || !sr_wx_protect_code_rx(mem)) {
            p = buf;
            p = ps(p, "[HotReload] ABORT: cave emit / RX protect failed: ");
            p = ps(p, err);
            *p = 0;
            log_line(buf);
            goto repatch_failed;
        }
        if (!twk_txn_prepare(L, mem, &C, txn, recs, rec_cap) || !twk_txn_commit(txn, freeze_threads)) {
            log_line("[HotReload] ABORT: txn repatch commit failed.");
            goto repatch_failed;
        }
        twk_restore_live_state(!g_on[G_SUSP_DYN], 0, !g_on[G_CRANE_LIFT], &rs, &rf, &rc);
        *cur_topo = next_topo;
        *dirty_bypass = 0;
        p = buf;
        p = ps(p, "[HotReload] repatched (applied=");
        p = pu(p, txn->applied);
        p = ps(p, ", skipped=");
        p = pu(p, txn->skipped);
        p = ps(p, ", cave=");
        p = pu(p, used);
        p = ps(p, "B");
        if (rs + rf + rc > 0) p = twk_append_restore_tag(p, rs, rf, rc);
        p = ps(p, ")");
        *p = 0;
        log_line(buf);
    }
    return TWK_HR_REPATCHED;

repatch_failed:
    /* Residual hooks may still own live state. Wait for a clean unpatch before restoring. */
    if (!txn->applied) {
        steer_limit_reset();
        twk_restore_live_state(1, 1, 1, NULL, NULL, NULL);
    }
    return TWK_HR_FAIL;
}

int twk_hot_toggle_ab(const Locate *L, TwkMem *mem, SrPatchTxn *txn, SrPatchRecord *recs, unsigned int rec_cap,
                      TweaksTopology *cur_topo, int *ab_bypassed, int *dirty_bypass, int freeze_threads)
{
    char buf[224], *p;

    if (!g_enabled) {
        log_line("[HotToggle] ignored (Enabled=0)");
        return 0;
    }

    if (!*ab_bypassed) {
        int rs = 0, rf = 0, rc = 0;
        if (txn->applied > 0u && !twk_txn_unpatch(txn, mem, freeze_threads)) {
            log_line("[HotToggle] ABORT: unpatch failed.");
            return 0;
        }
        steer_limit_reset();
        twk_restore_live_state(1, 1, 1, &rs, &rf, &rc);
        *ab_bypassed = 1;
        p = buf;
        p = ps(p, "[HotToggle] A/B -> OFF (vanilla restored");
        p = twk_append_restore_tag(p, rs, rf, rc);
        p = ps(p, ")");
        *p = 0;
        log_line(buf);
        return 1;
    }

    *ab_bypassed = 0;
    if (*dirty_bypass || txn->count == 0u) {
        TweaksTopology blank;
        memset(&blank, 0, sizeof(blank));
        if (twk_hot_apply_config(L, mem, txn, recs, rec_cap, &blank, ab_bypassed, dirty_bypass, freeze_threads) ==
            TWK_HR_FAIL) {
            *ab_bypassed = 1;
            return 0;
        }
        *cur_topo = blank;
        return 1;
    }

    if (!twk_txn_commit(txn, freeze_threads)) {
        *ab_bypassed = 1;
        log_line("[HotToggle] ABORT: resume commit failed.");
        return 0;
    }
    p = buf;
    p = ps(p, "[HotToggle] A/B -> ON (applied=");
    p = pu(p, txn->applied);
    p = ps(p, ")");
    *p = 0;
    log_line(buf);
    return 1;
}

typedef struct {
    const Locate *L;
    TwkMem *mem;
    SrPatchTxn *txn;
    SrPatchRecord *recs;
    unsigned int rec_cap;
    TweaksTopology cur_topo;
    int ab_bypassed;
    int dirty_bypass;
} TwkHotWatchCtx;

static int twk_on_hot_reload(void *user_ctx)
{
    TwkHotWatchCtx *ctx = (TwkHotWatchCtx *)user_ctx;
    if (!twk_reload_ini()) return 0;
    return twk_hot_apply_config(ctx->L, ctx->mem, ctx->txn, ctx->recs, ctx->rec_cap, &ctx->cur_topo, &ctx->ab_bypassed,
                                &ctx->dirty_bypass, 1) != TWK_HR_FAIL;
}

static int twk_on_hot_toggle(void *user_ctx, DWORD *out_beep_hz)
{
    TwkHotWatchCtx *ctx = (TwkHotWatchCtx *)user_ctx;
    int ok = twk_hot_toggle_ab(ctx->L, ctx->mem, ctx->txn, ctx->recs, ctx->rec_cap, &ctx->cur_topo, &ctx->ab_bypassed,
                               &ctx->dirty_bypass, 1);
    if (ok && out_beep_hz) {
        *out_beep_hz = ctx->ab_bypassed ? 440u : 880u;
    }
    return ok;
}

static void twk_on_flush_log(void *user_ctx)
{
    (void)user_ctx;
    if (g_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_log);
}

void twk_hot_watch_loop(const Locate *L, TwkMem *mem, SrPatchTxn *txn, SrPatchRecord *recs, unsigned int rec_cap)
{
    TwkHotWatchCtx ctx;
    SrHotWatchConfig cfg;

    memset(&ctx, 0, sizeof(ctx));
    ctx.L = L;
    ctx.mem = mem;
    ctx.txn = txn;
    ctx.recs = recs;
    ctx.rec_cap = rec_cap;
    twk_capture_topology(&ctx.cur_topo);

    memset(&cfg, 0, sizeof(cfg));
    cfg.ini_dir = g_ini_dir;
    cfg.ini_path = g_ini_path;
    cfg.ini_name = g_ini_name;
    cfg.watch_file = g_hot_reload;
    cfg.watch_hotkeys = g_hotkeys;
    cfg.beep_on_ok = g_hotkey_beep;
    sr_bind_hotkeys(g_hotkeys, g_reload_hotkey, g_toggle_hotkey, VK_F11, &cfg.reload_vk, &cfg.toggle_vk);
    cfg.stop_flag = &g_stop_worker;
    cfg.user_ctx = &ctx;
    cfg.on_reload = twk_on_hot_reload;
    cfg.on_toggle = twk_on_hot_toggle;
    cfg.on_flush_log = twk_on_flush_log;

    sr_hot_watch_loop(&cfg);
}
