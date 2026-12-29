/*
 * mod_hz240.c — 240Hz Physics Module adapter for SR_Engine
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define SR_ENGINE_MODULE
#include "sr_log.h"
#include "sr_history.h"
#include "sr_blackbox.h"
#include "sr_conflicts.h"
#include "../240hz.c"
#include "sr_engine.h"
#include "../sr_core/sr_ini_location.h"

typedef struct {
    unsigned char *base;
    Locate L;
    HzMem mem;
    PatchTxn txn;
    PatchTopology cur_topo;
    int ab_bypassed;
    int dirty_bypass;
    int mem_valid;
    unsigned int cave_used;
    ULONGLONG boot_ms;
    ULONGLONG last_hit_ms;
    uint64_t last_hit_sig;
} HzModState;

static HzModState s_hz;
extern volatile uintptr_t g_ice_contact_cb;

static int hz_mod_init_config(const SrEngineHost *host)
{
    if (s_hz.txn.applied) return SR_MOD_ERR;
    memset(&s_hz, 0, sizeof(s_hz));
    s_hz.base = host->base;
    hz_reset_hook_hits();

    if (host->offline_test) {
        hz_all_reset_defaults();
        g_log_on = 0;
        g_enabled = 1;
        g_hot_reload = 1;
        g_hotkeys = 1;
        g_hotkey_beep = 0;
    } else {
        g_self_mod = host->self_mod;
        if (sr_live_layout.version != 2) return SR_MOD_ERR;
        {
            if (!dir_of_module(NULL, g_exe_dir, MAX_PATH)) return SR_MOD_ERR;
            (void)sr_select_ini(sr_live_layout.config, NULL, L"\\240Hz.ini", g_ini_dir, g_ini_path, g_ini_name);
        }
        (void)sr_engine_log_path("240Hz", g_ini_path);
        if (sr_defaults_mode) {
            hz_all_reset_defaults();
            if (sr_defaults_mode == SR_NORMAL) hz_parse_ini(sr_trial[0].bytes, sr_trial[0].count);
            /* Keep personal storage limits, never import gameplay switches. */
            DWORD length;
            int missing;
            char *snapshot = sr_ini_read_snapshot(g_ini_path, &length, 1, &missing);
            if (snapshot) {
                HzCfg limits = g_hz_cfg_defaults;
                hz_parse_ctx ctx = { &limits, 0, 0, 0 };
                sr_parse_ini_ctx(snapshot, length, 1, hz_apply_key, &ctx);
                HeapFree(GetProcessHeap(), 0, snapshot);
                g_history_limit_mib = limits.history_limit_mib;
                g_history_sessions = limits.history_sessions;
                g_incident_days = limits.incident_days;
                g_log_boot_mib = limits.log_boot_mib;
                g_log_physics_mib = limits.log_physics_mib;
                g_log_tweaks_mib = limits.log_tweaks_mib;
                g_log_coop_mib = limits.log_coop_mib;
                g_log_trace_mib = limits.log_trace_mib;
                g_log_conflict_mib = limits.log_conflict_mib;
                g_log_offroad_mib = limits.log_offroad_mib;
                g_log_steps_mib = limits.log_steps_mib;
                g_log_ruts_mib = limits.log_ruts_mib;
                g_log_soil_mib = limits.log_soil_mib;
            }
            hz_cfg_apply_constraints();
        } else {
            load_ini();
        }
        sr_bb_configure(g_physics_auto_capture ? (unsigned)g_auto_capture_count : 0u, (unsigned)g_manual_capture_count,
                        (unsigned)g_capture_cooldown_sec);
        sr_conflicts_event("incident_days", "retention", (unsigned)g_incident_days);
        sr_log_set_limit(SR_LOG_CH_BOOT, g_log_boot_mib);
        sr_log_set_limit(SR_LOG_CH_HZ240, g_log_physics_mib);
        sr_log_set_limit(SR_LOG_CH_TWEAKS, g_log_tweaks_mib);
        sr_log_set_limit(SR_LOG_CH_COOP, g_log_coop_mib);
        sr_log_set_limit(SR_LOG_CH_TRACE, g_log_trace_mib);
        sr_log_set_limit(SR_LOG_CH_CONFLICT, g_log_conflict_mib);
        sr_log_set_limit(SR_LOG_CH_OFFROAD, g_log_offroad_mib);
        sr_log_set_limit(SR_LOG_CH_STEPS, g_log_steps_mib);
        sr_log_set_limit(SR_LOG_CH_RUTS, g_log_ruts_mib);
        sr_log_set_limit(SR_LOG_CH_SOIL, g_log_soil_mib);
        if (sr_log_is_ready() && !sr_history_trim(sr_live_layout.logs, (uint64_t)g_history_limit_mib * 1024u * 1024u, 1,
                                                  (unsigned)g_history_sessions)) {
            sr_conflicts_event("history_protected", "limit_or_access", (unsigned)g_history_limit_mib);
            sr_log_push_ts(SR_LOG_CH_BOOT, 0, "[WRN][LOG] history limit or ownership check requires attention");
        }
        log_open();
    }
    if (sr_defaults_mode) {
        hz_cfg_apply_disable_mask(sr_defaults_disable_mask);
        hz_cfg_apply_constraints();
    }
    g_ice_terrain_restore = sr_terrain_setting(g_ice_terrain_restore);
    ice_solo = ice50_armed = g_ice_terrain_restore;
    ice_load_test = g_ice_load_assist;
    ice_ground_enabled = g_ice_ground_assist;
    if (!host->offline_test) log_startup_info(host->base, host->img);
    return SR_MOD_OK;
}

