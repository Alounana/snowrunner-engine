#ifndef COOP_INTERNAL_H
#define COOP_INTERNAL_H

/* ------------------------------------------------------------------ */
/* Internal shared declarations across SR_Coop translation units      */
/* ------------------------------------------------------------------ */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

#ifndef PLUGIN_VER
#define PLUGIN_VER "1.0.0"
#endif

#include "../sr_core/sr_common.h"
#include "../sr_core/sr_ini.h"
#include "../sr_core/sr_pe_scan.h"
#include "../sr_core/sr_mem.h"
#include "../sr_core/sr_lde.h"
#include "../sr_core/sr_cave_reloc.h"
#include "../sr_core/sr_patch_txn.h"
#include "../sr_core/sr_hot_reload.h"

#define SR_CFG_EXTERN
#include "coop_cfg_gen.h"

#include "cave_ids.h"
#include "coop_diag.h"

/* ------------------------------------------------------------------ */
/* SnowRunner offsets needed for remote brake pin unlock              */
/* ------------------------------------------------------------------ */
#define OFF_TRUCK_WHEELS_BEG 0x200u
#define OFF_TRUCK_WHEELS_END 0x208u
#define OFF_WMODEL_WHEEL 0x2C8u

/* ------------------------------------------------------------------ */
/* Patch sites (27 sites across 2 groups)                             */
/* ------------------------------------------------------------------ */
enum {
    S_COOP_TS_RECV = 0,
    S_COOP_TS_SLEW,
    S_COOP_SEND_RATE,
    S_COOP_BUDGET_P1,
    S_COOP_BUDGET_P2,
    S_COOP_DELAY_UP,
    S_COOP_TELEPORT_GUARD,
    S_COOP_CARGO_TELEPORT,
    S_COOP_OWN_SEQ_OLD,
    S_COOP_OWN_SEQ_NEW,
    S_COOP_REMOTE_DRIVE,
    S_COOP_ADDON_INTERP,
    S_COOP_DELAY_TRUCK,
    S_COOP_DELAY_PHYS1,
    S_COOP_DELAY_PHYS2,
    S_COOP_REMOTE_SHIFT,
    S_COOP_REMOTE_BRAKE,
    S_COOP_RS_UDROP_GUARD,
    S_COOP_REMOTE_WHEEL_SLEEP,
    S_COOP_NULL_SLOT_5B_GUARD,
    S_COOP_PEER_OOB_5C_GUARD,
    S_COOP_OWN_DEADLOCK,
    S_COOP_OWN_ACQUIRE,
    S_COOP_OWN_HOLD,
    S_COOP_REPL_FAIR_Q,
    S_COOP_REPL_DEDUP,
    S_COOP_TRAILER_STIFF,
    S_COOP_RS_MQ1_FLAG,
    S_COOP_RS_MQ2_FLAG,
    S_COOP_RS_MQ_HAS_UNSENT,
    S_COOP_RS_MQ1_GATE,
    S_COUNT
};

typedef struct {
    const char *name;
    const char *pat;
    int off;
    int group;
} CoopSiteDesc;

typedef struct {
    Found s[S_COUNT];
} Locate;

/* ------------------------------------------------------------------ */
/* W^X layout & cave handles                                          */
/* ------------------------------------------------------------------ */
#define COOP_CODE_PAGE_SIZE 0x4000u
#define COOP_CONST_PAGE_SIZE 0x1000u
#define COOP_STATE_PAGE_SIZE 0x1000u
#define COOP_TXN_CAP 40u
#define COOP_DIAG_TXN_CAP 48u

