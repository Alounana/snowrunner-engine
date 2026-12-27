#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef struct {
    char session[64];
    char engine_path[260];
    char engine_identity[96];
    ULONGLONG last_ok_ms;
    unsigned observed_count;
    int duplicate_rejected;
    int incomplete;
    int history_protected;
    int log_limit_hit;
    int incident_days;
} SrConflictSnapshot;

void sr_conflicts_start(const WCHAR *bin);
void sr_conflicts_poll(ULONGLONG now);
void sr_conflicts_event(const char *event, const char *detail, unsigned value);
void sr_conflicts_snapshot(SrConflictSnapshot *out);
