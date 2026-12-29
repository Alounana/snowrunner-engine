#ifndef TWEAKS_INTERNAL_H
#define TWEAKS_INTERNAL_H

/* ------------------------------------------------------------------ */
/* Internal shared declarations across SR_Tweaks translation units    */
/* ------------------------------------------------------------------ */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

#ifndef PLUGIN_VER
#define PLUGIN_VER "1.18.0"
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
#include "tweaks_cfg_gen.h"

/* Only the offline harness can exercise the instrumented paths. */
#if defined(SR_OFFLINE_EXPERIMENTS) || defined(SR_ENGINE_TEST_HOOKS)
extern int g_trace_log, g_diag_log, g_offroad_prof, g_offroad_prof_baseline;
#else
enum { g_trace_log = 0, g_diag_log = 0, g_offroad_prof = 0, g_offroad_prof_baseline = 0 };
#endif
enum { g_trace_interval = 250, g_trace_max = 2000, g_offroad_prof_interval = 50 };

#include "offsets.h"
#include "cave_ids.h"
#include "physics_math.h"
#include "truck_ctx.h"

/* ------------------------------------------------------------------ */
/* Pattern site enum & Locate                                         */
/* ------------------------------------------------------------------ */
enum {
    S_TILT_UNPACK,
    S_TILT_STALL,
    S_AUTO_DOWNSHIFT,
    S_AUTO_STEP_UP,
    S_FUEL_RATE,
    S_FUEL_HUD,
    S_WATER_DMG,
    S_WATER_PADDLE,
    S_GEAR_PARAMS,
    S_ANGVEL_TRUNC,
    S_CRANE_IK,
    S_QUICK_WINCH,
    S_DIFFLOCK_STEP,
    S_OPENDIFF_FLOOR,
    S_AWD_FUEL,
    S_CAM_SPRING_ARM,
    S_SMART_SHIFT,
    S_TOW_STUCK,
    S_TOW_PULL,
    S_DEBRIS_IMP,
    S_WHEEL_SOFT,
    S_TOW_SNAP,
    S_TOW_SNAP_GRACE,
    S_TOW_STEER_TRAIL,
    S_OPEN_OVERSPEED,
    S_HGEAR_STALL,
    S_PUSH_SHARE,
    S_WHEEL_DIG_FPS,
    S_WHEEL_STATIC_SOFT,
    S_SHIFT_TIRE_SCALE,
    S_COCKPIT_VEL,
    S_WHEEL_SOFT_CB,
    S_HIGHWAY_FRIC,
    S_STEER,
    S_TIRE_FRIC,
    S_ARTIC_STEER,
    S_SCOUT_SNORKEL,
    S_WATER_AABB_FIX,
    S_WATER_BODY_RAMP,
    S_CONTACT_HARD_CAP,
    S_CONTACT_ANISO,
    S_MUD_THRUST_GATE,
    S_DEACT_CMP_ST,
    S_DEACT_CMP_MT1,
    S_DEACT_CMP_MT2,
    S_DEACT_CMP_JOB,
    S_DEACT_CMP_SP1,
    S_DEACT_CMP_SP2,
    S_DEACT_CMP_SP3,
    S_PHYS_ACT_MARGIN,
    S_CARGO_WAKE_ENTRY,
    S_DMG,
    S_DMG_COUPLED,
    S_RECOVER,
    S_RECOVER_UNPACKED,
    S_WHEEL_TERRAIN_TOI,
    S_SHIFT_TORQUE,
    S_SHIFT_HANDOVER,
    S_TRAILER_BREAK_RAMP,
    S_TRAILER_BREAK_REMOTE,
    S_TRAILER_BREAK_SET,
    S_SOIL_WHEEL,
    S_SOIL_GATE,
    S_SOIL_END,
    S_REF_BEGIN,
    S_REF_LOAD,
    S_REF_DRAW,
    S_REF_END,
    S_REF_UPLOAD,
    S_REF_SLOT,
    S_MATERIAL_CB,
    S_WHEEL_DAMAGE,
    S_DAMAGE_STORE,
    S_MUD_CONTACT,
    S_SADDLE_WORLD,
    S_SADDLE_EXPORT,
    S_LOW_DRIVE,
    S_GEAR_COAST,
    S_CURB_FIRST,
    S_CURB_BATCH,
    S_COUNT
};

/* Optional one-session diagnostic, independent of the INI group switches. */
enum { TWK_REF_DIAG = -1 };
typedef struct {
    const char *name;
    const char *pat;
    int off;
    int group;
} TwkSiteDesc;

typedef struct {
    Found s[S_COUNT];
    int saddle, curb;
} Locate;

#include "layout.h"
#include "reflection_probe.h"
#include "material_probe.h"

/* Float bit patterns (all little-endian dwords) */
#define FB_1_60 0x3C888889u
#define FB_60 0x42700000u
#define FB_050 0x3F000000u
#define FB_010 0x3DCCCCCDu
#define FB_80 0x42A00000u

/* Alias helpers keeping compatibility names */
#define cfg_reset_defaults twk_cfg_reset_defaults
#define parse_ini twk_parse_ini

/* ------------------------------------------------------------------ */
/* Shared typedefs for game / Havok / SSL / hook callbacks            */
/* ------------------------------------------------------------------ */
typedef void *(__fastcall *find_truck_desc_fn)(const void *std_str);

typedef unsigned char (*get_gear_params_fn)(void *truck, int gear_idx, float *out_torque, float *out_min_w,
                                            float *out_opt_w, float *out_max_w, float *out_upshift_v);

typedef void (*crane_ik_update_fn)(void *ctrl, void *addon, int chain_idx, void *p4, float dt, unsigned char active);

typedef void *(*xml_child_fn)(void **in_node, void **out_node, const char *name);
typedef float (*xml_float_fn)(void **node, const char *attr, float def_val, int req);
typedef void (*brake_step_fn)(void *action, float brake, float dt);

typedef struct {
    float normal[4];
    float hit_fraction;
    int32_t extra_info;
    uint32_t shape_keys[8];
    uint32_t pad[6];
    void *root_collidable;
    uint64_t pad2[2];
} CamRayResult;

typedef void *(*cam_raycast_fn)(CamRayResult *out, const float *from, const float *to, int filter_info,
                                unsigned char overhead, float truck_y);
typedef void **(*get_phys_mgr_fn)(void);
typedef void (*world_cast_ray_fn)(void *world, const void *input, void *collector);
typedef void (*cam_add_hit_fn)(void *collector, const unsigned char *cd_body, const void *hit_info);

typedef void(__fastcall *soft_contact_cb_fn)(void *listener, void *event);
typedef uint64_t(__fastcall *addon_contact_cb_fn)(void *listener, void *event);
typedef void(__fastcall *contact_added_cb_fn)(void *listener, void *event);
typedef unsigned char *(__fastcall *hk_ufloat8_fn)(unsigned char *out_u8, const float *in_val);
typedef unsigned char (*set_gear_fn)(void *truck, int gear);
typedef void (*force_gear_reset_fn)(void *truck);
typedef void *(__fastcall *contact_build_jac_fn)(void *atom, void *query_in, unsigned char write_header,
                                                 void **out_ptr);
typedef void (*hk_get_inertia_fn)(void *motion, float *out_mat3x4);
typedef void (*hk_apply_imp_fn)(void *motion, const float *imp4);

typedef struct {
    uintptr_t body, point_fn;
    float inverse[6];
} RallyMount;

typedef struct {
    uintptr_t wb, linear_fn, constraint;
    RallyMount *mount;
    unsigned index;
    int mate, grounded;
    float u, travel, sign, damage, terrain, turn, articulation, mass;
    float fast_weight, road_weight;
    struct RideSample *sample;
} RallyWheel;