/* ------------------------------------------------------------------ */
/* Phase 1 read-only diagnostic probes (declarative descriptor table) */
/* ------------------------------------------------------------------ */
enum {
    DP_MESH_CASE5_CALL = 0,
    DP_MESH_CASE5_UNREG,
    DP_MESH_ADMIT,
    DP_MESH_SEND_DISC,
    DP_SESS_DISCONN,
    DP_VT_REPL_NODE_DISC,
    DP_VT_MESH_REG_PEER,
    DP_VT_MESH_UNREG_PEER,
    DP_RS_RATE_SET,
    DP_RS_SEND_LOOP,
    DP_REPL_PASS1,
    DP_REPL_PASS2,
    DP_REPL_FRAG_SEND,
    DP_TRUCK_CAPTURE,
    DP_APPLY_MODEL,
    DP_TRUCK_PLAYBACK,
    DP_OWN_START_GIVE,
    DP_OWN_START_YIELD,
    DP_OWN_ACK,
    DP_OWN_DISC,
    DP_OWN_REGAIN,
    DP_OWN_REMOTE,
    DP_REMOTE_WHEEL_WAKE,
    DP_REPL_CLIENT_CONN,
    DP_VT_REPL_CLIENT_DISC,
    DP_VT_SESS_DATA_ERR,
    DP_RS_RECV_TIMEOUT,
    DP_MESH_CONN_FAIL,
    DP_TRUCK_UNPACK,
    DP_RS_ALERT_HUB,
    DP_MM_JOIN_WARN,
    DP_PARTY_MM_STATE,
    DP_MESH_JOIN_ASK_REJECT,
    DP_MESH_JOIN_REQ_REJECT,
    DP_MESH_JOIN_DUP_ADDR,
    DP_MESH_JOIN_FAIL_PEER,
    DP_COUNT
};

typedef enum { DPK_CALL5 = 0, DPK_JMP5_PROLOG, DPK_VTABLE8 } CoopProbeKind;

typedef struct {
    int id;
    uint16_t domain_bit;
    const char *name;
    CoopProbeKind kind;
    const char *pat;
    int off;
    int is_optional;
} CoopProbeDesc;

typedef struct {
    unsigned char *patch_addr; /* CALL5 / JMP5 code site, or .rdata VTABLE8 slot */
    unsigned char *orig_fn;    /* resolved game target function */
    int found;
    int state; /* ST_OLD / ST_NEW / ST_BAD */
} DiagFound;

typedef struct {
    DiagFound d[DP_COUNT];
    unsigned int ok_cnt;
} LocateDiag;

typedef struct {
    uint32_t reserved;
} CoopConsts;

_Static_assert(sizeof(CoopConsts) <= COOP_CONST_PAGE_SIZE, "CoopConsts must fit in 4KB RW const page");

typedef struct {
    __attribute__((aligned(64))) volatile LONG hook_inflight;
} CoopState;

_Static_assert(sizeof(CoopState) <= COOP_STATE_PAGE_SIZE, "CoopState must fit in 4KB RW state page");

typedef struct {
    unsigned char *cCOOP_TS_RECV;
    unsigned char *cCOOP_TS_SLEW;
    unsigned char *cCOOP_SEND_RATE;
    unsigned char *cCOOP_DELAY_UP;
    unsigned char *cCOOP_STRICT_TP;
    unsigned char *cCOOP_CARGO_TELEPORT;
    unsigned char *cCOOP_REMOTE_DRIVE;
    unsigned char *cCOOP_ADDON_INTERP;
    unsigned char *cCOOP_REMOTE_BRAKE;
    unsigned char *cCOOP_RS_UDROP_GUARD;
    unsigned char *cCOOP_REMOTE_WHEEL_SLEEP;
    unsigned char *cCOOP_NULL_SLOT_5B_GUARD;
    unsigned char *cCOOP_OWN_DEADLOCK;
    unsigned char *cCOOP_OWN_ACQUIRE;
    unsigned char *cCOOP_OWN_HOLD;
    unsigned char *cCOOP_REPL_FAIR_Q;
    unsigned char *cCOOP_REPL_DEDUP;
    unsigned char *cCOOP_TRAILER_STIFF;
    unsigned char *cCOOP_RS_MQ1_FLAG;
    unsigned char *cCOOP_RS_MQ2_FLAG;
    unsigned char *cCOOP_RS_MQ_HAS_UNSENT;
    unsigned char *cCOOP_RS_MQ1_GATE;
} CoopCaveSet;

typedef struct {
    unsigned char *c[DP_COUNT];
} CoopDiagCaveSet;

typedef SrWxMem CoopMem;

static inline CoopConsts *coop_consts(CoopMem *m)
{
    return (CoopConsts *)(void *)m->consts;
}

static inline CoopState *coop_state(CoopMem *m)
{
    return (CoopState *)(void *)m->state;
}

extern volatile LONG *volatile g_coop_inflight_ptr;
typedef void (*coop_diag_unpatch_fn)(void);
extern coop_diag_unpatch_fn g_coop_on_diag_unpatch;

