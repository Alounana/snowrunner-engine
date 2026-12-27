/* Exercise installed sites separately from SSL policy. Packed cargo uses CALL,
 * while loose cargo and individual logs share the terrain-model entry JMP. */
static int recover_sites(const Locate *loc, const SrPatchTxn *txn, const unsigned char *base,
                         const unsigned char *original, unsigned *active)
{
    const unsigned sites[] = { S_RECOVER, S_RECOVER_UNPACKED };
    *active = 0;
    for (unsigned k = 0; k < 2; ++k) {
        const unsigned char *site = loc->s[sites[k]].site;
        unsigned len = 5 + k, records = 0;
        if (!site) return 1;
        for (unsigned j = 0; j < txn->count; ++j) {
            const SrPatchRecord *r = &txn->recs[j];
            if (r->site_idx != sites[k]) continue;
            if (++records != 1 || !r->applied || r->addr != site || r->len != len || site[0] != (k ? 0xe9 : 0xe8) ||
                memcmp(site, r->patched, len))
                return 1;
        }
        int changed = memcmp(site, original + (site - base), len) != 0;
        if (changed != (int)records) return 1;
        if (changed) *active |= 1u << k;
    }
    return 0;
}

static int recover_frames(unsigned active)
{
    static const struct {
        const char *cls, *method;
        unsigned depth, keep;
    } cases[] = {
        { "PopupRecoveryUiController", "Restore", 1, 3 },
        { "PopupRecoveryUiController", "GoToGarage", 2, 3 },
        { "PopupRecoveryUiController", "RestoreInStartZone", 3, 3 },
        { "PopupRecoveryUiController", "RestoreInContestZone", 1, 3 },
        { "PopupRecoveryUiController", "RestoreInContestZone", 4, 3 },
        { "PopupRecoveryUiController", "RestoreInContestZone", 5, 0 },
        { "SlotMenuUiController", "RemoveCargoAndRetain", 1, 1 },
        { "UiTruckWarehouseController", "DeploySelectedTruck", 1, 1 },
        { "UiTruckCarouselShopController", "RemoveCargoAndFinishPurchase", 1, 1 },
        { "CustomizationViewController", "SetData", 1, 1 },
        { "OtherController", "Restore", 1, 0 },
        { "PopupRecoveryUiController", "RestoreOther", 1, 0 },
        { "PopupRecoveryUiController", "ManualUnload", 1, 0 },
        { "TaskController", "Deliver", 1, 0 },
    };
    uintptr_t *saved = g_ssl_strpool_ptr;
    int events = g_event_log, bad = 0;
    g_event_log = 0;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        char strings[128] = { 0 };
        snprintf(strings, sizeof(strings), "%s%c%s", cases[i].cls, 0, cases[i].method);
        uintptr_t pool = (uintptr_t)strings;
        uint32_t method = (uint32_t)strlen(cases[i].cls) + 1;
        uintptr_t cls[4] = { 0 }, fn[10] = { [8] = (uintptr_t)&method, [9] = (uintptr_t)cls };
        memcpy(strings + 96, "Helper\0Forward", sizeof("Helper\0Forward"));
        uint32_t forward = 96 + sizeof("Helper");
        uintptr_t helper[4] = { [3] = 96 }, intermediate[10] = { [8] = (uintptr_t)&forward, [9] = (uintptr_t)helper };
        uintptr_t frames[6][4] = { 0 }, ctx[7] = { [6] = (uintptr_t)frames };
        for (unsigned j = 0; j < cases[i].depth; ++j) {
            frames[j][1] = (uintptr_t)intermediate;
            frames[j][3] = (uintptr_t)frames[j + 1];
        }
        frames[cases[i].depth][1] = (uintptr_t)fn;
        g_ssl_strpool_ptr = &pool;
        unsigned kept = 0;
        if ((active & 1) && !recover_cargo_decide(NULL, ctx)) kept |= 1;
        /* One deletion request per loose model, e.g. three unpacked logs. */
        for (unsigned j = 0; j < 3; ++j) {
            unsigned result = kept;
            if ((active & 2) && recover_unpacked_keep(ctx)) result |= 2;
            if (result != (cases[i].keep & active)) {
                printf("[unit] recover %s::%s depth=%u active=%u kept=%u\n", cases[i].cls, cases[i].method,
                       cases[i].depth, active, result);
                bad = 1;
            }
        }
        pool = 0;
        if ((active & 1) && !recover_cargo_decide(NULL, ctx)) bad = 1;
        if ((active & 2) && recover_unpacked_keep(ctx)) bad = 1;
        g_ssl_strpool_ptr = saved;
    }
    g_event_log = events;
    return bad;
}

static int test_recover_reload(const Locate *loc, TwkMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                               TweaksTopology *topo, int *ab, int *dirty, const unsigned char *base,
                               const unsigned char *original)
{
    const unsigned order[] = { 0, 1, 2, 3, 2, 1, 0, 3 };
    int bad = 0;
    for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        unsigned want = order[i], active = 0;
        g_on[G_RECOVER] = want & 1;
        g_on[G_RECOVER_UNPACKED] = want >> 1;
        int failed = twk_hot_apply_config(loc, mem, txn, recs, TWK_TXN_CAP, topo, ab, dirty, 0) != TWK_HR_REPATCHED ||
                     recover_sites(loc, txn, base, original, &active) || active != want || recover_frames(active);
        bad |= failed;
        printf("[unit] recover config=%u installed=%u %s\n", want, active, failed ? "FAIL" : "PASS");
    }
    return bad;
}
