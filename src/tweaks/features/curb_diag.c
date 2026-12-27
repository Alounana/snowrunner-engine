#include "../tweaks_internal.h"
#include "ride_frame.h"

/* No allocation or log calls inside Havok. Only copied values leave the
 * callback. The first response can be nested inside a continuous solve. */
CurbFirst curb_first_orig;
CurbBatch curb_batch_orig;
typedef struct {
    float v[3], spin[3], y, com;
} MotionSample;
typedef struct {
    uintptr_t event, self, peer;
    unsigned start, end, thread, wheel, stage, side, layer, cap, flags, tick, epoch;
    float time, closing, mass, normal[3], point[3], peer_y0, peer_y1;
    MotionSample before, after;
} CurbEvent;
typedef struct {
    uintptr_t body, truck;
    unsigned seq, segment, tick;
    float vy, post, y, com;
} CurbWheel;
enum { CAPACITY = 32 };
static struct {
    CurbEvent rows[CAPACITY];
    unsigned count;
    volatile LONG busy, dropped, order;
    unsigned epoch;
    CurbWheel last[32];
    int announced;
} diag;

void curb_reset(void)
{
    curb_first_orig = NULL;
    curb_batch_orig = NULL;
    memset(&diag, 0, sizeof diag);
}

int curb_requested(void)
{
    return 0;
}

static void sample_motion(uintptr_t b, MotionSample *m)
{
    memcpy(m->v, twk_body_linvel(b), sizeof m->v);
    memcpy(m->spin, (const void *)(b + OFF_BODY_ANGVEL), sizeof m->spin);
    m->y = twk_body_pos(b)[1];
    m->com = sr_rd_f32(b, OFF_BODY_COM + 4);
}

static int begin_event(CurbEvent *r, uintptr_t event, unsigned stage)
{
    if (!g_enabled || !g_log_on || !g_offroad_prof || !ptr_ok(event)) return 0;
    uintptr_t a = sr_rd_ptr(event, 16), b = sr_rd_ptr(event, 24);
    if (!ptr_ok(a) || !ptr_ok(b)) return 0;
    int i = ride_find(a, 32);
    unsigned side = i < 0;
    if (side) i = ride_find(b, 32);
    if (i < 0) return 0;
    r->epoch = __atomic_load_n(&diag.epoch, __ATOMIC_ACQUIRE);
    r->event = event;
    r->stage = stage;
    r->side = side;
    r->self = side ? b : a;
    r->peer = side ? a : b;
    r->wheel = (unsigned)i;
    r->start = (unsigned)InterlockedIncrement(&diag.order);
    r->thread = GetCurrentThreadId();
    r->tick = GetTickCount();
    r->time = sr_rd_f32(event, 0);
    r->closing = sr_rd_f32(event, 4);
    r->flags = sr_rd_u8(event, 59);
    r->cap = sr_rd_u8(event, 58);
    r->layer = sr_rd_u32(r->peer, OFF_BODY_COLL_LAYER) & 31;
    float inv = twk_body_inv_mass(r->self);
    r->mass = inv > 0 ? 1.f / inv : NAN;
    for (unsigned k = 0; k < 3; k++) {
        r->normal[k] = (side ? -1.f : 1.f) * sr_rd_f32(event, 128 + 4 * k);
        r->point[k] = sr_rd_f32(event, 112 + 4 * k);
    }
    r->peer_y0 = twk_body_linvel(r->peer)[1];
    sample_motion(r->self, &r->before);
    return 1;
}

static void end_event(CurbEvent *r)
{
    sample_motion(r->self, &r->after);
    r->peer_y1 = twk_body_linvel(r->peer)[1];
    r->end = (unsigned)InterlockedIncrement(&diag.order);
    if (InterlockedCompareExchange(&diag.busy, 1, 0)) {
        InterlockedIncrement(&diag.dropped);
        return;
    }
    if (r->epoch == __atomic_load_n(&diag.epoch, __ATOMIC_ACQUIRE) && diag.count < CAPACITY)
        diag.rows[diag.count++] = *r;
    else
        InterlockedIncrement(&diag.dropped);
    InterlockedExchange(&diag.busy, 0);
}

static unsigned char curb_first_hook_impl(uintptr_t w, uintptr_t ev, float f, uintptr_t list)
{
    CurbEvent r;
    int active = begin_event(&r, ev, 1);
    unsigned char result = curb_first_orig(w, ev, f, list);
    if (active) end_event(&r);
    return result;
}
TWK_HOOK_WRAP_FASTCALL(unsigned char, curb_first_hook, (uintptr_t w, uintptr_t ev, float f, uintptr_t list),
                       (w, ev, f, list))

static uintptr_t curb_batch_hook_impl(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t ev, uintptr_t e, uintptr_t f,
                                      uintptr_t g, uintptr_t h)
{
    CurbEvent r;
    int active = begin_event(&r, ev, 2);
    uintptr_t result = curb_batch_orig(a, b, c, ev, e, f, g, h);
    if (active) end_event(&r);
    return result;
}
TWK_HOOK_WRAP_FASTCALL(uintptr_t, curb_batch_hook,
                       (uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t ev, uintptr_t e, uintptr_t f, uintptr_t g,
                        uintptr_t h),
                       (a, b, c, ev, e, f, g, h))

