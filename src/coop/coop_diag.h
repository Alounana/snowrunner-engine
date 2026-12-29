#ifndef SR_COOP_DIAG_H
#define SR_COOP_DIAG_H

/*
 * coop_diag.h — Extensible Read-Only Multiplayer Event Bus, Blackbox & Anomaly Watchdog
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern volatile uint32_t g_coop_tp_block, g_coop_tp_fast;
#define COOP_DIAG_SCHEMA_VER 1u
#define COOP_DIAG_RING_CAP 4096u
#define COOP_DIAG_RING_MASK (COOP_DIAG_RING_CAP - 1u)

/* Extensible domain bitmask (bits 0..7 active, bits 8..15 reserved for future domains) */
typedef enum {
    COOP_DOM_MESH = (1u << 0),
    COOP_DOM_RS = (1u << 1),
    COOP_DOM_REPL = (1u << 2),
    COOP_DOM_OWN = (1u << 3),
    COOP_DOM_SYNC = (1u << 4),
    COOP_DOM_TXCAP = (1u << 5),
    COOP_DOM_WHEEL = (1u << 6),
    COOP_DOM_SYS = (1u << 7)
} CoopDiagDomainBit;

typedef enum {
    COOP_SEV_TRACE = 0,
    COOP_SEV_INFO = 1,
    COOP_SEV_WARN = 2,
    COOP_SEV_ANOM = 3,
    COOP_SEV_CRIT = 4
} CoopDiagSeverity;

/* Event flags */
enum { COOP_EVF_HOST = (1u << 0), COOP_EVF_KNOWN_BUG = (1u << 1), COOP_EVF_AUTO_EXPORT = (1u << 2) };

/* Active plugin/feature bitmask for A/B segmentation in analyze_coop.py */
enum {
    COOP_MOD_BIT_SR_COOP = (1u << 0),
    COOP_MOD_BIT_240HZ = (1u << 1),
    COOP_MOD_BIT_SR_TWEAKS = (1u << 2),
    COOP_MOD_BIT_CARGO3X3 = (1u << 3),
    COOP_MOD_BIT_COOPNETFIX = (1u << 4),
    COOP_MOD_BIT_COOPSYNCFIX = (1u << 5),
    COOP_MOD_BIT_COOPDIAG = (1u << 6)
};

/* Payload decoding hint for generic JSONL & crash dump serialization */
typedef enum {
    COOP_PFMT_NONE = 0,
    COOP_PFMT_U32 = 1, /* p.u[0..5] */
    COOP_PFMT_I32 = 2, /* p.i[0..5] */
    COOP_PFMT_TAG = 3, /* p.tag NUL-terminated ASCII + subject/aux */
    COOP_PFMT_STAT = 4 /* S_TICK_1S summary tuple in p.u[0..5] */
} CoopDiagPayloadFmt;

/* Hierarchical Event IDs: (domain_idx << 8) | sub_id */
enum {
    /* MESH (dom_idx = 0) */
    E_MESH_ADMIT = 0x0001u,
    E_MESH_REG_PEER = 0x0002u,
    E_MESH_UNREG_PEER = 0x0003u,
    E_MESH_SEND_DISC = 0x0004u,
    E_MESH_CASE5_RECV = 0x0005u,
    E_MESH_KICK_UNAUTH = 0x0006u,
    E_MESH_DISCONN = 0x0007u,
    E_MESH_CASCADE_DROP = 0x0008u,
    E_REPL_NODE_DISC = 0x0009u,
    E_REPL_NULL_SLOT_5B = 0x000Au,
    E_MESH_PEER_OOB_5C = 0x000Bu,
    E_REPL_CLIENT_CONN = 0x000Cu,
    E_REPL_CLIENT_DISC = 0x000Du,
    E_MESH_CONN_FAIL = 0x000Eu,
    E_MM_JOIN_WARN = 0x000Fu,
    E_PARTY_MM_STATE = 0x0010u,
    E_MESH_JOIN_REJECT = 0x0011u,
    E_MESH_JOIN_DUP_ADDR = 0x0012u,
    E_MESH_JOIN_FAIL_PEER = 0x0013u,
    E_MESH_ZOMBIE_SLOT = 0x0014u,

    /* RS (dom_idx = 1) */
    E_RS_RATE_CHANGE = 0x0101u,
    E_RS_CONG_ENTER = 0x0102u,
    E_RS_CONG_EXIT = 0x0103u,
    E_RS_UDROP_BURST = 0x0104u,
    E_RS_DATA_ERROR = 0x0105u,
    E_RS_RECV_TIMEOUT = 0x0106u,
    E_RS_WIN_OVERFLOW = 0x0107u,
    E_RS_RECV_SPIKE = 0x0108u,
    E_RS_PKT_DROP = 0x0109u,
    E_RS_ALERT_OTHER = 0x010Au,
    E_RS_ANCIENT_PKT = 0x010Bu,
    E_RS_MQ1_SPIN_GUARD = 0x010Cu,

