/* Four independent corner exits form a single sampling fix. */
static int test_water_options(Locate *loc, TwkMem *mem, TwkCaveSet *c, SrPatchTxn *txn, SrPatchRecord *recs)
{
    TwkCfg saved = g_twk_cfg;
    int bad = 0;
    for (int mask = 0; mask < 8; ++mask) {
        int parent = g_on[G_WATER_ENTRY] = mask & 1;
        int ramp = g_water_body_ramp = (mask >> 1) & 1;
        int corners = g_water_corner_sampling = (mask >> 2) & 1;
        unsigned used = 0, samples = 0, ramps = 0;
        char error[256] = "";
        if (!twk_emit_all_caves(loc, mem, c, &used, error, sizeof(error)) ||
            !twk_txn_prepare(loc, mem, c, txn, recs, TWK_TXN_CAP)) {
            bad = 1;
            break;
        }
        for (unsigned i = 0; i < txn->count; ++i) {
            samples += recs[i].site_idx == S_WATER_AABB_FIX;
            ramps += recs[i].site_idx == S_WATER_BODY_RAMP;
        }
        bad |= samples != (parent && corners ? 4u : 0u) || ramps != (parent && ramp ? 1u : 0u);
    }
    g_twk_cfg = saved;
    printf("[unit] water sampling and depth ramp: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
