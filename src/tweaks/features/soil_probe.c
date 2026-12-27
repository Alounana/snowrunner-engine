#include "../tweaks_internal.h"
#include "../../sr_core/sr_ice_frame.h"

/* Set before patch publication. Standalone builds have no peer monitor. */
static int (*soil_local_guard)(void);
void soil_set_local_guard(int (*quiet)(void))
{
    soil_local_guard = quiet;
}
static int soil_can_trim(void)
{
    return g_enabled && g_on[G_TERRAIN_SMOOTH] && g_soil_rut_limit && !twk_offroad_baseline_active() &&
           soil_local_guard && soil_local_guard();
}

/* One stack record per native wheel call. No TLS initialization or allocation
 * on Havok threads. Only the owning thread can dereference its stack pointer.
 * A slot collision skips the measurement, never the underlying native call. */
typedef struct {
    ULONGLONG ms;
    int bx, bz, x, z, phase_x, phase_z, fx, fz, tx, tz, mud, water, strength;
    int mixed, material, cover, weights[4], score, threshold, limited, mapped, admitted;
    unsigned char q[4], delta[4], trimmed;
} SoilSample;

typedef struct {
    uintptr_t block, map;
    const float *point;
    const unsigned char *frame;
    int sx, sz, complete, limit;
    unsigned wet_gap;
    SoilSample s;
} SoilCall;

typedef struct {
    DWORD owner;
    SoilCall *active;
} SoilThread;

typedef struct {
    unsigned gen, denied, unchanged, deepened, reducible, trimmed;
    SoilSample first;
} SoilWindow;

typedef struct {
    LONG busy;
    SoilWindow window;
} SoilSlot;

static SoilThread g_soil_threads[64];
static SoilSlot g_soil_wheels[32];
static unsigned g_soil_gen;

_Static_assert(sizeof(SoilGate) == 24 && offsetof(SoilGate, threshold) == 16, "soil cave ABI");

static SoilThread *thread_slot(DWORD id)
{
    return &g_soil_threads[(id ^ (id >> 2) ^ (id >> 8)) & 63];
}

static SoilCall *current_call(void)
{
    DWORD id = GetCurrentThreadId();
    SoilThread *t = thread_slot(id);
    return __atomic_load_n(&t->owner, __ATOMIC_ACQUIRE) == id ? t->active : NULL;
}

static int scaled(float f, int scale)
{
    return (int)(f * scale + (f < 0 ? -.5f : .5f));
}

/* Both reads run under the game's own terrain lock. No native callbacks,
 * process-memory syscalls, logging or waiting inside these probes. */
static int read_nodes(SoilCall *c, unsigned char q[4])
{
    uintptr_t b = c->block;
    if (sr_rd_ptr(b, 0x118) != c->map) return 0;
    if (!c->map) return 1;
    if (!ptr_ok(c->map) || sr_rd_u32(b, 0x120) != 49 || sr_rd_u32(b, 0x124) != 49) return 0;
    const unsigned char *p = (const unsigned char *)c->map + 49 * c->s.z + c->s.x;
    q[0] = p[0];
    q[1] = p[c->sx];
    q[2] = p[49 * c->sz];
    q[3] = p[49 * c->sz + c->sx];
    return 1;
}

static void soil_gate_hook_impl(const unsigned char *frame, unsigned x, unsigned z, const SoilGate *g)
{
    SoilCall *c = current_call();
    /* A nested writer could contribute to the observed delta. Keep
     * recording it but never attribute that delta to this wheel. */
    if (c && c->frame && c->frame != frame) c->limit = 0;
    if (!c || c->frame || x < 1 || x > 47 || z < 1 || z > 47 || sr_rd_ptr((uintptr_t)frame, 0x160) != c->block ||
        sr_rd_ptr((uintptr_t)frame, 0x168) != (uintptr_t)c->point)
        return;
    float u = g->u * 49.f - (float)x - .5f, v = g->v * 49.f - (float)z - .5f;
    if (!(fabsf(u) <= .501f && fabsf(v) <= .501f && g->cover >= 0 && g->cover <= 1)) return;
    SoilSample *s = &c->s;
    s->x = (int)x;
    s->z = (int)z;
    s->phase_x = scaled(u, 1000000);
    s->phase_z = scaled(v, 1000000);
    c->sx = u < 0 ? -1 : 1;
    c->sz = v < 0 ? -1 : 1;
    uintptr_t b = c->block, world = sr_rd_ptr(b, 0);
    if (!ptr_ok(world)) return;
    s->bx = (int)(sr_rd_u32(b, 0x50) & 65535u);
    s->bz = (int)(sr_rd_u32(b, 0x50) >> 16);
    s->mixed = sr_rd_u32(world, 0xa0) != 0;
    s->material = sr_rd_u8(b, s->mixed ? 0x35 : 0x32);
    s->score = g->score;
    s->threshold = g->threshold;
    s->limited = !!g->limited;
    s->cover = scaled(g->cover, 10000);
    /* Full deduction weights, distinct from the truncated depth-limit mix.
     * Legacy terrain has no such vector. */
    if (s->mixed) {
        float sum = 0;
        for (int j = 0; j < 4; j++) {
            float w = sr_rd_f32((uintptr_t)frame, 0x80 + 4u * (unsigned)j);
            if (!(w >= 0 && w <= 1.001f)) return;
            sum += w;
            s->weights[j] = scaled(w, 10000);
        }
        if (fabsf(sum - 1) > .002f) return;
    }
    c->map = sr_rd_ptr(b, 0x118);
    s->mapped = c->map != 0;
    if (read_nodes(c, s->q)) c->frame = frame;
}
TWK_HOOK_WRAP_VOID(soil_gate_hook, (const unsigned char *frame, unsigned x, unsigned z, const SoilGate *g),
                   (frame, x, z, g))

