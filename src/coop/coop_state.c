#define SR_CFG_IMPL
#include "coop_internal.h"

/* ------------------------------------------------------------------ */
/* Declarative patch site & diagnostic probe descriptor tables        */
/* ------------------------------------------------------------------ */
const CoopSiteDesc g_coop_sites[S_COUNT] = {
    [S_COOP_TS_RECV] = { "COOP_ts_recv",
                         "49 8D 8D E0 00 00 00 44 8B BD 90 00 00 00 45 8B C7 48 8B 54 24 60 ?? ?? ?? ?? ?? 49 8D 4E 10",
                         22, G_COOP_NET },
    [S_COOP_TS_SLEW] = { "COOP_ts_slew", "80 3A 00 74 34 ?? ?? ?? ?? ?? ?? 3B C1 7E 15 42 8D 0C 51 45 33 DB 89 4A 08",
                         5, G_COOP_NET },
    [S_COOP_SEND_RATE] = { "COOP_send_rate",
                           "83 7E 30 20 0F 82 50 01 00 00 44 8B C5 48 8B D6 49 8B CD ?? ?? ?? ?? ?? 4D 8B 8D E0 00 00 "
                           "00",
                           19, G_COOP_NET },
    [S_COOP_BUDGET_P1] = { "COOP_budget_p1",
                           "89 91 28 01 00 00 48 89 81 10 01 00 00 41 C7 43 1C ?? ?? ?? ?? 49 8B 43 18 48 89 81 18 01 "
                           "00 00",
                           13, G_COOP_NET },
    [S_COOP_BUDGET_P2] = { "COOP_budget_p2",
                           "49 8B 43 18 48 89 81 18 01 00 00 41 C7 43 1C ?? ?? ?? ?? 49 8B 43 18 48 89 81 20 01 00 00",
                           11, G_COOP_NET },
    [S_COOP_DELAY_UP] = { "COOP_delay_up", "48 85 C0 0F 84 DD 00 00 00 8B 40 08 ?? ?? ?? ?? ?? ?? ?? 41 83 FE FF", 12,
                          G_COOP_NET },
    [S_COOP_TELEPORT_GUARD] = { "COOP_teleport_guard",
                                "48 8B 56 30 48 8B 4C 24 58 E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 44 24 58 83 "
                                "78 58 00 75 05 45 32 E4 EB 03 41 B4 01",
                                14, G_COOP_NET },
    [S_COOP_CARGO_TELEPORT] = { "COOP_cargo_teleport",
                                "48 C7 C6 F4 FF FF FF 49 2B F5 ?? ?? ?? ?? ?? ?? ?? 4C 8B 6D 80 48 8B BD C0 09 00 00",
                                10, G_COOP_NET },
    [S_COOP_OWN_SEQ_OLD] = { "COOP_own_seq_old",
                             "48 8D 50 04 49 0F 44 D6 0F B7 02 2B C8 FF C9 ?? ?? ?? ?? ?? ?? ?? ?? BC 00 00 00 66 44 "
                             "89 02 49",
                             15, G_COOP_NET },
    [S_COOP_OWN_SEQ_NEW] = { "COOP_own_seq_new",
                             "0F B7 CB 49 0F 44 D6 0F B7 02 2B C8 FF C9 ?? ?? ?? ?? ?? ?? ?? 65 8B 4E 08 4C 8D 45", 14,
                             G_COOP_NET },
    [S_COOP_REMOTE_DRIVE] = { "COOP_remote_drive",
                              "48 8B F1 48 8B 49 30 ?? ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? 0F 2F 35 ?? ?? ?? ?? 0F 82",
                              7, G_COOP_SYNC },
    [S_COOP_ADDON_INTERP] = { "COOP_addon_interp",
                              "FF C3 3B 9D F0 00 00 00 0F 82 4F FF FF FF 49 8B D6 48 8D 4C 24 40 ?? ?? ?? ?? ?? 90 48 "
                              "8D 4D 40 E8",
                              22, G_COOP_SYNC },
    [S_COOP_DELAY_TRUCK] = { "COOP_delay_truck",
                             "44 38 B8 4A 07 00 00 0F 84 ?? ?? ?? ?? 8B 7A 08 83 EF ?? 45 38 B8 E8 01 00 00 74 0E", 16,
                             G_COOP_SYNC },
    [S_COOP_DELAY_PHYS1] = { "COOP_delay_phys1",
                             "48 8D 4B 70 49 8B D0 E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? 8B 56 08 83 EA ?? 41 3B D1 72 5F 41 "
                             "2B D1 66 0F 6E CA",
                             20, G_COOP_SYNC },
    [S_COOP_DELAY_PHYS2] = { "COOP_delay_phys2",
                             "48 81 C4 A0 00 00 00 5F E9 ?? ?? ?? ?? 41 8B 53 08 83 EA ?? 3B D1 72 6A 2B D1 66 0F 6E "
                             "CA",
                             17, G_COOP_SYNC },
    [S_COOP_REMOTE_SHIFT] = { "COOP_remote_shift",
                              "F3 0F 11 81 D8 00 00 00 48 8B 49 30 ?? ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? 48 89 9C 24 "
                              "08 01 00 00",
                              12, G_COOP_SYNC },
    [S_COOP_REMOTE_BRAKE] = { "COOP_remote_brake",
                              "48 8B 41 30 48 8B F1 0F 29 B4 24 80 00 00 00 0F 57 DB 44 0F 29 44 24 60 ?? ?? ?? ?? ?? "
                              "?? C1 EA 09 F6 C2 01 74 08",
                              24, G_COOP_SYNC },
    [S_COOP_RS_UDROP_GUARD] = { "COOP_rs_udrop_guard",
                                "7C 08 49 8B CE E8 7E 3E 00 00 ?? ?? ?? ?? ?? ?? ?? 85 C0 74 15 41 01 86 74 14 10 00 "
                                "45 89 BE 08",
                                10, G_COOP_NET },
    [S_COOP_REMOTE_WHEEL_SLEEP] = { "COOP_remote_wheel_sleep",
                                    "49 8B 86 C8 02 00 00 48 8B 58 18 ?? ?? ?? ?? ?? ?? ?? ?? 48 8D 8B 50 01 00 00 48 "
                                    "8B 01 48 8D 55 80 FF 90",
                                    11, G_COOP_SYNC },
    [S_COOP_NULL_SLOT_5B_GUARD] = { "COOP_null_slot_5b",
                                    "44 8B CA 41 C1 E9 05 8B C2 83 E0 1F ?? ?? ?? ?? ?? ?? ?? 49 03 8F 80 00 00 00 48 "
                                    "8D 41 34 41 BA 30 00 00 00",
                                    12, G_COOP_NET },
    [S_COOP_PEER_OOB_5C_GUARD] = { "COOP_peer_oob_5c",
                                   "4C 8B C0 49 63 87 D8 11 00 00 83 F8 20 7D ?? 48 8D 14 C5 56 03 00 00 48 03 D0 49 "
                                   "8D 0C 97",
                                   13, G_COOP_NET },
    [S_COOP_OWN_DEADLOCK] = { "COOP_own_deadlock",
                              "?? ?? ?? ?? ?? 53 48 83 EC 20 41 83 48 58 02 48 8D 5A 08 48 63 43 08 3B 43 0C 7D 18", 0,
                              G_COOP_NET },
    [S_COOP_OWN_ACQUIRE] = { "COOP_own_acquire",
                             "?? ?? ?? ?? ?? 41 56 41 57 48 8B EC 48 83 EC 58 48 C7 45 D0 FE FF FF FF 41 0F B6 F0 4C "
                             "8B F2 48 8B F9 45 33 FF 44 89 7D 48 48 8B 49 38",
                             0, G_COOP_NET },
    [S_COOP_OWN_HOLD] = { "COOP_own_hold",
                          "4C 39 63 10 0F 84 D2 04 00 00 8B 43 58 24 06 3C 04 0F 85 97 01 00 00 ?? ?? ?? ?? ?? ?? ?? "
                          "?? 89 45 D7",
                          23, G_COOP_NET },
    [S_COOP_REPL_FAIR_Q] = { "COOP_repl_fair_q",
                             "44 38 A5 E0 00 00 00 74 0E ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? C6 84 FE 10 01 00 "
                             "00 01 49 63 40 08",
                             9, G_COOP_NET },
    [S_COOP_REPL_DEDUP] = { "COOP_repl_dedup",
                            "?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D 6C 24 80 48 81 EC 80 "
                            "01 00 00 48 C7 45 70 FE FF FF FF",
                            0, G_COOP_NET },
    [S_COOP_TRAILER_STIFF] = { "COOP_trailer_stiff",
                               "48 8D 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 4C 3B 6D 80 "
                               "0F 84 DD 04 00 00 49 8D 5D 38",
                               14, G_COOP_SYNC },
    [S_COOP_RS_MQ1_FLAG] = { "COOP_rs_mq1_flag",
                             "49 8D 8E B8 12 00 00 8B D8 E8 ?? ?? ?? ?? 3B D8 7F 22 66 0F 1F 44 00 00 ?? ?? ?? ?? ?? "
                             "?? "
                             "48 8B 7F 10 49 8D 8E B8 12 00 00",
                             24, G_COOP_NET },
    [S_COOP_RS_MQ2_FLAG] = { "COOP_rs_mq2_flag",
                             "49 8D 8E B0 14 10 00 8B D8 E8 ?? ?? ?? ?? 3B D8 0F 8F EA 05 00 00 ?? ?? ?? ?? ?? ?? "
                             "48 8B 7F 10 49 8D 8E B0 14 10 00",
                             22, G_COOP_NET },
    [S_COOP_RS_MQ_HAS_UNSENT] = { "COOP_rs_mq_has_unsent",
                                  "?? ?? ?? ?? ?? ?? 48 8B 5B 10 48 8B CE FF C7 E8 ?? ?? ?? ?? 3B F8 7E E8 32 C0 48 8B "
                                  "5C 24 30",
                                  0, G_COOP_NET },
    [S_COOP_RS_MQ1_GATE] = { "COOP_rs_mq1_gate",
                             "?? ?? ?? ?? ?? ?? ?? E8 ?? ?? ?? ?? 85 C0 74 57 49 8D 8E B8 12 00 00 E8 ?? ?? ?? ?? 85 "
                             "C0 74 47 49 8B BE D8 12 00 00",
                             0, G_COOP_NET }
};

