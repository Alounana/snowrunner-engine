#include "../tweaks_internal.h"

/* Observation only, after R1 has finished its normal decision. Worker threads
 * keep no game pointers. Each wheel gets one coherent sample plus a histogram.
 * A better sample can replace it at most twice per window (lip, then applied). */
typedef struct {
    ULONGLONG ms;
    RutProbe probe;
    unsigned layer, reader, x, z, bx, bz, result;
    int material, overlay, q, parts, blocked, source_idx;
    const char *map, *kind;
    float depth, up, relief, mud, water, mass, width, dig;
    float base_trough, base_rise;
} RutSample;

typedef struct {
    unsigned generation, rank, count[RUT_REASONS];
    unsigned blocked_n;
    float blocked_peak;
    RutSample pick;
} RutWindow;

typedef struct {
    LONG busy;
    RutWindow window;
} RutSlot;

static RutSlot g_slots[32];
static unsigned g_generation;

static int copy_live(uintptr_t from, void *dst, size_t size)
{
    SIZE_T got;
    return from >= 0x10000 && from < 0x0000800000000000ULL - size &&
           ReadProcessMemory(GetCurrentProcess(), (const void *)from, dst, size, &got) && got == size;
}

/* Native penalty flags from D13210. A mix of blocked and unblocked entries
 * does not identify the weights at the contact. Never infer permission here. */
static void material_info(RutSample *s, const unsigned char *block)
{
    uintptr_t world, entries;
    unsigned count;
    memcpy(&world, block, sizeof(world));
    s->overlay = block[0x110];
    if (!ptr_ok(world) || !copy_live(world + 0xa0, &count, sizeof(count))) return;
    if (!count) {
        unsigned char flags[81];
        s->kind = "legacy";
        s->material = block[0x32];
        if (!copy_live(world + 0x68, &count, sizeof(count)) || count > 256 || (unsigned)s->material >= count ||
            !copy_live(world + 0x60, &entries, sizeof(entries)) || !ptr_ok(entries) ||
            !copy_live(entries + 160u * (unsigned)s->material + 36, flags, sizeof(flags)))
            return;
        s->parts = 2;
        s->blocked = (flags[0] == 0) + (flags[80] == 0);
        return;
    }

    s->kind = "mix";
    s->material = block[0x35];
    if (count > 256 || (unsigned)s->material >= count || !copy_live(world + 0x98, &entries, sizeof(entries)) ||
        !ptr_ok(entries))
        return;
    uintptr_t desc = entries + 152u * (unsigned)s->material;
    uintptr_t components;
    if (!copy_live(desc + 16, &components, sizeof(components)) || !ptr_ok(components) ||
        !copy_live(desc + 24, &count, sizeof(count)) || !count || count > 16)
        return;
    int blocked = 0;
    for (unsigned i = 0; i < count; i++) {
        unsigned char flag;
        if (!copy_live(components + 208u * i + 157, &flag, 1)) return;
        blocked += flag == 0;
    }
    s->blocked = blocked;
    s->parts = (int)count;
}

static float depth_grid(const unsigned char *q, float x, float z)
{
    if (!(x >= 0 && x < 48 && z >= 0 && z < 48)) return NAN;
    int i = (int)x, j = (int)z;
    const unsigned char *p = q + 49 * j + i;
    float u = x - i, v = z - j;
    float top = p[0] + u * (p[1] - p[0]);
    float bottom = p[49] + u * (p[50] - p[49]);
    return (top + v * (bottom - top)) * (1.24f / 255.f);
}

/* Match the same four bilinear probes and the road camber subtraction
 * used by rut_adjust. Restore the downward component with the opposite sign.
 * The bitmap reader can also subtract half a metre, so leave its base blank. */
static void read_grid(RutSample *s, const RutContact *c)
{
    unsigned char block[0x158], grid[49 * 49];
    uintptr_t address = sr_rd_ptr(c->hf, 0x90), map;
    unsigned dims[2];
    s->map = "invalid";
    if (!ptr_ok(address) || !copy_live(address, block, sizeof(block))) return;
    s->bx = block[0x50] + 256u * block[0x51];
    s->bz = block[0x52] + 256u * block[0x53];
    material_info(s, block);
    memcpy(&map, block + 0x118, sizeof(map));
    memcpy(dims, block + 0x120, sizeof(dims));
    if (!map) {
        s->map = "absent";
        return;
    }
    if (dims[0] != 49 || dims[1] != 49 || !copy_live(map, grid, sizeof(grid))) return;
    unsigned char verify[16];
    if (sr_rd_ptr(c->hf, 0x90) != address || !copy_live(address + 0x118, verify, sizeof(verify)) ||
        memcmp(verify, block + 0x118, sizeof(verify)))
        return;

    float x = c->x / c->scale[0], z = c->z / c->scale[2];
    s->q = grid[s->z * 49 + s->x];
    s->map = "present";
    if (s->probe.reason < RUT_SHAPE || s->reader == 2 || !s->reader || !(c->scale[1] > .99f && c->scale[1] < 1.01f))
        return;
    float dx = s->probe.sx, dz = s->probe.sz;
    float l = depth_grid(grid, x - 1.25f * dx, z - 1.25f * dz);
    float r = depth_grid(grid, x + 1.25f * dx, z + 1.25f * dz);
    float low = depth_grid(grid, x - .45f * dx, z - .45f * dz);
    float high = depth_grid(grid, x + .45f * dx, z + .45f * dz);
    float camber = (r - l) / 2.5f;
    s->base_trough = s->probe.trough + (l + .8f * camber - low) * c->scale[1];
    s->base_rise = s->probe.rise + (high - low - .9f * camber) * c->scale[1];
}

