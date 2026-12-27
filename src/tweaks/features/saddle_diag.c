#include "../tweaks_internal.h"
#include "ride_frame.h"

/* Single local player. No object pointers from one world step are dereferenced in another. */
uintptr_t saddle_image;
SaddleWorldFn saddle_world_orig;
SaddleExportFn saddle_export_orig;
enum { WHEELS = 16, BAD_ROW = 1, REPEAT = 2, GAP = 4, UNSUPPORTED = 8, FAILED = 16, PARTIAL = 32, CHANGED = 64 };
typedef struct {
    uintptr_t body, mount;
    float x, delta[3], radius;
    float support;
    unsigned points;
} WheelObs;
typedef struct {
    uintptr_t truck, trailer, inst, a, b, base;
    unsigned n, trial, consume;
    int gear, handbrake;
    float step_start;
    float applied;
    float dt, throttle, brake, steer, speed, fwd[3], yaw, pitch_rate, anchor[3];
    WheelObs wheel[WHEELS];
} Target;
typedef struct {
    unsigned flags, mask, batches;
    float j[3], normal[3], limits[3];
    unsigned limit_mask;
    WheelObs wheel[WHEELS];
} Sample;
static struct {
    uintptr_t image;
    Target t;
    Sample sum;
    unsigned seq;
    float world_dt;
} frame;
static volatile LONG busy, lock;
static uintptr_t active;
int saddle_diag_on;

int saddle_requested(void)
{
    saddle_diag_on = 0;
    return saddle_trial_armed();
}

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static int identify(Target *t, uintptr_t image)
{
    uintptr_t inst = t->inst;
    if (!ptr_ok(inst) || !sr_rd_ptr(inst, 0x10) || sr_rd_u8(inst, 0x38) != 1) return 0;
    uintptr_t data = sr_rd_ptr(inst, 0x18), link = sr_rd_ptr(inst, 0x60);
    if (!ptr_ok(data) || !ptr_ok(link) || sr_rd_ptr(link, 0) != inst) return 0;
    t->a = sr_rd_ptr(inst, 0x28);
    t->b = sr_rd_ptr(inst, 0x30);
    if (!ptr_ok(t->a) || !ptr_ok(t->b) || sr_rd_ptr(link, 8) != t->a || sr_rd_ptr(link, 16) != t->b) return 0;
    t->base = sr_rd_ptr(link, 0x38);
    if (!ptr_ok(t->base)) return 0;
    if (sr_rd_ptr(data, 0) == image + 0x23cc6f8) {
        if (*(const uint16_t *)(data + 0x40) != 176 || *(const uint16_t *)(data + 0x42) != 18 || sr_rd_u8(t->base, 176))
            return 0;
        data = sr_rd_ptr(data, 0x18);
    }
    if (!ptr_ok(data) || sr_rd_ptr(data, 0) != image + 0x23daab8 || sr_rd_u8(data, 0x192) != 1) return 0;
    const float *local = (const float *)(data + 0xa0);
    for (unsigned i = 0; i < 3; i++) {
        float v = twk_body_pos(t->b)[i];
        for (unsigned k = 0; k < 3; k++)
            v += local[k] * sr_rd_f32(t->b, OFF_BODY_XFORM_C0 + 16 * k + 4 * i);
        t->anchor[i] = v;
    }
    return 1;
}

static SaddleKey saddle_key(const Target *t, uintptr_t world)
{
    return (SaddleKey){ world, t->truck, t->trailer, t->inst, t->a, t->b, t->base, frame.seq };
}

