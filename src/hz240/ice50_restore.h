#ifndef SR_ICE50_RESTORE_H
#define SR_ICE50_RESTORE_H

typedef int (*Ice50Create)(uintptr_t, const void *, unsigned, unsigned, unsigned, int, int, int, uintptr_t *,
                           uintptr_t);
typedef uintptr_t (*Ice50Pending)(uintptr_t, const uintptr_t *);
typedef void (*Ice50Release)(uintptr_t);
typedef void *(*Ice50Alloc)(size_t);
typedef void (*Ice50Free)(void *);

/* Validate direct native dependencies independently of the scene sites. */
static inline int ice50_bind(unsigned char *base, unsigned size)
{
    if (size < 0x2afca10 || !hexcmp(base + 0xd9a5f0, "4883ec28f30f105108f30f106110f30f", 16) ||
        !hexcmp(base + 0xd67480, "48895c2408574883ec20488bfa488bd9", 16) ||
        !hexcmp(base + 0xdcc48a, "488b4160488b5168488b48500fb741604869c8e00000004803ca", 26) ||
        !hexcmp(base + 0xd9a6f0, "40534883ec3041b90c000000c7442428", 16) ||
        !hexcmp(base + 0xd9a730, "c74208ffff7f7f41b807000000c74204", 16) ||
        !hexcmp(base + 0xc2fdb0, "4055565741564157488d6c24b04881ec", 16) ||
        !hexcmp(base + 0xc30330, "40574883ec5048c7442420feffffff48", 16) ||
        !hexcmp(base + 0xc30853, "498b9f58020000", 7) ||
        !hexcmp(base + 0xd42160, "48895c240848897c2410440fb6024c8b", 16) ||
        !hexcmp(base + 0x11645a0, "488bc44889501056415641574881ecc0", 16) ||
        !hexcmp(base + 0x1770d90, "e92b000000", 5) || !hexcmp(base + 0x176fa60, "e91b1a0000", 5) ||
        !hexcmp(base + 0xbd2a13, "488b0de6dbde01e8811b5900", 12) ||
        !hexcmp(base + 0xc37e56, "488d0dd3b8e601e8fea21000", 12) ||
        !hexcmp(base + 0xc303f1, "488d0de0c5ec01e863527900", 12))
        return 0;
    ice50_state.pool_slot = 0;
    if (hexcmp(base + 0xcf89d0, "488d0529ceda01c3", 8) &&
        hexcmp(base + 0xc39e3c, "488d7e18e88beb0b004c8bf8488938", 15) && hexcmp(base + 0xc3a1a7, "488d8658020000", 7) &&
        hexcmp(base + 0xc38e64, "e867fb0b00488b08", 8) && hexcmp(base + 0xc1505c, "e86f390e00", 5))
        ice50_state.pool_slot = (uintptr_t)base + 0x2aa5800;
    ice50_state.exe = (uintptr_t)base;
    return 1;
}

static void ice50_release(uintptr_t texture)
{
    if (texture) ((Ice50Release)ice_ptr(ice_ptr(texture, 0), 8))(texture);
}
static uintptr_t ice50_data(uintptr_t texture)
{
    uintptr_t p = texture;
    const unsigned offsets[] = { 24, 168, 296, 0 };
    for (unsigned i = 0; i < 4; ++i) {
        if (!ptr_ok(p)) return 0;
        p = ice_ptr(p, offsets[i]);
    }
    return p;
}

/* Allocate a new, separately owned texture from the original stream bytes.
 * Never upload to the shared placeholder or recycle a callback's destination. */
static int ice50_texture(uintptr_t exe, const unsigned char *pixels, uintptr_t old, uintptr_t *out)
{
    uintptr_t device = ice_ptr(exe, 0x29c0600);
    if (!ptr_ok(device)) return 0;
    Ice50Create create = (Ice50Create)(exe + 0x11645a0);
    int status = create(device, pixels, ICE50_BYTES, 256, 256, 0, 51, 5, out, 0);
    if (status < 0 || !ptr_ok(*out) || *out == old || *(const unsigned *)(*out + 8) != 1) return 0;
    uintptr_t data = ice50_data(*out);
    if (!ptr_ok(data)) return 0;
    if (old && (ice_ptr(old, 24) == ice_ptr(*out, 24) || ice50_data(old) == data)) return 0;
    return !memcmp((const void *)data, pixels, ICE50_BYTES);
}

