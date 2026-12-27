#ifndef HZ240_HOT_RELOAD_H
#define HZ240_HOT_RELOAD_H

/* ------------------------------------------------------------------ */
/* Live INI hot-reload & Ctrl+F9 / Ctrl+F10 A/B toggle                */
/* ------------------------------------------------------------------ */
#ifndef SR_ENGINE_MODULE
static volatile LONG g_stop_worker = 0;
#endif

/* PatchTopology + capture_topology / topology_equal generated in hz240_cfg_gen.h */
#define capture_topology hz_capture_topology
#define topology_equal hz_topology_equal

enum { HR_FAIL = 0, HR_FAST_CONSTS = 1, HR_REPATCHED = 2, HR_BYPASSED_DEFERRED = 3 };

static int sync_live_world_microsteps(HzMem *mem, int target_micro, int freeze_threads, int *out_prev_micro)
{
    uintptr_t w;
    int32_t old_m;
    float old_inv;
    SrPatchTxn empty_txn;
    SrThreadFreeze tf;
    int frozen = 0;

    if (out_prev_micro) *out_prev_micro = 0;
    if (!mem || !mem->state || (target_micro != 2 && target_micro != 4)) return 0;

    w = __atomic_load_n(&mem->state->world_ptr, __ATOMIC_ACQUIRE);
    if (!w || !sr_mem_is_rw(w, 0x3F0u)) return 0;

    old_m = *(const volatile int32_t *)(w + 0x3DCu);
    old_inv = *(const volatile float *)(w + 0x3E8u);
    if ((old_m != 2 && old_m != 4) || old_inv != 1.0f / (float)old_m) return 0;
    if (out_prev_micro) *out_prev_micro = (int)old_m;
    if (old_m == target_micro) return 1;

    if (freeze_threads) {
        memset(&empty_txn, 0, sizeof(empty_txn));
        memset(&tf, 0, sizeof(tf));
        frozen = sr_txn_freeze_threads(&empty_txn, NULL, 0u, NULL, &tf);
        if (!frozen) return 0;
        if (w != __atomic_load_n(&mem->state->world_ptr, __ATOMIC_ACQUIRE) || !sr_mem_is_rw(w, 0x3F0u)) {
            if (frozen) sr_txn_thaw_threads(&tf);
            return 0;
        }
        old_m = *(const volatile int32_t *)(w + 0x3DCu);
        old_inv = *(const volatile float *)(w + 0x3E8u);
        if ((old_m != 2 && old_m != 4) || old_inv != 1.0f / (float)old_m) {
            if (frozen) sr_txn_thaw_threads(&tf);
            return 0;
        }
    }

    *(volatile int32_t *)(w + 0x3DCu) = (int32_t)target_micro;
    *(volatile float *)(w + 0x3E8u) = 1.0f / (float)target_micro;

    if (frozen) sr_txn_thaw_threads(&tf);
    return 1;
}

static char *append_live_micro_tag(char *p, int synced, int prev_micro, int target_micro)
{
    p = ps(p, ", live_micro=");
    if (synced) {
        p = pu(p, (unsigned int)prev_micro);
        p = ps(p, "->");
        p = pu(p, (unsigned int)target_micro);
    } else {
        p = ps(p, "none");
    }
    return p;
}

