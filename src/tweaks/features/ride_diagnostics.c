#include "../tweaks_internal.h"
#include "ride_frame.h"
#include "../../sr_core/sr_ice_frame.h"

volatile uintptr_t g_ice_drive_support;
volatile uintptr_t g_ice_probe, g_ice_publish, g_ice_support, g_ice_soil;

/* StActions on the local player only. No solver pointer survives this call.
 * Contact atoms are the surviving manifold, not a history of deleted points.
 * Query the owning internal on either endpoint (193F850 / 1963260). */
enum { INTERNAL_SIZE = 0x50, MAX_LINKS = 128, MAX_POINTS = 128, MAX_BODIES = 8 };

typedef struct {
    unsigned points, loaded, flags;
    float jy, min_d, jx, jz, dynamic_y;
    FramePeaks *peaks;
    const TruckFrameSnapshot *snap;
    uintptr_t body;
    unsigned part;
    const float *heading;
    FrameGround ground;
    uintptr_t release_body;
    float release_j;
    SrIceFrame *ice;
    SrIceWheel *probe;
    SrIceSupport drive_support;
    int mud_query, touching;
} ContactRead;

typedef struct {
    const RideSample *sample;
    float limit, spring;
} WheelRead;

static unsigned short word_at(uintptr_t p, size_t off)
{
    return *(const uint16_t *)(p + off);
}

unsigned ride_chassis_bodies(const TruckFrameSnapshot *s, uintptr_t *bodies, unsigned capacity)
{
    if (!capacity) return 0;
    unsigned count = 0;
    if (ptr_ok(s->main_body)) bodies[count++] = s->main_body;
    if (!ptr_ok(s->chassis)) return count;
    uintptr_t beg = sr_rd_ptr(s->chassis, OFF_CHASSIS_MB_BEG), end = sr_rd_ptr(s->chassis, OFF_CHASSIS_MB_END);
    if (!ptr_ok(beg) || !ptr_ok(end) || end <= beg || ((end - beg) & 7u)) return count;
    for (unsigned i = 0; i < 16 && i < (end - beg) / 8 && count < capacity; ++i) {
        uintptr_t b = sr_rd_ptr(beg, i * 8);
        if (!ptr_ok(b)) continue;
        unsigned j = 0;
        while (j < count && bodies[j] != b)
            ++j;
        if (j == count) bodies[count++] = b;
    }
    return count;
}

/* 1957C30 sends type 0; 1974980 uses 1 from the continuous path and
 * 2 from constraint callbacks. These are phases, not solved event counts. */
unsigned ride_contact_flags(uintptr_t event, uintptr_t other)
{
    unsigned phase = sr_rd_u32(event, 0x20);
    unsigned flags = phase == 0 ? RIDE_TOI_NOTIFY : phase == 1 ? RIDE_TOI_SOLVE_CB : phase == 2 ? RIDE_PSI : 0;
    return flags | (twk_body_inv_mass(other) > 0 ? RIDE_DYNAMIC : RIDE_STATIC);
}