static void wheel_sample(RutSample *s, uintptr_t w)
{
    s->mud = sr_rd_f32(w, OFF_WHEEL_MUD_DEPTH);
    s->water = sr_rd_f32(w, OFF_WHEEL_WATER_DEPTH);
    s->mass = sr_rd_f32(w, OFF_WHEEL_AVG_MASS);
    s->width = sr_rd_f32(w, 0x90);
    float soft = sr_rd_f32(w, 0x78);
    float forward = sr_rd_f32(w, 0x170);
    float rim = sr_rd_f32(w, OFF_WHEEL_ANGVEL) * sr_rd_f32(w, OFF_WHEEL_RADIUS);
    if (!(s->width > .01f && s->width < 10 && s->mass > 0 && s->mass < 1e6f && soft > 0 && soft <= 1 &&
          fabsf(forward) < 150 && fabsf(rim) < 600))
        return;
    float gate = clampf_s((fmaxf(fabsf(rim), fabsf(forward)) - 1.2f) / 2.4f, 0, 1);
    float slip = gate * fmaxf(fabsf(rim - forward) - .5f, 0);
    float width = clampf_s(s->width / .52f, .25f, 4);
    s->dig = fminf(1, s->mass / 4000) * (2 / (width + 1) + 6 * slip) * (.42857146f * soft + .12f);
}

void rut_probe_contact(const RutContact *c, unsigned layer, int result, int following, float relief, ULONGLONG now)
{
    if (!g_offroad_prof || !c->probe) return;
    unsigned gen = __atomic_load_n(&g_generation, __ATOMIC_ACQUIRE);
    int idx = ride_find(c->wb, 32);
    if (idx < 0) return;
    RutReason reason = c->probe->reason;
    if (reason <= RUT_SKIP || reason >= RUT_REASONS) return;
    if (relief > 0) reason = result != 2 ? RUT_REJECT : following ? RUT_TRAIL : RUT_DIRECT;
    unsigned rank = reason >= RUT_DIRECT ? 3 : reason >= RUT_OFF ? 2 : 1;
    RutSlot *slot = &g_slots[idx];
    if (InterlockedCompareExchange(&slot->busy, 1, 0)) return;
    RutWindow *w = &slot->window;
    if (gen == __atomic_load_n(&g_generation, __ATOMIC_ACQUIRE)) {
        if (w->generation != gen) *w = (RutWindow){ .generation = gen };
        w->count[reason]++;
        if (c->probe->blocked_relief > 0) {
            w->blocked_n++;
            w->blocked_peak = fmaxf(w->blocked_peak, c->probe->blocked_relief);
        }
        if (rank > w->rank) {
            float x = c->x / c->scale[0], z = c->z / c->scale[2];
            if (x >= 0 && x < 48 && z >= 0 && z < 48) {
                w->rank = rank;
                RutSample *s = &w->pick;
                *s = (RutSample){ .ms = now,
                                  .probe = *c->probe,
                                  .source_idx = ride_find(c->probe->source, 32),
                                  .layer = layer,
                                  .result = (unsigned)result,
                                  .x = (unsigned)(x + .5f),
                                  .z = (unsigned)(z + .5f),
                                  .overlay = -1,
                                  .q = -1,
                                  .material = -1,
                                  .parts = -1,
                                  .blocked = -1,
                                  .kind = "unknown",
                                  .depth = c->depth,
                                  .up = c->up,
                                  .relief = relief,
                                  .base_trough = NAN,
                                  .base_rise = NAN,
                                  .dig = NAN };
                s->probe.source = 0;
                s->probe.reason = reason;
                uintptr_t reader = (uintptr_t)c->height - g_terrain_base;
                s->reader = reader == 0xd47740 ? 1 : reader == 0xd47570 ? 2 : reader == 0xd47670 ? 3 : 0;
                wheel_sample(s, c->wheel);
                read_grid(s, c);
            }
        }
    }
    InterlockedExchange(&slot->busy, 0);
}

