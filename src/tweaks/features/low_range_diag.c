#include "../tweaks_internal.h"

/* Opt-in, local player only. Retain identities as numbers, never dereference them on another step. */
static int enabled;
static volatile LONG busy;
static struct {
    uintptr_t truck;
    ULONGLONG start;
    float m;
    unsigned seq;
    int pending, gear, automatic;
} clock_state;

/* Count even skipped player calls so a gap cannot look like consecutive observations. */
int low_diag_begin(const TruckFrameSnapshot *s, LowDiagFrame *frame)
{
    if (!enabled || !s->is_player || s->is_remote || s->is_trailer || !g_log_on) return 0;
    if (InterlockedCompareExchange(&busy, 1, 0) != 0) return 0;
    int take = 0;
    frame->seq = ++clock_state.seq;
    if ((!frame->control.mode && (s->gear != 1 || s->is_auto)) || s->handbrake || !(s->flags & 1u) ||
        s->brake >= 0.05f || fabsf(s->throttle) <= 0.05f) {
        clock_state.truck = 0;
        clock_state.pending = 0;
    } else {
        float m = s->gear == 1 && !s->is_auto ? sr_rd_f32(s->action, OFF_ACT_LOW_MULT) : 1;
        int changed = clock_state.gear != s->gear || clock_state.automatic != s->is_auto ||
                      s->truck != clock_state.truck || fabsf(m - clock_state.m) > 0.01f;
        frame->count = 0;
        frame->follow = 0;
        if (changed || s->now_ms - clock_state.start >= 100u) {
            clock_state.truck = s->truck;
            clock_state.start = s->now_ms;
            clock_state.m = m;
            clock_state.gear = s->gear;
            clock_state.automatic = s->is_auto;
            clock_state.pending = 1;
            take = 1;
        } else if (clock_state.pending) {
            clock_state.pending = 0;
            frame->follow = 1;
            take = 1;
        }
    }
    InterlockedExchange(&busy, 0);
    return take;
}

static char *identity(char *p, uintptr_t id)
{
    return px(px(p, (unsigned)(id >> 32), 8), (unsigned)id, 8);
}

/* Use the asynchronous engine trace channel. No file I/O in the physics callback. */
void low_diag_emit(const TruckFrameSnapshot *s, const LowDiagFrame *frame, float m, float raw, float base, float speed)
{
    char line[640], *p = ps(line, "[TRACE][LOW_STEP] id=");
    p = pu(p, frame->seq);
    p = pu(ps(p, " follow="), frame->follow);
    p = pu(ps(p, " ms="), (unsigned)s->now_ms);
    p = identity(ps(p, " truck="), s->truck);
    p = pf2(ps(p, " dt_ms="), s->dt * 1000.0f);
    p = pf2(ps(p, " thr="), s->throttle);
    p = pf2(ps(p, " brake="), s->brake);
    p = pu(ps(p, " awd="), s->awd);
    p = pu(ps(p, " lock="), s->difflock);
    p = pf2(ps(p, " input="), sr_rd_f32(s->action, OFF_ACT_LOW_MULT));
    p = pf2(ps(p, " m="), m);
    p = pf2(ps(p, " raw="), raw);
    p = pf2(ps(p, " base="), base);
    p = pf2(ps(p, " slip="), g_low_range_slip);
    p = pf2(ps(p, " v="), speed);
    p = pu(ps(p, " rows="), frame->count);
    const LowControl *c = &frame->control;
    p = pu(ps(p, " mode="), c->mode);
    p = pu(ps(p, " reason="), c->reason);
    p = ps(p, " stage=afterBrake");
    if (c->mode == 4) {
        p = ps(p, " gear=");
        if (s->gear < 0)
            p = ps(p, "R");
        else
            p = pu(p, (unsigned)s->gear);
        p = pu(ps(p, " auto="), s->is_auto);
        p = pf2(ps(p, " W="), c->target);
        p = pf2(ps(p, " start="), c->start);
        p = pf2(ps(p, " upW="), c->up);
        p = pf2(ps(p, " gearCoast="), c->coast);
    } else if (c->mode) {
        p = pf2(ps(p, " W="), c->target);
        p = pf2(ps(p, " driveMedian="), c->feedback);
        p = pf2(ps(p, " f="), c->fraction);
    }
    *p = 0;
    log_line(line);
    for (unsigned i = 0; i < frame->count; ++i) {
        const LowWheelSample *r = &frame->rows[i];
        p = pu(ps(line, "[TRACE][LOW_WHEEL] id="), frame->seq);
        p = pu(ps(p, " slot="), r->slot);
        p = identity(ps(p, " wheel="), r->wheel);
        p = pf2(ps(p, " r="), r->radius);
        p = pf2(ps(p, " mud="), r->mud);
        p = pf2(ps(p, " g="), r->ground);
        p = pf2(ps(p, " gearCap="), r->candidate);
        p = pf2(ps(p, " floor="), r->ground * 1.05f);
        p = pu(ps(p, " raised="), r->cap > r->candidate ? 1u : 0u);
        p = pf2(ps(p, " cap="), r->cap);
        p = pf2(ps(p, " pre="), r->before);
        p = pf2(ps(p, " dw="), r->dw);
        p = pf2(ps(p, " J="), r->impulse);
        p = pf2(ps(p, " post="), r->after);
        if (c->mode && c->drive[r->slot].wheel == r->wheel) {
            if (c->mode == 4) {
                p = pf2(ps(p, " driveW="), c->drive[r->slot].speed);
                p = pf2(ps(p, " f="), c->drive[r->slot].scale);
                p = pf2(ps(p, " extraJ="), c->drive[r->slot].extra);
                p = pf2(ps(p, " sentExtraJ="), c->drive[r->slot].extra_sent);
                p = pu(ps(p, " grounded="), c->drive[r->slot].ground);
            }
            p = pf2(ps(p, " driveJ="), c->drive[r->slot].angular);
            p = pf2(ps(p, " sentJ="), c->drive[r->slot].sent);
            p = pf2(ps(p, " push="), c->drive[r->slot].linear);
            p = pf2(ps(p, " sentPush="), c->drive[r->slot].pushed);
        }
        *p = 0;
        log_line(line);
    }
}