static inline volatile LONG *coop_hook_enter(void)
{
    volatile LONG *p = __atomic_load_n(&g_coop_inflight_ptr, __ATOMIC_ACQUIRE);
    if (p) __atomic_add_fetch(p, 1, __ATOMIC_ACQUIRE);
    return p;
}

static inline void coop_hook_leave(volatile LONG *p)
{
    if (p) __atomic_sub_fetch(p, 1, __ATOMIC_RELEASE);
}

#define COOP_HOOK_WRAP(ret_t, name, params, args)                                                                      \
    ret_t name params                                                                                                  \
    {                                                                                                                  \
        volatile LONG *inf = coop_hook_enter();                                                                        \
        ret_t r = name##_impl args;                                                                                    \
        coop_hook_leave(inf);                                                                                          \
        return r;                                                                                                      \
    }

#define COOP_HOOK_WRAP_VOID(name, params, args)                                                                        \
    void name params                                                                                                   \
    {                                                                                                                  \
        volatile LONG *inf = coop_hook_enter();                                                                        \
        name##_impl args;                                                                                              \
        coop_hook_leave(inf);                                                                                          \
    }

#define COOP_STATIC_HOOK_WRAP(ret_t, name, params, args)                                                               \
    static ret_t name params                                                                                           \
    {                                                                                                                  \
        volatile LONG *inf = coop_hook_enter();                                                                        \
        ret_t r = name##_impl args;                                                                                    \
        coop_hook_leave(inf);                                                                                          \
        return r;                                                                                                      \
    }

#define COOP_STATIC_HOOK_WRAP_VOID(name, params, args)                                                                 \
    static void name params                                                                                            \
    {                                                                                                                  \
        volatile LONG *inf = coop_hook_enter();                                                                        \
        name##_impl args;                                                                                              \
        coop_hook_leave(inf);                                                                                          \
    }

static inline int coop_alloc_wx(unsigned char *base, const Locate *L, CoopMem *out)
{
    const unsigned char *sites[S_COUNT];
    int n = 0, i;
    for (i = 0; i < S_COUNT; i++) {
        if (L && L->s[i].site) sites[n++] = L->s[i].site;
    }
    if (!sr_wx_alloc(base, COOP_CODE_PAGE_SIZE, COOP_CONST_PAGE_SIZE, COOP_STATE_PAGE_SIZE, sites, n, out)) return 0;
    memset(out->code, 0xCC, COOP_CODE_PAGE_SIZE);
    memset(out->consts, 0, COOP_CONST_PAGE_SIZE);
    memset(out->state, 0, COOP_STATE_PAGE_SIZE);
    return 1;
}

static inline void coop_m_copy(void *d, const void *s, unsigned int n)
{
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    unsigned int i;
    for (i = 0; i < n; i++)
        dd[i] = ss[i];
}

/* ------------------------------------------------------------------ */
/* Game / hook function pointer typedefs                              */
/* ------------------------------------------------------------------ */
typedef void (*coop_send_fn)(void *rep_mgr, void *client, uint32_t local_ms);
typedef void *(*PFN_CoopInterpMS)(void *out, const void *a, const void *b, float t, float dt);
typedef void (*PFN_CoopCopyMS)(void *dst, const void *src);
typedef void (*PFN_CoopFreeArr)(void *arr, uint64_t elem_align_or_sz);
typedef unsigned char *(*PFN_CoopPinIsEnabled)(void *constr, unsigned char *out_flag);
typedef void (*PFN_CoopPinDisable)(void *constr);
typedef uintptr_t (*PFN_CoopGetOwnPol)(void *shared_ptr);
typedef uint32_t (*PFN_RsClockNow)(void);

typedef void (*CoopLogSinkFn)(int add_ts, const char *s, unsigned int n);

/* ------------------------------------------------------------------ */
/* Shared runtime structures across TUs & offline tests               */
/* ------------------------------------------------------------------ */
#define COOP_OWN_INFLIGHT_CAP 32u
typedef struct {
    int used;
    uintptr_t pol;
    uint32_t peer_idx;
    uint32_t peer_nonce;
    uint64_t eid;
    uintptr_t ent;
    ULONGLONG start_ms;
} CoopOwnInflightSlot;