static int ice50_detached(uintptr_t block, uintptr_t cell, const Ice50Tile *t)
{
    return !t->opened && t->valid && !*(const unsigned *)(cell + 136) && ice_ptr(cell, 128) == block &&
           !ice_ptr(block, 352) && !ice_ptr(block, 360);
}

static int ice50_swap(uintptr_t cell, uintptr_t block, const Ice50Tile *t)
{
    uintptr_t exe = ice50_state.exe;
    uintptr_t *texture = (uintptr_t *)(block + 40);
    void **grid = (void **)(block + 280);
    uintptr_t old = *texture, fresh = 0;
    if (!ice50_detached(block, cell, t)) return 0;
    if (*grid && ice_ptr(block, 288) != 0x3100000031ull) return 0;
    if (!old && !*grid && !t->grid && !t->pixels) return 1;
    if (old) {
        if (!ptr_ok(old) || !ptr_ok(ice_ptr(old, 24))) return 0;
        if (((Ice50Pending)(exe + 0xd42160))(exe + 0x2aa3730, &old)) return 0;
    }
    if (t->pixels && !ice50_texture(exe, t->pixels, old, &fresh)) goto fail;
    if (!ice50_detached(block, cell, t) || old != *texture || !ice_local()) goto fail;
    void *allocated = NULL, *retired = NULL;
    if (t->grid && !*grid) {
        allocated = ((Ice50Alloc)(exe + 0x1770d90))(ICE50_GRID);
        if (!allocated) goto fail;
    }
    if (InterlockedCompareExchange(&ice50_io.depth, (LONG)0x80000000u, 0) != 0) {
        if (allocated) ((Ice50Free)(exe + 0x176fa60))(allocated);
        goto fail;
    }
    if (t->grid) {
        if (allocated) {
            *(uintptr_t *)(block + 288) = 0x3100000031ull;
            *grid = allocated;
        }
        memcpy(*grid, t->grid, ICE50_GRID);
    } else if (*grid) {
        retired = *grid;
        *grid = NULL;
        *(uintptr_t *)(block + 288) = 0;
    }
    *texture = fresh;
    InterlockedAnd(&ice50_io.depth, 0x7fffffff);
    if (retired) ((Ice50Free)(exe + 0x176fa60))(retired);
    ice50_release(old);
    return 1;
fail:
    if (ptr_ok(fresh)) ice50_release(fresh);
    return 0;
}

static int ice50_eligible(Ice50Tile *t, Ice50Box target, const Ice50Fleet *fleet)
{
    enum Ice50Zone zone = ice50_zone(target, fleet->boxes, fleet->count);
    if (zone == ICE50_GUARD) {
        t->visited = 1;
        t->loading = t->due = t->painted = 0;
    }
    if (!t->loading && !t->visited) return 0;
    if (ice50_candidate(t->loading ? ICE50_MAP : ICE50_DRIVE, zone, 1)) t->due = 1;
    return t->due && (zone == ICE50_NEAR || zone == ICE50_FAR);
}

static void ice50_observe(uintptr_t terrain, const Ice50Fleet *fleet)
{
    for (Ice50Tile *t = ice50_state.watch; t; t = t->next) {
        if (!t->valid || t->terrain != terrain) continue;
        ice50_eligible(t, t->footprint, fleet);
    }
}

static int ice50_target(uintptr_t terrain, uintptr_t block, unsigned x, unsigned z, Ice50Box *out)
{
    float px = *(const float *)(terrain + 40) + 24.f * x, pz = *(const float *)(terrain + 44) + 24.f * z;
    const float *bounds = (const float *)(block + 208);
    *out = (Ice50Box){ px, pz, px + 24, pz + 24 };
    return ice50_valid_box(*out) && bounds[0] <= out->x1 && bounds[3] >= px && bounds[2] <= out->z1 && bounds[5] >= pz;
}

