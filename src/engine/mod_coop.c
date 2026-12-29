/*
 * mod_coop.c — SR_Coop Multiplayer Module adapter for SR_Engine
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "../coop/coop_internal.h"
#include "sr_log.h"
#include "sr_history.h"
#include "sr_engine.h"
#include "../sr_core/sr_ini_location.h"

typedef struct {
    Locate L;
    LocateDiag LD;
    CoopMem mem;
    SrPatchTxn txn;
    SrPatchRecord recs[COOP_TXN_CAP];
    SrPatchTxn diag_txn;
    SrPatchRecord diag_recs[COOP_DIAG_TXN_CAP];
    CoopTopology cur_topo;
    int ab_bypassed;
    int dirty_bypass;
    int mem_valid;
    unsigned int cave_used;
    uint16_t peer_known_bits;
} CoopModState;

static CoopModState s_coop;

/* Publish only installed coverage. The physics thread must never walk a reloading transaction. */
extern volatile LONG g_ice_peer_seen;
extern volatile LONG g_terrain_role_known;
static volatile LONG peer_watch;

int sr_engine_local_trial_allowed(void)
{
    return __atomic_load_n(&peer_watch, __ATOMIC_ACQUIRE) && !__atomic_load_n(&g_ice_peer_seen, __ATOMIC_ACQUIRE) &&
           sr_coop_diag_network_quiet();
}
static int allow_terrain(void)
{
    if (sr_defaults_mode) return 0;
    if (sr_engine_local_trial_allowed()) return 1;
    unsigned need = COOP_MOD_BIT_SR_COOP | COOP_MOD_BIT_COOPDIAG;
    return __atomic_load_n(&peer_watch, __ATOMIC_ACQUIRE) && __atomic_load_n(&g_terrain_role_known, __ATOMIC_ACQUIRE) &&
           (sr_coop_diag_get_mods_mask() & need) == need;
}

int sr_engine_ice_allowed(void)
{
    return allow_terrain();
}

int sr_engine_terrain_trial_allowed(void)
{
    return allow_terrain();
}

static void coop_clear_peer_watch(void)
{
    InterlockedExchange(&peer_watch, 0);
    InterlockedExchange(&g_terrain_role_known, 0);
}

static void publish_peer_watch(void)
{
    int ready = 0;
    for (unsigned i = 0; i < s_coop.diag_txn.count; i++) {
        const SrPatchRecord *r = &s_coop.diag_txn.recs[i];
        if (r->site_idx == DP_VT_MESH_REG_PEER && r->applied) ready = 1;
    }
    if (!ready) InterlockedExchange(&g_terrain_role_known, 0);
    InterlockedExchange(&peer_watch, ready);
}

static void coop_mod_diag_log(const char *msg)
{
    if (g_log_on && msg) sr_log_push_ts(SR_LOG_CH_COOP, 0, msg);
}

static void coop_engine_log_sink(int add_ts, const char *s, unsigned int n)
{
    if (!s || !n) return;
    if (add_ts)
        sr_log_push_ts(SR_LOG_CH_COOP, 0, s);
    else
        sr_log_push(SR_LOG_CH_COOP, 0, s, n);
}