static void soil_end_hook_impl(const unsigned char *frame, unsigned admitted)
{
    SoilCall *c = current_call();
    if (c && c->frame && c->frame != frame) c->limit = 0;
    if (!c || c->frame != frame || c->complete) return;
    unsigned char after[4] = { 0 };
    if (!read_nodes(c, after)) return;
    SoilSample *s = &c->s;
    for (int j = 0; j < 4; j++) {
        if (after[j] < s->q[j] || (!admitted && after[j] != s->q[j])) return;
        s->delta[j] = (unsigned char)(after[j] - s->q[j]);
    }
    /* Still inside the native terrain lock. Only trim one newly dug
     * centre unit on a repeated pass. D already contains the load term.
     * Keep first break, centre minimum, all neighbours and dirty flags. */
    if (c->limit && admitted && s->mapped && s->score > s->threshold && !s->limited && !s->cover && s->q[0] >= 2 &&
        after[0] <= 20 && s->delta[0] >= 1 && s->x > 1 && s->x < 47 && s->z > 1 && s->z < 47) {
        unsigned char *p = (unsigned char *)c->map + 49 * s->z + s->x;
        unsigned gap = (s->strength >= 3000 ? 4u : 2u) + c->wet_gap;
        if (after[0] >= p[1] + gap && after[0] >= p[-1] + gap && after[0] >= p[49] + gap && after[0] >= p[-49] + gap &&
            after[0] >= after[3] + gap && soil_can_trim()) {
            p[0] = (unsigned char)(after[0] - 1);
            s->delta[0]--;
            s->trimmed = 1;
        }
    }
    s->admitted = !!admitted;
    c->complete = 1;
}
TWK_HOOK_WRAP_VOID(soil_end_hook, (const unsigned char *frame, unsigned admitted), (frame, admitted))

static void record(unsigned idx, unsigned gen, const SoilSample *s)
{
    SoilSlot *slot = &g_soil_wheels[idx];
    if (InterlockedCompareExchange(&slot->busy, 1, 0)) return;
    if (gen == __atomic_load_n(&g_soil_gen, __ATOMIC_ACQUIRE)) {
        SoilWindow *w = &slot->window;
        if (w->gen != gen) *w = (SoilWindow){ .gen = gen };
        if (!(w->denied || w->unchanged || w->deepened)) w->first = *s;
        unsigned others = s->delta[1] + s->delta[2] + s->delta[3];
        if (!s->admitted)
            w->denied++;
        else if (!s->delta[0] && !others)
            w->unchanged++;
        else {
            w->deepened++;
            w->trimmed += s->trimmed;
            if (s->delta[0] > 1 || others) w->reducible++;
        }
    }
    InterlockedExchange(&slot->busy, 0);
}

