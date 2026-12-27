#include "../tweaks_internal.h"

typedef struct {
    void *vft;
    float early_out;
    float pad0;
    float normal[4];
    float hit_fraction;
    int hit;
    int ignore_cnt;
    uintptr_t ignore_bodies[16];
} GroundRayCollector;

static void ground_ray_add_hit(void *collector_p, const unsigned char *cd_body, const void *hit_info_p)
{
    GroundRayCollector *col = (GroundRayCollector *)collector_p;
    const unsigned char *root = cd_body;
    const float *n;
    float frac, nx, ny, nz, n2, inv_n;
    int depth = 0;

    if (!ptr_ok((uintptr_t)col) || !ptr_ok((uintptr_t)cd_body) || !ptr_ok((uintptr_t)hit_info_p)) return;
    frac = *(const float *)((const unsigned char *)hit_info_p + 0x10);
    if (!(isfinite(frac) && frac >= 0.0f && frac < col->hit_fraction)) return;

    n = (const float *)hit_info_p;
    nx = n[0];
    ny = n[1];
    nz = n[2];
    if (!isfinite(nx) || !isfinite(ny) || !isfinite(nz) || ny <= 0.25f) return;

    while (ptr_ok((uintptr_t)root) && depth < 16) {
        const unsigned char *parent = *(const unsigned char *const *)(root + 0x18);
        if (!parent) break;
        root = parent;
        depth++;
    }
    if (!ptr_ok((uintptr_t)root) || root[0x28] != 1u) return;
    {
        const unsigned char *body = root + (ptrdiff_t)(*(const signed char *)(root + 0x20));
        if (!ptr_ok((uintptr_t)body)) return;
        {
            unsigned char mtype = body[0x160];
            float inv_m = *(const float *)(body + 0x22C);
            if (mtype != 5u && isfinite(inv_m) && inv_m > 0.0f) return;
        }
    }

    n2 = nx * nx + ny * ny + nz * nz;
    if (!(n2 > 1e-6f)) return;
    inv_n = 1.0f / sqrtf(n2);
    col->normal[0] = nx * inv_n;
    col->normal[1] = ny * inv_n;
    col->normal[2] = nz * inv_n;
    col->normal[3] = 0.0f;
    col->hit_fraction = frac;
    col->early_out = frac;
    col->hit = 1;
}

static void ground_ray_dtor(void *collector_p, int flags)
{
    (void)collector_p;
    (void)flags;
}

static void *g_ground_ray_vft[2] = { (void *)&ground_ray_add_hit, (void *)&ground_ray_dtor };

int cast_static_ground_down(void *world, const float *origin, float up_off, float down_off, float out_n[3])
{
    __attribute__((aligned(16))) unsigned char input[0x30];
    __attribute__((aligned(16))) GroundRayCollector col;
    float *p_from = (float *)(input + 0x00);
    float *p_to = (float *)(input + 0x10);

    if (!world || !g_world_cast_ray_fn || !origin) return 0;
    if (!isfinite(origin[0]) || !isfinite(origin[1]) || !isfinite(origin[2])) return 0;

    memset(input, 0, sizeof(input));
    p_from[0] = origin[0];
    p_from[1] = origin[1] + up_off;
    p_from[2] = origin[2];
    p_to[0] = origin[0];
    p_to[1] = origin[1] - down_off;
    p_to[2] = origin[2];
    input[0x20] = 1u;
    *(uint32_t *)(input + 0x24) = 4u;

    memset(&col, 0, sizeof(col));
    col.vft = (void *)g_ground_ray_vft;
    col.early_out = 1.0f;
    col.hit_fraction = 1.0f;
    col.hit = 0;

    g_world_cast_ray_fn(world, input, &col);
    if (col.hit && isfinite(col.normal[0]) && isfinite(col.normal[1]) && isfinite(col.normal[2])) {
        out_n[0] = col.normal[0];
        out_n[1] = col.normal[1];
        out_n[2] = col.normal[2];
        return 1;
    }
    return 0;
}

