#ifndef SR_ICE50_REFRESH_H
#define SR_ICE50_REFRESH_H

/* C3B740 is after slot migration and before C304C0 consumes the next
 * deformation batch. Only touch the live table on this native path. */
typedef uintptr_t (*Ice50Open)(uintptr_t, unsigned, unsigned);
typedef void (*Ice50Close)(uintptr_t, unsigned, unsigned);

static uintptr_t *ice50_slot(uintptr_t pool, unsigned x, unsigned z)
{
    uintptr_t table = ice_ptr(pool, 56);
    const unsigned *dim = (const unsigned *)(pool + 64);
    unsigned i = x - dim[2], j = z - dim[4];
    if (!ptr_ok(table) || dim[0] > ICE50_SIDE || dim[1] > ICE50_SIDE || i >= dim[0] || j >= dim[1] ||
        (int)x > (int)dim[3] || (int)z > (int)dim[5])
        return NULL;
    return (uintptr_t *)table + j * dim[0] + i;
}

/* Caller owns one reference to fresh. Native close can drop the old
 * placeholder, so retire only what remains after close. No old slot is
 * destroyed until its replacement exists. Never modify the shared pixels. */
static int ice50_publish(uintptr_t pool, uintptr_t block, uintptr_t *slot, uintptr_t fresh, Ice50Open open_tile,
                         Ice50Close close_tile)
{
    uintptr_t *base = (uintptr_t *)(block + 40);
    uintptr_t old = *base;
    unsigned k = *(const unsigned *)(block + 80), x = k & 65535, z = k >> 16;
    if (slot && *slot) {
        __atomic_store_n(&ice50_state.rebuilding, GetCurrentThreadId(), __ATOMIC_RELEASE);
        *base = fresh;
        uintptr_t next = open_tile(pool, x, z);
        *base = old;
        if (next) {
            close_tile(pool, x, z);
            *slot = next;
        }
        __atomic_store_n(&ice50_state.rebuilding, 0, __ATOMIC_RELEASE);
        if (!next) return 0;
    }
    old = *base;
    *base = fresh;
    ice50_release(old);
    return 1;
}

static int ice50_redraw(uintptr_t pool, uintptr_t cell, Ice50Tile *t, uintptr_t *slot)
{
    uintptr_t exe = ice50_state.exe, block = ice_ptr(cell, 128);
    if (block != t->block || *(const unsigned *)(cell + 136) || !!(slot && *slot) != !!t->opened) return 0;
    uintptr_t old = ice_ptr(block, 40), fresh = 0;
    if (old && (!ptr_ok(old) || !ptr_ok(ice_ptr(old, 24)) || ((Ice50Pending)(exe + 0xd42160))(exe + 0x2aa3730, &old)))
        return 0;
    if (t->pixels) {
        if (!ice50_texture(exe, t->pixels, old, &fresh)) goto fail;
    } else {
        fresh = ice_ptr(pool, 600);
        if (!ptr_ok(fresh)) return 0;
        InterlockedIncrement((volatile LONG *)(fresh + 8));
    }
    if (!ice_local() || ice_ptr(cell, 128) != block || *(const unsigned *)(cell + 136) || ice_ptr(block, 40) != old ||
        ice50_coverage.epoch != __atomic_load_n(&ice50_io.epoch, __ATOMIC_ACQUIRE) ||
        InterlockedCompareExchange(&ice50_io.depth, (LONG)0x80000000u, 0) != 0)
        goto fail;
    int ok = ice50_publish(pool, block, slot, fresh, (Ice50Open)(exe + 0xc2fdb0), (Ice50Close)(exe + 0xc30330));
    InterlockedAnd(&ice50_io.depth, 0x7fffffff);
    if (ok) return 1;
fail:
    if (ptr_ok(fresh)) ice50_release(fresh);
    return 0;
}

/* Coverage writes and the visual pass are both serialized by scene.busy.
 * Keep physical grid restoration pending until the two bodies retire. */
static void ice50_refresh(uintptr_t pool)
{
    uintptr_t terrain = ice_ptr(pool, 40);
    if (!ptr_ok(terrain) || terrain != ice50_coverage.terrain || !ice50_coverage.count ||
        ice50_coverage.epoch != __atomic_load_n(&ice50_io.epoch, __ATOMIC_ACQUIRE) ||
        !ice50_fresh(&ice50_age.refresh) || __atomic_load_n(&ice50_io.depth, __ATOMIC_ACQUIRE))
        return;
    uintptr_t cells = ice_ptr(terrain, 24);
    unsigned w = *(const unsigned *)(terrain + 32), h = *(const unsigned *)(terrain + 36);
    if (!ptr_ok(cells) || !w || !h || w > ICE50_SIDE || h > ICE50_SIDE) return;
    unsigned total = w * h, start = ice50_state.visual_cursor % total, attempts = 0;
    CRITICAL_SECTION *lock = (CRITICAL_SECTION *)(ice50_state.exe + 0x2afc9d8);
    for (unsigned i = 0; i < total; ++i) {
        unsigned n = (start + i) % total, x = n % w, z = n / w;
        Ice50Tile *t = ice50_tile(x, z);
        if (!t || !t->valid || !t->pending || !t->due || t->painted || t->terrain != terrain || t->cells != cells)
            continue;
        uintptr_t cell = cells + 144ull * n;
        if (*(const unsigned *)(cell + 136)) continue;
        uintptr_t block = ice_ptr(cell, 128);
        if (!ptr_ok(block) || block != t->block || ice_ptr(block, 0) != terrain ||
            *(const unsigned *)(block + 80) != (x | (z << 16)) || ice50_detached(block, cell, t))
            continue;
        Ice50Box target;
        if (!ice50_target(terrain, block, x, z, &target)) continue;
        enum Ice50Zone zone = ice50_zone(target, ice50_coverage.boxes, ice50_coverage.count);
        if (zone == ICE50_GUARD) t->loading = t->due = t->painted = 0;
        if (zone != ICE50_NEAR && zone != ICE50_FAR) continue;
        CRITICAL_SECTION *cs = (CRITICAL_SECTION *)(cell + 88);
        if (!TryEnterCriticalSection(lock)) break;
        if (TryEnterCriticalSection(cs)) {
            uintptr_t *slot = ice50_slot(pool, x, z);
            if (ice50_redraw(pool, cell, t, slot)) {
                t->painted = 1;
                ++ice50_state.visual;
            }
            LeaveCriticalSection(cs);
        }
        LeaveCriticalSection(lock);
        ice50_state.visual_cursor = n + 1;
        if (++attempts == 4) break;
    }
}
#endif
