#ifndef TWEAKS_TRUCK_CTX_H
#define TWEAKS_TRUCK_CTX_H

/* ------------------------------------------------------------------ */
/* Unified per-truck state table (TruckContext) & per-tick snapshot    */
/* Replaces 14 fragmented per-truck global LRU arrays & spinlocks.     */
/* ------------------------------------------------------------------ */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

#define TWK_TRUCK_CTX_CAP 32u

typedef struct {
    ULONGLONG last_ms;
    float throttle;
    float brake;
    unsigned char valid;
} TwkThrottleState;

typedef struct {
    ULONGLONG last_ms;
    float load_t;
} TwkTcLoadState;

typedef struct {
    float tire_k;
    float low_mult;
    float tc_ratio;
    float tc_sr;
    float eff_max_w;
    float steer_s;
    float artic_s;
    float slip_mu;
    float slip_s;
    int gear_idx;
    ULONGLONG gear_ms;
    ULONGLONG steer_ms;
    ULONGLONG artic_ms;
    ULONGLONG slip_ms;
    ULONGLONG last_trace_ms;
    ULONGLONG last_ms;
} TwkTraceState;

typedef struct {
    float def_scale;
    uintptr_t a38_beg;
    uintptr_t a38_end;
    uintptr_t a50_beg;
    uintptr_t a50_end;
    uintptr_t w_beg;
    uintptr_t w_end;
    float r_eq1;
    float r_eq2;
    float w0_rad;
    float k;
    float mult_tq;
    float inv_c;
    float inv_t;
    ULONGLONG check_ms;
    int valid;
} TwkTireKState;

typedef struct {
    ULONGLONG last_ms;
    float lug_time;
    int clear_vanilla;
} TwkHgearState;

typedef struct {
    ULONGLONG last_ms;
    float coast_s;
} TwkEbCoastState;

typedef struct {
    ULONGLONG last_ms;
    uint32_t epoch;
    unsigned char trigger_mask;
    unsigned char last_awd;
    unsigned char inited;
    float engage_t;
    float disengage_t;
    float manual_cd;
    float reengage_cd;
} TwkAutoAwdState;

/* Single decision per local automatic physics step, independent of profiling. */
typedef struct {
    uintptr_t action;
    ULONGLONG last_ms;
    unsigned epoch;
    int gear, mode, previous_high;
    float speed, accel, trend, throttle, wait, lift, guard, spin, recover;
    float unloaded_s, turn_time, turn_left, tight_left, exit_left, drop_speed;
} TwkShiftMemory;

typedef struct {
    int snorkel_cnt;
    float snorkel_y;
    float water_y;
    ULONGLONG last_ms;
} TwkScoutFloatState;

typedef struct {
    ULONGLONG last_ray_ms;
    ULONGLONG last_step_ms;
    float n_mid[3];
    float n_fwd[3];
    float n_rear[3];
    float n_smooth[3];
    float slope_mem;
    unsigned char has_mid;
    unsigned char has_fwd;
    unsigned char has_rear;
    unsigned char has_smooth;
} TwkLevelState;

typedef struct {
    float remaining, rate;
    float vx, vz, yaw, age;
    float px, py, pz;
    int ready, active;
} TwkCarryState;

typedef struct {
    TwkCarryState carry;
    ULONGLONG last_ms;
    ULONGLONG last_ray_ms;
    float prev_vfwd;
    float ema_vfwd;
    float u_recent;
    float u_front_recent;
    float before_assist;
    int loss_only;
    float carry_budget;
    float carry_hold_s;
    float thr_grace_s;
    float recovery_accel, airborne_s;
    int wall_blocked;
    int forward;
    int valid;
} TwkTerrainFlowState;

typedef struct {
    ULONGLONG last_ms;
    float pos[3];
    float ema_hx;
    float ema_hz;
    float ema_vfwd;
    float lock_hx;
    float lock_hz;
    float lock_vfwd;
    float slope_rate;
    float hold_s;
    float carry_budget;
    ULONGLONG last_ray_ms;
    int wall_blocked;
    int valid;
} TwkDirtSlopeState;

typedef struct {
    ULONGLONG last_ms;
    float pos[3];
    float prev_vx;
    float prev_vy;
    float prev_vz;
    float prev_av[3];
    float vy_ref;
    float av_ref[3];
    float ema_vx;
    float ema_vz;
    float imp_dx;
    float imp_dz;
    float rebound_guard_s;
    float rearm_cd_s;
    uint32_t damp_hits;
    int valid;
} TwkImpactDampState;

