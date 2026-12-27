/*
 * sr_log.c — Lock-Free Folder-Structured Async Logger & Crash Handler
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sr_log.h"
#include "sr_history.h"
#include "sr_conflicts.h"
#include "../sr_core/sr_layout.h"
#include <string.h>
#include <math.h>
#include "../sr_core/sr_common.h"

#define SR_LOG_Q_CAP 1024u
#define SR_LOG_Q_MASK (SR_LOG_Q_CAP - 1u)
#define SR_LOG_MSG_MAX 512u
#define SR_LOG_SLOT_MAX SR_STEP_LINE_CAP
#define SR_LOG_BATCH 8192u

typedef struct {
    volatile uint32_t seq;
    uint16_t len;
    uint8_t ch;
    uint8_t is_trace;
    char data[SR_LOG_SLOT_MAX];
} SrLogSlot;

static SrLogSlot g_q[SR_LOG_Q_CAP];
static __attribute__((aligned(64))) volatile uint32_t g_enq_pos = 0u;
static __attribute__((aligned(64))) uint32_t g_deq_pos = 0u;
static volatile uint32_t g_dropped_trace = 0u;
static volatile uint32_t g_dropped_other = 0u;
static volatile LONG g_ready = 0;
static volatile LONG g_drain_lock = 0;

typedef struct {
    const WCHAR *name;
    HANDLE file;
    unsigned int len, used, limit;
    volatile int full;
    int announced;
    char batch[SR_LOG_BATCH];
} LogChannel;

static LogChannel channels[SR_LOG_CH_COUNT] = {
    [SR_LOG_CH_BOOT] = { .name = L"\\boot.log", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_HZ240] = { .name = L"\\240hz.log", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_TWEAKS] = { .name = L"\\tweaks.log", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_COOP] = { .name = L"\\coop.log", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_TRACE] = { .name = L"\\trace.log", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_CONFLICT] = { .name = L"\\plugin_conflicts.jsonl", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_OFFROAD] = { .name = L"\\offroad_prof.csv", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_STEPS] = { .name = L"\\offroad_steps.csv", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_RUTS] = { .name = L"\\offroad_ruts.csv", .file = INVALID_HANDLE_VALUE },
    [SR_LOG_CH_SOIL] = { .name = L"\\offroad_soil.csv", .file = INVALID_HANDLE_VALUE },
};

static const char g_soil_csv_hdr[] =
    "t_ms,segment,sim_ms,truck_lo,mods_mask,wheel_idx,sample_ms,block_x,block_z,cell_x,cell_z"
    ",phase_x,phase_z,forward_x,forward_z,tire_x,tire_z,mud_mm,water_mm,dig_milli,mixed,material_id"
    ",cover_bp,w0,w1,w2,w3,score,threshold,limited,mapped,admitted,q0,qx,qz,qxz,d0,dx,dz,dxz"
    ",denied_n,unchanged_n,deepened_n,reducible_n,trimmed_n,first_trimmed";
static const char g_ruts_csv_hdr[] =
    "t_ms,segment,sim_ms,truck_lo,mods_mask,wheel_idx,sample_ms,reason,layer,reader_id,block_x,block_z"
    ",cell_x,cell_z,map_state,q,material_kind,material_id,overlay_id,parts,blocked,depth_pct"
    ",up,steer_w,side_sign,turn_in,live_trough_mm,base_trough_mm,live_rise_mm,base_rise_mm,shape_w"
    ",roll_w,trail_w,cut_pct,normal_result,mud_mm,water_mm,mass_kg,width_mm,dig_d"
    ",roll_n,slope_n,edge_n,shape_n,off_n,away_n,passive_n,fade_n,reject_n,direct_n,trail_n"
    ",steer_dir,source_idx,source_age_ms,source_mm,lateral_mm,trial_pct,lateral_trial_pct"
    ",trail_block_n,trail_block_peak_pct";
static const char g_steps_csv_hdr[] =
    "seq,segment,sim_ms,truck_lo,mods_mask,forward_on,dt_ms,vfwd,points,wheels,depth_mm,area,coverage,blocked,invalid,"
    "rejected"
    ",body_j,wheel_j,body_return_j,wheel_return_j,flow_candidate_dv,flow_j,flow_up_j,nose_dw"
    ",impact_fwd_j,impact_side_j,impact_up_j,impact_dwx,impact_dwy,impact_dwz"
    ",shift_gear,shift_pending,shift_delay_ms,shift_base_ms,shift_cut_ms,drive_load,wheel_cmd_abs,cmd_wheels"
    ",shift_thr,shift_brake,shift_handbrake,shift_grade,shift_driven,shift_grounded,shift_rim,shift_mud"
    ",shift_up,shift_floor,shift_accel,shift_wait_ms,shift_delta,shift_reason,shift_suggest,shift_cut_active,shift_"
    "handover,flow_side_j,flow_yaw_dw,flow_side_v,flow_steer,slope_dv,body_vy,ride_wheels"
    ",ride_tick_ms,ride_body,ride_loads,ride_policy,flow_boost_e5,frame_points,frame_launch";

static const char g_offroad_csv_hdr[] =
    "t_ms,dt_ms,truck_lo,mods_mask,spd_kmh,mark_shock,a_fwd_pk,a_lat_pk,a_up_pk,a_3d_pk,"
    "jerk_3d_pk,jerk_up_pk,ang_acc_pk,dv_fwd_min,dv_up_max,w_mag_pk,w_toi_terr,w_toi_stat,"
    "w_toi_dyn,w_man_add,w_toi_vn_pk,stub_hit,stub_miss_sw,w_pen_max,b_con,b_toi,b_dig,"
    "b_dig_max,mud_avg,mud_edge,aniso_skip,u_f_max,u_r_max,bump_cnt,k_max,d_min,d_max,"
    "d_jump_max,imp_dv,imp_dw,flow_dv,flow_wall,sky_dw,lvl_dw,dirt_dw,fight_mask,win_a_3d,win_jerk,toi_filtered,hf_"
    "smoothed,segment,sim_ms,steps,model,wheel_count,mass_kg,awd,difflock,gear,thr_min,brk_max,handbrake,"
    "vfwd_kmh,drop_from,drop_ms,water_avg,wet_wheels,submerged_wheels,"
    "mud_body_n,mud_wheel_n,mud_thrust_n,mud_body_depth,mud_body_j,mud_wheel_j,mud_thrust_j,"
    "water_body_n,water_wheel_n,water_thrust_n,water_body_depth,water_body_j,water_wheel_j,water_thrust_j,wheel_rmw_mm"
    ",stability_flags,roll_ok,roll_deg,roll_pk,roll_rate,yaw_rate,steer_in"
    ",steer_rad,base_tq,tq_scale,automatic,shift_ok,pending_gear,timer_ms"
    ",pending_changes,pair_ok,split_pk,pz_index,pz_grounded,pz_u,pz_u_pk"
    ",pz_v,pz_load,pz_mud,pz_water,pz_k_ratio,pz_d_ratio,pz_axis_ok"
    ",pz_steer_deg,pz_camber_deg,pz_hub_z_mm,pz_omega,pz_torque,nz_index,nz_grounded,nz_u"
    ",nz_u_pk,nz_v,nz_load,nz_mud,nz_water,nz_k_ratio,nz_d_ratio"
    ",nz_axis_ok,nz_steer_deg,nz_camber_deg,nz_hub_z_mm,nz_omega,nz_torque"
    ",pitch_rate,pitch_down_pk,water_point_down_pk,water_body_y_j"
    ",water_body_buoy_j,water_body_drag_y_j,water_wheel_y_j,water_wheel_buoy_j"
    ",water_wheel_drag_y_j,water_thrust_y_j,water_body_split_n,water_wheel_split_n"
    ",mud_point_down_pk,mud_body_y_j"
    ",mud_body_buoy_j,mud_body_drag_y_j,mud_wheel_y_j,mud_wheel_buoy_j"
    ",mud_wheel_drag_y_j,mud_thrust_y_j,mud_body_split_n,mud_wheel_split_n"
    ",water_relief_j,water_lift_j,water_hold_j"
    ",mud_pure_n,mud_cap_n,mud_pure_j,mud_lateral_abs_j,mud_lin_pk"
    ",mud_mult_pk,mud_slip_pk,mud_paddle_min,mud_depth_r_pk,mud_points_pk"
    ",mud_faces_pk,mud_cells_pk,mud_area_pk,mud_cover_pk,mud_blocked_n"
    ",mud_invalid_n,mud_wheel_relief_j,mud_body_relief_j,mud_wheel_fix_n,mud_body_fix_n"
    ",ride_pairs_n,ride_terrain_n,ride_changed_n,ride_risk_n,ride_deep_n,ride_index,ride_tick_n"
    ",ride_jump,ride_prev_d,ride_d,ride_u,ride_v,ride_hf_ok,ride_deg"
    ",r3_wheels_n,r3_damped_n,r3_stops_n,r3_bars_n,r3_skipped_n,r3_damper_j,r3_stop_j,r3_bar_j,r3_speed_pk"
    ",r3_level_shared_n,r3_water_shared_n"
    ",r4_dirt_n,r4_road_n,r4_soft_n,r4_applied_n,r4_angle_deg,r4_spin,r4_drift,r4_lat_cut"
    ",rut_pairs_n,rut_drops_n,rut_drop_mm,rut_lips_n,rut_yield_n,rut_follow_n,rut_relief_pct"
    ",r3_rebound_n,r3_rebound_j";

static WCHAR g_sr_logs_dir[MAX_PATH + 32];
static WCHAR g_latest_dir[MAX_PATH + 48];
static WCHAR g_prev_dir[MAX_PATH + 48];
static WCHAR g_history_dir[MAX_PATH + 48];
static WCHAR g_anomalies_dir[MAX_PATH + 64];

typedef struct {
    char tag[32];
    uintptr_t base;
    volatile size_t size;
} SrCaveRangeEntry;

static SrCaveRangeEntry g_cave_ranges[SR_LOG_MAX_CAVE_RANGES];
static volatile LONG g_cave_range_lock = 0;

typedef struct {
    char tag[32];
    SrCrashDumpBbFn fn;
} SrCrashDumperEntry;

static SrCrashDumperEntry g_crash_dumpers[SR_LOG_MAX_CRASH_DUMPERS];
static volatile LONG g_crash_dumper_lock = 0;
static LPTOP_LEVEL_EXCEPTION_FILTER g_prev_uef = NULL;
static PVOID g_veh_handle = NULL;
static volatile LONG g_crash_installed = 0;
static volatile LONG g_crash_once = 0;

/* ------------------------------------------------------------------ */
/* Safe shallow recursive cleanup for SR_Logs\prev rotation           */
/* ------------------------------------------------------------------ */
static void log_join_w(WCHAR *dst, unsigned int cap, const WCHAR *a, const WCHAR *b)
{
    unsigned int k = 0u;
    if (!dst || !cap) return;
    if (a) {
        while (*a && k + 1u < cap)
            dst[k++] = *a++;
    }
    if (b) {
        while (*b && k + 1u < cap)
            dst[k++] = *b++;
    }
    dst[k] = 0;
}