static int hot_apply_config(unsigned char *base, const Locate *L, HzMem *mem, PatchTxn *txn, PatchTopology *cur_topo,
                            int *ab_bypassed, int *dirty_bypass, int freeze_threads)
{
    PatchTopology next_topo;
    char buf[320], *p;

    capture_topology(&next_topo);

    if (!next_topo.enabled) {
        int prev_micro = 0, synced;
        if (txn->applied > 0u && !patch_txn_unpatch(txn, mem, freeze_threads)) {
            log_line("[HotReload] ABORT: unpatch failed for Enabled=0.");
            return HR_FAIL;
        }
        synced = sync_live_world_microsteps(mem, 4, freeze_threads, &prev_micro);
        *cur_topo = next_topo;
        *ab_bypassed = 0;
        *dirty_bypass = 0;
        txn->count = 0u;
        p = buf;
        p = ps(p, "[HotReload] Enabled=0 -> unpatched (vanilla 60Hz");
        p = append_live_micro_tag(p, synced, prev_micro, 4);
        p = ps(p, ")");
        *p = 0;
        log_line(buf);
        return HR_REPATCHED;
    }

    if (*ab_bypassed) {
        update_shared_consts_only(mem);
        if (!topology_equal(cur_topo, &next_topo)) *dirty_bypass = 1;
        log_line("[HotReload] config staged while A/B OFF");
        return HR_BYPASSED_DEFERRED;
    }

    SrPatchTxn current = hz_txn_view(txn);
    if (topology_equal(cur_topo, &next_topo) && sr_txn_fully_applied(&current)) {
        int target_micro = active_microsteps(), prev_micro = 0, synced;
        update_shared_consts_only(mem);
        synced = sync_live_world_microsteps(mem, target_micro, freeze_threads, &prev_micro);
        p = buf;
        p = ps(p, "[HotReload] fast consts updated (hz=");
        p = pu(p, (unsigned int)(g_on[G_CORE] ? g_physics_hz : 60));
        p = ps(p, ", drive=");
        p = pf2(p, g_drive_torque_scale);
        p = ps(p, "/");
        p = pf2(p, g_drive_overspeed_scale);
        p = ps(p, ", water=");
        p = pf2(p, g_water_drag);
        p = ps(p, "/");
        p = pf2(p, g_water_buoyancy);
        if (synced) p = append_live_micro_tag(p, synced, prev_micro, target_micro);
        p = ps(p, ")");
        *p = 0;
        log_line(buf);
        return HR_FAST_CONSTS;
    }

    if (txn->applied > 0u) {
        if (!patch_txn_unpatch(txn, mem, freeze_threads)) {
            log_line("[HotReload] ABORT: unpatch failed before repatch.");
            return HR_FAIL;
        }
        if (freeze_threads) Sleep(20);
    }

    /* RW transition erases the caves. Require a full rebuild on A/B resume until commit succeeds. */
    *dirty_bypass = 1;
    if (!unprotect_hz_code_rw(mem)) {
        log_line("[HotReload] ABORT: VirtualProtect(RW) failed.");
        goto repatch_failed;
    }

    update_shared_consts_only(mem);
    {
        CaveSet C;
        unsigned int used = 0;
        int target_micro = active_microsteps(), prev_micro = 0, synced;
        if (!emit_all_caves(mem, L, &C, &used) || !protect_hz_code_rx(mem)) {
            log_line("[HotReload] ABORT: cave emit / RX protect failed during repatch.");
            goto repatch_failed;
        }
        if (!patch_txn_prepare(L, mem, &C, txn) || !patch_txn_commit(base, L, txn, freeze_threads)) {
            log_line("[HotReload] ABORT: patch_txn repatch commit failed.");
            goto repatch_failed;
        }
        synced = sync_live_world_microsteps(mem, target_micro, freeze_threads, &prev_micro);
        *cur_topo = next_topo;
        *dirty_bypass = 0;
        p = buf;
        p = ps(p, "[HotReload] repatched (hz=");
        p = pu(p, (unsigned int)(g_on[G_CORE] ? g_physics_hz : 60));
        p = ps(p, ", applied=");
        p = pu(p, txn->applied);
        p = ps(p, ", skipped=");
        p = pu(p, txn->skipped);
        p = ps(p, ", cave=");
        p = pu(p, used);
        p = ps(p, "B");
        if (synced) p = append_live_micro_tag(p, synced, prev_micro, target_micro);
        p = ps(p, ")");
        *p = 0;
        log_line(buf);
    }
    return HR_REPATCHED;

repatch_failed:
    /* Residual hooks may still own live state. Wait for a clean unpatch before restoring. */
    if (!txn->applied) {
        int prev = 0;
        if (!sync_live_world_microsteps(mem, 4, freeze_threads, &prev))
            log_line("[HotReload] live microsteps not restored (unavailable or modified).");
    }
    return HR_FAIL;
}