static unsigned char soil_wheel_hook_impl(uintptr_t block, const float *point, float strength, uintptr_t wheel,
                                          SoilNative native)
{
    int observe = g_offroad_prof && g_log_on;
    int limit = soil_can_trim();
    if ((!observe && !limit) || !ptr_ok(wheel) || !ptr_ok(block) || !(strength > 0 && strength < 1e5f))
        return native(block, point, strength);
    unsigned gen = __atomic_load_n(&g_soil_gen, __ATOMIC_ACQUIRE);
    uintptr_t wb = sr_rd_ptr(wheel, OFF_WHEEL_WHEEL_BODY);
    int idx = ride_find(wb, 32);
    if (idx < 0) return native(block, point, strength);
    float tx = sr_rd_f32(wheel, OFF_WHEEL_FORWARD), tz = sr_rd_f32(wheel, OFF_WHEEL_FORWARD + 8);
    float mud = sr_rd_f32(wheel, OFF_WHEEL_MUD_DEPTH), water = sr_rd_f32(wheel, OFF_WHEEL_WATER_DEPTH);
    if (!(fabsf(tx) < 2 && fabsf(tz) < 2 && fabsf(mud) < 100 && fabsf(water) < 100))
        return native(block, point, strength);

    DWORD id = GetCurrentThreadId(), free_id = 0;
    SoilThread *t = thread_slot(id);
    if (!__atomic_compare_exchange_n(&t->owner, &free_id, id, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        return native(block, point, strength);
    SoilCall c = { .block = block, .point = point, .limit = limit && fabsf(mud) < .15f && fabsf(water) < .09f };
    if (c.limit) {
        /* Grid writes are integral. As contact softening fades, require a more isolated spike. */
        float dry = (1 - level_smoothstep(fabsf(mud), .04f, .15f)) * (1 - level_smoothstep(fabsf(water), .025f, .09f));
        c.wet_gap = (unsigned)(18 * (1 - dry));
    }
    c.s.ms = GetTickCount64();
    c.s.strength = scaled(strength, 1000);
    c.s.mud = scaled(mud, 1000);
    c.s.water = scaled(water, 1000);
    c.s.tx = scaled(tx, 30000);
    c.s.tz = scaled(tz, 30000);
    rut_heading(&c.s.fx, &c.s.fz);
    t->active = &c;
    unsigned char result = native(block, point, strength);
    t->active = NULL;
    __atomic_store_n(&t->owner, 0, __ATOMIC_RELEASE);
    if (observe && c.complete && result == c.s.admitted && ride_find(wb, 32) == idx) {
        record((unsigned)idx, gen, &c.s);
        uintptr_t fn = __atomic_load_n(&g_ice_soil, __ATOMIC_ACQUIRE);
        if (fn && !c.s.trimmed) {
            const float *pos = twk_body_pos(wb);
            SrIceSoil soil = { wb, pos[0], pos[2], c.s.bx, c.s.bz, c.s.x, c.s.z, c.s.mud, c.s.water, 0, 0 };
            memcpy(&soil.q, c.s.q, 4);
            memcpy(&soil.delta, c.s.delta, 4);
            ((SrIceSoilPublish)fn)(&soil);
        }
    }
    return result;
}
TWK_HOOK_WRAP(unsigned char, soil_wheel_hook,
              (uintptr_t block, const float *point, float strength, uintptr_t wheel, SoilNative native),
              (block, point, strength, wheel, native))

static char *number(char *p, int64_t value)
{
    *p++ = ',';
    if (value < 0) {
        *p++ = '-';
        value = -value;
    }
    char digits[20];
    unsigned n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n)
        *p++ = digits[--n];
    return p;
}

static void emit_soil(const OffroadWinRow *row, unsigned idx, const SoilWindow *w)
{
    const SoilSample *s = &w->first;
    char buf[768];
    char *p = number(buf, (int64_t)row->t_ms);
    p = number(p, row->drag.segment);
    p = number(p, row->drag.sim_ms);
    *p++ = ',';
    p = px(p, row->truck_lo, 8);
    p = number(p, row->mods_mask);
    p = number(p, idx);
    p = number(p, (int64_t)s->ms);
    const int values[] = { s->bx,      s->bz,         s->x,          s->z,          s->phase_x,
                           s->phase_z, s->fx,         s->fz,         s->tx,         s->tz,
                           s->mud,     s->water,      s->strength,   s->mixed,      s->material,
                           s->cover,   s->weights[0], s->weights[1], s->weights[2], s->weights[3],
                           s->score,   s->threshold,  s->limited,    s->mapped,     s->admitted };
    for (unsigned j = 0; j < sizeof(values) / sizeof(values[0]); j++)
        p = number(p, values[j]);
    for (int j = 0; j < 4; j++)
        p = number(p, s->q[j]);
    for (int j = 0; j < 4; j++)
        p = number(p, s->delta[j]);
    p = number(p, w->denied);
    p = number(p, w->unchanged);
    p = number(p, w->deepened);
    p = number(p, w->reducible);
    p = number(p, w->trimmed);
    p = number(p, s->trimmed);
    *p = 0;
    twk_soil_line(buf + 1, (unsigned)(p - buf - 1));
}

void soil_probe_flush(const OffroadWinRow *row)
{
    unsigned gen = __atomic_fetch_add(&g_soil_gen, 1u, __ATOMIC_ACQ_REL);
    if (!row) return;
    for (unsigned i = 0; i < 32; i++) {
        SoilSlot *slot = &g_soil_wheels[i];
        if (InterlockedCompareExchange(&slot->busy, 1, 0)) continue;
        SoilWindow w = slot->window;
        InterlockedExchange(&slot->busy, 0);
        if (w.gen == gen && (w.denied || w.unchanged || w.deepened)) emit_soil(row, i, &w);
    }
}
