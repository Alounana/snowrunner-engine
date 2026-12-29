#include "coop_internal.h"

volatile LONG g_terrain_role_known;

typedef void (*PFN_DpCase5Unreg)(void *mesh, uint32_t target_node);
typedef uint64_t (*PFN_DpMeshAdmit)(void *mesh, uint32_t a2, int32_t a3, uintptr_t a4);
typedef void (*PFN_DpMeshSendDisc)(void *mesh, uint64_t a2, int32_t a3);
typedef void (*PFN_DpReplNodeDisc)(void *repl_mgr, const uint32_t *p_node_id);
typedef uint64_t (*PFN_DpMeshRegPeer)(void *mesh, uint32_t peer_id);
typedef void (*PFN_DpMeshUnregPeer)(void *mesh, uint32_t peer_id);
typedef uint64_t (*PFN_DpRsRateSet)(void *ch, int32_t new_rate);
typedef uint64_t (*PFN_DpRsSendLoop)(void *ch);
typedef void (*PFN_DpReplSendPass)(void *rep_mgr, void *client, void *new_def, uint64_t *slot_ptr, uint64_t eid,
                                   int32_t now_ms, uint8_t a7);
typedef uint64_t (*PFN_DpReplFragSend)(const unsigned char *msg, uint32_t a2);
typedef uint64_t (*PFN_DpTruckCapture)(void *model, const unsigned char *model_state, void *a3);
typedef uint64_t (*PFN_DpApplyModel)(void *model, float a2, const unsigned char *a3, void *a4, void *a5, char a6,
                                     uintptr_t a7, char a8, char a9, uint8_t *a10, char a11);
typedef uint64_t (*PFN_DpTruckPlayback)(const uintptr_t *a1, const unsigned char *a2, const unsigned char *a3);
typedef uint64_t (*PFN_DpOwnStart)(void *pol, void *client_obj, void *ent);
typedef uint64_t (*PFN_DpOwnDisc)(void *pol, uint32_t peer_id);
typedef uint64_t (*PFN_DpOwnRegain)(unsigned char *net_truck);
typedef void *(*PFN_DpOwnRemote)(unsigned char *net_truck);
typedef uint64_t (*PFN_DpWheelWake)(void *wmodel, const unsigned char *truck_state, int widx);
typedef void (*PFN_DpReplClientDisc)(void *repl_mgr, const uint32_t *p_node_id);
typedef int64_t (*PFN_DpSessDataErr)(void *session, uint32_t peer_slot);
typedef uint64_t (*PFN_DpRsRecvTimeout)(void *ch, const void *reason_arg);
typedef unsigned char (*PFN_DpTruckUnpack)(void *stream, void *ctx, void *state);
typedef void (*PFN_DpMeshJoinReject)(void *session, uint32_t peer_id, const void *ds_reason);
typedef int32_t (*PFN_DpMeshJoinDupAddr)(void *addr_tbl, const void *addr);
typedef uint64_t (*PFN_DpMeshJoinFailPeer)(void *session, uint32_t *out_peer_id, uint64_t a3, void *addr, void *a5);

/* Phase 1 read-only probe originals & state */
volatile uint32_t g_dp_case5_sender_peer = 0u;
static unsigned char *g_dp_orig_case5_fn = NULL;
static PFN_DpCase5Unreg g_dp_orig_case5_unreg = NULL;
static PFN_DpMeshAdmit g_dp_orig_mesh_admit = NULL;
static PFN_DpMeshSendDisc g_dp_orig_mesh_send_disc = NULL;
static PFN_DpReplNodeDisc g_dp_orig_repl_node_disc = NULL;
static PFN_DpMeshRegPeer g_dp_orig_mesh_reg_peer = NULL;
static PFN_DpMeshUnregPeer g_dp_orig_mesh_unreg_peer = NULL;
static PFN_DpRsRateSet g_dp_orig_rs_rate_set = NULL;
static PFN_DpRsSendLoop g_dp_orig_rs_send_loop = NULL;
static PFN_DpReplSendPass g_dp_orig_repl_pass1 = NULL;
static PFN_DpReplSendPass g_dp_orig_repl_pass2 = NULL;
static PFN_DpReplFragSend g_dp_orig_repl_frag_send = NULL;
static PFN_DpTruckCapture g_dp_orig_truck_capture = NULL;
static PFN_DpApplyModel g_dp_orig_apply_model = NULL;
static PFN_DpTruckPlayback g_dp_orig_truck_playback = NULL;
static PFN_DpOwnStart g_dp_orig_own_start_give = NULL;
static PFN_DpOwnStart g_dp_orig_own_start_yield = NULL;
static PFN_DpOwnDisc g_dp_orig_own_disc = NULL;
static PFN_DpOwnRegain g_dp_orig_own_regain = NULL;
static PFN_DpOwnRemote g_dp_orig_own_remote = NULL;
static PFN_DpWheelWake g_dp_orig_wheel_wake = NULL;
static PFN_DpReplClientDisc g_dp_orig_repl_client_disc = NULL;
static PFN_DpSessDataErr g_dp_orig_sess_data_err = NULL;
static PFN_DpRsRecvTimeout g_dp_orig_rs_recv_timeout = NULL;
static PFN_DpTruckUnpack g_dp_orig_truck_unpack = NULL;
static PFN_DpMeshJoinReject g_dp_orig_mesh_join_ask_reject = NULL;
static PFN_DpMeshJoinReject g_dp_orig_mesh_join_req_reject = NULL;
static PFN_DpMeshJoinDupAddr g_dp_orig_mesh_join_dup_addr = NULL;
static PFN_DpMeshJoinFailPeer g_dp_orig_mesh_join_fail_peer = NULL;

/* Diagnostic probe state */
#define DP_APPLY_SLOTS 64u
#define DP_PASS1_CAP 64u

typedef struct {
    uintptr_t model;
    float x, y, z;
    uint8_t tr_mode;
    int has_pos;
    int has_mode;
    ULONGLONG last_sky_ms;
} DpApplySlot;

DpTxSlot g_dp_tx[DP_TX_SLOTS];
static unsigned int g_dp_tx_evict = 0u;
static volatile LONG g_dp_tx_lock = 0;

static DpApplySlot g_dp_apply[DP_APPLY_SLOTS];
static unsigned int g_dp_apply_evict = 0u;
static ULONGLONG g_dp_sky_last_ms = 0ULL;
static volatile LONG g_dp_apply_lock = 0;

static volatile LONG g_dp_repl_lock = 0;
static void *g_dp_p1_client = NULL;
static int32_t g_dp_p1_now = 0;
static uint64_t g_dp_p1_eids[DP_PASS1_CAP];
static unsigned int g_dp_p1_cnt = 0u;

static volatile LONG g_dp_disc_lock = 0;
static ULONGLONG g_dp_disc_ts[4];
static unsigned int g_dp_disc_wr = 0u;
ULONGLONG g_dp_cargo_bad_ts = 0ULL;
static ULONGLONG g_dp_rx_unpack_ts = 0ULL;
static ULONGLONG g_dp_rx_cargo_ts = 0ULL;
static ULONGLONG g_dp_rs_last_tick_ms = 0ULL;
static ULONGLONG g_dp_rs_alert_ts[24] = { 0ULL };
static ULONGLONG g_dp_zombie_ts[4] = { 0ULL };

void coop_diag_hooks_reset(void)
{
    g_dp_case5_sender_peer = 0u;
    memset(g_dp_tx, 0, sizeof(g_dp_tx));
    memset(g_dp_apply, 0, sizeof(g_dp_apply));
    g_dp_tx_evict = 0u;
    g_dp_apply_evict = 0u;
    g_dp_sky_last_ms = 0ULL;
    g_dp_tx_lock = 0;
    g_dp_apply_lock = 0;
    g_dp_repl_lock = 0;
    g_dp_p1_client = NULL;
    g_dp_p1_now = 0;
    g_dp_p1_cnt = 0u;
    g_dp_disc_lock = 0;
    memset(g_dp_disc_ts, 0, sizeof(g_dp_disc_ts));
    g_dp_disc_wr = 0u;
    g_dp_cargo_bad_ts = 0ULL;
    g_dp_rx_unpack_ts = 0ULL;
    g_dp_rx_cargo_ts = 0ULL;
    g_dp_rs_last_tick_ms = 0ULL;
    memset(g_dp_rs_alert_ts, 0, sizeof(g_dp_rs_alert_ts));
    memset(g_dp_zombie_ts, 0, sizeof(g_dp_zombie_ts));
}

/* ------------------------------------------------------------------ */
/* Phase 1 read-only diagnostic probe wrappers                        */
/* ------------------------------------------------------------------ */
static void dp_emit_mesh_ev(uint16_t event_id, uint8_t sev, uint8_t extra_flags, uint16_t probe_id, uint32_t subj,
                            uint32_t aux, const char *kv, uint8_t pfmt, const void *pl)
{
    if (!sr_coop_diag_should_record(COOP_DOM_MESH, sev)) return;
    sr_coop_diag_emit(COOP_DOM_MESH, event_id, sev, extra_flags, probe_id, subj, aux, kv, pfmt, pl);
}

static void dp_wrap_case5_unreg_impl(void *mesh, uint32_t target_node)
{
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)mesh)) {
        uint32_t local_node = *(const uint32_t *)((const unsigned char *)mesh + 0x40u);
        uint32_t leader_node = *(const uint32_t *)((const unsigned char *)mesh + 0x68u);
        uint32_t idx = target_node & 0x1Fu;
        uint32_t target_peer = *(const uint32_t *)((const unsigned char *)mesh + 0x18Cu + (size_t)idx * 88u);
        uint32_t sender_peer = g_dp_case5_sender_peer;
        int is_host = (local_node == leader_node) ? 1 : 0;
        int is_kick = (is_host && target_peer >= 0x20u) ? 1 : 0;
        uint32_t pl[6] = { target_node, target_peer, sender_peer, local_node, leader_node, 0u };
        char kv[128], *kp = kv;

        sr_coop_diag_set_role_host(is_host);
        kp = ps(kp, "target=");
        kp = pu(kp, idx);
        kp = ps(kp, " peer=");
        kp = pu(kp, target_peer);
        kp = ps(kp, " sender=");
        kp = pu(kp, sender_peer);
        *kp = 0;

        if (is_kick) {
            sr_coop_diag_stat_mesh_kick();
            dp_emit_mesh_ev(E_MESH_KICK_UNAUTH, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_MESH_CASE5_UNREG, idx,
                            sender_peer, kv, COOP_PFMT_U32, pl);
        } else {
            dp_emit_mesh_ev(E_MESH_CASE5_RECV, COOP_SEV_INFO, 0u, DP_MESH_CASE5_UNREG, idx, sender_peer, kv,
                            COOP_PFMT_U32, pl);
        }
    }
    if (g_dp_orig_case5_unreg) g_dp_orig_case5_unreg(mesh, target_node);
}

static uint32_t dp_popcount32(uint32_t x)
{
    uint32_t c = 0u;
    while (x) {
        c += (x & 1u);
        x >>= 1;
    }
    return c;
}

uint32_t coop_diag_check_mesh_zombie(uint32_t active_mask, uint32_t active_cnt, uint32_t addr_cnt)
{
    uint32_t z = 0u;
    if (active_cnt > 32u || addr_cnt > 32u) return 0u;
    if (active_cnt != dp_popcount32(active_mask)) z |= 1u;
    if (addr_cnt > active_cnt) z |= 2u;
    return z;
}

uint32_t coop_diag_check_repl_zombie(uint32_t join_cnt, uint32_t join_cap, uint32_t live_clients, int is_disconnect)
{
    uint32_t z = 0u;
    if (join_cap > 0u && join_cnt > join_cap) z |= 4u;
    if (is_disconnect && live_clients >= 32u) z |= 8u;
    return z;
}

static uint32_t dp_count_repl_live_clients(const unsigned char *repl_mgr)
{
    uintptr_t beg, end;
    uint32_t cap, i, live = 0u;
    if (!ptr_ok((uintptr_t)repl_mgr)) return 0u;
    beg = *(const uintptr_t *)(repl_mgr + 0x80u);
    end = *(const uintptr_t *)(repl_mgr + 0x88u);
    if (!ptr_ok(beg) || end <= beg) return 0u;
    cap = (uint32_t)((end - beg) / 212u);
    if (cap > 32u) cap = 32u;
    for (i = 0u; i < cap; i++) {
        uintptr_t slot = beg + (size_t)i * 212u;
        if (ptr_ok(slot) && *(const uint32_t *)slot != 0u) live++;
    }
    return live;
}

static void dp_emit_zombie_if_any(uint16_t probe_id, uint32_t zmask, uint32_t v0, uint32_t v1, uint32_t v2, uint32_t v3,
                                  const char *src_tag)
{
    ULONGLONG now_ms;
    unsigned int bi;
    int throttled = 1;
    if (zmask == 0u || !sr_coop_diag_should_record(COOP_DOM_MESH, COOP_SEV_ANOM)) return;
    now_ms = GetTickCount64();
    for (bi = 0u; bi < 4u; bi++) {
        if ((zmask & (1u << bi)) != 0u && now_ms >= g_dp_zombie_ts[bi] + 2000ULL) {
            g_dp_zombie_ts[bi] = now_ms;
            throttled = 0;
        }
    }
    if (throttled) return;
    {
        uint32_t pl[6] = { zmask, v0, v1, v2, v3, 0u };
        char kv[160], *kp = kv;
        kp = ps(kp, "src=");
        kp = ps(kp, src_tag);
        kp = ps(kp, " z=0x");
        kp = px(kp, zmask, 2);
        kp = ps(kp, " a=");
        kp = pu(kp, v0);
        kp = ps(kp, " b=");
        kp = pu(kp, v1);
        kp = ps(kp, " c=");
        kp = pu(kp, v2);
        kp = ps(kp, " d=0x");
        kp = px(kp, v3, 8);
        *kp = 0;
        dp_emit_mesh_ev(E_MESH_ZOMBIE_SLOT, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, probe_id, zmask, v0, kv, COOP_PFMT_U32,
                        pl);
    }
}