static int hz_mod_scan(const SrEngineHost *host)
{
    unsigned char *base = host->base;
    unsigned int img = host->img;
    char line[1600];
    char *p;
    unsigned int i, g;
    int already = 1;

    s_hz.base = base;
    if (!img) {
        log_line("ABORT: could not read the PE image size after waiting; no bytes written.");
        return SR_MOD_ERR;
    }

    if (!find_core(base, img, &s_hz.L, line, sizeof(line))) {
        log_line(line);
        log_line("no bytes written. Close the game and check the exe version.");
        return SR_MOD_ERR;
    }

    if (!host->offline_test && ice50_bind(host->base, host->img)) {
        if (ice50_armed) log_line("[Ice50] terrain restore enabled");
    } else if (ice50_armed) {
        log_line("[Ice50] passive: native dependency mismatch or offline");
    }
    g_trace_lines = 0;
    g_240_trace_lock = 0;
    g_winch_win_lock = 0;
    memset(g_winch_win, 0, sizeof(g_winch_win));
    memset(g_240_trace_slots, 0, sizeof(g_240_trace_slots));

    for (i = 0; i < S_COUNT; i++) {
        if (i == S_P4) continue;
        if (s_hz.L.s[i].state != ST_NEW) {
            already = 0;
            break;
        }
    }
    if (already) {
        log_line("exe already contains all core 240Hz patches; nothing to do.");
        log_line("(use a pristine exe if you want the per-feature INI switches)");
        return SR_MOD_DISABLED;
    }

    {
        int olds = 0, news = 0;
        for (i = 0; i < S_COUNT; i++) {
            if (i == S_P4) continue;
            if (s_hz.L.s[i].state == ST_NEW)
                news++;
            else if (s_hz.L.s[i].state == ST_OLD)
                olds++;
        }
        if (olds && news) {
            log_line("ABORT: exe is partially patched (mixed old/new sites); no bytes written.");
            return SR_MOD_ERR;
        }
    }

    if (!find_p4(base, &s_hz.L, line)) {
        log_line(line);
        log_line("no bytes written. This build may already be patched or unsupported.");
        return SR_MOD_ERR;
    }

    for (g = 0; g < G_COUNT; g++) {
        int old_n = 0, new_n = 0, bad_n = 0;
        for (i = 0; i < S_COUNT; i++) {
            if ((unsigned int)g_sites[i].group != g) continue;
            if (s_hz.L.s[i].state == ST_OLD)
                old_n++;
            else if (s_hz.L.s[i].state == ST_NEW)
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
            return SR_MOD_ERR;
        }
        if (old_n && new_n) {
            p = line;
            p = ps(p, "ABORT: group ");
            p = ps(p, g_group_ini[g]);
            p = ps(p, " is partially patched");
            *p = 0;
            log_line(line);
            return SR_MOD_ERR;
        }
    }

    for (i = 0; i < S_COUNT; i++) {
        if (!s_hz.L.s[i].found) continue;
        p = line;
        p = ps(p, "site ");
        p = ps(p, g_sites[i].name);
        p = ps(p, " @ RVA 0x");
        p = px(p, (unsigned int)(s_hz.L.s[i].site - base), 8);
        p = ps(p, s_hz.L.s[i].state == ST_OLD ? "  (pristine)" : "  (patched)");
        log_write(line, (unsigned int)(p - line));
    }

    return SR_MOD_OK;
}

