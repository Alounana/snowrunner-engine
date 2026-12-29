/*
 * Offline harness: map a SnowRunner exe as an image and run SR_Coop's
 * pattern scanner, Redstone CVar resolution, W^X/caves, Txn, and HotReload tests.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "tests/coop_test_common.h"

unsigned char *coop_test_map_exe(const char *path, unsigned int *out_img)
{
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *raw, *base;
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *sh;
    unsigned int i, img;

    if (!f) {
        printf("open failed: %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    raw = (unsigned char *)malloc((size_t)n);
    if (!raw || fread(raw, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(raw);
        return NULL;
    }
    fclose(f);

    dos = (IMAGE_DOS_HEADER *)raw;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        printf("bad DOS header\n");
        free(raw);
        return NULL;
    }
    nt = (IMAGE_NT_HEADERS *)(raw + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        printf("bad NT header\n");
        free(raw);
        return NULL;
    }
    img = nt->OptionalHeader.SizeOfImage;
    base = (unsigned char *)VirtualAlloc(NULL, img, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!base) {
        free(raw);
        return NULL;
    }
    memset(base, 0, img);
    memcpy(base, raw, nt->OptionalHeader.SizeOfHeaders);
    sh = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sh++) {
        unsigned int sz = sh->SizeOfRawData;
        if (sh->Misc.VirtualSize && sh->Misc.VirtualSize < sz) sz = sh->Misc.VirtualSize;
        if (sz && sh->PointerToRawData + sz <= (unsigned int)n)
            memcpy(base + sh->VirtualAddress, raw + sh->PointerToRawData, sz);
    }
    free(raw);
    *out_img = img;
    return base;
}

static const unsigned int expect_rva[S_COUNT] = { 0x8A8126, 0x8A68B3, 0x8A6985, 0x8A682A, 0x8A683D, 0x8A69E7, 0x8ABCF8,
                                                  0x86FA39, 0x8A246F, 0x8A2916, 0xC41D8F, 0x91B9D9, 0x913CAC, 0x9C533C,
                                                  0x90BC60, 0xC43222, 0xC42EC4, 0xF0F2B2, 0x8AD9F6, 0x8A64BA, 0xE9B6C2,
                                                  0x8A2C80, 0x897D60, 0x8A1407, 0x8A90E4, 0x8A9040, 0x86FA16, 0xF0EC10,
                                                  0xF0ECB2, 0xF09DD8, 0xF0EBC5 };

static const unsigned int expect_diag_rva[DP_COUNT] = {
    0x00E9C529u, 0x00E9FD22u, 0x00E9E2F4u, 0x00E9C1C7u, 0x00ECCB20u, 0x021FD0D8u, 0x02291088u, 0x02291098u, 0x00F17705u,
    0x00EF4968u, 0x008A8C97u, 0x008A8D03u, 0x008A94BEu, 0x008AB4F7u, 0x0086D374u, 0x009C5496u, 0x008A0A78u, 0x008A143Au,
    0x008A19F0u, 0x008A77BDu, 0x008AA910u, 0x008AA8FDu, 0x008ABEB5u, 0x008A6B30u, 0x021FD0E0u, 0x021FB828u, 0x00F1AF1Fu,
    0x00EC54D0u, 0x009139C7u, 0x00F1C382u, 0x00FB1FA0u, 0x00FE7290u, 0x00E9E476u, 0x00E9E8BAu, 0x00E9FD9Bu, 0x00EA00C9u
};

static int check_site(const char *tag, unsigned char *base, const Locate *L, int idx, int want_state)
{
    unsigned int rva;
    const char *sn = g_coop_sites[idx].name;
    if (!L->s[idx].found) {
        printf("  %-22s (%s: not found)\n", sn, tag);
        return 1;
    }
    rva = (unsigned int)(L->s[idx].site - base);
    printf("  %-22s rva=%08X state=%d\n", sn, rva, L->s[idx].state);
    if (rva != expect_rva[idx]) {
        printf("    ^ RVA MISMATCH (want %08X)\n", expect_rva[idx]);
        return 1;
    }
    if (want_state && L->s[idx].state != want_state) {
        printf("    ^ STATE MISMATCH (want %d)\n", want_state);
        return 1;
    }
    return 0;
}

static int check(const char *path, const char *label)
{
    unsigned int img = 0;
    unsigned char *base = coop_test_map_exe(path, &img);
    Locate L;
    char err[512] = "";
    int ok, i, bad = 0;

    if (!base) return 1;
    memset(&L, 0, sizeof(L));
    ok = coop_find_core(base, img, &L, err, sizeof(err));
    printf("[%s] find_core=%d %s\n", label, ok, ok ? "" : err);
    if (!ok) {
        bad = 1;
        goto out;
    }

    for (i = 0; i < S_COUNT; i++) {
        bad |= check_site("coop", base, &L, i, ST_OLD);
    }

    printf("[%s] g_orig_coop_send_fn=%08X\n", label,
           g_orig_coop_send_fn ? (unsigned int)((unsigned char *)(void *)g_orig_coop_send_fn - base) : 0u);
    if (!g_orig_coop_send_fn || (unsigned int)((unsigned char *)(void *)g_orig_coop_send_fn - base) != 0x8A8BC0u) {
        printf("    ^ COOP SEND FN RVA MISMATCH (want 008A8BC0)\n");
        bad = 1;
    }

    printf("[%s] gear_cnt=%08X copy_state=%08X interp_ms=%08X copy_ms=%08X free_arr=%08X pin_en=%08X pin_dis=%08X\n",
           label, g_coop_gear_cnt_fn ? (unsigned int)(g_coop_gear_cnt_fn - base) : 0u,
           g_coop_copy_state_fn ? (unsigned int)(g_coop_copy_state_fn - base) : 0u,
           g_coop_interp_ms_fn ? (unsigned int)((unsigned char *)(void *)g_coop_interp_ms_fn - base) : 0u,
           g_coop_copy_ms_fn ? (unsigned int)((unsigned char *)(void *)g_coop_copy_ms_fn - base) : 0u,
           g_coop_free_arr_fn ? (unsigned int)((unsigned char *)(void *)g_coop_free_arr_fn - base) : 0u,
           g_coop_pin_is_enabled_fn ? (unsigned int)((unsigned char *)(void *)g_coop_pin_is_enabled_fn - base) : 0u,
           g_coop_pin_disable_fn ? (unsigned int)((unsigned char *)(void *)g_coop_pin_disable_fn - base) : 0u);
    if (!g_coop_gear_cnt_fn || (unsigned int)(g_coop_gear_cnt_fn - base) != 0x00D73A80u || !g_coop_copy_state_fn ||
        (unsigned int)(g_coop_copy_state_fn - base) != 0x009B1F30u || !g_coop_interp_ms_fn ||
        (unsigned int)((unsigned char *)(void *)g_coop_interp_ms_fn - base) != 0x0086BE70u || !g_coop_copy_ms_fn ||
        (unsigned int)((unsigned char *)(void *)g_coop_copy_ms_fn - base) != 0x009B1E10u || !g_coop_free_arr_fn ||
        (unsigned int)((unsigned char *)(void *)g_coop_free_arr_fn - base) != 0x017EEF30u ||
        !g_coop_pin_is_enabled_fn ||
        (unsigned int)((unsigned char *)(void *)g_coop_pin_is_enabled_fn - base) != 0x019438E0u ||
        !g_coop_pin_disable_fn ||
        (unsigned int)((unsigned char *)(void *)g_coop_pin_disable_fn - base) != 0x019438A0u ||
        !g_coop_get_own_pol_fn ||
        (unsigned int)((unsigned char *)(void *)g_coop_get_own_pol_fn - base) != 0x00936AC0u) {
        printf("    ^ COOP HELPER RVA MISMATCH\n");
        bad = 1;
    }

    locate_redstone_cvars(base, img);
    {
        unsigned int r_ping = g_rs_cong_ping ? (unsigned int)((const unsigned char *)g_rs_cong_ping - base) : 0u;
        unsigned int r_cmin = g_rs_cong_min_ms ? (unsigned int)((const unsigned char *)g_rs_cong_min_ms - base) : 0u;
        unsigned int r_crat = g_rs_cong_rate ? (unsigned int)((const unsigned char *)g_rs_cong_rate - base) : 0u;
        unsigned int r_drat = g_rs_desired_rate ? (unsigned int)((const unsigned char *)g_rs_desired_rate - base) : 0u;
        unsigned int r_mpkt = g_rs_max_pkts ? (unsigned int)((const unsigned char *)g_rs_max_pkts - base) : 0u;
        unsigned int r_dmin =
            g_rs_drop_min_active ? (unsigned int)((const unsigned char *)g_rs_drop_min_active - base) : 0u;
        unsigned int r_drec = g_rs_drop_recv_ms ? (unsigned int)((const unsigned char *)g_rs_drop_recv_ms - base) : 0u;
        unsigned int r_pay = g_rs_payload_sz ? (unsigned int)((const unsigned char *)g_rs_payload_sz - base) : 0u;
        unsigned int r_hbw = g_rs_hipri_est_bw ? (unsigned int)((const unsigned char *)g_rs_hipri_est_bw - base) : 0u;
        unsigned int r_anc =
            g_rs_discard_ancient_thr ? (unsigned int)((const unsigned char *)g_rs_discard_ancient_thr - base) : 0u;
        unsigned int r_clks = g_rs_clock_slot ? (unsigned int)((const unsigned char *)g_rs_clock_slot - base) : 0u;
        unsigned int r_clkf = g_rs_clock_fn ? (unsigned int)((const unsigned char *)(void *)g_rs_clock_fn - base) : 0u;
        printf("[%s] redstone rvas: ping=%08X cmin=%08X crate=%08X drate=%08X mpkt=%08X dmin=%08X drec=%08X pay=%08X "
               "hbw=%08X anc=%08X clks=%08X clkf=%08X\n",
               label, r_ping, r_cmin, r_crat, r_drat, r_mpkt, r_dmin, r_drec, r_pay, r_hbw, r_anc, r_clks, r_clkf);
        if (r_ping != 0x2AB2190u || r_cmin != 0x2AB2038u || r_crat != 0x2AB2530u || r_drat != 0x2AA9240u ||
            r_mpkt != 0x2AB23B8u || r_dmin != 0x2AB2428u || r_drec != 0x2AA90A8u || r_pay != 0x2AB2318u ||
            r_hbw != 0x2AB2460u || r_anc != 0x2AB2000u || r_clks != 0x2AA8CD0u || r_clkf != 0x17743B0u) {
            printf("    ^ REDSTONE CVAR RVA MISMATCH\n");
            bad = 1;
        }
    }

    {
        LocateDiag LD;
        unsigned int ok_dp = find_diag_probes(base, img, &LD);
        printf("[%s] find_diag_probes=%u/%u\n", label, ok_dp, (unsigned int)DP_COUNT);
        if (ok_dp != (unsigned int)DP_COUNT) {
            printf("    ^ DIAG PROBE COUNT MISMATCH\n");
            bad = 1;
        }
        for (i = 0; i < DP_COUNT; i++) {
            unsigned int rva = LD.d[i].found ? (unsigned int)(LD.d[i].patch_addr - base) : 0u;
            printf("  %-22s rva=%08X state=%d\n", g_diag_probes[i].name, rva, LD.d[i].state);
            if (!LD.d[i].found || rva != expect_diag_rva[i] || LD.d[i].state != ST_OLD) {
                printf("    ^ DIAG PROBE RVA/STATE MISMATCH (want %08X)\n", expect_diag_rva[i]);
                bad = 1;
            }
        }
    }

out:
    printf("[%s] %s\n", label, bad ? "FAIL" : "PASS");
    VirtualFree(base, 0, MEM_RELEASE);
    coop_reset_runtime_state();
    return bad;
}

int coop_test_setup_image(const char *path, unsigned char **out_base, unsigned int *out_img, Locate *out_L)
{
    unsigned int img = 0;
    unsigned char *base = coop_test_map_exe(path, &img);
    char err[512] = "";
    if (!base) return 0;
    memset(out_L, 0, sizeof(*out_L));
    coop_cfg_reset_defaults();
    g_enabled = 1;
    g_log_on = 0;
    g_on[G_COOP_NET] = 1;
    g_on[G_COOP_SYNC] = 1;
    coop_reset_runtime_state();
    if (!coop_find_core(base, img, out_L, err, sizeof(err))) {
        printf("[unit] find_core failed: %s\n", err);
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 0;
    }
    *out_base = base;
    *out_img = img;
    return 1;
}

static int test_coop_cfg_schema_roundtrip(void)
{
    int bad = 0;

    g_coop_send_rate_hz = 120;
    g_coop_budget_mult = 8;
    g_coop_interp_delay_ms = 90;
    g_coop_auto_buffer = 0;
    g_coop_auto_buffer_max_ms = 280;
    g_on[G_COOP_NET] = 0;
    g_on[G_COOP_SYNC] = 0;
    coop_cfg_reset_defaults();
    if (g_on[G_COOP_NET] != 1 || g_on[G_COOP_SYNC] != 1 || g_coop_send_rate_hz != 60 || g_coop_budget_mult != 4 ||
        g_coop_interp_delay_ms != 50 || g_coop_auto_buffer != 1 || g_coop_auto_buffer_max_ms != 260) {
        printf("  [Schema] reset_defaults mismatch\n");
        bad = 1;
    }

    coop_parse_ini(g_default_ini, (DWORD)(sizeof(g_default_ini) - 1));
    coop_cfg_apply_constraints();
    if (memcmp(&g_coop_cfg, &g_coop_cfg_defaults, sizeof(g_coop_cfg)) != 0) {
        printf("  [Schema] coop default INI roundtrip mismatch\n");
        bad = 1;
    }

    {
        static const char custom[] = "CoopSendRateHz=10\r\n"
                                     "CoopBudgetMult=99\r\n"
                                     "CoopUpstreamDelayMs=150\r\n"
                                     "CoopAutoBuffer=0\r\n"
                                     "CoopAutoBufferMaxMs=250\r\n"
                                     "CoopInterpDelayMs=115\r\n";
        coop_cfg_reset_defaults();
        coop_parse_ini(custom, (DWORD)(sizeof(custom) - 1));
        coop_cfg_apply_constraints();
        if (g_coop_send_rate_hz != 20 || g_coop_budget_mult != 4 || g_coop_upstream_delay_ms != 150 ||
            g_coop_auto_buffer != 0 || g_coop_auto_buffer_max_ms != 250 || g_coop_interp_delay_ms != 115) {
            printf("  [Schema] custom clamp failed (rate=%d budget=%d up=%d auto=%d max=%d interp=%d)\n",
                   g_coop_send_rate_hz, g_coop_budget_mult, g_coop_upstream_delay_ms, g_coop_auto_buffer,
                   g_coop_auto_buffer_max_ms, g_coop_interp_delay_ms);
            bad = 1;
        }
    }

    coop_cfg_reset_defaults();
    printf("[unit] test_coop_cfg_schema_roundtrip -> %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_coop_wx_and_caves(const char *path)
{
    unsigned char *base = NULL;
    unsigned int img = 0, used = 0;
    Locate L;
    CoopMem mem;
    CoopCaveSet C;
    MEMORY_BASIC_INFORMATION mbi;
    char err[256] = "";
    int bad = 0;

    if (!coop_test_setup_image(path, &base, &img, &L)) return 1;
    if (!coop_alloc_wx(base, &L, &mem)) {
        printf("[unit] coop_alloc_wx failed\n");
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }

    coop_fill_consts(&mem);
    if (!coop_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err))) {
        printf("[unit] coop_emit_all_caves failed: %s\n", err);
        bad = 1;
    }
    if (!sr_wx_protect_code_rx(&mem)) {
        printf("[unit] sr_wx_protect_code_rx failed\n");
        bad = 1;
    }
    if (!VirtualQuery(mem.code, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_EXECUTE_READ) {
        printf("[unit] W^X code protect mismatch (got 0x%lx)\n", mbi.Protect);
        bad = 1;
    }
    if (!VirtualQuery(mem.consts, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_READWRITE) {
        printf("[unit] W^X consts protect mismatch (got 0x%lx)\n", mbi.Protect);
        bad = 1;
    }
    if (!VirtualQuery(mem.state, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_READWRITE) {
        printf("[unit] W^X state protect mismatch (got 0x%lx)\n", mbi.Protect);
        bad = 1;
    }
    if (!C.cCOOP_TS_RECV || !C.cCOOP_TS_SLEW || !C.cCOOP_SEND_RATE || !C.cCOOP_DELAY_UP || !C.cCOOP_CARGO_TELEPORT ||
        !C.cCOOP_REMOTE_DRIVE || !C.cCOOP_ADDON_INTERP || !C.cCOOP_REMOTE_BRAKE || !C.cCOOP_OWN_DEADLOCK ||
        !C.cCOOP_OWN_ACQUIRE || !C.cCOOP_OWN_HOLD || !C.cCOOP_REPL_FAIR_Q || !C.cCOOP_REPL_DEDUP ||
        !C.cCOOP_TRAILER_STIFF || !C.cCOOP_RS_MQ1_FLAG || !C.cCOOP_RS_MQ2_FLAG || !C.cCOOP_RS_MQ_HAS_UNSENT ||
        !C.cCOOP_RS_MQ1_GATE) {
        printf("[unit] expected coop cave pointer missing\n");
        bad = 1;
    }

    if (!bad) bad |= test_coop_strict_tp_cave(C.cCOOP_STRICT_TP, L.s[S_COOP_TELEPORT_GUARD].site);
    printf("[unit] test_coop_wx_and_caves: used=%u/%u B -> %s\n", used, COOP_CODE_PAGE_SIZE, bad ? "FAIL" : "PASS");
    sr_wx_free(&mem);
    VirtualFree(base, 0, MEM_RELEASE);
    coop_reset_runtime_state();
    return bad;
}

static int test_coop_txn_roundtrip(const char *path)
{
    unsigned char *base = NULL, *orig_snap = NULL;
    unsigned int img = 0, used = 0;
    Locate L;
    CoopMem mem;
    CoopCaveSet C;
    SrPatchTxn txn;
    SrPatchRecord recs[COOP_TXN_CAP];
    char err[256] = "";
    int bad = 0;

    if (!coop_test_setup_image(path, &base, &img, &L)) return 1;
    orig_snap = (unsigned char *)malloc(img);
    if (!orig_snap) {
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }
    memcpy(orig_snap, base, img);

    if (!coop_alloc_wx(base, &L, &mem)) {
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }
    coop_fill_consts(&mem);
    if (!coop_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || !sr_wx_protect_code_rx(&mem) ||
        !coop_txn_prepare(&L, &mem, &C, &txn, recs, COOP_TXN_CAP)) {
        printf("[unit] coop_txn_prepare failed: %s\n", err);
        sr_wx_free(&mem);
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }

    if (!coop_txn_commit(&txn, 0) || txn.applied != (unsigned int)S_COUNT || txn.failed != 0u) {
        printf("[unit] coop_txn_commit failed (applied=%u failed=%u)\n", txn.applied, txn.failed);
        bad = 1;
    }
    if (L.s[S_COOP_TS_SLEW].site[0] != 0xE9u || L.s[S_COOP_DELAY_UP].site[0] != 0xE9u ||
        L.s[S_COOP_REMOTE_BRAKE].site[0] != 0xE9u || L.s[S_COOP_NULL_SLOT_5B_GUARD].site[0] != 0xE9u ||
        L.s[S_COOP_PEER_OOB_5C_GUARD].site[1] != 0x42u || L.s[S_COOP_OWN_DEADLOCK].site[0] != 0xE9u ||
        L.s[S_COOP_OWN_ACQUIRE].site[0] != 0xE9u || L.s[S_COOP_OWN_HOLD].site[0] != 0xE9u ||
        L.s[S_COOP_REPL_FAIR_Q].site[0] != 0xE9u || L.s[S_COOP_REPL_DEDUP].site[0] != 0xE9u ||
        L.s[S_COOP_TRAILER_STIFF].site[0] != 0xE9u || L.s[S_COOP_RS_MQ1_FLAG].site[0] != 0xE9u ||
        L.s[S_COOP_RS_MQ2_FLAG].site[0] != 0xE9u || L.s[S_COOP_RS_MQ_HAS_UNSENT].site[0] != 0xE9u ||
        L.s[S_COOP_RS_MQ1_GATE].site[0] != 0xE9u || L.s[S_COOP_DELAY_TRUCK].site[2] != 50u) {
        printf("[unit] committed coop patch spot-check failed\n");
        bad = 1;
    }
    if (!coop_txn_unpatch(&txn, &mem, 0) || txn.applied != 0u || memcmp(base, orig_snap, img) != 0) {
        printf("[unit] coop_txn_unpatch failed pristine restore (applied=%u)\n", txn.applied);
        bad = 1;
    }

    if (!bad && txn.count < COOP_TXN_CAP) {
        uint8_t dummy[4] = { 1, 2, 3, 4 };
        recs[txn.count].site_idx = 999;
        recs[txn.count].addr = (unsigned char *)(uintptr_t)0x10000u;
        recs[txn.count].len = 4u;
        recs[txn.count].kind = SR_PK_INLINE;
        coop_m_copy(recs[txn.count].patched, dummy, 4u);
        txn.count++;
        if (sr_txn_commit(&txn, 0)) {
            printf("[unit] expected forced failure to return 0\n");
            bad = 1;
        }
        if (txn.applied != 0u || memcmp(base, orig_snap, img) != 0) {
            printf("[unit] rollback after commit failure did not restore image!\n");
            bad = 1;
        }
    }

    printf("[unit] test_coop_txn_roundtrip -> %s\n", bad ? "FAIL" : "PASS");
    sr_wx_free(&mem);
    free(orig_snap);
    VirtualFree(base, 0, MEM_RELEASE);
    coop_reset_runtime_state();
    return bad;
}

static LONG g_test_coop_inflight_observed;
static void test_coop_inflight_mock_unreg(void *mesh, uint32_t peer_id)
{
    (void)mesh;
    (void)peer_id;
    volatile LONG *p = __atomic_load_n(&g_coop_inflight_ptr, __ATOMIC_ACQUIRE);
    g_test_coop_inflight_observed = p ? __atomic_load_n(p, __ATOMIC_ACQUIRE) : -1;
}

static int test_coop_hot_reload(const char *path)
{
    unsigned char *base = NULL, *orig_snap = NULL;
    unsigned int img = 0, used = 0;
    Locate L;
    CoopMem mem;
    CoopCaveSet C;
    SrPatchTxn txn;
    SrPatchRecord recs[COOP_TXN_CAP];
    CoopTopology cur_topo;
    int ab_bypassed = 0, dirty_bypass = 0;
    char err[256] = "";
    int bad = 0;

    if (!coop_test_setup_image(path, &base, &img, &L)) return 1;
    orig_snap = (unsigned char *)malloc(img);
    if (!orig_snap) {
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }
    memcpy(orig_snap, base, img);

    if (!coop_alloc_wx(base, &L, &mem)) {
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }
    coop_fill_consts(&mem);
    if (!coop_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || !sr_wx_protect_code_rx(&mem) ||
        !coop_txn_prepare(&L, &mem, &C, &txn, recs, COOP_TXN_CAP) || !coop_txn_commit(&txn, 0)) {
        printf("[unit] coop hot_reload init failed: %s\n", err);
        sr_wx_free(&mem);
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }
    coop_capture_topology(&cur_topo);

    for (int strict = 0; strict <= 1; strict++) {
        unsigned char *guard = L.s[S_COOP_TELEPORT_GUARD].site;
        g_coop_strict_teleport = strict;
        if (coop_hot_apply_config(&L, &mem, &txn, recs, COOP_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
                COOP_HR_REPATCHED ||
            (strict ? guard[0] != 0xE9 : !hexcmp(guard, "9090909084c07410", 8))) {
            printf("[unit] strict teleport toggle failed: %d\n", strict);
            bad = 1;
        }
    }

    /* Restore all but the final site, then reload the same topology. */
    {
        unsigned int expected = txn.count;
        sr_txn_restore(&txn, expected ? expected - 1u : 0u);
        if (expected < 2u || txn.applied != 1u ||
            coop_hot_apply_config(&L, &mem, &txn, recs, COOP_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
                COOP_HR_REPATCHED ||
            txn.count != expected || txn.applied != expected) {
            printf("[unit] coop partial unload reload: %u/%u\n", txn.applied, expected);
            bad = 1;
        }
        for (unsigned int i = 0; i < txn.count; i++) {
            const SrPatchRecord *rec = &txn.recs[i];
            if (!rec->applied || memcmp(rec->addr, rec->patched, rec->len)) bad = 1;
        }
    }

    /* A. Fast non-topology update (including CoopUpstreamDelayMs / CoopAutoBuffer) */
    g_coop_send_rate_hz = 90;
    g_coop_upstream_delay_ms = 25;
    g_coop_auto_buffer = 0;
    g_coop_auto_buffer_max_ms = 240;
    if (coop_hot_apply_config(&L, &mem, &txn, recs, COOP_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
            COOP_HR_FAST_CONSTS ||
        g_coop_eff_upstream_delay_ms != 25u) {
        printf("[unit] expected COOP_HR_FAST_CONSTS & eff_up=25 (got %u)\n", g_coop_eff_upstream_delay_ms);
        bad = 1;
    }

    /* B. Topology change repatch */
    g_on[G_COOP_SYNC] = 0;
    g_coop_budget_mult = 2;
    if (coop_hot_apply_config(&L, &mem, &txn, recs, COOP_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
        COOP_HR_REPATCHED) {
        printf("[unit] expected COOP_HR_REPATCHED\n");
        bad = 1;
    }
    if (txn.applied != 22u ||
        memcmp(L.s[S_COOP_REMOTE_BRAKE].site, orig_snap + (L.s[S_COOP_REMOTE_BRAKE].site - base), 6u) != 0) {
        printf("[unit] expected 22 sites after CoopSyncFix=0 (got %u)\n", txn.applied);
        bad = 1;
    }

    /* C. A/B OFF -> staged -> A/B ON */
    if (!coop_hot_toggle_ab(&L, &mem, &txn, recs, COOP_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
        !ab_bypassed || memcmp(base, orig_snap, img) != 0) {
        printf("[unit] A/B toggle OFF failed\n");
        bad = 1;
    }
    g_on[G_COOP_SYNC] = 1;
    g_coop_interp_delay_ms = 65;
    if (coop_hot_apply_config(&L, &mem, &txn, recs, COOP_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
            COOP_HR_BYPASSED_DEFERRED ||
        !dirty_bypass || memcmp(base, orig_snap, img) != 0) {
        printf("[unit] staged reload while A/B OFF failed\n");
        bad = 1;
    }
    if (!coop_hot_toggle_ab(&L, &mem, &txn, recs, COOP_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
        ab_bypassed || dirty_bypass || L.s[S_COOP_DELAY_TRUCK].site[2] != 65u) {
        printf("[unit] A/B toggle ON resume failed\n");
        bad = 1;
    }

    /* C2. Verify Co-op hook_inflight binding and wrapper tracking during active hook execution */
    {
        volatile LONG *inf = coop_hook_enter();
        if (inf != &coop_state(&mem)->hook_inflight || coop_state(&mem)->hook_inflight != 1) {
            printf("[unit] coop_hook_enter did not increment hook_inflight\n");
            bad = 1;
        }
        coop_hook_leave(inf);
        if (coop_state(&mem)->hook_inflight != 0) {
            printf("[unit] coop_hook_leave did not decrement hook_inflight\n");
            bad = 1;
        }
        g_test_coop_inflight_observed = 0;
        dp_assign_orig(DP_VT_MESH_UNREG_PEER, (unsigned char *)(uintptr_t)&test_coop_inflight_mock_unreg);
        ((void (*)(void *, uint32_t))dp_wrap_ptr(DP_VT_MESH_UNREG_PEER))(NULL, 1u);
        dp_assign_orig(DP_VT_MESH_UNREG_PEER, NULL);
        if (g_test_coop_inflight_observed != 1 || coop_state(&mem)->hook_inflight != 0) {
            printf("[unit] wrapped Co-op hook inflight check failed (observed=%ld after=%ld)\n",
                   (long)g_test_coop_inflight_observed, (long)coop_state(&mem)->hook_inflight);
            bad = 1;
        }
    }

    /* D. Enabled=0 -> full vanilla restore */
    g_enabled = 0;
    if (coop_hot_apply_config(&L, &mem, &txn, recs, COOP_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
            COOP_HR_REPATCHED ||
        txn.applied != 0u || memcmp(base, orig_snap, img) != 0) {
        printf("[unit] Enabled=0 restore failed\n");
        bad = 1;
    }

    printf("[unit] test_coop_hot_reload -> %s\n", bad ? "FAIL" : "PASS");
    sr_wx_free(&mem);
    free(orig_snap);
    VirtualFree(base, 0, MEM_RELEASE);
    coop_reset_runtime_state();
    return bad;
}

#include "tests/ini_reload_ut.inc"
#include "tests/coop_capacity_ut.inc"

int main(int argc, char **argv)
{
    int bad = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 3 && strcmp(argv[1], "--exe") == 0) {
        bad = check(argv[2], "target_exe");
        printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
        return bad ? 1 : 0;
    }
    bad |= check("build/pristine_reconstructed.exe", "pristine");
    bad |= check("build/patched_sim.exe", "patched_sim");
    {
        FILE *f = fopen("dist/SnowRunner_pristine.exe", "rb");
        if (f) {
            fclose(f);
            bad |= check("dist/SnowRunner_pristine.exe", "dist_pristine");
        }
    }
    bad |= test_coop_cfg_schema_roundtrip();
    bad |= test_coop_wx_and_caves("build/pristine_reconstructed.exe");
    bad |= test_coop_txn_roundtrip("build/pristine_reconstructed.exe");
    bad |= test_coop_hot_reload("build/pristine_reconstructed.exe");
    bad |= test_coop_diag_ring_and_rules();
    bad |= test_coop_diag_keep_on_toggle("build/pristine_reconstructed.exe");
    bad |= test_coop_phase3_fixes_ut();
    bad |= test_hot_candidate(coop_parse_ini, coop_parse_hot_ini, "CoopNetFix=1\nEnabled=banana",
                              "CoopCongestionPingMs=60x");
    coop_cfg_reset_defaults();
    bad |= test_coop_capacity();
    printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