static char *curb_id(char *p, uintptr_t id)
{
    return px(px(p, (unsigned)(id >> 32), 8), (unsigned)id, 8);
}
static char *vector3(char *p, const float *v, float scale)
{
    for (unsigned k = 0; k < 3; k++)
        p = ride_number(p, v[k] * scale);
    return p;
}
static char *motion_text(char *p, const MotionSample *v)
{
    p = vector3(p, v->v, 1000);
    p = vector3(p, v->spin, 1000);
    p = ride_number(p, v->y * 1000);
    return ride_number(p, v->com * 1000);
}
static char *row_key(char *p, const CurbWheel *w, unsigned i)
{
    p = pu(ps(p, " seq="), w->seq);
    p = pu(ps(p, " seg="), w->segment);
    p = pu(ps(p, " sim="), w->tick);
    p = curb_id(ps(p, " truck="), w->truck);
    p = pu(ps(p, " wheel="), i);
    return curb_id(ps(p, " self="), w->body);
}

unsigned curb_interval(void)
{
    return __atomic_fetch_add(&diag.epoch, 1u, __ATOMIC_ACQ_REL);
}

void curb_flush(const TruckFrameSnapshot *s, const SuspTraceInfo *tr, unsigned seq, unsigned segment, unsigned sim,
                unsigned epoch, unsigned linked_mask)
{
    if (!g_log_on || !g_offroad_prof) return;
    if (!diag.announced) {
        diag.announced = 1;
        log_line("[CurbDiag] v=1 first+batch armed");
    }
    char line[768], *p;
    unsigned mask = 0;
    for (unsigned k = 0; k < CAPACITY; k++) {
        if (InterlockedCompareExchange(&diag.busy, 1, 0)) {
            InterlockedIncrement(&diag.dropped);
            break;
        }
        if (!diag.count) {
            InterlockedExchange(&diag.busy, 0);
            break;
        }
        CurbEvent r = diag.rows[--diag.count];
        InterlockedExchange(&diag.busy, 0);
        unsigned i = r.wheel;
        int match = r.epoch == epoch && i < tr->ride_count && tr->ride[i].wheel_body == r.self;
        if (match) mask |= 1u << i;
        CurbWheel w = { r.self, s->truck, seq, segment, sim, 0, 0, 0, 0 };
        p = row_key(ps(line, "[CurbTOI]"), &w, i);
        p = pu(ps(p, " match="), match);
        p = curb_id(ps(p, " peer="), r.peer);
        p = curb_id(ps(p, " ev="), r.event);
        p = pu(ps(p, " stage="), r.stage);
        p = pu(ps(p, " enter="), r.start);
        p = pu(ps(p, " exit="), r.end);
        p = pu(ps(p, " tid="), r.thread);
        p = pu(ps(p, " ms="), r.tick);
        p = pu(ps(p, " side="), r.side);
        p = pu(ps(p, " layer="), r.layer);
        p = pu(ps(p, " cap="), r.cap);
        p = pu(ps(p, " flags="), r.flags);
        p = px(ps(p, " time_bits="), sr_rd_u32((uintptr_t)&r.time, 0), 8);
        p = ride_number(ps(p, " s="), r.closing * 1000);
        p = ride_number(ps(p, " grams="), r.mass * 1000);
        p = vector3(ps(p, " n="), r.normal, 10000);
        p = vector3(ps(p, " point="), r.point, 1000);
        p = motion_text(ps(p, " pre="), &r.before);
        p = motion_text(ps(p, " post="), &r.after);
        p = ride_number(ps(p, " peerVy="), r.peer_y0 * 1000);
        p = ride_number(p, r.peer_y1 * 1000);
        p = ride_number(ps(p, " mNs="), r.mass * (r.after.v[1] - r.before.v[1]) * 1000);
        *p = 0;
        log_line(line);
    }
    unsigned lost = (unsigned)InterlockedExchange(&diag.dropped, 0);
    if (lost) {
        p = pu(ps(line, "[CurbGap] seq="), seq);
        p = pu(ps(p, " lostOrBusy="), lost);
        *p = 0;
        log_line(line);
    }
    for (unsigned i = 0; i < tr->ride_count && i < 32; i++) {
        const RideSample *r = &tr->ride[i];
        uintptr_t b = r->wheel_body;
        if (!ptr_ok(b) || ride_find(b, 32) != (int)i) continue;
        CurbWheel *prev = &diag.last[i];
        CurbWheel now = { b,
                          s->truck,
                          seq,
                          segment,
                          sim,
                          r->wheel_vy,
                          twk_body_linvel(b)[1],
                          twk_body_pos(b)[1],
                          sr_rd_f32(b, OFF_BODY_COM + 4) };
        int linked = (linked_mask & (1u << i)) && prev->body == b && prev->truck == s->truck &&
                     prev->segment == segment && prev->seq + 1 == seq && sim > prev->tick && sim - prev->tick <= 25;
        if ((mask & (1u << i)) || (linked && now.vy - prev->vy > 2.f)) {
            p = row_key(ps(line, "[CurbStep]"), &now, i);
            p = pu(ps(p, " linked="), linked);
            p = pu(ps(p, " events="), ride_observed(i));
            p = ride_number(ps(p, " vy="), linked ? prev->vy * 1000 : NAN);
            p = ride_number(p, linked ? prev->post * 1000 : NAN);
            p = ride_number(p, now.vy * 1000);
            p = ride_number(p, now.post * 1000);
            p = ride_number(ps(p, " dy="), linked ? (now.y - prev->y) * 1000 : NAN);
            p = ride_number(p, linked ? (now.com - prev->com) * 1000 : NAN);
            *p = 0;
            log_line(line);
        }
        *prev = now;
    }
}