void saddle_action(const TruckFrameSnapshot *s)
{
    uintptr_t world = __atomic_load_n(&active, __ATOMIC_ACQUIRE);
    if (!world || !s->is_player || s->is_remote || s->is_trailer || !s->has_body ||
        sr_rd_ptr(s->main_body, 0x10) != world)
        return;
    uintptr_t tr = sr_rd_ptr(s->truck, 0x7d8);
    if (!ptr_ok(tr) || sr_rd_ptr(tr, 0x7d0) != s->truck || sr_rd_u32(tr, 0xe14) != 1 || twk_truck_is_remote(tr)) return;
    Target t = { .truck = s->truck,
                 .trailer = tr,
                 .inst = sr_rd_ptr(tr, 0x808),
                 .dt = s->dt,
                 .gear = s->gear,
                 .handbrake = s->handbrake,
                 .throttle = s->throttle,
                 .brake = s->brake,
                 .steer = sr_rd_f32(s->action, OFF_ACT_STEER_IN),
                 .speed = s->v_fwd,
                 .yaw = s->angvel[1] };
    t.step_start = sr_rd_f32(world, 0x2a0);
    memcpy(t.fwd, s->fwd, sizeof t.fwd);
    t.pitch_rate = s->angvel[2] * s->fwd[0] - s->angvel[0] * s->fwd[2];
    unsigned flags = identify(&t, frame.image) ? 0 : UNSUPPORTED;
    if (flags) t.base = 0;
    if (!flags && saddle_trial_enabled()) {
        uintptr_t bodies[17];
        unsigned count = ride_chassis_bodies(s, bodies, 17);
        t.trial = 1;
        for (unsigned i = 0; i < count; i++)
            if (bodies[i] == t.b) t.trial = 2;
    }
    if (!s->n_wheels || s->n_wheels > WHEELS)
        flags |= PARTIAL;
    else
        t.n = (unsigned)s->n_wheels;
    for (unsigned i = 0; i < t.n; i++) {
        uintptr_t model = sr_rd_ptr(s->wheels_beg, 8 * i);
        uintptr_t wheel = ptr_ok(model) ? sr_rd_ptr(model, OFF_WMODEL_WHEEL) : 0;
        uintptr_t body = ptr_ok(wheel) ? sr_rd_ptr(wheel, OFF_WHEEL_WHEEL_BODY) : 0;
        if (!ptr_ok(body)) {
            flags |= PARTIAL;
            continue;
        }
        if (t.trial) {
            for (unsigned k = 0; k < 3; k++)
                t.wheel[i].delta[k] = t.anchor[k] - twk_body_pos(body)[k];
            t.wheel[i].radius = sr_rd_f32(wheel, OFF_WHEEL_RADIUS);
        }
        t.wheel[i].body = body;
        t.wheel[i].mount = sr_rd_ptr(wheel, OFF_WHEEL_CHASSIS_BODY);
        t.wheel[i].x = dot3(twk_body_pos(body), s->fwd) - dot3(s->pos, s->fwd);
    }
    spin_lock_acquire(&lock);
    if (frame.t.truck)
        frame.sum.flags |= REPEAT;
    else {
        if (!flags && t.trial == 2 && saddle_trial_enabled())
            t.applied = saddle_trial_apply(saddle_key(&t, world), s, frame.world_dt, &t.consume);
        frame.t = t;
    }
    frame.sum.flags |= flags;
    spin_lock_release(&lock);
}

/* 3C7290 input, before the original consumes it. Read only the same row stream.
 * Table RVAs are pinned to the scanned image. Unsupported variable records end the sample. */
static void contacts(const Target *t, Sample *out, uintptr_t inst, uintptr_t row, uintptr_t src, unsigned count)
{
    if (!ptr_ok(inst)) {
        out->flags |= PARTIAL;
        return;
    }
    uintptr_t a = sr_rd_ptr(inst, 0x28), b = sr_rd_ptr(inst, 0x30);
    for (unsigned i = 0; i < t->n; i++) {
        uintptr_t self = t->wheel[i].body;
        if (!self || (self != a && self != b)) continue;
        uintptr_t other = self == a ? b : a;
        if (other == t->b || other == t->a) continue;
        for (unsigned k = 0; k < t->n; k++)
            if (other == t->wheel[k].body || other == t->wheel[k].mount) return;
        for (unsigned k = 0; k < count; k++) {
            float j = sr_rd_f32(src, 4 * k), ny = sr_rd_f32(row, 48 * k + 4) * (self == a ? 1.f : -1.f);
            if (!(j >= 0 && j < 1e7f && fabsf(ny) <= 1.01f)) {
                out->flags |= PARTIAL;
                continue;
            }
            if (ny > 0) {
                for (unsigned axis = 0; axis < 3; axis++)
                    out->normal[axis] += j * sr_rd_f32(row, 48 * k + 4 * axis) * (self == a ? 1.f : -1.f);
            }
            out->wheel[i].points++;
            out->wheel[i].support += j * fmaxf(ny, 0);
        }
    }
}