#define COOP_OWN_HOLD_CAP 64u
typedef struct {
    int used;
    uintptr_t ent;
    uint64_t eid;
    ULONGLONG acquire_ms;
    uint64_t lru_seq;
} CoopOwnHoldSlot;

#define COOP_REPL_P1_CAP 256u

#define DP_TX_SLOTS 64u
typedef struct {
    uintptr_t model;
    float vx, vy, vz;
    int valid;
} DpTxSlot;

enum { COOP_HR_FAIL = 0, COOP_HR_FAST_CONSTS = 1, COOP_HR_REPATCHED = 2, COOP_HR_BYPASSED_DEFERRED = 3 };

/* ------------------------------------------------------------------ */
/* Shared descriptors & globals (defined in coop_state.c etc.)        */
/* ------------------------------------------------------------------ */
extern const CoopSiteDesc g_coop_sites[S_COUNT];
extern const CoopProbeDesc g_diag_probes[DP_COUNT];

extern HMODULE g_coop_self_mod;
extern WCHAR g_coop_exe_dir[MAX_PATH];
extern WCHAR g_coop_ini_dir[MAX_PATH];
extern WCHAR g_coop_ini_name[64];
extern WCHAR g_coop_ini_path[MAX_PATH + 24];
extern WCHAR g_coop_log_path[MAX_PATH + 24];
extern HANDLE g_coop_log;
extern volatile LONG g_coop_log_lock;
extern volatile LONG g_coop_stop_worker;

extern volatile LONG g_coop_net_logged;
extern volatile LONG g_coop_interp_logged;
extern volatile LONG g_coop_brake_unlock_logged;
extern volatile uint32_t g_coop_drive_skips;
extern volatile uint32_t g_coop_wheel_sleep_skips;
extern volatile uint32_t g_coop_5b_saved;
extern uint32_t g_coop_5b_saved_logged;
extern volatile uint32_t g_coop_2a_recovered;
extern uint32_t g_coop_2a_recovered_logged;
extern volatile uint32_t g_coop_2b_held;
extern uint32_t g_coop_2b_held_logged;
extern volatile uint32_t g_coop_3b_dedup;
extern uint32_t g_coop_3b_dedup_logged;
extern volatile uint32_t g_coop_1d_rate_skips;
extern volatile uint32_t g_coop_1d_noprogress_skips;

extern coop_send_fn g_orig_coop_send_fn;
extern unsigned char *g_coop_gear_cnt_fn;
extern unsigned char *g_coop_copy_state_fn;
extern PFN_CoopInterpMS g_coop_interp_ms_fn;
extern PFN_CoopCopyMS g_coop_copy_ms_fn;
extern PFN_CoopFreeArr g_coop_free_arr_fn;
extern PFN_CoopPinIsEnabled g_coop_pin_is_enabled_fn;
extern PFN_CoopPinDisable g_coop_pin_disable_fn;
extern unsigned char *g_coop_entity_activate_fn;
extern PFN_CoopGetOwnPol g_coop_get_own_pol_fn;

/* coop_redstone.c */
extern volatile int32_t *g_rs_cong_ping;
extern volatile int32_t *g_rs_cong_min_ms;
extern volatile int32_t *g_rs_cong_rate;
extern volatile int32_t *g_rs_desired_rate;
extern const volatile int32_t *g_rs_max_pkts;
extern volatile int32_t *g_rs_drop_min_active;
extern volatile int32_t *g_rs_drop_recv_ms;
extern const volatile int32_t *g_rs_payload_sz;
extern const volatile int32_t *g_rs_hipri_est_bw;
extern const volatile int32_t *g_rs_discard_ancient_thr;
extern const uintptr_t *g_rs_clock_slot;
extern PFN_RsClockNow g_rs_clock_fn;

/* coop_ownership.c */
extern CoopOwnInflightSlot g_coop_own_inflight[COOP_OWN_INFLIGHT_CAP];
extern volatile uint32_t g_coop_own_inflight_active;
extern CoopOwnHoldSlot g_coop_own_hold[COOP_OWN_HOLD_CAP];

/* coop_net_hooks.c */
extern void *g_repl_p1_rep_mgr;
extern void *g_repl_p1_client;
extern uint64_t g_repl_p1_eids[COOP_REPL_P1_CAP];
extern volatile uint32_t g_repl_p1_cnt;
extern volatile uint32_t g_coop_eff_upstream_delay_ms;

