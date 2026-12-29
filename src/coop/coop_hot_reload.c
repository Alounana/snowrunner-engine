#include "coop_internal.h"

/* ------------------------------------------------------------------ */
/* Live INI hot-reload & Ctrl+F9 / Ctrl+F8 A/B toggle                 */
/* ------------------------------------------------------------------ */

int coop_hot_apply_config_ex(const Locate *L, const LocateDiag *LD, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                             unsigned int rec_cap, SrPatchTxn *diag_txn, SrPatchRecord *diag_recs,
                             unsigned int diag_cap, CoopTopology *cur_topo, int *ab_bypassed, int *dirty_bypass,
                             int freeze_threads)
{
    CoopTopology next_topo;
    char buf[256], *p;

    coop_capture_topology(&next_topo);
    coop_sync_diag_cfg(next_topo.enabled && !(*ab_bypassed));

    if (!next_topo.enabled) {
        if (diag_txn && diag_txn->applied > 0u) {
            if (g_coop_on_diag_unpatch) g_coop_on_diag_unpatch();
            if (!coop_txn_unpatch(diag_txn, mem, freeze_threads)) {
                coop_log_line("[HotReload] ABORT: diag unpatch failed for Enabled=0.");
                return COOP_HR_FAIL;
            }
        }
        if (txn->applied > 0u && !coop_txn_unpatch(txn, mem, freeze_threads)) {
            coop_log_line("[HotReload] ABORT: unpatch failed for Enabled=0.");
            return COOP_HR_FAIL;
        }
        *cur_topo = next_topo;
        *ab_bypassed = 0;
        *dirty_bypass = 0;
        txn->count = 0u;
        if (diag_txn) diag_txn->count = 0u;
        memset(g_coop_own_inflight, 0, sizeof(g_coop_own_inflight));
        __atomic_store_n(&g_coop_own_inflight_active, 0u, __ATOMIC_RELEASE);
        memset(g_coop_own_hold, 0, sizeof(g_coop_own_hold));
        __atomic_store_n(&g_repl_p1_cnt, 0u, __ATOMIC_RELEASE);
        coop_sync_diag_cfg(0);
        coop_log_line("[HotReload] Enabled=0 -> unpatched (vanilla restored)");
        return COOP_HR_REPATCHED;
    }

    if (*ab_bypassed) {
        coop_fill_consts(mem);
        if (!coop_topology_equal(cur_topo, &next_topo)) *dirty_bypass = 1;
        coop_log_line("[HotReload] config staged while A/B OFF");
        return COOP_HR_BYPASSED_DEFERRED;
    }

    if (coop_topology_equal(cur_topo, &next_topo) && sr_txn_fully_applied(txn) &&
        (!diag_txn || !diag_txn->count || sr_txn_fully_applied(diag_txn))) {
        coop_fill_consts(mem);
        p = buf;
        p = ps(p, "[HotReload] fast consts updated (send_hz=");
        p = pu(p, (unsigned int)g_coop_send_rate_hz);
        p = ps(p, ", event_log=");
        p = pu(p, (unsigned int)g_event_log);
        p = ps(p, ", diag_lvl=");
        p = pu(p, (unsigned int)g_coop_diag_level);
        p = ps(p, ")");
        *p = 0;
        coop_log_line(buf);
        return COOP_HR_FAST_CONSTS;
    }

    if (diag_txn && diag_txn->applied > 0u) {
        if (g_coop_on_diag_unpatch) g_coop_on_diag_unpatch();
        if (!coop_txn_unpatch(diag_txn, mem, freeze_threads)) {
            coop_log_line("[HotReload] ABORT: diag unpatch failed before repatch.");
            return COOP_HR_FAIL;
        }
    }
    if (txn->applied > 0u) {
        if (!coop_txn_unpatch(txn, mem, freeze_threads)) {
            coop_log_line("[HotReload] ABORT: unpatch failed before repatch.");
            return COOP_HR_FAIL;
        }
        if (freeze_threads) Sleep(20);
    }

    /* RW transition erases the caves. Require a full rebuild on A/B resume until commit succeeds. */
    *dirty_bypass = 1;
    if (!sr_wx_unprotect_code_rw(mem)) {
        coop_log_line("[HotReload] ABORT: VirtualProtect(RW) failed.");
        return COOP_HR_FAIL;
    }

    coop_fill_consts(mem);
    if (!g_on[G_COOP_NET] || g_coop_own_timeout_ms <= 0) {
        memset(g_coop_own_inflight, 0, sizeof(g_coop_own_inflight));
        __atomic_store_n(&g_coop_own_inflight_active, 0u, __ATOMIC_RELEASE);
    }
    if (!g_on[G_COOP_NET] || g_coop_own_hold_ms <= 0) {
        memset(g_coop_own_hold, 0, sizeof(g_coop_own_hold));
    }
    if (!g_on[G_COOP_NET] || !g_coop_repl_fair_queue) {
        __atomic_store_n(&g_repl_p1_cnt, 0u, __ATOMIC_RELEASE);
    }
    {
        CoopCaveSet C;
        CoopDiagCaveSet DC;
        unsigned int used = 0;
        char err[192] = "";
        if (!coop_emit_all_caves_ex(L, LD, mem, &C, diag_txn ? &DC : NULL, &used, err, sizeof(err)) ||
            !sr_wx_protect_code_rx(mem)) {
            p = buf;
            p = ps(p, "[HotReload] ABORT: cave emit / RX protect failed: ");
            p = ps(p, err);
            *p = 0;
            coop_log_line(buf);
            return COOP_HR_FAIL;
        }
        if (!coop_txn_prepare(L, mem, &C, txn, recs, rec_cap) || !coop_txn_commit(txn, freeze_threads)) {
            coop_log_line("[HotReload] ABORT: txn repatch commit failed.");
            return COOP_HR_FAIL;
        }
        if (diag_txn && diag_recs && diag_cap > 0u) {
            if (!coop_diag_txn_prepare(LD, &DC, diag_txn, diag_recs, diag_cap) ||
                !coop_txn_commit_labeled(diag_txn, freeze_threads, 1)) {
                coop_log_line("[HotReload] WARN: diag repatch failed (fixes active).");
            }
        }
        *cur_topo = next_topo;
        *dirty_bypass = 0;
        coop_sync_diag_cfg(1);
        p = buf;
        p = ps(p, "[HotReload] repatched (applied=");
        p = pu(p, txn->applied);
        p = ps(p, ", skipped=");
        p = pu(p, txn->skipped);
        if (diag_txn) {
            p = ps(p, ", diag=");
            p = pu(p, diag_txn->applied);
        }
        p = ps(p, ", cave=");
        p = pu(p, used);
        p = ps(p, "B)");
        *p = 0;
        coop_log_line(buf);
    }
    return COOP_HR_REPATCHED;
}

