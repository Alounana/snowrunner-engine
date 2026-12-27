#include "coop_test_common.h"

static void ut_diag_rm_tree_w(const WCHAR *path)
{
    WCHAR pat[MAX_PATH + 64];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;
    _snwprintf(pat, sizeof(pat) / sizeof(pat[0]) - 1, L"%ls\\*", path);
    pat[sizeof(pat) / sizeof(pat[0]) - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            WCHAR sub[MAX_PATH + 64];
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            _snwprintf(sub, sizeof(sub) / sizeof(sub[0]) - 1, L"%ls\\%ls", path, fd.cFileName);
            sub[sizeof(sub) / sizeof(sub[0]) - 1] = 0;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                ut_diag_rm_tree_w(sub);
            } else {
                SetFileAttributesW(sub, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(sub);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(path);
}

static char g_ut_diag_log_buf[16384];
static unsigned int g_ut_diag_log_len = 0u;

static void ut_diag_log_fn(const char *msg)
{
    size_t n;
    if (!msg) return;
    n = strlen(msg);
    if (g_ut_diag_log_len + n + 2u < sizeof(g_ut_diag_log_buf)) {
        memcpy(g_ut_diag_log_buf + g_ut_diag_log_len, msg, n);
        g_ut_diag_log_len += (unsigned int)n;
        g_ut_diag_log_buf[g_ut_diag_log_len++] = '\n';
        g_ut_diag_log_buf[g_ut_diag_log_len] = 0;
    }
}

static const WCHAR *ut_diag_anom_dir(void)
{
    return L"build\\tmp\\test_coop_diag_ut";
}

int test_coop_diag_ring_and_rules(void)
{
    int bad = 0;
    unsigned int i;
    CoopDiagSink sink = { ut_diag_log_fn, NULL, ut_diag_anom_dir, NULL };
    CoopDiagRuntimeCfg dcfg = { 1, 2, 0xFFu, 1000u, 1 };
    CoopDiagEvent ev;
    uint32_t seq;
    HANDLE h_crash;
    WIN32_FIND_DATAW fd;
    HANDLE hf;

    ut_diag_rm_tree_w(ut_diag_anom_dir());
    CreateDirectoryW(L"build\\tmp", NULL);
    g_ut_diag_log_len = 0u;
    g_ut_diag_log_buf[0] = 0;

    sr_coop_diag_init(&sink, &dcfg);
    sr_coop_diag_set_mod_bit(COOP_MOD_BIT_SR_COOP | COOP_MOD_BIT_COOPDIAG, 1);
    sr_coop_diag_set_role_host(1);

    /* 1. Wrap around > 4096 events safely */
    for (i = 0u; i < COOP_DIAG_RING_CAP + 25u; i++) {
        sr_coop_diag_emit(COOP_DOM_MESH, E_MESH_REG_PEER, COOP_SEV_INFO, 0u, DP_VT_MESH_REG_PEER, i, 2u, "wrap_test",
                          COOP_PFMT_NONE, NULL);
    }
    seq = sr_coop_diag_get_write_seq();
    if (seq != COOP_DIAG_RING_CAP + 25u || !sr_coop_diag_read_slot(seq, &ev) ||
        ev.subject_id != COOP_DIAG_RING_CAP + 24u || sr_coop_diag_read_slot(1u, &ev)) {
        printf("[unit] diag ring wraparound check FAILED (seq=%u)\n", seq);
        bad = 1;
    }

    /* 2. Hot-path counters -> 1Hz rollup triggers ANOM rules & S_TICK_1S + per-channel RS */
    g_ut_diag_log_len = 0u;
    g_ut_diag_log_buf[0] = 0;
    {
        int32_t pe = 0;
        int wc = 0;
        sr_coop_diag_stat_rs_send(42u, 1);
        if (sr_coop_diag_stat_rs_rate_ch((uintptr_t)0x1000u, 240, 3100u, 0, &pe, &wc) != 0) bad = 1;
        if (sr_coop_diag_stat_rs_rate_ch((uintptr_t)0x1000u, 240, 3150u, 0, &pe, &wc) != 1 || pe != 240 || wc != 0)
            bad = 1;
        if (sr_coop_diag_stat_rs_rate_ch((uintptr_t)0x2000u, 11, 5500u, 1, &pe, &wc) != 0) bad = 1;
        if (sr_coop_diag_get_smooth_rtt_ms() != 550u || sr_coop_diag_smooth_rtt_at(GetTickCount64() + 5001ULL) != 0u)
            bad = 1;
    }
    for (i = 0u; i < 12u; i++)
        sr_coop_diag_stat_repl_pass2(1, 1);
    sr_coop_diag_stat_repl_pkt(1500u, 1);
    sr_coop_diag_stat_tx_cap(UINT32_MAX);
    sr_coop_diag_stat_tx_cap(0u);
    sr_coop_diag_stat_tx_cap(320u);
    sr_coop_diag_stat_sync_apply(190u, 1, 1, 1);
    sr_coop_diag_stat_sync_playback(1, 180u);
    sr_coop_diag_stat_mesh_peer_cnt(32u);
    sr_coop_diag_tick(GetTickCount64() + 2000ULL);

    if (!strstr(g_ut_diag_log_buf, "tx=3 tx_missing=1 dv_avg100=160") || !strstr(g_ut_diag_log_buf, "[S_TICK_1S]") ||
        !strstr(g_ut_diag_log_buf, "rs_rate=11 rs_cong=1 rtt10=5500") ||
        !strstr(g_ut_diag_log_buf, "[E_RS_UDROP_BURST]") || !strstr(g_ut_diag_log_buf, "[E_REPL_STARVE_BURST]") ||
        !strstr(g_ut_diag_log_buf, "[E_TX_JITTER_SPIKE]")) {
        printf("[unit] diag 1Hz rollup / per-ch RS / anomaly trigger missing in log:\n%s\n", g_ut_diag_log_buf);
        bad = 1;
    }

    /* 2b. Phase 2 #2A / #2B / #4B ownership & parked remote wheel watchdogs */
    g_ut_diag_log_len = 0u;
    g_ut_diag_log_buf[0] = 0;
    sr_coop_diag_own_transfer_start(0x101ULL, 5u, 0);
    sr_coop_diag_own_ack(0x101ULL);
    sr_coop_diag_own_transfer_start(0x202ULL, 7u, 1);
    sr_coop_diag_own_disconnect(7u, 0x202ULL, 1u);
    for (i = 0u; i < 4u; i++) {
        sr_coop_diag_own_switch(0x303ULL, i & 1u);
    }
    for (i = 0u; i < 32u; i++) {
        sr_coop_diag_stat_wheel_wake(0x404ULL, 2, 0.002f);
    }
    sr_coop_diag_tick(GetTickCount64() + 6500ULL);
    if (!strstr(g_ut_diag_log_buf, "[E_OWN_ACK_CLEAR]") || !strstr(g_ut_diag_log_buf, "[E_OWN_TRANSFER_HOLD]") ||
        !strstr(g_ut_diag_log_buf, "[E_OWN_DEADLOCK_2A]") || !strstr(g_ut_diag_log_buf, "[E_OWN_PINGPONG_2B]") ||
        !strstr(g_ut_diag_log_buf, "[E_WHEEL_IDLE_WAKE_4B]") || !strstr(g_ut_diag_log_buf, "widle=")) {
        printf("[unit] Phase 2 #2A/#2B/#4B rules missing in log:\n%s\n", g_ut_diag_log_buf);
        bad = 1;
    }

    /* 2c. Extended RS/RX/Hitch counters + E_SYS_FRAME_HITCH */
    g_ut_diag_log_len = 0u;
    g_ut_diag_log_buf[0] = 0;
    sr_coop_diag_note_hitch(0u, 380u, 16u);
    sr_coop_diag_stat_rs_alert(9u);
    sr_coop_diag_stat_rs_data_err();
    sr_coop_diag_stat_rs_timeout();
    sr_coop_diag_stat_rx_unpack_fail();
    sr_coop_diag_stat_rx_cargo_bad();
    sr_coop_diag_tick(GetTickCount64() + 9000ULL);
    if (!strstr(g_ut_diag_log_buf, "[E_SYS_FRAME_HITCH]") || !strstr(g_ut_diag_log_buf, "rs_derr=") ||
        !strstr(g_ut_diag_log_buf, "rs_tout=") || !strstr(g_ut_diag_log_buf, "rs_wovf=") ||
        !strstr(g_ut_diag_log_buf, "rx_ufail=") || !strstr(g_ut_diag_log_buf, "rx_cbad=") ||
        !strstr(g_ut_diag_log_buf, "hitch=")) {
        printf("[unit] Extended RS/RX/Hitch metrics missing in log:\n%s\n", g_ut_diag_log_buf);
        bad = 1;
    }

    /* 2d. AlertHub 24-bucket isolation: ev=3 must not throttle ev=4 in same ms */
    g_ut_diag_log_len = 0u;
    g_ut_diag_log_buf[0] = 0;
    coop_diag_hooks_reset();
    g_on[G_COOP_DIAG] = 1;
    coop_probe_rs_alert_hub(NULL, 100, 0u, 3u);
    coop_probe_rs_alert_hub(NULL, 100, 0u, 4u);
    if (!strstr(g_ut_diag_log_buf, "[E_RS_ALERT_OTHER]") || !strstr(g_ut_diag_log_buf, "[E_RS_ANCIENT_PKT]")) {
        printf("[unit] AlertHub 24-bucket isolation failed (ev=4 suppressed by ev=3):\n%s\n", g_ut_diag_log_buf);
        bad = 1;
    }

    /* 2e. Rejoin-rejection event names, zombie-slot invariants, and MM/PartyMM probe logs */
    if (strcmp(sr_coop_diag_event_name(E_MM_JOIN_WARN), "E_MM_JOIN_WARN") != 0 ||
        strcmp(sr_coop_diag_event_name(E_PARTY_MM_STATE), "E_PARTY_MM_STATE") != 0 ||
        strcmp(sr_coop_diag_event_name(E_MESH_JOIN_REJECT), "E_MESH_JOIN_REJECT") != 0 ||
        strcmp(sr_coop_diag_event_name(E_MESH_JOIN_DUP_ADDR), "E_MESH_JOIN_DUP_ADDR") != 0 ||
        strcmp(sr_coop_diag_event_name(E_MESH_JOIN_FAIL_PEER), "E_MESH_JOIN_FAIL_PEER") != 0 ||
        strcmp(sr_coop_diag_event_name(E_MESH_ZOMBIE_SLOT), "E_MESH_ZOMBIE_SLOT") != 0) {
        printf("[unit] rejoin-reject event name mapping failed\n");
        bad = 1;
    }
    if (coop_diag_check_mesh_zombie(0x05u, 2u, 2u) != 0u || coop_diag_check_mesh_zombie(0x05u, 1u, 1u) != 1u ||
        coop_diag_check_mesh_zombie(0x01u, 1u, 2u) != 2u || coop_diag_check_mesh_zombie(0u, 99u, 0u) != 0u) {
        printf("[unit] coop_diag_check_mesh_zombie invariants failed\n");
        bad = 1;
    }
    if (coop_diag_check_repl_zombie(4u, 4u, 1u, 1) != 0u || coop_diag_check_repl_zombie(5u, 4u, 2u, 0) != 4u ||
        coop_diag_check_repl_zombie(2u, 4u, 32u, 1) != 8u) {
        printf("[unit] coop_diag_check_repl_zombie invariants failed\n");
        bad = 1;
    }
    g_ut_diag_log_len = 0u;
    g_ut_diag_log_buf[0] = 0;
    coop_diag_hooks_reset();
    g_on[G_COOP_DIAG] = 1;
    coop_probe_mm_join_warn(NULL, 1u, 0);
    coop_probe_party_mm_state(NULL, 2);
    if (!strstr(g_ut_diag_log_buf, "[E_MM_JOIN_WARN]") || !strstr(g_ut_diag_log_buf, "JOIN_DISABLED") ||
        !strstr(g_ut_diag_log_buf, "[E_PARTY_MM_STATE]") || !strstr(g_ut_diag_log_buf, "JOIN_MATCH_FAILED")) {
        printf("[unit] MM/PartyMM rejoin probes did not emit expected log tags:\n%s\n", g_ut_diag_log_buf);
        bad = 1;
    }

    /* 2f. Auto-export exponential backoff (10s -> 30s -> 60s -> 180s) & per-session cap (12) */
    {
        uint64_t t_exp = 1000000ULL;
        int k;
        if (sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp) != 1 ||
            sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 9000ULL) != 0 ||
            sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 10000ULL) != 1 ||
            sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 20000ULL) != 1 ||
            sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 45000ULL) != 0 ||
            sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 50000ULL) != 1 ||
            sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 80000ULL) != 1 ||
            sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 130000ULL) != 0 ||
            sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 140000ULL) != 1) {
            printf("[unit] diag exponential backoff ladder failed\n");
            bad = 1;
        }
        t_exp += 200000ULL;
        for (k = 6; k < 12; k++) {
            t_exp += 200000ULL;
            if (sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp) != 1) {
                printf("[unit] diag backoff blocked before 12-export cap at k=%d\n", k);
                bad = 1;
                break;
            }
        }
        if (sr_coop_diag_check_export_budget(E_SYNC_TELEPORT, t_exp + 1000000ULL) != 0) {
            printf("[unit] diag per-session 12-export cap did not stop 13th export\n");
            bad = 1;
        }
    }

    /* More interleaved classes than the old FIFO. No budget can reset by eviction. */
    for (unsigned round = 0; round < 13; ++round) {
        for (uint16_t id = 0x0210; id < 0x0224; ++id) {
            uint64_t now = 500000000000ULL + round * 200000ULL + id * 5000ULL;
            if (sr_coop_diag_check_export_budget(id, now) != (round < 12)) bad = 1;
        }
    }
    if (sr_coop_diag_check_export_budget(0xffff, 123)) bad = 1;

    /* 3. CRIT #5B immediate JSONL export */
    sr_coop_diag_emit(COOP_DOM_MESH, E_REPL_NULL_SLOT_5B, COOP_SEV_CRIT, COOP_EVF_KNOWN_BUG, DP_VT_REPL_NODE_DISC, 7u,
                      4u, "idx=7 cap=4 nonce=0", COOP_PFMT_NONE, NULL);

    hf = FindFirstFileW(L"build\\tmp\\test_coop_diag_ut\\coop_anom_*_E_REPL_NULL_SLOT_5B_*.jsonl", &fd);
    if (hf == INVALID_HANDLE_VALUE) {
        printf("[unit] diag CRIT #5B JSONL export missing\n");
        bad = 1;
    } else {
        FindClose(hf);
    }

    /* 4. Lock-free crash tail dump to file */
    h_crash = CreateFileW(L"build\\tmp\\test_coop_diag_ut\\crash_tail.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h_crash == INVALID_HANDLE_VALUE) {
        bad = 1;
    } else {
        DWORD fsz;
        sr_coop_diag_dump_recent_to_handle(h_crash);
        fsz = GetFileSize(h_crash, NULL);
        CloseHandle(h_crash);
        if (fsz < 128u) {
            printf("[unit] diag crash tail dump too small (%lu)\n", (unsigned long)fsz);
            bad = 1;
        }
    }

    /* 5. S_PEER_5S per-channel RTT + unthrottled alert stats + single-player silence */
    if (strcmp(sr_coop_diag_event_name(S_PEER_5S), "S_PEER_5S") != 0) {
        printf("[unit] S_PEER_5S event name mismatch\n");
        bad = 1;
    }
    {
        ULONGLONG t_base, t_mid;
        sr_coop_diag_init(&sink, &dcfg);
        sr_coop_diag_set_mod_bit(COOP_MOD_BIT_SR_COOP | COOP_MOD_BIT_COOPDIAG, 1);
        sr_coop_diag_set_role_host(1);
        g_ut_diag_log_len = 0u;
        g_ut_diag_log_buf[0] = 0;

        t_base = GetTickCount64();
        /* Single-player silence: zero active channels & zero alerts -> no S_PEER_5S */
        sr_coop_diag_tick(t_base + 6000ULL);
        if (strstr(g_ut_diag_log_buf, "[S_PEER_5S]")) {
            printf("[unit] S_PEER_5S emitted in single-player silence:\n%s\n", g_ut_diag_log_buf);
            bad = 1;
        }

        /* Active multi-peer: 2 channels + asymmetric alert intensities */
        sr_coop_diag_init(&sink, &dcfg);
        sr_coop_diag_set_mod_bit(COOP_MOD_BIT_SR_COOP | COOP_MOD_BIT_COOPDIAG, 1);
        sr_coop_diag_set_role_host(1);
        g_ut_diag_log_len = 0u;
        g_ut_diag_log_buf[0] = 0;
        t_mid = GetTickCount64();
        (void)sr_coop_diag_stat_rs_rate_ch((uintptr_t)0x1111u, 120, 5156u, 0, NULL, NULL);
        (void)sr_coop_diag_stat_rs_rate_ch((uintptr_t)0x2222u, 120, 5828u, 0, NULL, NULL);
        sr_coop_diag_stat_rs_alert_ch(0u, 7u, 4u);
        sr_coop_diag_stat_rs_alert_ch(1u, 7u, 14u);
        sr_coop_diag_stat_rs_alert_ch(1u, 8u, 18u);
        sr_coop_diag_tick(t_mid + 5000ULL);
        if (!strstr(g_ut_diag_log_buf, "[S_PEER_5S]") || !strstr(g_ut_diag_log_buf, "00001111:5156/120/0") ||
            !strstr(g_ut_diag_log_buf, "00002222:5828/120/0") ||
            !strstr(g_ut_diag_log_buf, "alerts=0:1/40/4/0/0/0;1:2/160/18/0/0/0")) {
            printf("[unit] S_PEER_5S per-channel telemetry mismatch:\n%s\n", g_ut_diag_log_buf);
            bad = 1;
        }
    }

    sr_coop_diag_shutdown();
    ut_diag_rm_tree_w(ut_diag_anom_dir());
    printf("[unit] test_coop_diag_ring_and_rules -> %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

int test_coop_diag_keep_on_toggle(const char *path)
{
    unsigned char *base = NULL, *orig_snap = NULL;
    unsigned int img = 0, used = 0;
    Locate L;
    LocateDiag LD;
    CoopMem mem;
    CoopCaveSet C;
    CoopDiagCaveSet DC;
    SrPatchTxn txn, diag_txn;
    SrPatchRecord recs[COOP_TXN_CAP], diag_recs[COOP_DIAG_TXN_CAP];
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

    g_on[G_COOP_DIAG] = 1;
    g_coop_diag_keep_on_toggle = 1;
    if (find_diag_probes(base, img, &LD) != (unsigned int)DP_COUNT || !coop_alloc_wx(base, &L, &mem)) {
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }

    coop_fill_consts(&mem);
    if (!coop_emit_all_caves_ex(&L, &LD, &mem, &C, &DC, &used, err, sizeof(err)) || !sr_wx_protect_code_rx(&mem) ||
        !coop_txn_prepare(&L, &mem, &C, &txn, recs, COOP_TXN_CAP) ||
        !coop_diag_txn_prepare(&LD, &DC, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP) || !coop_txn_commit(&txn, 0) ||
        !coop_txn_commit_labeled(&diag_txn, 0, 1)) {
        printf("[unit] keep_on_toggle setup failed: %s\n", err);
        sr_wx_free(&mem);
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        coop_reset_runtime_state();
        return 1;
    }
    coop_capture_topology(&cur_topo);

    if (txn.applied != (unsigned int)S_COUNT || diag_txn.applied != (unsigned int)DP_COUNT) {
        printf("[unit] keep_on_toggle applied count mismatch (fix=%u diag=%u)\n", txn.applied, diag_txn.applied);
        bad = 1;
    }

    sr_txn_restore(&diag_txn, DP_COUNT - 1u);
    if (diag_txn.applied != 1u ||
        coop_hot_apply_config_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                 &cur_topo, &ab_bypassed, &dirty_bypass, 0) != COOP_HR_REPATCHED ||
        diag_txn.applied != DP_COUNT || txn.applied != S_COUNT) {
        printf("[unit] partial diagnostic reload failed\n");
        bad = 1;
    }

    /* Force emission failure after the old sites are restored and code becomes RW. */
    {
        SIZE_T capacity = mem.code_size;
        MEMORY_BASIC_INFORMATION page = { 0 };
        int previous = g_on[G_COOP_SYNC];
        g_on[G_COOP_SYNC] = 0;
        mem.code_size = 1;
        if (coop_hot_apply_config_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                     &cur_topo, &ab_bypassed, &dirty_bypass, 0) != COOP_HR_FAIL ||
            txn.applied || diag_txn.applied || !VirtualQuery(mem.code, &page, sizeof(page)) ||
            page.Protect != PAGE_READWRITE ||
            !coop_hot_toggle_ab_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                   &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            !ab_bypassed) {
            printf("[unit] coop emission failure setup failed\n");
            bad = 1;
        }
        if (coop_hot_toggle_ab_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                  &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            !ab_bypassed || txn.applied || diag_txn.applied || coop_get_eff_send_hz() || memcmp(base, orig_snap, img)) {
            printf("[unit] coop unsafe resume: applied=%u dirty=%d\n", txn.applied, dirty_bypass);
            bad = 1;
        }
        mem.code_size = capacity;
        if (!coop_hot_toggle_ab_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                   &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            ab_bypassed || dirty_bypass || !txn.applied || txn.applied != txn.count || diag_txn.applied != DP_COUNT ||
            !VirtualQuery(mem.code, &page, sizeof(page)) || page.Protect != PAGE_EXECUTE_READ) {
            printf("[unit] coop rebuild retry failed\n");
            bad = 1;
        }
        g_on[G_COOP_SYNC] = previous;
        if (coop_hot_apply_config_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                     &cur_topo, &ab_bypassed, &dirty_bypass, 0) != COOP_HR_REPATCHED)
            bad = 1;
    }

    /* Toggle OFF with CoopDiagKeepOnToggle=1: fixes unpatch, diag stays armed */
    if (!coop_hot_toggle_ab_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                               &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
        !ab_bypassed || txn.applied != 0u || diag_txn.applied != (unsigned int)DP_COUNT) {
        printf("[unit] keep_on_toggle OFF failed (fix=%u diag=%u)\n", txn.applied, diag_txn.applied);
        bad = 1;
    }

    if (coop_get_eff_send_hz() || coop_get_eff_total_buffer_ms()) bad = 1;

    /* Toggle ON -> full repatch/resume */
    if (!coop_hot_toggle_ab_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                               &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
        ab_bypassed || txn.applied != (unsigned int)S_COUNT || diag_txn.applied != (unsigned int)DP_COUNT) {
        printf("[unit] keep_on_toggle ON failed (fix=%u diag=%u)\n", txn.applied, diag_txn.applied);
        bad = 1;
    }

    for (int off = 0; off < 2; ++off) {
        if (off && !coop_hot_toggle_ab_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs,
                                          COOP_DIAG_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0))
            bad = 1;
        g_enabled = 0;
        if (coop_hot_apply_config_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                     &cur_topo, &ab_bypassed, &dirty_bypass, 0) == COOP_HR_FAIL)
            bad = 1;
        for (int j = 0; j < 2; ++j) {
            if (coop_hot_toggle_ab_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                      &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
                txn.count || diag_txn.count || ab_bypassed || memcmp(base, orig_snap, img))
                bad = 1;
        }
        g_enabled = 1;
        if (coop_hot_apply_config_ex(&L, &LD, &mem, &txn, recs, COOP_TXN_CAP, &diag_txn, diag_recs, COOP_DIAG_TXN_CAP,
                                     &cur_topo, &ab_bypassed, &dirty_bypass, 0) != COOP_HR_REPATCHED ||
            txn.applied != S_COUNT || diag_txn.applied != DP_COUNT)
            bad = 1;
    }

    /* Clean unpatch restores exact pristine image */
    coop_txn_unpatch(&diag_txn, &mem, 0);
    coop_txn_unpatch(&txn, &mem, 0);
    if (memcmp(base, orig_snap, img) != 0) {
        printf("[unit] keep_on_toggle full unpatch restore mismatch!\n");
        bad = 1;
    }

    printf("[unit] test_coop_diag_keep_on_toggle: used=%u/%u B -> %s\n", used, COOP_CODE_PAGE_SIZE,
           bad ? "FAIL" : "PASS");
    sr_wx_free(&mem);
    free(orig_snap);
    VirtualFree(base, 0, MEM_RELEASE);
    coop_reset_runtime_state();
    return bad;
}
