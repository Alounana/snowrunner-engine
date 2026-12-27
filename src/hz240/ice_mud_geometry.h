#ifndef SR_ICE_MUD_GEOMETRY_H
#define SR_ICE_MUD_GEOMETRY_H

/* Type 0 only. Never resolve a game pointer from a later callback. */
typedef struct {
    float x, z;
    unsigned c;
} MudVertex;
typedef struct {
    unsigned view, gen, seq, depth;
    uintptr_t body;
    MudVertex world[6];
} MudStamp;
typedef struct {
    MudVertex p[6];
    unsigned short ix[18];
    unsigned seq;
} MudMesh;
typedef struct {
    unsigned count, clips, partial;
    float rect[32][4];
    MudMesh mesh[32];
} MudGeometry;
static struct {
    LONG lock;
    unsigned seq;
    MudStamp stamps[96];
} mud_inputs;

static int mud_match(const MudStamp *s, const MudMesh *m, const float *bounds)
{
    for (unsigned k = 0; k < 6; k++) {
        float x = (s->world[k].x - bounds[0]) * 255 / bounds[2];
        float z = (s->world[k].z - bounds[1]) * 255 / bounds[3];
        if (!(fabsf(x - m->p[k].x) < .002f && fabsf(z - m->p[k].z) < .002f) || s->world[k].c != m->p[k].c) return 0;
    }
    return 1;
}

static void mud_geometry(MudGeometry *g, uintptr_t tile, const float *bounds, unsigned view, unsigned gen,
                         unsigned flags)
{
    uintptr_t start = ice_ptr(tile, 224), end = ice_ptr(tile, 232);
    if ((flags & 3) == 1 && ptr_ok(start) && end > start) {
        size_t n = (end - start) / 16;
        g->clips = n > 32 ? 32 : (unsigned)n;
        if (n > 32) g->partial |= 1;
        memcpy(g->rect, (const void *)start, g->clips * 16);
    }
    uintptr_t v = ice_ptr(tile, 8), ve = ice_ptr(tile, 16), i = ice_ptr(tile, 32), ie = ice_ptr(tile, 40);
    if (i == ie) return;
    if (!ptr_ok(i) || !ptr_ok(v) || ve <= v || ie <= i || (ve - v) % 120 || (ie - i) % 36 ||
        (ve - v) / 120 != (ie - i) / 36 || !(bounds[2] > 0 && bounds[3] > 0)) {
        g->partial |= 2;
        return;
    }
    for (unsigned k = 0; k < 32 && k < (ve - v) / 120; k++) {
        MudMesh *m = &g->mesh[k];
        for (unsigned j = 0; j < 6; j++) {
            uintptr_t q = v + 120 * k + 20 * j;
            memcpy(&m->p[j], (const void *)q, 8);
            m->p[j].c = (*(const unsigned *)(q + 16) >> 16) & 255;
        }
        for (unsigned j = 0; j < 18; j++) {
            unsigned ix = *(const unsigned short *)(i + 36 * k + 2 * j);
            if (ix < 6 * k || ix >= 6 * k + 6) {
                g->partial |= 2;
                return;
            }
            m->ix[j] = (unsigned short)(ix - 6 * k);
        }
        ++g->count;
    }
    if ((ve - v) / 120 > 32) g->partial |= 2;
    spin_lock_acquire(&mud_inputs.lock);
    for (unsigned k = 0; k < g->count; k++) {
        MudMesh *m = &g->mesh[k];
        for (unsigned j = 0; j < 96; j++) {
            const MudStamp *s = &mud_inputs.stamps[j];
            if (!s->seq || s->gen != gen || view - s->view > 1 || !mud_match(s, m, bounds)) continue;
            if (m->seq) {
                m->seq = 0;
                g->partial |= 4;
                break;
            }
            m->seq = s->seq;
        }
        if (!m->seq) g->partial |= 4;
    }
    spin_lock_release(&mud_inputs.lock);
}

static float mud_cross(MudVertex a, MudVertex b, float x, float z)
{
    return (b.x - a.x) * (z - a.z) - (b.z - a.z) * (x - a.x);
}

/* Candidate coverage in the submitted vertex space. No claim about GPU
 * top-left ties, shader discard or final depth testing. */
static unsigned mud_hits(const MudMesh *m, float x, float z)
{
    unsigned mask = 0;
    for (unsigned t = 0; t < 6; t++) {
        const unsigned short *ix = m->ix + t * 3;
        MudVertex a = m->p[ix[0]], b = m->p[ix[1]], c = m->p[ix[2]];
        if (fabsf(mud_cross(a, b, c.x, c.z)) < .00001f) continue;
        float u = mud_cross(a, b, x, z), v = mud_cross(b, c, x, z), w = mud_cross(c, a, x, z);
        if ((u >= 0 && v >= 0 && w >= 0) || (u <= 0 && v <= 0 && w <= 0)) mask |= 1u << t;
    }
    return mask;
}

static void mud_coverage(const MudGeometry *g, unsigned id, unsigned index)
{
    float x = (float)(index & 255), z = (float)(index >> 8);
    unsigned rect = 0;
    for (unsigned i = 0; i < g->clips; i++) {
        const float *r = g->rect[i];
        if (x >= truncf(fminf(r[0], r[2])) && x < truncf(fmaxf(r[0], r[2])) && z >= truncf(fminf(r[1], r[3])) &&
            z < truncf(fmaxf(r[1], r[3])))
            rect |= 1u << i;
    }
    char line[512], *p = pu(ps(line, "[IceMudCover] id="), id);
    p = pu(ps(p, " pixel="), index);
    p = pu(ps(p, " partial="), g->partial);
    p = px(ps(p, " rect="), rect, 8);
    p = ps(p, " seqMask=");
    unsigned n = 0;
    for (unsigned i = 0; i < g->count; i++) {
        const MudMesh *m = &g->mesh[i];
        unsigned mask = mud_hits(m, x, z), half = mud_hits(m, x + .5f, z + .5f);
        if (!mask && !half) continue;
        if (n < 12) {
            p = pu(n ? ps(p, "/") : p, m->seq);
            p = px(ps(p, ","), mask, 2);
            p = px(ps(p, ","), half, 2);
        }
        n++;
    }
    if (!n) p = ps(p, "none");
    p = pu(ps(p, " n="), n);
    *p = 0;
    log_line(line);
}
#endif