static void wall_ray_add_hit(void *collector_p, const unsigned char *cd_body, const void *hit_info_p)
{
    GroundRayCollector *col = (GroundRayCollector *)collector_p;
    const unsigned char *root = cd_body;
    const float *n;
    float frac, nx, ny, nz, n2, inv_n, ny_u;
    int depth = 0;
    int has_prop_103 = 0;

    if (!ptr_ok((uintptr_t)col) || !ptr_ok((uintptr_t)cd_body) || !ptr_ok((uintptr_t)hit_info_p)) return;
    frac = *(const float *)((const unsigned char *)hit_info_p + 0x10);
    if (!(isfinite(frac) && frac >= 0.0f && frac < col->hit_fraction)) return;

    while (ptr_ok((uintptr_t)root) && depth < 16) {
        const unsigned char *parent = *(const unsigned char *const *)(root + 0x18);
        if (!parent) break;
        root = parent;
        depth++;
    }
    if (!ptr_ok((uintptr_t)root) || root[0x28] != 1u) return;
    {
        const unsigned char *body = root + (ptrdiff_t)(*(const signed char *)(root + 0x20));
        int nprops, pi, lim;
        uintptr_t p_arr;
        if (!ptr_ok((uintptr_t)body)) return;
        if (col->ignore_cnt > 0) {
            int ii, ic = (col->ignore_cnt > 16) ? 16 : col->ignore_cnt;
            for (ii = 0; ii < ic; ii++) {
                if ((uintptr_t)body == col->ignore_bodies[ii]) return;
            }
        }
        {
            unsigned char mtype = body[0x160];
            float inv_m = *(const float *)(body + 0x22C);
            if (mtype != 5u && isfinite(inv_m) && inv_m > 0.005f) return;
        }
        nprops = *(const int *)(body + 0xC0);
        p_arr = *(const uintptr_t *)(body + 0xB8);
        if (nprops > 0 && ptr_ok(p_arr)) {
            lim = (nprops > 32) ? 32 : nprops;
            for (pi = 0; pi < lim; pi++) {
                if (*(const uint32_t *)(p_arr + (uintptr_t)pi * 16u) == 103u) {
                    has_prop_103 = 1;
                    break;
                }
            }
        }
    }

    n = (const float *)hit_info_p;
    nx = n[0];
    ny = n[1];
    nz = n[2];
    if (!isfinite(nx) || !isfinite(ny) || !isfinite(nz)) return;
    n2 = nx * nx + ny * ny + nz * nz;
    if (!(n2 > 1e-6f)) return;
    inv_n = 1.0f / sqrtf(n2);
    ny_u = fabsf(ny * inv_n);
    if (has_prop_103) {
        if (ny_u >= 0.45f) return;
    } else {
        if (ny_u >= 0.35f) return;
    }

    col->normal[0] = nx * inv_n;
    col->normal[1] = ny * inv_n;
    col->normal[2] = nz * inv_n;
    col->normal[3] = 0.0f;
    col->hit_fraction = frac;
    col->early_out = frac;
    col->hit = 1;
}

static void *g_wall_ray_vft[2] = { (void *)&wall_ray_add_hit, (void *)&ground_ray_dtor };

static int cast_static_wall_ray(void *world, const float from_p[3], const float to_p[3], const uintptr_t *ignore_bodies,
                                int ignore_cnt, float *out_frac)
{
    __attribute__((aligned(16))) unsigned char input[0x30];
    __attribute__((aligned(16))) GroundRayCollector col;
    float *p_from = (float *)(input + 0x00);
    float *p_to = (float *)(input + 0x10);
    int ii;

    if (!world || !g_world_cast_ray_fn || !from_p || !to_p) return 0;
    if (!isfinite(from_p[0]) || !isfinite(from_p[1]) || !isfinite(from_p[2]) || !isfinite(to_p[0]) ||
        !isfinite(to_p[1]) || !isfinite(to_p[2]))
        return 0;

    memset(input, 0, sizeof(input));
    p_from[0] = from_p[0];
    p_from[1] = from_p[1];
    p_from[2] = from_p[2];
    p_to[0] = to_p[0];
    p_to[1] = to_p[1];
    p_to[2] = to_p[2];
    input[0x20] = 1u;
    *(uint32_t *)(input + 0x24) = 4u;

    memset(&col, 0, sizeof(col));
    col.vft = (void *)g_wall_ray_vft;
    col.early_out = 1.0f;
    col.hit_fraction = 1.0f;
    col.hit = 0;
    if (ignore_bodies && ignore_cnt > 0) {
        int ic = (ignore_cnt > 16) ? 16 : ignore_cnt;
        col.ignore_cnt = ic;
        for (ii = 0; ii < ic; ii++)
            col.ignore_bodies[ii] = ignore_bodies[ii];
    }

    g_world_cast_ray_fn(world, input, &col);
    if (col.hit) {
        if (out_frac) *out_frac = col.hit_fraction;
        return 1;
    }
    return 0;
}

