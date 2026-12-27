#include "../tweaks_internal.h"
#include "ride_frame.h"

/* Addresses are session-local correlation keys only. No borrowed object
 * survives this callback. All three channels use the offroad monotonic clock. */
volatile uintptr_t g_diag_damage_class;
volatile uintptr_t g_ice_contact_cb;

static char *identity(char *p, uintptr_t v)
{
    return px(px(p, (unsigned)(v >> 32), 8), (unsigned)v, 8);
}

static char *stamp(char *p, uint64_t ms)
{
    return twk_pu64_bounded(p, p + 22, ms);
}

typedef struct {
    uintptr_t self, other;
    uint64_t last;
    float peak;
    unsigned skipped;
} ContactGate;

/* Only called by the existing player settlement scan. Keep the first point,
 * rising peaks and periodic samples during a sustained push. */
static ContactGate g_gates[256];
static LONG g_gate_lock;
static int take_contact(uintptr_t self, uintptr_t other, uint64_t ms, float j, unsigned *skipped)
{
    ContactGate *g = &g_gates[((self >> 5) ^ (other >> 6) ^ (other >> 14)) & 255];
    if (InterlockedCompareExchange(&g_gate_lock, 1, 0)) return 0;
    int same = g->self == self && g->other == other;
    int take = !same || ms - g->last >= 48 || j > g->peak * 1.4f + 1;
    if (take) {
        *skipped = same ? g->skipped : 0;
        *g = (ContactGate){ self, other, ms, j, 0 };
    } else
        g->skipped++;
    InterlockedExchange(&g_gate_lock, 0);
    return take;
}

/* Track loss of contact only through complete scans. Never poll a saved
 * Havok pointer: the body may be freed when the visual sinks. */
typedef struct {
    uintptr_t truck, body;
    uint64_t last, reported;
    float origin[3], hit[3];
    unsigned layer, active, away;
} SceneTrack;
static SceneTrack tracks[32];
static LONG track_lock;

static void state_line(const TruckFrameSnapshot *s, SceneTrack *r, const char *state, uintptr_t live)
{
    char line[512], *p = stamp(ps(line, "[SceneState] t_ms="), s->now_ms);
    p = identity(ps(p, " truck="), s->truck);
    p = identity(ps(p, " body="), r->body);
    p = ps(ps(p, " state="), state);
    p = pu(ps(p, " layer="), r->layer);
    p = stamp(ps(p, " last="), r->last);
    p = ps(p, " origin_mm=");
    for (int k = 0; k < 3; k++)
        p = ride_number(p, 1000 * r->origin[k]);
    p = ps(p, " truck_mm=");
    for (int k = 0; k < 3; k++)
        p = ride_number(p, 1000 * twk_body_pos(s->main_body)[k]);
    p = pf2(ps(p, " vf="), s->v_fwd);
    if (live) {
        p = ps(p, " axes_y=");
        for (unsigned k = 0; k < 3; k++)
            p = ride_number(p, 1000 * sr_rd_f32(live, OFF_BODY_XFORM_C0 + 16 * k + 4));
        p = ps(p, " vel_mm=");
        for (int k = 0; k < 3; k++)
            p = ride_number(p, 1000 * twk_body_linvel(live)[k]);
        p = pu(ps(p, " motion="), sr_rd_u8(live, OFF_BODY_MOTION_TYPE));
    }
    *p = 0;
    log_line(line);
}

static void mark_body(const TruckFrameSnapshot *s, uintptr_t body, const float *cp)
{
    if (InterlockedCompareExchange(&track_lock, 1, 0)) return;
    SceneTrack *r = tracks;
    for (unsigned i = 0; i < 32; i++) {
        SceneTrack *v = &tracks[i];
        if (v->body == body && v->truck == s->truck) {
            r = v;
            break;
        }
        if (v->last < r->last) r = v;
    }
    unsigned layer = sr_rd_u32(body, OFF_BODY_COLL_LAYER) & 31;
    const char *state = "live";
    if (r->body != body || r->truck != s->truck || s->now_ms - r->last > 60000) {
        *r = (SceneTrack){ .truck = s->truck, .body = body };
        state = "first";
    } else if (!r->active)
        state = "again";
    else if (layer != r->layer)
        state = "layer";
    int report = !r->active || layer != r->layer || s->now_ms - r->reported >= 80;
    r->last = s->now_ms;
    r->active = 1;
    r->away = 0;
    r->layer = layer;
    for (int i = 0; i < 3; i++) {
        r->origin[i] = twk_body_pos(body)[i];
        r->hit[i] = cp[i];
    }
    if (report) {
        r->reported = s->now_ms;
        state_line(s, r, state, body);
    }
    InterlockedExchange(&track_lock, 0);
}