_Static_assert(sizeof(g_coop_sites) / sizeof(g_coop_sites[0]) == S_COUNT, "g_coop_sites size mismatch");

const CoopProbeDesc g_diag_probes[DP_COUNT] = {
    { DP_MESH_CASE5_CALL, COOP_DOM_MESH, "DP_mesh_case5_call", DPK_CALL5,
      "48 8B D7 48 8B CE ?? ?? ?? ?? ?? E9 3F 0F 00 00 83 7E 68 20", 6, 1 },
    { DP_MESH_CASE5_UNREG, COOP_DOM_MESH, "DP_mesh_case5_unreg", DPK_CALL5,
      "8B BC 30 8C 01 00 00 8B D3 49 8B CE ?? ?? ?? ?? ?? 83 FF 20 72 2B", 12, 1 },
    { DP_MESH_ADMIT, COOP_DOM_MESH, "DP_mesh_admit", DPK_CALL5,
      "4C 8D 4D 30 44 8B C3 49 8B CE ?? ?? ?? ?? ?? E9 89 01 00 00", 10, 1 },
    { DP_MESH_SEND_DISC, COOP_DOM_MESH, "DP_mesh_send_disc", DPK_CALL5,
      "44 8B C7 8B D3 49 8B CE ?? ?? ?? ?? ?? E9 84 01 00 00 41 3B 5E 68", 8, 1 },
    { DP_SESS_DISCONN, COOP_DOM_MESH, "DP_sess_disconn", DPK_JMP5_PROLOG,
      "?? ?? ?? ?? ?? 55 53 56 57 41 54 41 55 41 57 48 8D 6C 24 F0 48", 0, 1 },
    { DP_VT_REPL_NODE_DISC, COOP_DOM_MESH, "DP_vt_repl_node_disc", DPK_VTABLE8,
      "40 55 53 56 57 41 54 41 56 41 57 48 8D 6C 24 D9 48 81 EC 00 01 00 00 48 C7 45 07 FE FF FF FF", 0, 1 },
    { DP_VT_MESH_REG_PEER, COOP_DOM_MESH, "DP_vt_mesh_reg_peer", DPK_VTABLE8,
      "40 55 53 56 57 41 55 41 56 41 57 48 8D AC 24 90 FE FF FF", 0, 1 },
    { DP_VT_MESH_UNREG_PEER, COOP_DOM_MESH, "DP_vt_mesh_unreg_peer", DPK_VTABLE8,
      "48 89 5C 24 08 48 89 6C 24 18 56 57 41 54 41 56 41 57 48 81 EC C0 00 00 00", 0, 1 },
    { DP_RS_RATE_SET, COOP_DOM_RS, "DP_rs_rate_set", DPK_CALL5,
      "8B D6 49 8B CE ?? ?? ?? ?? ?? 0F 28 B4 24 20 01 00 00 48 81 C4 40 01 00 00", 5, 1 },
    { DP_RS_SEND_LOOP, COOP_DOM_RS, "DP_rs_send_loop", DPK_CALL5,
      "48 8B DA 48 85 DB 74 72 48 8B CB ?? ?? ?? ?? ?? 48 8B 93 88 00 00 00", 11, 1 },
    { DP_REPL_PASS1, COOP_DOM_REPL, "DP_repl_pass1", DPK_CALL5,
      "4C 8D 44 24 48 49 8B D6 48 8B CF ?? ?? ?? ?? ?? 48 83 C3 08 48 FF C6", 11, 1 },
    { DP_REPL_PASS2, COOP_DOM_REPL, "DP_repl_pass2", DPK_CALL5,
      "4C 8D 44 24 48 49 8B D6 48 8B CF ?? ?? ?? ?? ?? 48 83 C3 10 48 83 C6 10", 11, 1 },
    { DP_REPL_FRAG_SEND, COOP_DOM_REPL, "DP_repl_frag_send", DPK_CALL5,
      "8B 95 C8 00 00 00 48 8D 4D 80 ?? ?? ?? ?? ?? 90 44 89 64 24 50 BA 08 00 00 00", 10, 1 },
    { DP_TRUCK_CAPTURE, COOP_DOM_TXCAP, "DP_truck_capture", DPK_CALL5,
      "87 B0 00 00 00 49 8D 56 30 49 8B C9 ?? ?? ?? ?? ?? 45 33 FF 48 8B 8E 00 02 00 00", 12, 1 },
    { DP_APPLY_MODEL, COOP_DOM_SYNC, "DP_apply_model", DPK_CALL5,
      "4C 8B C7 0F 28 CE 48 8B CB ?? ?? ?? ?? ?? 90 89 74 24 70 BA 08 00 00 00", 9, 1 },
    { DP_TRUCK_PLAYBACK, COOP_DOM_SYNC, "DP_truck_playback", DPK_CALL5,
      "74 0E 4C 8B C0 48 8B D3 48 8B CF ?? ?? ?? ?? ?? 48 8B 5C 24 30 48 83 C4 20 5F C3", 11, 1 },
    { DP_OWN_START_GIVE, COOP_DOM_OWN, "DP_own_start_give", DPK_CALL5,
      "4C 8B C6 48 8B D5 48 8B CB ?? ?? ?? ?? ?? 4C 8D 73 28 66 41 FF 06", 9, 1 },
    { DP_OWN_START_YIELD, COOP_DOM_OWN, "DP_own_start_yield", DPK_CALL5,
      "4C 8B C3 48 8B D0 49 8B CE ?? ?? ?? ?? ?? 66 41 FF 46 28 48 8D 4F 38", 9, 1 },
    { DP_OWN_ACK, COOP_DOM_OWN, "DP_own_ack", DPK_JMP5_PROLOG,
      "?? ?? ?? ?? ?? 4C 89 44 24 18 48 89 54 24 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E8 48 81 EC 18 01 "
      "00 00",
      0, 1 },
    { DP_OWN_DISC, COOP_DOM_OWN, "DP_own_disc", DPK_CALL5,
      "E8 09 F3 08 00 41 8B 17 48 8B C8 ?? ?? ?? ?? ?? 49 8D 8E A8 00 00 00", 11, 1 },
    { DP_OWN_REGAIN, COOP_DOM_OWN, "DP_own_regain", DPK_CALL5,
      "80 BE 4A 07 00 00 00 74 08 49 8B CE ?? ?? ?? ?? ?? 48 81 C4 60 01 00 00", 12, 1 },
    { DP_OWN_REMOTE, COOP_DOM_OWN, "DP_own_remote", DPK_CALL5,
      "80 BE 4A 07 00 00 00 75 1B 49 8B CE ?? ?? ?? ?? ?? EB 11 80 BE 4A 07 00 00 00 74 08", 12, 1 },
    { DP_REMOTE_WHEEL_WAKE, COOP_DOM_WHEEL, "DP_remote_wheel_wake", DPK_CALL5,
      "48 85 C9 74 12 44 8B C3 48 8B D6 ?? ?? ?? ?? ?? 48 8B 97 00 02 00 00 FF C3", 11, 1 },
    { DP_REPL_CLIENT_CONN, COOP_DOM_MESH, "DP_repl_client_conn", DPK_JMP5_PROLOG,
      "?? ?? ?? ?? ?? ?? 41 55 41 56 41 57 48 8D AC 24 D0 FE FF FF 48 81 EC 30 02 00 00 48 C7 45 B8 FE FF FF FF 48 89 "
      "9C 24 78",
      0, 1 },
    { DP_VT_REPL_CLIENT_DISC, COOP_DOM_MESH, "DP_vt_repl_client_disc", DPK_VTABLE8,
      "40 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 D9 48 81 EC 90 00 00 00 48 C7 45 E7 FE FF FF FF 48 89 9C 24 E8 "
      "00 00 00",
      0, 1 },
    { DP_VT_SESS_DATA_ERR, COOP_DOM_RS, "DP_vt_sess_data_err", DPK_VTABLE8,
      "40 55 41 56 41 57 48 8D 6C 24 B9 48 81 EC D0 00 00 00 4C 63 F2 4C 8B F9 41 8B D6 E8", 0, 1 },
    { DP_RS_RECV_TIMEOUT, COOP_DOM_RS, "DP_rs_recv_timeout", DPK_CALL5,
      "48 8D 54 24 60 89 44 24 68 49 8B CD ?? ?? ?? ?? ?? 4C 8B B4 24 F0 00 00", 12, 1 },
    { DP_MESH_CONN_FAIL, COOP_DOM_MESH, "DP_mesh_conn_fail", DPK_JMP5_PROLOG,
      "?? ?? ?? ?? ?? 48 89 6C 24 18 56 57 41 56 48 81 EC B0 00 00 00 33 ED 48 8B DA 89 AC", 0, 1 },
    { DP_TRUCK_UNPACK, COOP_DOM_SYNC, "DP_truck_unpack", DPK_CALL5,
      "45 37 89 45 3F 4C 8D 44 24 20 ?? ?? ?? ?? ?? 4C 8B 8B 50 04 00 00 4C 8D", 10, 1 },
    { DP_RS_ALERT_HUB, COOP_DOM_RS, "DP_rs_alert_hub", DPK_JMP5_PROLOG,
      "2B 46 04 3B C2 0F 82 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 4D 89 63 C8 45 33 E4 4D 89 6B C0", 11, 1 },
    { DP_MM_JOIN_WARN, COOP_DOM_MESH, "DP_mm_join_warn", DPK_JMP5_PROLOG,
      "?? ?? ?? ?? ?? 55 56 57 41 54 41 55 41 57 48 81 EC A0 00 00 00 4C 89 B4 24 F0 00 00 00", 0, 1 },
    { DP_PARTY_MM_STATE, COOP_DOM_MESH, "DP_party_mm_state", DPK_JMP5_PROLOG,
      "?? ?? ?? ?? ?? ?? ?? ?? 8B EA 48 8B F1 E8 ?? ?? ?? ?? 84 C0 0F 85 D1 00 00 00 48 8D 1D", 0, 1 },
    { DP_MESH_JOIN_ASK_REJECT, COOP_DOM_MESH, "DP_mesh_join_ask_reject", DPK_CALL5,
      "49 8B 4E 08 4C 8D 85 90 00 00 00 8B D7 ?? ?? ?? ?? ?? 48 8D 8D 90 00 00 00", 13, 1 },
    { DP_MESH_JOIN_REQ_REJECT, COOP_DOM_MESH, "DP_mesh_join_req_reject", DPK_CALL5,
      "49 8B 4E 08 4C 8D 45 30 8B D7 ?? ?? ?? ?? ?? 48 8D 4D 30 E8 ?? ?? ?? ?? 40 B7 01", 10, 1 },
    { DP_MESH_JOIN_DUP_ADDR, COOP_DOM_MESH, "DP_mesh_join_dup_addr", DPK_CALL5,
      "8B FA 4C 8B E9 48 81 C1 58 0D 00 00 49 8B D0 4D 8B E0 ?? ?? ?? ?? ?? 83 F8 FF 0F 84", 18, 1 },
    { DP_MESH_JOIN_FAIL_PEER, COOP_DOM_MESH, "DP_mesh_join_fail_peer", DPK_CALL5,
      "48 8B 0E 48 8D 95 C8 01 00 00 4D 8B CC 48 89 44 24 20 ?? ?? ?? ?? ?? 8B 85 C8 01 00 00 A9 E0 FF FF FF", 18, 1 }
};