static void wall_ign_add(uintptr_t *ign, int *cnt, uintptr_t b)
{
    int i;
    if (!ptr_ok(b) || *cnt >= 16) return;
    for (i = 0; i < *cnt; i++) {
        if (ign[i] == b) return;
    }
    ign[(*cnt)++] = b;
}

static int norm3_safe(float v[3])
{
    float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    float inv;
    if (!(isfinite(l2) && l2 > 1e-6f)) return 0;
    inv = 1.0f / sqrtf(l2);
    v[0] *= inv;
    v[1] *= inv;
    v[2] *= inv;
    return 1;
}

int cast_forward_wall_blocked(void *world, uintptr_t truck, uintptr_t main_body, const float pos[3], const float c0[3],
                              const float c1[3], float dist)
{
    uintptr_t ign[16];
    int ign_cnt = 0;
    float rdir[3], from_p[3], to_p[3];
    float sx, sz, slen;

    if (!world || !g_world_cast_ray_fn || !pos || !c0 || !c1) return 0;
    wall_ign_add(ign, &ign_cnt, main_body);
    if (ptr_ok(truck)) {
        uintptr_t w_beg = *(const uintptr_t *)((const unsigned char *)truck + OFF_TRUCK_WHEELS_BEG);
        uintptr_t w_end = *(const uintptr_t *)((const unsigned char *)truck + OFF_TRUCK_WHEELS_END);
        if (ptr_ok(w_beg) && ptr_ok(w_end) && w_end > w_beg && ((w_end - w_beg) & 7u) == 0u) {
            size_t n_w = (size_t)((w_end - w_beg) >> 3), iw;
            if (n_w > 32) n_w = 32;
            for (iw = 0; iw < n_w && ign_cnt < 16; iw++) {
                uintptr_t ent = *(const uintptr_t *)(w_beg + iw * 8u);
                uintptr_t w;
                if (!ptr_ok(ent)) continue;
                w = *(const uintptr_t *)(ent + OFF_WMODEL_WHEEL);
                if (!ptr_ok(w)) continue;
                wall_ign_add(ign, &ign_cnt, *(const uintptr_t *)(w + OFF_WHEEL_CHASSIS_BODY));
                wall_ign_add(ign, &ign_cnt, *(const uintptr_t *)(w + OFF_WHEEL_WHEEL_BODY));
            }
        }
    }

    rdir[0] = c0[0];
    rdir[1] = clampf_s(c0[1], -0.25f, 0.35f);
    rdir[2] = c0[2];
    if (!norm3_safe(rdir)) {
        rdir[0] = 1.0f;
        rdir[1] = 0.0f;
        rdir[2] = 0.0f;
    }
    sx = -rdir[2];
    sz = rdir[0];
    slen = sqrtf(sx * sx + sz * sz);
    if (slen > 1e-4f) {
        sx /= slen;
        sz /= slen;
    } else {
        sx = 0.0f;
        sz = 1.0f;
    }

    from_p[0] = pos[0] + 0.85f * c1[0];
    from_p[1] = pos[1] + 0.85f * c1[1];
    from_p[2] = pos[2] + 0.85f * c1[2];
    to_p[0] = from_p[0] + dist * rdir[0];
    to_p[1] = from_p[1] + dist * rdir[1];
    to_p[2] = from_p[2] + dist * rdir[2];
    if (cast_static_wall_ray(world, from_p, to_p, ign, ign_cnt, NULL)) return 1;

    from_p[0] -= 0.60f * sx;
    from_p[2] -= 0.60f * sz;
    to_p[0] -= 0.60f * sx;
    to_p[2] -= 0.60f * sz;
    if (cast_static_wall_ray(world, from_p, to_p, ign, ign_cnt, NULL)) return 1;

    from_p[0] += 1.20f * sx;
    from_p[2] += 1.20f * sz;
    to_p[0] += 1.20f * sx;
    to_p[2] += 1.20f * sz;
    if (cast_static_wall_ray(world, from_p, to_p, ign, ign_cnt, NULL)) return 1;

    from_p[0] = pos[0] + 0.35f * c1[0];
    from_p[1] = pos[1] + 0.35f * c1[1];
    from_p[2] = pos[2] + 0.35f * c1[2];
    to_p[0] = from_p[0] + dist * rdir[0];
    to_p[1] = from_p[1] + dist * rdir[1];
    to_p[2] = from_p[2] + dist * rdir[2];
    return cast_static_wall_ray(world, from_p, to_p, ign, ign_cnt, NULL);
}
