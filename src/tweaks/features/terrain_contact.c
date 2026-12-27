#include "../tweaks_internal.h"

/* Only the three TerrainBlock shape implementations verified on the pristine image.
 * Check the outer types before reading subclass members. No game pointers survive a callback. */
static uintptr_t terrain_heightfield(uintptr_t body)
{
    uintptr_t bv, coll, hf, vt, reader;
    uint32_t layer;
    if (!g_terrain_base || !ptr_ok(body)) return 0;
    layer = *(const uint32_t *)(body + OFF_BODY_COLL_LAYER) & 31u;
    if ((layer != 1u && layer != 7u) || *(const float *)(body + OFF_BODY_INV_MASS) != 0.0f) return 0;
    bv = *(const uintptr_t *)(body + 0x20);
    if (!ptr_ok(bv) || *(const uintptr_t *)bv != g_terrain_base + 0x23C60C8u || *(const uint32_t *)(bv + 0x10) != 1031u)
        return 0;
    coll = *(const uintptr_t *)(bv + 0x30);
    if (!ptr_ok(coll) || *(const uintptr_t *)coll != g_terrain_base + 0x23C5D78u) return 0;
    hf = *(const uintptr_t *)(coll + 0x30);
    if (!ptr_ok(hf) || *(const uint32_t *)(hf + 0x10) != 1036u) return 0;
    vt = *(const uintptr_t *)hf;
    switch (vt - g_terrain_base) {
    case 0x225CA38u: reader = 0xD47740u; break;
    case 0x225CAF8u: reader = 0xD47570u; break;
    case 0x225CBB8u: reader = 0xD47670u; break;
    default: return 0;
    }
    if (*(const uintptr_t *)(vt + 0xA8) != g_terrain_base + reader || *(const int *)(hf + 0x3C) != 49 ||
        *(const int *)(hf + 0x40) != 49 || !ptr_ok(*(const uintptr_t *)(hf + 0x90)))
        return 0;
    return hf;
}

int terrain_is_heightfield(uintptr_t other)
{
    return terrain_heightfield(other) != 0;
}

/* Binomial Gaussian across the footprint, centered differences along the slope.
 * At the edge use the actual clamped distance. Bilinear interpolation of adjacent
 * stencils avoids a new step when the tire crosses a sample cell. */
static int grid_index(int i)
{
    return i < 0 ? 0 : (i > 48 ? 48 : i);
}

int terrain_gradient(uintptr_t hf, terrain_height_fn height, const float scale[3], float x, float z, float radius,
                     float grad[2])
{
    /* 0 invalid, 1 smooth, 2 usable for legacy normals and rut response
     * only. Rough patches must not suppress all contact processing. */
    int quality = 1;
    unsigned int cached = 0;
    int ix, iz, i, j, step;
    float sample[4][4], fx, fz;
    float gx = 0.0f, gz = 0.0f;
    if (!height || !scale || !grad || !isfinite(x) || !isfinite(z) || !(radius > 0.05f && radius < 5.0f) ||
        !(scale[0] > 0.01f && scale[0] < 10.0f && scale[2] > 0.01f && scale[2] < 10.0f && scale[1] > 0.0f &&
          scale[1] < 100.0f))
        return 0;
    x = clampf_s(x / scale[0], 0.0f, 48.0f);
    z = clampf_s(z / scale[2], 0.0f, 48.0f);
    ix = (int)x;
    iz = (int)z;
    fx = x - (float)ix;
    fz = z - (float)iz;
    step = (int)clampf_s(0.5f + radius * 0.9f / (scale[0] + scale[2]), 1.0f, 3.0f);

    /* Shared 4x4 samples for the usual one-cell footprint. Wide tires use
     * four independent larger stencils, preserving the same edge treatment. */
    for (j = 0; j < 2; j++) {
        for (i = 0; i < 2; i++) {
            float w = (i ? fx : 1.0f - fx) * (j ? fz : 1.0f - fz);
            float sx = 0.0f, sz = 0.0f;
            int cx = ix + i, cz = iz + j;
            int left = grid_index(cx - step), right = grid_index(cx + step);
            int back = grid_index(cz - step), front = grid_index(cz + step);
            if (w <= 0.0f) continue;
            for (int b = -1; b <= 1; b++) {
                for (int a = -1; a <= 1; a++) {
                    int r = b + 1 + j, c = a + 1 + i;
                    float y;
                    unsigned int bit = 1u << (4 * r + c);
                    if (step == 1 && (cached & bit)) {
                        y = sample[r][c];
                    } else {
                        y = height(hf, grid_index(cx + step * a), grid_index(cz + step * b)) * scale[1];
                        if (!isfinite(y)) return 0;
                        sample[r][c] = y;
                        cached |= bit;
                    }
                    sx += (float)a * (b == 0 ? 2.0f : 1.0f) * y;
                    sz += (float)b * (a == 0 ? 2.0f : 1.0f) * y;
                }
            }
            if (g_terrain_seam_guard && quality == 1) {
                /* Reject block edges and nonplanar patches. A plane, including
                 * a constant grade, has zero second and mixed differences. */
                if (cx - step < 0 || cx + step > 48 || cz - step < 0 || cz + step > 48) quality = 2;
                float tol = minf_s(.035f, .06f * radius);
                for (int k = 0; k < 3; k++) {
                    if (fabsf(sample[j + k][i] - 2 * sample[j + k][i + 1] + sample[j + k][i + 2]) > tol ||
                        fabsf(sample[j][i + k] - 2 * sample[j + 1][i + k] + sample[j + 2][i + k]) > tol)
                        quality = 2;
                }
                if (fabsf(sample[j][i] - sample[j + 2][i] - sample[j][i + 2] + sample[j + 2][i + 2]) > 2 * tol)
                    quality = 2;
            }
            gx += w * sx / (4.0f * (float)(right - left) * scale[0]);
            gz += w * sz / (4.0f * (float)(front - back) * scale[2]);
        }
    }
    grad[0] = gx;
    grad[1] = gz;
    return isfinite(gx) && isfinite(gz) ? quality : 0;
}