static void log_join3_w(WCHAR *dst, unsigned int cap, const WCHAR *a, const WCHAR *b, const WCHAR *c)
{
    unsigned int k = 0u;
    if (!dst || !cap) return;
    if (a) {
        while (*a && k + 1u < cap)
            dst[k++] = *a++;
    }
    if (b) {
        while (*b && k + 1u < cap)
            dst[k++] = *b++;
    }
    if (c) {
        while (*c && k + 1u < cap)
            dst[k++] = *c++;
    }
    dst[k] = 0;
}

static void log_write_direct_crlf(HANDLE h, const char *s, unsigned int n)
{
    DWORD w = 0;
    if (h == INVALID_HANDLE_VALUE || !s || !n) return;
    WriteFile(h, s, n, &w, NULL);
    WriteFile(h, "\r\n", 2, &w, NULL);
}

static void log_flush_channel(int ch)
{
    DWORD w = 0;
    if (ch < 0 || ch >= SR_LOG_CH_COUNT) return;
    if (channels[ch].len > 0u && channels[ch].file != INVALID_HANDLE_VALUE) {
        if ((!WriteFile(channels[ch].file, channels[ch].batch, channels[ch].len, &w, NULL) || w != channels[ch].len) &&
            ch == SR_LOG_CH_CONFLICT) {
            CloseHandle(channels[ch].file);
            channels[ch].file = INVALID_HANDLE_VALUE;
            sr_log_push_ts(SR_LOG_CH_BOOT, 0, "[WRN][LOG] plugin_conflicts write failed; recording stopped");
        }
    }
    channels[ch].len = 0u;
}

/* Only the drain thread charges complete rows. Startup can only change a limit under the same lock. */
void sr_log_set_limit(SrLogChannel ch, unsigned int mib)
{
    if ((unsigned int)ch >= SR_LOG_CH_COUNT || mib < 1 || mib > SR_LOG_FILE_MAX_MIB) return;
    spin_lock_acquire(&g_drain_lock);
    channels[ch].limit = mib * 1024u * 1024u;
    spin_lock_release(&g_drain_lock);
}

