#ifndef HZ240_PATCH_TXN_H
#define HZ240_PATCH_TXN_H

/* ------------------------------------------------------------------ */
/* Domain adapter over generic sr_patch_txn.h                         */
/* ------------------------------------------------------------------ */
typedef SrPatchRecord PatchRecord;

typedef struct {
    SrPatchRecord recs[S_COUNT];
    unsigned int count;
    unsigned int applied;
    unsigned int skipped;
    unsigned int failed;
    int failed_site_idx;
    int committed;
} PatchTxn;

static inline SrPatchTxn hz_txn_view(PatchTxn *t)
{
    SrPatchTxn raw;
    raw.recs = t->recs;
    raw.cap = S_COUNT;
    raw.count = t->count;
    raw.applied = t->applied;
    raw.skipped = t->skipped;
    raw.failed = t->failed;
    raw.failed_site_idx = t->failed_site_idx;
    raw.committed = t->committed;
    return raw;
}

static inline void hz_txn_sync(PatchTxn *t, const SrPatchTxn *raw)
{
    t->committed = raw->committed;
    t->count = raw->count;
    t->applied = raw->applied;
    t->skipped = raw->skipped;
    t->failed = raw->failed;
    t->failed_site_idx = raw->failed_site_idx;
}

static int site_is_enabled(int id)
{
    const SiteDesc *d = &g_sites[id];
    if (id == S_BREAKABLE) return ice_observe_mode() || breakable_impulse_active();
    if (id == S_PLANT_DMG) return plant_damage_active();
    if (id == S_PLANT_CHECK) return plant_check_active();
    if (id == S_CAM_FP) return camera_first_person_active();
    /* S_CAM_FP_LEAD belongs to Core even with the low-pass bypassed. */
    if (d->group == G_CAMERA) return g_on[G_CORE] && g_on[G_CAMERA] && g_camera_follow_smooth;
    if ((d->flags & SFLAG_ICE50) && !ice50_armed) return 0;
    if (d->flags & SFLAG_ICE_SOLO) {
        if (!ice_solo || !g_on[G_CORE]) return 0;
        if (!ice50_armed) return 1;
        /* Restoration uses the fleet, native IO and ice lifecycle. No render or readback probes. */
        if (d->flags & SFLAG_ICE50) return id != S_ICE50_PHYS && id != S_ICE50_PRE && id != S_ICE50_DONE;
        return id == S_ICE_NEAR || id == S_ICE_IMPRINT;
    }
    if (d->flags & SFLAG_WATER_OR_MUD) {
        return g_on[G_CORE] && (g_on[G_WATER] || g_mud_on);
    }
    if (d->flags & SFLAG_SUSP_ACTIVE) {
        return g_on[G_SUSP] && (g_on[G_CORE] || g_susp_strength != 1.0f || g_susp_damping != 1.0f);
    }
    if (d->flags & SFLAG_WINCH_STR) return winch_strength_active();
    if (id == S_WINCH_REEL) return winch_reel_active();
    if (d->group == G_WHEEL_SUB) return wheel_substance_active();
    if (d->flags & SFLAG_SUBSTEP_CAP) {
        return substep_cap_active();
    }
    if (d->flags & SFLAG_NO_CORE_REQ) {
        return g_on[d->group] != 0;
    }
    return g_on[G_CORE] && g_on[d->group];
}

static int patch_txn_prepare(const Locate *L, const HzMem *m, const CaveSet *C, PatchTxn *txn)
{
    SrPatchTxn raw;
    int pass;
    sr_txn_init(&raw, txn->recs, S_COUNT);

    for (pass = 0; pass < 2; pass++) {
        int i;
        for (i = 0; i < S_COUNT; i++) {
            const SiteDesc *d = &g_sites[i];
            int is_data = (d->flags & SFLAG_DATA_PASS) ? 1 : 0;
            unsigned char *site;

            if ((pass == 0) != is_data) continue;

            if (!site_is_enabled(i) || !L->s[i].found || !L->s[i].site) {
                raw.skipped++;
                continue;
            }
            if (d->patch_len == 0u || d->patch_len > SR_PATCH_MAX_BYTES) {
                raw.failed_site_idx = i;
                hz_txn_sync(txn, &raw);
                return 0;
            }

            site = L->s[i].site;
            if (d->kind == PK_DISP32) {
                const unsigned char *target = (const unsigned char *)m->consts + d->target_off;
                if (d->patch_len != 4u || !sr_txn_add_disp32(&raw, i, site, target)) {
                    raw.failed_site_idx = i;
                    hz_txn_sync(txn, &raw);
                    return 0;
                }
            } else if (d->kind == PK_IMM4) {
                uint32_t imm = (i == S_P4) ? (uint32_t)active_microsteps() : (uint32_t)d->target_off;
                if (d->patch_len != 4u || !sr_txn_add_imm4(&raw, i, site, imm)) {
                    raw.failed_site_idx = i;
                    hz_txn_sync(txn, &raw);
                    return 0;
                }
            } else {
                unsigned char *cave = *(unsigned char *const *)((const unsigned char *)C + d->target_off);
                if (!cave) {
                    raw.skipped++;
                    continue;
                }
                if (!sr_txn_add_rel32(&raw, i, site, d->patch_len, cave, d->kind == PK_REL32_CALL)) {
                    raw.failed_site_idx = i;
                    hz_txn_sync(txn, &raw);
                    return 0;
                }
            }
        }
    }
    hz_txn_sync(txn, &raw);
    return 1;
}

static int patch_txn_commit(unsigned char *base, const Locate *L, PatchTxn *txn, int freeze_threads)
{
    SrPatchTxn raw = hz_txn_view(txn);
    int ok;

    if (raw.count == 0u) return 1;
    ok = sr_txn_commit(&raw, freeze_threads);
    hz_txn_sync(txn, &raw);
    if (!ok) {
        if (freeze_threads && raw.failed == 0u) {
            log_line("ABORT: could not freeze threads safely for transaction commit; no bytes written.");
        } else if (raw.failed_site_idx >= 0) {
            log_patch_fail(base, L, raw.failed_site_idx);
            log_line(raw.applied ? "ABORT: transaction commit failed; rollback incomplete."
                                 : "ABORT: transaction commit failed; no pending writes.");
        }
        return 0;
    }
    return 1;
}

static __attribute__((unused)) int patch_txn_unpatch(PatchTxn *txn, const HzMem *opt_mem, int freeze_threads)
{
    SrPatchTxn raw = hz_txn_view(txn);
    int ok;

    if (raw.applied == 0u) return 1;
    ok = sr_txn_unpatch(&raw, opt_mem ? opt_mem->code : NULL, opt_mem ? opt_mem->code_cap : 0u,
                        opt_mem ? &g_hook_inflight : NULL, freeze_threads);
    hz_txn_sync(txn, &raw);
    if (ok) hz_clear_step_windows();
    if (!ok && freeze_threads && raw.applied > 0u) {
        log_line("ABORT: unpatch incomplete; pending records retained.");
    }
    return ok;
}

#endif /* HZ240_PATCH_TXN_H */