float terrain_blend_weight(float slope, float depth_frac)
{
    if (!isfinite(slope) || !isfinite(depth_frac)) return 0.0f;
    return (1.0f - level_smoothstep(slope, 0.75f, 1.20f)) * (1.0f - level_smoothstep(depth_frac, 0.10f, 0.25f));
}

/* Return 0 for non-terrain, 1 for a terrain contact left untouched, 2 for a changed normal. */
int terrain_contact_smooth_normal(uintptr_t other, uintptr_t wb, float *cp, float *sep, float radius, float sign,
                                  uintptr_t dirt_wheel, int persistent)
{
    uintptr_t hf = terrain_heightfield(other);
    float x = 0.0f, z = 0.0f, grad[2];
    const float *c0 = (const float *)(other + OFF_BODY_XFORM_C0);
    const float *c2 = (const float *)(other + OFF_BODY_XFORM_C2);
    const float *pos = (const float *)(other + OFF_BODY_POS);
    if (!hf) return 0;
    if (!isfinite(cp[7]) || -cp[7] >= radius * 0.25f || cp[5] * sign <= 0.20f) return 1;
    for (int k = 0; k < 3; k++) {
        x += (cp[k] - pos[k]) * c0[k];
        z += (cp[k] - pos[k]) * c2[k];
    }
    terrain_height_fn read_height = *(terrain_height_fn *)(*(const uintptr_t *)hf + 0xA8);
    int quality = terrain_gradient(hf, read_height, (const float *)(hf + 0x50), x, z, radius, grad);
    if (!quality) return 1;
    float relief = 0;
    int following = 0;
    RutProbe probe = { 0 };
    RutContact c = { hf,
                     dirt_wheel,
                     wb,
                     read_height,
                     (const float *)(hf + 0x50),
                     c0,
                     c2,
                     x,
                     z,
                     -cp[7] / radius,
                     cp[5] * sign,
                     g_offroad_prof ? &probe : NULL };
    ULONGLONG now = 0;
    if (dirt_wheel && (g_on[G_RUT_YIELD] || g_offroad_prof)) {
        now = GetTickCount64();
        relief = rut_adjust(&c, grad, now, &following);
    }
    int result = terrain_apply_gradient(other, wb, cp, sep, radius, sign, grad, persistent && quality == 1);
    if (result == 2 && relief > 0 && g_offroad_prof) rut_note_applied(relief, following);
    if (probe.reason != RUT_SKIP)
        rut_probe_contact(&c, sr_rd_u32(other, OFF_BODY_COLL_LAYER) & 31u, result, following, relief, now);
    return result;
}

/* The separating speed is (vA - vB) dot n, with n pointing from B towards A.
 * Both signs flip for a wheel in slot B. Use the wheel COM for the angular term. */