__attribute__((unused)) int coop_hot_apply_config(const Locate *L, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                                                  unsigned int rec_cap, CoopTopology *cur_topo, int *ab_bypassed,
                                                  int *dirty_bypass, int freeze_threads)
{
    return coop_hot_apply_config_ex(L, NULL, mem, txn, recs, rec_cap, NULL, NULL, 0u, cur_topo, ab_bypassed,
                                    dirty_bypass, freeze_threads);
}

int coop_hot_toggle_ab_ex(const Locate *L, const LocateDiag *LD, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                          unsigned int rec_cap, SrPatchTxn *diag_txn, SrPatchRecord *diag_recs, unsigned int diag_cap,
                          CoopTopology *cur_topo, int *ab_bypassed, int *dirty_bypass, int freeze_threads)
{
    char buf[192], *p;

    if (!g_enabled) {
        coop_log_line("[HotToggle] ignored while Enabled=0");
        return 0;
    }
    if (!*ab_bypassed) {
        int keep_diag = diag_txn && g_coop_diag_keep_on_toggle && g_on[G_COOP_DIAG] && sr_txn_fully_applied(diag_txn);
        if (!keep_diag && diag_txn && diag_txn->applied > 0u) {
            if (g_coop_on_diag_unpatch) g_coop_on_diag_unpatch();
            if (!coop_txn_unpatch(diag_txn, mem, freeze_threads)) {
                coop_log_line("[HotToggle] ABORT: diag unpatch failed.");
                return 0;
            }
        }
        if (txn->applied > 0u && !coop_txn_unpatch(txn, mem, freeze_threads)) {
            coop_log_line("[HotToggle] ABORT: unpatch failed.");
            return 0;
        }
        *ab_bypassed = 1;
        coop_sync_diag_cfg(0);
        if (sr_coop_diag_should_record(COOP_DOM_SYS, COOP_SEV_INFO)) {
            uint32_t pl[6] = { 0u, (uint32_t)keep_diag, (uint32_t)sr_coop_diag_get_mods_mask(), 0u, 0u, 0u };
            sr_coop_diag_emit(COOP_DOM_SYS, E_SYS_MOD_TOGGLE, COOP_SEV_INFO, 0u, 0u, 0u, (uint32_t)keep_diag,
                              keep_diag ? "SR_Coop=OFF keep_diag=1" : "SR_Coop=OFF keep_diag=0", COOP_PFMT_U32, pl);
        }
        coop_log_line(keep_diag ? "[HotToggle] A/B -> OFF (fixes unpatched; CoopDiag kept ON)"
                                : "[HotToggle] A/B -> OFF (vanilla restored)");
        return 1;
    }

    *ab_bypassed = 0;
    if (*dirty_bypass || txn->count == 0u) {
        CoopTopology blank;
        memset(&blank, 0, sizeof(blank));
        if (coop_hot_apply_config_ex(L, LD, mem, txn, recs, rec_cap, diag_txn, diag_recs, diag_cap, &blank, ab_bypassed,
                                     dirty_bypass, freeze_threads) == COOP_HR_FAIL) {
            *ab_bypassed = 1;
            coop_sync_diag_cfg(0);
            return 0;
        }
        *cur_topo = blank;
        return 1;
    }

    if (!coop_txn_commit(txn, freeze_threads)) {
        *ab_bypassed = 1;
        coop_log_line("[HotToggle] ABORT: resume commit failed.");
        return 0;
    }
    if (diag_txn && diag_txn->count > 0u && diag_txn->applied == 0u) {
        if (!coop_txn_commit_labeled(diag_txn, freeze_threads, 1)) {
            if (coop_txn_unpatch(txn, mem, freeze_threads)) *ab_bypassed = 1;
            coop_sync_diag_cfg(!*ab_bypassed);
            return 0;
        }
    }
    coop_sync_diag_cfg(1);
    if (sr_coop_diag_should_record(COOP_DOM_SYS, COOP_SEV_INFO)) {
        uint32_t pl[6] = { 1u, diag_txn ? diag_txn->applied : 0u, (uint32_t)sr_coop_diag_get_mods_mask(), 0u, 0u, 0u };
        sr_coop_diag_emit(COOP_DOM_SYS, E_SYS_MOD_TOGGLE, COOP_SEV_INFO, 0u, 0u, 1u, diag_txn ? diag_txn->applied : 0u,
                          "SR_Coop=ON", COOP_PFMT_U32, pl);
    }
    p = buf;
    p = ps(p, "[HotToggle] A/B -> ON (applied=");
    p = pu(p, txn->applied);
    if (diag_txn) {
        p = ps(p, ", diag=");
        p = pu(p, diag_txn->applied);
    }
    p = ps(p, ")");
    *p = 0;
    coop_log_line(buf);
    return 1;
}

