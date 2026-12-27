#include "../tweaks_internal.h"
#include "ride_frame.h"

/* 3AC1D0 emits an optional header, then exactly n point contributions.
 * A special second point changes the PREVIOUS opcode to 18h and adds
 * 40h bytes. 3C747E exports the resulting pair as two consecutive values.
 * Disabled points still occupy space. Never walk the trailing friction rows. */
unsigned ride_frame_rows(uintptr_t atom, int header, uintptr_t start, uintptr_t end)
{
    if (!ptr_ok(atom) || !ptr_ok(start) || !ptr_ok(end) || end <= start || *(const uint16_t *)atom != 30)
        return FRAME_REJECT;
    unsigned n = *(const uint16_t *)(atom + 4), cap = *(const uint16_t *)(atom + 6), stride = sr_rd_u8(atom, 10);
    if (!n || n > cap || cap > 128 || stride < 32 || (stride & 3) ||
        48 + cap * (32 + stride) > *(const uint16_t *)(atom + 2))
        return FRAME_REJECT;
    uintptr_t prop = atom + 48 + 32 * cap;
    if (header) {
        if (end - start < 32 || sr_rd_u8(start, 0) != 1 || sr_rd_u8(start, 1) != stride || sr_rd_ptr(start, 8) != prop)
            return FRAME_REJECT;
        start += 32;
    }
    unsigned mask = 0;
    for (unsigned i = 0; i < n; i++, prop += stride) {
        if (end - start < 48 || (sr_rd_u8(prop, 19) & 2)) return FRAME_REJECT;
        unsigned op = sr_rd_u8(start, 0);
        if (i + 1 < n && (sr_rd_u8(prop + stride, 19) & 2)) {
            if (op != 0x18 || end - start < 112) return FRAME_REJECT;
            mask |= FRAME_PAIR;
            ++i;
            prop += stride;
            start += 112;
        } else {
            int limited = sr_rd_u8(prop, 18) != 0;
            if (op != (limited ? 0x16 : 0x14)) return FRAME_REJECT;
            if (limited) {
                float limit = sr_rd_f32(start, 44);
                if (!isfinite(limit) || limit <= 0) return FRAME_REJECT;
            }
            mask |= limited ? FRAME_LIMITED : FRAME_PLAIN;
            start += 48;
        }
    }
    return mask;
}

void ride_frame_build(uint64_t epoch, uintptr_t atom, uintptr_t query, int header, uintptr_t start, uintptr_t end)
{
    /* Compare transform keys only. No access through a derived body address. */
    uintptr_t a = sr_rd_ptr(query, 0x40), b = sr_rd_ptr(query, 0x48);
    if (!(a > OFF_BODY_XFORM_C0 && offroad_prof_is_player_body(a - OFF_BODY_XFORM_C0)) &&
        !(b > OFF_BODY_XFORM_C0 && offroad_prof_is_player_body(b - OFF_BODY_XFORM_C0)))
        return;
    ride_frame_publish(epoch, ride_frame_rows(atom, header, start, end));
}

/* One vote per wheel. Only verified terrain shapes reach this point.
 * Independent of vehicle pitch. Reject wall and degenerate normals. */
void frame_grade(FrameGround *ground, const float *heading, float sign, float nx, float ny, float nz, float j)
{
    float weight = sign * ny * j;
    if (!(sign * ny > .5f && weight > ground->weight && fabsf(nx * nx + ny * ny + nz * nz - 1) < .02f)) return;
    float len = sqrtf(heading[0] * heading[0] + heading[2] * heading[2]);
    if (!(isfinite(len) && len > .001f)) return;
    ground->weight = weight;
    ground->grade = -(nx * heading[0] + nz * heading[2]) / (ny * len);
}

unsigned ride_frame_changes(unsigned entry, unsigned pre, unsigned game, unsigned post)
{
    unsigned before = entry ^ pre;
    unsigned original = pre ^ game;
    unsigned after = game ^ post;
    unsigned flags = 0;
    if (before & 255) flags |= FRAME_CAP_PRE;
    if (original & 255) flags |= FRAME_CAP_GAME;
    if (after & 255) flags |= FRAME_CAP_POST;
    if (before >> 8) flags |= FRAME_FLAGS_PRE;
    if (original >> 8) flags |= FRAME_FLAGS_GAME;
    if (after >> 8) flags |= FRAME_FLAGS_POST;
    return flags;
}

void frame_peak(FramePeaks *peaks, uintptr_t other, uintptr_t cp, uintptr_t prop, unsigned ordinal, float sign)
{
    const float *f = peaks->forward;
    float j = sr_rd_f32(prop, 0);
    float length = sqrtf(f[0] * f[0] + f[2] * f[2]);
    float forward = length > .001f ? sign * j * (sr_rd_f32(cp, 16) * f[0] + sr_rd_f32(cp, 24) * f[2]) / length : NAN;
    float up = sign * j * sr_rd_f32(cp, 20);
    FramePoint point = { peaks->self, other, cp, prop, peaks->slot, ordinal, sign, up, forward };
    if (up > peaks->up.up) peaks->up = point;
    if (forward < peaks->block.forward) peaks->block = point;
}

static float prop103(uintptr_t body)
{
    int n = sr_rd_i32(body, OFF_BODY_PROPS_CNT);
    uintptr_t list = sr_rd_ptr(body, OFF_BODY_PROPS_PTR);
    if (n < 0 || (n && !ptr_ok(list))) return NAN;
    for (int i = 0; i < n && i < 32; ++i)
        if (sr_rd_u32(list, i * 16) == 103) return 1;
    return n > 32 ? NAN : 0;
}