void impact_trace_finish(const TruckFrameSnapshot *s)
{
    if (InterlockedCompareExchange(&track_lock, 1, 0)) return;
    const float *pos = twk_body_pos(s->main_body);
    for (unsigned i = 0; i < 32; i++) {
        SceneTrack *r = &tracks[i];
        if (!r->body || r->truck != s->truck) continue;
        uint64_t gap = s->now_ms - r->last;
        if (gap > 60000) {
            r->body = 0;
            continue;
        }
        if (r->active && gap >= 64) {
            r->active = 0;
            state_line(s, r, "gap", 0);
        }
        if (r->active) continue;
        float x = pos[0] - r->hit[0], z = pos[2] - r->hit[2], d = x * x + z * z;
        if (d > 36) r->away = 1;
        if (r->away && d < 9 && fabsf(pos[1] - r->hit[1]) < 4) {
            state_line(s, r, "revisit", 0);
            r->away = 0;
        }
    }
    InterlockedExchange(&track_lock, 0);
}

void impact_trace_touch(uintptr_t self, uintptr_t other, const float *cp, int wheel)
{
    if (!g_event_log) return;
    unsigned layer = sr_rd_u32(other, OFF_BODY_COLL_LAYER) & 31;
    if (layer != 5 && layer != 6 && terrain_is_heightfield(other)) return;
    static ContactGate events[128];
    ContactGate *g = &events[((self >> 5) ^ (other >> 6)) & 127];
    uint64_t ms = GetTickCount64();
    if (InterlockedCompareExchange(&g_gate_lock, 1, 0)) return;
    int emit = g->self != self || g->other != other || ms - g->last >= 80;
    if (emit) *g = (ContactGate){ .self = self, .other = other, .last = ms };
    InterlockedExchange(&g_gate_lock, 0);
    if (!emit) return;
    char line[384], *p = stamp(ps(line, "[SceneTouch] t_ms="), ms);
    p = identity(ps(p, " self="), self);
    p = identity(ps(p, " body="), other);
    p = pu(ps(p, " wheel="), wheel);
    p = pu(ps(p, " layer="), layer);
    p = ps(p, " world_mm=");
    for (int k = 0; k < 3; k++)
        p = ride_number(p, cp[k] * 1000);
    p = ps(p, " origin_mm=");
    for (int k = 0; k < 3; k++)
        p = ride_number(p, twk_body_pos(other)[k] * 1000);
    p = ps(p, " selfVel_mm=");
    for (int k = 0; k < 3; k++)
        p = ride_number(p, twk_body_linvel(self)[k] * 1000);
    *p = 0;
    log_line(line);
}

void impact_trace_contact(const TruckFrameSnapshot *s, unsigned part, uintptr_t self, uintptr_t other, uintptr_t point,
                          uintptr_t prop, float sign)
{
    const float *cp = (const float *)point;
    unsigned flags = sr_rd_u8(prop, 19), skipped = 0;
    float j = sr_rd_f32(prop, 0);
    int valid = !(flags & 9) && j >= 0 && j < 1e7f;
    uintptr_t observer = __atomic_load_n(&g_ice_contact_cb, __ATOMIC_ACQUIRE);
    if (observer && part < 32) {
        float dot = 0;
        for (unsigned i = 0; i < 3; i++)
            dot += sign * s->fwd[i] * cp[i + 4];
        ((void (*)(uintptr_t, unsigned, uintptr_t, const float *, float))observer)(s->truck, part, other, cp,
                                                                                   valid ? dot * j : NAN);
    }
    mark_body(s, other, cp);
    if (!take_contact(self, other, s->now_ms, valid ? j : 0, &skipped)) return;
    const float *origin = twk_body_pos(other);
    float delta[3], projected = 0;
    char line[640], *p = stamp(ps(line, "[ScenePoint] t_ms="), s->now_ms);
    p = identity(ps(p, " truck="), s->truck);
    p = pu(ps(p, " part="), part);
    p = identity(ps(p, " self="), self);
    p = identity(ps(p, " body="), other);
    p = pu(ps(p, " layer="), sr_rd_u32(other, OFF_BODY_COLL_LAYER) & 31);
    p = pu(ps(p, " flags="), flags);
    p = pu(ps(p, " cap="), sr_rd_u8(prop, 18));
    p = pu(ps(p, " skipped="), skipped);
    p = ps(p, " world_mm=");
    for (unsigned k = 0; k < 3; k++) {
        delta[k] = cp[k] - origin[k];
        projected += sign * s->fwd[k] * cp[k + 4];
        p = ride_number(p, 1000 * cp[k]);
    }
    p = ps(p, " local_mm=");
    for (unsigned k = 0; k < 3; k++) {
        const float *axis = (const float *)(other + OFF_BODY_XFORM_C0 + 16 * k);
        p = ride_number(p, 1000 * (axis[0] * delta[0] + axis[1] * delta[1] + axis[2] * delta[2]));
    }
    p = ps(p, " n1000=");
    for (unsigned k = 0; k < 3; k++)
        p = ride_number(p, 1000 * sign * cp[4 + k]);
    p = pf2(ps(p, " gap_mm="), cp[7] * 1000);
    p = pf2(ps(p, " j="), valid ? j : NAN);
    p = pf2(ps(p, " jf="), valid ? projected * j : NAN);
    p = pf2(ps(p, " vf="), s->v_fwd);
    p = pf2(ps(p, " gas="), s->throttle);
    p = pf2(ps(p, " brake="), s->brake);
    float inv = twk_body_inv_mass(other);
    p = pf2(ps(p, " kg="), inv > 0 ? 1.f / inv : NAN);
    *p = 0;
    log_line(line);
}