__attribute__((unused)) int coop_hot_toggle_ab(const Locate *L, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                                               unsigned int rec_cap, CoopTopology *cur_topo, int *ab_bypassed,
                                               int *dirty_bypass, int freeze_threads)
{
    return coop_hot_toggle_ab_ex(L, NULL, mem, txn, recs, rec_cap, NULL, NULL, 0u, cur_topo, ab_bypassed, dirty_bypass,
                                 freeze_threads);
}

typedef struct {
    const Locate *L;
    const LocateDiag *LD;
    CoopMem *mem;
    SrPatchTxn *txn;
    SrPatchRecord *recs;
    unsigned int rec_cap;
    SrPatchTxn *diag_txn;
    SrPatchRecord *diag_recs;
    unsigned int diag_cap;
    CoopTopology cur_topo;
    int ab_bypassed;
    int dirty_bypass;
} CoopHotWatchCtx;

static int coop_on_hot_reload(void *user_ctx)
{
    CoopHotWatchCtx *ctx = (CoopHotWatchCtx *)user_ctx;
    if (!coop_reload_ini()) return 0;
    return coop_hot_apply_config_ex(ctx->L, ctx->LD, ctx->mem, ctx->txn, ctx->recs, ctx->rec_cap, ctx->diag_txn,
                                    ctx->diag_recs, ctx->diag_cap, &ctx->cur_topo, &ctx->ab_bypassed,
                                    &ctx->dirty_bypass, 1) != COOP_HR_FAIL;
}