static void dp_check_mesh_zombie_state(const void *mesh, uint16_t probe_id, const char *src_tag)
{
    const unsigned char *m = (const unsigned char *)mesh;
    uint32_t active_mask, active_cnt, addr_cnt, zmask;
    if (!ptr_ok((uintptr_t)m)) return;
    active_mask = *(const uint32_t *)(m + 0xC3Cu);
    active_cnt = *(const uint32_t *)(m + 0xC40u);
    addr_cnt = *(const uint32_t *)(m + 0x11D8u);
    zmask = coop_diag_check_mesh_zombie(active_mask, active_cnt, addr_cnt);
    dp_emit_zombie_if_any(probe_id, zmask, active_cnt, addr_cnt, dp_popcount32(active_mask), active_mask, src_tag);
}

static void dp_check_repl_zombie_state(const void *repl_mgr, uint16_t probe_id, int is_disconnect, const char *src_tag)
{
    const unsigned char *rm = (const unsigned char *)repl_mgr;
    uint32_t jcnt, jcap, live, zmask;
    if (!ptr_ok((uintptr_t)rm)) return;
    jcnt = *(const uint32_t *)(rm + 0x1Cu);
    jcap = *(const uint32_t *)(rm + 0x20u);
    live = dp_count_repl_live_clients(rm);
    zmask = coop_diag_check_repl_zombie(jcnt, jcap, live, is_disconnect);
    dp_emit_zombie_if_any(probe_id, zmask, jcnt, jcap, live, (uint32_t)is_disconnect, src_tag);
}

static uint64_t dp_wrap_mesh_admit_impl(void *mesh, uint32_t a2, int32_t a3, uintptr_t a4)
{
    uint64_t ret;
    if (g_on[G_COOP_DIAG]) {
        uint32_t peer_cnt = ptr_ok((uintptr_t)mesh) ? *(const uint32_t *)((const unsigned char *)mesh + 4568u) : 0u;
        uint32_t pl[6] = { a2, (uint32_t)a3, peer_cnt, 0u, 0u, 0u };
        char kv[96], *kp = kv;
        sr_coop_diag_set_role_host(1);
        kp = ps(kp, "admit_node=");
        kp = pu(kp, a2 & 0x1Fu);
        kp = ps(kp, " gen=");
        kp = pu(kp, a2 >> 5);
        kp = ps(kp, " peers=");
        kp = pu(kp, peer_cnt);
        *kp = 0;
        dp_emit_mesh_ev(E_MESH_ADMIT, COOP_SEV_INFO, 0u, DP_MESH_ADMIT, a2 & 0x1Fu, peer_cnt, kv, COOP_PFMT_U32, pl);
    }
    ret = g_dp_orig_mesh_admit ? g_dp_orig_mesh_admit(mesh, a2, a3, a4) : 0ULL;
    if (g_on[G_COOP_DIAG]) {
        dp_check_mesh_zombie_state(mesh, DP_MESH_ADMIT, "admit");
    }
    return ret;
}

static void dp_wrap_mesh_send_disc_impl(void *mesh, uint64_t a2, int32_t a3)
{
    InterlockedExchange(&g_terrain_role_known, 0);
    if (g_on[G_COOP_DIAG]) {
        uint32_t pl[6] = { (uint32_t)a2, (uint32_t)a3, 0u, 0u, 0u, 0u };
        char kv[96], *kp = kv;
        kp = ps(kp, "to=");
        kp = pu(kp, (uint32_t)a2);
        kp = ps(kp, " node=");
        kp = pu(kp, (uint32_t)a3);
        *kp = 0;
        dp_emit_mesh_ev(E_MESH_SEND_DISC, COOP_SEV_WARN, COOP_EVF_KNOWN_BUG, DP_MESH_SEND_DISC, (uint32_t)a2,
                        (uint32_t)a3, kv, COOP_PFMT_U32, pl);
    }
    if (g_dp_orig_mesh_send_disc) g_dp_orig_mesh_send_disc(mesh, a2, a3);
}

static void dp_read_ds_string(const void *ds_str, char *out, unsigned int cap)
{
    unsigned int ri = 0u;
    if (!out || cap < 2u) return;
    memset(out, 0, cap);
    if (ptr_ok((uintptr_t)ds_str)) {
        int32_t flag = *(const int32_t *)((const unsigned char *)ds_str + 4);
        const char *src = NULL;
        if (flag == 0) {
            uintptr_t p_str = *(const uintptr_t *)((const unsigned char *)ds_str + 8);
            if (ptr_ok_byte(p_str)) src = (const char *)p_str;
        } else {
            src = (const char *)((const unsigned char *)ds_str + 8);
        }
        if (src) {
            while (ri + 1u < cap && src[ri] >= 0x20 && src[ri] < 0x7F) {
                out[ri] = src[ri];
                ri++;
            }
        }
    }
    if (ri == 0u) out[0] = '?';
}

static void coop_probe_sess_disconn_impl(void *session, uint32_t peer_id, const void *ds_reason)
{
    char reason[24];
    unsigned int ri = 0u, cascade_n = 0u;
    ULONGLONG now_ms;
    (void)session;
    if (!g_on[G_COOP_DIAG]) return;

    dp_read_ds_string(ds_reason, reason, (unsigned int)sizeof(reason));

    sr_coop_diag_stat_mesh_disconn();

    now_ms = GetTickCount64();
    spin_lock_acquire(&g_dp_disc_lock);
    g_dp_disc_ts[(g_dp_disc_wr++) & 3u] = now_ms;
    for (ri = 0u; ri < 4u; ri++) {
        if (g_dp_disc_ts[ri] != 0ULL && now_ms <= g_dp_disc_ts[ri] + 3000ULL) cascade_n++;
    }
    spin_lock_release(&g_dp_disc_lock);

    {
        char kv[128], *kp = kv;
        kp = ps(kp, "peer=");
        kp = pu(kp, peer_id);
        kp = ps(kp, " reason=");
        kp = ps(kp, reason);
        *kp = 0;
        dp_emit_mesh_ev(E_MESH_DISCONN, COOP_SEV_WARN, 0u, DP_SESS_DISCONN, peer_id, cascade_n, kv, COOP_PFMT_TAG,
                        reason);
    }
    if (cascade_n >= 2u) {
        char kv[96], *kp = kv;
        kp = ps(kp, "drops_3s=");
        kp = pu(kp, cascade_n);
        kp = ps(kp, " last=");
        kp = ps(kp, reason);
        *kp = 0;
        dp_emit_mesh_ev(E_MESH_CASCADE_DROP, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_SESS_DISCONN, peer_id, cascade_n, kv,
                        COOP_PFMT_TAG, reason);
    }
}

static void dp_wrap_repl_node_disc_impl(void *repl_mgr, const uint32_t *p_node_id)
{
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)repl_mgr) && ptr_ok((uintptr_t)p_node_id)) {
        uint32_t node_id = *p_node_id;
        uint32_t local_node = *(const uint32_t *)((const unsigned char *)repl_mgr + 0x98u);
        uint32_t status = *(const uint32_t *)((const unsigned char *)repl_mgr + 0x18u);
        uintptr_t beg = *(const uintptr_t *)((const unsigned char *)repl_mgr + 0x80u);
        uintptr_t end = *(const uintptr_t *)((const unsigned char *)repl_mgr + 0x88u);
        uint32_t cap = (end > beg) ? (uint32_t)((end - beg) / 212u) : 0u;
        uint32_t idx = node_id & 0x1Fu;
        uint32_t nonce = (idx < cap && ptr_ok(beg)) ? *(const uint32_t *)(beg + (size_t)idx * 212u) : 0u;
        int is_5b = (node_id != local_node && (idx >= cap || !ptr_ok(beg) || nonce == 0u)) ? 1 : 0;
        uint32_t pl[6] = { node_id, local_node, idx, cap, nonce, status };
        char kv[128], *kp = kv;

        kp = ps(kp, "idx=");
        kp = pu(kp, idx);
        kp = ps(kp, " cap=");
        kp = pu(kp, cap);
        kp = ps(kp, " nonce=");
        kp = pu(kp, nonce);
        kp = ps(kp, " status=");
        kp = pu(kp, status);
        *kp = 0;

        if (is_5b) {
            sr_coop_diag_stat_repl_5b_hit();
            sr_coop_diag_emit(COOP_DOM_MESH, E_REPL_NULL_SLOT_5B, COOP_SEV_CRIT, COOP_EVF_KNOWN_BUG,
                              DP_VT_REPL_NODE_DISC, idx, status, kv, COOP_PFMT_U32, pl);
        } else {
            dp_emit_mesh_ev(E_REPL_NODE_DISC, COOP_SEV_INFO, 0u, DP_VT_REPL_NODE_DISC, idx, status, kv, COOP_PFMT_U32,
                            pl);
        }
    }
    if (g_dp_orig_repl_node_disc) g_dp_orig_repl_node_disc(repl_mgr, p_node_id);
    if (g_on[G_COOP_DIAG]) {
        dp_check_repl_zombie_state(repl_mgr, DP_VT_REPL_NODE_DISC, 1, "repl_node_disc");
    }
}

/* Both host and guest qualify for terrain. Never retain a mesh pointer. */
static void sample_terrain_role(const void *mesh, int32_t peers)
{
    const unsigned char *p = mesh;
    uint32_t local = *(const uint32_t *)(p + 0x40u);
    uint32_t leader = *(const uint32_t *)(p + 0x68u);
    int known = peers > 0 && local != UINT32_MAX && leader != UINT32_MAX;
    InterlockedExchange(&g_terrain_role_known, known);
}

#ifdef SR_ENGINE_TEST_HOOKS
void coop_test_terrain_sample(const void *mesh, int32_t peers)
{
    sample_terrain_role(mesh, peers);
}
#endif

volatile LONG g_ice_peer_seen;
static uint64_t dp_wrap_mesh_reg_peer_impl(void *mesh, uint32_t peer_id)
{
    InterlockedExchange(&g_terrain_role_known, 0);
    InterlockedExchange(&g_ice_peer_seen, 1);
    uint64_t ret = g_dp_orig_mesh_reg_peer ? g_dp_orig_mesh_reg_peer(mesh, peer_id) : 0ULL;
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)mesh)) {
        int32_t peer_cnt = *(const int32_t *)((const unsigned char *)mesh + 4568u);
        sample_terrain_role(mesh, peer_cnt);
        uint32_t pl[6] = { peer_id, (uint32_t)peer_cnt, 0u, 0u, 0u, 0u };
        char kv[96], *kp = kv;
        sr_coop_diag_stat_mesh_peer_cnt((peer_cnt > 0) ? (uint32_t)peer_cnt : 0u);
        kp = ps(kp, "peer=");
        kp = pu(kp, peer_id);
        kp = ps(kp, " count=");
        kp = pu(kp, (unsigned int)peer_cnt);
        *kp = 0;
        if (peer_cnt >= 32) {
            dp_emit_mesh_ev(E_MESH_PEER_OOB_5C, COOP_SEV_CRIT, COOP_EVF_KNOWN_BUG, DP_VT_MESH_REG_PEER, peer_id,
                            (uint32_t)peer_cnt, kv, COOP_PFMT_U32, pl);
        } else if (peer_cnt >= 24) {
            dp_emit_mesh_ev(E_MESH_PEER_OOB_5C, COOP_SEV_WARN, COOP_EVF_KNOWN_BUG, DP_VT_MESH_REG_PEER, peer_id,
                            (uint32_t)peer_cnt, kv, COOP_PFMT_U32, pl);
        } else {
            dp_emit_mesh_ev(E_MESH_REG_PEER, COOP_SEV_INFO, 0u, DP_VT_MESH_REG_PEER, peer_id, (uint32_t)peer_cnt, kv,
                            COOP_PFMT_U32, pl);
        }
    }
    return ret;
}

static void dp_wrap_mesh_unreg_peer_impl(void *mesh, uint32_t peer_id)
{
    InterlockedExchange(&g_terrain_role_known, 0);
    if (g_dp_orig_mesh_unreg_peer) g_dp_orig_mesh_unreg_peer(mesh, peer_id);
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)mesh)) {
        int32_t peer_cnt = *(const int32_t *)((const unsigned char *)mesh + 4568u);
        uint32_t act_mask = *(const uint32_t *)((const unsigned char *)mesh + 0xC3Cu);
        uint32_t act_cnt = *(const uint32_t *)((const unsigned char *)mesh + 0xC40u);
        sample_terrain_role(mesh, peer_cnt);
        if (peer_cnt <= 0 && act_cnt == 0u) {
            InterlockedExchange(&g_ice_peer_seen, 0);
            sr_coop_diag_clear_network_seen();
        }
        uint32_t pl[6] = { peer_id, (uint32_t)peer_cnt, act_cnt, act_mask, 0u, 0u };
        char kv[128], *kp = kv;
        sr_coop_diag_stat_mesh_peer_cnt((peer_cnt > 0) ? (uint32_t)peer_cnt : 0u);
        kp = ps(kp, "peer=");
        kp = pu(kp, peer_id);
        kp = ps(kp, " count=");
        kp = pu(kp, (unsigned int)peer_cnt);
        kp = ps(kp, " act=");
        kp = pu(kp, act_cnt);
        kp = ps(kp, " mask=0x");
        kp = px(kp, act_mask, 8);
        *kp = 0;
        dp_emit_mesh_ev(E_MESH_UNREG_PEER, COOP_SEV_INFO, 0u, DP_VT_MESH_UNREG_PEER, peer_id, (uint32_t)peer_cnt, kv,
                        COOP_PFMT_U32, pl);
        dp_check_mesh_zombie_state(mesh, DP_VT_MESH_UNREG_PEER, "unreg_peer");
    }
}