/* coop_diag_hooks.c */
extern volatile uint32_t g_dp_case5_sender_peer;
extern DpTxSlot g_dp_tx[DP_TX_SLOTS];
extern ULONGLONG g_dp_cargo_bad_ts;

/* ------------------------------------------------------------------ */
/* Cross-TU function declarations                                     */
/* ------------------------------------------------------------------ */
/* coop_state.c */
void coop_set_log_sink(CoopLogSinkFn fn);
void coop_log_open(void);
void coop_log_close(void);
void coop_log_write(const char *s, unsigned int n);
void coop_log_line(const char *msg);
void coop_init_paths(void);
void coop_write_default_ini(void);
void coop_load_ini(void);
int coop_reload_ini(void);
void coop_log_startup_banner(unsigned char *base, unsigned int img, int is_engine_module);
void coop_reset_runtime_state(void);

/* coop_redstone.c */
unsigned char *coop_rs_find_unique(unsigned char *text, SIZE_T tlen, const char *pat_str);
void locate_redstone_cvars(unsigned char *base, unsigned int img);
void sync_redstone_diag_meta(void);
void log_redstone_cvars(const char *tag);
int coop_apply_redstone_overrides(int fixes_active);
int coop_recheck_redstone_overrides(int fixes_active);
void coop_sync_diag_cfg(int fixes_active);
void coop_redstone_reset(void);

/* coop_ownership.c */
void coop_own_inflight_track_hook(void *pol, void *client_obj, void *ent);
unsigned int coop_own_timeout_sweep_pol(uintptr_t live_pol, uintptr_t rep_mgr_u, ULONGLONG now_ms);
void coop_own_timeout_sweep(void *rep_mgr);
void coop_own_acquire_hook(void *ent, const void *id_owner, uint8_t is_local);
int coop_own_should_hold_hook(void *ent);
uint32_t coop_own_check_late_ack(uint64_t eid, ULONGLONG now_ms);
void coop_own_note_hitch_at(uint32_t gap_ms, ULONGLONG now_ms);
void coop_ownership_reset(void);

/* coop_net_hooks.c */
void coop_timesync_recv_hook(void *ts_mgr, uint64_t peer_handle, uint32_t remote_ts);
void coop_timesync_slew_hook(int32_t *v8, uint32_t dt_ms);
int coop_repl_is_pass1_eid_hook(void *rep_mgr, void *client, uint64_t eid);
void coop_send_throttle_hook(void *rep_mgr, void *client_ptr, uint32_t local_ms);
int coop_rs_mq1_gate_hook(void *ch, int32_t pkts_sent);
void coop_auto_buffer_sync_cfg(void);
uint32_t coop_auto_buffer_compute_target_up_ex(double max_jitter_ms, uint32_t smooth_rtt_ms, uint32_t loss_boost_ms);
uint32_t coop_auto_buffer_compute_target_up(double max_jitter_ms, uint32_t smooth_rtt_ms);
void coop_auto_buffer_step_at(uint32_t dt_ms, ULONGLONG now_ms);
void coop_auto_buffer_step(uint32_t dt_ms);
void coop_net_note_rs_pressure_at(uint32_t ev_code, ULONGLONG now_ms);
void coop_net_note_extrap(uint32_t extrap_ms);
void coop_net_note_extrap_at(uint32_t extrap_ms, ULONGLONG now_ms);
void coop_net_get_buf_diag(ULONGLONG now_ms, uint32_t *out_boost_ms, uint32_t *out_hold_rem_ms);
uint32_t coop_compute_eff_send_hz(uint32_t cfg_hz, uint32_t smooth_rtt_ms, uint32_t pressure_lvl);
void coop_net_hooks_reset(void);

/* coop_sync_hooks.c */
float coop_trailer_stiff_hook(const unsigned char *model_state, const uintptr_t *v184_ptr, float orig_factor);
void coop_truck_interp_hook(const unsigned char *a, const unsigned char *b, unsigned char *out, float t, float dt);
void coop_remote_brake_unlock_hook(uintptr_t truck);

