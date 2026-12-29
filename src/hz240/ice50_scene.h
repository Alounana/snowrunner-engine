#ifndef SR_ICE50_SCENE_H
#define SR_ICE50_SCENE_H

/* C13250: identities are compared only during this native traversal. Never
 * follow a vehicle from a prior frame. Measure skipped entries on the same traversal. */
enum { ICE50_MAX = 512, ICE50_SIDE = 128, ICE50_GRID = 49 * 49, ICE50_BYTES = 0x20000 };
typedef struct {
    uintptr_t owner, vector, begin, end;
    DWORD thread;
    unsigned count, seen, trailers, skipped, reject;
    uintptr_t ids[ICE50_MAX];
    Ice50Box boxes[ICE50_MAX];
} Ice50Fleet;

static void ice50_list(Ice50Fleet *f, uintptr_t vec, uintptr_t owner)
{
    f->count = f->seen = f->trailers = f->skipped = f->reject = 0;
    f->thread = GetCurrentThreadId();
    f->owner = owner;
    f->vector = vec;
    if (!ptr_ok(vec)) return;
    f->begin = ice_ptr(vec, 0);
    f->end = ice_ptr(vec, 8);
    if (!ptr_ok(f->begin) || f->end <= f->begin || f->end - f->begin > ICE50_MAX * 8 || ((f->end - f->begin) & 7))
        return;
    f->count = (unsigned)((f->end - f->begin) / 8);
    memcpy(f->ids, (void *)f->begin, f->count * 8);
}
static void ice50_box(Ice50Fleet *f, uintptr_t truck, const float *b, uintptr_t index)
{
    if (f->reject) return;
    if (f->thread != GetCurrentThreadId() || index != f->seen || index >= f->count || f->ids[index] != truck ||
        !ptr_ok(truck)) {
        f->reject = 1;
        return;
    }
    if (!b) {
        f->reject = 2;
        return;
    }
    Ice50Box box = { b[0], b[2], b[3], b[5] };
    if (!ice50_valid_box(box) || box.x1 <= box.x0 || box.z1 <= box.z0) {
        f->reject = 3;
        return;
    }
    f->boxes[f->seen++] = box;
    f->trailers += *(const unsigned char *)(truck + 3600) != 0;
}
/* D72EA0 tests main body world membership, not model pose availability.
 * Mirror C1336C..C133B4 into private scratch without entering the native
 * activation path or reading cached trucks. D67480 uses DCC450(model,NULL). */
static int ice50_model_box(uintptr_t exe, uintptr_t truck, float *bounds)
{
    typedef void *(*Pair)(uintptr_t, void *);
    typedef void *(*Transform)(void *, const void *, const void *);
    if (!exe || !ptr_ok(truck)) return 0;
    uintptr_t model = ice_ptr(truck, 0x60);
    if (!ptr_ok(model)) return 0;
    uintptr_t desc = ice_ptr(model, 0x60), poses = ice_ptr(model, 0x68);
    if (!ptr_ok(desc) || !ptr_ok(poses)) return 0;
    uintptr_t root = ice_ptr(desc, 0x50);
    if (!ptr_ok(root) || *(const unsigned short *)(root + 0x60) == 0xffff) return 0;
    _Alignas(16) float corners[24], world[24], matrix[16];
    ((Pair)(exe + 0xd9a5f0))(model + 0x788, corners);
    ((Pair)(exe + 0xd67480))(truck, matrix);
    ((Transform)(exe + 0xd9a6f0))(world, corners, matrix);
    ((Pair)(exe + 0xd9a730))((uintptr_t)world, bounds);
    return 1;
}
static int ice50_complete(const Ice50Fleet *f, uintptr_t owner)
{
    return !f->reject && f->count && f->count == f->seen && f->thread == GetCurrentThreadId() && f->owner == owner &&
           ice_ptr(f->vector, 0) == f->begin && ice_ptr(f->vector, 8) == f->end &&
           !memcmp(f->ids, (const void *)f->begin, f->count * 8);
}

typedef struct Ice50Tile {
    uintptr_t block, cells, terrain;
    struct Ice50Tile *next, **link;
    Ice50Box footprint;
    unsigned visited;
    unsigned char *pixels, *grid;
    unsigned valid, opened, pending, loading, due, painted;
} Ice50Tile;
static struct {
    Ice50Fleet fleet;
    Ice50Tile *watch;
    Ice50Tile tiles[ICE50_SIDE * ICE50_SIDE];
    unsigned pixels, cursor, restored, blocked, failures, visual;
    uintptr_t exe;
    LONG busy;
    uintptr_t pool_slot;
    DWORD rebuilding;
    unsigned visual_cursor;
} ice50_state;

static struct {
    volatile LONG depth;
    volatile LONG epoch;
} ice50_io;
static struct {
    LONG lock;
    LONG epoch;
    uintptr_t terrain;
    unsigned step, count;
    Ice50Box boxes[ICE50_MAX];
} ice50_coverage;
/* Each bucket has a single serialization domain: coverage.lock for ice,
 * scene.busy for terrain. Read only after successful shutdown unpatch. */