static void scan_rows(const Target *t, Sample *out, uintptr_t src, uintptr_t row, uintptr_t image)
{
    uintptr_t inst = 0, base = 0;
    unsigned stride = 0, slot = 0;
    for (unsigned budget = 0; budget < 65536 && ptr_ok(row) && ptr_ok(src); budget++) {
        unsigned op = sr_rd_u8(row, 0);
        if (!op) return;
        if (op == 1) {
            inst = sr_rd_ptr(row, 16);
            base = sr_rd_ptr(row, 8);
            stride = sr_rd_u8(row, 1);
            slot = 0;
            if (inst == t->inst &&
                (base != t->base || stride != 8 || sr_rd_ptr(inst, 0x28) != t->a || sr_rd_ptr(inst, 0x30) != t->b))
                out->flags |= CHANGED;
            row += 32;
            continue;
        }
        if (op == 2) {
            row += sr_rd_ptr(row, 8);
            continue;
        }
        if (op == 3) {
            slot += sr_rd_u8(row, 4);
            row += 16;
            continue;
        }
        if (op < 5 || op > 0x23 || op == 0x11 || op == 0x13 || op == 0x21) break;
        unsigned bytes = sr_rd_u8(image + 0x2a044d8, op), n = sr_rd_u8(image + 0x2a04508, op);
        if (!bytes || (bytes & 15) || n > 4) break;
        if (inst == t->inst && base == t->base && stride == 8 && slot >= 12 && slot < 15 && n == 1) {
            out->limits[slot - 12] = sr_rd_f32(src, 0);
            out->limit_mask |= 1u << (slot - 12);
        }
        if (inst == t->inst && base == t->base && stride == 8 && slot >= 15 && slot < 18) {
            unsigned k = slot - 15, bit = 1u << k;
            if ((op != 5 && op != 6) || n != 1 || bytes != 48 || !(fabsf(sr_rd_f32(row, k * 4) - 1.f) <= .001f))
                out->flags |= BAD_ROW;
            else {
                float v = sr_rd_f32(src, 0);
                if (!isfinite(v)) out->flags |= BAD_ROW;
                if (out->mask & bit) out->flags |= REPEAT;
                out->mask |= bit;
                out->j[k] = v;
            }
        }
        if (stride >= 32 && base && op >= 0x14 && op <= 0x19) contacts(t, out, inst, row, src, n);
        slot += n;
        src += 4 * n;
        row += bytes;
    }
    out->flags |= BAD_ROW;
}

static uintptr_t saddle_export_hook_impl(uintptr_t info, uintptr_t values, uintptr_t rows, uintptr_t bodies)
{
    uintptr_t world = __atomic_load_n(&active, __ATOMIC_ACQUIRE);
    if (world && info == world + 0x2b0) {
        Target t;
        spin_lock_acquire(&lock);
        t = frame.t;
        spin_lock_release(&lock);
        if (t.truck && ptr_ok(t.base) && ptr_ok(t.inst)) {
            Sample tmp = { 0 };
            scan_rows(&t, &tmp, values, rows, frame.image);
            uintptr_t result = saddle_export_orig(info, values, rows, bodies);
            /* Compare with the actual writes before releasing this batch. */
            if (tmp.mask && tmp.mask != 7) tmp.flags |= GAP;
            for (unsigned i = 0; i < 3; i++)
                if ((tmp.mask & (1u << i)) && sr_rd_f32(t.base, 0x78 + 8 * i) != tmp.j[i]) tmp.flags |= CHANGED;
            spin_lock_acquire(&lock);
            Sample *s = &frame.sum;
            s->batches++;
            if (s->mask & tmp.mask) s->flags |= REPEAT;
            s->flags |= tmp.flags;
            s->mask |= tmp.mask;
            s->limit_mask |= tmp.limit_mask;
            for (unsigned i = 0; i < 3; i++) {
                s->normal[i] += tmp.normal[i];
                if (tmp.limit_mask & (1u << i)) s->limits[i] = tmp.limits[i];
            }
            for (unsigned i = 0; i < 3; i++)
                if (tmp.mask & (1u << i)) s->j[i] = tmp.j[i];
            for (unsigned i = 0; i < t.n; i++) {
                s->wheel[i].support += tmp.wheel[i].support;
                s->wheel[i].points += tmp.wheel[i].points;
            }
            spin_lock_release(&lock);
            return result;
        }
    }
    return saddle_export_orig(info, values, rows, bodies);
}
TWK_HOOK_WRAP_FASTCALL(uintptr_t, saddle_export_hook,
                       (uintptr_t info, uintptr_t values, uintptr_t rows, uintptr_t bodies),
                       (info, values, rows, bodies))