_Static_assert(sizeof(g_diag_probes) / sizeof(g_diag_probes[0]) == DP_COUNT, "g_diag_probes size mismatch");

/* ------------------------------------------------------------------ */
/* Shared runtime globals & paths                                     */
/* ------------------------------------------------------------------ */
WCHAR g_coop_exe_dir[MAX_PATH];
WCHAR g_coop_ini_dir[MAX_PATH];
WCHAR g_coop_ini_name[64];
WCHAR g_coop_ini_path[MAX_PATH + 24];
WCHAR g_coop_log_path[MAX_PATH + 24];
HANDLE g_coop_log = INVALID_HANDLE_VALUE;
volatile LONG g_coop_log_lock = 0;
HMODULE g_coop_self_mod = NULL;
volatile LONG g_coop_stop_worker = 0;
static CoopLogSinkFn g_coop_log_sink = NULL;

volatile LONG g_coop_net_logged = 0;
volatile LONG g_coop_interp_logged = 0;
volatile LONG g_coop_brake_unlock_logged = 0;
volatile uint32_t g_coop_drive_skips = 0;
volatile uint32_t g_coop_wheel_sleep_skips = 0;
volatile uint32_t g_coop_5b_saved = 0;
uint32_t g_coop_5b_saved_logged = 0;
volatile uint32_t g_coop_2a_recovered = 0;
uint32_t g_coop_2a_recovered_logged = 0;
volatile uint32_t g_coop_2b_held = 0;
uint32_t g_coop_2b_held_logged = 0;
volatile uint32_t g_coop_3b_dedup = 0;
uint32_t g_coop_3b_dedup_logged = 0;
volatile uint32_t g_coop_1d_rate_skips = 0;
volatile uint32_t g_coop_1d_noprogress_skips = 0;