/* Only the watch thread publishes events, never the queue drain or crash handler. */
void sr_log_report_limits(void)
{
    for (unsigned i = 0; i < SR_LOG_CH_COUNT; i++) {
        LogChannel *c = &channels[i];
        int full = __atomic_load_n(&c->full, __ATOMIC_RELAXED);
        if (c->announced == 2 || (c->announced && !full)) continue;
        char file[48];
        unsigned j = 0;
        for (const WCHAR *p = c->name + 1; *p && j + 1 < sizeof(file); p++)
            file[j++] = (char)*p;
        file[j] = 0;
        if (!c->announced) sr_conflicts_event("log_limit", file, c->limit);
        if (full) sr_conflicts_event("log_full", file, c->used);
        c->announced = full ? 2 : 1;
    }
}

static void log_store_line(int ch, const char *s, unsigned int n)
{
    unsigned int need = n + 2u;
    channels[ch].used += need;
    if (need > SR_LOG_BATCH) {
        log_flush_channel(ch);
        log_write_direct_crlf(channels[ch].file, s, n);
        return;
    }
    if (channels[ch].len + need > SR_LOG_BATCH) {
        log_flush_channel(ch);
    }
    memcpy(channels[ch].batch + channels[ch].len, s, n);
    channels[ch].len += n;
    channels[ch].batch[channels[ch].len++] = '\r';
    channels[ch].batch[channels[ch].len++] = '\n';
}

static void log_append_channel(int ch, const char *s, unsigned int n)
{
    if (ch < 0 || ch >= SR_LOG_CH_COUNT) return;
    if (__atomic_load_n(&channels[ch].full, __ATOMIC_RELAXED)) return;
    if ((ch == SR_LOG_CH_OFFROAD || ch == SR_LOG_CH_STEPS || ch == SR_LOG_CH_RUTS || ch == SR_LOG_CH_SOIL) &&
        channels[ch].file == INVALID_HANDLE_VALUE && g_latest_dir[0]) {
        WCHAR p[MAX_PATH + 80];
        log_join_w(p, (unsigned int)(sizeof(p) / sizeof(p[0])), g_latest_dir, channels[ch].name);
        channels[ch].file = CreateFileW(p, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, NULL);
        if (channels[ch].file != INVALID_HANDLE_VALUE) {
            sr_history_note(channels[ch].file);
            const char *header = ch == SR_LOG_CH_SOIL    ? g_soil_csv_hdr
                                 : ch == SR_LOG_CH_RUTS  ? g_ruts_csv_hdr
                                 : ch == SR_LOG_CH_STEPS ? g_steps_csv_hdr
                                                         : g_offroad_csv_hdr;
            log_append_channel(ch, header, (unsigned int)strlen(header));
        }
    }
    if (channels[ch].file == INVALID_HANDLE_VALUE) return;
    if (__atomic_load_n(&channels[ch].full, __ATOMIC_RELAXED)) return; /* CSV header may have filled the budget. */
    LogChannel *target = &channels[ch];
    /* Reserve space in boot for its own final warning. Never append plain text to CSV or JSONL. */
    unsigned int reserve = ch == SR_LOG_CH_BOOT ? 96u : 0u;
    if (target->used >= target->limit || n + 2u + reserve > target->limit - target->used) {
        __atomic_store_n(&target->full, 1, __ATOMIC_RELAXED);
        char note[96], *p = ps(note, "[WRN][LOG] File byte limit reached: ");
        for (const WCHAR *name = target->name + 1; *name && p < note + sizeof(note) - 1; ++name)
            *p++ = (char)*name;
        if (ch != SR_LOG_CH_BOOT)
            log_append_channel(SR_LOG_CH_BOOT, note, (unsigned)(p - note));
        else if (target->used < target->limit && (unsigned)(p - note) + 2 <= target->limit - target->used)
            log_store_line(ch, note, (unsigned)(p - note));
        return;
    }
    log_store_line(ch, s, n);
}

static void log_fmt_history_stamp(const WCHAR *prev_dir, WCHAR *out, unsigned int cap)
{
    SYSTEMTIME st;
    WCHAR boot_p[MAX_PATH + 80];
    WIN32_FILE_ATTRIBUTE_DATA fad;
    FILETIME lft;
    int got_ft = 0;

    if (!out || cap < 20u) return;
    log_join_w(boot_p, (unsigned int)(sizeof(boot_p) / sizeof(boot_p[0])), prev_dir, L"\\boot.log");
    if (GetFileAttributesExW(boot_p, GetFileExInfoStandard, &fad)) {
        if (FileTimeToLocalFileTime(&fad.ftLastWriteTime, &lft) && FileTimeToSystemTime(&lft, &st)) {
            got_ft = 1;
        }
    }
    if (!got_ft) {
        GetLocalTime(&st);
    }

    out[0] = (WCHAR)(L'0' + (st.wYear / 1000u) % 10u);
    out[1] = (WCHAR)(L'0' + (st.wYear / 100u) % 10u);
    out[2] = (WCHAR)(L'0' + (st.wYear / 10u) % 10u);
    out[3] = (WCHAR)(L'0' + st.wYear % 10u);
    out[4] = (WCHAR)(L'0' + (st.wMonth / 10u) % 10u);
    out[5] = (WCHAR)(L'0' + st.wMonth % 10u);
    out[6] = (WCHAR)(L'0' + (st.wDay / 10u) % 10u);
    out[7] = (WCHAR)(L'0' + st.wDay % 10u);
    out[8] = L'_';
    out[9] = (WCHAR)(L'0' + (st.wHour / 10u) % 10u);
    out[10] = (WCHAR)(L'0' + st.wHour % 10u);
    out[11] = (WCHAR)(L'0' + (st.wMinute / 10u) % 10u);
    out[12] = (WCHAR)(L'0' + st.wMinute % 10u);
    out[13] = (WCHAR)(L'0' + (st.wSecond / 10u) % 10u);
    out[14] = (WCHAR)(L'0' + st.wSecond % 10u);
    out[15] = 0;
}

