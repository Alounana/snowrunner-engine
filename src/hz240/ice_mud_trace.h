#ifndef SR_ICE_MUD_TRACE_H
#define SR_ICE_MUD_TRACE_H

/* ICE-32. Only numeric correlation IDs survive callbacks. Native texture
 * references are printed as opaque tokens and never retained or followed. */
static volatile LONG ice_mud_serial;
static volatile LONG ice_mud_pending[256];

static int ice_mud_region(unsigned key)
{
    unsigned x = key & 65535u, z = key >> 16;
    return x >= 29 && x <= 30 && z >= 13 && z <= 14;
}

static char *ice_mud_head(char *line, const char *tag)
{
    char *p = pu(ps(line, tag), ice_step());
    p = pu(ps(p, " view="), (unsigned)ice_view_seq);
    return hz_pu64(ps(p, " ms="), GetTickCount64());
}

/* path 0 = C38F6C, 1 = terrain default, 2 = terrain lookup.
 * Reading +40 does not require chasing the pool from another thread. */
static uintptr_t ice_mud_draw(uintptr_t block, uintptr_t bound, unsigned path)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_diag_on(1) && ice_local() && ice_enabled() && ptr_ok(block)) {
        unsigned key = *(const unsigned *)(block + 80);
        if (ice_mud_region(key)) {
            uintptr_t base = *(const uintptr_t *)(block + 40);
            char line[288], *p = ice_mud_head(line, "[IceMudDraw] step=");
            p = pu(ps(p, " path="), path);
            p = pu(ps(p, " bx="), key & 65535u);
            p = pu(ps(p, " bz="), key >> 16);
            p = scene_id(ps(p, " block="), block);
            p = scene_id(ps(p, " base="), base);
            p = scene_id(ps(p, " a2="), bound);
            *p = 0;
            log_line(line);
        }
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return bound;
}

/* ICE-31 nearest texel and four controls, first and second raw bytes.
 * Refuse any layout other than the observed 256 rows of 512 bytes. */
static char *ice_mud_sample(char *p, const unsigned char *data, size_t bytes, unsigned pitch)
{
    if (!data || pitch != 512 || bytes != 256u * 512u) return ps(p, "NA");
    static const unsigned xy[][2] = { { 209, 210 }, { 193, 210 }, { 225, 210 }, { 209, 194 }, { 209, 226 } };
    for (unsigned i = 0; i < 5; ++i) {
        size_t off = xy[i][1] * pitch + xy[i][0] * 2;
        p = px(px(p, data[off], 2), data[off + 1], 2);
    }
    return p;
}

/* The same native slot cannot be reused until D27880 releases it.
 * Drain IDs even when tracing is toggled off between queue and completion. */
static unsigned ice_mud_ticket(unsigned slot, int done)
{
    if (slot >= 256) return 0;
    if (done) return (unsigned)InterlockedExchange(&ice_mud_pending[slot], 0);
    LONG id = InterlockedIncrement(&ice_mud_serial);
    InterlockedExchange(&ice_mud_pending[slot], id);
    return (unsigned)id;
}

static void ice_mud_transfer(uintptr_t callback, const unsigned char *data, size_t bytes, unsigned pitch)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ptr_ok(callback)) {
        unsigned slot = *(const unsigned *)(callback + 8);
        unsigned id = ice50_armed && data
                          ? (slot < 256 ? (unsigned)InterlockedCompareExchange(&ice_mud_pending[slot], 0, 0) : 0)
                          : ice_mud_ticket(slot, data != NULL);
        if (ice_diag_on(1) && ice_local() && ice_enabled()) {
            char line[320], *p = ice_mud_head(line, data ? "[IceMudCopy] step=" : "[IceMudQueue] step=");
            p = pu(ps(p, " id="), id);
            p = pu(ps(p, " slot="), slot);
            p = scene_id(ps(p, " base="), *(const uintptr_t *)(callback + 16));
            p = scene_id(ps(p, " src="), *(const uintptr_t *)(callback + 24));
            if (!data) p = pu(ps(p, " alt="), pitch);
            if (data) {
                p = hz_pu64(ps(p, " bytes="), bytes);
                p = pu(ps(p, " pitch="), pitch);
                p = ice_mud_sample(ps(p, " raw="), data, bytes, pitch);
            }
            *p = 0;
            log_line(line);
        }
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

/* Claim the ticket before native publication, log only after publication.
 * A subsequent queue can already own this slot when the second call runs. */
static unsigned ice50_done(unsigned slot, uintptr_t base, unsigned id, unsigned published)
{
    if (!ice50_armed) return 0;
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (!published) {
        id = ice_mud_ticket(slot, 1);
    } else if (ice_diag_on(1) && ice_local() && ice_enabled()) {
        char line[256], *p = ice_mud_head(line, "[IceMudDone] step=");
        p = pu(ps(p, " id="), id);
        p = pu(ps(p, " slot="), slot);
        p = scene_id(ps(p, " base="), base);
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return id;
}
#endif