static int coop_on_hot_toggle(void *user_ctx, DWORD *out_beep_hz)
{
    CoopHotWatchCtx *ctx = (CoopHotWatchCtx *)user_ctx;
    int ok =
        coop_hot_toggle_ab_ex(ctx->L, ctx->LD, ctx->mem, ctx->txn, ctx->recs, ctx->rec_cap, ctx->diag_txn,
                              ctx->diag_recs, ctx->diag_cap, &ctx->cur_topo, &ctx->ab_bypassed, &ctx->dirty_bypass, 1);
    if (ok && out_beep_hz) {
        *out_beep_hz = ctx->ab_bypassed ? 440u : 880u;
    }
    return ok;
}

static void coop_on_flush_log(void *user_ctx)
{
    (void)user_ctx;
    if (g_coop_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_coop_log);
}

static void coop_on_tick(void *user_ctx, ULONGLONG now_ms)
{
    static ULONGLONG s_last_rs_chk_ms = 0ULL;
    const CoopHotWatchCtx *ctx = (const CoopHotWatchCtx *)user_ctx;
    sr_coop_diag_tick(now_ms);
    if ((!ctx || !ctx->ab_bypassed) &&
        (s_last_rs_chk_ms == 0ULL || (now_ms >= s_last_rs_chk_ms && (now_ms - s_last_rs_chk_ms) >= 2000ULL))) {
        s_last_rs_chk_ms = now_ms;
        coop_recheck_redstone_overrides(1);
    }
}

void coop_standalone_flush_sync(void)
{
    if (g_coop_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_coop_log);
}

void coop_hot_watch_loop(const Locate *L, const LocateDiag *LD, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                         unsigned int rec_cap, SrPatchTxn *diag_txn, SrPatchRecord *diag_recs, unsigned int diag_cap)
{
    CoopHotWatchCtx ctx;
    SrHotWatchConfig cfg;

    memset(&ctx, 0, sizeof(ctx));
    ctx.L = L;
    ctx.LD = LD;
    ctx.mem = mem;
    ctx.txn = txn;
    ctx.recs = recs;
    ctx.rec_cap = rec_cap;
    ctx.diag_txn = diag_txn;
    ctx.diag_recs = diag_recs;
    ctx.diag_cap = diag_cap;
    coop_capture_topology(&ctx.cur_topo);

    memset(&cfg, 0, sizeof(cfg));
    cfg.ini_dir = g_coop_ini_dir;
    cfg.ini_path = g_coop_ini_path;
    cfg.ini_name = g_coop_ini_name;
    cfg.watch_file = g_hot_reload;
    cfg.watch_hotkeys = g_hotkeys;
    cfg.beep_on_ok = g_hotkey_beep;
    sr_bind_hotkeys(g_hotkeys, g_reload_hotkey, g_toggle_hotkey, VK_F8, &cfg.reload_vk, &cfg.toggle_vk);
    cfg.stop_flag = &g_coop_stop_worker;
    cfg.user_ctx = &ctx;
    cfg.on_reload = coop_on_hot_reload;
    cfg.on_toggle = coop_on_hot_toggle;
    cfg.on_flush_log = coop_on_flush_log;
    cfg.on_tick = coop_on_tick;

    sr_hot_watch_loop(&cfg);
}