static void log_archive_prev_to_history(const WCHAR *prev_dir, const WCHAR *hist_dir)
{
    WCHAR base_stamp[24];
    WCHAR dst[MAX_PATH + 96];
    unsigned int attempt;

    if (GetFileAttributesW(prev_dir) == INVALID_FILE_ATTRIBUTES) return;
    CreateDirectoryW(hist_dir, NULL);
    if ((GetFileAttributesW(hist_dir) | GetFileAttributesW(prev_dir)) & FILE_ATTRIBUTE_REPARSE_POINT) return;
    log_fmt_history_stamp(prev_dir, base_stamp, (unsigned int)(sizeof(base_stamp) / sizeof(base_stamp[0])));

    for (attempt = 0u; attempt < 99u; attempt++) {
        WCHAR sub[32];
        unsigned int k = 0u;
        while (base_stamp[k] && k + 1u < 20u) {
            sub[k] = base_stamp[k];
            k++;
        }
        if (attempt > 0u) {
            unsigned int n = attempt + 1u;
            sub[k++] = L'_';
            sub[k++] = (WCHAR)(L'0' + (n / 10u) % 10u);
            sub[k++] = (WCHAR)(L'0' + n % 10u);
        }
        sub[k] = 0;
        log_join3_w(dst, (unsigned int)(sizeof(dst) / sizeof(dst[0])), hist_dir, L"\\", sub);
        if (GetFileAttributesW(dst) == INVALID_FILE_ATTRIBUTES) {
            MoveFileW(prev_dir, dst);
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                          */
/* ------------------------------------------------------------------ */
int sr_log_init(const WCHAR *base_dir)
{
    WCHAR root[MAX_PATH];
    unsigned int i;

    if (__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) {
        sr_log_shutdown();
    }

    memset(root, 0, sizeof(root));
    if (base_dir && base_dir[0]) {
        SIZE_T len = 0u;
        while (base_dir[len] && len + 1u < MAX_PATH) {
            root[len] = base_dir[len];
            len++;
        }
        while (len > 0u && (root[len - 1u] == L'\\' || root[len - 1u] == L'/')) {
            root[--len] = 0;
        }
    } else if (!dir_of_module(NULL, root, MAX_PATH)) {
        return 0;
    }

    if (!base_dir && (!sr_live_layout.logs[0] || sr_live_layout.version != 2)) return 0;
    if (!base_dir)
        log_join_w(g_sr_logs_dir, MAX_PATH, sr_live_layout.logs, L"");
    else
        log_join_w(g_sr_logs_dir, (unsigned int)(sizeof(g_sr_logs_dir) / sizeof(g_sr_logs_dir[0])), root, L"\\SR_Logs");
    log_join_w(g_latest_dir, (unsigned int)(sizeof(g_latest_dir) / sizeof(g_latest_dir[0])), g_sr_logs_dir,
               L"\\latest");
    log_join_w(g_prev_dir, (unsigned int)(sizeof(g_prev_dir) / sizeof(g_prev_dir[0])), g_sr_logs_dir, L"\\prev");
    log_join_w(g_history_dir, (unsigned int)(sizeof(g_history_dir) / sizeof(g_history_dir[0])), g_sr_logs_dir,
               L"\\history");
    log_join_w(g_anomalies_dir, (unsigned int)(sizeof(g_anomalies_dir) / sizeof(g_anomalies_dir[0])), g_latest_dir,
               L"\\anomalies");

    if (base_dir || sr_live_layout.version != 2) CreateDirectoryW(g_sr_logs_dir, NULL);

    /* Rotate previous latest -> prev, archiving prior prev -> history\ */
    if (GetFileAttributesW(g_latest_dir) != INVALID_FILE_ATTRIBUTES) {
        log_archive_prev_to_history(g_prev_dir, g_history_dir);
        if ((GetFileAttributesW(g_latest_dir) & FILE_ATTRIBUTE_REPARSE_POINT) || !MoveFileW(g_latest_dir, g_prev_dir))
            return 0;
    }

    if (!CreateDirectoryW(g_latest_dir, NULL)) return 0;
#ifdef SR_ENGINE_TEST_HOOKS
    extern int sr_test_block_anomalies;
    if (sr_test_block_anomalies) CreateDirectoryW(g_anomalies_dir, NULL);
#endif
    if (!CreateDirectoryW(g_anomalies_dir, NULL)) g_anomalies_dir[0] = 0;
    int indexed = sr_history_begin(g_latest_dir);
    if (base_dir) sr_history_trim(g_sr_logs_dir, UINT64_MAX, 0, SR_LOG_MAX_HISTORY);

    for (i = 0u; i < SR_LOG_Q_CAP; i++) {
        __atomic_store_n(&g_q[i].seq, i, __ATOMIC_RELAXED);
        g_q[i].len = 0u;
        g_q[i].ch = 0u;
        g_q[i].is_trace = 0u;
    }
    __atomic_store_n(&g_enq_pos, 0u, __ATOMIC_RELAXED);
    g_deq_pos = 0u;
    __atomic_store_n(&g_dropped_trace, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dropped_other, 0u, __ATOMIC_RELAXED);
    for (i = 0; i < SR_LOG_CH_COUNT; i++) {
        channels[i].announced = 0;
        channels[i].len = channels[i].used = 0;
        channels[i].limit = SR_LOG_FILE_MAX_MIB * 1024u * 1024u;
        __atomic_store_n(&channels[i].full, 0, __ATOMIC_RELAXED);
    }

    for (i = 0u; i < SR_LOG_CH_COUNT; i++) {
        WCHAR p[MAX_PATH + 80];
        if (i == SR_LOG_CH_OFFROAD || i == SR_LOG_CH_STEPS || i == SR_LOG_CH_RUTS || i == SR_LOG_CH_SOIL) {
            channels[i].file = INVALID_HANDLE_VALUE;
            continue;
        }
        log_join_w(p, (unsigned int)(sizeof(p) / sizeof(p[0])), g_latest_dir, channels[i].name);
        channels[i].file = CreateFileW(p, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_NEW,
                                       FILE_ATTRIBUTE_NORMAL, NULL);
        sr_history_note(channels[i].file);
    }

    __atomic_store_n(&g_ready, 1, __ATOMIC_RELEASE);
    if (!g_anomalies_dir[0]) sr_log_push_ts(SR_LOG_CH_BOOT, 0, "[WRN][LOG] anomalies unavailable");
    if (!indexed) sr_log_push_ts(SR_LOG_CH_BOOT, 0, "[WRN][LOG] history ownership unavailable");
    if (channels[SR_LOG_CH_CONFLICT].file == INVALID_HANDLE_VALUE)
        sr_log_push_ts(SR_LOG_CH_BOOT, 0, "[WRN][LOG] plugin_conflicts unavailable");
    return (channels[SR_LOG_CH_BOOT].file != INVALID_HANDLE_VALUE) ? 1 : 0;
}

void sr_log_shutdown(void)
{
    unsigned int i;
    if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&g_ready, 0, __ATOMIC_RELEASE);
    sr_history_end();
    sr_log_flush_buffers();
    spin_lock_acquire(&g_drain_lock);
    for (i = 0u; i < SR_LOG_CH_COUNT; i++) {
        if (channels[i].file != INVALID_HANDLE_VALUE) {
            CloseHandle(channels[i].file);
            channels[i].file = INVALID_HANDLE_VALUE;
        }
    }
    spin_lock_release(&g_drain_lock);
}

int sr_log_is_ready(void)
{
    return __atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) ? 1 : 0;
}

const WCHAR *sr_log_get_latest_dir(void)
{
    return sr_log_is_ready() ? g_latest_dir : L"";
}

const WCHAR *sr_log_get_anomalies_dir(void)
{
    return sr_log_is_ready() ? g_anomalies_dir : L"";
}

/* ------------------------------------------------------------------ */
/* Lock-Free MPSC Producer                                            */
/* ------------------------------------------------------------------ */
void sr_log_push(SrLogChannel ch, int is_trace, const char *s, unsigned int n)
{
    uint32_t pos;
    SrLogSlot *slot;

    if (!s || !n) return;
    if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return;
    if ((unsigned int)ch >= SR_LOG_CH_COUNT) ch = SR_LOG_CH_BOOT;
    if (__atomic_load_n(&channels[ch].full, __ATOMIC_RELAXED)) return;
    unsigned int limit = (ch == SR_LOG_CH_CONFLICT || ch == SR_LOG_CH_OFFROAD || ch == SR_LOG_CH_STEPS ||
                          ch == SR_LOG_CH_RUTS || ch == SR_LOG_CH_SOIL)
                             ? SR_LOG_SLOT_MAX
                             : SR_LOG_MSG_MAX;
    if (n > limit) n = limit;

    pos = __atomic_load_n(&g_enq_pos, __ATOMIC_RELAXED);
    for (;;) {
        uint32_t seq;
        int32_t diff;
        slot = &g_q[pos & SR_LOG_Q_MASK];
        seq = __atomic_load_n(&slot->seq, __ATOMIC_ACQUIRE);
        diff = (int32_t)(seq - pos);
        if (diff == 0) {
            if (__atomic_compare_exchange_n(&g_enq_pos, &pos, pos + 1u, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
                break;
            }
        } else if (diff < 0) {
            if (is_trace)
                __atomic_fetch_add(&g_dropped_trace, 1u, __ATOMIC_RELAXED);
            else
                __atomic_fetch_add(&g_dropped_other, 1u, __ATOMIC_RELAXED);
            return;
        } else {
            pos = __atomic_load_n(&g_enq_pos, __ATOMIC_RELAXED);
        }
    }

    slot->ch = (uint8_t)ch;
    slot->is_trace = is_trace ? 1u : 0u;
    slot->len = (uint16_t)n;
    memcpy(slot->data, s, n);
    __atomic_store_n(&slot->seq, pos + 1u, __ATOMIC_RELEASE);
}

void sr_log_push_ts(SrLogChannel ch, int is_trace, const char *msg)
{
    char buf[SR_LOG_MSG_MAX];
    char *p = buf, *end = buf + sizeof(buf);
    if (!msg) return;
    if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return;
    p = ptime(p);
    if (p + 2 < end) {
        *p++ = ' ';
        *p++ = ' ';
    }
    while (*msg && p < end)
        *p++ = *msg++;
    sr_log_push(ch, is_trace, buf, (unsigned int)(p - buf));
}

/* ------------------------------------------------------------------ */
/* Consumer Batch Drain                                               */
/* ------------------------------------------------------------------ */
static void sr_log_drain_locked(int sync_flush)
{
    uint32_t dt, do_;
    unsigned int i;

    for (;;) {
        SrLogSlot *slot = &g_q[g_deq_pos & SR_LOG_Q_MASK];
        uint32_t seq = __atomic_load_n(&slot->seq, __ATOMIC_ACQUIRE);
        int32_t diff = (int32_t)(seq - (g_deq_pos + 1u));
        if (diff < 0) break;
        if (slot->len > 0u) {
            log_append_channel((int)slot->ch, slot->data, (unsigned int)slot->len);
        }
        __atomic_store_n(&slot->seq, g_deq_pos + SR_LOG_Q_CAP, __ATOMIC_RELEASE);
        g_deq_pos++;
    }

    dt = __atomic_exchange_n(&g_dropped_trace, 0u, __ATOMIC_RELAXED);
    do_ = __atomic_exchange_n(&g_dropped_other, 0u, __ATOMIC_RELAXED);
    if (dt > 0u) {
        char msg[128], *p = msg;
        p = ptime(p);
        p = ps(p, "  [WRN][LOG] async queue dropped ");
        p = pu(p, dt);
        p = ps(p, " trace line(s)");
        log_append_channel(SR_LOG_CH_TRACE, msg, (unsigned int)(p - msg));
    }
    if (do_ > 0u) {
        char msg[128], *p = msg;
        p = ptime(p);
        p = ps(p, "  [WRN][LOG] async queue dropped ");
        p = pu(p, do_);
        p = ps(p, " non-trace line(s)");
        log_append_channel(SR_LOG_CH_BOOT, msg, (unsigned int)(p - msg));
    }

    for (i = 0u; i < SR_LOG_CH_COUNT; i++) {
        log_flush_channel((int)i);
        if (sync_flush && channels[i].file != INVALID_HANDLE_VALUE) {
            FlushFileBuffers(channels[i].file);
        }
    }
}

void sr_log_drain(void)
{
    spin_lock_acquire(&g_drain_lock);
    sr_log_drain_locked(0);
    spin_lock_release(&g_drain_lock);
}

void sr_log_flush_buffers(void)
{
    spin_lock_acquire(&g_drain_lock);
    sr_log_drain_locked(1);
    spin_lock_release(&g_drain_lock);
}

void sr_log_flush_sync(void)
{
    sr_log_flush_buffers();
}

int sr_log_register_crash_dumper(const char *tag, SrCrashDumpBbFn fn)
{
    unsigned int i;
    int free_idx = -1;
    if (!tag || !tag[0] || !fn) return 0;
    spin_lock_acquire(&g_crash_dumper_lock);
    for (i = 0u; i < SR_LOG_MAX_CRASH_DUMPERS; i++) {
        if (g_crash_dumpers[i].fn) {
            if (strcmp(g_crash_dumpers[i].tag, tag) == 0) {
                g_crash_dumpers[i].fn = fn;
                spin_lock_release(&g_crash_dumper_lock);
                return 1;
            }
        } else if (free_idx < 0) {
            free_idx = (int)i;
        }
    }
    if (free_idx >= 0) {
        size_t k = 0u;
        while (tag[k] && k + 1u < sizeof(g_crash_dumpers[free_idx].tag)) {
            g_crash_dumpers[free_idx].tag[k] = tag[k];
            k++;
        }
        g_crash_dumpers[free_idx].tag[k] = 0;
        g_crash_dumpers[free_idx].fn = fn;
        spin_lock_release(&g_crash_dumper_lock);
        return 1;
    }
    spin_lock_release(&g_crash_dumper_lock);
    return 0;
}

void sr_log_unregister_crash_dumper(const char *tag)
{
    unsigned int i;
    if (!tag || !tag[0]) return;
    spin_lock_acquire(&g_crash_dumper_lock);
    for (i = 0u; i < SR_LOG_MAX_CRASH_DUMPERS; i++) {
        if (g_crash_dumpers[i].fn && strcmp(g_crash_dumpers[i].tag, tag) == 0) {
            g_crash_dumpers[i].fn = NULL;
            g_crash_dumpers[i].tag[0] = 0;
        }
    }
    spin_lock_release(&g_crash_dumper_lock);
}

/* ------------------------------------------------------------------ */
/* Fatal Unhandled Exception Crash Dump (SR_Logs\latest\crash.log)    */
/* ------------------------------------------------------------------ */
static char *crash_pu64_hex(char *p, uint64_t v)
{
    static const char hx[] = "0123456789ABCDEF";
    int shift;
    *p++ = '0';
    *p++ = 'x';
    for (shift = 60; shift >= 0; shift -= 4) {
        *p++ = hx[(v >> shift) & 0xFULL];
    }
    return p;
}

static char *crash_ps_bounded(char *p, char *end, const char *s)
{
    if (!s) return p;
    while (*s && p < end)
        *p++ = *s++;
    return p;
}

int sr_log_register_cave_range(const char *tag, uintptr_t base, size_t size)
{
    unsigned int i;
    int free_idx = -1;
    if (!tag || !tag[0] || !base || !size) return 0;
    spin_lock_acquire(&g_cave_range_lock);
    for (i = 0u; i < SR_LOG_MAX_CAVE_RANGES; i++) {
        if (__atomic_load_n(&g_cave_ranges[i].size, __ATOMIC_RELAXED) > 0u) {
            if (strcmp(g_cave_ranges[i].tag, tag) == 0) {
                __atomic_store_n(&g_cave_ranges[i].size, (size_t)0u, __ATOMIC_RELEASE);
                g_cave_ranges[i].base = base;
                __atomic_store_n(&g_cave_ranges[i].size, size, __ATOMIC_RELEASE);
                spin_lock_release(&g_cave_range_lock);
                return 1;
            }
        } else if (free_idx < 0) {
            free_idx = (int)i;
        }
    }
    if (free_idx >= 0) {
        size_t k = 0u;
        __atomic_store_n(&g_cave_ranges[free_idx].size, (size_t)0u, __ATOMIC_RELEASE);
        while (tag[k] && k + 1u < sizeof(g_cave_ranges[free_idx].tag)) {
            g_cave_ranges[free_idx].tag[k] = tag[k];
            k++;
        }
        g_cave_ranges[free_idx].tag[k] = 0;
        g_cave_ranges[free_idx].base = base;
        __atomic_store_n(&g_cave_ranges[free_idx].size, size, __ATOMIC_RELEASE);
        spin_lock_release(&g_cave_range_lock);
        return 1;
    }
    spin_lock_release(&g_cave_range_lock);
    return 0;
}

void sr_log_unregister_cave_range(const char *tag)
{
    unsigned int i;
    if (!tag || !tag[0]) return;
    spin_lock_acquire(&g_cave_range_lock);
    for (i = 0u; i < SR_LOG_MAX_CAVE_RANGES; i++) {
        if (__atomic_load_n(&g_cave_ranges[i].size, __ATOMIC_RELAXED) > 0u && strcmp(g_cave_ranges[i].tag, tag) == 0) {
            __atomic_store_n(&g_cave_ranges[i].size, (size_t)0u, __ATOMIC_RELEASE);
            g_cave_ranges[i].base = 0u;
            g_cave_ranges[i].tag[0] = 0;
        }
    }
    spin_lock_release(&g_cave_range_lock);
}

int sr_log_format_cave_addr(uintptr_t addr, char *out, unsigned int cap)
{
    unsigned int i;
    if (!addr || !out || cap < 16u) return 0;
    for (i = 0u; i < SR_LOG_MAX_CAVE_RANGES; i++) {
        size_t sz = __atomic_load_n(&g_cave_ranges[i].size, __ATOMIC_ACQUIRE);
        uintptr_t base = g_cave_ranges[i].base;
        if (sz > 0u && base && addr >= base && (size_t)(addr - base) < sz) {
            char *p = out;
            char *end = out + cap - 1u;
            unsigned int off = (unsigned int)(addr - base);
            p = crash_ps_bounded(p, end, g_cave_ranges[i].tag[0] ? g_cave_ranges[i].tag : "<cave>");
            p = crash_ps_bounded(p, end, "+0x");
            if (p + 8 <= end) {
                p = px(p, off, 8);
            }
            *p = 0;
            return 1;
        }
    }
    return 0;
}

unsigned int sr_log_format_backtrace_ctx(const CONTEXT *in_ctx, char *out, unsigned int cap, unsigned int max_frames)
{
#ifndef UNW_FLAG_NHANDLER
#define UNW_FLAG_NHANDLER 0
#endif
    CONTEXT ctx;
    char *p, *end;
    unsigned int frame, written = 0u;

    if (!in_ctx || !out || cap < 32u) return 0u;
    if (max_frames == 0u) return 0u;
    if (max_frames > 24u) max_frames = 24u;

    ctx = *in_ctx;
    p = out;
    end = out + cap - 1u;

    for (frame = 0u; frame < max_frames; frame++) {
        DWORD64 rip = ctx.Rip;
        DWORD64 rsp = ctx.Rsp;
        DWORD64 img_base = 0;
        PRUNTIME_FUNCTION rf;
        HMODULE mod = NULL;
        char line[MAX_PATH + 96];
        char *lp = line;
        char *lend = line + sizeof(line) - 1u;
        size_t l_len;

        if (!rip) break;

        lp = crash_ps_bounded(lp, lend, "  #");
        if (lp + 4 < lend) {
            lp = pud(lp, frame, 2);
            *lp++ = ' ';
            *lp++ = ' ';
        }

        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCWSTR)(uintptr_t)rip, &mod) &&
            mod) {
            WCHAR mod_path[MAX_PATH];
            DWORD mn = GetModuleFileNameW(mod, mod_path, MAX_PATH);
            uint64_t rva = (uint64_t)((uintptr_t)rip - (uintptr_t)mod);
            if (mn > 0u && mn < MAX_PATH) {
                const WCHAR *base_w = mod_path;
                const WCHAR *scan = mod_path;
                char u8[MAX_PATH * 2];
                int nu;
                while (*scan) {
                    if (*scan == L'\\' || *scan == L'/') base_w = scan + 1;
                    scan++;
                }
                nu = WideCharToMultiByte(CP_UTF8, 0, base_w, -1, u8, (int)sizeof(u8), NULL, NULL);
                if (nu > 0 && u8[0]) {
                    lp = crash_ps_bounded(lp, lend, u8);
                } else {
                    lp = crash_ps_bounded(lp, lend, "<mod>");
                }
            } else {
                lp = crash_ps_bounded(lp, lend, "<mod>");
            }
            if (lp + 14 < lend) {
                lp = crash_ps_bounded(lp, lend, "+0x");
                lp = px(lp, (unsigned int)rva, 8);
            }
        } else {
            char cave_sym[64];
            if (sr_log_format_cave_addr((uintptr_t)rip, cave_sym, (unsigned int)sizeof(cave_sym))) {
                lp = crash_ps_bounded(lp, lend, cave_sym);
            } else if (lp + 20 < lend) {
                lp = crash_pu64_hex(lp, (uint64_t)rip);
            }
        }

        lp = crash_ps_bounded(lp, lend, "\r\n");
        *lp = 0;
        l_len = (size_t)(lp - line);
        if (p + l_len > end) break;
        memcpy(p, line, l_len);
        p += l_len;
        written++;

        rf = RtlLookupFunctionEntry(rip, &img_base, NULL);
        if (rf) {
            PVOID handler_data = NULL;
            DWORD64 est_frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, img_base, rip, rf, &ctx, &handler_data, &est_frame, NULL);
        } else {
            MEMORY_BASIC_INFORMATION mbi;
            if (VirtualQuery((LPCVOID)(uintptr_t)rsp, &mbi, sizeof(mbi)) == 0) break;
            if (mbi.State != MEM_COMMIT) break;
            if ((mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0u) break;
            if ((uintptr_t)mbi.BaseAddress + mbi.RegionSize < (uintptr_t)rsp + 8u) break;
            ctx.Rip = *(const DWORD64 *)(uintptr_t)rsp;
            ctx.Rsp = rsp + 8u;
        }
        if (ctx.Rip == rip && ctx.Rsp == rsp) break;
    }

    *p = 0;
    return written;
}