void impact_trace_debris(uintptr_t event, float self, float other, float before, float after)
{
    static LONGLONG last;
    LONGLONG t = (LONGLONG)GetTickCount64(), old = InterlockedCompareExchange64(&last, 0, 0);
    if (t - old < 16 || InterlockedCompareExchange64(&last, t, old) != old) return;
    char line[224], *p = stamp(ps(line, "[SceneDebris] t_ms="), t);
    p = identity(ps(p, " event="), event);
    p = pf2(ps(p, " selfKg="), self);
    p = pf2(ps(p, " otherKg="), other);
    p = pf2(ps(p, " in="), before);
    p = pf2(ps(p, " out="), after);
    *p = 0;
    log_line(line);
}

/* SSL VM push_frame and opcode 07: slot zero is this, locals below it.
 * Read only live typed values. Never keep a variant or invoke a setter.
 * Validate the descriptor before using the game's existing member getter. */
typedef unsigned char(__fastcall *ReadMember)(uintptr_t, const void *, uintptr_t, unsigned, uint64_t *);
typedef void(__fastcall *DropValue)(uint64_t *);
static uintptr_t object(uint64_t value)
{
    uintptr_t obj = value & 0xff00ffffffffffffULL;
    return ((value >> 48) & 255) == 32 && ptr_ok(obj) ? obj : 0;
}

static int member(const void *ctx, uintptr_t obj, unsigned id, uint64_t *v)
{
    if (!obj || !g_ssl_get_member || !g_variant_dtor) return 0;
    uintptr_t cls = sr_rd_ptr(obj, 0x18);
    if (!ptr_ok(cls) || !ptr_ok(sr_rd_ptr(cls, 0x58)) || sr_rd_u32(cls, 0x60) <= id || sr_rd_u32(cls, 0x60) > 4096)
        return 0;
    uintptr_t ent = sr_rd_ptr(cls, 0x58) + 32 * id;
    unsigned kind = sr_rd_u8(ent, 4);
    if (kind < 4 || kind > 6 || !ptr_ok(sr_rd_ptr(ent, 8))) return 0;
    return !((ReadMember)g_ssl_get_member)(cls, ctx, obj, id, v);
}

static unsigned integer(uint64_t v)
{
    return ((v >> 48) & 255) == 1 && (int32_t)v >= 0 ? (unsigned)v : UINT32_MAX;
}

static char *number(char *p, unsigned n)
{
    return n == UINT32_MAX ? ps(p, "?") : pu(p, n);
}

static unsigned field(const void *ctx, uintptr_t obj, unsigned id)
{
    uint64_t v = 0;
    if (!member(ctx, obj, id, &v)) return UINT32_MAX;
    unsigned n = integer(v);
    ((DropValue)g_variant_dtor)(&v);
    return n;
}

static char *health(char *p, const void *ctx, uintptr_t obj, uintptr_t pool)
{
    if (!obj) return ps(p, "?");
    uintptr_t cls = sr_rd_ptr(obj, 0x18);
    if (!ptr_ok(cls) || !str_eq((const char *)(pool + sr_rd_u32(cls, 0x18)), "DamageData")) return ps(p, "?");
    p = number(p, field(ctx, obj, 4));
    *p++ = '/';
    return number(p, field(ctx, obj, 5));
}

static uint64_t local(const uintptr_t *caller, unsigned index)
{
    uint64_t value = 0;
    SIZE_T got = 0;
    uintptr_t at = caller[0] - index * 8;
    if (ptr_ok(at) && ReadProcessMemory(GetCurrentProcess(), (const void *)at, &value, 8, &got) && got == 8)
        return value;
    return 0;
}

static const char *method(uintptr_t fn, uintptr_t pool)
{
    if (!ptr_ok(fn)) return "";
    uintptr_t name = sr_rd_ptr(fn, 0x40);
    return ptr_ok(name) ? (const char *)(pool + sr_rd_u32(name, 0)) : "";
}

