/*
 * SR_Engine.asi — Unified Microkernel Entrypoint (240Hz + SR_Tweaks + SR_Coop)
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "engine/sr_engine.h"

extern const SrModule g_mod_hz240;
extern const SrModule g_mod_tweaks;
extern const SrModule g_mod_coop;

static HMODULE g_engine_self_mod = NULL;
static volatile LONG g_engine_stop = 0;

static DWORD WINAPI engine_worker(LPVOID param)
{
    const SrModule *mods[3];
    (void)param;
    mods[0] = &g_mod_hz240;
    mods[1] = &g_mod_tweaks;
    mods[2] = &g_mod_coop;
    sr_engine_run_live(g_engine_self_mod, mods, 3u, &g_engine_stop);
    return 0;
}

#include "sr_core/sr_instance.h"

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_engine_self_mod = (HMODULE)inst;
        DisableThreadLibraryCalls(inst);
        sr_start_once(inst, 'E', engine_worker);
    } else if (reason == DLL_PROCESS_DETACH && reserved == NULL) {
        __atomic_store_n(&g_engine_stop, 1, __ATOMIC_RELEASE);
    }
    return TRUE;
}
