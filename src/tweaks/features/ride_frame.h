#ifndef TWK_RIDE_FRAME_H
#define TWK_RIDE_FRAME_H

/* Stack-only views. All pointers expire before ride_diagnostics returns. */
typedef struct {
    uintptr_t self, other, point, prop;
    unsigned slot, ordinal;
    float sign, up, forward;
} FramePoint;

typedef struct {
    FramePoint up, block;
    uintptr_t self;
    unsigned slot;
    const float *forward;
} FramePeaks;

typedef struct {
    FramePeaks main, rest;
    unsigned grades;
    float sum_grade;
} FrameScan;

typedef struct {
    float weight, grade;
} FrameGround;

void frame_grade(FrameGround *ground, const float *heading, float sign, float nx, float ny, float nz, float j);
void frame_peak(FramePeaks *peaks, uintptr_t other, uintptr_t cp, uintptr_t prop, unsigned ordinal, float sign);
char *frame_write(char *p, const FrameScan *scan, const SuspTraceInfo *tr, const uintptr_t *bodies, unsigned count,
                  unsigned partial);
char *ride_number(char *p, float x);
#endif