static char *identity(char *p, uintptr_t v)
{
    *p++ = '/';
    p = px(p, (unsigned)(v >> 32), 8);
    return px(p, (unsigned)v, 8);
}

static void trial_report(uintptr_t world, float dt, float mid, float fj, float rj)
{
    Target *t = &frame.t;
    Sample *s = &frame.sum;
    float len = sqrtf(dot3(s->normal, s->normal)), n[3] = { 0 }, height = 0;
    if (len > 0 && rj > 0) {
        for (unsigned i = 0; i < 3; i++)
            n[i] = s->normal[i] / len;
        for (unsigned i = 0; i < t->n; i++) {
            WheelObs *w = &t->wheel[i];
            if (w->x > mid || !s->wheel[i].support) continue;
            if (!(w->radius > .1f && w->radius < 3.f)) {
                height = 0;
                break;
            }
            /* Use only half the nominal radius as clearance allowance. */
            height += (dot3(w->delta, n) + .5f * w->radius) * (s->wheel[i].support / rj);
        }
    }
    unsigned record = SADDLE_SKIP;
    if (s->flags || s->limit_mask != 7)
        record = SADDLE_BAD_SAMPLE;
    else if (!(dot3(s->limits, s->limits) <= 1e-8f))
        record = SADDLE_LIMIT;
    else if (t->trial == 2 && saddle_trial_enabled())
        record = saddle_trial_record(saddle_key(t, world), dt, fj, rj, n, t->fwd, s->j, height);
    if (!saddle_diag_on || !g_log_on) return;
    char line[160], *p = pu(ps(line, "[TRACE][SADDLE_SP] "), frame.seq);
    p = ride_number(p, t->trial);
    p = ride_number(p, height * 1000);
    p = ride_number(p, t->applied * 100);
    p = ride_number(p, record);
    p = ride_number(p, t->consume);
    p = ride_number(p, dt * 1e9f);
    p = ride_number(p, t->dt * 1e9f);
    p = ride_number(p, (t->dt - dt) * 1e9f);
    p = ride_number(p, t->gear);
    p = ride_number(p, t->handbrake);
    *p = 0;
    log_line(line);
}