int terrain_apply_gradient(uintptr_t other, uintptr_t wb, float *cp, float *sep, float radius, float sign,
                           const float grad[2], int project)
{
    float n[3], rel[3], point_v[3];
    float len2 = 0.0f, dot = 0.0f, w, inv, new_sep = 0.0f, change = 0.0f;
    const float *c0 = (const float *)(other + OFF_BODY_XFORM_C0);
    const float *c1 = (const float *)(other + OFF_BODY_XFORM_C1);
    const float *c2 = (const float *)(other + OFF_BODY_XFORM_C2);
    const float *com = (const float *)(wb + OFF_BODY_COM);
    const float *lv = (const float *)(wb + OFF_BODY_LINVEL);
    const float *av = (const float *)(wb + OFF_BODY_ANGVEL);
    for (int k = 0; k < 3; k++)
        rel[k] = cp[k] - com[k];
    float slope2 = grad[0] * grad[0] + grad[1] * grad[1];
    w = terrain_blend_weight(sqrtf(slope2), -cp[7] / radius);
    if (!(w > 0.0f)) return 1;
    inv = 1.0f / sqrtf(1.0f + slope2);
    for (int k = 0; k < 3; k++) {
        n[k] = (c1[k] - grad[0] * c0[k] - grad[1] * c2[k]) * inv;
        dot += sign * cp[4 + k] * n[k];
    }
    /* Reject opposing or wall-like contacts, including sharp lips hidden in the stencil. */
    if (!(dot > 0.30f && dot < 1.0001f)) return 1;
    int seam = g_terrain_seam_guard && project && sep && dot > .965f && cp[7] <= 0 && cp[7] >= -.06f * radius &&
               sign * cp[5] > .72f && fabsf(cp[4] * cp[4] + cp[5] * cp[5] + cp[6] * cp[6] - 1) < .001f;
    /* Retain the original surface on a pronounced wall. Otherwise
     * fall back to the existing normal law if projection is ineligible. */
    if (g_terrain_seam_guard && sign * cp[5] < .50f && dot < .70f) return 1;
    /* The averaged slope can hide a steep lip. Fade the original surface's
     * eligibility too, so crossing the wall cutoff cannot flip the normal. */
    w *= level_smoothstep(dot, 0.30f, 0.65f) * level_smoothstep(sign * cp[5], 0.20f, 0.45f);
    for (int k = 0; k < 3; k++) {
        n[k] = (1.0f - w) * sign * cp[4 + k] + w * n[k];
        len2 += n[k] * n[k];
    }
    if (!(len2 > 0.01f && len2 < 1.01f)) return 1;
    inv = 1.0f / sqrtf(len2);
    for (int k = 0; k < 3; k++) {
        int a = (k + 1) % 3, b = (k + 2) % 3;
        n[k] *= inv;
        point_v[k] = lv[k] + av[a] * rel[b] - av[b] * rel[a];
        new_sep += point_v[k] * n[k];
        change += fabsf(sign * n[k] - cp[4 + k]);
    }
    if (!isfinite(new_sep) || change < 1e-5f || !sr_mem_is_rw((uintptr_t)(cp + 4), 3 * sizeof(float)) ||
        (sep && (!ptr_ok((uintptr_t)sep) || !sr_mem_is_rw((uintptr_t)sep, sizeof(float)))))
        return 1;
    if (seam) {
        /* Reproject the old witness separation onto the corrected axis. */
        float projection = sign * (n[0] * cp[4] + n[1] * cp[5] + n[2] * cp[6]);
        if (projection > .965f && projection <= 1.001f && sr_mem_is_rw((uintptr_t)(cp + 7), sizeof(float)))
            cp[7] *= minf_s(1, projection);
    }
    for (int k = 0; k < 3; k++)
        cp[4 + k] = sign * n[k];
    if (sep) *sep = new_sep;
    return 2;
}

static uintptr_t terrain_pair_body(uintptr_t col)
{
    /* hkpWorldObject embeds m_collidable at +0x20. Do not follow arbitrary owner offsets. */
    if (!ptr_ok(col) || *(const int8_t *)(col + 0x20) != -32) return 0;
    return col - 0x20;
}

static void add_toi_filter_hook_impl(void *sim, void *result, void *agent, void *lock)
{
    uintptr_t entry = (uintptr_t)agent;
    int filter = g_enabled && g_on[G_TERRAIN_TOI] && !twk_offroad_baseline_active();
    if ((filter || g_offroad_prof) && ptr_ok(entry)) {
        uintptr_t a = terrain_pair_body(*(const uintptr_t *)(entry + 0x18));
        uintptr_t b = terrain_pair_body(*(const uintptr_t *)(entry + 0x20));
        if (a && b) {
            uintptr_t wheel = offroad_prof_is_player_wheel(a) ? a : (offroad_prof_is_player_wheel(b) ? b : 0);
            if (wheel && terrain_is_heightfield(wheel == a ? b : a)) {
                if (filter) {
                    if (g_offroad_prof) ride_event(wheel, RIDE_TOI_FILTER);
                    if (g_offroad_prof) offroad_prof_note_terrain(1, 0);
                    return;
                }
                if (g_offroad_prof) {
                    const float *v = (const float *)(wheel + OFF_BODY_LINVEL);
                    offroad_prof_note_wheel_toi(0, 0, sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
                }
            }
            if (g_offroad_prof && g_orig_add_toi) {
                if (wheel) ride_event(wheel, RIDE_TOI_FORWARD);
                if (offroad_prof_is_player_body(a) || offroad_prof_is_player_body(b)) ride_event(0, RIDE_TOI_FORWARD);
            }
        }
    }
    if (g_orig_add_toi) g_orig_add_toi(sim, result, agent, lock);
}

TWK_HOOK_WRAP_VOID_FASTCALL(add_toi_filter_hook, (void *sim, void *result, void *agent, void *lock),
                            (sim, result, agent, lock))