coop_send_fn g_orig_coop_send_fn = NULL;
unsigned char *g_coop_gear_cnt_fn = NULL;
unsigned char *g_coop_copy_state_fn = NULL;
PFN_CoopInterpMS g_coop_interp_ms_fn = NULL;
PFN_CoopCopyMS g_coop_copy_ms_fn = NULL;
PFN_CoopFreeArr g_coop_free_arr_fn = NULL;
PFN_CoopPinIsEnabled g_coop_pin_is_enabled_fn = NULL;
PFN_CoopPinDisable g_coop_pin_disable_fn = NULL;
unsigned char *g_coop_entity_activate_fn = NULL;
PFN_CoopGetOwnPol g_coop_get_own_pol_fn = NULL;

/* ------------------------------------------------------------------ */
/* Logging helpers (standalone file or SR_Engine async sink)          */
/* ------------------------------------------------------------------ */
void coop_set_log_sink(CoopLogSinkFn fn)
{
    g_coop_log_sink = fn;
}

void coop_log_open(void)
{
    if (g_coop_log_sink) return;
    sr_log_open(&g_coop_log, g_coop_log_path, g_log_on);
}

void coop_log_close(void)
{
    if (g_coop_log_sink) return;
    sr_log_close(&g_coop_log, &g_coop_log_lock);
}

