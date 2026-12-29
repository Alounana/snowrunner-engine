#ifndef SR_ENGINE_H
#define SR_ENGINE_H

/*
 * SR_Engine — SnowRunner plugin microkernel ABI & scheduler interface
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#define SR_ENGINE_VER "1.0.0"
#define SR_ENGINE_MAX_MODS 8

/* Module lifecycle status codes */
enum {
    SR_MOD_ERR = 0,     /* hard failure: abort this module cleanly, isolate from peers */
    SR_MOD_OK = 1,      /* succeeded and active */
    SR_MOD_DISABLED = 2 /* disabled in INI or already statically patched: skip cleanly */
};

typedef struct {
    uintptr_t start;
    unsigned int len;
    const char *mod_name;
    int site_id;
} SrPatchRange;

typedef struct {
    const WCHAR *ini_dir;
    const WCHAR *ini_path;
    const WCHAR *ini_name;
    int watch_file;
    int reload_vk; /* VK_F9 or 0, independent of toggle_vk */
    int beep_on_ok;
    int toggle_vk; /* e.g. VK_F10, VK_F11, or 0 */
    int log_on;
} SrWatchInfo;

typedef struct {
    HMODULE self_mod;
    unsigned char *base;
    unsigned int img;
    int timedout;
    int offline_test; /* 1 in offline test harness: no Sleep, no disk INI/log, no SuspendThread */
    volatile LONG *stop_flag;
} SrEngineHost;

typedef struct SrModule {
    const char *name;
    int priority; /* lower runs earlier (e.g. 240Hz=10, SR_Tweaks=20) */
    int (*init_config)(const SrEngineHost *host);
    int (*scan)(const SrEngineHost *host);
    int (*prepare)(const SrEngineHost *host);
    int (*commit)(const SrEngineHost *host);
    unsigned int (*export_patch_ranges)(SrPatchRange *out, unsigned int cap);
    int (*get_watch_info)(SrWatchInfo *out);
    int (*on_reload)(const SrEngineHost *host);
    int (*on_toggle)(const SrEngineHost *host, DWORD *out_beep_hz);
    void (*on_flush_log)(void);
    int (*unpatch)(const SrEngineHost *host);
    void (*shutdown)(const SrEngineHost *host);
    /* Optional diagnostic/telemetry hooks (leave NULL if unused) */
    void (*on_tick)(const SrEngineHost *host, ULONGLONG now_ms);
    void (*on_snapshot)(const SrEngineHost *host, uint32_t corr_id, const WCHAR *anomalies_dir);
    void (*on_peer_state_change)(const SrEngineHost *host, const char *mod_name, int enabled);
    int (*is_active)(void);
    int (*on_hotkey)(const SrEngineHost *host, int vk, DWORD *out_beep_hz);
} SrModule;

typedef struct {
    const SrModule *mods[SR_ENGINE_MAX_MODS];
    unsigned int mod_count;
    int mod_status[SR_ENGINE_MAX_MODS];    /* SR_MOD_* */
    int mod_prepared[SR_ENGINE_MAX_MODS];  /* 0 or 1 */
    int mod_committed[SR_ENGINE_MAX_MODS]; /* 0 or 1 */
    SrEngineHost host;
} SrEngineState;

/* Pairwise address-range overlap checker across multiple modules.
 * Returns 1 if all non-empty ranges [start, start + len) are mutually disjoint,
 * or 0 if any two ranges overlap (writing details into err if non-NULL). */
int sr_engine_check_no_overlap(const SrPatchRange *ranges, unsigned int count, char *err, unsigned int errn);

/* Live DLL lifecycle: single worker thread, single SteamStub wait, priority-sorted
 * serial init->scan->prepare->overlap_check->commit, then unified multi-INI watcher
 * + Ctrl+F9 (reload all) / Ctrl+<toggle_vk> (per-module A/B toggle) loop. */
#include "sr_defaults.h"
int sr_engine_ice_allowed(void);
int sr_engine_local_trial_allowed(void);
int sr_engine_terrain_trial_allowed(void);
int sr_manual_snapshot_enabled(void);
void sr_engine_broadcast_states(const SrEngineState *eng);
int sr_engine_log_path(const char *label, const WCHAR *path);
int sr_engine_run_live(HMODULE self_mod, const SrModule *const *mods, unsigned int mod_count, volatile LONG *stop_flag);

/* Offline lifecycle helpers for automated verification (test_engine.exe). */
int sr_engine_offline_start(SrEngineState *eng, unsigned char *base, unsigned int img, const SrModule *const *mods,
                            unsigned int mod_count, char *err, unsigned int errn);
int sr_engine_offline_collect_ranges(const SrEngineState *eng, SrPatchRange *out, unsigned int cap,
                                     unsigned int *out_cnt);
unsigned sr_engine_offline_format_status(SrEngineState *eng, char *out, unsigned cap);
void sr_engine_offline_shutdown(SrEngineState *eng);

/* Boot SteamStub wait pattern accessor (verified by test_engine.exe). */
const char *sr_engine_boot_wait_pattern(void);

#endif /* SR_ENGINE_H */