int sr_log_is_fatal_veh_code(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return 1;
    default: return 0;
    }
}

static void sr_crash_write_report(EXCEPTION_POINTERS *ep, const char *headline)
{
    if (ep && ep->ExceptionRecord && InterlockedCompareExchange(&g_crash_once, 1, 0) == 0) {
        /* Best-effort non-blocking async log flush so pre-crash lines are preserved */
        if (sr_log_is_ready() && InterlockedCompareExchange(&g_drain_lock, 1, 0) == 0) {
            sr_log_drain_locked(1);
            spin_lock_release(&g_drain_lock);
        }
        if (sr_log_is_ready() && g_latest_dir[0]) {
            WCHAR crash_path[MAX_PATH + 80];
            HANDLE h;
            log_join_w(crash_path, (unsigned int)(sizeof(crash_path) / sizeof(crash_path[0])), g_latest_dir,
                       L"\\crash.log");
            h = CreateFileW(crash_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                char buf[2048], *p = buf, *bend = buf + sizeof(buf) - 1u;
                DWORD ex_code = ep->ExceptionRecord->ExceptionCode;
                uintptr_t ex_addr = (uintptr_t)ep->ExceptionRecord->ExceptionAddress;
                HMODULE mod = NULL;
                HMODULE main_exe = GetModuleHandleW(NULL);
                int has_fault_info = 0;
                ULONG_PTR access_op = 0;
                ULONG_PTR fault_addr = 0;
                uint64_t mod_rva = 0;
                unsigned int i;

                p = ptime(p);
                p = ps(p, "  ");
                p = ps(p, headline ? headline : "FATAL EXCEPTION");
                p = ps(p, "\r\nBuildID=" SR_BUILD_ID);
                p = ps(p, "\r\nExceptionCode=");
                p = px(p, (unsigned int)ex_code, 8);
                p = ps(p, "  Address=");
                p = crash_pu64_hex(p, (uint64_t)ex_addr);
                p = ps(p, "\r\n");

                if ((ex_code == EXCEPTION_ACCESS_VIOLATION || ex_code == EXCEPTION_IN_PAGE_ERROR) &&
                    ep->ExceptionRecord->NumberParameters >= 2) {
                    const char *op_s = "UNKNOWN";
                    has_fault_info = 1;
                    access_op = ep->ExceptionRecord->ExceptionInformation[0];
                    fault_addr = ep->ExceptionRecord->ExceptionInformation[1];
                    if (access_op == 0)
                        op_s = "READ";
                    else if (access_op == 1)
                        op_s = "WRITE";
                    else if (access_op == 8)
                        op_s = "DEP";
                    p = ps(p, "AccessOp=");
                    p = ps(p, op_s);
                    p = ps(p, "  FaultAddr=");
                    p = crash_pu64_hex(p, (uint64_t)fault_addr);
                    p = ps(p, "\r\n");
                }

                if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       (LPCWSTR)(uintptr_t)ex_addr, &mod) &&
                    mod) {
                    WCHAR mod_path[MAX_PATH];
                    DWORD mn = GetModuleFileNameW(mod, mod_path, MAX_PATH);
                    mod_rva = (uint64_t)(ex_addr - (uintptr_t)mod);
                    if (mn > 0u && mn < MAX_PATH) {
                        char u8[MAX_PATH * 3];
                        int nu = WideCharToMultiByte(CP_UTF8, 0, mod_path, -1, u8, (int)sizeof(u8), NULL, NULL);
                        if (nu > 0) {
                            p = ps(p, "Module=");
                            p = ps(p, u8);
                            p = ps(p, "  RVA=");
                            p = crash_pu64_hex(p, mod_rva);
                            p = ps(p, "\r\n");
                        }
                    }
                    if (mod == main_exe && ex_code == EXCEPTION_ACCESS_VIOLATION && mod_rva == 0x008A64D9ULL &&
                        has_fault_info && fault_addr == 0x30ULL) {
                        p = ps(p, "KnownFingerprint=#5B NetProtocolReplication::OnNodeDisconnected NULL-slot [0x30] "
                                  "deref\r\n");
                    }
                } else {
                    char cave_sym[64];
                    if (sr_log_format_cave_addr(ex_addr, cave_sym, (unsigned int)sizeof(cave_sym))) {
                        p = crash_ps_bounded(p, bend, "Cave=");
                        p = crash_ps_bounded(p, bend, cave_sym);
                        p = crash_ps_bounded(p, bend, "\r\n");
                    }
                }

                {
                    int any_cave = 0;
                    for (i = 0u; i < SR_LOG_MAX_CAVE_RANGES; i++) {
                        size_t csz = __atomic_load_n(&g_cave_ranges[i].size, __ATOMIC_ACQUIRE);
                        uintptr_t cbase = g_cave_ranges[i].base;
                        if (csz > 0u && cbase && (size_t)(bend - p) > 96u) {
                            if (!any_cave) {
                                p = crash_ps_bounded(p, bend, "CaveRanges:");
                                any_cave = 1;
                            }
                            p = crash_ps_bounded(p, bend, " ");
                            p = crash_ps_bounded(p, bend, g_cave_ranges[i].tag);
                            p = crash_ps_bounded(p, bend, "=");
                            p = crash_pu64_hex(p, (uint64_t)cbase);
                            p = crash_ps_bounded(p, bend, "+0x");
                            p = px(p, (unsigned int)csz, 4);
                        }
                    }
                    if (any_cave) p = crash_ps_bounded(p, bend, "\r\n");
                }

                if (ep->ContextRecord) {
                    const CONTEXT *c = ep->ContextRecord;
                    p = ps(p, "RIP=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rip);
                    p = ps(p, "  RSP=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rsp);
                    p = ps(p, "  RBP=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rbp);
                    p = ps(p, "\r\nRAX=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rax);
                    p = ps(p, "  RBX=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rbx);
                    p = ps(p, "  RCX=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rcx);
                    p = ps(p, "\r\nRDX=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rdx);
                    p = ps(p, "  RSI=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rsi);
                    p = ps(p, "  RDI=");
                    p = crash_pu64_hex(p, (uint64_t)c->Rdi);
                    p = ps(p, "\r\nR8 =");
                    p = crash_pu64_hex(p, (uint64_t)c->R8);
                    p = ps(p, "  R9 =");
                    p = crash_pu64_hex(p, (uint64_t)c->R9);
                    p = ps(p, "  R10=");
                    p = crash_pu64_hex(p, (uint64_t)c->R10);
                    p = ps(p, "\r\nR11=");
                    p = crash_pu64_hex(p, (uint64_t)c->R11);
                    p = ps(p, "  R12=");
                    p = crash_pu64_hex(p, (uint64_t)c->R12);
                    p = ps(p, "  R13=");
                    p = crash_pu64_hex(p, (uint64_t)c->R13);
                    p = ps(p, "\r\nR14=");
                    p = crash_pu64_hex(p, (uint64_t)c->R14);
                    p = ps(p, "  R15=");
                    p = crash_pu64_hex(p, (uint64_t)c->R15);
                    p = ps(p, "\r\n");
                }
                {
                    DWORD wr = 0;
                    WriteFile(h, buf, (DWORD)(p - buf), &wr, NULL);
                }
                if (ep->ContextRecord && ex_code != EXCEPTION_STACK_OVERFLOW) {
                    char bt[2048];
                    const char hdr_bt[] = "StackBacktrace:\r\n";
                    if (sr_log_format_backtrace_ctx(ep->ContextRecord, bt, (unsigned int)sizeof(bt), 20u) > 0u) {
                        DWORD wr = 0;
                        WriteFile(h, hdr_bt, (DWORD)(sizeof(hdr_bt) - 1u), &wr, NULL);
                        WriteFile(h, bt, (DWORD)strlen(bt), &wr, NULL);
                    }
                }
                for (i = 0u; i < SR_LOG_MAX_CRASH_DUMPERS; i++) {
                    SrCrashDumpBbFn fn = g_crash_dumpers[i].fn;
                    if (fn) {
                        char hdr[96], *hp = hdr;
                        DWORD wr = 0;
                        hp = ps(hp, "\r\n=== CRASH DUMP: ");
                        hp = ps(hp, g_crash_dumpers[i].tag);
                        hp = ps(hp, " ===\r\n");
                        WriteFile(h, hdr, (DWORD)(hp - hdr), &wr, NULL);
                        fn(h);
                    }
                }
                FlushFileBuffers(h);
                sr_history_note(h);
                CloseHandle(h);
            }
        }
    }
}

static LONG WINAPI sr_crash_uef(EXCEPTION_POINTERS *ep)
{
    sr_crash_write_report(ep, "FATAL UNHANDLED EXCEPTION (UEF)");
    return (g_prev_uef && g_prev_uef != sr_crash_uef) ? g_prev_uef(ep) : EXCEPTION_CONTINUE_SEARCH;
}

static LONG WINAPI sr_crash_veh(EXCEPTION_POINTERS *ep)
{
    if (ep && ep->ExceptionRecord && sr_log_is_fatal_veh_code(ep->ExceptionRecord->ExceptionCode)) {
        sr_crash_write_report(ep, "FATAL EXCEPTION (VEH)");
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void sr_log_install_crash_handler(SrCrashDumpBbFn dump_bb_fn)
{
    if (dump_bb_fn) {
        sr_log_register_crash_dumper("PHYSICS_BB", dump_bb_fn);
    }
    if (InterlockedCompareExchange(&g_crash_installed, 1, 0) == 0) {
        g_prev_uef = SetUnhandledExceptionFilter(sr_crash_uef);
    }
}

void sr_log_rearm_crash_handler(void)
{
    LPTOP_LEVEL_EXCEPTION_FILTER prev;
    if (InterlockedCompareExchange(&g_crash_installed, 1, 1) != 1) return;
    prev = SetUnhandledExceptionFilter(sr_crash_uef);
    if (prev && prev != sr_crash_uef) g_prev_uef = prev;
    if (!g_veh_handle) {
        g_veh_handle = AddVectoredExceptionHandler(0, sr_crash_veh);
    }
}

void sr_log_remove_crash_handler(void)
{
    if (g_veh_handle) {
        RemoveVectoredExceptionHandler(g_veh_handle);
        g_veh_handle = NULL;
    }
    if (InterlockedCompareExchange(&g_crash_installed, 0, 1) == 1) {
        SetUnhandledExceptionFilter(g_prev_uef);
        g_prev_uef = NULL;
    }
    sr_log_unregister_crash_dumper("PHYSICS_BB");
}