/* coop_diag_hooks.c */
void dp_reset_originals(void);
void dp_assign_orig(int idx, unsigned char *fn);
const void *dp_wrap_ptr(int idx);
void coop_diag_hooks_reset(void);
uint64_t dp_wrap_truck_capture(void *model, const unsigned char *model_state, void *a3);
void coop_probe_sess_disconn(void *session, uint32_t peer_id, const void *ds_reason);
void coop_probe_own_ack(void *pol, void *a2, uint64_t eid);
void coop_probe_repl_client_conn(void *repl_mgr, const void *err_code, const void *net_obj);
void coop_probe_mesh_conn_fail(const void *mesh_conn, const void *ds_reason);
void coop_probe_rs_alert_hub(const void *entry, int32_t time_ms, uint32_t ch_id, uint32_t ev_code);
void coop_probe_mm_join_warn(void *mm_client, uint32_t warn_code, int32_t detail_code);
void coop_probe_party_mm_state(void *party_mm_mgr, int32_t new_state);
uint32_t coop_diag_check_mesh_zombie(uint32_t active_mask, uint32_t active_cnt, uint32_t addr_cnt);
uint32_t coop_diag_check_repl_zombie(uint32_t join_cnt, uint32_t join_cap, uint32_t live_clients, int is_disconnect);
int coop_diag_is_sky_drift_candidate(float pre_dy, float pre_berr, float post_berr, float horiz_d, float max_sub_d,
                                     float pre_v_peak, float pre_vy);

/* coop_scanner.c */
int coop_find_core(unsigned char *base, unsigned int img, Locate *L, char *err, unsigned int errn);
void dp_prolog_info(int id, const char **out_expect_hex, unsigned int *out_patch_len);
unsigned int find_diag_probes(unsigned char *base, unsigned int img, LocateDiag *LD);
void log_diag_probe_status(unsigned char *base, const LocateDiag *LD);

/* coop_emit_txn.c */
void coop_fill_consts(CoopMem *m);
int coop_emit_all_caves_ex(const Locate *L, const LocateDiag *LD, CoopMem *m, CoopCaveSet *C, CoopDiagCaveSet *DC,
                           unsigned int *out_used, char *err, unsigned int errn);
int coop_emit_all_caves(const Locate *L, CoopMem *m, CoopCaveSet *C, unsigned int *out_used, char *err,
                        unsigned int errn);
int coop_txn_prepare(const Locate *L, CoopMem *m, const CoopCaveSet *C, SrPatchTxn *txn, SrPatchRecord *recs,
                     unsigned int cap);
int coop_diag_txn_prepare(const LocateDiag *LD, const CoopDiagCaveSet *DC, SrPatchTxn *txn, SrPatchRecord *recs,
                          unsigned int cap);
int coop_txn_commit_labeled(SrPatchTxn *txn, int freeze_threads, int is_diag);
int coop_txn_commit(SrPatchTxn *txn, int freeze_threads);
int coop_txn_unpatch(SrPatchTxn *txn, CoopMem *m, int freeze_threads);

/* coop_hot_reload.c */
int coop_hot_apply_config_ex(const Locate *L, const LocateDiag *LD, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                             unsigned int rec_cap, SrPatchTxn *diag_txn, SrPatchRecord *diag_recs,
                             unsigned int diag_cap, CoopTopology *cur_topo, int *ab_bypassed, int *dirty_bypass,
                             int freeze_threads);
int coop_hot_apply_config(const Locate *L, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs, unsigned int rec_cap,
                          CoopTopology *cur_topo, int *ab_bypassed, int *dirty_bypass, int freeze_threads);
int coop_hot_toggle_ab_ex(const Locate *L, const LocateDiag *LD, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                          unsigned int rec_cap, SrPatchTxn *diag_txn, SrPatchRecord *diag_recs, unsigned int diag_cap,
                          CoopTopology *cur_topo, int *ab_bypassed, int *dirty_bypass, int freeze_threads);
int coop_hot_toggle_ab(const Locate *L, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs, unsigned int rec_cap,
                       CoopTopology *cur_topo, int *ab_bypassed, int *dirty_bypass, int freeze_threads);
void coop_standalone_flush_sync(void);
void coop_hot_watch_loop(const Locate *L, const LocateDiag *LD, CoopMem *mem, SrPatchTxn *txn, SrPatchRecord *recs,
                         unsigned int rec_cap, SrPatchTxn *diag_txn, SrPatchRecord *diag_recs, unsigned int diag_cap);

#endif /* COOP_INTERNAL_H */