static int hz_mod_prepare(const SrEngineHost *host)
{
    CaveSet C;
    char line[256], *p;

    if (!alloc_hz_mem(host->base, &s_hz.L, &s_hz.mem)) {
        log_line("ABORT: could not allocate W^X memory within +/-2GB of the game; no bytes written.");
        return SR_MOD_ERR;
    }
    s_hz.mem_valid = 1;

    fill_shared_consts(&s_hz.mem);
    if (!g_enabled) {
        if (!protect_hz_code_rx(&s_hz.mem)) {
            log_line("ABORT: VirtualProtect(RX) failed; no bytes written.");
            return SR_MOD_ERR;
        }
        sr_log_register_cave_range("240Hz_cave", (uintptr_t)s_hz.mem.code, (size_t)s_hz.mem.code_cap);
        memset(&s_hz.txn, 0, sizeof(s_hz.txn));
        return SR_MOD_OK;
    }
    if (!emit_all_caves(&s_hz.mem, &s_hz.L, &C, &s_hz.cave_used)) {
        log_line("ABORT: code cave layout overflow (rel8 or >code_cap); no bytes written.");
        return SR_MOD_ERR;
    }
    if (!protect_hz_code_rx(&s_hz.mem)) {
        log_line("ABORT: VirtualProtect(RX) failed; no bytes written.");
        return SR_MOD_ERR;
    }
    sr_log_register_cave_range("240Hz_cave", (uintptr_t)s_hz.mem.code, (size_t)s_hz.mem.code_cap);

    p = line;
    p = ps(p, "cave: used=");
    p = pu(p, s_hz.cave_used);
    p = ps(p, "/");
    p = pu(p, (unsigned int)s_hz.mem.code_cap);
    p = ps(p, " bytes code_base=0x");
    p = px(p, (unsigned int)((uintptr_t)s_hz.mem.code >> 32), 8);
    p = px(p, (unsigned int)(uintptr_t)s_hz.mem.code, 8);
    p = ps(p, " (W^X code=RX consts=RW state=RW)");
    log_write(line, (unsigned int)(p - line));

    if (!g_on[G_CORE]) {
        log_line("note: Core=0 (vanilla 60Hz); skipping all 240Hz-only normalization groups.");
    }

    if (!patch_txn_prepare(&s_hz.L, &s_hz.mem, &C, &s_hz.txn)) {
        log_line("ABORT: patch transaction prepare failed; no bytes written.");
        return SR_MOD_ERR;
    }

    return SR_MOD_OK;
}

/* The wheel callback lives in Tweaks and outlasts a 240Hz A/B toggle. */
static void publish_ice_contact(int active)
{
    int ready = active && !s_hz.ab_bypassed && g_enabled && g_on[G_CORE] && (ice_load_test || ice_ground_enabled);
    __atomic_store_n(&g_ice_load, ready ? (uintptr_t)ice_load_contact : 0, __ATOMIC_RELEASE);
}