static uint64_t dp_wrap_rs_rate_set_impl(void *ch, int32_t new_rate)
{
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)ch)) {
        int32_t desired = *(const int32_t *)((const unsigned char *)ch + 0x241A08u);
        int32_t cur_rate = *(const int32_t *)((const unsigned char *)ch + 0x241A0Cu);
        float rtt_ms = *(const float *)((const unsigned char *)ch + 0x241A54u);
        uint32_t cong_ts = *(const uint32_t *)((const unsigned char *)ch + 0x241A70u);
        uint32_t rtt10 =
            (isfinite(rtt_ms) && rtt_ms >= 0.0f && rtt_ms < 60000.0f) ? (uint32_t)(rtt_ms * 10.0f + 0.5f) : 0u;
        int32_t eff_rate = (desired != 0) ? ((new_rate > 0 && new_rate < desired) ? new_rate : desired)
                                          : ((new_rate > 0) ? new_rate : 0);
        int cong_act = (new_rate > 0 && (desired == 0 || new_rate < desired)) ? 1 : 0;
        int32_t prev_eff = 0;
        int was_cong = 0;
        int existed = sr_coop_diag_stat_rs_rate_ch((uintptr_t)ch, eff_rate, rtt10, cong_act, &prev_eff, &was_cong);

        if (!existed) {
            prev_eff = (cur_rate > 0) ? cur_rate : desired;
            was_cong = (cur_rate > 0 && desired > 0 && cur_rate < desired) ? 1 : 0;
        }
        if ((!was_cong && cong_act) || (was_cong && !cong_act) || (prev_eff > 0 && eff_rate != prev_eff)) {
            uint16_t eid = (!was_cong && cong_act) ? E_RS_CONG_ENTER
                                                   : ((was_cong && !cong_act) ? E_RS_CONG_EXIT : E_RS_RATE_CHANGE);
            uint8_t sev = (eid == E_RS_CONG_ENTER) ? COOP_SEV_ANOM : COOP_SEV_INFO;
            if (sr_coop_diag_should_record(COOP_DOM_RS, sev)) {
                int32_t pl[6] = { prev_eff, eff_rate, (int32_t)rtt10, (int32_t)cong_ts, new_rate, desired };
                char kv[128], *kp = kv;
                kp = ps(kp, "ch=0x");
                kp = px(kp, (unsigned int)(uintptr_t)ch, 8);
                kp = ps(kp, " prev=");
                kp = pu(kp, (unsigned int)prev_eff);
                kp = ps(kp, " new=");
                kp = pu(kp, (unsigned int)eff_rate);
                kp = ps(kp, " rtt10=");
                kp = pu(kp, rtt10);
                *kp = 0;
                sr_coop_diag_emit(COOP_DOM_RS, eid, sev, (eid == E_RS_CONG_ENTER) ? COOP_EVF_KNOWN_BUG : 0u,
                                  DP_RS_RATE_SET, (uint32_t)(uintptr_t)ch, rtt10, kv, COOP_PFMT_I32, pl);
            }
        }
    }
    return g_dp_orig_rs_rate_set ? g_dp_orig_rs_rate_set(ch, new_rate) : 0ULL;
}

static uint64_t dp_wrap_rs_send_loop_impl(void *ch)
{
    uint32_t pre_q = 0u, pre_drop = 0u;
    uint64_t ret;
    int can_read = (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)ch)) ? 1 : 0;
    if (can_read) {
        ULONGLONG now_ms = GetTickCount64();
        ULONGLONG prev_ms = g_dp_rs_last_tick_ms;
        g_dp_rs_last_tick_ms = now_ms;
        if (prev_ms != 0ULL && now_ms > prev_ms) {
            ULONGLONG gap = now_ms - prev_ms;
            if (gap >= 250ULL && gap <= 60000ULL) {
                sr_coop_diag_note_hitch(1u, (uint32_t)gap, 0u);
            }
        }
        pre_q = *(const uint32_t *)((const unsigned char *)ch + 1053704u);
        pre_drop = *(const uint32_t *)((const unsigned char *)ch + 1053812u);
    }
    ret = g_dp_orig_rs_send_loop ? g_dp_orig_rs_send_loop(ch) : 0ULL;
    if (can_read) {
        uint32_t post_drop = *(const uint32_t *)((const unsigned char *)ch + 1053812u);
        uint32_t delta = (post_drop >= pre_drop) ? (post_drop - pre_drop) : pre_q;
        sr_coop_diag_stat_rs_send(delta, (pre_q > 0u && delta == pre_q) ? 1 : 0);
    }
    return ret;
}

static void dp_wrap_repl_pass1_impl(void *rep_mgr, void *client, void *new_def, uint64_t *slot_ptr, uint64_t eid,
                                    int32_t now_ms, uint8_t a7)
{
    if (g_on[G_COOP_DIAG]) {
        int sent = 0;
        if (ptr_ok((uintptr_t)rep_mgr) && ptr_ok((uintptr_t)slot_ptr)) {
            uintptr_t ent = (uintptr_t)(*slot_ptr);
            if (ptr_ok(ent)) {
                uint32_t flags = *(const uint32_t *)(ent + 88u);
                if ((flags & 1u) != 0u && (flags & 2u) == 0u) {
                    int32_t prio = *(const int32_t *)(ent + 80u);
                    if (prio < 0) prio = 0;
                    if (prio > 2) prio = 2;
                    if (prio == 0 || *(const int32_t *)((const unsigned char *)rep_mgr + 8 * prio + 276) > 0) {
                        sent = 1;
                    }
                }
            }
        }
        spin_lock_acquire(&g_dp_repl_lock);
        if (client != g_dp_p1_client || now_ms != g_dp_p1_now) {
            g_dp_p1_client = client;
            g_dp_p1_now = now_ms;
            g_dp_p1_cnt = 0u;
        }
        if (sent && g_dp_p1_cnt < DP_PASS1_CAP) {
            g_dp_p1_eids[g_dp_p1_cnt++] = eid;
        }
        spin_lock_release(&g_dp_repl_lock);
        sr_coop_diag_stat_repl_pass1();
    }
    if (g_dp_orig_repl_pass1) g_dp_orig_repl_pass1(rep_mgr, client, new_def, slot_ptr, eid, now_ms, a7);
}

static void dp_wrap_repl_pass2_impl(void *rep_mgr, void *client, void *new_def, uint64_t *slot_ptr, uint64_t eid,
                                    int32_t now_ms, uint8_t a7)
{
    if (g_on[G_COOP_DIAG]) {
        int is_dup = 0, is_starve = 0, fair_q_on = (g_on[G_COOP_NET] && g_coop_repl_fair_queue) ? 1 : 0;
        if (ptr_ok((uintptr_t)rep_mgr) && ptr_ok((uintptr_t)slot_ptr)) {
            uintptr_t ent = (uintptr_t)(*slot_ptr);
            if (ptr_ok(ent)) {
                uint32_t flags = *(const uint32_t *)(ent + 88u);
                if ((flags & 1u) != 0u && (flags & 2u) == 0u) {
                    int32_t prio = *(const int32_t *)(ent + 80u);
                    int can_send, is_p1_eid = 0;
                    unsigned int i;
                    if (prio < 0) prio = 0;
                    if (prio > 2) prio = 2;
                    spin_lock_acquire(&g_dp_repl_lock);
                    if (client == g_dp_p1_client && now_ms == g_dp_p1_now) {
                        for (i = 0u; i < g_dp_p1_cnt; i++) {
                            if (g_dp_p1_eids[i] == eid) {
                                is_p1_eid = 1;
                                break;
                            }
                        }
                    }
                    spin_lock_release(&g_dp_repl_lock);
                    can_send =
                        (prio == 0 || *(const int32_t *)((const unsigned char *)rep_mgr + 8 * prio + 276) > 0) ? 1 : 0;
                    if (can_send) {
                        if (is_p1_eid && !fair_q_on) is_dup = 1;
                    } else if (a7 != 0u && !(fair_q_on && is_p1_eid)) {
                        if (fair_q_on) {
                            if (ptr_ok((uintptr_t)new_def) &&
                                *(const int32_t *)((const unsigned char *)new_def + 8u) >= 256) {
                                is_starve = 1;
                            }
                        } else if (*(const uint8_t *)((const unsigned char *)rep_mgr + 8 * prio + 272) != 0u) {
                            is_starve = 1;
                        }
                    }
                }
            }
        }
        sr_coop_diag_stat_repl_pass2(is_dup, is_starve);
    }
    if (g_dp_orig_repl_pass2) g_dp_orig_repl_pass2(rep_mgr, client, new_def, slot_ptr, eid, now_ms, a7);
}

static uint64_t dp_wrap_repl_frag_send_impl(const unsigned char *msg, uint32_t a2)
{
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)msg)) {
        int32_t bits = *(const int32_t *)(msg + 52) + *(const int32_t *)(msg + 92) - *(const int32_t *)(msg + 88) -
                       *(const int32_t *)(msg + 48);
        if (bits > 0 && bits < 1000000) {
            sr_coop_diag_stat_repl_pkt((uint32_t)((bits + 7) >> 3), (bits >= 8064) ? 1 : 0);
        }
    }
    return g_dp_orig_repl_frag_send ? g_dp_orig_repl_frag_send(msg, a2) : 0ULL;
}

static uint64_t dp_wrap_truck_capture_impl(void *model, const unsigned char *model_state, void *a3)
{
    uint64_t ret = g_dp_orig_truck_capture ? g_dp_orig_truck_capture(model, model_state, a3) : 0ULL;
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)model_state)) {
        int32_t vel_cnt = *(const int32_t *)(model_state + 24);
        uintptr_t vel_arr = *(const uintptr_t *)(model_state + 16);
        if (vel_cnt > 0 && vel_cnt <= 256 && ptr_ok(vel_arr)) {
            const float *v = (const float *)vel_arr;
            float vx = v[0], vy = v[1], vz = v[2];
            if (isfinite(vx) && isfinite(vy) && isfinite(vz)) {
                unsigned int i, hit = DP_TX_SLOTS;
                uint32_t dv100 = UINT32_MAX; /* Missing history is not a measured zero. */
                spin_lock_acquire(&g_dp_tx_lock);
                for (i = 0u; i < DP_TX_SLOTS; i++) {
                    if (g_dp_tx[i].valid && g_dp_tx[i].model == (uintptr_t)model) {
                        hit = i;
                        break;
                    }
                }
                if (hit < DP_TX_SLOTS) {
                    float dx = vx - g_dp_tx[hit].vx;
                    float dy = vy - g_dp_tx[hit].vy;
                    float dz = vz - g_dp_tx[hit].vz;
                    float dv = sqrtf(dx * dx + dy * dy + dz * dz);
                    if (isfinite(dv) && dv < 50.0f) dv100 = (uint32_t)(dv * 100.0f + 0.5f);
                } else {
                    for (i = 0u; i < DP_TX_SLOTS; i++) {
                        if (!g_dp_tx[i].valid) {
                            hit = i;
                            break;
                        }
                    }
                    if (hit == DP_TX_SLOTS) hit = (g_dp_tx_evict++) % DP_TX_SLOTS;
                    g_dp_tx[hit].model = (uintptr_t)model;
                    g_dp_tx[hit].valid = 1;
                }
                g_dp_tx[hit].vx = vx;
                g_dp_tx[hit].vy = vy;
                g_dp_tx[hit].vz = vz;
                spin_lock_release(&g_dp_tx_lock);
                sr_coop_diag_stat_tx_cap(dv100);
            }
        }
    }
    return ret;
}

static char *dp_safe_ps(char *p, char *end, const char *s)
{
    if (!s || !p || !end) return p;
    while (*s && p < end)
        *p++ = *s++;
    return p;
}

static char *dp_safe_pu(char *p, char *end, uint64_t v)
{
    char tmp[24];
    int n = 0;
    if (v == 0u) {
        if (p < end) *p++ = '0';
        return p;
    }
    while (v > 0u && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0 && p < end)
        *p++ = tmp[--n];
    return p;
}

static char *dp_safe_pi(char *p, char *end, int32_t v)
{
    uint64_t mag;
    if (v < 0) {
        if (p < end) *p++ = '-';
        mag = (uint64_t)(-(int64_t)v);
    } else {
        mag = (uint64_t)(uint32_t)v;
    }
    return dp_safe_pu(p, end, mag);
}

static int32_t dp_scale_clamp_i32(float v, float scale, int32_t lo, int32_t hi)
{
    double s;
    int64_t iv;
    if (!isfinite(v)) return 0;
    s = (double)v * (double)scale;
    s = (s >= 0.0) ? (s + 0.5) : (s - 0.5);
    if (s < (double)lo) return lo;
    if (s > (double)hi) return hi;
    iv = (int64_t)s;
    if (iv < (int64_t)lo) iv = (int64_t)lo;
    if (iv > (int64_t)hi) iv = (int64_t)hi;
    return (int32_t)iv;
}