    /* REPL (dom_idx = 2) */
    E_REPL_STARVE_BURST = 0x0201u,
    E_REPL_FRAG_STORM = 0x0202u,
    E_REPL_DUP_SEND = 0x0203u,

    /* OWN (dom_idx = 3) */
    E_OWN_TRANSFER_START = 0x0301u,
    E_OWN_TRANSFER_HOLD = 0x0302u,
    E_OWN_ACK_CLEAR = 0x0303u,
    E_OWN_DEADLOCK_2A = 0x0304u,
    E_OWN_SWITCH_2B = 0x0305u,
    E_OWN_PINGPONG_2B = 0x0306u,
    E_OWN_LATE_ACK_2A = 0x0307u,

    /* WHEEL (dom_idx = 6) */
    E_WHEEL_IDLE_WAKE_4B = 0x0601u,

    /* SYNC (dom_idx = 4) */
    E_SYNC_TELEPORT = 0x0401u,
    E_SYNC_FLING_RISK = 0x0402u,
    E_SYNC_TRAILER_FLIP = 0x0403u,
    E_SYNC_EXTRAP_BURST = 0x0404u,
    E_SYNC_UNPACK_FAIL = 0x0405u,
    E_RX_CARGO_SLOT_BAD = 0x0406u,
    E_SYNC_SKY_DRIFT = 0x0407u,

    /* TXCAP (dom_idx = 5) */
    E_TX_JITTER_SPIKE = 0x0501u,
    E_CARGO_SLOT_BAD = 0x0502u,

    /* SYS (dom_idx = 7) */
    E_SYS_SESSION_INIT = 0x0701u,
    E_SYS_MOD_TOGGLE = 0x0702u,
    E_SYS_SNAPSHOT = 0x0703u,
    E_SYS_FRAME_HITCH = 0x0704u,
    S_PEER_5S = 0x07FEu,
    S_TICK_1S = 0x07FFu
};

/* Uniform 64-byte cache-line-aligned blackbox event record */
typedef struct __attribute__((aligned(64))) {
    uint64_t qpc_us;
    uint32_t seq;
    uint16_t domain_bit;
    uint16_t event_id;
    uint8_t severity;
    uint8_t flags;
    uint16_t active_mods_mask;
    uint32_t subject_id;
    uint32_t aux_id;
    uint32_t corr_id;
    union {
        int32_t i[6];
        uint32_t u[6];
        float f[6];
        uint64_t u64[3];
        char tag[24];
    } p;
    uint8_t payload_fmt;
    uint8_t res0;
    uint16_t probe_id;
    uint32_t res1;
} CoopDiagEvent;

_Static_assert(sizeof(CoopDiagEvent) == 64, "CoopDiagEvent must be exactly 64 bytes");

typedef struct {
    void (*log_line)(const char *msg);
    void (*flush_sync)(void);
    const WCHAR *(*get_anomalies_dir)(void);
    void (*record_file)(HANDLE file);
} CoopDiagSink;

typedef struct {
    int diag_enabled;
    int level;               /* 0..3 */
    unsigned int mask;       /* domain bitmask */
    unsigned int summary_ms; /* 200..10000 */
    int auto_export;         /* 0 or 1 */
} CoopDiagRuntimeCfg;

typedef struct {
    int ping_ms;
    int min_time_ms;
    int cong_rate;
    int desired_rate;
    int max_pkt;
    int drop_active_ms;
    int drop_recv_ms;
    int payload_size;
    int hipri_est_bw;
    int discard_ancient_thr;
} CoopDiagRedstoneMeta;

/* Lifecycle & configuration */
void sr_coop_diag_init(const CoopDiagSink *sink, const CoopDiagRuntimeCfg *cfg);
void sr_coop_diag_shutdown(void);
void sr_coop_diag_update_cfg(const CoopDiagRuntimeCfg *cfg);
void sr_coop_diag_set_redstone_meta(const CoopDiagRedstoneMeta *rs);
void sr_coop_diag_set_mod_bit(uint16_t bit, int enabled);
uint16_t sr_coop_diag_get_mods_mask(void);
void sr_coop_diag_set_role_host(int is_host);
int sr_coop_diag_is_host(void);
int sr_coop_diag_network_quiet(void);
void sr_coop_diag_clear_network_seen(void);
int sr_coop_diag_should_record(uint16_t domain_bit, uint8_t severity);