void coop_log_write(const char *s, unsigned int n)
{
    if (g_coop_log_sink) {
        if (g_log_on && s && n) g_coop_log_sink(0, s, n);
        return;
    }
    if (g_log_on && s && n) sr_log_write(&g_coop_log, &g_coop_log_lock, s, n);
}

void coop_log_line(const char *msg)
{
    if (g_coop_log_sink) {
        if (g_log_on && msg) g_coop_log_sink(1, msg, (unsigned int)strlen(msg));
        return;
    }
    if (g_log_on && msg) sr_log_line(&g_coop_log, &g_coop_log_lock, msg);
}

/* ------------------------------------------------------------------ */
/* INI & path initialization                                          */
/* ------------------------------------------------------------------ */
#include "../sr_core/sr_ini_location.h"

void coop_init_paths(void)
{
    WCHAR mod_dir[MAX_PATH];
    g_coop_ini_path[0] = 0;
    if (!dir_of_module(NULL, g_coop_exe_dir, MAX_PATH)) return;
    join_w(g_coop_log_path, sizeof(g_coop_log_path) / sizeof(WCHAR), g_coop_exe_dir, L"\\SR_Coop.log");
    if (g_coop_self_mod && !dir_of_module(g_coop_self_mod, mod_dir, MAX_PATH)) return;
    sr_select_ini(g_coop_exe_dir, g_coop_self_mod ? mod_dir : NULL, L"\\SR_Coop.ini", g_coop_ini_dir, g_coop_ini_path,
                  g_coop_ini_name);
}