static void report(uintptr_t world, unsigned failed, float dt)
{
    Target *t = &frame.t;
    Sample *s = &frame.sum;
    static uintptr_t prev_world, prev_inst, prev_truck, prev_trailer, prev_a, prev_b;
    static unsigned generation;
    if (!t->truck) {
        prev_inst = 0;
        return;
    }
    if (!prev_inst || prev_world != world || prev_inst != t->inst || prev_truck != t->truck ||
        prev_trailer != t->trailer || prev_a != t->a || prev_b != t->b)
        ++generation;
    prev_world = world;
    prev_inst = t->inst;
    prev_truck = t->truck;
    prev_trailer = t->trailer;
    prev_a = t->a;
    prev_b = t->b;
    if (failed || !saddle_step_matches(dt, t->dt, t->step_start)) s->flags |= FAILED;
    if (s->mask != 7) s->flags |= GAP;
    float front = -100, rear = 100;
    unsigned seen = 0;
    for (unsigned i = 0; i < t->n; i++) {
        front = fmaxf(front, t->wheel[i].x);
        rear = fminf(rear, t->wheel[i].x);
        if (s->wheel[i].points) seen |= 1u << i;
    }
    float fj = 0, rj = 0;
    for (unsigned i = 0; i < t->n; i++) {
        if (t->wheel[i].x > (front + rear) * .5f)
            fj += s->wheel[i].support;
        else
            rj += s->wheel[i].support;
    }
    if (t->trial) trial_report(world, dt, (front + rear) * .5f, fj, rj);
    if (!saddle_diag_on || !g_log_on) return;
    char line[768], *p = ps(line, "[TRACE][SADDLE] ");
    p = pu(p, frame.seq);
    p = ride_number(p, dt * 1e6f);
    p = ride_number(p, s->flags);
    p = ride_number(p, s->mask);
    p = ride_number(p, s->batches);
    p = identity(p, t->inst);
    p = identity(p, t->a);
    p = identity(p, t->b);
    for (unsigned i = 0; i < 3; i++)
        p = ride_number(p, s->j[i] * 100);
    p = ride_number(p, -dot3(s->j, t->fwd) * 100);
    for (unsigned i = 0; i < 3; i++)
        p = ride_number(p, t->fwd[i] * 10000);
    p = ride_number(p, t->pitch_rate * 10000);
    p = ride_number(p, t->yaw * 10000);
    p = ride_number(p, t->steer * 10000);
    p = ride_number(p, t->speed * 1000);
    p = ride_number(p, t->throttle * 1000);
    p = ride_number(p, t->brake * 1000);
    for (unsigned i = 0; i < 3; i++)
        p = ride_number(p, t->anchor[i] * 1000);
    p = ride_number(p, fj * 100);
    p = ride_number(p, rj * 100);
    p = ride_number(p, seen);
    for (unsigned i = 0; i < t->n; i++)
        p = ride_number(p, s->wheel[i].support * 100);
    *p = 0;
    log_line(line);
    p = ps(line, "[TRACE][SADDLE_AUX] ");
    p = pu(p, frame.seq);
    p = ride_number(p, generation);
    p = identity(p, world);
    p = identity(p, t->truck);
    p = identity(p, t->trailer);
    p = identity(p, t->base);
    p = ride_number(p, s->limit_mask);
    for (unsigned i = 0; i < 3; i++)
        p = ride_number(p, s->limits[i] * 100);
    float norm = sqrtf(dot3(s->normal, s->normal));
    for (unsigned i = 0; i < 3; i++)
        p = ride_number(p, norm > 0 ? s->normal[i] * 10000 / norm : NAN);
    for (unsigned i = 0; i < t->n; i++)
        p = ride_number(p, t->wheel[i].x * 1000);
    *p = 0;
    log_line(line);
}

static uintptr_t saddle_world_hook_impl(uintptr_t world, uintptr_t queue, uintptr_t pool, float dt)
{
    if (InterlockedCompareExchange(&busy, 1, 0) != 0) return saddle_world_orig(world, queue, pool, dt);
    if (!g_enabled || ((!saddle_diag_on || !g_log_on) && !saddle_trial_enabled())) {
        frame.seq++;
        InterlockedExchange(&busy, 0);
        return saddle_world_orig(world, queue, pool, dt);
    }
    frame.world_dt = dt;
    frame.image = saddle_image;
    frame.seq++;
    if (frame.seq == 1 && saddle_diag_on && g_log_on)
        log_line("[SADDLE] MT diagnostic active, waiting for local Saddle");
    memset(&frame.t, 0, sizeof frame.t);
    memset(&frame.sum, 0, sizeof frame.sum);
    __atomic_store_n(&active, world, __ATOMIC_RELEASE);
    uintptr_t rc = saddle_world_orig(world, queue, pool, dt);
    __atomic_store_n(&active, 0, __ATOMIC_RELEASE);
    report(world, (unsigned)rc, dt);
    InterlockedExchange(&busy, 0);
    return rc;
}
TWK_HOOK_WRAP_FASTCALL(uintptr_t, saddle_world_hook, (uintptr_t world, uintptr_t queue, uintptr_t pool, float dt),
                       (world, queue, pool, dt))