static uint32_t dp_scale_clamp_u32(float v, float scale, uint32_t hi)
{
    int32_t r = dp_scale_clamp_i32(v, scale, 0, (hi <= 2147483647u) ? (int32_t)hi : 2147483647);
    return (r > 0) ? (uint32_t)r : 0u;
}

static int dp_read_model_bodies(const void *model, float out_pos0[3], float out_vel0[3], float *out_v0,
                                uint32_t *out_worst_k, float *out_max_sub_d, float *out_max_sub_v)
{
    uintptr_t phys_model, beg, end, body0;
    uint32_t cnt, scan_cnt, k;
    float vx, vy, vz, v0;

    if (!ptr_ok((uintptr_t)model)) return 0;
    phys_model = *(const uintptr_t *)((const unsigned char *)model + 24u);
    if (!ptr_ok(phys_model)) return 0;
    beg = *(const uintptr_t *)(phys_model + 608u);
    end = *(const uintptr_t *)(phys_model + 616u);
    if (!ptr_ok(beg) || end <= beg || ((end - beg) & 31u) != 0u) return 0;
    cnt = (uint32_t)((end - beg) >> 5);
    if (cnt == 0u) return 0;
    scan_cnt = (cnt > 32u) ? 32u : cnt;

    body0 = *(const uintptr_t *)(beg + 8u);
    if (!ptr_ok(body0)) return 0;
    out_pos0[0] = *(const float *)(body0 + 0x1A0u);
    out_pos0[1] = *(const float *)(body0 + 0x1A4u);
    out_pos0[2] = *(const float *)(body0 + 0x1A8u);
    vx = *(const float *)(body0 + 0x230u);
    vy = *(const float *)(body0 + 0x234u);
    vz = *(const float *)(body0 + 0x238u);
    if (!isfinite(out_pos0[0]) || !isfinite(out_pos0[1]) || !isfinite(out_pos0[2]) || !isfinite(vx) || !isfinite(vy) ||
        !isfinite(vz)) {
        return 0;
    }
    out_vel0[0] = vx;
    out_vel0[1] = vy;
    out_vel0[2] = vz;
    v0 = sqrtf(vx * vx + vy * vy + vz * vz);
    *out_v0 = isfinite(v0) ? v0 : 0.0f;
    *out_worst_k = 0u;
    *out_max_sub_d = 0.0f;
    *out_max_sub_v = *out_v0;

    for (k = 1u; k < scan_cnt; k++) {
        uintptr_t bk = *(const uintptr_t *)(beg + (size_t)k * 32u + 8u);
        float pk0, pk1, pk2, kvx, kvy, kvz, dx, dy, dz, dk, vk;
        if (!ptr_ok(bk)) continue;
        pk0 = *(const float *)(bk + 0x1A0u);
        pk1 = *(const float *)(bk + 0x1A4u);
        pk2 = *(const float *)(bk + 0x1A8u);
        kvx = *(const float *)(bk + 0x230u);
        kvy = *(const float *)(bk + 0x234u);
        kvz = *(const float *)(bk + 0x238u);
        if (!isfinite(pk0) || !isfinite(pk1) || !isfinite(pk2)) continue;
        dx = pk0 - out_pos0[0];
        dy = pk1 - out_pos0[1];
        dz = pk2 - out_pos0[2];
        dk = sqrtf(dx * dx + dy * dy + dz * dz);
        if (isfinite(dk) && dk > *out_max_sub_d) {
            *out_max_sub_d = dk;
            *out_worst_k = k;
        }
        if (isfinite(kvx) && isfinite(kvy) && isfinite(kvz)) {
            vk = sqrtf(kvx * kvx + kvy * kvy + kvz * kvz);
            if (isfinite(vk) && vk > *out_max_sub_v) *out_max_sub_v = vk;
        }
    }
    return 1;
}

static void dp_format_apply_kv(char *kv, size_t cap, const char *prefix, uint32_t allow_tp, uint32_t ext_ms,
                               int has_body_diff, float net_y, float body_y, float pre_dy, float pre_berr,
                               float post_berr, float pre_v, float post_v, float pre_vy, float post_vy,
                               uint32_t worst_k, float max_sub_d)
{
    char *kp = kv;
    char *ke = kv + cap - 1u;
    kp = dp_safe_ps(kp, ke, prefix);
    kp = dp_safe_pu(kp, ke, allow_tp ? 1u : 0u);
    kp = dp_safe_ps(kp, ke, " ext_ms=");
    kp = dp_safe_pu(kp, ke, ext_ms);
    if (has_body_diff) {
        kp = dp_safe_ps(kp, ke, " net_y10=");
        kp = dp_safe_pi(kp, ke, dp_scale_clamp_i32(net_y, 10.0f, -1000000, 1000000));
        kp = dp_safe_ps(kp, ke, " body_y10=");
        kp = dp_safe_pi(kp, ke, dp_scale_clamp_i32(body_y, 10.0f, -1000000, 1000000));
        kp = dp_safe_ps(kp, ke, " dy10=");
        kp = dp_safe_pi(kp, ke, dp_scale_clamp_i32(pre_dy, 10.0f, -1000000, 1000000));
        kp = dp_safe_ps(kp, ke, " berr100=");
        kp = dp_safe_pu(kp, ke, dp_scale_clamp_u32(pre_berr, 100.0f, 1000000u));
        kp = dp_safe_ps(kp, ke, " post_berr100=");
        kp = dp_safe_pu(kp, ke, dp_scale_clamp_u32(post_berr, 100.0f, 1000000u));
        kp = dp_safe_ps(kp, ke, " pre_v10=");
        kp = dp_safe_pu(kp, ke, dp_scale_clamp_u32(pre_v, 10.0f, 1000000u));
        kp = dp_safe_ps(kp, ke, " post_v10=");
        kp = dp_safe_pu(kp, ke, dp_scale_clamp_u32(post_v, 10.0f, 1000000u));
        kp = dp_safe_ps(kp, ke, " pre_vy10=");
        kp = dp_safe_pi(kp, ke, dp_scale_clamp_i32(pre_vy, 10.0f, -1000000, 1000000));
        kp = dp_safe_ps(kp, ke, " post_vy10=");
        kp = dp_safe_pi(kp, ke, dp_scale_clamp_i32(post_vy, 10.0f, -1000000, 1000000));
        kp = dp_safe_ps(kp, ke, " sub_k=");
        kp = dp_safe_pu(kp, ke, worst_k);
        kp = dp_safe_ps(kp, ke, " sub_d10=");
        kp = dp_safe_pu(kp, ke, dp_scale_clamp_u32(max_sub_d, 10.0f, 1000000u));
    }
    *kp = 0;
}

int coop_diag_is_sky_drift_candidate(float pre_dy, float pre_berr, float post_berr, float horiz_d, float max_sub_d,
                                     float pre_v_peak, float pre_vy)
{
    int raw_hit =
        (fabsf(pre_dy) > 2.0f || max_sub_d > 12.0f || (pre_v_peak > 35.0f && (fabsf(pre_dy) > 0.8f || pre_berr > 3.0f)))
            ? 1
            : 0;
    if (!raw_hit) return 0;
    /* Suppress stationary/low-speed cross-map or garage placeholder bodies (>250m away, unmoved by apply_model). */
    if (horiz_d > 250.0f && fabsf(pre_vy) < 3.0f && pre_v_peak < 15.0f && fabsf(post_berr - pre_berr) < 1.0f) {
        return 0;
    }
    return 1;
}

static uint64_t dp_wrap_apply_model_impl(void *model, float a2, const unsigned char *a3, void *a4, void *a5, char a6,
                                         uintptr_t a7, char a8, char a9, uint8_t *a10, char a11)
{
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    float pre_pos[3] = { 0.0f, 0.0f, 0.0f }, pre_vel[3] = { 0.0f, 0.0f, 0.0f };
    float post_pos[3] = { 0.0f, 0.0f, 0.0f }, post_vel[3] = { 0.0f, 0.0f, 0.0f };
    float pre_v = 0.0f, post_v = 0.0f, max_sub_d = 0.0f, max_sub_v = 0.0f;
    float post_sub_d = 0.0f, post_sub_v = 0.0f;
    uint32_t worst_k = 0u, post_worst_k = 0u;
    int has_pos = 0, has_pre_body = 0, has_post_body = 0, fling_risk = 0, trailer_flip = 0;
    uint32_t err100 = 0u;
    uint8_t tr_mode = (uint8_t)(((a8 != 0) ? 1u : 0u) | ((a9 != 0) ? 2u : 0u));
    uint64_t ret;

    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)a3) && *(const int32_t *)(a3 + 8) > 0) {
        uintptr_t frames_u = 0u;
        if (ptr_ok((uintptr_t)a4)) {
            uintptr_t a4_buf = *(const uintptr_t *)a4;
            if (ptr_ok(a4_buf)) frames_u = a4_buf;
        }
        if (frames_u == 0u) frames_u = *(const uintptr_t *)a3;
        if (ptr_ok(frames_u)) {
            const float *m = (const float *)frames_u;
            px = m[12];
            py = m[13];
            pz = m[14]; /* +48, +52, +56 */
            if (isfinite(px) && isfinite(py) && isfinite(pz)) {
                has_pos = 1;
                tx = px;
                ty = py;
                tz = pz;
                if (a2 > 0.0f && isfinite(a2) && *(const int32_t *)(a3 + 24) > 0) {
                    uintptr_t v_arr = *(const uintptr_t *)(a3 + 16);
                    if (ptr_ok(v_arr)) {
                        const float *lv = (const float *)v_arr;
                        if (isfinite(lv[0]) && isfinite(lv[1]) && isfinite(lv[2])) {
                            tx += lv[0] * a2;
                            ty += lv[1] * a2;
                            tz += lv[2] * a2;
                        }
                    }
                }
            }
        }
        has_pre_body = dp_read_model_bodies(model, pre_pos, pre_vel, &pre_v, &worst_k, &max_sub_d, &max_sub_v);
    }

    if (g_on[G_COOP_DIAG]) {
        unsigned int i, hit = DP_APPLY_SLOTS;
        spin_lock_acquire(&g_dp_apply_lock);
        for (i = 0u; i < DP_APPLY_SLOTS; i++) {
            if (g_dp_apply[i].model == (uintptr_t)model) {
                hit = i;
                break;
            }
        }
        if (hit == DP_APPLY_SLOTS) {
            for (i = 0u; i < DP_APPLY_SLOTS; i++) {
                if (g_dp_apply[i].model == 0u) {
                    hit = i;
                    break;
                }
            }
            if (hit == DP_APPLY_SLOTS) hit = (g_dp_apply_evict++) % DP_APPLY_SLOTS;
            memset(&g_dp_apply[hit], 0, sizeof(g_dp_apply[hit]));
            g_dp_apply[hit].model = (uintptr_t)model;
        }
        if (g_dp_apply[hit].has_mode && g_dp_apply[hit].tr_mode != tr_mode) {
            trailer_flip = 1;
        }
        g_dp_apply[hit].tr_mode = tr_mode;
        g_dp_apply[hit].has_mode = 1;

        if (has_pos && g_dp_apply[hit].has_pos) {
            float dx = px - g_dp_apply[hit].x;
            float dy = py - g_dp_apply[hit].y;
            float dz = pz - g_dp_apply[hit].z;
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (isfinite(d) && d < 500.0f) {
                err100 = dp_scale_clamp_u32(d, 100.0f, 50000u);
                if (d > 0.80f) fling_risk = 1;
            }
        }
        if (has_pos) {
            g_dp_apply[hit].x = px;
            g_dp_apply[hit].y = py;
            g_dp_apply[hit].z = pz;
            g_dp_apply[hit].has_pos = 1;
        }
        spin_lock_release(&g_dp_apply_lock);
    }

    ret = g_dp_orig_apply_model ? g_dp_orig_apply_model(model, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11) : 0ULL;

    if (g_on[G_COOP_DIAG]) {
        int tp = (ptr_ok_byte((uintptr_t)a10) && *a10 != 0u) ? 1 : 0;
        uint32_t allow_tp = (a6 != 0) ? 1u : 0u;
        uint32_t ext_ms = (a2 > 0.0f && isfinite(a2)) ? dp_scale_clamp_u32(a2, 1000.0f, 60000u) : 0u;
        int has_body_diff = 0;
        int sky_drift = 0;
        float pre_dy = 0.0f, post_dy = 0.0f, pre_berr = 0.0f, post_berr = 0.0f;
        float pre_v_peak = pre_v, post_v_peak = pre_v;

        if (has_pre_body) {
            has_post_body =
                dp_read_model_bodies(model, post_pos, post_vel, &post_v, &post_worst_k, &post_sub_d, &post_sub_v);
            pre_v_peak = (max_sub_v > pre_v) ? max_sub_v : pre_v;
            post_v_peak = has_post_body ? ((post_sub_v > post_v) ? post_sub_v : post_v) : pre_v_peak;
        }
        if (has_pos && has_pre_body) {
            float dx0 = pre_pos[0] - tx, dy0 = pre_pos[1] - ty, dz0 = pre_pos[2] - tz;
            float b0 = sqrtf(dx0 * dx0 + dy0 * dy0 + dz0 * dz0);
            float horiz0 = sqrtf(dx0 * dx0 + dz0 * dz0);
            has_body_diff = 1;
            pre_dy = pre_pos[1] - ty;
            pre_berr = isfinite(b0) ? b0 : 0.0f;
            if (has_post_body) {
                float dx1 = post_pos[0] - tx, dy1 = post_pos[1] - ty, dz1 = post_pos[2] - tz;
                float b1 = sqrtf(dx1 * dx1 + dy1 * dy1 + dz1 * dz1);
                post_dy = post_pos[1] - ty;
                post_berr = isfinite(b1) ? b1 : pre_berr;
            } else {
                post_dy = pre_dy;
                post_berr = pre_berr;
            }
            sky_drift = coop_diag_is_sky_drift_candidate(pre_dy, pre_berr, post_berr, isfinite(horiz0) ? horiz0 : 0.0f,
                                                         max_sub_d, pre_v_peak, pre_vel[1]);
        }

        if (has_pre_body && pre_v_peak >= 200.0f) __atomic_fetch_add(&g_coop_tp_fast, 1u, __ATOMIC_RELAXED);
        sr_coop_diag_stat_sync_apply(err100, fling_risk, tp, trailer_flip);
        if ((tp || sky_drift) && sr_coop_diag_should_record(COOP_DOM_SYNC, COOP_SEV_ANOM)) {
            int32_t pre_dy10 = dp_scale_clamp_i32(pre_dy, 10.0f, -32768, 32767);
            int32_t post_dy10 = dp_scale_clamp_i32(post_dy, 10.0f, -32768, 32767);
            uint32_t pre_berr100 = dp_scale_clamp_u32(pre_berr, 100.0f, 1000000u);
            uint32_t pre_v10_u = dp_scale_clamp_u32(pre_v_peak, 10.0f, 65535u);
            uint32_t post_v10_u = dp_scale_clamp_u32(post_v_peak, 10.0f, 65535u);
            uint32_t pl[6];
            pl[0] = err100;
            pl[1] = (uint32_t)tr_mode | ((allow_tp & 1u) << 8) | ((ext_ms & 0xFFFFu) << 16);
            pl[2] = (uint32_t)(uintptr_t)model;
            pl[3] = pre_berr100;
            pl[4] = (uint32_t)(uint16_t)(int16_t)pre_dy10 | ((uint32_t)(uint16_t)(int16_t)post_dy10 << 16);
            pl[5] = (pre_v10_u & 0xFFFFu) | ((post_v10_u & 0xFFFFu) << 16);

            if (tp) {
                char kv[288] = { 0 };
                dp_format_apply_kv(kv, sizeof(kv), "teleport=1 allow=", allow_tp, ext_ms, has_body_diff, ty, pre_pos[1],
                                   pre_dy, pre_berr, post_berr, pre_v_peak, post_v_peak, pre_vel[1],
                                   has_post_body ? post_vel[1] : pre_vel[1], worst_k, max_sub_d);
                sr_coop_diag_emit(COOP_DOM_SYNC, E_SYNC_TELEPORT, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_APPLY_MODEL,
                                  (uint32_t)(uintptr_t)model, err100, kv, COOP_PFMT_U32, pl);
            } else {
                ULONGLONG now_ms = GetTickCount64();
                int allow_sky = 0;
                unsigned int i;
                spin_lock_acquire(&g_dp_apply_lock);
                for (i = 0u; i < DP_APPLY_SLOTS; i++) {
                    if (g_dp_apply[i].model == (uintptr_t)model) {
                        int per_model_ok =
                            (g_dp_apply[i].last_sky_ms == 0ULL || now_ms >= g_dp_apply[i].last_sky_ms + 1000ULL);
                        int global_ok = (g_dp_sky_last_ms == 0ULL || now_ms >= g_dp_sky_last_ms + 200ULL);
                        if (per_model_ok && global_ok) {
                            g_dp_apply[i].last_sky_ms = now_ms;
                            g_dp_sky_last_ms = now_ms;
                            allow_sky = 1;
                        }
                        break;
                    }
                }
                spin_lock_release(&g_dp_apply_lock);
                if (allow_sky) {
                    char kv[288] = { 0 };
                    dp_format_apply_kv(kv, sizeof(kv), "sky_drift=1 allow=", allow_tp, ext_ms, has_body_diff, ty,
                                       pre_pos[1], pre_dy, pre_berr, post_berr, pre_v_peak, post_v_peak, pre_vel[1],
                                       has_post_body ? post_vel[1] : pre_vel[1], worst_k, max_sub_d);
                    sr_coop_diag_emit(COOP_DOM_SYNC, E_SYNC_SKY_DRIFT, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG,
                                      DP_APPLY_MODEL, (uint32_t)(uintptr_t)model, pre_berr100, kv, COOP_PFMT_U32, pl);
                }
            }
        }
        if (trailer_flip && sr_coop_diag_should_record(COOP_DOM_SYNC, COOP_SEV_TRACE)) {
            uint32_t pl[6] = { (uint32_t)tr_mode, err100, 0u, 0u, 0u, 0u };
            sr_coop_diag_emit(COOP_DOM_SYNC, E_SYNC_TRAILER_FLIP, COOP_SEV_TRACE, COOP_EVF_KNOWN_BUG, DP_APPLY_MODEL,
                              (uint32_t)(uintptr_t)model, (uint32_t)tr_mode, "trailer_flip=1", COOP_PFMT_U32, pl);
        }
    }
    return ret;
}