static int coop_mod_init_config(const SrEngineHost *host)
{
    if (s_coop.txn.applied || s_coop.diag_txn.applied) return SR_MOD_ERR;
    memset(&s_coop, 0, sizeof(s_coop));
    coop_reset_runtime_state();
    g_coop_on_diag_unpatch = coop_clear_peer_watch;
    InterlockedExchange(&g_terrain_role_known, 0);

    if (host->offline_test) {
        CoopDiagSink sink = { NULL, NULL, NULL, NULL };
        CoopDiagRuntimeCfg dcfg;
        coop_set_log_sink(NULL);
        coop_cfg_reset_defaults();
        g_log_on = 0;
        g_enabled = 1;
        g_hot_reload = 1;
        g_hotkeys = 1;
        g_hotkey_beep = 0;
        if (sr_defaults_mode) {
            coop_cfg_apply_disable_mask(sr_defaults_disable_mask);
            coop_cfg_apply_constraints();
        }
        dcfg.diag_enabled = g_on[G_COOP_DIAG];
        dcfg.level = g_coop_diag_level;
        dcfg.mask = (unsigned int)g_coop_diag_mask;
        dcfg.summary_ms = (unsigned int)g_coop_diag_summary_ms;
        dcfg.auto_export = g_coop_diag_auto_export;
        sr_coop_diag_init(&sink, &dcfg);
        coop_sync_diag_cfg(1);
        return SR_MOD_OK;
    }

    coop_set_log_sink(coop_engine_log_sink);
    g_coop_self_mod = host->self_mod;
    if (sr_live_layout.version != 2) return SR_MOD_ERR;
    {
        if (!dir_of_module(NULL, g_coop_exe_dir, MAX_PATH)) return SR_MOD_ERR;
        (void)sr_select_ini(sr_live_layout.config, NULL, L"\\SR_Coop.ini", g_coop_ini_dir, g_coop_ini_path,
                            g_coop_ini_name);
    }
    (void)sr_engine_log_path("SR_Coop", g_coop_ini_path);
    if (sr_defaults_mode) {
        coop_cfg_reset_defaults();
        if (sr_defaults_mode == SR_NORMAL) coop_parse_ini(sr_trial[2].bytes, sr_trial[2].count);
        if (sr_rescue_detail) g_coop_diag_level = 3;
        coop_cfg_apply_constraints();
    } else {
        coop_load_ini();
    }
    if (sr_defaults_mode) {
        coop_cfg_apply_disable_mask(sr_defaults_disable_mask);
        coop_cfg_apply_constraints();
    }
    {
        CoopDiagSink sink = { coop_mod_diag_log, sr_log_flush_sync, sr_log_get_anomalies_dir, sr_history_note };
        CoopDiagRuntimeCfg dcfg;
        dcfg.diag_enabled = (g_enabled && g_on[G_COOP_DIAG]) ? 1 : 0;
        dcfg.level = g_coop_diag_level;
        dcfg.mask = (unsigned int)g_coop_diag_mask;
        dcfg.summary_ms = (unsigned int)g_coop_diag_summary_ms;
        dcfg.auto_export = g_coop_diag_auto_export;
        sr_coop_diag_init(&sink, &dcfg);
        coop_sync_diag_cfg(g_enabled ? 1 : 0);
        sr_log_register_crash_dumper("COOP_BLACKBOX", sr_coop_diag_dump_recent_to_handle);
    }

    coop_log_open();
    coop_log_startup_banner(host->base, host->img, 1);
    return SR_MOD_OK;
}

static int coop_mod_scan(const SrEngineHost *host)
{
    unsigned char *base = host->base;
    unsigned int img = host->img;
    unsigned int i, g;
    char line[1024], *p;
    int already = 1;

    if (!img) {
        coop_log_line("ABORT: could not read the PE image size after waiting; no bytes written.");
        return SR_MOD_ERR;
    }

    if (!coop_find_core(base, img, &s_coop.L, line, sizeof(line))) {
        coop_log_line(line);
        coop_log_line("no bytes written. Close the game and check the exe version.");
        return SR_MOD_ERR;
    }

    find_diag_probes(base, img, &s_coop.LD);

    if (!host->offline_test) {
        locate_redstone_cvars(base, img);
        if (g_log_on) {
            log_redstone_cvars("RedstoneInit");
            log_diag_probe_status(base, &s_coop.LD);
        }
    }

    for (i = 0; i < S_COUNT; i++) {
        if (s_coop.L.s[i].state != ST_NEW) {
            already = 0;
            break;
        }
    }
    if (already) {
        coop_log_line("exe already contains all SR_Coop patches; nothing to do.");
        return SR_MOD_DISABLED;
    }

    {
        int olds = 0, news = 0;
        for (i = 0; i < S_COUNT; i++) {
            if (s_coop.L.s[i].state == ST_NEW)
                news++;
            else if (s_coop.L.s[i].state == ST_OLD)
                olds++;
        }
        if (olds && news) {
            coop_log_line("ABORT: exe is partially patched (mixed old/new sites); no bytes written.");
            return SR_MOD_ERR;
        }
    }

    for (g = 0; g < G_COUNT; g++) {
        int old_n = 0, new_n = 0, bad_n = 0;
        for (i = 0; i < S_COUNT; i++) {
            if ((unsigned int)g_coop_sites[i].group != g) continue;
            if (s_coop.L.s[i].state == ST_OLD)
                old_n++;
            else if (s_coop.L.s[i].state == ST_NEW)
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
            return SR_MOD_ERR;
        }
        if (old_n && new_n) {
            p = line;
            p = ps(p, "ABORT: group ");
            p = ps(p, g_group_ini[g]);
            p = ps(p, " is partially patched");
            *p = 0;
            coop_log_line(line);
            return SR_MOD_ERR;
        }
    }

    for (i = 0; i < S_COUNT; i++) {
        if (!s_coop.L.s[i].found) continue;
        p = line;
        p = ps(p, "site ");
        p = ps(p, g_coop_sites[i].name);
        p = ps(p, " @ RVA 0x");
        p = px(p, (unsigned int)(s_coop.L.s[i].site - base), 8);
        p = ps(p, s_coop.L.s[i].state == ST_OLD ? "  (pristine)" : "  (patched)");
        coop_log_write(line, (unsigned int)(p - line));
    }

    return SR_MOD_OK;
}

