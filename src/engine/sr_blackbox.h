#ifndef SR_BLACKBOX_H
#define SR_BLACKBOX_H

/*
 * sr_blackbox.h — Flight Recorder Ring Buffer & 6-Rule Physics Anomaly Watchdog
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

enum {
    SR_ANOM_NONE = 0u,
    SR_ANOM_NAN_INF = 1u << 0,       /* non-finite pos/vel/angvel/dt/susp */
    SR_ANOM_LAUNCH_SPIKE = 1u << 1,  /* sudden vertical/3D speed spike or dv impulse */
    SR_ANOM_SPIN_SPIKE = 1u << 2,    /* excessive angular velocity or frame twist */
    SR_ANOM_SUSP_SATURATE = 1u << 3, /* out-of-range susp output or high-rate impact bursts */
    SR_ANOM_GEAR_HUNT = 1u << 4,     /* >=6 shifts, both directions, in 3 seconds */
    SR_ANOM_DT_ANOMALY = 1u << 5     /* invalid or stalled physics dt */
};

enum { SR_BB_FLAG_AWD = 1u << 0, SR_BB_FLAG_DIFF = 1u << 1, SR_BB_FLAG_HB = 1u << 2, SR_BB_FLAG_240HZ = 1u << 3 };

typedef struct {
    ULONGLONG now_ms;
    uintptr_t truck;
    uintptr_t main_body;
    float pos[3];
    float linvel[3];
    float angvel[3];
    float spd_3d;
    float dt;
    float throttle;
    float brake;
    int32_t gear;
    int invalid_body;
    int susp_hit;
    float susp_k;
    float susp_d;
    float fdyn_diff;
    float fdyn_eq, fdyn_angle;
    float sky_r;
    float sky_p;
    float lvl_a;
    float flow_dv;
    uint32_t impact_damp_hits;
    uint16_t flags;
} SrBbInput;

enum { SR_BB_CAP_NONE = 0, SR_BB_CAP_OK = 1, SR_BB_CAP_DISABLED = 2, SR_BB_CAP_BUDGET = 3, SR_BB_CAP_IO_ERROR = 4 };

void sr_bb_reset(void);
void sr_bb_configure(unsigned automatic, unsigned manual, unsigned cooldown);
unsigned int sr_bb_record_and_check(const SrBbInput *in);
typedef void (*SrBbObserver)(const char *, const char *, unsigned);
void sr_bb_observe(SrBbObserver observer);
unsigned sr_bb_capture_id(void);
void sr_bb_manual_disabled(void);
void sr_bb_request_manual_export(void);
int sr_bb_poll_export(const WCHAR *anomalies_dir, ULONGLONG now_ms, WCHAR *out_path, unsigned int out_cap);
int sr_bb_export_manual_now(const WCHAR *anomalies_dir, ULONGLONG now_ms, unsigned *out_id, char *out_file,
                            unsigned out_file_cap, int *out_reason);

/* Crash-handler dump (lock-free, writes last up to 200 samples directly to h_file). */
void sr_bb_dump_recent_to_handle(HANDLE h_file);

#endif /* SR_BLACKBOX_H */