static uint64_t dp_wrap_truck_playback_impl(const uintptr_t *a1, const unsigned char *a2, const unsigned char *a3)
{
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)a1) && ptr_ok((uintptr_t)a2) && ptr_ok((uintptr_t)a3)) {
        uintptr_t drv_pp = *(const uintptr_t *)(a3 + 520);
        uintptr_t drv_tr = ptr_ok(drv_pp) ? *(const uintptr_t *)drv_pp : 0u;
        if (drv_tr == 0u || (ptr_ok(drv_tr) && *(const uint8_t *)(drv_tr + 0x74Au) != 0u)) {
            uint32_t delay_ms = (uint32_t)(g_on[G_COOP_SYNC] ? g_coop_interp_delay_ms : 33);
            uint32_t play_ms = *(const uint32_t *)(a2 + 8) - delay_ms;
            uintptr_t hdr_u = a1[0];
            uintptr_t ring_u = a1[1];
            uint32_t idx_cur = *(const uint32_t *)((const unsigned char *)a1 + 16);
            if (ptr_ok(hdr_u) && ptr_ok(ring_u)) {
                uint32_t elem_sz = *(const uint32_t *)hdr_u;
                if (elem_sz > 0u && elem_sz <= 65536u) {
                    const uint32_t *slot =
                        (const uint32_t *)(ring_u + (size_t)((idx_cur + 60u) % 60u) * ((size_t)elem_sz + 4u));
                    uint32_t latest_ms = *slot;
                    uint32_t min_ms = *(const uint32_t *)(a3 + 484);
                    if (latest_ms != 0u && latest_ms >= min_ms) {
                        int is_extrap = ((int32_t)(play_ms - latest_ms) >= 0) ? 1 : 0;
                        uint32_t extrap_ms = is_extrap ? (play_ms - latest_ms) : 0u;
                        if (extrap_ms > 200u) extrap_ms = 200u;
                        sr_coop_diag_stat_sync_playback(is_extrap, extrap_ms);
                    }
                }
            }
        }
    }
    return g_dp_orig_truck_playback ? g_dp_orig_truck_playback(a1, a2, a3) : 0ULL;
}

static void dp_own_start_observe(void *pol, void *client_obj, void *ent, int is_yield)
{
    uint64_t eid = 0ULL;
    uint32_t peer_id = 0u;
    if (!g_on[G_COOP_DIAG]) return;
    if (ptr_ok((uintptr_t)ent)) {
        eid = *(const uint64_t *)((const unsigned char *)ent + 24u);
    }
    if (ptr_ok((uintptr_t)pol) && ptr_ok((uintptr_t)client_obj)) {
        uintptr_t slots_base = *(const uintptr_t *)((const unsigned char *)pol + 8u);
        if (ptr_ok(slots_base) && (uintptr_t)client_obj >= slots_base) {
            uint32_t idx = (uint32_t)(((uintptr_t)client_obj - slots_base) / 220u);
            if (idx < 32u) {
                uint32_t nonce = *(const uint32_t *)(slots_base + (size_t)idx * 220u);
                peer_id = (nonce << 5) | (idx & 0x1Fu);
            }
        }
    }
    sr_coop_diag_own_transfer_start(eid, peer_id, is_yield);
}

static uint64_t dp_wrap_own_start_give_impl(void *pol, void *client_obj, void *ent)
{
    dp_own_start_observe(pol, client_obj, ent, 0);
    return g_dp_orig_own_start_give ? g_dp_orig_own_start_give(pol, client_obj, ent) : 0ULL;
}

static uint64_t dp_wrap_own_start_yield_impl(void *pol, void *client_obj, void *ent)
{
    dp_own_start_observe(pol, client_obj, ent, 1);
    return g_dp_orig_own_start_yield ? g_dp_orig_own_start_yield(pol, client_obj, ent) : 0ULL;
}

static void coop_probe_own_ack_impl(void *pol, void *a2, uint64_t eid)
{
    uint32_t late_ms;
    (void)pol;
    (void)a2;
    late_ms = coop_own_check_late_ack(eid, GetTickCount64());
    if (late_ms > 0u) {
        if (g_event_log) {
            char buf[128], *p = buf;
            p = ps(p, "[CoopNetFix] #2A LATE ACK split-brain risk eid=0x");
            p = px(p, (unsigned int)(eid >> 32), 8);
            p = px(p, (unsigned int)eid, 8);
            p = ps(p, " late_ms=");
            p = pu(p, late_ms);
            *p = 0;
            coop_log_line(buf);
        }
        if (g_on[G_COOP_DIAG]) {
            uint32_t pl[6] = { (uint32_t)(eid >> 32), (uint32_t)eid, late_ms, 0u, 0u, 0u };
            char kv[96], *kp = kv;
            kp = ps(kp, "eid=0x");
            kp = px(kp, (unsigned int)(eid >> 32), 8);
            kp = px(kp, (unsigned int)eid, 8);
            kp = ps(kp, " late_ms=");
            kp = pu(kp, late_ms);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_OWN, E_OWN_LATE_ACK_2A, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_OWN_ACK,
                              (uint32_t)eid, late_ms, kv, COOP_PFMT_U32, pl);
        }
    }
    if (!g_on[G_COOP_DIAG]) return;
    sr_coop_diag_own_ack(eid);
}

static uint64_t dp_wrap_own_disc_impl(void *pol, uint32_t peer_id)
{
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)pol)) {
        uintptr_t slots_base = *(const uintptr_t *)((const unsigned char *)pol + 8u);
        uint64_t pending_eid = 0ULL;
        uint8_t state = 0u;
        if (ptr_ok(slots_base)) {
            uintptr_t entry = slots_base + (size_t)(peer_id & 0x1Fu) * 220u;
            if (*(const uint32_t *)entry != 0u) {
                uintptr_t vec_ptr = *(const uintptr_t *)(entry + 12u);
                int32_t cnt = *(const int32_t *)(entry + 20u);
                if (cnt > 0 && ptr_ok(vec_ptr)) {
                    uintptr_t first_ent = *(const uintptr_t *)vec_ptr;
                    state = 1u;
                    if (ptr_ok(first_ent)) {
                        pending_eid = *(const uint64_t *)(first_ent + 24u);
                    }
                }
            }
        }
        sr_coop_diag_own_disconnect(peer_id, pending_eid, state);
    }
    return g_dp_orig_own_disc ? g_dp_orig_own_disc(pol, peer_id) : 0ULL;
}

static uint64_t dp_own_read_truck_eid(const unsigned char *net_truck)
{
    uintptr_t drv_pp, drv_tr;
    if (!ptr_ok((uintptr_t)net_truck)) return 0ULL;
    drv_pp = *(const uintptr_t *)(net_truck + 520u);
    drv_tr = ptr_ok(drv_pp) ? *(const uintptr_t *)drv_pp : 0u;
    return (uint64_t)(drv_tr ? drv_tr : (uintptr_t)net_truck);
}

static uint64_t dp_wrap_own_regain_impl(unsigned char *net_truck)
{
    if (g_on[G_COOP_DIAG]) {
        sr_coop_diag_own_switch(dp_own_read_truck_eid(net_truck), 0u);
    }
    return g_dp_orig_own_regain ? g_dp_orig_own_regain(net_truck) : 0ULL;
}

static void *dp_wrap_own_remote_impl(unsigned char *net_truck)
{
    if (g_on[G_COOP_DIAG]) {
        sr_coop_diag_own_switch(dp_own_read_truck_eid(net_truck), 1u);
    }
    return g_dp_orig_own_remote ? g_dp_orig_own_remote(net_truck) : NULL;
}

static uint64_t dp_wrap_remote_wheel_wake_impl(void *wmodel, const unsigned char *truck_state, int widx)
{
    uint32_t pre_skips = __atomic_load_n(&g_coop_wheel_sleep_skips, __ATOMIC_RELAXED);
    uint64_t ret = g_dp_orig_wheel_wake ? g_dp_orig_wheel_wake(wmodel, truck_state, widx) : 0ULL;
    if (g_on[G_COOP_DIAG] && __atomic_load_n(&g_coop_wheel_sleep_skips, __ATOMIC_RELAXED) == pre_skips &&
        ptr_ok((uintptr_t)truck_state) && widx >= 0 && widx < 32) {
        uintptr_t arr_u = *(const uintptr_t *)(truck_state + 168u);
        if (ptr_ok(arr_u)) {
            float omega = *(const float *)(arr_u + (size_t)widx * 12u);
            if (isfinite(omega)) {
                sr_coop_diag_stat_wheel_wake((uint64_t)(uintptr_t)truck_state, widx, omega);
            }
        }
    }
    return ret;
}