static int coop_mod_prepare(const SrEngineHost *host)
{
    CoopCaveSet C;
    CoopDiagCaveSet DC;
    char line[512];

    if (!coop_alloc_wx(host->base, &s_coop.L, &s_coop.mem)) {
        coop_log_line("ABORT: could not allocate W^X memory within +/-2GB of the game; no bytes written.");
        return SR_MOD_ERR;
    }
    s_coop.mem_valid = 1;

    coop_fill_consts(&s_coop.mem);

    if (!g_enabled) {
        if (!sr_wx_protect_code_rx(&s_coop.mem)) {
            coop_log_line("ABORT: VirtualProtect(PAGE_EXECUTE_READ) failed on code page; no bytes written.");
            return SR_MOD_ERR;
        }
        sr_log_register_cave_range("SR_Coop_cave", (uintptr_t)s_coop.mem.code, COOP_CODE_PAGE_SIZE);
        sr_txn_init(&s_coop.txn, s_coop.recs, COOP_TXN_CAP);
        sr_txn_init(&s_coop.diag_txn, s_coop.diag_recs, COOP_DIAG_TXN_CAP);
        return SR_MOD_OK;
    }

    if (!coop_emit_all_caves_ex(&s_coop.L, &s_coop.LD, &s_coop.mem, &C, &DC, &s_coop.cave_used, line, sizeof(line))) {
        coop_log_line(line);
        return SR_MOD_ERR;
    }

    if (!sr_wx_protect_code_rx(&s_coop.mem)) {
        coop_log_line("ABORT: VirtualProtect(PAGE_EXECUTE_READ) failed on code page; no bytes written.");
        return SR_MOD_ERR;
    }
    sr_log_register_cave_range("SR_Coop_cave", (uintptr_t)s_coop.mem.code, COOP_CODE_PAGE_SIZE);

    if (!coop_txn_prepare(&s_coop.L, &s_coop.mem, &C, &s_coop.txn, s_coop.recs, COOP_TXN_CAP)) {
        coop_log_line("ABORT: txn prepare failed.");
        return SR_MOD_ERR;
    }

    if (!coop_diag_txn_prepare(&s_coop.LD, &DC, &s_coop.diag_txn, s_coop.diag_recs, COOP_DIAG_TXN_CAP)) {
        coop_log_line("WARN: coop_diag txn prepare failed (fixes unaffected).");
        sr_txn_init(&s_coop.diag_txn, s_coop.diag_recs, COOP_DIAG_TXN_CAP);
    }

    return SR_MOD_OK;
}