void impact_trace_vm(const void *ctx, uintptr_t callee, uintptr_t pool)
{
    const char *name = method(callee, pool);
    int entry = str_eq(name, "ProcessImpacts");
    int visual = str_eq(name, "AddDamageVisualInfo");
    int water = str_eq(name, "ProcessWaterDamage");
    int wear = str_eq(name, "UpdateTireFrictionDamage");
    int display = str_eq(name, "VisualizeDamage");
    int distribute = str_eq(name, "DistributeDamageByCritThreshold");
    if (!entry && !visual && !water && !wear && !display && !distribute) return;
    const uintptr_t *frame = (const uintptr_t *)sr_rd_ptr((uintptr_t)ctx, 0x30);
    if (!ptr_ok((uintptr_t)frame) || !ptr_ok(frame[0])) return;
    const uint64_t *args = (const uint64_t *)frame[0];
    const uintptr_t *caller = (const uintptr_t *)frame[3];
    int impact = ptr_ok((uintptr_t)caller) && str_eq(method(caller[1], pool), "ProcessImpacts");
    unsigned pc = ptr_ok((uintptr_t)caller) ? (unsigned)caller[2] : 0;
    uintptr_t handler = object(args[0]);
    if (!handler || sr_rd_ptr(handler, 0x18) != sr_rd_ptr(callee, 0x48)) return;
    if (entry) {
        static LONGLONG last[32];
        LONGLONG *slot = &last[(handler >> 5) & 31];
        LONGLONG t = (LONGLONG)GetTickCount64(), prev = InterlockedCompareExchange64(slot, 0, 0);
        if (t - prev < 250 || InterlockedCompareExchange64(slot, t, prev) != prev) return;
    }
    uint64_t tr = 0;
    int held = member(ctx, handler, 18, &tr);
    uintptr_t truck = object(tr);
    char line[640], *p = stamp(ps(line, "[DamageTrace] t_ms="), GetTickCount64());
    p = identity(ps(p, " key="), truck);
    p = identity(ps(p, " handler="), handler);
    if (truck && (sr_rd_u8(truck, 0x10) & 1)) {
        uintptr_t cpp = 0;
        for (int i = 0; i < 2; i++) {
            uintptr_t ref = sr_rd_ptr(truck, i ? 0x48 : 0x38);
            SIZE_T got = 0;
            uintptr_t ch = 0;
            if (ptr_ok(ref) && ReadProcessMemory(GetCurrentProcess(), (void *)ref, &cpp, 8, &got) && got == 8 &&
                ptr_ok(cpp) &&
                ReadProcessMemory(GetCurrentProcess(), (void *)(cpp + OFF_TRUCK_CHASSIS), &ch, 8, &got) && got == 8 &&
                ptr_ok(ch)) {
                p = identity(ps(p, " truck="), cpp);
                unsigned char remote = 0;
                if (ReadProcessMemory(GetCurrentProcess(), (void *)(cpp + OFF_TRUCK_IS_REMOTE), &remote, 1, &got) &&
                    got == 1)
                    p = pu(ps(p, " remote="), remote);
                break;
            }
        }
    }
    p = ps(ps(p, " stage="), name);
    p = pu(ps(p, " impact="), impact);
    p = pu(ps(p, " pc="), pc);
    if (visual || water || distribute) p = number(ps(p, " amount="), integer(args[1]));
    if (visual) p = number(ps(p, " target="), integer(args[3]));
    if (display) {
        uintptr_t data = object(args[1]);
        if (data) {
            p = number(ps(p, " amount="), field(ctx, data, 4));
            p = number(ps(p, " target="), field(ctx, data, 6));
        }
    }
    if (impact && (visual || distribute) && caller[0] >= frame[0] + 28 * 8 && caller[0] - frame[0] < 4096) {
        p = number(ps(p, " base="), integer(local(caller, 17)));
        p = number(ps(p, " area="), integer(local(caller, 20)));
        if (pc == 943 || pc == 870) {
            p = number(ps(p, " wheelDelta="), integer(local(caller, 28)));
            p = health(ps(p, " wheel="), ctx, object(local(caller, 22)), pool);
        }
    }
    p = ps(p, " gbEngSuspFuel=");
    for (unsigned id = 100; id <= 103; id++) {
        uint64_t v = 0;
        if (id != 100) *p++ = ',';
        if (member(ctx, truck, id, &v)) {
            p = health(p, ctx, object(v), pool);
            ((DropValue)g_variant_dtor)(&v);
        } else
            p = ps(p, "?");
    }
    if (held) ((DropValue)g_variant_dtor)(&tr);
    *p = 0;
    log_line(line);
}
