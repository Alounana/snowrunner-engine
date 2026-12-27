/*
 * SR_Coop — SnowRunner Co-op Netcode & Remote Sync Plugin (standalone DLL entrypoint)
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Modular TUs live in src/coop/:
 *   coop_state.c, coop_redstone.c, coop_ownership.c, coop_net_hooks.c,
 *   coop_sync_hooks.c, coop_diag_hooks.c, coop_scanner.c, coop_emit_txn.c,
 *   coop_hot_reload.c, coop_diag.c, caves.S
 */

#include "coop/coop_internal.h"

/* ------------------------------------------------------------------ */
/* Standalone DLL entrypoint                                          */
/* ------------------------------------------------------------------ */
static CoopMem g_active_mem;
static SrPatchTxn g_active_txn;
static SrPatchRecord g_active_recs[COOP_TXN_CAP];
static SrPatchTxn g_active_diag_txn;
static SrPatchRecord g_active_diag_recs[COOP_DIAG_TXN_CAP];

static DWORD WINAPI worker(LPVOID param)
{
    unsigned char *base;
    unsigned int img, i, g, cave_used = 0;
    Locate L;
    LocateDiag LD;
    CoopCaveSet C;
    CoopDiagCaveSet DC;
    int timedout = 0, already = 0;
    char line[1024], *p;

    (void)param;
    Sleep(150);
    coop_init_paths();
    if (!g_coop_ini_path[0]) return 0;
    coop_load_ini();
    if (!g_enabled) return 0;
    coop_log_open();
    {
        CoopDiagSink sink = { coop_log_line, coop_standalone_flush_sync, NULL, NULL };
        CoopDiagRuntimeCfg dcfg = { g_on[G_COOP_DIAG], g_coop_diag_level, (unsigned int)g_coop_diag_mask,
                                    (unsigned int)g_coop_diag_summary_ms, g_coop_diag_auto_export };
        sr_coop_diag_init(&sink, &dcfg);
        coop_sync_diag_cfg(1);
    }

    base = (unsigned char *)GetModuleHandleW(NULL);
    img = image_size(base);
    memset(&L, 0, sizeof(L));
    memset(&LD, 0, sizeof(LD));
    memset(&g_active_mem, 0, sizeof(g_active_mem));
    memset(&g_active_txn, 0, sizeof(g_active_txn));
    memset(&g_active_diag_txn, 0, sizeof(g_active_diag_txn));
    coop_reset_runtime_state();
    coop_log_startup_banner(base, img, 0);

    /* Wait for SteamStub decryption until S_COOP_TS_RECV matches once. */
    timedout = !sr_wait_for_pattern(base, g_coop_sites[S_COOP_TS_RECV].pat, 480u, 250u);

    img = image_size(base);
    if (!img) {
        coop_log_line("ABORT: could not read the PE image size after waiting; no bytes written.");
        sr_coop_diag_shutdown();
        coop_log_close();
        return 0;
    }
    if (timedout) coop_log_line("note: first pattern not seen for 120s; scanning the image once anyway.");

    if (!coop_find_core(base, img, &L, line, sizeof(line))) {
        coop_log_line(line);
        coop_log_line("no bytes written. Close the game and check the exe version.");
        sr_coop_diag_shutdown();
        coop_log_close();
        return 0;
    }

    find_diag_probes(base, img, &LD);

    locate_redstone_cvars(base, img);
    if (g_log_on) {
        log_redstone_cvars("RedstoneInit");
        log_diag_probe_status(base, &LD);
    }

    already = 1;
    for (i = 0; i < S_COUNT; i++) {
        if (L.s[i].state != ST_NEW) {
            already = 0;
            break;
        }
    }
    if (already) {
        coop_log_line("exe already contains all SR_Coop patches; nothing to do.");
        coop_log_close();
        return 0;
    }

    {
        int olds = 0, news = 0;
        for (i = 0; i < S_COUNT; i++) {
            if (L.s[i].state == ST_NEW)
                news++;
            else if (L.s[i].state == ST_OLD)
                olds++;
        }
        if (olds && news) {
            coop_log_line("ABORT: exe is partially patched (mixed old/new sites); no bytes written.");
            coop_log_close();
            return 0;
        }
    }

    for (g = 0; g < G_COUNT; g++) {
        int old_n = 0, new_n = 0, bad_n = 0;
        for (i = 0; i < S_COUNT; i++) {
            if ((unsigned int)g_coop_sites[i].group != g) continue;
            if (L.s[i].state == ST_OLD)
                old_n++;
            else if (L.s[i].state == ST_NEW)
                new_n++;
            else
                bad_n++;
        }
        if (bad_n) {
            p = line;
            p = ps(p, "ABORT: group ");
            p = ps(p, g_group_ini[g]);
            p = ps(p, " has invalid bytes");
            *p = 0;
            coop_log_line(line);
            coop_log_close();
            return 0;
        }
        if (old_n && new_n) {
            p = line;
            p = ps(p, "ABORT: group ");
            p = ps(p, g_group_ini[g]);
            p = ps(p, " is partially patched");
            *p = 0;
            coop_log_line(line);
            coop_log_close();
            return 0;
        }
    }

    for (i = 0; i < S_COUNT; i++) {
        if (!L.s[i].found) continue;
        p = line;
        p = ps(p, "site ");
        p = ps(p, g_coop_sites[i].name);
        p = ps(p, " @ RVA 0x");
        p = px(p, (unsigned int)(L.s[i].site - base), 8);
        p = ps(p, L.s[i].state == ST_OLD ? "  (pristine)" : "  (patched)");
        coop_log_write(line, (unsigned int)(p - line));
    }

    if (!coop_alloc_wx(base, &L, &g_active_mem)) {
        coop_log_line("ABORT: could not allocate W^X memory within +/-2GB of the game; no bytes written.");
        coop_log_close();
        return 0;
    }

    coop_fill_consts(&g_active_mem);

    if (!coop_emit_all_caves_ex(&L, &LD, &g_active_mem, &C, &DC, &cave_used, line, sizeof(line))) {
        coop_log_line(line);
        sr_wx_free(&g_active_mem);
        sr_coop_diag_shutdown();
        coop_log_close();
        return 0;
    }

    if (!sr_wx_protect_code_rx(&g_active_mem)) {
        coop_log_line("ABORT: VirtualProtect(PAGE_EXECUTE_READ) failed on code page; no bytes written.");
        sr_wx_free(&g_active_mem);
        sr_coop_diag_shutdown();
        coop_log_close();
        return 0;
    }

    if (!coop_txn_prepare(&L, &g_active_mem, &C, &g_active_txn, g_active_recs, COOP_TXN_CAP) ||
        !coop_txn_commit(&g_active_txn, 1)) {
        coop_log_line("ABORT: transactional commit failed.");
        if (g_active_txn.applied && !coop_txn_unpatch(&g_active_txn, &g_active_mem, 1)) {
            coop_log_line("ABORT: unconfirmed patches remain, retaining module memory.");
            return 0;
        }
        sr_wx_free(&g_active_mem);
        sr_coop_diag_shutdown();
        coop_log_close();
        return 0;
    }

    if (g_on[G_COOP_DIAG]) {
        if (!coop_diag_txn_prepare(&LD, &DC, &g_active_diag_txn, g_active_diag_recs, COOP_DIAG_TXN_CAP) ||
            !coop_txn_commit_labeled(&g_active_diag_txn, 1, 1)) {
            coop_log_line("WARN: coop_diag txn commit failed (fixes remain active).");
        }
    }

    if (coop_apply_redstone_overrides(1) && g_log_on) {
        log_redstone_cvars("RedstoneApplied");
    }

    p = line;
    p = ps(p, "result: applied=");
    p = pu(p, g_active_txn.applied);
    p = ps(p, " skipped=");
    p = pu(p, g_active_txn.skipped);
    p = ps(p, " failed=");
    p = pu(p, g_active_txn.failed);
    p = ps(p, " diag_probes=");
    p = pu(p, g_active_diag_txn.applied);
    p = ps(p, " cave=");
    p = pu(p, cave_used);
    p = ps(p, "/");
    p = pu(p, COOP_CODE_PAGE_SIZE);
    p = ps(p, "B (W^X ok)");
    if (timedout) p = ps(p, " (timeout)");
    coop_log_write(line, (unsigned int)(p - line));
    if (g_coop_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_coop_log);

    if (g_hot_reload || g_hotkeys) {
        coop_hot_watch_loop(&L, &LD, &g_active_mem, &g_active_txn, g_active_recs, COOP_TXN_CAP, &g_active_diag_txn,
                            g_active_diag_recs, COOP_DIAG_TXN_CAP);
    } else {
        ULONGLONG last_rs_chk_ms = 0ULL;
        while (!__atomic_load_n(&g_coop_stop_worker, __ATOMIC_ACQUIRE)) {
            ULONGLONG now;
            Sleep(250u);
            now = GetTickCount64();
            sr_coop_diag_tick(now);
            if (last_rs_chk_ms == 0ULL || (now >= last_rs_chk_ms && (now - last_rs_chk_ms) >= 2000ULL)) {
                last_rs_chk_ms = now;
                coop_recheck_redstone_overrides(1);
            }
            if (g_coop_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_coop_log);
        }
    }
    coop_apply_redstone_overrides(0);
    sr_coop_diag_shutdown();
    coop_log_close();
    return 0;
}

#include "sr_core/sr_instance.h"

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_coop_self_mod = (HMODULE)inst;
        DisableThreadLibraryCalls(inst);
        sr_start_once(inst, 'C', worker);
    } else if (reason == DLL_PROCESS_DETACH && reserved == NULL) {
        __atomic_store_n(&g_coop_stop_worker, 1, __ATOMIC_RELEASE);
    }
    return TRUE;
}