typedef struct {
    RallyMount mounts[4];
    RallyWheel wheels[32];
    unsigned count, mount_count;
} RallyStep;

typedef struct {
    unsigned wheels, damped, stops, bars, skipped, level_shared, water_shared, rebounds;
    float damper_j, stop_j, bar_j, speed_pk, rebound_j, landing;
} RallyReport;

typedef struct {
    float speed, forward, beta, yaw, steer, throttle, brake, upright, outward;
    float mud, water, xml, angle, spin;
    int asphalt, front, driven, scout, handbrake;
} TireMotion;

typedef struct {
    float mu, blend, floor, drift, limit, speed_weight;
} TireGrip;

typedef struct {
    unsigned dirt, road, soft, applied;
    float angle, spin, drift, reduction;
} GripReport;

typedef struct {
    unsigned pairs, drops, lips, yields, follows;
    float drop_mm, relief_pct;
} RutReport;

/* Front pair in carrier coordinates, positive then negative local Z. */
typedef struct {
    unsigned int count, index, grounded, axis_ok;
    float hub_z, u, v, load, mud, water, steer_deg, camber_deg, omega, torque, k_ratio, d_ratio;
} OffroadFront;

/* One player step, including the batch closed before TerrainFlow runs. */
typedef struct {
    float body_x, body_z, wheel_x, wheel_z;
    float body_return, wheel_return, depth, area, coverage;
    uint32_t points, wheels, blocked, invalid, rejected;
} MudStep;

#define TWK_CARRY_MIN_SPEED 0.5f

enum {
    SHIFT_NONE,
    SHIFT_NORMAL,
    SHIFT_COAST,
    SHIFT_UNDERSPEED,
    SHIFT_PULL,
    SHIFT_HILL,
    SHIFT_MUD,
    SHIFT_SPIN,
    SHIFT_BRAKE,
    SHIFT_AIR,
    SHIFT_CUT,
    SHIFT_STOP,
    SHIFT_RECOVER,
    SHIFT_UP,
    SHIFT_HOLD_LOAD,
    SHIFT_OVERSPEED,
    SHIFT_TURN_HOLD,
    SHIFT_TURN_DOWN,
    SHIFT_TURN_EXIT
};
#define SHIFT_MAX_GEARS 32
typedef struct {
    float up, peak, limit; /* forward speeds, m/s */
} ShiftBand;
typedef struct {
    int active, pending, reason, suggested, top_gear, handover;
    float remaining, steer_rad;
    unsigned driven, grounded, sampled;
    float delay, base, cut, load, torque, rim, mud, up, floor, accel, wait, pedal_delta;
} ShiftObservation;

float ride_ice_support_load(uintptr_t body);
float ice_drag_limit(const TruckFrameSnapshot *s);
void ice_drag_return(uintptr_t chassis, float x, float z, float impulse);
void ice_drive_hook(uintptr_t action, uintptr_t wheel, float *frame);
void shift_torque_hook(uintptr_t action, float torque);
typedef unsigned char (*SoilNative)(uintptr_t block, const float *point, float strength);
typedef struct {
    float u, v, cover;
    int score, threshold;
    unsigned limited;
} SoilGate;
unsigned char soil_wheel_hook(uintptr_t block, const float *point, float strength, uintptr_t wheel, SoilNative native);
void soil_gate_hook(const unsigned char *frame, unsigned x, unsigned z, const SoilGate *gate);
void soil_end_hook(const unsigned char *frame, unsigned admitted);
int shift_handover_hook(uintptr_t action, float throttle);
void shift_control_reset(void);
void shift_leave_auto(TruckContext *ctx, const TruckFrameSnapshot *s);
void shift_observe(TruckContext *ctx, const TruckFrameSnapshot *s, ShiftObservation *o);
void shift_predict(TwkShiftMemory *m, const TruckFrameSnapshot *s, const ShiftBand *bands, ShiftObservation *o);

typedef struct {
    MudStep mud;
    ShiftObservation shift;
    float flow_candidate, flow_j, flow_up_j, nose_dw;
    float flow_side_j, flow_yaw, flow_error, flow_steer, slope_dv;
    float impact_x, impact_y, impact_z, impact_dw[3];
    int forward;
} OffroadForces;

enum {
    RIDE_OFF = 1,
    RIDE_BASELINE = 2,
    RIDE_MOUNT = 4,
    RIDE_STIFF = 8,
    RIDE_MOVING = 16,
    RIDE_LOCK = 32,
    RIDE_COOL = 64,
    RIDE_AXIS = 128,
    RIDE_PREPARE = 256,
    RIDE_SPEED = 512,
    RIDE_NO_DISPATCH = 1024
};
enum {
    RIDE_TOI_ADDED = 1,
    RIDE_TOI_FILTER = 2,
    RIDE_TOI_FORWARD = 4,
    RIDE_TOI_NOTIFY = 8,
    RIDE_TOI_SOLVE_CB = 16,
    RIDE_PSI = 32,
    RIDE_STATIC = 64,
    RIDE_DYNAMIC = 128,
    RIDE_NEW = 256,
    RIDE_DISABLED = 512,
    RIDE_UNCAPPED = 1024,
    RIDE_PARTIAL = 2048
};
typedef struct RideSample {
    uintptr_t wheel_body, constraint;
    uintptr_t mount;
    unsigned skip;
    float wheel_vy, clearance;
    float d, u, v;
    unsigned grounded, measured;
    float comp, transfer_j, extra_j;
    float brake_j, stop_j, post_comp, fast_j;
    unsigned geom_changed, geom_state;
    float raw_smax, stock_smax, wrote_smax;
} RideSample;

typedef struct {
    unsigned linked, terrain;
} RideLinks;

typedef struct {
    unsigned pairs, terrain, changed, risk, deep, index, tick, on_terrain;
    float jump, prev_d, d, u, v, degrees;
} RideWindow;

typedef struct {
    /* Controller observation is populated only for local diagnostics. */
    struct {
        unsigned enabled, state, blocked;
        float before, after, ref, slope, forward, ay, old, candidate, selected;
    } launch;
    RideSample ride[32];
    unsigned ride_count;
    float ride_pre_vy, ride_post_vy;
    float flow_trim, flow_rise, flow_measured, body_trim, body_measured, flow_boost;
    GripReport grip;
    RallyReport rally;
    unsigned rally_mask;
    float rally_roll[4], rally_pitch[4];
    int rally_main;
    float rally_nose_dw;
    unsigned grounded_wheels;
    int carry_active;
    OffroadForces forces;
    OffroadFront front[2];
    int susp_hit;
    float k_max, d_max, d_min, sway_max, zener_max;
    int frame_hit;
    float fdyn_diff, fdyn_angle, fdyn_eq;
    int sky_hit;
    float sky_r, sky_p;
    int lvl_hit;
    float lvl_a, lvl_th, lvl_tr;
    float u_max, u_front_max, v_front_max, avg_mud, avg_wat;
    int flow_a_hit;
    float flow_floor_k;
    int flow_b_hit;
    float flow_dv;
    int flow_wall;
    int flow_bot_hit;
    unsigned front_state;
    int veh_grounded;
    int flow_pit_applied;
    int nose_lift_applied;
    float u_rear_max;
    int bump_cnt;
    float sky_dw;
    float lvl_dw;
    int sky_lvl_conflict;
    float imp_dv;
    float imp_dw;
    float dirt_dw;
    float slip_lat_g;
    float wheel_mud[16];
    int wheel_mud_cnt;
} SuspTraceInfo;

typedef struct {
    float a_local[3]; /* fwd, lat, up */
    float a_3d;
    float jerk_3d;
    float jerk_up;
    float ang_acc;
    float dv_fwd;
    float dv_up;
    float w_mag;
} OffroadStepKin;

