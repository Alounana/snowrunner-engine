/*
 * mod_tweaks.c — SR_Tweaks Module adapter for SR_Engine
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "../tweaks/tweaks_internal.h"
#include "../coop/coop_diag.h"
#include "sr_engine.h"
#include "../sr_core/sr_ini_location.h"
#include "sr_log.h"
#include "sr_blackbox.h"

static ULONGLONG s_twk_last_phys_ms = 0ULL;
static uintptr_t s_twk_last_truck;

static void twk_engine_log_sink(int is_trace, int add_ts, const char *s, unsigned int n)
{
    if (!s || !n) return;
    if (is_trace == 5) {
        sr_log_push(SR_LOG_CH_SOIL, 1, s, n);
    } else if (is_trace == 4) {
        sr_log_push(SR_LOG_CH_RUTS, 1, s, n);
    } else if (is_trace == 3) {
        sr_log_push(SR_LOG_CH_STEPS, 1, s, n);
    } else if (is_trace == 2) {
        sr_log_push(SR_LOG_CH_OFFROAD, 1, s, n);
    } else if (is_trace) {
        if (add_ts)
            sr_log_push_ts(SR_LOG_CH_TRACE, 1, s);
        else
            sr_log_push(SR_LOG_CH_TRACE, 1, s, n);
    } else {
        if (add_ts)
            sr_log_push_ts(SR_LOG_CH_TWEAKS, 0, s);
        else
            sr_log_push(SR_LOG_CH_TWEAKS, 0, s, n);
    }
}

static void twk_engine_bb_bridge(const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, uint32_t impact_hits,
                                 int is_240hz)
{
    SrBbInput in;
    if (!snap) return;
    memset(&in, 0, sizeof(in));
    in.now_ms = snap->now_ms ? snap->now_ms : GetTickCount64();
    in.truck = snap->truck;
    in.main_body = snap->main_body;
    in.pos[0] = snap->pos[0];
    in.pos[1] = snap->pos[1];
    in.pos[2] = snap->pos[2];
    in.linvel[0] = snap->linvel[0];
    in.linvel[1] = snap->linvel[1];
    in.linvel[2] = snap->linvel[2];
    in.angvel[0] = snap->angvel[0];
    in.angvel[1] = snap->angvel[1];
    in.angvel[2] = snap->angvel[2];
    in.invalid_body = snap->main_body && !snap->has_body;
    in.spd_3d = snap->spd_3d;
    /* Keep gameplay's speed clamp out of the recorder. */
    if (snap->has_body && in.spd_3d == 0.f && (in.linvel[0] || in.linvel[1] || in.linvel[2]))
        in.spd_3d = sqrtf(in.linvel[0] * in.linvel[0] + in.linvel[1] * in.linvel[1] + in.linvel[2] * in.linvel[2]);
    in.dt = snap->dt;
    in.throttle = snap->throttle;
    in.brake = snap->brake;
    in.gear = snap->gear;
    if (tr) {
        in.susp_hit = tr->susp_hit;
        in.susp_k = tr->k_max;
        in.susp_d = (tr->d_max - 1.0f >= 1.0f - tr->d_min) ? tr->d_max : tr->d_min;
        in.fdyn_diff = tr->fdyn_diff;
        in.fdyn_eq = tr->fdyn_eq;
        in.fdyn_angle = tr->fdyn_angle;
        in.sky_r = tr->sky_r;
        in.sky_p = tr->sky_p;
        in.lvl_a = tr->lvl_a;
        in.flow_dv = tr->flow_dv;
    }
    in.impact_damp_hits = impact_hits;
    in.flags = (uint16_t)((snap->awd ? SR_BB_FLAG_AWD : 0u) | (snap->difflock ? SR_BB_FLAG_DIFF : 0u) |
                          (snap->handbrake ? SR_BB_FLAG_HB : 0u) | (is_240hz ? SR_BB_FLAG_240HZ : 0u));
    /* Require consecutive physics samples for the same player vehicle. */
    if (snap->has_body && s_twk_last_truck == in.truck && snap->prev_phys_ms &&
        snap->prev_phys_ms == s_twk_last_phys_ms && in.now_ms > s_twk_last_phys_ms) {
        ULONGLONG gap = in.now_ms - s_twk_last_phys_ms;
        if (gap >= 250ULL && gap <= 60000ULL) {
            sr_coop_diag_note_hitch(0u, (uint32_t)gap, (uint32_t)(in.dt * 1000.0f));
        }
    }
    s_twk_last_truck = snap->has_body ? in.truck : 0;
    s_twk_last_phys_ms = in.now_ms;
    (void)sr_bb_record_and_check(&in);
}