static void coop_probe_repl_client_conn_impl(void *repl_mgr, const void *err_code, const void *net_obj)
{
    if (!g_on[G_COOP_DIAG]) return;
    if (ptr_ok((uintptr_t)repl_mgr) && ptr_ok((uintptr_t)net_obj)) {
        uint32_t val = *(const uint32_t *)((const unsigned char *)net_obj + 8u);
        uint32_t idx = val & 0x1Fu;
        uint32_t nonce = val >> 5;
        uint32_t status = *(const uint32_t *)((const unsigned char *)repl_mgr + 0x18u);
        uint32_t jcnt = *(const uint32_t *)((const unsigned char *)repl_mgr + 0x1Cu);
        uint32_t jcap = *(const uint32_t *)((const unsigned char *)repl_mgr + 0x20u);
        uint32_t live = dp_count_repl_live_clients((const unsigned char *)repl_mgr);
        int32_t err = ptr_ok((uintptr_t)err_code) ? *(const int32_t *)err_code : 0;
        uint32_t pl[6] = { val, idx, nonce, status, jcnt, (jcap << 16) | (live & 0xFFFFu) };
        char kv[176], *kp = kv;
        kp = ps(kp, "idx=");
        kp = pu(kp, idx);
        kp = ps(kp, " nonce=");
        kp = pu(kp, nonce);
        kp = ps(kp, " status=");
        kp = pu(kp, status);
        kp = ps(kp, " err=");
        if (err < 0) {
            *kp++ = '-';
            kp = pu(kp, (unsigned int)(-(int64_t)err));
        } else {
            kp = pu(kp, (unsigned int)err);
        }
        kp = ps(kp, " jcnt=");
        kp = pu(kp, jcnt);
        kp = ps(kp, " jcap=");
        kp = pu(kp, jcap);
        kp = ps(kp, " live=");
        kp = pu(kp, live);
        *kp = 0;
        dp_emit_mesh_ev(E_REPL_CLIENT_CONN, COOP_SEV_INFO, 0u, DP_REPL_CLIENT_CONN, idx, nonce, kv, COOP_PFMT_U32, pl);
        dp_check_repl_zombie_state(repl_mgr, DP_REPL_CLIENT_CONN, 0, "repl_conn");
    }
}

static void dp_wrap_repl_client_disc_impl(void *repl_mgr, const uint32_t *p_node_id)
{
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)repl_mgr) && ptr_ok((uintptr_t)p_node_id)) {
        uint32_t val = *p_node_id;
        uint32_t idx = val & 0x1Fu;
        uint32_t nonce = val >> 5;
        uint32_t status = *(const uint32_t *)((const unsigned char *)repl_mgr + 0x18u);
        uint32_t jcnt = *(const uint32_t *)((const unsigned char *)repl_mgr + 0x1Cu);
        uint32_t jcap = *(const uint32_t *)((const unsigned char *)repl_mgr + 0x20u);
        uint32_t live = dp_count_repl_live_clients((const unsigned char *)repl_mgr);
        uint32_t pl[6] = { val, idx, nonce, status, jcnt, (jcap << 16) | (live & 0xFFFFu) };
        char kv[160], *kp = kv;
        kp = ps(kp, "idx=");
        kp = pu(kp, idx);
        kp = ps(kp, " nonce=");
        kp = pu(kp, nonce);
        kp = ps(kp, " status=");
        kp = pu(kp, status);
        kp = ps(kp, " jcnt=");
        kp = pu(kp, jcnt);
        kp = ps(kp, " jcap=");
        kp = pu(kp, jcap);
        kp = ps(kp, " live=");
        kp = pu(kp, live);
        *kp = 0;
        dp_emit_mesh_ev(E_REPL_CLIENT_DISC, COOP_SEV_INFO, 0u, DP_VT_REPL_CLIENT_DISC, idx, nonce, kv, COOP_PFMT_U32,
                        pl);
    }
    if (g_dp_orig_repl_client_disc) g_dp_orig_repl_client_disc(repl_mgr, p_node_id);
    if (g_on[G_COOP_DIAG]) {
        dp_check_repl_zombie_state(repl_mgr, DP_VT_REPL_CLIENT_DISC, 1, "repl_disc");
    }
}

static int64_t dp_wrap_sess_data_err_impl(void *session, uint32_t peer_slot)
{
    int can_read =
        (g_on[G_COOP_DIAG] && peer_slot < 32u && ptr_ok((uintptr_t)session + (size_t)peer_slot * 368u + 560u)) ? 1 : 0;
    int32_t before_cnt = 0;
    int64_t ret;

    if (can_read) {
        before_cnt = *(const int32_t *)((const unsigned char *)session + (size_t)peer_slot * 368u + 560u);
    }
    ret = g_dp_orig_sess_data_err ? g_dp_orig_sess_data_err(session, peer_slot) : 0LL;
    if (can_read) {
        int32_t after_cnt = *(const int32_t *)((const unsigned char *)session + (size_t)peer_slot * 368u + 560u);
        if (after_cnt > before_cnt) {
            uint32_t pl[6] = { peer_slot, (uint32_t)before_cnt, (uint32_t)after_cnt, 0u, 0u, 0u };
            char kv[96], *kp = kv;
            sr_coop_diag_stat_rs_data_err();
            kp = ps(kp, "peer=");
            kp = pu(kp, peer_slot);
            kp = ps(kp, " err_cnt=");
            kp = pu(kp, (unsigned int)after_cnt);
            *kp = 0;
            sr_coop_diag_emit(COOP_DOM_RS, E_RS_DATA_ERROR, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_VT_SESS_DATA_ERR,
                              peer_slot, (uint32_t)after_cnt, kv, COOP_PFMT_U32, pl);
        }
    }
    return ret;
}

static uint64_t dp_wrap_rs_recv_timeout_impl(void *ch, const void *reason_arg)
{
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)ch)) {
        int32_t local_ch = *(const int32_t *)((const unsigned char *)ch + 0x58u);
        int32_t state = *(const int32_t *)((const unsigned char *)ch + 0x68u);
        uint32_t last_act = *(const uint32_t *)((const unsigned char *)ch + (size_t)525679u * 4u);
        uint32_t last_recv = *(const uint32_t *)((const unsigned char *)ch + (size_t)525681u * 4u);
        uint32_t inact = *(const uint32_t *)((const unsigned char *)ch + (size_t)591505u * 4u);
        uint32_t pl[6] = { (uint32_t)local_ch, (uint32_t)state, last_act, last_recv, inact, 0u };
        char kv[160], *kp = kv;
        sr_coop_diag_stat_rs_timeout();
        kp = ps(kp, "local_ch=");
        kp = pu(kp, (unsigned int)local_ch);
        kp = ps(kp, " state=");
        kp = pu(kp, (unsigned int)state);
        kp = ps(kp, " act=");
        kp = pu(kp, last_act);
        kp = ps(kp, " recv=");
        kp = pu(kp, last_recv);
        kp = ps(kp, " inact=");
        kp = pu(kp, inact);
        *kp = 0;
        sr_coop_diag_emit(COOP_DOM_RS, E_RS_RECV_TIMEOUT, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_RS_RECV_TIMEOUT,
                          (uint32_t)local_ch, inact, kv, COOP_PFMT_U32, pl);
    }
    return g_dp_orig_rs_recv_timeout ? g_dp_orig_rs_recv_timeout(ch, reason_arg) : 0ULL;
}

static void coop_probe_mesh_conn_fail_impl(const void *mesh_conn, const void *ds_reason)
{
    char reason[24];
    (void)mesh_conn;
    if (!g_on[G_COOP_DIAG]) return;
    dp_read_ds_string(ds_reason, reason, (unsigned int)sizeof(reason));
    {
        char kv[64], *kp = kv;
        kp = ps(kp, "reason=");
        kp = ps(kp, reason);
        *kp = 0;
        dp_emit_mesh_ev(E_MESH_CONN_FAIL, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_MESH_CONN_FAIL, 0u, 0u, kv,
                        COOP_PFMT_TAG, reason);
    }
}

static int dp_read_bitstream_info(const void *stream, int32_t *out_cur, int32_t *out_end, uint8_t *out_err)
{
    const unsigned char *s;
    int32_t base_bit, cur_bit, len_bit;
    if (!ptr_ok((uintptr_t)stream)) return 0;
    s = (const unsigned char *)stream;
    base_bit = *(const int32_t *)(s + 32u);
    cur_bit = *(const int32_t *)(s + 36u);
    len_bit = *(const int32_t *)(s + 40u);
    *out_cur = cur_bit;
    *out_end = base_bit + len_bit;
    *out_err = *(const uint8_t *)(s + 10u);
    return 1;
}

static unsigned char dp_wrap_truck_unpack_impl(void *stream, void *ctx, void *state)
{
    int32_t pre_cur = 0, pre_end = 0;
    uint8_t pre_err = 0u;
    int has_pre = 0;
    unsigned char ok;

    if (g_on[G_COOP_DIAG]) {
        has_pre = dp_read_bitstream_info(stream, &pre_cur, &pre_end, &pre_err);
    }
    ok = g_dp_orig_truck_unpack ? g_dp_orig_truck_unpack(stream, ctx, state) : 0u;
    if (!g_on[G_COOP_DIAG]) return ok;

    if (!ok) {
        ULONGLONG now_ms = GetTickCount64();
        sr_coop_diag_stat_rx_unpack_fail();
        if (now_ms >= g_dp_rx_unpack_ts + 2000ULL && sr_coop_diag_should_record(COOP_DOM_SYNC, COOP_SEV_ANOM)) {
            int32_t post_cur = 0, post_end = 0, rem_bit = -1;
            uint8_t post_err = 0u;
            int has_post = dp_read_bitstream_info(stream, &post_cur, &post_end, &post_err);
            uint32_t mode = ptr_ok((uintptr_t)state) ? *(const uint32_t *)state : 0xFFFFFFFFu;
            const char *reason;
            uint32_t pl[6];
            char kv[160] = { 0 };
            char *kp = kv, *ke = kv + sizeof(kv) - 1u;

            if (has_post) rem_bit = post_end - post_cur;
            reason = !has_post ? "no_stream" : ((post_end > 0 && rem_bit <= 32) ? "eof" : "parse");
            pl[0] = (uint32_t)(uintptr_t)state;
            pl[1] = has_pre ? (uint32_t)pre_cur : 0xFFFFFFFFu;
            pl[2] = has_post ? (uint32_t)post_cur : 0xFFFFFFFFu;
            pl[3] = has_post ? (uint32_t)post_end : 0u;
            pl[4] = (uint32_t)post_err | ((uint32_t)pre_err << 8);
            pl[5] = mode;

            kp = dp_safe_ps(kp, ke, "unpack=fail pre=");
            kp = dp_safe_pi(kp, ke, has_pre ? pre_cur : -1);
            kp = dp_safe_ps(kp, ke, " post=");
            kp = dp_safe_pi(kp, ke, has_post ? post_cur : -1);
            kp = dp_safe_ps(kp, ke, " end=");
            kp = dp_safe_pi(kp, ke, has_post ? post_end : -1);
            kp = dp_safe_ps(kp, ke, " rem=");
            kp = dp_safe_pi(kp, ke, rem_bit);
            kp = dp_safe_ps(kp, ke, " err=");
            kp = dp_safe_pu(kp, ke, (uint64_t)post_err);
            kp = dp_safe_ps(kp, ke, " mode=");
            kp = dp_safe_pu(kp, ke, (uint64_t)mode);
            kp = dp_safe_ps(kp, ke, " reason=");
            kp = dp_safe_ps(kp, ke, reason);
            *kp = 0;

            g_dp_rx_unpack_ts = now_ms;
            sr_coop_diag_emit(COOP_DOM_SYNC, E_SYNC_UNPACK_FAIL, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_TRUCK_UNPACK,
                              (uint32_t)(uintptr_t)state, mode, kv, COOP_PFMT_U32, pl);
        }
        return ok;
    }

    if (ptr_ok((uintptr_t)state)) {
        uintptr_t addons_ptr = *(const uintptr_t *)((const unsigned char *)state + 184u);
        int32_t addons_cnt = *(const int32_t *)((const unsigned char *)state + 192u);
        if (addons_cnt > 0 && addons_cnt <= 64 && ptr_ok(addons_ptr)) {
            int32_t i;
            uint32_t used_mask = 0u;
            int oob = 0, dup = 0;
            for (i = 0; i < addons_cnt; i++) {
                int32_t slot = *(const int32_t *)(addons_ptr + (size_t)i * 168u + 68u);
                if (slot == -1) continue;
                if (slot < -1 || slot > 15) {
                    oob = 1;
                } else {
                    uint32_t bit = 1u << (unsigned int)slot;
                    if (used_mask & bit) dup = 1;
                    used_mask |= bit;
                }
            }
            if (oob || dup) {
                ULONGLONG now_ms = GetTickCount64();
                sr_coop_diag_stat_rx_cargo_bad();
                if (now_ms >= g_dp_rx_cargo_ts + 2000ULL && sr_coop_diag_should_record(COOP_DOM_SYNC, COOP_SEV_ANOM)) {
                    uint32_t pl[6] = {
                        (uint32_t)(uintptr_t)state, (uint32_t)addons_cnt, (uint32_t)oob, (uint32_t)dup, used_mask, 0u
                    };
                    char kv[128], *kp = kv;
                    g_dp_rx_cargo_ts = now_ms;
                    kp = ps(kp, "addons=");
                    kp = pu(kp, (unsigned int)addons_cnt);
                    kp = ps(kp, " oob=");
                    kp = pu(kp, (unsigned int)oob);
                    kp = ps(kp, " dup=");
                    kp = pu(kp, (unsigned int)dup);
                    kp = ps(kp, " mask=0x");
                    kp = px(kp, used_mask, 4);
                    *kp = 0;
                    sr_coop_diag_emit(COOP_DOM_SYNC, E_RX_CARGO_SLOT_BAD, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG,
                                      DP_TRUCK_UNPACK, (uint32_t)(uintptr_t)state, used_mask, kv, COOP_PFMT_U32, pl);
                }
            }
        }
    }
    return ok;
}