void coop_write_default_ini(void)
{
    if (!sr_ini_create_default_localized(g_coop_ini_path, g_default_ini, (DWORD)(sizeof(g_default_ini) - 1),
                                         g_default_ini_en, (DWORD)(sizeof(g_default_ini_en) - 1)))
        OutputDebugStringW(L"SR: cannot publish missing INI, using memory defaults");
}

static int coop_read_config(int hot)
{
    DWORD n;
    int missing;
    char *buf = sr_ini_read_snapshot(g_coop_ini_path, &n, hot, &missing);
    if (!buf && hot) {
        DWORD error = GetLastError();
        coop_log_line("[HotReload] INI unavailable or incomplete, keeping active configuration");
        SetLastError(error);
        return 0;
    }
    if (hot) {
        int valid = coop_parse_hot_ini(buf, n);
        HeapFree(GetProcessHeap(), 0, buf);
        if (!valid) {
            coop_log_line("[HotReload] Invalid Enabled or no valid keys, keeping active configuration");
            SetLastError(ERROR_INVALID_DATA);
            return 0;
        }
        coop_cfg_apply_constraints();
        return 1;
    }
    coop_cfg_reset_defaults();
    if (buf) {
        coop_parse_ini(buf, n);
        HeapFree(GetProcessHeap(), 0, buf);
    } else {
        if (missing) coop_write_default_ini();
        coop_parse_ini(g_default_ini, (DWORD)(sizeof(g_default_ini) - 1));
    }
    coop_cfg_apply_constraints();
    return 1;
}