/* Fresh BD0E70 blocks may be activated before the next fleet pass.
 * Never treat an already resident 847D20 replay as a fresh block. */
static int ice50_replay(uintptr_t cell, uintptr_t block, uintptr_t caller)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    int keep = 0;
    if (ice50_active() && ice_local() && caller == ice50_state.exe + 0xbd0f79 &&
        *(const unsigned *)(cell + 136) == GetCurrentThreadId() &&
        !__atomic_load_n(&ice50_io.depth, __ATOMIC_ACQUIRE)) {
        unsigned k = *(const unsigned *)(block + 80), x = k & 65535, z = k >> 16;
        uintptr_t terrain = ice_ptr(block, 0);
        Ice50Box target;
        spin_lock_acquire(&ice50_state.busy);
        Ice50Tile *t = ice50_tile(x, z);
        if (t && t->valid && t->loading && !t->opened && t->block == block && t->terrain == terrain &&
            ice50_target(terrain, block, x, z, &target)) {
            spin_lock_acquire(&ice50_coverage.lock);
            if (ice50_coverage.terrain == terrain &&
                ice50_coverage.epoch == __atomic_load_n(&ice50_io.epoch, __ATOMIC_ACQUIRE) &&
                ice50_fresh(&ice50_age.replay)) {
                enum Ice50Zone zone = ice50_zone(target, ice50_coverage.boxes, ice50_coverage.count);
                keep = ice50_candidate(ICE50_MAP, zone, 1);
                if (zone == ICE50_GUARD) {
                    t->loading = 0;
                    t->visited = 1;
                }
                if (keep) {
                    ice50_unwatch(t);
                    t->loading = t->due = 0;
                    t->painted = 1;
                    ++ice50_state.restored;
                }
            }
            spin_lock_release(&ice50_coverage.lock);
        }
        spin_lock_release(&ice50_state.busy);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return keep;
}

/* C17B31 is before this pass's C106C0 scheduling. Use only the current
 * terrain array, never follow the identity tokens in the snapshot. */
static void ice50_scan(uintptr_t terrain, const Ice50Fleet *fleet)
{
    uintptr_t cells = ice_ptr(terrain, 24);
    unsigned w = *(const unsigned *)(terrain + 32), h = *(const unsigned *)(terrain + 36);
    if (!ptr_ok(cells) || !w || !h || w > ICE50_SIDE || h > ICE50_SIDE) return;
    unsigned total = w * h, start = ice50_state.cursor % total, attempts = 0;
    for (unsigned i = 0; i < total; ++i) {
        unsigned n = (start + i) % total, x = n % w, z = n / w;
        Ice50Tile *t = ice50_tile(x, z);
        if (!t || !t->pending || !t->due || !t->valid || t->terrain != terrain || t->cells != cells) continue;
        uintptr_t cell = cells + 144ull * n;
        if (*(const unsigned *)(cell + 136)) continue;
        uintptr_t block = ice_ptr(cell, 128);
        if (!ptr_ok(block) || block != t->block || ice_ptr(block, 0) != terrain ||
            *(const unsigned *)(block + 80) != (x | (z << 16)))
            continue;
        Ice50Box target;
        if (!ice50_target(terrain, block, x, z, &target)) continue;
        if (!ice50_eligible(t, target, fleet)) continue;
        if (!ice50_detached(block, cell, t)) {
            ++ice50_state.blocked;
            continue;
        }
        CRITICAL_SECTION *cs = (CRITICAL_SECTION *)(cell + 88);
        if (!TryEnterCriticalSection(cs)) continue;
        if (ice50_detached(block, cell, t) && ice50_swap(cell, block, t)) {
            ++ice50_state.restored;
            ice50_unwatch(t);
            t->loading = t->due = 0;
            t->painted = 1;
        } else
            ++ice50_state.failures;
        LeaveCriticalSection(cs);
        ice50_state.cursor = n + 1;
        if (++attempts == 4) break;
    }
}
#endif
