#ifndef SR_LOG_H
#define SR_LOG_H

/*
 * sr_log.h — Lock-Free Folder-Structured Async Logger & Crash Handler
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Folder layout created under <base_dir>\SR_Logs\:
 *   latest\boot.log       — SR_Engine orchestration, timing, anomalies, hotkeys
 *   latest\240hz.log      — 240Hz physics module config, sites & discrete events
 *   latest\tweaks.log     — SR_Tweaks module config, sites & discrete events
 *   latest\coop.log       — SR_Coop multiplayer module config, sites & Redstone logs
 *   latest\trace.log      — High-frequency [TRACE] telemetry (separate from main logs)
 *   latest\offroad_prof.csv — Opt-in high-resolution off-road smoothness & attribution telemetry
 *   latest\offroad_steps.csv — Signed impulses on active player steps
 *   latest\offroad_ruts.csv — Per-wheel terrain observations
 *   latest\offroad_soil.csv — Native wheel dig admission and four-node deltas
 *   latest\anomalies\     — Auto-captured & Ctrl+F12 blackbox snapshots
 *   latest\crash.log      — Fatal unhandled exception dump (created only on crash)
 *   prev\                 — Previous session rotated here on next startup
 *   history\              — Older sessions retained under count and size limits
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

typedef enum {
    SR_LOG_CH_BOOT = 0,
    SR_LOG_CH_HZ240 = 1,
    SR_LOG_CH_TWEAKS = 2,
    SR_LOG_CH_TRACE = 3,
    SR_LOG_CH_COOP = 4,
    SR_LOG_CH_OFFROAD = 5,
    SR_LOG_CH_STEPS = 6,
    SR_LOG_CH_RUTS = 7,
    SR_LOG_CH_SOIL = 8,
    SR_LOG_CH_CONFLICT = 9,
    SR_LOG_CH_COUNT = 10
} SrLogChannel;

#define SR_LOG_MAX_CRASH_DUMPERS 4u
#define SR_LOG_MAX_HISTORY 6u
#define SR_LOG_FILE_MAX_MIB 16u
#define SR_LOG_MAX_CAVE_RANGES 8u

typedef void (*SrCrashDumpBbFn)(HANDLE h_file);

int sr_log_init(const WCHAR *base_dir);
void sr_log_report_limits(void);
void sr_log_set_limit(SrLogChannel ch, unsigned int mib);
void sr_log_shutdown(void);
int sr_log_is_ready(void);

const WCHAR *sr_log_get_latest_dir(void);
const WCHAR *sr_log_get_anomalies_dir(void);

/* Wait/lock-free MPSC producers: safe from 240Hz real-time physics hooks (zero WriteFile). */
void sr_log_push(SrLogChannel ch, int is_trace, const char *s, unsigned int n);
void sr_log_push_ts(SrLogChannel ch, int is_trace, const char *msg);

/* Single-consumer drain & flush (called from engine loop / shutdown / hot-reload). */
void sr_log_drain(void);
void sr_log_flush_buffers(void);
void sr_log_flush_sync(void);

/* Registered W^X cave address ranges for crash backtrace symbolization. */
int sr_log_register_cave_range(const char *tag, uintptr_t base, size_t size);
void sr_log_unregister_cave_range(const char *tag);
int sr_log_format_cave_addr(uintptr_t addr, char *out, unsigned int cap);

/* Unhandled-exception crash logger & extensible multi-dumper registry. */
int sr_log_register_crash_dumper(const char *tag, SrCrashDumpBbFn fn);
void sr_log_unregister_crash_dumper(const char *tag);
void sr_log_install_crash_handler(SrCrashDumpBbFn dump_bb_fn);
void sr_log_rearm_crash_handler(void);
void sr_log_remove_crash_handler(void);
int sr_log_is_fatal_veh_code(DWORD code);
unsigned int sr_log_format_backtrace_ctx(const CONTEXT *in_ctx, char *out, unsigned int cap, unsigned int max_frames);

#endif /* SR_LOG_H */