static int coop_mod_commit(const SrEngineHost *host)
{
    char line[256], *p;
    int freeze = host->offline_test ? 0 : 1;

    if (!g_enabled) {
        publish_peer_watch();
        coop_capture_topology(&s_coop.cur_topo);
        coop_sync_diag_cfg(0);
        coop_log_line("result: standby (Enabled=0, hot-reload ready)");
        sr_log_flush_buffers();
        return SR_MOD_OK;
    }

    if (!coop_txn_commit(&s_coop.txn, freeze)) {
        coop_log_line("ABORT: transactional commit failed.");
        return SR_MOD_ERR;
    }

    if (g_on[G_COOP_DIAG] && s_coop.diag_txn.count > 0u) {
        if (!coop_txn_commit_labeled(&s_coop.diag_txn, freeze, 1)) {
            coop_log_line("WARN: coop_diag txn commit failed (fixes remain active).");
        }
    }

    publish_peer_watch();
    coop_capture_topology(&s_coop.cur_topo);
    {
        int rs_chg = coop_apply_redstone_overrides(1);
        coop_sync_diag_cfg(1);
        if (!host->offline_test && rs_chg && g_log_on) {
            log_redstone_cvars("RedstoneApplied");
        }
    }

    p = line;
    p = ps(p, "result: applied=");
    p = pu(p, s_coop.txn.applied);
    p = ps(p, " skipped=");
    p = pu(p, s_coop.txn.skipped);
    p = ps(p, " failed=");
    p = pu(p, s_coop.txn.failed);
    p = ps(p, " diag_probes=");
    p = pu(p, s_coop.diag_txn.applied);
    p = ps(p, " cave=");
    p = pu(p, s_coop.cave_used);
    p = ps(p, "/");
    p = pu(p, COOP_CODE_PAGE_SIZE);
    p = ps(p, "B code_base=0x");
    p = px(p, (unsigned int)((uintptr_t)s_coop.mem.code >> 32), 8);
    p = px(p, (unsigned int)(uintptr_t)s_coop.mem.code, 8);
    p = ps(p, " (W^X ok)");
    if (host->timedout) p = ps(p, " (timeout)");
    coop_log_write(line, (unsigned int)(p - line));
    if (g_hot_reload || g_hotkeys) {
        coop_log_line("[HotReload] managed by SR_Engine watcher (Ctrl+F9=reload, Ctrl+F8=A/B)");
    }
    sr_log_flush_buffers();
    return SR_MOD_OK;
}

static unsigned int coop_mod_export_ranges(SrPatchRange *out, unsigned int cap)
{
    unsigned int i, n = 0u;
    if (!out || !cap) return 0u;
    for (i = 0u; i < s_coop.txn.count && n < cap; i++) {
        const SrPatchRecord *r = &s_coop.txn.recs[i];
        out[n].start = (uintptr_t)r->addr;
        out[n].len = r->len;
        out[n].mod_name = "SR_Coop";
        out[n].site_id = r->site_idx;
        n++;
    }
    for (i = 0u; i < s_coop.diag_txn.count && n < cap; i++) {
        const SrPatchRecord *r = &s_coop.diag_txn.recs[i];
        out[n].start = (uintptr_t)r->addr;
        out[n].len = r->len;
        out[n].mod_name = "SR_Coop";
        out[n].site_id = 100 + r->site_idx;
        n++;
    }
    return n;
}

static int coop_mod_get_watch_info(SrWatchInfo *out)
{
    if (!out) return 0;
    out->ini_dir = g_coop_ini_dir;
    out->ini_path = g_coop_ini_path;
    out->ini_name = g_coop_ini_name;
    out->watch_file = g_hot_reload;
    out->beep_on_ok = g_hotkey_beep;
    out->log_on = g_log_on ? 1 : 0;
    sr_bind_hotkeys(g_hotkeys, g_reload_hotkey, g_toggle_hotkey, VK_F8, &out->reload_vk, &out->toggle_vk);
    return 1;
}

static int coop_mod_on_reload(const SrEngineHost *host)
{
    int freeze = host->offline_test ? 0 : 1;
    if (!host->offline_test) {
        if (sr_defaults_mode) {
            if (sr_defaults_mode == SR_NORMAL && sr_trial[2].bytes) {
                if (!coop_parse_hot_ini(sr_trial[2].bytes, sr_trial[2].count)) return 0;
            } else {
                coop_cfg_reset_hot_defaults();
            }
            if (sr_rescue_detail) g_coop_diag_level = 3;
            coop_cfg_apply_disable_mask(sr_defaults_disable_mask);
            coop_cfg_apply_constraints();
        } else if (!coop_reload_ini()) {
            return 0;
        }
    }
    int ok = coop_hot_apply_config_ex(&s_coop.L, &s_coop.LD, &s_coop.mem, &s_coop.txn, s_coop.recs, COOP_TXN_CAP,
                                      &s_coop.diag_txn, s_coop.diag_recs, COOP_DIAG_TXN_CAP, &s_coop.cur_topo,
                                      &s_coop.ab_bypassed, &s_coop.dirty_bypass, freeze) != COOP_HR_FAIL;
    if (ok) publish_peer_watch();
    return ok;
}

