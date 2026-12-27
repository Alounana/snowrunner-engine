/*
 * SnowRunner Tweaks Plugin — Entrypoint (worker + DllMain)
 * Architecture: Multi-TU modular layout + 2 GiB W^X code cave + caves.S
 *   - Core primitives live in sr_core/
 *   - Feature TUs live in src/tweaks/
 */

#include "tweaks/tweaks_internal.h"

static TwkMem g_active_mem;
static SrPatchTxn g_active_txn;
static SrPatchRecord g_active_recs[TWK_TXN_CAP];

static void twk_log_startup_banner(unsigned char *base, unsigned int img)
{
    char line[1024], *p;

    p = line;
    p = ptime(p);
    p = ps(p, "  SR_Tweaks plugin " PLUGIN_VER " (build=" SR_BUILD_ID ", W^X + Txn + HotReload)");
    log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "exe dir: ");
    {
        char u8[MAX_PATH * 4];
        int n = WideCharToMultiByte(CP_UTF8, 0, g_exe_dir, -1, u8, (int)sizeof(u8), NULL, NULL);
        if (n > 0) p = ps(p, u8);
    }
    log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "image base: ");
    p = px(p, (unsigned int)((uintptr_t)base >> 32), 8);
    *p++ = ':';
    p = px(p, (unsigned int)(uintptr_t)base, 8);
    p = ps(p, "  size: ");
    p = px(p, img, 8);
    p = ps(p, "  timestamp: ");
    p = px(p, image_timestamp(base), 8);
    log_write(line, (unsigned int)(p - line));

    twk_cfg_log_dump(log_write);
}

static DWORD WINAPI worker(LPVOID param)
{
    unsigned char *base;
    unsigned int img, i, g, cave_used = 0;
    Locate L;
    TwkCaveSet C;
    int timedout = 0, already = 0;
    char line[1024], *p;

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
    twk_reset_runtime_state();
    twk_log_startup_banner(base, img);

    /* Wait for SteamStub decryption until S_AUTO_DOWNSHIFT matches once. */
    timedout = !sr_wait_for_pattern(base, g_twk_sites[S_AUTO_DOWNSHIFT].pat, 480u, 250u);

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

    twk_locate_optional(base, img, &L);

    already = 1;
    for (i = 0; i < S_COUNT; i++) {
        if (twk_site_unavailable(&L, i)) continue;
        if (L.s[i].state != ST_NEW) {
            already = 0;
            break;
        }
    }
    if (already) {
        log_line("exe already contains all SR_Tweaks patches; nothing to do.");
        log_close();
        return 0;
    }

    {
        int olds = 0, news = 0;
        for (i = 0; i < S_COUNT; i++) {
            if (twk_site_unavailable(&L, i)) continue;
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

    for (g = 0; g < G_COUNT; g++) {
        int old_n = 0, new_n = 0, bad_n = 0;
        for (i = 0; i < S_COUNT; i++) {
            if ((unsigned int)g_twk_sites[i].group != g) continue;
            if (twk_site_unavailable(&L, i)) continue;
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

    for (i = 0; i < S_COUNT; i++) {
        if (!L.s[i].found) continue;
        p = line;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[i].name);
        p = ps(p, " @ RVA 0x");
        p = px(p, (unsigned int)(L.s[i].site - base), 8);
        p = ps(p, L.s[i].state == ST_OLD ? "  (pristine)" : "  (patched)");
        log_write(line, (unsigned int)(p - line));
    }

    if (!twk_alloc_wx(base, &L, &g_active_mem)) {
        log_line("ABORT: could not allocate W^X memory within +/-2GB of the game; no bytes written.");
        log_close();
        return 0;
    }

    twk_fill_consts(&g_active_mem);

    if (!twk_emit_all_caves(&L, &g_active_mem, &C, &cave_used, line, sizeof(line))) {
        log_line(line);
        sr_wx_free(&g_active_mem);
        log_close();
        return 0;
    }

    if (!sr_wx_protect_code_rx(&g_active_mem)) {
        log_line("ABORT: VirtualProtect(PAGE_EXECUTE_READ) failed on code page; no bytes written.");
        sr_wx_free(&g_active_mem);
        log_close();
        return 0;
    }

    if (!twk_txn_prepare(&L, &g_active_mem, &C, &g_active_txn, g_active_recs, TWK_TXN_CAP) ||
        !twk_txn_commit(&g_active_txn, 1)) {
        log_line("ABORT: transactional commit failed.");
        if (g_active_txn.applied && !twk_txn_unpatch(&g_active_txn, &g_active_mem, 1)) {
            log_line("ABORT: unconfirmed patches remain, retaining module memory.");
            return 0;
        }
        sr_wx_free(&g_active_mem);
        log_close();
        return 0;
    }

    p = line;
    p = ps(p, "result: applied=");
    p = pu(p, g_active_txn.applied);
    p = ps(p, " skipped=");
    p = pu(p, g_active_txn.skipped);
    p = ps(p, " failed=");
    p = pu(p, g_active_txn.failed);
    p = ps(p, " cave=");
    p = pu(p, cave_used);
    p = ps(p, "/");
    p = pu(p, TWK_CODE_PAGE_SIZE);
    p = ps(p, "B (W^X ok)");
    if (timedout) p = ps(p, " (timeout)");
    log_write(line, (unsigned int)(p - line));
    if (g_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_log);

    if (g_hot_reload || g_hotkeys) {
        twk_hot_watch_loop(&L, &g_active_mem, &g_active_txn, g_active_recs, TWK_TXN_CAP);
    }
    __atomic_store_n(&g_twk_inflight_ptr, NULL, __ATOMIC_RELEASE);
    log_close();
    return 0;
}

#include "sr_core/sr_instance.h"

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        sr_start_once(inst, 'T', worker);
    } else if (reason == DLL_PROCESS_DETACH) {
        InterlockedExchange(&g_stop_worker, 1);
    }
    return TRUE;
}