typedef struct {
    Locate L;
    TwkMem mem;
    SrPatchTxn txn;
    SrPatchRecord recs[TWK_TXN_CAP];
    TweaksTopology cur_topo;
    int ab_bypassed;
    int dirty_bypass;
    int mem_valid;
    unsigned int cave_used;
    ULONGLONG boot_ms;
    ULONGLONG last_hit_ms;
    uint64_t last_hit_sum;
} TwkModState;

static TwkModState s_twk;

static void twk_log_startup_banner(unsigned char *base, unsigned int img)
{
    char line[1024], *p;

    p = line;
    p = ptime(p);
    p = ps(p, "  SR_Tweaks plugin " PLUGIN_VER " (build=" SR_BUILD_ID ", SR_Engine module, W^X + Txn + HotReload)");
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

/* Player/remote ownership is checked at the vehicle hooks. */
static int twk_vehicle_assist_enabled(void)
{
    return g_enabled;
}

static void twk_apply_cautious_overrides(void)
{
    g_on[G_AUTO_AWD] = 0;
    g_on[G_TORQUE_CONV] = 0;
    g_shift_handover = 0;
    g_on[G_TOW_STEER_TRAIL] = 0;
    g_on[G_AIR_STEER] = 0;
    g_on[G_SCOUT_FLOAT] = 0;
    g_saddle_assist = 0;
    g_frame_dynamic = 0;
    g_frame_torsion_damping = 0;
    g_skyhook_on = 0;
    g_level_assist_on = 0;
    g_all_gear_governor = 0;
    g_scout_drift_on = 0;
    g_on[G_SMART_SHIFT] = 0;
    g_on[G_SUSP_DYN] = 0;
    g_tflow_on = 0;
}

static int twk_mod_init_config(const SrEngineHost *host)
{
    if (s_twk.txn.applied) return SR_MOD_ERR;
    memset(&s_twk, 0, sizeof(s_twk));
    s_twk_last_phys_ms = 0ULL;
    twk_reset_runtime_state();

    if (host->offline_test) {
        twk_set_log_sink(NULL);
        twk_set_blackbox_hook(NULL);
        twk_cfg_reset_defaults();
        g_log_on = 0;
        g_enabled = 1;
        g_hot_reload = 1;
        g_hotkeys = 1;
        g_hotkey_beep = 0;
    } else {
        twk_set_log_sink(twk_engine_log_sink);
        twk_set_blackbox_hook(twk_engine_bb_bridge);
        if (sr_live_layout.version != 2) return SR_MOD_ERR;
        {
            if (!dir_of_module(NULL, g_exe_dir, MAX_PATH)) return SR_MOD_ERR;
            (void)sr_select_ini(sr_live_layout.config, NULL, L"\\SR_Tweaks.ini", g_ini_dir, g_ini_path, g_ini_name);
        }
        (void)sr_engine_log_path("SR_Tweaks", g_ini_path);
        if (sr_defaults_mode) {
            twk_cfg_reset_defaults();
            if (sr_defaults_mode == SR_NORMAL) twk_parse_ini(sr_trial[1].bytes, sr_trial[1].count);
            twk_cfg_apply_constraints();
        } else {
            load_ini();
        }
    }
    if (sr_defaults_mode == SR_CAUTIOUS) {
        twk_apply_cautious_overrides();
    }
    if (sr_defaults_mode) {
        twk_cfg_apply_disable_mask(sr_defaults_disable_mask);
        twk_cfg_apply_constraints();
    }
    g_soil_rut_limit = sr_terrain_setting(g_soil_rut_limit);
    saddle_trial_init(twk_vehicle_assist_enabled);
    low_trial_init(twk_vehicle_assist_enabled);
    soil_set_local_guard(sr_engine_terrain_trial_allowed);
    twk_offroad_prof_sync_cfg();

    if (host->offline_test) return SR_MOD_OK;
    log_open();
    twk_log_startup_banner(host->base, host->img);
    return SR_MOD_OK;
}

static int twk_mod_scan(const SrEngineHost *host)
{
    unsigned char *base = host->base;
    unsigned int img = host->img;
    unsigned int i, g;
    char line[1024], *p;
    int already = 1;

    if (!img) {
        log_line("ABORT: could not read the PE image size after waiting; no bytes written.");
        return SR_MOD_ERR;
    }

    if (!find_core(base, img, &s_twk.L, line, sizeof(line))) {
        log_line(line);
        log_line("no bytes written. Close the game and check the exe version.");
        return SR_MOD_ERR;
    }

    twk_locate_optional(base, img, &s_twk.L);
    if (host->offline_test) {
        twk_locate_research_probes(base, img, &s_twk.L);
        ref_arm(&s_twk.L, 1);
        material_arm(&s_twk.L, 1);
    }

    for (i = 0; i < S_COUNT; i++) {
        if (twk_site_unavailable(&s_twk.L, i)) continue;
        if (s_twk.L.s[i].state != ST_NEW) {
            already = 0;
            break;
        }
    }
    if (already) {
        log_line("exe already contains all SR_Tweaks patches; nothing to do.");
        return SR_MOD_DISABLED;
    }

    {
        int olds = 0, news = 0;
        for (i = 0; i < S_COUNT; i++) {
            if (twk_site_unavailable(&s_twk.L, i)) continue;
            if (s_twk.L.s[i].state == ST_NEW)
                news++;
            else if (s_twk.L.s[i].state == ST_OLD)
                olds++;
        }
        if (olds && news) {
            log_line("ABORT: exe is partially patched (mixed old/new sites); no bytes written.");
            return SR_MOD_ERR;
        }
    }

    for (g = 0; g < G_COUNT; g++) {
        int old_n = 0, new_n = 0, bad_n = 0;
        for (i = 0; i < S_COUNT; i++) {
            if ((unsigned int)g_twk_sites[i].group != g) continue;
            if (twk_site_unavailable(&s_twk.L, i)) continue;
            if (s_twk.L.s[i].state == ST_OLD)
                old_n++;
            else if (s_twk.L.s[i].state == ST_NEW)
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
        if (!s_twk.L.s[i].found) continue;
        p = line;
        p = ps(p, "site ");
        p = ps(p, g_twk_sites[i].name);
        p = ps(p, " @ RVA 0x");
        p = px(p, (unsigned int)(s_twk.L.s[i].site - base), 8);
        p = ps(p, s_twk.L.s[i].state == ST_OLD ? "  (pristine)" : "  (patched)");
        log_write(line, (unsigned int)(p - line));
    }

    return SR_MOD_OK;
}

static int twk_mod_prepare(const SrEngineHost *host)
{
    TwkCaveSet C;
    char line[512];

    if (!twk_alloc_wx(host->base, &s_twk.L, &s_twk.mem)) {
        log_line("ABORT: could not allocate W^X memory within +/-2GB of the game; no bytes written.");
        return SR_MOD_ERR;
    }
    s_twk.mem_valid = 1;

    twk_fill_consts(&s_twk.mem);

    if (!g_enabled) {
        if (!sr_wx_protect_code_rx(&s_twk.mem)) {
            log_line("ABORT: VirtualProtect(PAGE_EXECUTE_READ) failed on code page; no bytes written.");
            return SR_MOD_ERR;
        }
        sr_log_register_cave_range("SR_Tweaks_cave", (uintptr_t)s_twk.mem.code, TWK_CODE_PAGE_SIZE);
        sr_txn_init(&s_twk.txn, s_twk.recs, TWK_TXN_CAP);
        return SR_MOD_OK;
    }

    if (!twk_emit_all_caves(&s_twk.L, &s_twk.mem, &C, &s_twk.cave_used, line, sizeof(line))) {
        log_line(line);
        return SR_MOD_ERR;
    }

    if (!sr_wx_protect_code_rx(&s_twk.mem)) {
        log_line("ABORT: VirtualProtect(PAGE_EXECUTE_READ) failed on code page; no bytes written.");
        return SR_MOD_ERR;
    }
    sr_log_register_cave_range("SR_Tweaks_cave", (uintptr_t)s_twk.mem.code, TWK_CODE_PAGE_SIZE);

    if (!twk_txn_prepare(&s_twk.L, &s_twk.mem, &C, &s_twk.txn, s_twk.recs, TWK_TXN_CAP)) {
        log_line("ABORT: txn prepare failed.");
        return SR_MOD_ERR;
    }

    return SR_MOD_OK;
}

static int twk_mod_commit(const SrEngineHost *host)
{
    char line[256], *p;
    int freeze = host->offline_test ? 0 : 1;

    if (!g_enabled) {
        if (!host->offline_test) s_twk.boot_ms = GetTickCount64();
        twk_capture_topology(&s_twk.cur_topo);
        log_line("result: standby (Enabled=0, hot-reload ready)");
        sr_log_flush_buffers();
        return SR_MOD_OK;
    }

    if (!twk_txn_commit(&s_twk.txn, freeze)) {
        log_line("ABORT: transactional commit failed.");
        return SR_MOD_ERR;
    }

    twk_capture_topology(&s_twk.cur_topo);

    p = line;
    p = ps(p, "result: applied=");
    p = pu(p, s_twk.txn.applied);
    p = ps(p, " skipped=");
    p = pu(p, s_twk.txn.skipped);
    p = ps(p, " failed=");
    p = pu(p, s_twk.txn.failed);
    p = ps(p, " cave=");
    p = pu(p, s_twk.cave_used);
    p = ps(p, "/");
    p = pu(p, TWK_CODE_PAGE_SIZE);
    p = ps(p, "B code_base=0x");
    p = px(p, (unsigned int)((uintptr_t)s_twk.mem.code >> 32), 8);
    p = px(p, (unsigned int)(uintptr_t)s_twk.mem.code, 8);
    p = ps(p, " (W^X ok)");
    if (host->timedout) p = ps(p, " (timeout)");
    log_write(line, (unsigned int)(p - line));
    if (g_hot_reload || g_hotkeys) {
        log_line("[HotReload] managed by SR_Engine watcher (Ctrl+F9=reload, Ctrl+F11=A/B)");
    }
    if (!host->offline_test) {
        const char *probe_msg = is_240hz_active() ? "susp_dyn: post-commit 240Hz probe = ACTIVE (0xE9)"
                                                  : "susp_dyn: post-commit 240Hz probe = INACTIVE";
        log_line(probe_msg);
        sr_log_push_ts(SR_LOG_CH_BOOT, 0, probe_msg);
        s_twk.boot_ms = GetTickCount64();
    }
    sr_log_flush_buffers();
    return SR_MOD_OK;
}

static unsigned int twk_mod_export_ranges(SrPatchRange *out, unsigned int cap)
{
    unsigned int i, n = 0u;
    if (!out || !cap) return 0u;
    for (i = 0u; i < s_twk.txn.count && n < cap; i++) {
        const SrPatchRecord *r = &s_twk.txn.recs[i];
        out[n].start = (uintptr_t)r->addr;
        out[n].len = r->len;
        out[n].mod_name = "SR_Tweaks";
        out[n].site_id = r->site_idx;
        n++;
    }
    return n;
}

static int twk_mod_get_watch_info(SrWatchInfo *out)
{
    if (!out) return 0;
    out->ini_dir = g_ini_dir;
    out->ini_path = g_ini_path;
    out->ini_name = g_ini_name;
    out->watch_file = g_hot_reload;
    out->beep_on_ok = g_hotkey_beep;
    out->log_on = g_log_on ? 1 : 0;
    sr_bind_hotkeys(g_hotkeys, g_reload_hotkey, g_toggle_hotkey, VK_F11, &out->reload_vk, &out->toggle_vk);
    return 1;
}

static int twk_mod_on_reload(const SrEngineHost *host)
{
    int freeze = host->offline_test ? 0 : 1;
    int ok;
    if (!host->offline_test) {
        if (sr_defaults_mode) {
            if (sr_defaults_mode == SR_NORMAL && sr_trial[1].bytes) {
                if (!twk_parse_hot_ini(sr_trial[1].bytes, sr_trial[1].count)) return 0;
            } else {
                twk_cfg_reset_hot_defaults();
            }
            if (sr_defaults_mode == SR_CAUTIOUS) twk_apply_cautious_overrides();
            twk_cfg_apply_disable_mask(sr_defaults_disable_mask);
            twk_cfg_apply_constraints();
        } else if (!twk_reload_ini()) {
            return 0;
        }
    }
    g_soil_rut_limit = sr_terrain_setting(g_soil_rut_limit);
    saddle_trial_init(twk_vehicle_assist_enabled);
    low_trial_init(twk_vehicle_assist_enabled);
    ok = twk_hot_apply_config(&s_twk.L, &s_twk.mem, &s_twk.txn, s_twk.recs, TWK_TXN_CAP, &s_twk.cur_topo,
                              &s_twk.ab_bypassed, &s_twk.dirty_bypass, freeze) != TWK_HR_FAIL;
    if (ok) twk_offroad_prof_sync_cfg();
    return ok;
}

static int twk_mod_on_toggle(const SrEngineHost *host, DWORD *out_beep_hz)
{
    int freeze = host->offline_test ? 0 : 1;
    int ok = twk_hot_toggle_ab(&s_twk.L, &s_twk.mem, &s_twk.txn, s_twk.recs, TWK_TXN_CAP, &s_twk.cur_topo,
                               &s_twk.ab_bypassed, &s_twk.dirty_bypass, freeze);
    if (ok && out_beep_hz) {
        *out_beep_hz = s_twk.ab_bypassed ? 440u : 880u;
    }
    return ok;
}

static void twk_mod_on_flush_log(void)
{
    sr_log_flush_buffers();
}

static int twk_mod_unpatch(const SrEngineHost *host)
{
    int freeze = host->offline_test ? 0 : 1;
    if (s_twk.txn.applied > 0u) {
        return twk_txn_unpatch(&s_twk.txn, s_twk.mem_valid ? &s_twk.mem : NULL, freeze);
    }
    return 1;
}

static void twk_mod_on_tick(const SrEngineHost *host, ULONGLONG now_ms)
{
    uint64_t total;
    if (!host || host->offline_test || s_twk.txn.applied == 0u) return;
    ref_flush(now_ms, 0);
    material_flush(now_ms, 0);
    if (s_twk.last_hit_ms == 0ULL) {
        if (now_ms < s_twk.boot_ms + 30000ULL) return;
    } else if (now_ms < s_twk.last_hit_ms + 60000ULL) {
        return;
    }
    s_twk.last_hit_ms = now_ms;
    total = twk_total_hook_hits();
    if (total > 0ULL && total != s_twk.last_hit_sum) {
        s_twk.last_hit_sum = total;
        twk_log_hook_hits_summary("periodic");
        sr_log_flush_buffers();
    }
}

static void twk_mod_on_snapshot(const SrEngineHost *host, uint32_t corr_id, const WCHAR *anomalies_dir)
{
    (void)corr_id;
    (void)anomalies_dir;
    if (host && host->offline_test) return;
    twk_log_hook_hits_summary("snapshot");
    sr_log_flush_buffers();
}

static void twk_mod_shutdown(const SrEngineHost *host)
{
    int freeze = host->offline_test ? 0 : 1;
    int was_active = s_twk.txn.applied > 0u;
    if (s_twk.txn.applied > 0u) {
        twk_txn_unpatch(&s_twk.txn, s_twk.mem_valid ? &s_twk.mem : NULL, freeze);
    }
    if (s_twk.txn.applied) {
        log_line("ABORT: unconfirmed patches remain, retaining module memory.");
        return;
    }
    if (!host->offline_test && was_active) {
        ref_flush(GetTickCount64(), 1);
        material_flush(GetTickCount64(), 1);
        twk_log_hook_hits_summary("shutdown");
        sr_log_flush_buffers();
    }
    __atomic_store_n(&g_offroad_fluid_cb, 0u, __ATOMIC_RELEASE);
    sr_log_unregister_cave_range("SR_Tweaks_cave");
    __atomic_store_n(&g_twk_inflight_ptr, NULL, __ATOMIC_RELEASE);
    if (s_twk.mem_valid) {
        sr_wx_free(&s_twk.mem);
        s_twk.mem_valid = 0;
    }
    twk_set_blackbox_hook(NULL);
    twk_set_log_sink(NULL);
    log_close();
}

static unsigned twk_cautious_mask(void)
{
    unsigned mask = 0;
    if (g_on[G_AUTO_AWD]) mask |= 1u << 0;
    if (g_on[G_TORQUE_CONV]) mask |= 1u << 1;
    if (g_shift_handover) mask |= 1u << 2;
    if (g_on[G_TOW_STEER_TRAIL]) mask |= 1u << 3;
    if (g_on[G_AIR_STEER]) mask |= 1u << 4;
    if (g_on[G_SCOUT_FLOAT]) mask |= 1u << 5;
    if (g_saddle_assist) mask |= 1u << 6;
    if (g_frame_dynamic) mask |= 1u << 7;
    if (g_frame_torsion_damping) mask |= 1u << 8;
    if (g_skyhook_on) mask |= 1u << 9;
    if (g_level_assist_on) mask |= 1u << 10;
    if (g_all_gear_governor) mask |= 1u << 11;
    if (g_scout_drift_on) mask |= 1u << 12;
    if (g_on[G_SMART_SHIFT]) mask |= 1u << 13;
    if (g_on[G_SUSP_DYN]) mask |= 1u << 14;
    if (g_tflow_on) mask |= 1u << 15;
    return mask;
}

#ifdef SR_ENGINE_TEST_HOOKS
int twk_test_rescue_switches(void)
{
    return g_on[G_QUICK_WINCH] && g_on[G_COCKPIT_SPEED_SHIFT] && g_on[G_WATER_PADDLE] && g_on[G_AUTO_DOWNSHIFT] &&
           g_on[G_HIGH_GEAR_DOWNSHIFT] && twk_cautious_mask() == (sr_defaults_mode == SR_CAUTIOUS ? 0u : 0xffffu);
}

int twk_test_terrain(void)
{
    return g_soil_rut_limit;
}

void twk_test_mask_probe(int *enabled, int *engine_brake, int *susp_dyn, int *tflow, float *torsion, int *quick_winch)
{
    if (enabled) *enabled = g_enabled;
    if (engine_brake) *engine_brake = g_on[G_ENGINE_BRAKE];
    if (susp_dyn) *susp_dyn = g_on[G_SUSP_DYN];
    if (tflow) *tflow = g_tflow_on;
    if (torsion) *torsion = g_frame_torsion_damping;
    if (quick_winch) *quick_winch = g_on[G_QUICK_WINCH];
}

void twk_test_tweak_const(float fuel_mult)
{
    g_fuel_mult = fuel_mult;
}

void twk_test_toggle_topology_group(int on)
{
    g_on[G_CRANE_LIFT] = on ? 1 : 0;
}

int twk_test_is_240hz_active(void)
{
    return is_240hz_active();
}

float twk_test_get_fuel_hud(void)
{
    return (s_twk.mem_valid && s_twk.mem.consts) ? twk_consts(&s_twk.mem)->fuel_hud : -1.0f;
}
#endif

static int twk_mod_active(void)
{
    return !s_twk.ab_bypassed && s_twk.txn.applied > 0u;
}

const SrModule g_mod_tweaks = { "SR_Tweaks",           20,
                                twk_mod_init_config,   twk_mod_scan,
                                twk_mod_prepare,       twk_mod_commit,
                                twk_mod_export_ranges, twk_mod_get_watch_info,
                                twk_mod_on_reload,     twk_mod_on_toggle,
                                twk_mod_on_flush_log,  twk_mod_unpatch,
                                twk_mod_shutdown,      twk_mod_on_tick,
                                twk_mod_on_snapshot,   NULL,
                                twk_mod_active,        NULL };

unsigned sr_tweak_state(void)
{
    unsigned state = g_soil_rut_limit ? 2u : 0u;
    if (!twk_mod_active()) return state;
    int dedicated = 0, step = 0;
    for (unsigned i = 0; i < s_twk.txn.count; ++i) {
        if (!s_twk.recs[i].applied) continue;
        switch (s_twk.recs[i].site_idx) {
        case S_QUICK_WINCH:
            if (g_on[G_QUICK_WINCH]) state |= 4u;
            break;
        case S_DIFFLOCK_STEP: step = 1; break;
        case S_SMART_SHIFT:
        case S_SHIFT_HANDOVER:
        case S_TOW_STEER_TRAIL:
        case S_SADDLE_WORLD:
        case S_SADDLE_EXPORT: dedicated = 1; break;
        }
    }
    /* Shared step remains installed for unrelated features. */
    if (sr_defaults_mode == SR_STANDARD && (dedicated || (step && g_on[G_AUTO_AWD]))) state |= 16u;
    if (sr_defaults_mode == SR_CAUTIOUS && !dedicated && !twk_cautious_mask()) state |= 32u;
    return state;
}