static int coop_mod_on_toggle(const SrEngineHost *host, DWORD *out_beep_hz)
{
    int freeze = host->offline_test ? 0 : 1;
    int ok = coop_hot_toggle_ab_ex(&s_coop.L, &s_coop.LD, &s_coop.mem, &s_coop.txn, s_coop.recs, COOP_TXN_CAP,
                                   &s_coop.diag_txn, s_coop.diag_recs, COOP_DIAG_TXN_CAP, &s_coop.cur_topo,
                                   &s_coop.ab_bypassed, &s_coop.dirty_bypass, freeze);
    if (ok) publish_peer_watch();
    if (ok && out_beep_hz) {
        *out_beep_hz = s_coop.ab_bypassed ? 440u : 880u;
    }
    return ok;
}

static void coop_mod_on_flush_log(void)
{
    sr_log_flush_buffers();
}

static int coop_mod_unpatch(const SrEngineHost *host)
{
    InterlockedExchange(&peer_watch, 0);
    InterlockedExchange(&g_terrain_role_known, 0);
    int freeze = host->offline_test ? 0 : 1;
    int ok = 1;
    if (s_coop.diag_txn.applied > 0u) {
        ok &= coop_txn_unpatch(&s_coop.diag_txn, s_coop.mem_valid ? &s_coop.mem : NULL, freeze);
    }
    if (s_coop.txn.applied > 0u) {
        ok &= coop_txn_unpatch(&s_coop.txn, s_coop.mem_valid ? &s_coop.mem : NULL, freeze);
    }
    coop_apply_redstone_overrides(0);
    return ok;
}

static void coop_mod_shutdown(const SrEngineHost *host)
{
    if (!coop_mod_unpatch(host)) {
        coop_log_line("ABORT: unconfirmed patches remain, retaining Coop memory.");
        return;
    }
    sr_log_unregister_crash_dumper("COOP_BLACKBOX");
    sr_log_unregister_cave_range("SR_Coop_cave");
    if (s_coop.mem_valid) {
        __atomic_store_n(&g_coop_inflight_ptr, NULL, __ATOMIC_RELEASE);
        sr_wx_free(&s_coop.mem);
        s_coop.mem_valid = 0;
    }
    sr_coop_diag_shutdown();
    coop_reset_runtime_state();
    coop_log_close();
}

static void coop_mod_on_tick(const SrEngineHost *host, ULONGLONG now_ms)
{
    static ULONGLONG s_last_stat_ms = 0ULL;
    static ULONGLONG s_last_rs_chk_ms = 0ULL;
    uint32_t saved, rec2a, held2b, dedup3b;
    (void)host;
    sr_coop_diag_tick(now_ms);
    if (!s_coop.ab_bypassed &&
        (s_last_rs_chk_ms == 0ULL || (now_ms >= s_last_rs_chk_ms && (now_ms - s_last_rs_chk_ms) >= 2000ULL))) {
        s_last_rs_chk_ms = now_ms;
        coop_recheck_redstone_overrides(1);
    }
    saved = __atomic_load_n(&g_coop_5b_saved, __ATOMIC_RELAXED);
    if (saved != g_coop_5b_saved_logged) {
        char buf[96], *p = buf;
        g_coop_5b_saved_logged = saved;
        p = ps(p, "[CoopNetFix] #5B NULL-slot host crash prevented (saved=");
        p = pu(p, saved);
        p = ps(p, ")");
        *p = 0;
        coop_log_line(buf);
    }
    if (g_event_log && (s_last_stat_ms == 0ULL || (now_ms >= s_last_stat_ms && (now_ms - s_last_stat_ms) >= 5000ULL))) {
        s_last_stat_ms = now_ms;
        rec2a = __atomic_load_n(&g_coop_2a_recovered, __ATOMIC_RELAXED);
        held2b = __atomic_load_n(&g_coop_2b_held, __ATOMIC_RELAXED);
        dedup3b = __atomic_load_n(&g_coop_3b_dedup, __ATOMIC_RELAXED);
        if (rec2a != g_coop_2a_recovered_logged || held2b != g_coop_2b_held_logged ||
            dedup3b != g_coop_3b_dedup_logged) {
            char buf[160], *p = buf;
            g_coop_2a_recovered_logged = rec2a;
            g_coop_2b_held_logged = held2b;
            g_coop_3b_dedup_logged = dedup3b;
            p = ps(p, "[CoopNetFix] stats: 2a_rec=");
            p = pu(p, rec2a);
            p = ps(p, " 2b_held=");
            p = pu(p, held2b);
            p = ps(p, " 3b_dedup=");
            p = pu(p, dedup3b);
            *p = 0;
            coop_log_line(buf);
        }
    }
}