static float dot(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void rotate(uintptr_t body, const float *v, float *out)
{
    const float *x = (const float *)(body + OFF_BODY_XFORM_C0);
    for (int i = 0; i < 3; i++)
        out[i] = v[0] * x[i] + v[1] * x[4 + i] + v[2] * x[8 + i];
}

float ride_margin(uintptr_t wheel, uintptr_t mount, uintptr_t c, float *hi)
{
    *hi = NAN;
    if (!ptr_ok(c) || !ptr_ok(wheel) || !ptr_ok(mount)) return NAN;
    if (word_at(c, 0x20) != 2 || word_at(c, 0xb0) != 9 || sr_rd_u8(c, 0xb2) != 0 || word_at(c, 0xc0) != 8 ||
        sr_rd_u8(c, 0xc2) != 0)
        return NAN;
    float a[3], b[3], axis[3];
    rotate(wheel, (const float *)(c + OFF_CON_PIVOT_A), a);
    rotate(mount, (const float *)(c + OFF_CON_ATT), b);
    rotate(mount, (const float *)(c + OFF_CON_AXIS), axis);
    const float *pa = twk_body_pos(wheel), *pb = twk_body_pos(mount);
    for (int i = 0; i < 3; i++)
        a[i] = (pa[i] - pb[i]) + (a[i] - b[i]);
    float x = dot(a, axis);
    float min = sr_rd_f32(c, OFF_CON_SMIN), max = sr_rd_f32(c, OFF_CON_SMAX);
    if (!(fabsf(dot(axis, axis) - 1) < .02f && fabsf(x) < 50 && min <= max && min >= -10 && max <= 10)) return NAN;
    *hi = max - x;
    return x - min;
}

/* 1962D00 assigns runtime, size and owner arena. 187200 returns 6 results
 * in 48 bytes. 39C5D0 emits 0x0801 (stride 8); +4 is the residual. */
static void runtime_read(WheelRead *w, uintptr_t e)
{
    uintptr_t owner = sr_rd_ptr(e, 8 + 8 * sr_rd_u8(e, 0x30));
    uintptr_t start = sr_rd_ptr(owner, 0x118), result = sr_rd_ptr(e, 0x38);
    int size = sr_rd_i32(owner, 0x120);
    if (!ptr_ok(start) || !ptr_ok(result) || size < 48 || size > 1048576 || word_at(e, 0x40) != 48 || result < start ||
        result - start > (uintptr_t)(size - 48))
        return;
    float limit = sr_rd_f32(result, 0), spring = sr_rd_f32(result, 8);
    if (isfinite(limit) && isfinite(spring)) {
        w->limit = limit;
        w->spring = spring;
    }
}

/* 1973FF0 / 19742C0: properties begin after capacity, not live count.
 * Drop new (unsettled) or disabled points from the projected sum. */
static void contact_read(ContactRead *out, uintptr_t atom, float sign, uintptr_t other)
{
    unsigned n = word_at(atom, 4), cap = word_at(atom, 6), stride = sr_rd_u8(atom, 10);
    if (n > cap || cap > MAX_POINTS || stride < 32 || (stride & 3) || 48 + cap * (32 + stride) > word_at(atom, 2) ||
        n + out->points > MAX_POINTS) {
        out->flags |= RIDE_PARTIAL;
        return;
    }
    if (out->drive_support) {
        if (!n || (sr_rd_u32(other, OFF_BODY_COLL_LAYER) & 31) != 5 || !out->drive_support(other)) return;
        out->points += n;
        for (unsigned i = 0; i < n; ++i) {
            uintptr_t cp = atom + 48 + 32 * i, prop = atom + 48 + 32 * cap + stride * i;
            float gap = sr_rd_f32(cp, 28), up = sign * sr_rd_f32(cp, 20), j = sr_rd_f32(prop, 0);
            if (!(sr_rd_u8(prop, 19) & 9) && gap > -.2f && gap <= .03f && up >= .7f && up <= 1.01f && j > 0 && j < 1e7f)
                out->jy += up * j;
        }
        return;
    }
    /* Accept overlap or a solved, supporting contact within the ice margin. */
    if (out->ice) {
        SrIceFrame *f = out->ice;
        unsigned layer = sr_rd_u32(other, OFF_BODY_COLL_LAYER) & 31;
        if (f->active && (layer == 5 || layer == 6)) {
            for (unsigned i = 0; i < n; ++i) {
                uintptr_t cp = atom + 48 + 32 * i, prop = atom + 48 + 32 * cap + stride * i;
                float gap = sr_rd_f32(cp, 28), up = sign * sr_rd_f32(cp, 20), j = sr_rd_f32(prop, 0);
                if ((sr_rd_u8(prop, 19) & 9) ||
                    !(gap > -.3f && gap <= .03f && j > 0 && j < 1e7f && fabsf(up) <= 1.01f) || (layer == 5 && up < .7f))
                    continue;
                unsigned k = 0;
                while (k < 64 && k < f->used && f->pressure[k].body != other)
                    ++k;
                if (k == 64) {
                    f->active = 2;
                    break;
                }
                if (k == f->used) ++f->used;
                if (j <= f->pressure[k].j) continue;
                f->pressure[k].body = other;
                f->pressure[k].part = out->part;
                f->pressure[k].layer = layer;
                f->pressure[k].j = j;
                memcpy(f->pressure[k].point, (const void *)cp, 12);
            }
        }
        if (f->active && out->part == 32) return;
        if (out->probe && n) {
            SrIceWheel *w = out->probe;
            unsigned group = layer == 5 ? 0 : layer == 6 ? 2 : 4;
            w->layers |= 1u << layer;
            uintptr_t props = sr_rd_ptr(other, OFF_BODY_PROPS_PTR);
            unsigned count = sr_rd_u32(other, OFF_BODY_PROPS_CNT);
            if (count > 64 || (count && !ptr_ok(props))) {
                group = 6;
            } else {
                for (unsigned i = 0; i < count; i++)
                    if (sr_rd_u32(props, 16 * i) == 119) {
                        w->prop119 |= 1u << layer;
                        ++group;
                        break;
                    }
            }
            for (unsigned i = 0; i < n; i++) {
                uintptr_t cp = atom + 48 + 32 * i, prop = atom + 48 + 32 * cap + stride * i;
                float j = sr_rd_f32(prop, 0), up = sign * sr_rd_f32(cp, 20);
                float along = sign * dot((const float *)(cp + 16), out->heading);
                if ((sr_rd_u8(prop, 19) & 9) || !(j >= 0 && j < 1e7f && fabsf(up) <= 1.01f && fabsf(along) <= 1.01f)) {
                    ++w->skipped;
                    continue;
                }
                /* One supporting contact per wheel. Ignore intact layer 5,
                 * speculative gaps, lateral hits and unsupported spin. */
                if (layer != 5 && up >= .7f && up * j > w->rut_load) {
                    float gap = sr_rd_f32(cp, 28);
                    if (gap > -.3f && gap <= .03f) {
                        w->rut_load = up * j;
                        w->rut_x = sr_rd_f32(cp, 0);
                        w->rut_z = sr_rd_f32(cp, 8);
                    }
                }
                ++w->solved;
                w->forward[group] += along * j;
                w->up[group] += up * j;
            }
        }
        if (layer != 5) return;
        SrIceTouch *touch = NULL;
        for (unsigned i = 0; i < n; ++i) {
            uintptr_t cp = atom + 48 + 32 * i, prop = atom + 48 + 32 * cap + stride * i;
            float gap = sr_rd_f32(cp, 28);
            unsigned flags = sr_rd_u8(prop, 19);
            float up = sign * sr_rd_f32(cp, 20), j = sr_rd_f32(prop, 0);
            if (!sr_ice_touch_valid(flags, gap, up, j)) continue;
            int loaded = !(flags & 1) && up >= .7f && up <= 1.01f && j > 0 && j < 1e7f;
            if (!touch) {
                if (f->count >= 64) {
                    f->invalid = 1;
                    return;
                }
                touch = &f->touches[f->count++];
            }
            if (f->drag_limit > 0 && !(flags & 9) && gap > -.2f && j > 0 && j < 1e7f && fabsf(up) <= 1.01f) {
                float along = sign * dot((const float *)(cp + 16), out->heading);
                if (fabsf(along) <= 1.01f) touch->normal_jf += along * j;
            }
            if (touch->body && (!loaded || -gap <= touch->depth)) continue;
            touch->depth = loaded && gap < 0 ? -gap : 0;
            touch->load = loaded ? up * j : 0;
            touch->body = other;
            touch->wheel = out->part;
            touch->wheel_body = out->body;
            memcpy(touch->point, (const void *)cp, sizeof touch->point);
        }
        return;
    }
    if (out->mud_query) {
        if (!n || !terrain_is_heightfield(other)) return;
        for (unsigned i = 0; i < n; ++i) {
            uintptr_t cp = atom + 48 + 32 * i, prop = atom + 48 + 32 * cap + stride * i;
            float distance = sr_rd_f32(cp, 28);
            if (!(sr_rd_u8(prop, 19) & 8) && distance <= .002f && distance > -100) {
                out->touching = 1;
                break;
            }
        }
        return;
    }
    int dynamic = twk_body_inv_mass(other) > 0;
    int terrain = out->heading && n && !dynamic && terrain_is_heightfield(other);
    for (unsigned i = 0; i < n; i++) {
        uintptr_t cp = atom + 48 + 32 * i, prop = atom + 48 + 32 * cap + stride * i;
        unsigned flags = sr_rd_u8(prop, 19);
        if (flags & 1) out->flags |= RIDE_NEW;
        if (flags & 8) out->flags |= RIDE_DISABLED;
        if (out->snap && g_event_log && g_offroad_prof && (dynamic || !terrain_is_heightfield(other)))
            impact_trace_contact(out->snap, out->part, out->body, other, cp, prop, sign);
        if ((flags & 9) != 0) continue;
        float ny = sr_rd_f32(cp, 20), d = sr_rd_f32(cp, 28), j = sr_rd_f32(prop, 0);
        float nx = sr_rd_f32(cp, 16), nz = sr_rd_f32(cp, 24);
        if (!(fabsf(nx) <= 1.01f && fabsf(nz) <= 1.01f && fabsf(ny) <= 1.01f && fabsf(d) < 100 && j >= 0 && j < 1e7f)) {
            out->flags |= RIDE_PARTIAL;
            continue;
        }
        if (!sr_rd_u8(prop, 18)) out->flags |= RIDE_UNCAPPED;
        if (!out->points || d < out->min_d) out->min_d = d;
        out->points++;
        out->loaded += j > 0;
        /* Settled fixed ground only. A positive post-solve point speed
         * along the outward normal means separation, including pitch. */
        if (out->release_body && j > 0 && !dynamic && sr_rd_f32(other, OFF_BODY_INV_MASS) == 0 && sign * ny > .90f &&
            fabsf(nx * nx + ny * ny + nz * nz - 1) < .02f && d >= -.04f && d <= .005f &&
            terrain_is_heightfield(other)) {
            uintptr_t body = out->release_body;
            const float *lv = (const float *)(body + OFF_BODY_LINVEL), *av = (const float *)(body + OFF_BODY_ANGVEL);
            const float *com = (const float *)(body + OFF_BODY_COM), *point = (const float *)cp;
            float vn = 0;
            for (int k = 0; k < 3; k++) {
                int a = (k + 1) % 3, b = (k + 2) % 3;
                vn += sign * point[4 + k] * (lv[k] + av[a] * (point[b] - com[b]) - av[b] * (point[a] - com[a]));
            }
            if (vn > .12f && vn < 30) out->release_j += sign * ny * j * level_smoothstep(vn, .12f, .65f);
        }
        out->jy += sign * ny * j;
        out->jx += sign * nx * j;
        out->jz += sign * nz * j;
        if (dynamic) out->dynamic_y += sign * ny * j;
        if (out->peaks && j > 0) frame_peak(out->peaks, other, cp, prop, out->points, sign);
        if (terrain) frame_grade(&out->ground, out->heading, sign, nx, ny, nz, j);
    }
}

static int read_link(uintptr_t body, uintptr_t e, uintptr_t inst, int slave, ContactRead *out, WheelRead *w)
{
    if (!ptr_ok(e) || !ptr_ok(inst) || sr_rd_ptr(e, 0) != inst || sr_rd_ptr(inst, 0x60) != e) return 0;
    uintptr_t a = sr_rd_ptr(e, 8), b = sr_rd_ptr(e, 16);
    unsigned owner = sr_rd_u8(e, 0x30);
    if (!ptr_ok(a) || !ptr_ok(b) || owner > 1 || ((owner ^ slave) ? b : a) != body || sr_rd_ptr(inst, 0x28) != a ||
        sr_rd_ptr(inst, 0x30) != b)
        return 0;
    uintptr_t atom = sr_rd_ptr(e, 0x18);
    if (!ptr_ok(atom)) return 0;
    if (w && a == body && b == w->sample->mount && sr_rd_ptr(inst, 0x18) == w->sample->constraint &&
        atom == w->sample->constraint + 0x20)
        runtime_read(w, e);
    /* Follow only the modifier chain, never an arbitrary constraint payload. */
    for (unsigned h = 0; h < 8; h++) {
        unsigned type = word_at(atom, 0);
        if (type == 30) {
            contact_read(out, atom, a == body ? 1.f : -1.f, a == body ? b : a);
            return 1;
        }
        if (type < 31) return 1;
        if (type > 37) return 0;
        atom = sr_rd_ptr(atom, 0x18);
        if (!ptr_ok(atom)) return 0;
    }
    return 0;
}

static void inspect_body(uintptr_t body, ContactRead *out, WheelRead *w)
{
    unsigned masters = word_at(body, OFF_BODY_CONSTR_CNT), slaves = sr_rd_u32(body, OFF_BODY_SLAVE_CNT);
    uintptr_t m = sr_rd_ptr(body, OFF_BODY_CONSTR_PTR), s = sr_rd_ptr(body, OFF_BODY_SLAVES);
    if (masters > MAX_LINKS || slaves > MAX_LINKS - masters || (masters && !ptr_ok(m)) || (slaves && !ptr_ok(s))) {
        out->flags |= RIDE_PARTIAL;
        return;
    }
    for (unsigned i = 0; i < masters; i++) {
        uintptr_t e = m + i * INTERNAL_SIZE;
        if (!read_link(body, e, sr_rd_ptr(e, 0), 0, out, w)) out->flags |= RIDE_PARTIAL;
    }
    for (unsigned i = 0; i < slaves; i++) {
        uintptr_t inst = sr_rd_ptr(s, 8 * i);
        if (!ptr_ok(inst) || !read_link(body, sr_rd_ptr(inst, 0x60), inst, 1, out, w)) out->flags |= RIDE_PARTIAL;
    }
}

/* Player coverage is independent of profiling, trace sampling and log loss. */
void ride_ice_sample(const TruckFrameSnapshot *s)
{
    uintptr_t publish = __atomic_load_n(&g_ice_publish, __ATOMIC_ACQUIRE);
    if (!publish || !s->is_player || s->is_remote || s->is_trailer || !s->has_body || !s->n_wheels) return;
    SrIceFrame f = { .truck = s->truck,
                     .chassis = s->main_body,
                     .x = s->pos[0],
                     .z = s->pos[2],
                     .fx = s->fwd[0],
                     .fz = s->fwd[2],
                     .speed = s->v_fwd };
    SrIceWheel wheels[32];
    uintptr_t probe = __atomic_load_n(&g_ice_probe, __ATOMIC_ACQUIRE);
    if (probe && s->n_wheels <= 32 && ((SrIceProbe)probe)(0, 0, NULL, 0, 0)) {
        f.active = ((SrIceProbe)probe)(0, 0, NULL, 56, 0);
        f.wheels = wheels;
        f.throttle = s->throttle;
        f.brake = s->brake;
        memcpy(f.fwd, s->fwd, sizeof f.fwd);
        f.wheel_count = (unsigned)s->n_wheels;
    }
    float norm = sqrtf(f.fx * f.fx + f.fz * f.fz);
    if (!(norm > .8f && norm < 1.1f)) return;
    f.fx /= norm;
    f.fz /= norm;
    f.drag_limit = ice_drag_limit(s);
    for (unsigned i = 0; i < s->n_wheels; ++i) {
        uintptr_t model = sr_rd_ptr(s->wheels_beg, 8 * i);
        if (!ptr_ok(model)) return;
        uintptr_t wheel = sr_rd_ptr(model, OFF_WMODEL_WHEEL);
        if (!ptr_ok(wheel)) return;
        uintptr_t body = sr_rd_ptr(wheel, OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(body)) return;
        const float *pos = twk_body_pos(body);
        float dx = pos[0] - f.x, dz = pos[2] - f.z;
        float along = dx * f.fx + dz * f.fz, lateral = dx * f.fz - dz * f.fx;
        if (!(fabsf(along) < 30 && fabsf(lateral) < 6)) return;
        if (s->n_wheels <= 32) {
            f.centers[i][0] = pos[0];
            f.centers[i][1] = pos[2];
            f.wheel_y[i] = pos[1];
            ++f.center_count;
        }
        f.rear = fminf(f.rear, along);
        f.front = fmaxf(f.front, along);
        f.width = fmaxf(f.width, fabsf(lateral));
        ContactRead c = { .ice = &f, .part = i, .body = body, .heading = s->fwd };
        if (f.wheels) {
            c.probe = &wheels[i];
            *c.probe = (SrIceWheel){ .body = body,
                                     .grounded = sr_rd_u8(wheel, OFF_WHEEL_GROUNDED),
                                     .share = sr_rd_f32(wheel, OFF_WHEEL_TORQUE),
                                     .omega = sr_rd_f32(wheel, OFF_WHEEL_ANGVEL) };
        }
        inspect_body(body, &c, NULL);
        if (c.flags & RIDE_PARTIAL) f.invalid = 1;
    }
    if (f.active && ptr_ok(s->main_body)) {
        ContactRead chassis = { .ice = &f, .part = 32, .body = s->main_body, .heading = s->fwd };
        inspect_body(s->main_body, &chassis, NULL);
        if (chassis.flags & RIDE_PARTIAL) f.active = 2;
    }
    float refund = ((SrIcePublish)publish)(&f);
    if (refund > 0 && refund <= f.drag_limit && !f.invalid)
        ice_drag_return(s->main_body, f.fx, f.fz, copysignf(refund, f.speed));
}

/* Read only the live manifold of this local wheel. Unknown layouts fall
 * back to the game, never persist a contact across steps or vehicles. */
float ride_ice_support_load(uintptr_t body)
{
    uintptr_t fn = __atomic_load_n(&g_ice_drive_support, __ATOMIC_ACQUIRE);
    if (!fn || !ptr_ok(body)) return 0;
    ContactRead c = { .drive_support = (SrIceSupport)fn };
    inspect_body(body, &c, NULL);
    return (c.flags & RIDE_PARTIAL) ? 0 : c.jy;
}

static int mud_contact_block_hook_impl(uintptr_t body)
{
    if (!g_enabled || !g_on[G_MUD_CONTACT] || twk_offroad_baseline_active() || !g_terrain_base || !ptr_ok(body) ||
        !offroad_prof_is_player_wheel(body))
        return 0;
    ContactRead c = { .mud_query = 1 };
    inspect_body(body, &c, NULL);
    return !(c.flags & RIDE_PARTIAL) && !c.touching;
}

TWK_HOOK_WRAP_FASTCALL(int, mud_contact_block_hook, (uintptr_t body), (body))

float ride_main_support(uintptr_t body)
{
    ContactRead c = { .release_body = g_impact_frame_release ? body : 0 };
    if (!ptr_ok(body)) return 0;
    inspect_body(body, &c, NULL);
    return (c.flags & RIDE_PARTIAL) || !c.loaded ? 0 : fmaxf(c.release_body ? minf_s(c.jy, c.release_j) : c.jy, 0);
}

static char *contacts(char *p, const ContactRead *c)
{
    p = ride_number(p, (float)c->points);
    p = ride_number(p, (float)c->loaded);
    p = ride_number(p, (c->flags & RIDE_PARTIAL) ? NAN : c->jy * 100);
    return ride_number(p, c->points ? c->min_d * 1000 : NAN);
}

static float along(const ContactRead *c, const float *fwd)
{
    float len = sqrtf(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    if ((c->flags & RIDE_PARTIAL) || !(len > .001f)) return NAN;
    return (c->jx * fwd[0] + c->jz * fwd[2]) / len;
}

char *ride_diagnostics(char *p, const TruckFrameSnapshot *s, const SuspTraceInfo *tr, RideLinks links)
{
    *p++ = ',';
    if (s->now_ms > UINT32_MAX) {
        p = pu(p, (unsigned)(s->now_ms / 1000000000ULL));
        p = pud(p, (unsigned)(s->now_ms % 1000000000ULL), 9);
    } else {
        p = pu(p, (unsigned)s->now_ms);
    }
    *p++ = ',';
    FrameScan scan = { 0 };
    if (!tr->ride_count || !ptr_ok(s->main_body)) {
        *p++ = ',';
        return frame_write(p, &scan, tr, NULL, 0, 3);
    }
    uintptr_t bodies[MAX_BODIES];
    unsigned count = ride_chassis_bodies(s, bodies, MAX_BODIES);
    ContactRead main = { .peaks = &scan.main }, rest = { .peaks = &scan.rest };
    for (unsigned i = 0; i < count; i++) {
        ContactRead *group = i ? &rest : &main;
        group->peaks->slot = i;
        group->peaks->self = bodies[i];
        group->peaks->forward = s->fwd;
        group->snap = s;
        group->body = bodies[i];
        group->part = 32 + i;
        inspect_body(bodies[i], group, NULL);
    }
    p = pu(p, tr->ride_count);
    p = ride_number(p, (float)count);
    p = ride_number(p, 1000 * dot(s->angvel, (const float *)(s->main_body + OFF_BODY_XFORM_C2)));
    p = ride_number(p, 1000 * dot(s->angvel, s->fwd));
    p = ride_number(p, tr->ride_pre_vy * 1000);
    p = ride_number(p, tr->ride_post_vy * 1000);
    p = contacts(p, &main);
    p = contacts(p, &rest);
    p = ride_number(p, (float)(main.flags | rest.flags | (ride_observed(32) & 4095)));
    p = ride_number(p, along(&main, s->fwd) * 100);
    p = ride_number(p, along(&rest, s->fwd) * 100);
    p = ride_number(p, tr->flow_rise * 1000);
    p = ride_number(p, tr->flow_trim * 100000);
    p = ride_number(p, tr->flow_measured * 100000);
    p = ride_number(p, tr->body_trim * 100000);
    p = ride_number(p, tr->body_measured * 100000);
    *p++ = ',';
    unsigned wheel_partial = 0;
    int first = 1;
    for (unsigned i = 0; i < 32; i++) {
        const RideSample *r = &tr->ride[i];
        if (!ptr_ok(r->wheel_body) || !ptr_ok(r->mount) || !ptr_ok(r->constraint) || !(r->u >= 0 && r->u <= 1))
            continue;
        WheelRead w = { r, NAN, NAN };
        ContactRead c = { .heading = s->fwd, .snap = s, .body = r->wheel_body, .part = i };
        float lo, hi;
        lo = ride_margin(r->wheel_body, r->mount, r->constraint, &hi);
        inspect_body(r->wheel_body, &c, &w);
        wheel_partial |= c.flags & RIDE_PARTIAL;
        if (!(c.flags & RIDE_PARTIAL) && c.ground.weight > 0 && isfinite(c.ground.grade)) {
            scan.sum_grade += c.ground.grade;
            scan.grades++;
        }
        unsigned slot = 0;
        while (slot < count && bodies[slot] != r->mount)
            slot++;
        if (!first) *p++ = '|';
        first = 0;
        p = pu(p, i);
        p = ride_number(p, (float)r->skip);
        p = ride_number(p, slot < count ? (float)slot : NAN);
        p = ride_number(p, r->clearance * 1000);
        p = ride_number(p, r->wheel_vy * 1000);
        p = ride_number(p, lo * 1000);
        p = ride_number(p, hi * 1000);
        p = ride_number(p, sr_rd_f32(r->constraint, OFF_CON_K) * 1000000);
        p = ride_number(p, sr_rd_f32(r->constraint, OFF_CON_D) * 1000000);
        p = ride_number(p, w.limit * 100);
        p = ride_number(p, w.spring * 100);
        p = contacts(p, &c);
        p = ride_number(p, (float)(c.flags | ((links.linked & (1u << i)) ? ride_observed(i) : 0)));
        p = ride_number(p, along(&c, s->fwd) * 100);
        p = ride_number(p, (c.flags & RIDE_PARTIAL) ? NAN : c.dynamic_y * 100);
        p = ride_number(p, r->measured ? r->stop_j * 1000 : NAN);
        p = ride_number(p, r->measured ? r->brake_j * 1000 : NAN);
        p = ride_number(p, r->measured ? r->post_comp * 1000 : NAN);
        p = ride_number(p, (float)r->geom_changed);
        p = ride_number(p, r->measured ? r->fast_j * 1000 : NAN);
        p = ride_number(p, (float)(r->geom_state | tr->front_state));
        if (r->geom_changed) {
            p = ride_number(p, r->raw_smax * 1000000);
            p = ride_number(p, r->stock_smax * 1000000);
            p = ride_number(p, r->wrote_smax * 1000000);
        }
    }
    unsigned partial = !!(main.flags & RIDE_PARTIAL) | (!!(rest.flags & RIDE_PARTIAL) << 1);
    if (!wheel_partial && !partial && count && g_event_log && g_offroad_prof) impact_trace_finish(s);
    return frame_write(p, &scan, tr, bodies, count, partial);
}