typedef struct {
    uint32_t body_n, wheel_n, thrust_n;
    float depth_pk, body_j, wheel_j, thrust_j;
    float relief_j, lift_j, hold_j;
    float y_j[3], buoy_j[2], drag_y_j[2], down_pk;
    uint32_t split_n[2];
} OffroadMedium;

typedef struct {
    uint32_t pure_n, cap_n, points_pk, faces_pk, cells_pk, blocked_n, invalid_n, wheel_fix_n, body_fix_n;
    float pure_j, lateral_abs_j, lin_pk, mult_pk, slip_pk, paddle_min, depth_r_pk;
    float area_pk, cover_pk, wheel_relief_j, body_relief_j;
} MudReport;

typedef struct {
    uint32_t segment, sim_ms, steps, wet, sunk, wheel_count;
    int32_t gear;
    float throttle_min, brake_max, vfwd, water_avg, drop_from, drop_ms, mass_kg;
    uint32_t handbrake, awd, difflock;
    char model[128];
    char wheels[576]; /* radius/mud/water in mm, in original wheel order */
    OffroadMedium medium[2];
    MudReport mud;
} OffroadDragRow;

typedef struct {
    unsigned int flags, roll_ok, pair_ok, action_ok, automatic, pending, changes;
    float roll_deg, roll_rate, yaw_rate, steer_in, steer_rad, timer_ms, base_tq, tq_scale;
    float pitch_rate, pitch_down_pk;
    float split_pk, roll_pk, compression_pk[2];
    OffroadFront front[2];
} OffroadStabilityRow;

typedef struct {
    RideWindow ride;
    GripReport grip;
    RutReport rut;
    RallyReport rally;
    OffroadDragRow drag;
    OffroadStabilityRow stability;
    ULONGLONG t_ms;
    float dt_ms;
    uint32_t truck_lo;
    uint32_t mods_mask;
    float spd_kmh;
    uint32_t mark_shock;
    float a_fwd_pk;
    float a_lat_pk;
    float a_up_pk;
    float a_3d_pk;
    float jerk_3d_pk;
    float jerk_up_pk;
    float ang_acc_pk;
    float dv_fwd_min;
    float dv_up_max;
    float w_mag_pk;
    uint32_t w_toi_terr;
    uint32_t w_toi_stat;
    uint32_t w_toi_dyn;
    uint32_t w_man_add;
    float w_toi_vn_pk;
    uint32_t stub_hit;
    uint32_t stub_miss_sw;
    float w_pen_max;
    uint32_t b_con;
    uint32_t b_toi;
    uint32_t b_dig;
    float b_dig_max;
    float mud_avg;
    uint32_t mud_edge;
    uint32_t aniso_skip;
    float u_f_max;
    float u_r_max;
    uint32_t bump_cnt;
    float k_max;
    float d_min;
    float d_max;
    float d_jump_max;
    float imp_dv;
    float imp_dw;
    float flow_dv;
    uint32_t flow_wall;
    float sky_dw;
    float lvl_dw;
    float dirt_dw;
    uint32_t fight_mask;
    float win_a_3d, win_jerk;
    uint32_t toi_filtered, hf_smoothed;
} OffroadWinRow;

/* ------------------------------------------------------------------ */
/* Shared globals defined in state.c                                  */
/* ------------------------------------------------------------------ */
extern const TwkSiteDesc g_twk_sites[S_COUNT];

extern WCHAR g_exe_dir[MAX_PATH];
extern WCHAR g_ini_dir[MAX_PATH];
extern WCHAR g_ini_name[64];
extern WCHAR g_ini_path[MAX_PATH + 24];
extern WCHAR g_log_path[MAX_PATH + 24];
extern HANDLE g_log;
extern volatile LONG g_log_lock;
extern volatile LONG g_trace_lines;
extern volatile ULONGLONG g_phys_tick_ms;
extern volatile LONG g_stop_worker;

extern volatile LONG g_smart_shift_log_count;
extern volatile LONG g_debris_log_count;
extern volatile LONG g_tow_snap_log_count;
extern volatile LONG g_hgear_log_count;
extern volatile LONG g_auto_awd_log_count;
extern volatile LONG g_crane_log_count;
extern volatile LONG g_qw_log_count;
extern volatile LONG g_tire_contact_log_count;
extern volatile LONGLONG g_tire_contact_last_ms;
extern volatile LONG g_wheel_dig_logged;
extern volatile LONG g_chassis_skid_log_count;
extern volatile LONGLONG g_chassis_skid_last_ms;
extern volatile LONG g_mud_gate_log_count;
extern volatile LONG g_mud_rhs_log_count;
extern volatile LONG g_impact_log_count;
extern volatile LONGLONG g_impact_last_ms;
extern volatile LONG g_impact_damp_hits;
extern volatile LONG g_dirt_slope_log_count;
extern volatile LONGLONG g_dirt_slope_last_ms;

extern find_truck_desc_fn g_find_truck_desc;

extern unsigned char *g_steer_set_fn;
extern unsigned char *g_set_fric_fn;

extern get_gear_params_fn g_orig_gear_params;
extern crane_ik_update_fn g_orig_crane_ik;
extern volatile float g_last_phys_dt;
extern volatile int g_have_phys_dt;

extern xml_child_fn g_qw_xml_child;
extern xml_float_fn g_qw_xml_float;
extern uintptr_t *g_qw_plants_beg_ptr;
extern uintptr_t *g_qw_plants_end_ptr;

extern brake_step_fn g_orig_brake_step;
extern cam_raycast_fn g_cam_raycast_fn;
extern get_phys_mgr_fn g_get_phys_mgr_fn;
extern world_cast_ray_fn g_world_cast_ray_fn;
extern cam_add_hit_fn g_orig_cam_add_hit;
extern void *g_orig_cam_dtor;
extern void *g_static_cam_vft[2];

extern soft_contact_cb_fn g_orig_soft_contact_cb;
extern uintptr_t g_addon_contact_vtbl;
extern addon_contact_cb_fn g_orig_addon_contact_cb;
extern contact_added_cb_fn g_orig_addon_added_cb;
extern uintptr_t g_wheel_contact_vtbl;
extern contact_added_cb_fn g_orig_wheel_added_cb;
extern hk_ufloat8_fn g_ufloat8_from_float;
extern unsigned char g_chassis_skid_fric_u8;
extern unsigned char *g_mud_thrust_skip_target;
extern unsigned char g_impact_chassis_fric_u8;
extern contact_build_jac_fn g_orig_contact_build_jac;
extern unsigned char *g_recover_thunk;

extern uintptr_t g_wheel_vtbl;
extern const unsigned char *g_soft_eff_site;
extern volatile LONG g_susp_dyn_calls;
extern volatile LONG g_diag_logs;
extern volatile ULONGLONG g_diag_last_ms;

extern const float *g_dmg_stall_flag_ptr;
extern unsigned char *g_set_gear_fn;
extern unsigned char *g_force_gear_reset_fn;
extern volatile LONG g_hgear_ui_lock;
extern volatile LONG g_hgear_ui_sync_pending;
extern volatile ULONGLONG g_hgear_ui_sync_ms;
extern volatile ULONGLONG g_hgear_sync_alive_ms;
extern volatile uintptr_t g_hgear_sync_truck;
extern uintptr_t g_get_node_fn_desc;
extern unsigned char *g_ssl_push_frame;
extern unsigned char *g_ssl_pop_frame;
extern volatile LONG g_auto_awd_ui_lock;
extern volatile LONG g_auto_awd_ui_sync_pending;
extern volatile LONG g_in_awd_ssl_call;
extern ULONGLONG g_auto_awd_sync_ms;
extern uintptr_t g_auto_awd_sync_truck;
extern uintptr_t g_auto_awd_sync_action;
extern int g_auto_awd_sync_want;
extern volatile LONG g_auto_awd_sync_gen;
extern uintptr_t g_tic_cls_desc;
extern uintptr_t g_tic_change_awd_fn_desc;
extern uint32_t g_tic_curr_truck_id;
extern volatile LONG g_auto_awd_ui_log_count;

