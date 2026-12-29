static int test_ice50_distance(void)
{
    Ice50Box point = { 0, 0, 0, 0 }, fleet[] = { { 100, -1, 110, 1 }, { -30, -2, -10, 2 } };
    int bad = 0;
    bad |= ice50_zone(point, fleet, 2) != ICE50_GUARD;
    bad |= ice50_zone(point, fleet, 1) != ICE50_FAR;
    bad |= ice50_zone((Ice50Box){ 0, 0, 1, 1 }, fleet, 1) != ICE50_NEAR;
    bad |= ice50_zone(point, NULL, 0) != ICE50_UNKNOWN;
    fleet[1].x1 = -11;
    bad |= ice50_zone(point, fleet, 2) != ICE50_NEAR;
    fleet[1].z0 = NAN;
    bad |= ice50_zone(point, fleet, 2) != ICE50_UNKNOWN;
    fleet[1] = (Ice50Box){ 6, 8, 10, 12 };
    bad |= ice50_zone(point, fleet, 2) != ICE50_GUARD;
    fleet[1] = (Ice50Box){ 60, 80, 61, 81 };
    bad |= ice50_zone(point, fleet, 2) != ICE50_FAR;
    for (int reason = ICE50_DRIVE; reason <= ICE50_RESTART; ++reason) {
        bad |= ice50_candidate(reason, ICE50_UNKNOWN, 1);
        bad |= ice50_candidate(reason, ICE50_GUARD, 1);
        bad |= ice50_candidate(reason, ICE50_FAR, 0);
        bad |= !ice50_candidate(reason, ICE50_FAR, 1);
        bad |= ice50_candidate(reason, ICE50_NEAR, 1) != (reason != ICE50_DRIVE);
    }
    printf("[unit] test_ice50_distance: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

/* Mock the two native slot operations. Nested callbacks must not take
 * scene.busy or mark the replacement closed. */
static uintptr_t test_ice50_open(uintptr_t m, unsigned x, unsigned z)
{
    uintptr_t *pool = (uintptr_t *)m;
    ice50_scene(6, m, x, z);
    uintptr_t input = ice_ptr(pool[0], 40);
    if (x != 3 || z != 4 || input != pool[1] || !pool[2]) return 0;
    /* Model native initialization into a separately writable surface. */
    memcpy((void *)ice_ptr(pool[2], 0), (const void *)input, 4);
    return pool[2];
}

static void test_ice50_close(uintptr_t m, unsigned x, unsigned z)
{
    uintptr_t *pool = (uintptr_t *)m;
    ice50_scene(7, pool[0], 0, 0);
    if (ice_ptr(pool[0], 40) == pool[3]) ++pool[4];
    *(uintptr_t *)(pool[0] + 40) = 0;
    *ice50_slot(m, x, z) = 0;
}

static int test_ice50_publish(void)
{
    uintptr_t pool[76] = { 0 }, block[46] = { 0 }, slots[4] = { 0, 0, 0, 123 };
    unsigned dims[] = { 2, 2, 2, 3, 3, 4 };
    uintptr_t m = (uintptr_t)pool, b = (uintptr_t)block;
    pool[0] = b;
    unsigned char original[] = { 71, 52, 84, 93 }, surface[] = { 1, 52, 84, 93 };
    uintptr_t next = (uintptr_t)surface;
    pool[1] = (uintptr_t)original;
    pool[3] = block[5] = m;
    pool[7] = (uintptr_t)slots;
    memcpy(pool + 8, dims, sizeof dims);
    block[10] = 3 | (4u << 16);
    uintptr_t *slot = ice50_slot(m, 3, 4);
    if (slot != slots + 3 || ice50_slot(m, 1, 4) || ice50_slot(m, 3, 5)) return 1;
    int bad = ice50_publish(m, b, slot, pool[1], test_ice50_open, test_ice50_close);
    bad |= block[5] != m || *slot != 123 || pool[4] || ice50_state.rebuilding;
    pool[2] = (uintptr_t)&next;
    bad |= !ice50_publish(m, b, slot, pool[1], test_ice50_open, test_ice50_close);
    bad |= block[5] != pool[1] || *slot != pool[2] || pool[4] != 1 || ice50_state.rebuilding;
    if (bad) return bad;
    unsigned char *live = (unsigned char *)ice_ptr(*slot, 0);
    bad |= memcmp(live, original, sizeof original) != 0;
    live[1] = 2;
    bad |= live[0] != 71 || live[1] != 2 || original[1] != 52;
    /* A second departure discards B and keeps the original controls. */
    pool[3] = block[5];
    bad |= !ice50_publish(m, b, slot, pool[1], test_ice50_open, test_ice50_close);
    bad |= memcmp(live, original, sizeof original) != 0 || pool[4] != 2;
    return bad;
}

/* One second, 20 fleet publications/s and 60 queries/s, including step wrap.
 * Suppress native terrain scanning while publishing a real one-member list. */
static int test_ice50_age(uintptr_t terrain, uintptr_t truck)
{
    volatile uint32_t *prior = g_phys_step_ptr, step = 0;
    uintptr_t manager[42] = { 0 }, vec[] = { (uintptr_t)&truck, (uintptr_t)(&truck + 1) };
    float point[9] = { 0 }, bounds[] = { 124, 0, 0, 132, 4, 3 };
    uintptr_t owner = terrain - 32;
    int bad = 0;
    int old_hz = g_physics_hz;
    manager[41] = terrain;
    g_phys_step_ptr = &step;
    for (unsigned n = 1; n <= 6; ++n) {
        g_physics_hz = (int)(n * 60);
        memset(&ice50_age, 0, sizeof ice50_age);
        ice50_coverage.count = 0;
        for (unsigned frame = 0; frame < 60; ++frame) {
            step = 0xfffffffbu + frame * n;
            if (!(frame % 3)) {
                ice50_list(&ice50_state.fleet, (uintptr_t)vec, owner);
                ice50_box(&ice50_state.fleet, truck, bounds, 0);
                ice50_tick(owner);
            }
            bad |= ice50_away((uintptr_t)manager, (uintptr_t)point, 0) != 1;
            bad |= ice50_away((uintptr_t)manager, (uintptr_t)point, 1) != 1;
        }
        Ice50Age a = ice50_age.interval, d = ice50_age.drive;
        unsigned lim = ice50_fresh_limit();
        bad |= lim != 12u * n;
        bad |= a.samples != 19 || a.steps != 57 * n || a.peak != 3 * n || a.expired != 0;
        bad |= d.samples != 60 || d.steps != 60 * n || d.peak != 2 * n || d.expired != 0;
        bad |= ice50_age.map.samples != 60 || ice50_age.map.expired != 0;
        /* Exact boundary: delta == lim is fresh, delta == lim + 1 expires. */
        step = ice50_coverage.step + lim;
        bad |= ice50_away((uintptr_t)manager, (uintptr_t)point, 0) != 1;
        step = ice50_coverage.step + lim + 1;
        bad |= ice50_away((uintptr_t)manager, (uintptr_t)point, 0) != 0;
        bad |= ice50_age.drive.expired != 1;
        printf("[unit] Ice50Age %uHz lim=%u interval=%u peak=%u expired=%u/60\n", n * 60, lim, a.peak, d.peak,
               (unsigned)d.expired);
    }
    g_physics_hz = old_hz;
    ice50_tick(owner);
    bad |= ice50_away((uintptr_t)manager, (uintptr_t)point, 0) || ice50_age.drive.samples != 62;
    memset(&ice50_age, 0, sizeof ice50_age);
    memset(&ice50_state.fleet, 0, sizeof ice50_state.fleet);
    g_phys_step_ptr = prior;
    return bad;
}

static int test_ice50_scene(void)
{
    int bad = 0;
    Ice50Fleet f = { 0 };
    unsigned char truck[3616] = { 0 }, trailer[3616] = { 0 };
    trailer[3600] = 1;
    uintptr_t ids[] = { (uintptr_t)truck, (uintptr_t)trailer };
    uintptr_t vec[] = { (uintptr_t)ids, (uintptr_t)(ids + 2) };
    float a[] = { 124, 0, 0, 132, 4, 3 }, b[] = { 34, 0, 0, 42, 4, 3 };
    Ice50Box target = { 0, 0, 24, 24 };
    Ice50Tile tile = { .loading = 1, .valid = 1 };
    ice50_list(&f, (uintptr_t)vec, 123);
    ice50_box(&f, ids[1], b, 1);
    bad |= f.reject != 1 || f.count != 2 || ice50_complete(&f, 123);
    ice50_list(&f, (uintptr_t)vec, 123);
    ice50_box(&f, ids[0], NULL, 0);
    bad |= f.reject != 2 || ice50_complete(&f, 123);
    bad |= ice50_model_box(1, ids[0], a);
    ice50_list(&f, (uintptr_t)vec, 123);
    ice50_box(&f, ids[0], b, 0);
    ice50_box(&f, ids[1], a, 1);
    bad |= !ice50_complete(&f, 123) || ice50_zone(target, f.boxes, f.count) != ICE50_GUARD;
    ice50_list(&f, (uintptr_t)vec, 123);
    ice50_box(&f, ids[0], a, 0);
    bad |= ice50_complete(&f, 123);
    ice50_box(&f, ids[1], b, 1);
    bad |= !ice50_complete(&f, 123) || f.trailers != 1 || ice50_complete(&f, 321);
    bad |= ice50_eligible(&tile, target, &f) || tile.loading;
    f.boxes[1].x0 = 35;
    bad |= ice50_eligible(&tile, target, &f);
    tile.loading = 1;
    bad |= !ice50_eligible(&tile, target, &f);
    ids[1] = 0;
    bad |= ice50_complete(&f, 123);
    uintptr_t terrain[16] = { 0 }, cell[18] = { 0 }, block[46] = { 0 };
    unsigned char grid[ICE50_GRID] = { 0 };
    uintptr_t handle = (uintptr_t)block;
    terrain[3] = (uintptr_t)cell;
    cell[16] = handle;
    block[0] = (uintptr_t)terrain;
    block[35] = (uintptr_t)grid;
    block[36] = 0x3100000031ull;
    grid[222] = 37;
    ice50_parse((uintptr_t)cell, (uintptr_t)terrain, 0);
    Ice50Tile *s = ice50_tile(0, 0);
    if (!s || !s->valid || !s->grid) return 1;
    grid[222] = 98;
    *((unsigned char *)cell + 12) = 1;
    ice50_parse((uintptr_t)cell, (uintptr_t)terrain, 1);
    bad |= !s->loading || !s->pending || s->grid[222] != 37;
    block[44] = 1;
    bad |= ice50_detached(handle, (uintptr_t)cell, s);
    block[44] = 0;
    s->opened = 1;
    bad |= ice50_detached(handle, (uintptr_t)cell, s);
    s->opened = 0;
    bad |= !ice50_detached(handle, (uintptr_t)cell, s);
    int solo = ice_solo, core = g_on[G_CORE];
    ice_solo = g_on[G_CORE] = 1;
    ice50_io.depth = 1;
    bad |= ice50_swap((uintptr_t)cell, handle, s) || grid[222] != 98;
    ice50_io.depth = 0;
    bad |= !ice50_swap((uintptr_t)cell, handle, s) || grid[222] != 37;
    int armed = ice50_armed;
    ice50_armed = 1;
    bad |= test_ice50_age((uintptr_t)terrain, ids[0]);
    ice50_state.exe = 0x140000000ull;
    bad |= test_ice50_publish();
    uintptr_t fresh = ice50_state.exe + 0xbd0f79;
    cell[17] = GetCurrentThreadId();
    ice50_coverage.terrain = (uintptr_t)terrain;
    ice50_coverage.step = ice_step();
    ice50_coverage.count = 1;
    ice50_coverage.boxes[0] = (Ice50Box){ 35, 0, 39, 4 };
    bad |= ice50_replay((uintptr_t)cell, handle, ice50_state.exe + 0x84b0dc);
    ++ice50_io.epoch;
    bad |= ice50_replay((uintptr_t)cell, handle, fresh);
    unsigned lim = ice50_fresh_limit();
    ice50_coverage.epoch = ice50_io.epoch;
    ice50_coverage.step = ice_step() - (lim + 1);
    bad |= ice50_replay((uintptr_t)cell, handle, fresh) || !s->pending || !s->loading;
    ice50_coverage.step = ice_step() - lim;
    bad |= !ice50_replay((uintptr_t)cell, handle, fresh) || s->pending || s->loading;
    bad |= ice50_age.replay.samples != 2 || ice50_age.replay.expired != 1;
    ice50_watch(s);
    s->loading = 1;
    ice50_coverage.boxes[0].x0 = 34;
    bad |= ice50_replay((uintptr_t)cell, handle, fresh) || s->loading || !s->pending;
    cell[17] = 0;
    terrain[4] = 0x100000001ull;
    InitializeCriticalSection((CRITICAL_SECTION *)((unsigned char *)cell + 88));
    f.count = 1;
    f.boxes[0] = (Ice50Box){ 123, 0, 128, 4 };
    grid[222] = 87;
    ice50_observe((uintptr_t)terrain, &f);
    ice50_scan((uintptr_t)terrain, &f);
    bad |= !s->pending || grid[222] != 87;
    s->opened = 1;
    f.boxes[0].x0 = 124;
    ice50_observe((uintptr_t)terrain, &f);
    ice50_scan((uintptr_t)terrain, &f);
    bad |= !s->due || !s->pending || grid[222] != 87;
    /* A stale visual pass cannot cancel pending work. A fresh guard visit must. */
    s->painted = 0; /* Previous replay already painted its tile. */
    uintptr_t scene_pool[6] = { [5] = (uintptr_t)terrain };
    ice50_coverage.step = ice_step() - (lim + 1);
    ice50_refresh((uintptr_t)scene_pool);
    bad |= !s->due || !s->pending;
    ice50_coverage.step = ice_step() - lim;
    ice50_refresh((uintptr_t)scene_pool);
    bad |= s->due || !s->pending || ice50_age.refresh.samples != 2 || ice50_age.refresh.expired != 1;
    ice50_observe((uintptr_t)terrain, &f);
    f.boxes[0].x0 = 35;
    bad |= !ice50_eligible(s, target, &f);
    s->painted = 1;
    f.boxes[0].x0 = 34;
    bad |= ice50_eligible(s, target, &f) || s->painted || s->due;
    /* A resident tile must rearm even if the native cell stays busy
     * for the entire visit and the single 100 m snapshot. */
    cell[17] = GetCurrentThreadId();
    for (unsigned pass = 0; pass < 2; ++pass) {
        s->painted = 1;
        f.boxes[0].x0 = 34;
        ice50_observe((uintptr_t)terrain, &f);
        bad |= s->painted || s->due || !s->visited;
        f.boxes[0].x0 = 123;
        ice50_observe((uintptr_t)terrain, &f);
        bad |= s->due;
        f.boxes[0].x0 = 124;
        ice50_observe((uintptr_t)terrain, &f);
        bad |= !s->due;
    }
    cell[17] = 0;
    s->opened = 0;
    f.boxes[0].x0 = 35;
    ice50_observe((uintptr_t)terrain, &f);
    ice50_scan((uintptr_t)terrain, &f);
    bad |= s->pending || s->visited || ice50_state.watch || grid[222] != 37;
    ice50_watch(s);
    f.boxes[0].x0 = 124;
    ice50_observe((uintptr_t)terrain, &f);
    bad |= s->due;
    ice50_unwatch(s);
    uintptr_t pool[76] = { 0 }, entry = (uintptr_t)&pool[3], tread[6] = { 0 };
    uintptr_t native = (uintptr_t)tread, blank = (uintptr_t)grid;
    pool[5] = (uintptr_t)terrain;
    pool[75] = blank;
    ice50_state.pool_slot = (uintptr_t)&entry;
    /* Unseen, untracked and nearby tiles preserve native bindings. */
    s->valid = s->pending = 0;
    bad |= ice_mud_draw(handle, native, 0) != native || ice_mud_draw(handle, native, 2) != native;
    bad |= ice_mud_draw(handle, native, 1) != native || ice_mud_draw(handle, 0, 0);
    bad |= block[5] || grid[222] != 37;
    pool[5] = 0;
    bad |= ice_mud_draw(handle, native, 0) != native;
    pool[5] = (uintptr_t)terrain;
    /* Even a nearby wheel batch cannot hand back an entire block.
     * Preview is telemetry only. Both key states must choose the same A2. */
    tread[4] = blank;
    tread[5] = blank + 36;
    ice50_coverage.boxes[0].x0 = 34;
    ice50_coverage.step = ice_step();
    s->valid = 1;
    ice50_watch(s);
    for (unsigned i = 0; i < 3; ++i) {
        bad |= ice_mud_draw(handle, native, 0) != native || ice_mud_draw(handle, native, 2) != native;
        bad |= ice_mud_draw(handle, native, 1) != native;
        bad |= ice_mud_draw(handle, blank, 2) != blank;
        bad |= !s->pending || !s->valid || grid[222] != 37;
    }
    ice_solo = 0;
    bad |= ice_mud_draw(handle, native, 0) != native;
    ice_solo = 1;
    ++ice50_io.epoch;
    ice50_coverage.count = 0;
    bad |= ice_mud_draw(handle, native, 2) != native;
    ice50_state.pool_slot = 0;
    DeleteCriticalSection((CRITICAL_SECTION *)((unsigned char *)cell + 88));
    ice50_armed = armed;
    ice50_state.exe = 0;
    ice50_state.restored = 0;
    ice50_io.epoch = 0;
    memset(&ice50_age, 0, sizeof ice50_age);
    memset(&ice50_coverage, 0, sizeof ice50_coverage);
    ice_solo = solo;
    g_on[G_CORE] = core;
    ice50_drop(s);
    bad |= ice50_tile(ICE50_SIDE, 0) != NULL;
    printf("[unit] test_ice50_scene: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