static int hot_toggle_ab(unsigned char *base, const Locate *L, HzMem *mem, PatchTxn *txn, PatchTopology *cur_topo,
                         int *ab_bypassed, int *dirty_bypass, int freeze_threads)
{
    char buf[224], *p;

    if (!g_enabled) {
        log_line("[HotToggle] ignored while Enabled=0");
        return 0;
    }

    if (!*ab_bypassed) {
        int prev_micro = 0, synced;
        if (txn->applied > 0u && !patch_txn_unpatch(txn, mem, freeze_threads)) {
            log_line("[HotToggle] ABORT: unpatch failed.");
            return 0;
        }
        synced = sync_live_world_microsteps(mem, 4, freeze_threads, &prev_micro);
        *ab_bypassed = 1;
        p = buf;
        p = ps(p, "[HotToggle] A/B -> OFF (vanilla 60Hz restored");
        p = append_live_micro_tag(p, synced, prev_micro, 4);
        p = ps(p, "; use Ctrl+F11 to A/B SR_Tweaks)");
        *p = 0;
        log_line(buf);
        return 1;
    }

    *ab_bypassed = 0;
    if (*dirty_bypass || txn->count == 0u) {
        PatchTopology blank;
        memset(&blank, 0, sizeof(blank));
        if (hot_apply_config(base, L, mem, txn, &blank, ab_bypassed, dirty_bypass, freeze_threads) == HR_FAIL) {
            *ab_bypassed = 1;
            return 0;
        }
        *cur_topo = blank;
        return 1;
    }

    if (!patch_txn_commit(base, L, txn, freeze_threads)) {
        *ab_bypassed = 1;
        log_line("[HotToggle] ABORT: resume commit failed.");
        return 0;
    }
    {
        int target_micro = active_microsteps(), prev_micro = 0, synced;
        synced = sync_live_world_microsteps(mem, target_micro, freeze_threads, &prev_micro);
        p = buf;
        p = ps(p, "[HotToggle] A/B -> ON (applied=");
        p = pu(p, txn->applied);
        p = append_live_micro_tag(p, synced, prev_micro, target_micro);
        p = ps(p, ")");
        *p = 0;
        log_line(buf);
    }
    return 1;
}

#ifndef SR_ENGINE_MODULE
typedef struct {
    unsigned char *base;
    const Locate *L;
    HzMem *mem;
    PatchTxn *txn;
    PatchTopology cur_topo;
    int ab_bypassed;
    int dirty_bypass;
} HzHotWatchCtx;

static int hz_on_hot_reload(void *user_ctx)
{
    HzHotWatchCtx *ctx = (HzHotWatchCtx *)user_ctx;
    if (!load_ini_ex(1)) return 0;
    return hot_apply_config(ctx->base, ctx->L, ctx->mem, ctx->txn, &ctx->cur_topo, &ctx->ab_bypassed,
                            &ctx->dirty_bypass, 1) != HR_FAIL;
}

static int hz_on_hot_toggle(void *user_ctx, DWORD *out_beep_hz)
{
    HzHotWatchCtx *ctx = (HzHotWatchCtx *)user_ctx;
    int ok =
        hot_toggle_ab(ctx->base, ctx->L, ctx->mem, ctx->txn, &ctx->cur_topo, &ctx->ab_bypassed, &ctx->dirty_bypass, 1);
    if (ok && out_beep_hz) {
        *out_beep_hz = ctx->ab_bypassed ? 440u : 880u;
    }
    return ok;
}

static void hz_on_flush_log(void *user_ctx)
{
    (void)user_ctx;
    if (g_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_log);
}

static void hot_watch_loop(unsigned char *base, const Locate *L, HzMem *mem, PatchTxn *txn)
{
    HzHotWatchCtx ctx;
    SrHotWatchConfig cfg;

    memset(&ctx, 0, sizeof(ctx));
    ctx.base = base;
    ctx.L = L;
    ctx.mem = mem;
    ctx.txn = txn;
    capture_topology(&ctx.cur_topo);

    memset(&cfg, 0, sizeof(cfg));
    cfg.ini_dir = g_ini_dir;
    cfg.ini_path = g_ini_path;
    cfg.ini_name = g_ini_name;
    cfg.watch_file = g_hot_reload;
    cfg.watch_hotkeys = g_hotkeys;
    cfg.beep_on_ok = g_hotkey_beep;
    sr_bind_hotkeys(g_hotkeys, g_reload_hotkey, g_toggle_hotkey, VK_F10, &cfg.reload_vk, &cfg.toggle_vk);
    cfg.stop_flag = &g_stop_worker;
    cfg.user_ctx = &ctx;
    cfg.on_reload = hz_on_hot_reload;
    cfg.on_toggle = hz_on_hot_toggle;
    cfg.on_flush_log = hz_on_flush_log;

    sr_hot_watch_loop(&cfg);
}
#endif /* SR_ENGINE_MODULE */

#endif /* HZ240_HOT_RELOAD_H */