static void publish_ice_runtime_hooks(int active)
{
    int on = active && !s_hz.ab_bypassed && g_enabled && ice_solo;
    if (on && (!ice50_armed || g_ice_bearing || g_ice_refreeze)) {
        __atomic_store_n(&g_ice_soil, (uintptr_t)ice_soil, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ice_drive_support, (uintptr_t)ice_drive_support, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ice_support, (uintptr_t)ice_support, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ice_probe, (uintptr_t)ice_probe, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ice_publish, (uintptr_t)ice_publish, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(&g_ice_soil, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ice_drive_support, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ice_support, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ice_probe, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ice_publish, 0, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&g_ice_contact_cb, (on && !ice50_armed) ? (uintptr_t)ice_contact : 0, __ATOMIC_RELEASE);
}

static void hz_sync_log_and_bb_limits(void)
{
    sr_bb_configure(g_physics_auto_capture ? (unsigned)g_auto_capture_count : 0u, (unsigned)g_manual_capture_count,
                    (unsigned)g_capture_cooldown_sec);
    sr_log_set_limit(SR_LOG_CH_BOOT, g_log_boot_mib);
    sr_log_set_limit(SR_LOG_CH_HZ240, g_log_physics_mib);
    sr_log_set_limit(SR_LOG_CH_TWEAKS, g_log_tweaks_mib);
    sr_log_set_limit(SR_LOG_CH_COOP, g_log_coop_mib);
    sr_log_set_limit(SR_LOG_CH_TRACE, g_log_trace_mib);
    sr_log_set_limit(SR_LOG_CH_CONFLICT, g_log_conflict_mib);
    sr_log_set_limit(SR_LOG_CH_OFFROAD, g_log_offroad_mib);
    sr_log_set_limit(SR_LOG_CH_STEPS, g_log_steps_mib);
    sr_log_set_limit(SR_LOG_CH_RUTS, g_log_ruts_mib);
    sr_log_set_limit(SR_LOG_CH_SOIL, g_log_soil_mib);
}

static int hz_mod_commit(const SrEngineHost *host)
{
    char line[256], *p;
    int freeze = host->offline_test ? 0 : 1;

    if (!g_enabled) {
        if (!host->offline_test) s_hz.boot_ms = GetTickCount64();
        publish_ice_contact(0);
        publish_ice_runtime_hooks(0);
        capture_topology(&s_hz.cur_topo);
        log_line("result: standby (Enabled=0, hot-reload ready)");
        sr_log_flush_buffers();
        return SR_MOD_OK;
    }

    if (!patch_txn_commit(host->base, &s_hz.L, &s_hz.txn, freeze)) {
        return SR_MOD_ERR;
    }

    if (!host->offline_test) {
        s_hz.boot_ms = GetTickCount64();
    }

    if (ice_load_test || ice_ground_enabled) {
        publish_ice_contact(1);
        if (ice_load_test) log_line("[IceLoad] armed");
        if (ice_ground_enabled) log_line("[IceGround] armed");
    }
    publish_ice_runtime_hooks(1);
    capture_topology(&s_hz.cur_topo);

    p = line;
    p = ps(p, "result: applied=");
    p = pu(p, s_hz.txn.applied);
    p = ps(p, " skipped=");
    p = pu(p, s_hz.txn.skipped);
    p = ps(p, " failed=");
    p = pu(p, s_hz.txn.failed);
    if (host->timedout) p = ps(p, " (timeout)");
    log_write(line, (unsigned int)(p - line));
    if (s_hz.txn.failed) log_line("some patches failed; see [FAIL] lines above");
    if (g_hot_reload || g_hotkeys) {
        log_line("[HotReload] managed by SR_Engine watcher (Ctrl+F9=reload, Ctrl+F10=A/B)");
    }
    sr_log_flush_buffers();
    return SR_MOD_OK;
}

static unsigned int hz_mod_export_ranges(SrPatchRange *out, unsigned int cap)
{
    unsigned int i, n = 0u;
    if (!out || !cap) return 0u;
    for (i = 0u; i < s_hz.txn.count && n < cap; i++) {
        const SrPatchRecord *r = &s_hz.txn.recs[i];
        out[n].start = (uintptr_t)r->addr;
        out[n].len = r->len;
        out[n].mod_name = "240Hz";
        out[n].site_id = r->site_idx;
        n++;
    }
    return n;
}

/* Ctrl+F12 belongs to the engine. A disabled physics module has no watcher.
 * Read a private candidate only on a key edge, never publish physics settings here. */
int sr_manual_snapshot_enabled(void)
{
    if (!g_enabled && g_ini_path[0]) {
        DWORD n = 0;
        int missing = 0;
        char *buf = sr_ini_read_snapshot(g_ini_path, &n, 1, &missing);
        if (buf) {
            HzCfg candidate = g_hz_cfg_defaults;
            hz_parse_ctx ctx = { &candidate, 0, 0, 1 };
            sr_parse_ini_ctx(buf, n, 1, hz_apply_key, &ctx);
            HeapFree(GetProcessHeap(), 0, buf);
            if (ctx.valid && !ctx.invalid_enabled) return candidate.manual_snapshot_hotkey;
        }
    }
    return g_manual_snapshot_hotkey;
}

static int hz_mod_get_watch_info(SrWatchInfo *out)
{
    if (!out) return 0;
    out->ini_dir = g_ini_dir;
    out->ini_path = g_ini_path;
    out->ini_name = g_ini_name;
    out->watch_file = g_hot_reload;
    out->beep_on_ok = g_hotkey_beep;
    out->log_on = g_log_on ? 1 : 0;
    sr_bind_hotkeys(g_hotkeys, g_reload_hotkey, g_toggle_hotkey, VK_F10, &out->reload_vk, &out->toggle_vk);
    return 1;
}

static int hz_mod_on_reload(const SrEngineHost *host)
{
    int freeze = host->offline_test ? 0 : 1;
    int prev_ice50 = ice50_armed;
    if (!host->offline_test) {
        if (sr_defaults_mode) {
            /* Keep personal per-file log limits across rescue hot-reloads. */
            int keep_boot = g_log_boot_mib, keep_phys = g_log_physics_mib, keep_twk = g_log_tweaks_mib;
            int keep_coop = g_log_coop_mib, keep_trace = g_log_trace_mib, keep_conf = g_log_conflict_mib;
            int keep_off = g_log_offroad_mib, keep_steps = g_log_steps_mib, keep_ruts = g_log_ruts_mib;
            int keep_soil = g_log_soil_mib;
            if (sr_defaults_mode == SR_NORMAL && sr_trial[0].bytes) {
                if (!hz_parse_hot_ini(sr_trial[0].bytes, sr_trial[0].count)) return 0;
            } else {
                hz_cfg_reset_hot_defaults();
            }
            g_log_boot_mib = keep_boot;
            g_log_physics_mib = keep_phys;
            g_log_tweaks_mib = keep_twk;
            g_log_coop_mib = keep_coop;
            g_log_trace_mib = keep_trace;
            g_log_conflict_mib = keep_conf;
            g_log_offroad_mib = keep_off;
            g_log_steps_mib = keep_steps;
            g_log_ruts_mib = keep_ruts;
            g_log_soil_mib = keep_soil;
            hz_cfg_apply_disable_mask(sr_defaults_disable_mask);
            hz_cfg_apply_constraints();
        } else if (!load_ini_ex(1)) {
            return 0;
        }
        hz_sync_log_and_bb_limits();
    }
    g_ice_terrain_restore = sr_terrain_setting(g_ice_terrain_restore);
    ice_solo = ice50_armed = g_ice_terrain_restore;
    ice_load_test = g_ice_load_assist;
    ice_ground_enabled = g_ice_ground_assist;
    publish_ice_contact(0);
    publish_ice_runtime_hooks(0);
    int ok = hot_apply_config(host->base, &s_hz.L, &s_hz.mem, &s_hz.txn, &s_hz.cur_topo, &s_hz.ab_bypassed,
                              &s_hz.dirty_bypass, freeze) != HR_FAIL;
    if (ok && prev_ice50 && (!g_enabled || !ice50_armed)) ice50_clear();
    publish_ice_contact(ok);
    publish_ice_runtime_hooks(ok);
    return ok;
}

static int hz_mod_on_toggle(const SrEngineHost *host, DWORD *out_beep_hz)
{
    int freeze = host->offline_test ? 0 : 1;
    publish_ice_contact(0);
    publish_ice_runtime_hooks(0);
    int ok = hot_toggle_ab(host->base, &s_hz.L, &s_hz.mem, &s_hz.txn, &s_hz.cur_topo, &s_hz.ab_bypassed,
                           &s_hz.dirty_bypass, freeze);
    publish_ice_contact(ok);
    publish_ice_runtime_hooks(ok);
    if (ok && out_beep_hz) {
        *out_beep_hz = s_hz.ab_bypassed ? 440u : 880u;
    }
    return ok;
}

static void hz_mod_on_flush_log(void)
{
    sr_log_flush_buffers();
}

static int hz_mod_unpatch(const SrEngineHost *host)
{
    publish_ice_contact(0);
    publish_ice_runtime_hooks(0);
    int freeze = host->offline_test ? 0 : 1;
    if (s_hz.txn.applied > 0u) {
        return patch_txn_unpatch(&s_hz.txn, s_hz.mem_valid ? &s_hz.mem : NULL, freeze);
    }
    return 1;
}

static void hz_mod_on_tick(const SrEngineHost *host, ULONGLONG now_ms)
{
    uint32_t ps_val;
    uint64_t sig;
    if (!host || host->offline_test || s_hz.txn.applied == 0u) return;
    if (s_hz.last_hit_ms == 0ULL) {
        if (now_ms < s_hz.boot_ms + 30000ULL) return;
    } else if (now_ms < s_hz.last_hit_ms + 60000ULL) {
        return;
    }
    s_hz.last_hit_ms = now_ms;
    ps_val = (s_hz.mem_valid && s_hz.mem.state) ? __atomic_load_n(&s_hz.mem.state->phys_step, __ATOMIC_RELAXED) : 0u;
    sig = (uint64_t)ps_val + hz_total_hook_hits();
    if (sig > 0ULL && sig != s_hz.last_hit_sig) {
        s_hz.last_hit_sig = sig;
        hz_log_hook_hits_summary("periodic", ps_val);
        sr_log_flush_buffers();
    }
}

static void hz_mod_on_snapshot(const SrEngineHost *host, uint32_t corr_id, const WCHAR *anomalies_dir)
{
    uint32_t ps_val;
    (void)corr_id;
    (void)anomalies_dir;
    if (host && host->offline_test) return;
    ps_val = (s_hz.mem_valid && s_hz.mem.state) ? __atomic_load_n(&s_hz.mem.state->phys_step, __ATOMIC_RELAXED) : 0u;
    hz_log_hook_hits_summary("snapshot", ps_val);
    sr_log_flush_buffers();
}

static void hz_mod_shutdown(const SrEngineHost *host)
{
    __atomic_store_n(&g_ice_soil, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ice_drive_support, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ice_load, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ice_support, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ice_probe, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ice_publish, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ice_contact_cb, 0, __ATOMIC_RELEASE);
    int freeze = host->offline_test ? 0 : 1;
    int was_active = s_hz.txn.applied > 0u;
    uint32_t ps_val =
        (s_hz.mem_valid && s_hz.mem.state) ? __atomic_load_n(&s_hz.mem.state->phys_step, __ATOMIC_RELAXED) : 0u;
    if (s_hz.txn.applied > 0u) {
        if (patch_txn_unpatch(&s_hz.txn, s_hz.mem_valid ? &s_hz.mem : NULL, freeze)) {
            ice50_clear();
            mud_shutdown();
        }
    }
    if (s_hz.txn.applied) {
        log_line("ABORT: unconfirmed patches remain, retaining module memory.");
        return;
    }
    if (!host->offline_test && was_active) {
        hz_log_hook_hits_summary("shutdown", ps_val);
        sr_log_flush_buffers();
    }
    sr_log_unregister_cave_range("240Hz_cave");
    g_phys_step_ptr = NULL;
    if (s_hz.mem_valid) {
        free_hz_mem(&s_hz.mem);
        s_hz.mem_valid = 0;
    }
    log_close();
}

#ifdef SR_ENGINE_TEST_HOOKS
int hz_test_terrain(void)
{
    return g_ice_terrain_restore || ice_solo || ice50_armed;
}

void hz_test_mask_probe(int *enabled, int *drive, int *core, int *ice_load, int *winch)
{
    if (enabled) *enabled = g_enabled;
    if (drive) *drive = g_on[G_DRIVE];
    if (core) *core = g_on[G_CORE];
    if (ice_load) *ice_load = g_ice_load_assist;
    if (winch) *winch = g_on[G_WINCH];
}

void hz_test_tweak_const(float water_drag)
{
    g_water_drag = water_drag;
}

void hz_test_toggle_topology_group(int on)
{
    g_on[G_CAMERA] = on ? 1 : 0;
}

float hz_test_get_water_vec0(void)
{
    return (s_hz.mem_valid && s_hz.mem.consts) ? s_hz.mem.consts->water_vec[0] : -1.0f;
}
#endif

static int hz_mod_active(void)
{
    return !s_hz.ab_bypassed && s_hz.txn.applied > 0u;
}

const SrModule g_mod_hz240 = { "240Hz",
                               10,
                               hz_mod_init_config,
                               hz_mod_scan,
                               hz_mod_prepare,
                               hz_mod_commit,
                               hz_mod_export_ranges,
                               hz_mod_get_watch_info,
                               hz_mod_on_reload,
                               hz_mod_on_toggle,
                               hz_mod_on_flush_log,
                               hz_mod_unpatch,
                               hz_mod_shutdown,
                               hz_mod_on_tick,
                               hz_mod_on_snapshot,
                               NULL,
                               hz_mod_active,
                               NULL };

unsigned sr_ice_state(void)
{
    return !!g_ice_terrain_restore;
}