void coop_load_ini(void)
{
    (void)coop_read_config(0);
}

int coop_reload_ini(void)
{
    return coop_read_config(1);
}

void coop_log_startup_banner(unsigned char *base, unsigned int img, int is_engine_module)
{
    char line[1024], *p;

    p = line;
    p = ptime(p);
    if (is_engine_module)
        p = ps(p, "  SR_Coop plugin " PLUGIN_VER " (build=" SR_BUILD_ID ", SR_Engine module, W^X + Txn + HotReload)");
    else
        p = ps(p, "  SR_Coop plugin " PLUGIN_VER " (build=" SR_BUILD_ID ", W^X + Txn + HotReload)");
    coop_log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "exe dir: ");
    {
        char u8[MAX_PATH * 4];
        int n = WideCharToMultiByte(CP_UTF8, 0, g_coop_exe_dir, -1, u8, (int)sizeof(u8), NULL, NULL);
        if (n > 0) p = ps(p, u8);
    }
    coop_log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "image base: ");
    p = px(p, (unsigned int)((uintptr_t)base >> 32), 8);
    *p++ = ':';
    p = px(p, (unsigned int)(uintptr_t)base, 8);
    p = ps(p, "  size: ");
    p = px(p, img, 8);
    p = ps(p, "  timestamp: ");
    p = px(p, image_timestamp(base), 8);
    coop_log_write(line, (unsigned int)(p - line));

    coop_cfg_log_dump(coop_log_write);
}

