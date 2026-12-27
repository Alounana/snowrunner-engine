#ifndef HZ_ICE_OBSERVE_H
#define HZ_ICE_OBSERVE_H

/* This selects a distinct cave at installation. Its callback has no
 * threshold return channel and never calls the breakable evaluator. */
static int ice_observe_mode(void)
{
    return !ice50_armed && ice_solo && g_on[G_CORE] && !g_on[G_BREAKABLE] && g_ice_diagnostic == 2 &&
           g_physics_hz == 120;
}

typedef struct {
    uintptr_t key, ci, body, plant, other;
    unsigned step;
    float j, threshold;
} IceLoad;

typedef struct {
    volatile LONG lock;
    IceLoad last[4];
} IceLoadBucket;

static IceLoadBucket ice_load_history[1024];

/* Never bridge a gap or use another instance's sample. An eviction
 * produces an unknown pair rather than a made-up zero. */
static int ice_load_pair(IceLoadBucket *bucket, IceLoad now, float *sum)
{
    unsigned pick = 0;
    int paired = 0;
    *sum = now.j;
    spin_lock_acquire(&bucket->lock);
    for (unsigned i = 0; i < 4; ++i) {
        IceLoad old = bucket->last[i];
        if (old.ci == now.ci) {
            pick = i;
            if (old.key == now.key && old.body == now.body && old.plant == now.plant && old.other == now.other &&
                old.threshold == now.threshold && now.step - old.step == 1u) {
                *sum += old.j;
                paired = 1;
            }
            break;
        }
        if (!old.ci || now.step - old.step > now.step - bucket->last[pick].step) pick = i;
    }
    bucket->last[pick] = now;
    spin_lock_release(&bucket->lock);
    return paired;
}

static void ice_observe_load(uintptr_t key, uintptr_t ci, const unsigned char *rows, float sq)
{
    if (!ice_local() || !ice_enabled() || !ice_observe_mode() || !ptr_ok(ci) || !ptr_ok(key) ||
        !ptr_ok((uintptr_t)rows) || !isfinite(sq) || sq <= 0 || ice_ptr(ci, 24) != key ||
        *(const unsigned short *)(key + 0x42) != 6)
        return;
    float limit = *(const float *)(key + 0x44);
    if (!isfinite(limit) || limit <= 0) return;
    uintptr_t ends[2] = { ice_ptr(ci, 0x28), ice_ptr(ci, 0x30) };
    for (unsigned i = 0; i < 2; ++i) {
        uintptr_t body = ends[i];
        if (!ptr_ok(body) || (*(const unsigned *)(body + 0x4c) & 31) != 5) continue;
        IceIdentity id = ice_identity(body);
        if (strcmp(id.type, "Ice")) continue;
        IceLoad now = { key, ci, body, id.plant, ends[1 - i], ice_step(), sqrtf(sq), limit };
        float sum;
        int paired = ice_load_pair(&ice_load_history[ice_hash(ci) & 1023], now, &sum);
        if (sum < limit * .001f) return;
        unsigned bits[9];
        for (unsigned k = 0; k < 6; ++k)
            memcpy(bits + k, rows + 8 * k, 4);
        memcpy(bits + 6, &sq, 4);
        memcpy(bits + 7, &limit, 4);
        memcpy(bits + 8, &sum, 4);
        char line[640], *p = ice_head(line, "[IceLoad] t_ms=", body, id);
        p = scene_id(ps(p, " ci="), ci);
        p = scene_id(ps(p, " key="), key);
        p = scene_id(ps(p, " other="), now.other);
        p = pu(ps(p, " at="), now.step);
        p = pf2(ps(p, " j="), now.j);
        p = pf2(ps(p, " threshold="), limit);
        p = pu(ps(p, " over="), sq > limit * limit);
        p = pu(ps(p, " paired="), paired);
        if (paired) {
            p = pf2(ps(p, " sum2="), sum);
            p = pu(ps(p, " over2="), sum > limit);
        }
        p = ps(p, " bits=");
        for (unsigned k = 0; k < 9; ++k)
            p = px(p, bits[k], 8);
        *p = 0;
        log_line(line);
        return;
    }
}

static void ice_observe_hook(uintptr_t key, uintptr_t ci, const unsigned char *rows, float sq)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    ice_observe_load(key, ci, rows, sq);
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}
#endif
