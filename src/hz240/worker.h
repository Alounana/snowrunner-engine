#ifndef HZ240_WORKER_H
#define HZ240_WORKER_H

#ifndef SR_ENGINE_MODULE
static HzMem g_active_mem;
static PatchTxn g_active_txn;

/* ------------------------------------------------------------------ */
/* worker                                                              */
/* ------------------------------------------------------------------ */
static DWORD WINAPI worker(LPVOID param)
{
    unsigned char *base;
    unsigned int img;
    Locate L;
    CaveSet C;
    unsigned int i, g, cave_used = 0;
    unsigned int applied = 0, skipped = 0, failed = 0;
    int timedout = 0, already = 0;
    char line[1600];
    char *p;

    (void)param;
    Sleep(150);
    init_paths();
    if (!g_ini_path[0]) return 0;
    load_ini();
    if (!g_enabled) return 0;
    log_open();

    base = (unsigned char *)GetModuleHandleW(NULL);
    img = image_size(base);
    memset(&L, 0, sizeof(L));
    memset(&g_active_mem, 0, sizeof(g_active_mem));
    memset(&g_active_txn, 0, sizeof(g_active_txn));
    log_startup_info(base, img);

    /* Wait for the first pattern (SteamStub decryption). */
    timedout = !sr_wait_for_pattern(base, g_sites[S_P1].pattern, 480u, 250u);

    img = image_size(base);
    if (!img) {
        log_line("ABORT: could not read the PE image size after waiting; no bytes written.");
        log_close();
        return 0;
    }
    if (timedout) log_line("note: first pattern not seen for 120s; scanning the image once anyway.");

    if (!find_core(base, img, &L, line, sizeof(line))) {
        log_line(line);
        log_line("no bytes written. Close the game and check the exe version.");
        log_close();
        return 0;
    }

    g_trace_lines = 0;
    g_240_trace_lock = 0;
    g_winch_win_lock = 0;
    memset(g_winch_win, 0, sizeof(g_winch_win));
    memset(g_240_trace_slots, 0, sizeof(g_240_trace_slots));

    /* Is every core site already patched? */
    already = 1;
    for (i = 0; i < S_COUNT; i++) {
        if (i == S_P4) continue;
        if (L.s[i].state != ST_NEW) {
            already = 0;
            break;
        }
    }
    if (already) {
        log_line("exe already contains all core 240Hz patches; nothing to do.");
        log_line("(use a pristine exe if you want the per-feature INI switches)");
        log_close();
        return 0;
    }

    /* Mixed old/new -> partial static patch, refuse. */
    {
        int olds = 0, news = 0;
        for (i = 0; i < S_COUNT; i++) {
            if (i == S_P4) continue;
            if (L.s[i].state == ST_NEW)
                news++;
            else if (L.s[i].state == ST_OLD)
                olds++;
        }
        if (olds && news) {
            log_line("ABORT: exe is partially patched (mixed old/new sites); no bytes written.");
            log_close();
            return 0;
        }
    }

    if (!find_p4(base, &L, line)) {
        log_line(line);
        log_line("no bytes written. This build may already be patched or unsupported.");
        log_close();
        return 0;
    }

    /* Group consistency for the remaining sites. */
    for (g = 0; g < G_COUNT; g++) {
        int old_n = 0, new_n = 0, bad_n = 0;
        for (i = 0; i < S_COUNT; i++) {
            if ((unsigned int)g_sites[i].group != g) continue;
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
            log_line(line);
            log_close();
            return 0;
        }
        if (old_n && new_n) {
            p = line;
            p = ps(p, "ABORT: group ");
            p = ps(p, g_group_ini[g]);
            p = ps(p, " is partially patched");
            *p = 0;
            log_line(line);
            log_close();
            return 0;
        }
    }

    /* Log the located sites. */
    for (i = 0; i < S_COUNT; i++) {
        if (!L.s[i].found) continue;
        p = line;
        p = ps(p, "site ");
        p = ps(p, g_sites[i].name);
        p = ps(p, " @ RVA 0x");
        p = px(p, (unsigned int)(L.s[i].site - base), 8);
        p = ps(p, L.s[i].state == ST_OLD ? "  (pristine)" : "  (patched)");
        log_write(line, (unsigned int)(p - line));
    }

    /* Allocate 3-region W^X memory: 8KB code (RX) + 4KB consts (RW) + 4KB state (RW). */
    if (!alloc_hz_mem(base, &L, &g_active_mem)) {
        log_line("ABORT: could not allocate W^X memory within +/-2GB of the game; no bytes written.");
        log_close();
        return 0;
    }

    fill_shared_consts(&g_active_mem);
    if (!emit_all_caves(&g_active_mem, &L, &C, &cave_used)) {
        log_line("ABORT: code cave layout overflow (rel8 or >code_cap); no bytes written.");
        g_phys_step_ptr = NULL;
        free_hz_mem(&g_active_mem);
        log_close();
        return 0;
    }
    if (!protect_hz_code_rx(&g_active_mem)) {
        log_line("ABORT: VirtualProtect(RX) failed; no bytes written.");
        g_phys_step_ptr = NULL;
        free_hz_mem(&g_active_mem);
        log_close();
        return 0;
    }

    p = line;
    p = ps(p, "cave: used=");
    p = pu(p, cave_used);
    p = ps(p, "/");
    p = pu(p, (unsigned int)g_active_mem.code_cap);
    p = ps(p, " bytes (W^X code=RX consts=RW state=RW)");
    log_write(line, (unsigned int)(p - line));

    if (!g_on[G_CORE]) {
        log_line("note: Core=0 (vanilla 60Hz); skipping all 240Hz-only normalization groups.");
    }

    if (!patch_txn_prepare(&L, &g_active_mem, &C, &g_active_txn)) {
        log_line("ABORT: patch transaction prepare failed; no bytes written.");
        g_phys_step_ptr = NULL;
        free_hz_mem(&g_active_mem);
        log_close();
        return 0;
    }
    if (!patch_txn_commit(base, &L, &g_active_txn, 1)) {
        if (g_active_txn.applied && !patch_txn_unpatch(&g_active_txn, &g_active_mem, 1)) {
            log_line("ABORT: unconfirmed patches remain, retaining module memory.");
            return 0;
        }
        g_phys_step_ptr = NULL;
        free_hz_mem(&g_active_mem);
        log_close();
        return 0;
    }
    applied = g_active_txn.applied;
    skipped = g_active_txn.skipped;
    failed = g_active_txn.failed;

    p = line;
    p = ps(p, "result: applied=");
    p = pu(p, applied);
    p = ps(p, " skipped=");
    p = pu(p, skipped);
    p = ps(p, " failed=");
    p = pu(p, failed);
    if (timedout) p = ps(p, " (timeout)");
    log_write(line, (unsigned int)(p - line));
    if (failed) log_line("some patches failed; see [FAIL] lines above");
    /* Keep the log open: runtime hooks log after patching. */
    if (g_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_log);
    if (g_hot_reload || g_hotkeys) {
        p = line;
        p = ps(p, "[HotReload] watcher active (auto=");
        p = pu(p, (unsigned int)g_hot_reload);
        p = ps(p, ", Ctrl+F9=reload, Ctrl+F10=A/B)");
        *p = 0;
        log_line(line);
        if (g_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_log);
        hot_watch_loop(base, &L, &g_active_mem, &g_active_txn);
    }
    return 0;
}

#include "../sr_core/sr_instance.h"

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_mod = (HMODULE)inst;
        DisableThreadLibraryCalls(inst);
        sr_start_once(inst, 'H', worker);
    } else if (reason == DLL_PROCESS_DETACH && reserved == NULL) {
        __atomic_store_n(&g_stop_worker, 1, __ATOMIC_RELEASE);
    }
    return TRUE;
}
#endif /* SR_ENGINE_MODULE */

#endif /* HZ240_WORKER_H */