static unsigned owner_class(uintptr_t other, const uintptr_t *bodies, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (bodies[i] == other) return 1;
    if (ride_find(other, 32) >= 0) return 2;
    if (terrain_is_heightfield(other)) return 3;
    return 0; /* Unregistered dynamic objects could still be add-ons. */
}

static float normal_speed(uintptr_t body, const float *p)
{
    const float *v = twk_body_linvel(body), *w = (const float *)(body + OFF_BODY_ANGVEL);
    const float *com = (const float *)(body + OFF_BODY_COM);
    float x = p[0] - com[0], y = p[1] - com[1], z = p[2] - com[2];
    return (v[0] + w[1] * z - w[2] * y) * p[4] + (v[1] + w[2] * x - w[0] * z) * p[5] +
           (v[2] + w[0] * y - w[1] * x) * p[6];
}

/* At most 10 bytes including delimiter. Empty component = unavailable.
 * Keep counts on a partial scan but never emit a partial sum as zero. */
char *ride_number(char *p, float x)
{
    *p++ = '/';
    if (!(fabsf(x) < 99999992.f)) return p;
    unsigned n = (unsigned)(fabsf(x) + .5f);
    if (x < 0 && n) *p++ = '-';
    return pu(p, n);
}

/* Component zero is a role. A single ordinal can occupy both roles.
 * The peer low word is a session hint only and never an identity key. */
static char *write_peak(char *p, unsigned role, const FramePoint *v, const uintptr_t *bodies, unsigned count, int *seen)
{
    if (!v->point) return p;
    if ((*seen)++) *p++ = '|';
    p = pu(p, role);
    p = ride_number(p, v->slot);
    p = ride_number(p, v->ordinal);
    *p++ = '/';
    p = px(p, (uint32_t)v->other, 8);
    p = ride_number(p, owner_class(v->other, bodies, count));
    float inv = twk_body_inv_mass(v->other);
    p = ride_number(p, inv == 0 || inv >= .5e-8f ? inv * 1e8f : NAN);
    p = ride_number(p, sr_rd_u32(v->other, OFF_BODY_COLL_LAYER) & 31);
    p = ride_number(p, prop103(v->other));
    const float *cp = (const float *)v->point;
    for (unsigned i = 0; i < 3; ++i)
        p = ride_number(p, v->sign * cp[4 + i] * 100000);
    for (unsigned i = 0; i < 3; ++i)
        p = ride_number(p, cp[i] * 1000);
    p = ride_number(p, cp[7] * 100000);
    p = ride_number(p, sr_rd_f32(v->prop, 0) * 100);
    p = ride_number(p, sr_rd_u8(v->prop, 18));
    p = ride_number(p, sr_rd_u8(v->prop, 19));
    p = ride_number(p, v->up * 100);
    p = ride_number(p, v->forward * 100);
    return ride_number(p, v->sign * (normal_speed(v->self, cp) - normal_speed(v->other, cp)) * 1000);
}

char *frame_write(char *p, const FrameScan *scan, const SuspTraceInfo *tr, const uintptr_t *bodies, unsigned count,
                  unsigned partial)
{
    *p++ = ',';
    p = pu(p, g_susp_travel_brake | (g_impact_body_rise << 1) | (g_tflow_recovery << 2) |
                  (g_susp_fast_compression << 3) | (g_tflow_fast_carry << 4) | (g_susp_stock_return << 5) |
                  (g_tflow_front_only << 6) | 128u | (g_susp_repair_sync << 8) | (g_tflow_loss_only << 9) |
                  (g_susp_load_curve << 10) | (g_susp_split_damping << 11) | (g_susp_energy_stop << 12) |
                  (g_impact_frame_release << 13) | (g_terrain_seam_guard << 14) | (g_soil_rut_limit << 15));
    *p++ = ',';
    p = pu(p, (unsigned)(tr->flow_boost * 100000 + .5f));
    *p++ = ',';
    int seen = 0;
    if (!(partial & 1)) {
        p = write_peak(p, 0, &scan->main.up, bodies, count, &seen);
        p = write_peak(p, 1, &scan->main.block, bodies, count, &seen);
    }
    if (!(partial & 2)) {
        p = write_peak(p, 2, &scan->rest.up, bodies, count, &seen);
        p = write_peak(p, 3, &scan->rest.block, bodies, count, &seen);
    }
    *p++ = ',';
    unsigned state = tr->launch.enabled ? tr->launch.state + 1 : 0;
    p = pu(p, state);
    p = ride_number(p, partial);
    p = ride_number(p, scan->grades);
    p = ride_number(p, scan->grades >= 2 ? scan->sum_grade / scan->grades * 100000 : NAN);
    p = ride_number(p, g_orig_contact_build_jac != NULL);
    p = ride_number(p, ride_observed(32) >> 12);
    p = ride_number(p, state ? tr->launch.before * 100000 : NAN);
    p = ride_number(p, state ? tr->launch.after * 100000 : NAN);
    p = ride_number(p, state == 3 ? tr->launch.ref * 100000 : NAN);
    p = ride_number(p, state == 3 ? tr->launch.slope * 100000 : NAN);
    p = ride_number(p, state == 3 ? tr->launch.forward * 1000 : NAN);
    p = ride_number(p, state == 3 ? tr->launch.ay * 100 : NAN);
    p = ride_number(p, state == 3 ? tr->launch.old * 100000 : NAN);
    p = ride_number(p, state == 3 ? tr->launch.candidate * 100000 : NAN);
    p = ride_number(p, state == 3 ? tr->launch.selected * 100000 : NAN);
    return ride_number(p, state == 3 ? (float)tr->launch.blocked : NAN);
}