volatile LONG *volatile g_coop_inflight_ptr = NULL;
coop_diag_unpatch_fn g_coop_on_diag_unpatch = NULL;

void coop_reset_runtime_state(void)
{
    __atomic_store_n(&g_coop_inflight_ptr, NULL, __ATOMIC_RELEASE);
    g_coop_on_diag_unpatch = NULL;
    g_orig_coop_send_fn = NULL;
    g_coop_gear_cnt_fn = NULL;
    g_coop_copy_state_fn = NULL;
    g_coop_interp_ms_fn = NULL;
    g_coop_copy_ms_fn = NULL;
    g_coop_free_arr_fn = NULL;
    g_coop_pin_is_enabled_fn = NULL;
    g_coop_pin_disable_fn = NULL;
    g_coop_entity_activate_fn = NULL;
    g_coop_get_own_pol_fn = NULL;
    dp_reset_originals();

    g_coop_net_logged = 0;
    g_coop_interp_logged = 0;
    g_coop_brake_unlock_logged = 0;
    g_coop_drive_skips = 0;
    g_coop_wheel_sleep_skips = 0;
    g_coop_5b_saved = 0;
    g_coop_5b_saved_logged = 0;
    g_coop_2a_recovered = 0;
    g_coop_2a_recovered_logged = 0;
    g_coop_2b_held = 0;
    g_coop_2b_held_logged = 0;
    g_coop_3b_dedup = 0;
    g_coop_3b_dedup_logged = 0;
    g_coop_1d_rate_skips = 0;
    g_coop_1d_noprogress_skips = 0;

    coop_redstone_reset();
    coop_net_hooks_reset();
    coop_ownership_reset();
    coop_diag_hooks_reset();
}