typedef struct {
    uint64_t samples, steps, expired;
    unsigned peak;
} Ice50Age;

static struct {
    Ice50Age interval, drive, map, replay, refresh;
} ice50_age;

static unsigned ice50_fresh_limit(void)
{
    int n = active_substeps();
    if (n < 1) n = 1;
    /* ~200 ms of physics steps across 60..360 Hz (12..72 steps). */
    return 12u * (unsigned)n;
}

static void ice50_measure(Ice50Age *a, unsigned delta)
{
    ++a->samples;
    a->steps += delta;
    a->expired += delta > ice50_fresh_limit();
    if (delta > a->peak) a->peak = delta;
}

static int ice50_fresh(Ice50Age *a)
{
    unsigned delta = ice_step() - ice50_coverage.step;
    if (ice50_coverage.count) ice50_measure(a, delta);
    return delta <= ice50_fresh_limit();
}

static int ice50_active(void)
{
    return ice50_armed && ice50_state.exe != 0;
}
static int ice50_away(uintptr_t manager, uintptr_t record, int replay)
{
    if (!ptr_ok(record) || !ptr_ok(manager) || !g_phys_step_ptr) return 0;
    float x = *(const float *)(record + 24), z = *(const float *)(record + 32);
    spin_lock_acquire(&ice50_coverage.lock);
    int current = ice50_coverage.epoch == __atomic_load_n(&ice50_io.epoch, __ATOMIC_ACQUIRE) &&
                  ice50_coverage.terrain == ice_ptr(manager, 328) &&
                  ice50_fresh(replay ? &ice50_age.map : &ice50_age.drive);
    enum Ice50Zone zone =
        current ? ice50_zone((Ice50Box){ x, z, x, z }, ice50_coverage.boxes, ice50_coverage.count) : ICE50_UNKNOWN;
    spin_lock_release(&ice50_coverage.lock);
    return ice50_candidate(replay ? ICE50_MAP : ICE50_DRIVE, zone, current);
}
static Ice50Tile *ice50_tile(unsigned x, unsigned z)
{
    if (x >= ICE50_SIDE || z >= ICE50_SIDE) return NULL;
    return &ice50_state.tiles[z * ICE50_SIDE + x];
}
/* Only scene.busy mutates this list. No native pointers are followed
 * during fleet observation, even when a cell is owned by a loader. */
static void ice50_watch(Ice50Tile *t)
{
    t->pending = 1;
    if (t->link) return;
    t->next = ice50_state.watch;
    if (t->next) t->next->link = &t->next;
    t->link = &ice50_state.watch;
    ice50_state.watch = t;
}
static void ice50_unwatch(Ice50Tile *t)
{
    if (t->link) {
        *t->link = t->next;
        if (t->next) t->next->link = t->link;
        t->link = NULL;
        t->next = NULL;
    }
    t->pending = t->visited = 0;
}
static void ice50_drop(Ice50Tile *t)
{
    ice50_unwatch(t);
    if (t->pixels) {
        HeapFree(GetProcessHeap(), 0, t->pixels);
        --ice50_state.pixels;
    }
    if (t->grid) HeapFree(GetProcessHeap(), 0, t->grid);
    *t = (Ice50Tile){ 0 };
}

#ifdef SR_ENGINE_MODULE
static void ice50_age_log(const char *path, const Ice50Age *a)
{
    if (!a->samples) return;
    char buf[256], *p = ps(ps(buf, "[Ice50Age] path="), path);
    p = hz_pu64(ps(p, " samples="), a->samples);
    p = hz_pu64(ps(p, " steps="), a->steps);
    p = pu(ps(p, " peak="), a->peak);
    p = hz_pu64(ps(p, " expired="), a->expired);
    *p = 0;
    log_line(buf);
}

static void ice50_clear(void)
{
    ice50_age_log("interval", &ice50_age.interval);
    ice50_age_log("drive", &ice50_age.drive);
    ice50_age_log("map", &ice50_age.map);
    ice50_age_log("replay", &ice50_age.replay);
    ice50_age_log("refresh", &ice50_age.refresh);
    memset(&ice50_age, 0, sizeof ice50_age);
    for (unsigned i = 0; i < ICE50_SIDE * ICE50_SIDE; ++i)
        ice50_drop(&ice50_state.tiles[i]);
}
#endif

/* BD2A1F still owns the raw texture bytes. BD0F6B is after the entire
 * native parse and before any save replay, even on background workers. */