static void coop_probe_rs_alert_hub_impl(const void *entry, int32_t time_ms, uint32_t ch_id, uint32_t ev_code)
{
    ULONGLONG now_ms;
    unsigned int bkt;
    uint16_t eid;
    uint8_t sev, eflags = 0u;
    const char *tag = NULL;
    uint32_t cnt = 0u;
    if (!g_on[G_COOP_DIAG]) return;
    if (ptr_ok((uintptr_t)entry)) {
        cnt = *(const uint32_t *)((const unsigned char *)entry + 0x10u);
    }

    sr_coop_diag_stat_rs_alert_ch(ch_id, ev_code, cnt);

    if (ev_code == 9u) {
        bkt = 9u;
        eid = E_RS_WIN_OVERFLOW;
        sev = COOP_SEV_ANOM;
        eflags = COOP_EVF_KNOWN_BUG;
        tag = "9(win_overflow_224)";
    } else if (ev_code == 12u) {
        bkt = 12u;
        eid = E_RS_RECV_SPIKE;
        sev = COOP_SEV_WARN;
        tag = "12(recv_inact_spike)";
    } else if (ev_code == 7u || ev_code == 8u) {
        bkt = ev_code;
        eid = E_RS_PKT_DROP;
        sev = COOP_SEV_WARN;
        tag = (ev_code == 7u) ? "7(pkt_drop_thresh)" : "8(pkt_lost_or_drop)";
    } else if (ev_code == 4u) {
        bkt = 4u;
        eid = E_RS_ANCIENT_PKT;
        sev = COOP_SEV_WARN;
        tag = "4(discard_ancient_pkt)";
    } else {
        bkt = (ev_code < 23u) ? ev_code : 23u;
        eid = E_RS_ALERT_OTHER;
        sev = COOP_SEV_INFO;
    }

    if (!sr_coop_diag_should_record(COOP_DOM_RS, sev)) return;
    now_ms = GetTickCount64();
    if (g_dp_rs_alert_ts[bkt] != 0ULL && now_ms < g_dp_rs_alert_ts[bkt] + 1000ULL) return;
    g_dp_rs_alert_ts[bkt] = now_ms;

    {
        uint32_t pl[6] = { ch_id, ev_code, (uint32_t)time_ms, cnt, 0u, 0u };
        char kv[128], *kp = kv;
        kp = ps(kp, "ch=");
        kp = pu(kp, ch_id);
        kp = ps(kp, " ev=");
        if (tag) {
            kp = ps(kp, tag);
        } else {
            kp = pu(kp, ev_code);
        }
        kp = ps(kp, " t=");
        if (time_ms < 0) {
            *kp++ = '-';
            kp = pu(kp, (unsigned int)(-(int64_t)time_ms));
        } else {
            kp = pu(kp, (unsigned int)time_ms);
        }
        *kp = 0;
        sr_coop_diag_emit(COOP_DOM_RS, eid, sev, eflags, DP_RS_ALERT_HUB, ch_id, ev_code, kv, COOP_PFMT_U32, pl);
    }
}

static const char *dp_mm_warn_name(uint32_t code)
{
    switch (code) {
    case 0u: return "FULL_PARTY";
    case 1u: return "JOIN_DISABLED";
    case 2u: return "FULL_LOBBY";
    case 3u: return "SESSION_NOT_FOUND";
    case 4u: return "CROSSPLAY_SESSION_SYNC_FAILED";
    case 5u: return "FAILED_TO_JOIN_GAME_SESSION";
    default: return "UNKNOWN";
    }
}

static void coop_probe_mm_join_warn_impl(void *mm_client, uint32_t warn_code, int32_t detail_code)
{
    const char *cname;
    char kv[128], *kp = kv;
    (void)mm_client;
    if (!g_on[G_COOP_DIAG]) return;
    if (!sr_coop_diag_should_record(COOP_DOM_MESH, COOP_SEV_ANOM)) return;
    cname = dp_mm_warn_name(warn_code);
    kp = ps(kp, "code=");
    kp = ps(kp, cname);
    kp = ps(kp, "(");
    kp = pu(kp, warn_code);
    kp = ps(kp, ") detail=");
    if (detail_code < 0) {
        *kp++ = '-';
        kp = pu(kp, (unsigned int)(-(int64_t)detail_code));
    } else {
        kp = pu(kp, (unsigned int)detail_code);
    }
    *kp = 0;
    sr_coop_diag_emit(COOP_DOM_MESH, E_MM_JOIN_WARN, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_MM_JOIN_WARN, warn_code,
                      (uint32_t)detail_code, kv, COOP_PFMT_TAG, cname);
}

static const char *dp_party_mm_state_name(int32_t st)
{
    switch (st) {
    case 0: return "IDLE";
    case 1: return "JOINING_MATCH";
    case 2: return "JOIN_MATCH_FAILED";
    case 3: return "IN_MATCH";
    case 4: return "LEAVING_MATCH";
    default: return "UNKNOWN";
    }
}

static void coop_probe_party_mm_state_impl(void *party_mm_mgr, int32_t new_state)
{
    int32_t old_state = -1;
    uint8_t sev, eflags;
    char kv[128], *kp = kv;
    int32_t pl[6];
    if (!g_on[G_COOP_DIAG]) return;
    if (ptr_ok((uintptr_t)party_mm_mgr)) {
        old_state = *(const int32_t *)((const unsigned char *)party_mm_mgr + 0x24u);
    }
    if (new_state == 2 || (old_state == 3 && new_state == 1)) {
        sev = COOP_SEV_ANOM;
        eflags = COOP_EVF_KNOWN_BUG;
    } else {
        sev = COOP_SEV_INFO;
        eflags = 0u;
    }
    if (!sr_coop_diag_should_record(COOP_DOM_MESH, sev)) return;
    pl[0] = old_state;
    pl[1] = new_state;
    pl[2] = 0;
    pl[3] = 0;
    pl[4] = 0;
    pl[5] = 0;
    kp = ps(kp, "old=");
    kp = ps(kp, dp_party_mm_state_name(old_state));
    kp = ps(kp, "(");
    if (old_state < 0) {
        *kp++ = '-';
        kp = pu(kp, (unsigned int)(-(int64_t)old_state));
    } else {
        kp = pu(kp, (unsigned int)old_state);
    }
    kp = ps(kp, ") new=");
    kp = ps(kp, dp_party_mm_state_name(new_state));
    kp = ps(kp, "(");
    if (new_state < 0) {
        *kp++ = '-';
        kp = pu(kp, (unsigned int)(-(int64_t)new_state));
    } else {
        kp = pu(kp, (unsigned int)new_state);
    }
    kp = ps(kp, ")");
    *kp = 0;
    sr_coop_diag_emit(COOP_DOM_MESH, E_PARTY_MM_STATE, sev, eflags, DP_PARTY_MM_STATE, (uint32_t)old_state,
                      (uint32_t)new_state, kv, COOP_PFMT_I32, pl);
}

static void dp_emit_mesh_join_reject(uint16_t probe_id, const char *src_tag, uint32_t src_id, uint32_t peer_id,
                                     const void *ds_reason)
{
    char reason[24];
    if (!g_on[G_COOP_DIAG] || !sr_coop_diag_should_record(COOP_DOM_MESH, COOP_SEV_ANOM)) return;
    dp_read_ds_string(ds_reason, reason, (unsigned int)sizeof(reason));
    {
        char kv[112], *kp = kv;
        kp = ps(kp, "src=");
        kp = ps(kp, src_tag);
        kp = ps(kp, " peer=");
        kp = pu(kp, peer_id);
        kp = ps(kp, " reason=");
        kp = ps(kp, reason);
        *kp = 0;
        dp_emit_mesh_ev(E_MESH_JOIN_REJECT, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, probe_id, peer_id, src_id, kv,
                        COOP_PFMT_TAG, reason);
    }
}

static void dp_wrap_mesh_join_ask_reject_impl(void *session, uint32_t peer_id, const void *ds_reason)
{
    dp_emit_mesh_join_reject(DP_MESH_JOIN_ASK_REJECT, "JoinAsk", 1u, peer_id, ds_reason);
    if (g_dp_orig_mesh_join_ask_reject) g_dp_orig_mesh_join_ask_reject(session, peer_id, ds_reason);
}

static void dp_wrap_mesh_join_req_reject_impl(void *session, uint32_t peer_id, const void *ds_reason)
{
    dp_emit_mesh_join_reject(DP_MESH_JOIN_REQ_REJECT, "JoinRequest", 2u, peer_id, ds_reason);
    if (g_dp_orig_mesh_join_req_reject) g_dp_orig_mesh_join_req_reject(session, peer_id, ds_reason);
}

static int32_t dp_wrap_mesh_join_dup_addr_impl(void *addr_tbl, const void *addr)
{
    int32_t ret = g_dp_orig_mesh_join_dup_addr ? g_dp_orig_mesh_join_dup_addr(addr_tbl, addr) : -1;
    if (g_on[G_COOP_DIAG] && ret != -1 && sr_coop_diag_should_record(COOP_DOM_MESH, COOP_SEV_ANOM)) {
        uint32_t active_mask = 0u, active_cnt = 0u, addr_cnt = 0u;
        if (ptr_ok((uintptr_t)addr_tbl)) {
            const unsigned char *mesh = (const unsigned char *)addr_tbl - 0xD58u;
            if (ptr_ok((uintptr_t)mesh)) {
                active_mask = *(const uint32_t *)(mesh + 0xC3Cu);
                active_cnt = *(const uint32_t *)(mesh + 0xC40u);
                addr_cnt = *(const uint32_t *)(mesh + 0x11D8u);
            }
        }
        {
            uint32_t pl[6] = { (uint32_t)ret, active_cnt, active_mask, addr_cnt, 0u, 0u };
            char kv[128], *kp = kv;
            kp = ps(kp, "dup_idx=");
            kp = pu(kp, (unsigned int)ret);
            kp = ps(kp, " active=");
            kp = pu(kp, active_cnt);
            kp = ps(kp, " mask=0x");
            kp = px(kp, active_mask, 8);
            kp = ps(kp, " addr_cnt=");
            kp = pu(kp, addr_cnt);
            *kp = 0;
            dp_emit_mesh_ev(E_MESH_JOIN_DUP_ADDR, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_MESH_JOIN_DUP_ADDR,
                            (uint32_t)ret, addr_cnt, kv, COOP_PFMT_U32, pl);
        }
    }
    return ret;
}

static uint64_t dp_wrap_mesh_join_fail_peer_impl(void *session, uint32_t *out_peer_id, uint64_t a3, void *addr,
                                                 void *a5)
{
    uint64_t ret =
        g_dp_orig_mesh_join_fail_peer ? g_dp_orig_mesh_join_fail_peer(session, out_peer_id, a3, addr, a5) : 0ULL;
    if (g_on[G_COOP_DIAG] && ptr_ok((uintptr_t)out_peer_id)) {
        uint32_t pid = *out_peer_id;
        if ((pid & 0xFFFFFFE0u) == 0u && sr_coop_diag_should_record(COOP_DOM_MESH, COOP_SEV_ANOM)) {
            uint32_t pl[6] = { pid, 0u, 0u, 0u, 0u, 0u };
            char kv[64], *kp = kv;
            kp = ps(kp, "out_peer=");
            kp = pu(kp, pid);
            *kp = 0;
            dp_emit_mesh_ev(E_MESH_JOIN_FAIL_PEER, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, DP_MESH_JOIN_FAIL_PEER, pid, 0u,
                            kv, COOP_PFMT_U32, pl);
        }
    }
    return ret;
}

void dp_reset_originals(void)
{
    g_dp_orig_case5_fn = NULL;
    g_dp_orig_case5_unreg = NULL;
    g_dp_orig_mesh_admit = NULL;
    g_dp_orig_mesh_send_disc = NULL;
    g_dp_orig_repl_node_disc = NULL;
    g_dp_orig_mesh_reg_peer = NULL;
    g_dp_orig_mesh_unreg_peer = NULL;
    g_dp_orig_rs_rate_set = NULL;
    g_dp_orig_rs_send_loop = NULL;
    g_dp_orig_repl_pass1 = NULL;
    g_dp_orig_repl_pass2 = NULL;
    g_dp_orig_repl_frag_send = NULL;
    g_dp_orig_truck_capture = NULL;
    g_dp_orig_apply_model = NULL;
    g_dp_orig_truck_playback = NULL;
    g_dp_orig_own_start_give = NULL;
    g_dp_orig_own_start_yield = NULL;
    g_dp_orig_own_disc = NULL;
    g_dp_orig_own_regain = NULL;
    g_dp_orig_own_remote = NULL;
    g_dp_orig_wheel_wake = NULL;
    g_dp_orig_repl_client_disc = NULL;
    g_dp_orig_sess_data_err = NULL;
    g_dp_orig_rs_recv_timeout = NULL;
    g_dp_orig_truck_unpack = NULL;
    g_dp_orig_mesh_join_ask_reject = NULL;
    g_dp_orig_mesh_join_req_reject = NULL;
    g_dp_orig_mesh_join_dup_addr = NULL;
    g_dp_orig_mesh_join_fail_peer = NULL;
}

