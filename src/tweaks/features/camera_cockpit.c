#include "../tweaks_internal.h"

static void static_cam_add_ray_hit(void *collector, const unsigned char *cd_body, const void *hit_info)
{
    const unsigned char *root = cd_body;
    int depth = 0;

    if (!g_orig_cam_add_hit) return;

    while (ptr_ok((uintptr_t)root) && depth < 16) {
        const unsigned char *parent = *(const unsigned char *const *)(root + 0x18);
        if (!parent) break;
        root = parent;
        depth++;
    }
    if (ptr_ok((uintptr_t)root) && root[0x28] == 1u) {
        const unsigned char *body = root + (ptrdiff_t)(*(const signed char *)(root + 0x20));
        if (ptr_ok((uintptr_t)body)) {
            unsigned char mtype = body[0x160];
            float inv_m = *(const float *)(body + 0x22C);
            if (mtype != 5u && isfinite(inv_m) && inv_m > 0.0f) return;
        }
    }
    g_orig_cam_add_hit(collector, cd_body, hit_info);
}

static void cam_raycast_static(CamRayResult *out, const float *from, const float *to, float truck_y)
{
    if (g_get_phys_mgr_fn && g_world_cast_ray_fn && g_orig_cam_add_hit && g_orig_cam_dtor) {
        void **pm = g_get_phys_mgr_fn();
        if (ptr_ok((uintptr_t)pm) && ptr_ok((uintptr_t)*pm)) {
            void *world = *(void **)((unsigned char *)(*pm) + 0x20);
            if (ptr_ok((uintptr_t)world)) {
                __attribute__((aligned(16))) unsigned char input[0x30];
                __attribute__((aligned(16))) unsigned char col[0x80];
                float *p_from = (float *)(input + 0x00);
                float *p_to = (float *)(input + 0x10);
                memset(input, 0, sizeof(input));
                p_from[0] = from[0];
                p_from[1] = from[1];
                p_from[2] = from[2];
                p_to[0] = to[0];
                p_to[1] = to[1];
                p_to[2] = to[2];
                input[0x20] = 1u;
                *(int32_t *)(input + 0x24) = 4;

                g_static_cam_vft[0] = (void *)&static_cam_add_ray_hit;
                g_static_cam_vft[1] = g_orig_cam_dtor;
                memset(col, 0, sizeof(col));
                *(void **)(col + 0x00) = (void *)g_static_cam_vft;
                *(float *)(col + 0x08) = 1.0f;
                *(float *)(col + 0x20) = 1.0f;
                *(int32_t *)(col + 0x24) = -1;
                *(int32_t *)(col + 0x30) = -1;
                *(float *)(col + 0x70) = truck_y;
                col[0x74] = 0u;

                g_world_cast_ray_fn(world, input, col);
                memset(out, 0, sizeof(*out));
                out->hit_fraction = *(const float *)(col + 0x20);
                out->root_collidable = *(void *const *)(col + 0x60);
                return;
            }
        }
    }
    g_cam_raycast_fn(out, from, to, 4, 0, truck_y);
}

static LARGE_INTEGER g_cam_prev_qpc;
static LARGE_INTEGER g_cam_freq_qpc;
static unsigned char *g_cam_last_ptr = NULL;
static float g_cam_hold_timer = 0.0f;