static void coop_mod_on_snapshot(const SrEngineHost *host, uint32_t corr_id, const WCHAR *anomalies_dir)
{
    (void)host;
    sr_coop_diag_export_manual(corr_id, anomalies_dir);
}

static void coop_mod_on_peer_state_change(const SrEngineHost *host, const char *mod_name, int enabled)
{
    uint16_t bit = 0u;
    int is_sr_coop = 0;
    int was_known, was_on;
    (void)host;
    if (!mod_name) return;
    if (strcmp(mod_name, "SR_Coop") == 0) {
        bit = COOP_MOD_BIT_SR_COOP;
        is_sr_coop = 1;
    } else if (strcmp(mod_name, "240Hz") == 0) {
        bit = COOP_MOD_BIT_240HZ;
    } else if (strcmp(mod_name, "SR_Tweaks") == 0) {
        bit = COOP_MOD_BIT_SR_TWEAKS;
    } else if (strcmp(mod_name, "Cargo3x3_Safe") == 0) {
        bit = COOP_MOD_BIT_CARGO3X3;
    } else {
        return;
    }

    was_known = (s_coop.peer_known_bits & bit) ? 1 : 0;
    was_on = (sr_coop_diag_get_mods_mask() & bit) ? 1 : 0;
    s_coop.peer_known_bits |= bit;

    if (!is_sr_coop) {
        sr_coop_diag_set_mod_bit(bit, enabled ? 1 : 0);
    }
    if (!is_sr_coop && (!was_known || was_on != (enabled ? 1 : 0)) &&
        sr_coop_diag_should_record(COOP_DOM_SYS, COOP_SEV_INFO)) {
        char kv[64], *kp = kv;
        uint32_t pl[6] = {
            (uint32_t)bit, (uint32_t)(enabled ? 1 : 0), (uint32_t)sr_coop_diag_get_mods_mask(), 0u, 0u, 0u
        };
        kp = ps(kp, mod_name);
        kp = ps(kp, enabled ? "=ON" : "=OFF");
        *kp = 0;
        sr_coop_diag_emit(COOP_DOM_SYS, E_SYS_MOD_TOGGLE, COOP_SEV_INFO, 0u, 0u, (uint32_t)bit,
                          (uint32_t)(enabled ? 1 : 0), kv, COOP_PFMT_U32, pl);
    }
}

#ifdef SR_ENGINE_TEST_HOOKS
void coop_test_mask_probe(int *enabled, int *net, int *sync, int *diag)
{
    if (enabled) *enabled = g_enabled;
    if (net) *net = g_on[G_COOP_NET];
    if (sync) *sync = g_on[G_COOP_SYNC];
    if (diag) *diag = g_on[G_COOP_DIAG];
}

void coop_test_tweak_const(int send_rate_hz)
{
    g_coop_send_rate_hz = send_rate_hz;
}

void coop_test_toggle_topology_group(int on)
{
    g_on[G_COOP_SYNC] = on ? 1 : 0;
}

int coop_test_get_send_rate_hz(void)
{
    return g_coop_send_rate_hz;
}

int coop_test_get_interp_delay_ms(void)
{
    return g_coop_interp_delay_ms;
}

void coop_test_set_diag_keep_on_toggle(int keep)
{
    g_coop_diag_keep_on_toggle = keep ? 1 : 0;
}

unsigned int coop_test_get_diag_applied(void)
{
    return s_coop.diag_txn.applied;
}
#endif

static int coop_mod_active(void)
{
    return !s_coop.ab_bypassed && s_coop.txn.applied > 0u;
}

const SrModule g_mod_coop = { "SR_Coop",
                              30,
                              coop_mod_init_config,
                              coop_mod_scan,
                              coop_mod_prepare,
                              coop_mod_commit,
                              coop_mod_export_ranges,
                              coop_mod_get_watch_info,
                              coop_mod_on_reload,
                              coop_mod_on_toggle,
                              coop_mod_on_flush_log,
                              coop_mod_unpatch,
                              coop_mod_shutdown,
                              coop_mod_on_tick,
                              coop_mod_on_snapshot,
                              coop_mod_on_peer_state_change,
                              coop_mod_active };

unsigned sr_detail_state(void)
{
    return sr_rescue_detail && g_on[G_COOP_DIAG] && g_coop_diag_level == 3 && s_coop.diag_txn.applied ? 8u : 0u;
}