void dp_assign_orig(int idx, unsigned char *fn)
{
    switch (idx) {
    case DP_MESH_CASE5_CALL: g_dp_orig_case5_fn = fn; break;
    case DP_MESH_CASE5_UNREG: g_dp_orig_case5_unreg = (PFN_DpCase5Unreg)(void *)fn; break;
    case DP_MESH_ADMIT: g_dp_orig_mesh_admit = (PFN_DpMeshAdmit)(void *)fn; break;
    case DP_MESH_SEND_DISC: g_dp_orig_mesh_send_disc = (PFN_DpMeshSendDisc)(void *)fn; break;
    case DP_VT_REPL_NODE_DISC: g_dp_orig_repl_node_disc = (PFN_DpReplNodeDisc)(void *)fn; break;
    case DP_VT_MESH_REG_PEER: g_dp_orig_mesh_reg_peer = (PFN_DpMeshRegPeer)(void *)fn; break;
    case DP_VT_MESH_UNREG_PEER: g_dp_orig_mesh_unreg_peer = (PFN_DpMeshUnregPeer)(void *)fn; break;
    case DP_RS_RATE_SET: g_dp_orig_rs_rate_set = (PFN_DpRsRateSet)(void *)fn; break;
    case DP_RS_SEND_LOOP: g_dp_orig_rs_send_loop = (PFN_DpRsSendLoop)(void *)fn; break;
    case DP_REPL_PASS1: g_dp_orig_repl_pass1 = (PFN_DpReplSendPass)(void *)fn; break;
    case DP_REPL_PASS2: g_dp_orig_repl_pass2 = (PFN_DpReplSendPass)(void *)fn; break;
    case DP_REPL_FRAG_SEND: g_dp_orig_repl_frag_send = (PFN_DpReplFragSend)(void *)fn; break;
    case DP_TRUCK_CAPTURE: g_dp_orig_truck_capture = (PFN_DpTruckCapture)(void *)fn; break;
    case DP_APPLY_MODEL: g_dp_orig_apply_model = (PFN_DpApplyModel)(void *)fn; break;
    case DP_TRUCK_PLAYBACK: g_dp_orig_truck_playback = (PFN_DpTruckPlayback)(void *)fn; break;
    case DP_OWN_START_GIVE: g_dp_orig_own_start_give = (PFN_DpOwnStart)(void *)fn; break;
    case DP_OWN_START_YIELD: g_dp_orig_own_start_yield = (PFN_DpOwnStart)(void *)fn; break;
    case DP_OWN_DISC: g_dp_orig_own_disc = (PFN_DpOwnDisc)(void *)fn; break;
    case DP_OWN_REGAIN: g_dp_orig_own_regain = (PFN_DpOwnRegain)(void *)fn; break;
    case DP_OWN_REMOTE: g_dp_orig_own_remote = (PFN_DpOwnRemote)(void *)fn; break;
    case DP_REMOTE_WHEEL_WAKE: g_dp_orig_wheel_wake = (PFN_DpWheelWake)(void *)fn; break;
    case DP_VT_REPL_CLIENT_DISC: g_dp_orig_repl_client_disc = (PFN_DpReplClientDisc)(void *)fn; break;
    case DP_VT_SESS_DATA_ERR: g_dp_orig_sess_data_err = (PFN_DpSessDataErr)(void *)fn; break;
    case DP_RS_RECV_TIMEOUT: g_dp_orig_rs_recv_timeout = (PFN_DpRsRecvTimeout)(void *)fn; break;
    case DP_TRUCK_UNPACK: g_dp_orig_truck_unpack = (PFN_DpTruckUnpack)(void *)fn; break;
    case DP_MESH_JOIN_ASK_REJECT: g_dp_orig_mesh_join_ask_reject = (PFN_DpMeshJoinReject)(void *)fn; break;
    case DP_MESH_JOIN_REQ_REJECT: g_dp_orig_mesh_join_req_reject = (PFN_DpMeshJoinReject)(void *)fn; break;
    case DP_MESH_JOIN_DUP_ADDR: g_dp_orig_mesh_join_dup_addr = (PFN_DpMeshJoinDupAddr)(void *)fn; break;
    case DP_MESH_JOIN_FAIL_PEER: g_dp_orig_mesh_join_fail_peer = (PFN_DpMeshJoinFailPeer)(void *)fn; break;
    default: break;
    }
}

COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_case5_unreg, (void *mesh, uint32_t target_node), (mesh, target_node))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_mesh_admit, (void *mesh, uint32_t a2, int32_t a3, uintptr_t a4),
                      (mesh, a2, a3, a4))
COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_mesh_send_disc, (void *mesh, uint64_t a2, int32_t a3), (mesh, a2, a3))
COOP_HOOK_WRAP_VOID(coop_probe_sess_disconn, (void *session, uint32_t peer_id, const void *ds_reason),
                    (session, peer_id, ds_reason))
COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_repl_node_disc, (void *repl_mgr, const uint32_t *p_node_id), (repl_mgr, p_node_id))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_mesh_reg_peer, (void *mesh, uint32_t peer_id), (mesh, peer_id))
COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_mesh_unreg_peer, (void *mesh, uint32_t peer_id), (mesh, peer_id))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_rs_rate_set, (void *ch, int32_t new_rate), (ch, new_rate))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_rs_send_loop, (void *ch), (ch))
COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_repl_pass1,
                           (void *rep_mgr, void *client, void *new_def, uint64_t *slot_ptr, uint64_t eid,
                            int32_t now_ms, uint8_t a7),
                           (rep_mgr, client, new_def, slot_ptr, eid, now_ms, a7))
COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_repl_pass2,
                           (void *rep_mgr, void *client, void *new_def, uint64_t *slot_ptr, uint64_t eid,
                            int32_t now_ms, uint8_t a7),
                           (rep_mgr, client, new_def, slot_ptr, eid, now_ms, a7))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_repl_frag_send, (const unsigned char *msg, uint32_t a2), (msg, a2))
COOP_HOOK_WRAP(uint64_t, dp_wrap_truck_capture, (void *model, const unsigned char *model_state, void *a3),
               (model, model_state, a3))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_apply_model,
                      (void *model, float a2, const unsigned char *a3, void *a4, void *a5, char a6, uintptr_t a7,
                       char a8, char a9, uint8_t *a10, char a11),
                      (model, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_truck_playback,
                      (const uintptr_t *a1, const unsigned char *a2, const unsigned char *a3), (a1, a2, a3))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_own_start_give, (void *pol, void *client_obj, void *ent),
                      (pol, client_obj, ent))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_own_start_yield, (void *pol, void *client_obj, void *ent),
                      (pol, client_obj, ent))
COOP_HOOK_WRAP_VOID(coop_probe_own_ack, (void *pol, void *a2, uint64_t eid), (pol, a2, eid))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_own_disc, (void *pol, uint32_t peer_id), (pol, peer_id))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_own_regain, (unsigned char *net_truck), (net_truck))
COOP_STATIC_HOOK_WRAP(void *, dp_wrap_own_remote, (unsigned char *net_truck), (net_truck))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_remote_wheel_wake, (void *wmodel, const unsigned char *truck_state, int widx),
                      (wmodel, truck_state, widx))
COOP_HOOK_WRAP_VOID(coop_probe_repl_client_conn, (void *repl_mgr, const void *err_code, const void *net_obj),
                    (repl_mgr, err_code, net_obj))
COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_repl_client_disc, (void *repl_mgr, const uint32_t *p_node_id), (repl_mgr, p_node_id))
COOP_STATIC_HOOK_WRAP(int64_t, dp_wrap_sess_data_err, (void *session, uint32_t peer_slot), (session, peer_slot))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_rs_recv_timeout, (void *ch, const void *reason_arg), (ch, reason_arg))
COOP_HOOK_WRAP_VOID(coop_probe_mesh_conn_fail, (const void *mesh_conn, const void *ds_reason), (mesh_conn, ds_reason))
COOP_STATIC_HOOK_WRAP(unsigned char, dp_wrap_truck_unpack, (void *stream, void *ctx, void *state), (stream, ctx, state))
COOP_HOOK_WRAP_VOID(coop_probe_rs_alert_hub, (const void *entry, int32_t time_ms, uint32_t ch_id, uint32_t ev_code),
                    (entry, time_ms, ch_id, ev_code))
COOP_HOOK_WRAP_VOID(coop_probe_mm_join_warn, (void *mm_client, uint32_t warn_code, int32_t detail_code),
                    (mm_client, warn_code, detail_code))
COOP_HOOK_WRAP_VOID(coop_probe_party_mm_state, (void *party_mm_mgr, int32_t new_state), (party_mm_mgr, new_state))
COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_mesh_join_ask_reject, (void *session, uint32_t peer_id, const void *ds_reason),
                           (session, peer_id, ds_reason))
COOP_STATIC_HOOK_WRAP_VOID(dp_wrap_mesh_join_req_reject, (void *session, uint32_t peer_id, const void *ds_reason),
                           (session, peer_id, ds_reason))
COOP_STATIC_HOOK_WRAP(int32_t, dp_wrap_mesh_join_dup_addr, (void *addr_tbl, const void *addr), (addr_tbl, addr))
COOP_STATIC_HOOK_WRAP(uint64_t, dp_wrap_mesh_join_fail_peer,
                      (void *session, uint32_t *out_peer_id, uint64_t a3, void *addr, void *a5),
                      (session, out_peer_id, a3, addr, a5))

#ifdef SR_ENGINE_TEST_HOOKS
void coop_test_mesh_unreg_peer(void *mesh, uint32_t peer_id)
{
    PFN_DpMeshUnregPeer saved = g_dp_orig_mesh_unreg_peer;
    g_dp_orig_mesh_unreg_peer = NULL;
    dp_wrap_mesh_unreg_peer(mesh, peer_id);
    g_dp_orig_mesh_unreg_peer = saved;
}
#endif

const void *dp_wrap_ptr(int idx)
{
    switch (idx) {
    case DP_MESH_CASE5_UNREG: return (const void *)&dp_wrap_case5_unreg;
    case DP_MESH_ADMIT: return (const void *)&dp_wrap_mesh_admit;
    case DP_MESH_SEND_DISC: return (const void *)&dp_wrap_mesh_send_disc;
    case DP_VT_REPL_NODE_DISC: return (const void *)&dp_wrap_repl_node_disc;
    case DP_VT_MESH_REG_PEER: return (const void *)&dp_wrap_mesh_reg_peer;
    case DP_VT_MESH_UNREG_PEER: return (const void *)&dp_wrap_mesh_unreg_peer;
    case DP_RS_RATE_SET: return (const void *)&dp_wrap_rs_rate_set;
    case DP_RS_SEND_LOOP: return (const void *)&dp_wrap_rs_send_loop;
    case DP_REPL_PASS1: return (const void *)&dp_wrap_repl_pass1;
    case DP_REPL_PASS2: return (const void *)&dp_wrap_repl_pass2;
    case DP_REPL_FRAG_SEND: return (const void *)&dp_wrap_repl_frag_send;
    case DP_TRUCK_CAPTURE: return (const void *)&dp_wrap_truck_capture;
    case DP_APPLY_MODEL: return (const void *)&dp_wrap_apply_model;
    case DP_TRUCK_PLAYBACK: return (const void *)&dp_wrap_truck_playback;
    case DP_OWN_START_GIVE: return (const void *)&dp_wrap_own_start_give;
    case DP_OWN_START_YIELD: return (const void *)&dp_wrap_own_start_yield;
    case DP_OWN_DISC: return (const void *)&dp_wrap_own_disc;
    case DP_OWN_REGAIN: return (const void *)&dp_wrap_own_regain;
    case DP_OWN_REMOTE: return (const void *)&dp_wrap_own_remote;
    case DP_REMOTE_WHEEL_WAKE: return (const void *)&dp_wrap_remote_wheel_wake;
    case DP_VT_REPL_CLIENT_DISC: return (const void *)&dp_wrap_repl_client_disc;
    case DP_VT_SESS_DATA_ERR: return (const void *)&dp_wrap_sess_data_err;
    case DP_RS_RECV_TIMEOUT: return (const void *)&dp_wrap_rs_recv_timeout;
    case DP_TRUCK_UNPACK: return (const void *)&dp_wrap_truck_unpack;
    case DP_MESH_JOIN_ASK_REJECT: return (const void *)&dp_wrap_mesh_join_ask_reject;
    case DP_MESH_JOIN_REQ_REJECT: return (const void *)&dp_wrap_mesh_join_req_reject;
    case DP_MESH_JOIN_DUP_ADDR: return (const void *)&dp_wrap_mesh_join_dup_addr;
    case DP_MESH_JOIN_FAIL_PEER: return (const void *)&dp_wrap_mesh_join_fail_peer;
    default: return NULL;
    }
}