extern unsigned char *g_tpl;
extern volatile LONG g_dmg_calls;
extern volatile LONG g_dmg_coupled_calls;
extern unsigned char *g_ssl_vm_exec;
extern unsigned char *g_ssl_get_member;
extern unsigned char *g_variant_dtor;
extern volatile uintptr_t g_dist_fn_desc;
extern volatile uintptr_t g_diag_damage_class;
void impact_trace_finish(const TruckFrameSnapshot *s);
void impact_trace_touch(uintptr_t self, uintptr_t other, const float *cp, int wheel);
void impact_trace_vm(const void *ctx, uintptr_t callee, uintptr_t pool);
void impact_trace_contact(const TruckFrameSnapshot *s, unsigned part, uintptr_t self, uintptr_t other, uintptr_t cp,
                          uintptr_t prop, float sign);
void impact_trace_debris(uintptr_t event, float self, float other, float before, float after);
extern volatile LONG g_coupled_cached;
extern uint32_t g_coupled_pc;
extern uint32_t g_id_truck;
extern uint32_t g_id_dmgmult;
extern uintptr_t *g_ssl_strpool_ptr;
extern volatile LONG g_recover_loose_calls;
extern volatile LONG g_recover_loose_skipped;

#define IMPACT_CHASSIS_CAP 32
extern volatile uintptr_t g_impact_chassis_xforms[IMPACT_CHASSIS_CAP];
#define IMPACT_WHEEL_CAP 64
extern volatile uintptr_t g_impact_wheel_xforms[IMPACT_WHEEL_CAP];
extern volatile LONG g_aniso_active_cnt;
extern volatile LONG *g_twk_inflight_ptr;

/* ------------------------------------------------------------------ */
/* Tiny inline helpers shared across TUs                              */
/* ------------------------------------------------------------------ */
static inline volatile LONG *twk_hook_enter(void)
{
    volatile LONG *p = __atomic_load_n(&g_twk_inflight_ptr, __ATOMIC_ACQUIRE);
    if (p) InterlockedIncrement(p);
    return p;
}

static inline void twk_hook_leave(volatile LONG *p)
{
    if (p) InterlockedDecrement(p);
}

#define TWK_HOOK_HIT_LIST(X)                                                                                           \
    X(contact_aniso_build_hook)                                                                                        \
    X(camera_spring_arm_hook)                                                                                          \
    X(cockpit_cam_vel_hook)                                                                                            \
    X(truck_body_contact_hook)                                                                                         \
    X(truck_body_toi_added_hook)                                                                                       \
    X(offroad_fluid_hook)                                                                                              \
    X(curb_first_hook)                                                                                                 \
    X(curb_batch_hook)                                                                                                 \
    X(saddle_world_hook)                                                                                               \
    X(saddle_export_hook)                                                                                              \
    X(add_toi_filter_hook)                                                                                             \
    X(wheel_contact_hook)                                                                                              \
    X(wheel_toi_added_hook)                                                                                            \
    X(highway_friction_hook)                                                                                           \
    X(crane_ik_hook)                                                                                                   \
    X(quick_winch_score_hook)                                                                                          \
    X(dmg_rebuild_hook)                                                                                                \
    X(damage_store_hook)                                                                                               \
    X(wheel_damage_hook)                                                                                               \
    X(dmg_coupled_hook)                                                                                                \
    X(recover_cargo_decide)                                                                                            \
    X(recover_unpacked_keep)                                                                                           \
    X(hgear_stall_blend_hook)                                                                                          \
    X(smart_autoshift_hook)                                                                                            \
    X(mud_contact_block_hook)                                                                                          \
    X(mud_thrust_dir_allow_hook)                                                                                       \
    X(scout_snorkel_probe_hook)                                                                                        \
    X(steer_limit_hook)                                                                                                \
    X(artic_steer_hook)                                                                                                \
    X(tire_friction_hook)                                                                                              \
    X(difflock_step_hook)                                                                                              \
    X(shift_upshift_mult_hook)                                                                                         \
    X(gear_params_hook)                                                                                                \
    X(debris_impact_hook)                                                                                              \
    X(tow_snap_grace_hook)                                                                                             \
    X(tow_steer_trail_hook)                                                                                            \
    X(wheel_dig_fps_hook)                                                                                              \
    X(gear_coast_hook)                                                                                                 \
    X(low_drive_hook)                                                                                                  \
    X(ice_drive_hook)                                                                                                  \
    X(shift_torque_hook)                                                                                               \
    X(soil_wheel_hook)                                                                                                 \
    X(soil_gate_hook)                                                                                                  \
    X(soil_end_hook)                                                                                                   \
    X(ref_begin_hook)                                                                                                  \
    X(ref_load_hook)                                                                                                   \
    X(ref_draw_hook)                                                                                                   \
    X(ref_end_hook)                                                                                                    \
    X(ref_upload_hook)                                                                                                 \
    X(ref_slot_hook)                                                                                                   \
    X(material_cb_hook)                                                                                                \
    X(shift_handover_hook)

enum TwkHookHitId {
#define TWK_HOOK_HIT_ENUM(fn) TWK_HID_##fn,
    TWK_HOOK_HIT_LIST(TWK_HOOK_HIT_ENUM)
#undef TWK_HOOK_HIT_ENUM
        TWK_HID_COUNT
};

typedef struct {
    const char *name;
    volatile uint64_t hits;
} TwkHookHitStat;

extern TwkHookHitStat g_twk_hook_stats[TWK_HID_COUNT];
void twk_reset_hook_hits(void);
uint64_t twk_total_hook_hits(void);
void twk_log_hook_hits_summary(const char *reason);