static char *ms_text(char *p, ULONGLONG ms)
{
    char t[24];
    unsigned n = 0;
    do {
        t[n++] = (char)('0' + ms % 10);
        ms /= 10;
    } while (ms);
    while (n)
        *p++ = t[--n];
    return p;
}

static char *real_field(char *p, float v)
{
    *p++ = ',';
    return isfinite(v) && fabsf(v) < 1e7f ? pf2(p, v) : p;
}

static char *optional(char *p, int v)
{
    *p++ = ',';
    return v >= 0 ? pu(p, (unsigned)v) : p;
}

static void emit(const OffroadWinRow *row, unsigned i, const RutWindow *w)
{
    static const char *const labels[RUT_REASONS] = { "skip", "roll",    "slope", "edge",   "shape",  "off",
                                                     "away", "passive", "fade",  "reject", "direct", "trail" };
    const RutSample *s = &w->pick;
    const RutProbe *r = &s->probe;
    /* Bounded scalar fields, no player-provided strings. */
    char line[1024] = { 0 };
    char *p = ms_text(line, row->t_ms);
    p = optional(p, (int)row->drag.segment);
    p = optional(p, (int)row->drag.sim_ms);
    *p++ = ',';
    p = px(p, row->truck_lo, 8);
    p = optional(p, (int)row->mods_mask);
    p = optional(p, (int)i);
    *p++ = ',';
    p = ms_text(p, s->ms);
    *p++ = ',';
    p = ps(p, labels[r->reason]);
    p = optional(p, (int)s->layer);
    p = optional(p, (int)s->reader);
    p = optional(p, (int)s->bx);
    p = optional(p, (int)s->bz);
    p = optional(p, (int)s->x);
    p = optional(p, (int)s->z);
    *p++ = ',';
    p = ps(p, s->map);
    p = optional(p, s->q);
    *p++ = ',';
    p = ps(p, s->kind);
    p = optional(p, s->material);
    p = optional(p, s->overlay);
    p = optional(p, s->parts);
    p = optional(p, s->blocked);
    p = real_field(p, s->depth * 100);
    p = real_field(p, s->up);
    p = real_field(p, r->steer);
    p = real_field(p, r->sign ? (float)r->sign : NAN);
    p = real_field(p, r->sign ? r->turn : NAN);
    p = real_field(p, r->reason >= RUT_SHAPE ? r->trough * 1000 : NAN);
    p = real_field(p, s->base_trough * 1000);
    p = real_field(p, r->reason >= RUT_SHAPE ? r->rise * 1000 : NAN);
    p = real_field(p, s->base_rise * 1000);
    p = real_field(p, r->reason > RUT_OFF ? r->shape : NAN);
    p = real_field(p, r->reason > RUT_OFF ? r->roll : NAN);
    p = real_field(p, r->reason > RUT_OFF ? r->trail : NAN);
    p = real_field(p, s->relief * 100);
    p = optional(p, (int)s->result);
    p = real_field(p, s->mud * 1000);
    p = real_field(p, s->water * 1000);
    p = real_field(p, s->mass);
    p = real_field(p, s->width * 1000);
    p = real_field(p, s->dig);
    for (unsigned k = 1; k < RUT_REASONS; k++) {
        *p++ = ',';
        p = pu(p, w->count[k]);
    }
    *p++ = ',';
    if (r->steer_dir < 0) *p++ = '-';
    *p++ = r->steer_dir ? '1' : '0';
    p = optional(p, s->source_idx);
    p = optional(p, r->age_ms ? (int)r->age_ms : -1);
    p = real_field(p, r->age_ms ? 1000 * r->distance : NAN);
    p = real_field(p, r->age_ms ? 1000 * r->lateral : NAN);
    p = real_field(p, r->age_ms ? 100 * r->trial : NAN);
    p = real_field(p, r->age_ms ? 100 * r->lateral_trial : NAN);
    *p++ = ',';
    p = pu(p, w->blocked_n);
    p = real_field(p, 100 * w->blocked_peak);
    *p = 0;
    twk_rut_line(line, (unsigned)(p - line));
}

void rut_probe_flush(const OffroadWinRow *row)
{
    soil_probe_flush(row);
    unsigned gen = __atomic_fetch_add(&g_generation, 1u, __ATOMIC_ACQ_REL);
    if (!row) return;
    for (unsigned i = 0; i < 32; i++) {
        RutSlot *slot = &g_slots[i];
        if (InterlockedCompareExchange(&slot->busy, 1, 0)) continue;
        RutWindow w = slot->window;
        InterlockedExchange(&slot->busy, 0);
        if (w.generation == gen && w.rank) emit(row, i, &w);
    }
}