static void ice50_raw(uintptr_t block, const void *raw)
{
    unsigned k = *(const unsigned *)(block + 80);
    Ice50Tile *t = ice50_tile(k & 65535, k >> 16);
    if (!t) return;
    ice50_drop(t);
    if (!raw || ice50_state.pixels >= 2048) return;
    t->pixels = HeapAlloc(GetProcessHeap(), 0, ICE50_BYTES);
    if (!t->pixels) return;
    ++ice50_state.pixels;
    memcpy(t->pixels, raw, ICE50_BYTES);
    t->block = block;
}
static void ice50_parse(uintptr_t cell, uintptr_t terrain, int replay)
{
    if (replay && *(const unsigned *)(cell + 136)) return;
    uintptr_t block = ice_ptr(cell, 128);
    if (!ptr_ok(block) || ice_ptr(block, 0) != terrain) return;
    unsigned k = *(const unsigned *)(block + 80);
    Ice50Tile *t = ice50_tile(k & 65535, k >> 16);
    if (!t) return;
    if (replay) {
        if (t->block == block && t->valid && *(const unsigned char *)(cell + 12)) {
            ice50_watch(t);
            t->loading = 1;
            t->visited = 0;
            t->due = t->painted = 0;
        }
        return;
    }
    if (!ice_ptr(block, 40))
        ice50_drop(t);
    else if (t->block != block || !t->pixels || t->valid)
        return;
    t->block = block;
    t->cells = ice_ptr(terrain, 24);
    t->terrain = terrain;
    uintptr_t grid = ice_ptr(block, 280);
    if (grid) {
        if (ice_ptr(block, 288) != 0x3100000031ull) return;
        t->grid = HeapAlloc(GetProcessHeap(), 0, ICE50_GRID);
        if (!t->grid) return;
        memcpy(t->grid, (const void *)grid, ICE50_GRID);
    }
    t->valid = 1;
    float x = *(const float *)(terrain + 40) + 24.f * (k & 65535);
    float z = *(const float *)(terrain + 44) + 24.f * (k >> 16);
    t->footprint = (Ice50Box){ x, z, x + 24, z + 24 };
    t->loading = *(const unsigned char *)(cell + 12) != 0;
    if (t->loading) ice50_watch(t);
}

#include "ice50_restore.h"
#include "ice50_refresh.h"

static void ice50_tick(uintptr_t owner)
{
    Ice50Fleet *f = &ice50_state.fleet;
    int complete = !__atomic_load_n(&ice50_io.depth, __ATOMIC_ACQUIRE) && ice50_complete(f, owner);
    spin_lock_acquire(&ice50_coverage.lock);
    LONG epoch = __atomic_load_n(&ice50_io.epoch, __ATOMIC_ACQUIRE);
    unsigned step = ice_step();
    if (complete && ice50_coverage.count && ice50_coverage.terrain == owner + 32 && ice50_coverage.epoch == epoch)
        ice50_measure(&ice50_age.interval, step - ice50_coverage.step);
    ice50_coverage.epoch = epoch;
    ice50_coverage.terrain = owner + 32;
    ice50_coverage.step = step;
    ice50_coverage.count = complete ? f->count : 0;
    if (complete) memcpy(ice50_coverage.boxes, f->boxes, sizeof(Ice50Box) * f->count);
    spin_lock_release(&ice50_coverage.lock);
    if (complete && ice50_state.exe && !__atomic_load_n(&ice50_io.depth, __ATOMIC_ACQUIRE)) {
        ice50_observe(owner + 32, f);
        CRITICAL_SECTION *lock = (CRITICAL_SECTION *)(ice50_state.exe + 0x2afc9d8);
        if (TryEnterCriticalSection(lock)) {
            ice50_scan(owner + 32, f);
            LeaveCriticalSection(lock);
        }
    }
    f->count = 0;
}

static void ice50_scene(unsigned phase, uintptr_t a, uintptr_t b, uintptr_t c)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    /* Our own native open/close already runs under busy. */
    if ((phase == 6 || phase == 7) &&
        __atomic_load_n(&ice50_state.rebuilding, __ATOMIC_ACQUIRE) == GetCurrentThreadId())
        goto done;
    if (ice50_active() && ice_local() && ptr_ok(a)) {
        spin_lock_acquire(&ice50_state.busy);
        switch (phase) {
        case 0: ice50_list(&ice50_state.fleet, a, b); break;
        case 1: ice50_box(&ice50_state.fleet, a, (const float *)b, c); break;
        case 2: ice50_tick(a); break;
        case 3: ice50_raw(a, (const void *)b); break;
        case 4:
        case 5: ice50_parse(a, b, phase == 5); break;
        case 6: {
            Ice50Tile *t = ice50_tile((unsigned)b, (unsigned)c);
            if (t && t->valid && t->terrain == ice_ptr(a, 40)) {
                t->opened = 1;
                ice50_watch(t);
            }
            break;
        }
        case 8: ice50_refresh(a); break;
        case 9: {
            Ice50Fleet *f = &ice50_state.fleet;
            ++f->skipped;
            float bounds[6];
            const float *bypass =
                !f->reject && c < f->count && f->ids[c] == a && ice50_model_box(ice50_state.exe, a, bounds) ? bounds
                                                                                                            : NULL;
            ice50_box(f, a, bypass, c);
            break;
        }
        case 7: {
            unsigned k = *(const unsigned *)(a + 80);
            Ice50Tile *t = ice50_tile(k & 65535, k >> 16);
            if (t && t->block == a) t->opened = 0;
            break;
        }
        }
        spin_lock_release(&ice50_state.busy);
    }
done:
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}
#endif
