#ifndef SR_ICE_MUD_TRACK_H
#define SR_ICE_MUD_TRACK_H
/* ICE-61. Store only covered pixels in a small rolling set of RU0401
 * tiles. No interpolation between consecutive wheel positions. */
static const float rut_radius = .68f, rut_core = .24f;
typedef struct {
    unsigned key, step, used;
    unsigned char weight[256 * 256];
} IceRutTile;

static struct {
    LONG lock;
    unsigned gen, step, valid;
    uintptr_t terrain;
    IceRutTile tiles[12];
} ice_ruts;

/* Caller holds ice_ruts.lock. The shared boundary is sample 255 / 0. */
static IceRutTile *rut_tile(unsigned key, unsigned step, unsigned hz, int create)
{
    IceRutTile *old = NULL;
    for (unsigned i = 0; i < 12; i++) {
        IceRutTile *r = &ice_ruts.tiles[i];
        if (r->used && r->key == key && step - r->step <= hz) return r;
        if (!old || !r->used || (old->used && step - r->step > step - old->step)) old = r;
    }
    if (!create) return NULL;
    memset(old->weight, 0, sizeof old->weight);
    old->used = 1;
    old->key = key;
    old->step = step;
    return old;
}

static void rut_stamp(unsigned bx, unsigned bz, float x, float z, unsigned step, unsigned hz, unsigned gain)
{
    unsigned key = bx | (bz << 16);
    int idx = guard_index(key);
    if (idx < 0) return;
    const unsigned char *mask = guard_file->tiles[idx].pixels;
    const float pitch = 24.f / 255.f;
    float u = x - (bx * 24.f - 1008.f), v = z - (bz * 24.f - 1008.f);
    int reach = (int)(rut_radius / pitch) + 1;
    int cx = (int)(u / pitch), cz = (int)(v / pitch);
    IceRutTile *r = NULL;
    for (int j = cz - reach; j <= cz + reach; j++) {
        if ((unsigned)j >= 256) continue;
        for (int i = cx - reach; i <= cx + reach; i++) {
            if ((unsigned)i >= 256) continue;
            float dx = i * pitch - u, dz = j * pitch - v;
            float d2 = dx * dx + dz * dz;
            unsigned k = (unsigned)(j * 256 + i);
            if (d2 >= rut_radius * rut_radius || guard_class(mask, k) != 2) continue;
            float t = fminf(1.f, (rut_radius - sqrtf(d2)) / (rut_radius - rut_core));
            unsigned limit = (unsigned)(255.f * t * t * (3.f - 2.f * t) + .5f);
            if (!limit) continue;
            if (!r) r = rut_tile(key, step, hz, 1);
            r->step = step;
            unsigned value = r->weight[k];
            if (value < limit) r->weight[k] = (unsigned char)(value + gain < limit ? value + gain : limit);
        }
    }
}

static void rut_publish(const SrIceFrame *f, unsigned gen, unsigned step)
{
    if (!f->wheels || f->invalid || !f->wheel_count || f->wheel_count > 32 || f->wheel_count != f->center_count ||
        !guard_ready || guard_fault || g_ice_refreeze || g_ice_diagnostic != 2 || !ice_enabled())
        return;
    spin_lock_acquire(&ice_bridge.lock);
    uintptr_t terrain = guard_map.terrain;
    int ok =
        guard_map.matched && guard_map.gen == gen && ice_bridge.generation == gen && ice_near_valid(ice_bridge.pose);
    spin_lock_release(&ice_bridge.lock);
    if (!ok || !terrain) return;
    unsigned substeps = active_substeps(), hz = 60u * substeps;
    /* Distribute 255 levels over 11/60 seconds. Missed steps
     * earn no credit. Repeated render passes do not advance the ramp. */
    unsigned ramp = 11u * substeps, tick = step % ramp;
    unsigned gain = (tick + 1) * 255 / ramp - tick * 255 / ramp;
    spin_lock_acquire(&ice_ruts.lock);
    if (!ice_ruts.valid || ice_ruts.gen != gen || ice_ruts.terrain != terrain) {
        for (unsigned i = 0; i < 12; i++)
            ice_ruts.tiles[i].used = 0;
        ice_ruts.gen = gen;
        ice_ruts.terrain = terrain;
        ice_ruts.valid = 1;
    } else if (ice_ruts.step == step) {
        spin_lock_release(&ice_ruts.lock);
        return;
    }
    ice_ruts.step = step;
    for (unsigned i = 0; i < f->wheel_count; i++) {
        const SrIceWheel *w = &f->wheels[i];
        float x = w->rut_x, z = w->rut_z;
        if (!(w->rut_load > 0 && w->rut_load < 1e7f && fabsf(x) < 1007.f && fabsf(z) < 1007.f &&
              fabsf(x - f->centers[i][0]) < 1.5f && fabsf(z - f->centers[i][1]) < 1.5f))
            continue;
        for (unsigned bz = (unsigned)((z + 1008.f - rut_radius) / 24.f);
             bz <= (unsigned)((z + 1008.f + rut_radius) / 24.f); bz++)
            for (unsigned bx = (unsigned)((x + 1008.f - rut_radius) / 24.f);
                 bx <= (unsigned)((x + 1008.f + rut_radius) / 24.f); bx++)
                rut_stamp(bx, bz, x, z, step, hz, gain);
    }
    spin_lock_release(&ice_ruts.lock);
}

/* Snapshot before queuing the draw. Never read a future wheel stamp
 * while replaying a deferred list. */
static int rut_copy(const MudBatch *b, unsigned char *out)
{
    spin_lock_acquire(&ice_ruts.lock);
    IceRutTile *r = NULL;
    if (ice_ruts.valid && ice_ruts.gen == b->gen && ice_ruts.terrain == b->terrain)
        r = rut_tile(b->key, b->step, 60u * active_substeps(), 0);
    if (r) memcpy(out, r->weight, sizeof r->weight);
    spin_lock_release(&ice_ruts.lock);
    return r != NULL;
}
#endif