#define TWK_HOOK_WRAP(ret_type, name, params, args)                                                                    \
    ret_type name params                                                                                               \
    {                                                                                                                  \
        volatile LONG *inf = twk_hook_enter();                                                                         \
        __atomic_fetch_add(&g_twk_hook_stats[TWK_HID_##name].hits, 1ULL, __ATOMIC_RELAXED);                            \
        ret_type r = name##_impl args;                                                                                 \
        twk_hook_leave(inf);                                                                                           \
        return r;                                                                                                      \
    }

#define TWK_HOOK_WRAP_FASTCALL(ret_type, name, params, args)                                                           \
    ret_type __fastcall name params                                                                                    \
    {                                                                                                                  \
        volatile LONG *inf = twk_hook_enter();                                                                         \
        __atomic_fetch_add(&g_twk_hook_stats[TWK_HID_##name].hits, 1ULL, __ATOMIC_RELAXED);                            \
        ret_type r = name##_impl args;                                                                                 \
        twk_hook_leave(inf);                                                                                           \
        return r;                                                                                                      \
    }

#define TWK_HOOK_WRAP_VOID(name, params, args)                                                                         \
    void name params                                                                                                   \
    {                                                                                                                  \
        volatile LONG *inf = twk_hook_enter();                                                                         \
        __atomic_fetch_add(&g_twk_hook_stats[TWK_HID_##name].hits, 1ULL, __ATOMIC_RELAXED);                            \
        name##_impl args;                                                                                              \
        twk_hook_leave(inf);                                                                                           \
    }

#define TWK_HOOK_WRAP_VOID_FASTCALL(name, params, args)                                                                \
    void __fastcall name params                                                                                        \
    {                                                                                                                  \
        volatile LONG *inf = twk_hook_enter();                                                                         \
        __atomic_fetch_add(&g_twk_hook_stats[TWK_HID_##name].hits, 1ULL, __ATOMIC_RELAXED);                            \
        name##_impl args;                                                                                              \
        twk_hook_leave(inf);                                                                                           \
    }
static inline void m_copy(void *d, const void *s, unsigned int n)
{
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    unsigned int i;
    for (i = 0; i < n; i++)
        dd[i] = ss[i];
}

static inline int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static inline ULONGLONG phys_now_ms(void)
{
    ULONGLONG ms = __atomic_load_n(&g_phys_tick_ms, __ATOMIC_RELAXED);
    return ms ? ms : GetTickCount64();
}

static inline int trace_active(void)
{
    return g_trace_log && (g_trace_max == 0 || __atomic_load_n(&g_trace_lines, __ATOMIC_RELAXED) < (LONG)g_trace_max);
}

static inline int twk_high_rate_dt(float dt)
{
    return isfinite(dt) && dt > 0.0f && dt < 0.012f;
}

static inline int is_240hz_active(void)
{
    if (g_have_phys_dt) {
        return twk_high_rate_dt(g_last_phys_dt);
    }
    return (g_soft_eff_site != NULL && (*(volatile const unsigned char *)g_soft_eff_site == 0xE9u)) ? 1 : 0;
}

/* Convert a per-60Hz-step impulse to the current step, preserving the old 240Hz startup fallback. */
static inline float twk_contact_step_scale(void)
{
    if (!g_have_phys_dt) return is_240hz_active() ? 0.25f : 1.0f;
    float dt = g_last_phys_dt;
    if (!isfinite(dt) || dt <= 0.0f) return 1.0f;
    return twk_clampf(60.0f * dt, 1.0f / 6.0f, 1.0f);
}

static inline float clampf_s(float v, float lo, float hi)
{
    return twk_clampf(v, lo, hi);
}
static inline float absf_s(float v)
{
    return twk_absf(v);
}
static inline float minf_s(float a, float b)
{
    return twk_minf(a, b);
}
static inline float eb_smoothstep(float e0, float e1, float x)
{
    return twk_smoothstep(e0, e1, x);
}
static inline float level_smoothstep(float x, float edge0, float edge1)
{
    return twk_smoothstep(edge0, edge1, x);
}

/* Chassis slip precedes the contact solver. Ignore mild estimates and fade
 * only for substantial drift, even if no friction block can be modified. */
static inline float terrain_drift_weight(float drift)
{
    return 1 - twk_smoothstep(.20f, 1.f, drift);
}

/* ------------------------------------------------------------------ */
/* Cross-TU function declarations                                     */
/* ------------------------------------------------------------------ */
/* state.c */
typedef void (*TwkLogSinkFn)(int is_trace, int add_ts, const char *s, unsigned int n);
typedef void (*TwkBlackboxFn)(const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, uint32_t impact_hits,
                              int is_240hz);
extern TwkBlackboxFn g_twk_bb_hook;
void twk_set_log_sink(TwkLogSinkFn fn);
void twk_set_blackbox_hook(TwkBlackboxFn fn);

void init_paths(void);
void write_default_ini(void);
void load_ini(void);
int twk_reload_ini(void);
void log_open(void);
void log_close(void);
void log_write(const char *s, unsigned int n);
void log_line(const char *msg);
void twk_offroad_step_line(const char *s, unsigned int n);
void twk_rut_line(const char *s, unsigned int n);
void twk_soil_line(const char *s, unsigned int n);
char *twk_pu64_bounded(char *p, char *end, uint64_t v);
void offroad_forces_log(const TruckFrameSnapshot *s, const SuspTraceInfo *tr, const OffroadDragRow *row, unsigned mode,
                        RideLinks links);
void twk_offroad_log_line(const char *s, unsigned int n);
void twk_reset_runtime_state(void);

/* scanner.c */
int find_core(unsigned char *base, unsigned int img, Locate *L, char *err, unsigned int errn);
void twk_locate_research_probes(unsigned char *base, unsigned int img, Locate *L);
int twk_site_unavailable(const Locate *L, int i);
int find_dmg(unsigned char *base, Locate *L, char *err);
int find_dmg_coupled(unsigned char *base, unsigned int img, Locate *L, char *err, unsigned char **out_vm_exec,
                     unsigned char **out_get_member, unsigned char **out_variant_dtor, unsigned char **out_push_frame,
                     unsigned char **out_pop_frame);
int find_force_gear_reset(unsigned char *base, unsigned int img);
int find_recover(unsigned char *base, unsigned int img, Locate *L, char *err);
int locate_mr_destroy(unsigned char *base, unsigned int img, char *err, unsigned char **out_fn,
                      uintptr_t **out_strpool_ptr);
int locate_wheel_vtable(unsigned char *base, unsigned int img, char *err, uintptr_t *out_vtbl);
int locate_soft_eff_site(unsigned char *base, unsigned int img, char *err, const unsigned char **out_site);
int locate_addon_contact_vtable(unsigned char *base, unsigned int img, char *err, uintptr_t *out_vtbl,
                                uintptr_t *out_cb, uintptr_t *out_ufloat8, uintptr_t *out_added_cb);
int locate_wheel_contact_vtable(unsigned char *base, unsigned int img, char *err, uintptr_t *out_vtbl,
                                uintptr_t *out_cb, uintptr_t *out_added_cb);
int find_recover_unpacked(unsigned char *base, unsigned int img, Locate *L, char *err, uintptr_t **out_strpool_ptr);
int find_qw_helpers(unsigned char *base, unsigned int img, char *err, xml_child_fn *out_child, xml_float_fn *out_float);
void twk_locate_optional(unsigned char *base, unsigned int img, Locate *L);

/* emit_txn.c */
int twk_can_call_game_code(const void *fn);
void twk_fill_consts(TwkMem *m);
int twk_emit_all_caves(const Locate *L, TwkMem *m, TwkCaveSet *C, unsigned int *out_used, char *err, unsigned int errn);
int twk_txn_prepare(const Locate *L, TwkMem *m, const TwkCaveSet *C, SrPatchTxn *txn, SrPatchRecord *recs,
                    unsigned int cap);
int twk_txn_commit(SrPatchTxn *txn, int freeze_threads);
int twk_txn_unpatch(SrPatchTxn *txn, TwkMem *m, int freeze_threads);

/* hot_reload.c */
enum { TWK_HR_FAIL = 0, TWK_HR_FAST_CONSTS = 1, TWK_HR_REPATCHED = 2, TWK_HR_BYPASSED_DEFERRED = 3 };

int twk_hot_apply_config(const Locate *L, TwkMem *mem, SrPatchTxn *txn, SrPatchRecord *recs, unsigned int rec_cap,
                         TweaksTopology *cur_topo, int *ab_bypassed, int *dirty_bypass, int freeze_threads);
int twk_hot_toggle_ab(const Locate *L, TwkMem *mem, SrPatchTxn *txn, SrPatchRecord *recs, unsigned int rec_cap,
                      TweaksTopology *cur_topo, int *ab_bypassed, int *dirty_bypass, int freeze_threads);
void twk_hot_watch_loop(const Locate *L, TwkMem *mem, SrPatchTxn *txn, SrPatchRecord *recs, unsigned int rec_cap);

/* features/damage_recover.c */
void damage_recover_reset(void);
uintptr_t dmg_rebuild_hook(void *truck, unsigned char *const *orig_begin, unsigned char *const *orig_end,
                           uintptr_t *out_end);
void damage_store_hook(const void *ctx, unsigned pc);
void damage_batch_reset(void);
int damage_batch_filter(uintptr_t handler, unsigned target, int amount, int threshold);
int damage_batch_filter_at(uintptr_t handler, unsigned target, int amount, int threshold, ULONGLONG now);
int damage_threshold(void);
void wheel_damage_hook(uintptr_t wheel, unsigned char *event);
void dmg_coupled_hook(const void *ssl_ctx, uintptr_t callee_fn_desc);
int recover_cargo_decide(void *truck, const void *ssl_ctx);
int recover_unpacked_keep(const void *ssl_ctx);

/* features/tire_gear_tc.c */
void trace_record_gear_params(uintptr_t truck, int gear_idx, float tire_k, float low_mult, float tc_ratio, float tc_sr,
                              float eff_max_w);
void trace_record_steer(uintptr_t body, float steer_s);
void trace_record_artic(uintptr_t truck, float artic_s);
void trace_record_slip(uintptr_t truck, float slip_mu, float slip_s);
float shift_upshift_mult_hook(void *truck);
unsigned char gear_params_hook(void *truck, int gear_idx, float *out_torque, float *out_min_w, float *out_opt_w,
                               float *out_max_w, float *out_upshift_v);
void tc_load_step(TruckContext *ctx, const TruckFrameSnapshot *snap);
unsigned char get_tire_comp_gear_params(void *truck, int gear_idx, float *out_torque, float *out_min_w,
                                        float *out_opt_w, float *out_max_w, float *out_upshift_v, float *out_tire_k);

/* features/gear_autoshift.c */
void gear_autoshift_reset(void);
void twk_end_sampling(void);
void high_gear_downshift_step(TruckContext *ctx, const TruckFrameSnapshot *snap);
float hgear_stall_blend_hook(void *truck, float vanilla_t);
void auto_awd_step(TruckContext *ctx, TruckFrameSnapshot *snap);
int32_t smart_autoshift_hook(unsigned char *action, int32_t cur_gear, int32_t want_gear, float dt, float throttle,
                             float brake);

/* features/crane_winch.c */
void crane_winch_reset(void);
int crane_restore_all_live(void);
int crane_restore_tau_live(void);
void crane_ik_hook(void *ctrl, void *addon, int chain_idx, void *p4, float dt, unsigned char active);
float quick_winch_score_hook(void *world_20, uint32_t cand_idx, float score);

/* features/awd_difflock.c */
void real_awd_step(const TruckFrameSnapshot *snap, float *out_dw, int *out_mode);
void difflock_only_step(const TruckFrameSnapshot *snap, int32_t *out_type, float *out_dw);

/* features/engine_brake.c */
void engine_brake_reset(void);
typedef struct {
    unsigned slot;
    uintptr_t wheel;
    float radius, mud, before, after, ground, candidate, cap, dw, impulse;
} LowWheelSample;
typedef struct {
    unsigned mode, reason;
    float target, feedback, fraction, direction, start, up, coast;
    struct {
        uintptr_t wheel;
        float angular, sent, linear, pushed, speed, scale, extra, extra_sent;
        unsigned ground;
    } drive[32];
} LowControl;
int low_curve(float *values, unsigned n, float target, LowControl *c);
void low_scale(LowControl *c, unsigned i, const float *axis, float *angular, float *linear);
void gear_coast_hook(uintptr_t action, uintptr_t wheel, unsigned slot, uintptr_t stack);
void low_drive_hook(uintptr_t action, uintptr_t wheel, unsigned slot, uintptr_t stack);
void low_trial_configure(int (*quiet)(void), unsigned mode);
void low_trial_init(int (*quiet)(void));
int low_trial_armed(void);
void low_finish(const TruckFrameSnapshot *s, LowControl *out);
typedef struct {
    LowControl control;
    unsigned seq, follow, count;
    LowWheelSample rows[32];
} LowDiagFrame;
int low_diag_begin(const TruckFrameSnapshot *s, LowDiagFrame *frame);
void low_diag_emit(const TruckFrameSnapshot *s, const LowDiagFrame *frame, float m, float raw, float base, float speed);
void low_range_cap_step(const TruckFrameSnapshot *snap, float *out_dw);
void engine_brake_step(TruckContext *ctx, const TruckFrameSnapshot *snap, float *out_dw);
void air_steer_step(TruckContext *ctx, const TruckFrameSnapshot *snap, float rate_deg);
void road_load_step(const TruckFrameSnapshot *snap, float *out_decel);

/* features/scout_float.c */
void scout_float_collect_body(uintptr_t b, uintptr_t *bodies, float *masses, float *vys, size_t *n_bodies,
                              float *m_collected, float *sum_mvy);
void scout_float_collect_model_bodies(uintptr_t model, uintptr_t *bodies, float *masses, float *vys, size_t *n_bodies,
                                      float *m_collected, float *sum_mvy);
int query_truck_is_scout(uintptr_t chassis_model);
int twk_resolve_is_scout(TruckContext *ctx, uintptr_t chassis_model, ULONGLONG now_ms);
void scout_snorkel_probe_hook(void *truck_ptr, float snorkel_y, float water_y, int snorkel_cnt);
void scout_float_step(TruckContext *ctx, TruckFrameSnapshot *snap, float *out_ay, float *out_clear);

typedef struct {
    uintptr_t b;
    float dive;
    __attribute__((aligned(16))) float av[4];
} SuspAvWrite;

/* features/susp_core.c */
void susp_chassis_reset(void);
int susp_restore_all_live(void);
void susp_chassis_step(TruckContext *ctx, const TruckFrameSnapshot *snap, SuspTraceInfo *tr);
int susp_restore_rally_live(void);
float rally_remaining(float request, float delivered);
float rally_pitch_rate(uintptr_t body);
float rally_lift_remaining(const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, float request);
void rally_dispatch(RallyStep *step, float dt, const TwkSuspDamperParams *dp, const TwkSuspZoneParams *zp,
                    const uintptr_t *bodies, int count, SuspTraceInfo *tr);
int rally_prepare(RallyStep *step, RallyWheel wheel, uintptr_t body);
float ride_margin(uintptr_t wheel, uintptr_t mount, uintptr_t constraint, float *hi);
float ride_main_support(uintptr_t body);
void rally_apply(RallyStep *step, float dt, const TwkSuspDamperParams *dp, const TwkSuspZoneParams *zp,
                 RallyReport *report);

/* features/frame_skyhook.c */
void frame_skyhook_reset(void);
int frame_restore_all_live(void);
int frame_sync_mode(int dynamic, float damping);
void frame_hinge_step(const TruckFrameSnapshot *snap, const uintptr_t *bodies, int body_cnt, int is_trailer,
                      int is_player, int diag_on, int frame_on, int frame_dyn_on, float dt, float spd, float throttle,
                      float steer_rad, ULONGLONG now_ms, SuspTraceInfo *tr, int *out_has_fdyn_diag, float *out_fdyn_ang,
                      float *out_fdyn_eq, float *out_fdyn_k, float *out_fdyn_d);

/* features/level_assist.c */
void susp_level_skyhook_step(TruckContext *ctx, const TruckFrameSnapshot *snap, const uintptr_t *bodies,
                             const unsigned char *body_grounded, const float *front_u_max, const float *front_v_max,
                             int body_cnt, int veh_grounded, int level_on, int sky_on, int tflow_on, int diag_on,
                             int is_trailer, int is_player, int32_t gear, float dt, float throttle, float brake,
                             ULONGLONG now_ms, SuspTraceInfo *tr, SuspAvWrite av_writes[8], int *out_av_write_cnt,
                             float *io_roll_w, float *io_pitch_w, float *io_yaw_w);

/* features/terrain_raycast.c */
int cast_static_ground_down(void *world, const float *origin, float up_off, float down_off, float out_n[3]);
int cast_forward_wall_blocked(void *world, uintptr_t truck, uintptr_t main_body, const float pos[3], const float fwd[3],
                              const float up[3], float dist);

/* features/terrain_flow.c */
void terrain_flow_reset(void);
void wheel_pit_record_hint(uintptr_t cbody, float pen_frac, float ny);
int wheel_pit_find_hint(const uintptr_t *bodies, size_t n_bodies, ULONGLONG now_ms, float *out_pen_frac, float *out_ny);
void terrain_flow_step(TruckContext *ctx, const TruckFrameSnapshot *snap, SuspTraceInfo *tr);

/* features/impact_damp.c */
void impact_damp_reset(void);
void impact_record_body_hint(uintptr_t body, float dx, float dz);
void impact_collect_body(uintptr_t b, uintptr_t *bodies, float *masses, size_t *n_bodies);
int is_local_truck_chassis_body(uintptr_t body);
int chassis_dis_check(uintptr_t props_ptr);
void chassis_dis_record(uintptr_t props_ptr);
void impact_register_chassis_bodies(const TruckFrameSnapshot *snap);
void impact_launch_damp_step(TruckContext *ctx, const TruckFrameSnapshot *snap, float sf_ay, SuspTraceInfo *tr);

typedef struct {
    float x, z, side, yaw, error, steer;
} CarryDirection;

float terrain_carry_release(TwkCarryState *s, float loss, float floor_gap, float room, float strength, float dt);
CarryDirection terrain_carry_direction(TwkCarryState *s, const TruckFrameSnapshot *snap, const SuspTraceInfo *tr,
                                       int hit, int eligible, const float *lv, const float *av, const float *fwd,
                                       const float *up);
void terrain_carry_yaw(uintptr_t body, float delta, OffroadForces *forces);

/* features/dirt_slope.c */
void dirt_slope_reset(void);
void dirt_slope_record_hint(uintptr_t body, float ny);
void dirt_slope_heading_step(TruckContext *ctx, const TruckFrameSnapshot *snap, SuspTraceInfo *tr);

/* features/aniso_slip.c */
void aniso_slip_reset(void);
float aniso_get_drift_steer_relief(uintptr_t cbody);
void corner_slip_aniso_step(TruckContext *ctx, const TruckFrameSnapshot *snap, GripReport *report);
int tire_motion_sample(TireMotion *m, uintptr_t wheel, uintptr_t wb, float fwd[3]);
float corner_slip_speed_weight(float speed_mps);
TireGrip tire_grip_target(const TireMotion *m);
TireGrip tire_grip_step(TireGrip old, TireGrip target, float dt);
float tire_ellipse_ratio(TireGrip grip, float normal, float longitudinal);
float tire_soil_tau(uintptr_t wheel, uintptr_t wb, float tau, float depth, float up);
void tire_note_contact(int softened, float reduction);
void tire_drain_contacts(GripReport *out);
void *__fastcall contact_aniso_build_hook(void *atom_p, void *query_in_p, unsigned char write_header, void **out_ptr);

/* features/mud_gate.c */
void mud_gate_reset(void);
void mud_thrust_gate_update(const TruckFrameSnapshot *snap);
int __fastcall mud_contact_block_hook(uintptr_t body);
int __fastcall mud_thrust_dir_allow_hook(void *wheel_ptr);
void mud_soft_fric_apply(const unsigned char *atom, const unsigned char *qin, unsigned char *orig_out,
                         unsigned char *end, float *out_eff_damping);

/* features/step_orchestrator.c */
void difflock_step_hook(void *action, float throttle, float brake, float dt);

/* features/camera_cockpit.c */
void camera_cockpit_reset(void);
void camera_spring_arm_hook(unsigned char *cam, float truck_y);
float cockpit_cam_vel_hook(unsigned char *a1, const float *step_info, float *v142_pos);

/* features/tow_snap_trail.c */
void tow_snap_trail_reset(void);
void debris_impact_hook(unsigned char *ev);
unsigned char tow_snap_grace_hook(void *truck, float dist, float max_len, float slack);
void tow_steer_trail_hook(void *tower, void *towed, const float *tower_xf, const float *towed_xf, float *out_dxz);
void wheel_dig_fps_hook(void *wheel_ptr, float dt);

/* features/terrain_contact.c */
typedef void(__fastcall *add_toi_fn)(void *, void *, void *, void *);
typedef float(__fastcall *terrain_height_fn)(uintptr_t, int, int);
extern add_toi_fn g_orig_add_toi;
extern uintptr_t g_terrain_base;
void __fastcall add_toi_filter_hook(void *sim, void *result, void *agent, void *lock);
int terrain_gradient(uintptr_t hf, terrain_height_fn height, const float scale[3], float x, float z, float radius,
                     float grad[2]);
int terrain_contact_smooth_normal(uintptr_t other, uintptr_t wb, float *cp, float *sep, float radius, float sign,
                                  uintptr_t dirt_wheel, int persistent);
int terrain_apply_gradient(uintptr_t other, uintptr_t wb, float *cp, float *sep, float radius, float sign,
                           const float grad[2], int project);
int terrain_is_heightfield(uintptr_t other);
float terrain_blend_weight(float slope, float depth_frac);
/* features/rut_yield.c */
typedef enum {
    RUT_SKIP,
    RUT_ROLL,
    RUT_SLOPE,
    RUT_EDGE,
    RUT_SHAPE,
    RUT_OFF,
    RUT_AWAY,
    RUT_PASSIVE,
    RUT_FADE,
    RUT_REJECT,
    RUT_DIRECT,
    RUT_TRAIL,
    RUT_REASONS
} RutReason;
typedef struct {
    RutReason reason;
    float sx, sz, turn, trough, rise, shape, roll, steer, trail;
    int sign, steer_dir;
    uintptr_t source;
    unsigned age_ms;
    float distance, lateral, trial, lateral_trial, blocked_relief;
} RutProbe;
typedef struct {
    uintptr_t hf, wheel, wb;
    terrain_height_fn height;
    const float *scale, *c0, *c2;
    float x, z, depth, up;
    RutProbe *probe;
} RutContact;
void rut_publish(const TruckFrameSnapshot *snap);
void rut_drain(RutReport *out);
float rut_adjust(const RutContact *c, float grad[2], ULONGLONG now, int *following);
void rut_note_applied(float relief, int following);
/* features/rut_probe.c */
void rut_probe_contact(const RutContact *c, unsigned layer, int result, int following, float relief, ULONGLONG now);
void rut_probe_flush(const OffroadWinRow *row);
void soil_probe_flush(const OffroadWinRow *row);
void rut_heading(int *x, int *z);
/* Three 50 ms velocity means, including fractional steps up to 360 Hz. */
typedef struct {
    struct {
        float dt, v[3];
    } sample[64];
    unsigned int head, count;
} OffroadWindow;
void offroad_window_push(OffroadWindow *window, const float v[3], float dt, float *acc, float *jerk);
void offroad_prof_note_terrain(int filtered, int smoothed);

/* features/contact_wheel.c */
void __fastcall wheel_contact_hook(void *listener_p, void *event_p);
void __fastcall wheel_toi_added_hook(void *listener_p, void *event_p);
float __fastcall highway_friction_hook(void *wheel_p, float blend, float align_3d);

/* features/contact_body.c */
uint64_t __fastcall truck_body_contact_hook(void *listener_p, void *event_p);
void __fastcall truck_body_toi_added_hook(void *listener_p, void *event_p);

/* features/steer_limit.c */
void steer_limit_reset(void);
float steer_limit_hook(void *wheel, float req_ang, void *action);
float artic_steer_hook(void *truck, void *entry, float raw_steer, float dt);
float tire_friction_hook(void *wheel, void *action, float raw_mu);

/* features/offroad_stability.c */
void offroad_front_sample(OffroadFront *side, unsigned int index, uintptr_t wheel, uintptr_t body);
void offroad_stability_step(const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, int continuous,
                            OffroadStabilityRow *row);

/* features/mud_entry.c */
void mud_entry_sample(uintptr_t body, const float *v, uint32_t kind);
void mud_entry_step(const TruckFrameSnapshot *s, MudStep *step);
void mud_entry_reset(void);
void mud_entry_drain(MudReport *out);

/* features/water_entry.c */
void water_entry_step(const TruckFrameSnapshot *snap);
float water_entry_point(float *sample);
void water_entry_reset(void);

/* features/offroad_drag.c */
extern volatile uintptr_t g_offroad_fluid_cb;
void offroad_fluid_hook(uintptr_t body, uint32_t substance, float *sample, uint32_t kind);
void offroad_drag_reset(void);
void fluid_ramp_step(const TruckFrameSnapshot *s);
typedef enum { RAMP_MUD_WHEEL, RAMP_MUD_BODY, RAMP_WATER_BODY, RAMP_WATER_WHEEL } FluidRampSource;
float fluid_ramp_sample(FluidRampSource source, uintptr_t wheel, float depth, float x, float z);
int offroad_drag_step(const TruckFrameSnapshot *snap, int continuous, OffroadDragRow *row);
void offroad_drag_finish(const TruckFrameSnapshot *snap, OffroadDragRow *row);

/* features/offroad_prof.c */
void offroad_prof_reset(void);
void twk_offroad_prof_sync_cfg(void);
#if defined(SR_OFFLINE_EXPERIMENTS) || defined(SR_ENGINE_TEST_HOOKS)
int twk_offroad_prof_toggle_baseline(void);
int twk_offroad_baseline_active(void);
void twk_offroad_prof_mark_user(void);
#else
static inline int twk_offroad_baseline_active(void)
{
    return 0;
}
#endif
void offroad_prof_register_player(const TruckFrameSnapshot *snap);
void ride_bind(unsigned i, uintptr_t body);
int ride_find(uintptr_t body, unsigned count);
void ride_contact(uintptr_t body, const float before[3], const float after[3]);
void ride_event(uintptr_t wheel_body, unsigned flags);
unsigned ride_contact_flags(uintptr_t event, uintptr_t other);
unsigned ride_observed(unsigned index);
/* ride_frame.c: high bits of the chassis interval are independent of snapshot flags. */
enum {
    FRAME_PLAIN = 1,
    FRAME_LIMITED = 2,
    FRAME_PAIR = 4,
    FRAME_REJECT = 8,
    FRAME_CAP_PRE = 16,
    FRAME_CAP_GAME = 32,
    FRAME_CAP_POST = 64,
    FRAME_FLAGS_PRE = 128,
    FRAME_FLAGS_GAME = 256,
    FRAME_FLAGS_POST = 512
};
unsigned ride_frame_rows(uintptr_t atom, int header, uintptr_t start, uintptr_t end);
unsigned ride_frame_changes(unsigned entry, unsigned pre, unsigned game, unsigned post);
uint64_t ride_frame_epoch(void);
void ride_frame_publish(uint64_t epoch, unsigned changes);
void ride_frame_build(uint64_t epoch, uintptr_t atom, uintptr_t query, int header, uintptr_t start, uintptr_t end);
char *ride_diagnostics(char *p, const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, RideLinks links);
typedef uintptr_t(__fastcall *SaddleWorldFn)(uintptr_t, uintptr_t, uintptr_t, float);
typedef uintptr_t(__fastcall *SaddleExportFn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
extern uintptr_t saddle_image;
extern SaddleWorldFn saddle_world_orig;
extern SaddleExportFn saddle_export_orig;
uintptr_t __fastcall saddle_world_hook(uintptr_t world, uintptr_t queue, uintptr_t pool, float dt);
uintptr_t __fastcall saddle_export_hook(uintptr_t info, uintptr_t values, uintptr_t rows, uintptr_t bodies);
int saddle_requested(void);
typedef unsigned char(__fastcall *CurbFirst)(uintptr_t, uintptr_t, float, uintptr_t);
typedef uintptr_t(__fastcall *CurbBatch)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                                         uintptr_t);
extern CurbFirst curb_first_orig;
extern CurbBatch curb_batch_orig;
unsigned char __fastcall curb_first_hook(uintptr_t, uintptr_t, float, uintptr_t);
uintptr_t __fastcall curb_batch_hook(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                                     uintptr_t);
int curb_requested(void);
void curb_reset(void);
unsigned curb_interval(void);
void curb_flush(const TruckFrameSnapshot *s, const SuspTraceInfo *tr, unsigned seq, unsigned segment, unsigned sim,
                unsigned epoch, unsigned linked_mask);

extern int saddle_diag_on;
int saddle_trial_armed(void);
typedef struct {
    uintptr_t world, truck, trailer, inst, a, b, base;
    unsigned seq;
} SaddleKey;
void saddle_trial_init(int (*quiet)(void));
void soil_set_local_guard(int (*quiet)(void));
int saddle_trial_enabled(void);
enum {
    SADDLE_SKIP,
    SADDLE_READY,
    SADDLE_BAD_SAMPLE,
    SADDLE_LIMIT,
    SADDLE_GEOMETRY,
    SADDLE_WARMUP,
    SADDLE_LOAD,
    SADDLE_AXIS,
    SADDLE_PULL,
    SADDLE_EMPTY,
    SADDLE_GAP,
    SADDLE_DT,
    SADDLE_INPUT,
    SADDLE_BRAKE,
    SADDLE_GEAR,
    SADDLE_OWNER,
    SADDLE_METHOD,
    SADDLE_APPLIED,
    SADDLE_STOPPING,
    SADDLE_EARLY,
    SADDLE_RESTART,
    SADDLE_REVERSE
};
int saddle_step_matches(float world_dt, float action_dt, float start);
unsigned saddle_trial_record(SaddleKey key, float dt, float front, float rear, const float *normal, const float *fwd,
                             const float *slots, float height);
float saddle_trial_apply(SaddleKey key, const TruckFrameSnapshot *s, float world_dt, unsigned *status);
void saddle_action(const TruckFrameSnapshot *s);
void ride_ice_sample(const TruckFrameSnapshot *s);
unsigned ride_chassis_bodies(const TruckFrameSnapshot *snap, uintptr_t *bodies, unsigned capacity);
RideLinks ride_step(const SuspTraceInfo *tr, int continuous, unsigned tick, RideWindow *row);
float ride_compression_gain(float gain, float v, float soft);
float ride_rebound_gain(float v, float k, float base);
int offroad_prof_is_player_wheel(uintptr_t wbody);
int offroad_prof_is_player_body(uintptr_t cbody);
void offroad_prof_note_wheel_toi(int is_manifold, int bucket, float vn);
void offroad_prof_note_wheel_contact(int anti_stubbed, int stub_miss_sw, float pen_frac);
void offroad_prof_note_body_contact(int is_toi, int is_dig, float pen_m);
void offroad_prof_note_aniso_skip(void);
int offroad_prof_compute_step_kinematics(const float lv[3], const float av[3], const float fwd[3], const float up[3],
                                         const float prev_lv[3], const float prev_av[3], const float prev_a_local[3],
                                         int has_prev_accel, float dt, OffroadStepKin *out);
uint32_t offroad_prof_eval_fight_mask(int sky_lvl_conflict, float flow_dv, float imp_dv, float imp_dw,
                                      unsigned ride_risk, float dirt_dw, uint32_t aniso_skip, float slip_lat_g,
                                      int veh_grounded, float spd_kmh, float dv_up_max);
unsigned int offroad_prof_format_row(char *out, unsigned int cap, const OffroadWinRow *r);
void offroad_prof_step(const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, int is_240hz);

#endif /* TWEAKS_INTERNAL_H */