typedef struct {
    ULONGLONG last_ms;
    float drift_relief;
} TwkAnisoTruckState;

typedef struct __attribute__((aligned(64))) {
    uintptr_t truck;
    uintptr_t chassis_model; /* ABA guard */
    uintptr_t main_body;     /* cached chassis->main_body for body-keyed readers */
    ULONGLONG last_ms;
    volatile LONG pin_cnt; /* prevents eviction while held by an active hook */
    volatile LONG lock;    /* per-truck lock for cross-hook fields only */

    /* Shared truck classification cache (used by ScoutFloat + CornerSlip) */
    int is_scout; /* -1 = unknown, 0 = no, 1 = yes */
    ULONGLONG is_scout_check_ms;

    TwkThrottleState throttle;
    TwkTcLoadState tc_load;
    TwkTraceState trace;
    TwkTireKState tire_k;
    TwkHgearState hgear;
    TwkEbCoastState eb_coast;
    TwkAutoAwdState auto_awd;
    struct {
        uintptr_t action;
        unsigned epoch;
        int target, ready, active, used, held;
        float total, initial, last_cut, tolerance, pause_s, entry_throttle;
    } handover;
    struct {
        int valid, reason, suggested;
        float accel, wait, delta, up, floor;
    } decision;
    TwkShiftMemory shift_memory;
    struct {
        uintptr_t action;
        float sum_abs;
        unsigned wheels;
    } drive_sample;
    struct TwkAirSteer {
        uintptr_t action, body;
        ULONGLONG last_ms;
        float prev_vy, prev_dt, free_time, assisted;
    } air_steer;
    TwkScoutFloatState scout;
    TwkLevelState level;
    TwkTerrainFlowState tflow;
    TwkDirtSlopeState dirt_slope;
    TwkImpactDampState impact_damp;
    TwkAnisoTruckState aniso;
} TruckContext;

typedef struct {
    uintptr_t truck;
    uintptr_t action;
    uintptr_t chassis;
    uintptr_t main_body;
    uintptr_t wheels_beg;
    uintptr_t wheels_end;
    size_t n_wheels;
    uint32_t flags;
    int32_t gear;
    unsigned char is_remote;
    unsigned char is_trailer;
    unsigned char is_player;
    unsigned char is_auto;
    unsigned char handbrake;
    unsigned char awd;
    unsigned char difflock;
    float throttle;
    float brake;
    float dt;
    ULONGLONG now_ms;
    ULONGLONG prev_phys_ms;
    int has_body;
    float float_righting; /* Actual water righting blend for this substep. */
    float pos[3];
    float linvel[3];
    float angvel[3];
    float fwd[3];
    float up[3];
    float spd_horiz;
    float spd_3d;
    float v_fwd;
} TruckFrameSnapshot;

void twk_truck_ctx_reset_all(void);

TruckContext *twk_truck_ctx_acquire(uintptr_t truck, uintptr_t chassis_model, uintptr_t main_body, ULONGLONG now_ms,
                                    int create);
TruckContext *twk_truck_ctx_acquire_by_body(uintptr_t main_body, ULONGLONG now_ms);
void twk_truck_ctx_release(TruckContext *ctx);

void twk_build_frame_snapshot(TruckFrameSnapshot *snap, void *action, uintptr_t truck, float throttle, float brake,
                              float dt, ULONGLONG now_ms);

/* Thread-safe cross-hook field helpers (never hold directory lock across callers) */
void twk_tctx_set_throttle(uintptr_t truck, float throttle, float brake, ULONGLONG now_ms);
float twk_tctx_get_throttle(uintptr_t truck, ULONGLONG now_ms);
void twk_tctx_get_throttle_brake(uintptr_t truck, ULONGLONG now_ms, float *out_thr, float *out_brk);

void twk_tctx_set_tc_load(TruckContext *ctx, float load_t, ULONGLONG now_ms);
float twk_tctx_get_tc_load(uintptr_t truck, ULONGLONG now_ms);

float twk_tctx_get_drift_relief(uintptr_t main_body, ULONGLONG now_ms);

/* Trace fast-check without taking ctx lock */
int twk_tctx_trace_due(uintptr_t truck, ULONGLONG tick_ms, unsigned int interval_ms);

#endif /* TWEAKS_TRUCK_CTX_H */