static void camera_spring_arm_hook_impl(unsigned char *cam, float truck_y)
{
    float *cam_pos = (float *)(cam + 0x184);
    const float *target = (const float *)(cam + 0x190);
    float *pull_state = (float *)(cam + 0x1CC);
    float dx, dy, dz, dist, inv_dist;
    float dir[3], ref_up[3], right[3], up[3], rlen;
    float min_frac, min_allowed, want_pull, cur_pull, dt;
    float from[3], to[3];
    CamRayResult res;
    int r_idx;

    dx = cam_pos[0] - target[0];
    dy = cam_pos[1] - target[1];
    dz = cam_pos[2] - target[2];
    dist = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!isfinite(dist) || dist < 0.5f || !g_cam_raycast_fn) {
        *pull_state = 0.0f;
        return;
    }

    inv_dist = 1.0f / dist;
    dir[0] = dx * inv_dist;
    dir[1] = dy * inv_dist;
    dir[2] = dz * inv_dist;

    if (fabsf(dir[1]) > 0.99f) {
        ref_up[0] = 1.0f;
        ref_up[1] = 0.0f;
        ref_up[2] = 0.0f;
    } else {
        ref_up[0] = 0.0f;
        ref_up[1] = 1.0f;
        ref_up[2] = 0.0f;
    }
    right[0] = ref_up[1] * dir[2] - ref_up[2] * dir[1];
    right[1] = ref_up[2] * dir[0] - ref_up[0] * dir[2];
    right[2] = ref_up[0] * dir[1] - ref_up[1] * dir[0];
    rlen = sqrtf(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (rlen > 1e-5f) {
        float ir = 1.0f / rlen;
        right[0] *= ir;
        right[1] *= ir;
        right[2] *= ir;
    } else {
        right[0] = 1.0f;
        right[1] = 0.0f;
        right[2] = 0.0f;
    }
    up[0] = dir[1] * right[2] - dir[2] * right[1];
    up[1] = dir[2] * right[0] - dir[0] * right[2];
    up[2] = dir[0] * right[1] - dir[1] * right[0];

    min_frac = 1.0f;
    for (r_idx = 0; r_idx < 5; r_idx++) {
        float ox = 0.0f, oy = 0.0f, oz = 0.0f;
        if (r_idx > 0) {
            float rad = g_cam_arm_radius;
            const float *axis;
            float sign;
            if (rad <= 0.001f) break;
            axis = (r_idx <= 2) ? right : up;
            sign = (r_idx & 1) ? 1.0f : -1.0f;
            ox = axis[0] * (rad * sign);
            oy = axis[1] * (rad * sign);
            oz = axis[2] * (rad * sign);
        }
        from[0] = target[0] + ox * 0.5f;
        from[1] = target[1] + oy * 0.5f;
        from[2] = target[2] + oz * 0.5f;
        to[0] = cam_pos[0] + ox;
        to[1] = cam_pos[1] + oy;
        to[2] = cam_pos[2] + oz;
        memset(&res, 0, sizeof(res));
        res.hit_fraction = 1.0f;
        cam_raycast_static(&res, from, to, truck_y);
        if (res.root_collidable != NULL && res.hit_fraction < 1.0f && res.hit_fraction >= 0.0f) {
            if (r_idx == 0 || res.hit_fraction > 0.001f) {
                float frac = (res.hit_fraction * dist - g_cam_arm_margin) * inv_dist;
                if (frac < min_frac) min_frac = frac;
            }
        }
    }

    min_allowed = g_cam_arm_min_dist * inv_dist;
    if (min_allowed > 1.0f) min_allowed = 1.0f;
    if (min_frac < min_allowed) min_frac = min_allowed;
    if (min_frac > 1.0f) min_frac = 1.0f;
    want_pull = 1.0f - min_frac;

    {
        LARGE_INTEGER now;
        if (g_cam_freq_qpc.QuadPart == 0) QueryPerformanceFrequency(&g_cam_freq_qpc);
        QueryPerformanceCounter(&now);
        if (g_cam_prev_qpc.QuadPart != 0 && g_cam_freq_qpc.QuadPart > 0) {
            dt = (float)((double)(now.QuadPart - g_cam_prev_qpc.QuadPart) / (double)g_cam_freq_qpc.QuadPart);
        } else {
            dt = 1.0f / 60.0f;
        }
        g_cam_prev_qpc = now;
        if (!isfinite(dt) || dt > 0.5f) {
            g_cam_hold_timer = 0.0f;
            if (!isfinite(dt)) dt = 1.0f / 60.0f;
        }
        if (dt < 0.001f) dt = 0.001f;
        if (dt > 0.05f) dt = 0.05f;
    }

    if (cam != g_cam_last_ptr) {
        g_cam_last_ptr = cam;
        g_cam_hold_timer = 0.0f;
    }
    cur_pull = *pull_state;
    if (!isfinite(cur_pull) || cur_pull < 0.0f) cur_pull = 0.0f;
    if (cur_pull > 1.0f) cur_pull = 1.0f;

    if (want_pull > cur_pull) {
        float alpha = 1.0f - expf(-dt / g_cam_arm_in_time);
        if (want_pull > cur_pull + 0.005f) g_cam_hold_timer = g_cam_arm_hold_time;
        cur_pull += (want_pull - cur_pull) * alpha;
    } else if (g_cam_hold_timer > 0.0f) {
        g_cam_hold_timer -= dt;
        if (g_cam_hold_timer < 0.0f) g_cam_hold_timer = 0.0f;
    } else {
        float alpha = 1.0f - expf(-dt / g_cam_arm_out_time);
        cur_pull += (want_pull - cur_pull) * alpha;
        if (cur_pull < 0.0005f) cur_pull = 0.0f;
    }

    *pull_state = cur_pull;
    if (cur_pull > 0.0f) {
        float scale = 1.0f - cur_pull;
        cam_pos[0] = target[0] + dx * scale;
        cam_pos[1] = target[1] + dy * scale;
        cam_pos[2] = target[2] + dz * scale;
    }
}