/* Lock-free event emission (zero heap allocation, zero synchronous WriteFile unless CRIT) */
void sr_coop_diag_emit(uint16_t domain_bit, uint16_t event_id, uint8_t severity, uint8_t extra_flags, uint16_t probe_id,
                       uint32_t subject_id, uint32_t aux_id, const char *kv_detail, uint8_t payload_fmt,
                       const void *payload_24b);

/* Periodic tick (1Hz summary rollup + delayed [-15s..+3s] JSONL export) */
void sr_coop_diag_tick(ULONGLONG now_ms);

/* Manual Ctrl+F12 export with shared corr_id */
int sr_coop_diag_export_manual(uint32_t corr_id, const WCHAR *anomalies_dir);

/* Immediate synchronous export (e.g., #5B pre-crash right before original call) */
int sr_coop_diag_export_immediate(uint16_t event_id, uint32_t corr_id);

/* Lock-free crash-handler tail dump (last up to 200 events to crash.log) */
void sr_coop_diag_dump_recent_to_handle(HANDLE h_file);

/* Hot-path atomic stat helpers */
void sr_coop_diag_stat_rs_send(uint32_t drop_delta, int full_drop);
void sr_coop_diag_stat_rs_rate(int new_rate, uint32_t rtt_x10, int cong_active);
int sr_coop_diag_stat_rs_rate_ch(uintptr_t ch, int32_t eff_rate, uint32_t rtt_x10, int cong_active,
                                 int32_t *out_prev_eff, int *out_was_cong);
void sr_coop_diag_stat_repl_pass1(void);
void sr_coop_diag_stat_repl_pass2(int is_dup, int is_starve);
void sr_coop_diag_stat_repl_pkt(uint32_t bytes, int is_frag);
void sr_coop_diag_stat_tx_cap(uint32_t dv_x100);
void sr_coop_diag_stat_cargo_bad(void);
void sr_coop_diag_stat_sync_apply(uint32_t err_x100, int fling_risk, int teleport, int trailer_flip);
void sr_coop_diag_stat_sync_playback(int is_extrap, uint32_t extrap_ms);
void sr_coop_diag_stat_mesh_peer_cnt(uint32_t peer_cnt);
void sr_coop_diag_stat_mesh_kick(void);
void sr_coop_diag_stat_mesh_disconn(void);
void sr_coop_diag_stat_repl_5b_hit(void);

/* Extended diagnostics: RS errors/timeouts/alerts, RX unpack/cargo, frame/net hitches */
void sr_coop_diag_stat_rs_data_err(void);
void sr_coop_diag_stat_rs_timeout(void);
void sr_coop_diag_stat_rs_alert_ch(uint32_t ch_id, uint32_t ev_code, uint32_t cnt);
void sr_coop_diag_stat_rs_alert(uint32_t ev_code);
void sr_coop_diag_stat_mq1_skip(uint32_t delta);
uint32_t sr_coop_diag_smooth_rtt_at(ULONGLONG now_ms);
uint32_t sr_coop_diag_get_smooth_rtt_ms(void);
uint32_t coop_get_eff_total_buffer_ms(void);
void coop_own_note_hitch(uint32_t gap_ms);
void coop_net_note_rs_pressure(uint32_t ev_code);
void coop_net_note_extrap(uint32_t extrap_ms);
void coop_net_get_buf_diag(ULONGLONG now_ms, uint32_t *out_boost_ms, uint32_t *out_hold_rem_ms);
uint32_t coop_get_eff_send_hz(void);
int sr_coop_diag_check_export_budget(uint16_t event_id, uint64_t now_ms);
void sr_coop_diag_stat_rx_unpack_fail(void);
void sr_coop_diag_stat_rx_cargo_bad(void);
void sr_coop_diag_note_hitch(uint32_t source_id, uint32_t gap_ms, uint32_t dt_ms);

/* Phase 2: Ownership (#2A/#2B) & Parked Remote Wheel (#4B) observation APIs */
void sr_coop_diag_own_transfer_start(uint64_t eid, uint32_t target_peer, int is_yield);
void sr_coop_diag_own_ack(uint64_t eid);
void sr_coop_diag_own_disconnect(uint32_t peer_id, uint64_t pending_eid, uint8_t transfer_state);
void sr_coop_diag_own_switch(uint64_t eid, uint32_t is_remote);
void sr_coop_diag_stat_wheel_wake(uint64_t truck_id, int widx, float omega);

/* Name lookup & test inspection */
const char *sr_coop_diag_domain_name(uint16_t domain_bit);
const char *sr_coop_diag_event_name(uint16_t event_id);
uint32_t sr_coop_diag_get_write_seq(void);
int sr_coop_diag_read_slot(uint32_t seq_1based, CoopDiagEvent *out);

#ifdef __cplusplus
}
#endif

#endif /* SR_COOP_DIAG_H */