TWK_HOOK_WRAP_VOID(camera_spring_arm_hook, (unsigned char *cam, float truck_y), (cam, truck_y))

static float cockpit_cam_vel_hook_impl(unsigned char *a1, const float *step_info, float *v142_pos)
{
    float dt, dx, dy, dz;
    uintptr_t body;
    const float *lv;

    if (!ptr_ok((uintptr_t)a1) || !ptr_ok((uintptr_t)step_info) || !ptr_ok((uintptr_t)v142_pos)) return 0.0f;
    dt = step_info[2];
    if (!isfinite(dt) || dt <= 1e-6f || dt >= 0.1f) return 0.0f;
    body = *(const uintptr_t *)(a1 + 0x138);
    if (!ptr_ok(body)) return 0.0f;
    lv = (const float *)(body + OFF_BODY_LINVEL);
    if (!isfinite(lv[0]) || !isfinite(lv[1]) || !isfinite(lv[2])) return 0.0f;
    if (lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2] >= 10000.0f) return 0.0f;

    dx = lv[0] * dt;
    dy = lv[1] * dt;
    dz = lv[2] * dt;

    v142_pos[0] += dx;
    v142_pos[1] += dy;
    v142_pos[2] += dz;

    if (*(const unsigned char *)(a1 + 0x170) != 0) {
        float *st_pos = (float *)(a1 + 0x260);
        float *st_tgt = (float *)(a1 + 0x284);
        if (isfinite(st_pos[0]) && isfinite(st_pos[1]) && isfinite(st_pos[2])) {
            st_pos[0] += dx;
            st_pos[1] += dy;
            st_pos[2] += dz;
        }
        if (isfinite(st_tgt[0]) && isfinite(st_tgt[1]) && isfinite(st_tgt[2])) {
            st_tgt[0] += dx;
            st_tgt[1] += dy;
            st_tgt[2] += dz;
        }
    }
    return 0.0f;
}

TWK_HOOK_WRAP(float, cockpit_cam_vel_hook, (unsigned char *a1, const float *step_info, float *v142_pos),
              (a1, step_info, v142_pos))

void camera_cockpit_reset(void)
{
    g_cam_prev_qpc.QuadPart = 0;
    g_cam_freq_qpc.QuadPart = 0;
    g_cam_last_ptr = NULL;
    g_cam_hold_timer = 0.0f;
}
