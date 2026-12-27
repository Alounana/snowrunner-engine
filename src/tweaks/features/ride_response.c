/*
 * ride_response.c — Compression/rebound transition shaping & wheel contact response tracking
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   Part of SR_Engine's suspension redesign inspired by Next Gen Gameplay by andizla
 *   (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only); modified in SR_Engine
 *   with smooth zero-crossing compression/rebound gain floors and contact normal tracking.
 */
#include "../tweaks_internal.h"

/* Compression and rebound use the actual wheel-to-mount velocity. No state
 * or extra time constant: a fast reversal must keep the original protection. */
float ride_compression_gain(float gain, float v, float soft)
{
    if (v <= 0.0f || soft <= 0.001f) return gain;
    float blow = level_smoothstep(v, 0.20f, 0.45f);
    float floor = 0.36f + soft * (0.38f - 0.26f * blow);
    float target = gain < floor ? floor : gain;
    if (target > 1.35f) target = 1.35f + (target - 1.35f) * (1.0f - 0.50f * soft);
    return gain + level_smoothstep(v, 0.0f, 0.05f) * (target - gain);
}

float ride_rebound_gain(float v, float k, float base)
{
    if (!(base > 1e-4f && k > base && v < 0.0f)) return 1.0f;
    float ratio = k / base;
    float gain = minf_s(sqrtf(ratio), 1.85f);
    /* Remove both old cliffs (-0.02 m/s and K/base=1.05). */
    return 1.0f + (gain - 1.0f) * level_smoothstep(-v, 0.0f, 0.05f) * level_smoothstep(ratio, 1.0f, 1.10f);
}

/* One slot per original wheel-vector index. Only the physics thread changes
 * ownership and history. Contact workers never dereference a saved body.
 *
 * Upper 32 bits are a generation. Lower bits encode the largest squared
 * chord between the incoming and outgoing unit normals, biased by one to
 * distinguish an unchanged contact from an interval without terrain. */
typedef struct {
    uintptr_t body;
    uint64_t peak;
    uint64_t events;
    unsigned observed;
    RideSample prev;
} RideSlot;

/* Slot 32 collects events for the registered chassis set. Only the physics
 * thread consumes observed. A late callback cannot cross a drain epoch. */
static RideSlot g_ride[33];

static void drain_events(RideSlot *s, int linked)
{
    uint64_t old = __atomic_load_n(&s->events, __ATOMIC_RELAXED);
    uint64_t next = ((old >> 32) + 1u) << 32;
    unsigned flags = (unsigned)__atomic_exchange_n(&s->events, next, __ATOMIC_ACQ_REL);
    s->observed = linked ? flags : 0;
}

void ride_event(uintptr_t wheel_body, unsigned flags)
{
    int i = wheel_body ? ride_find(wheel_body, 32) : 32;
    if (i < 0) return;
    RideSlot *s = &g_ride[i];
    uint64_t old = __atomic_load_n(&s->events, __ATOMIC_ACQUIRE);
    uint64_t epoch = old >> 32;
    if (wheel_body && __atomic_load_n(&s->body, __ATOMIC_ACQUIRE) != wheel_body) return;
    while ((old >> 32) == epoch && (old & flags) != flags) {
        if (__atomic_compare_exchange_n(&s->events, &old, old | flags, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    }
}

/* The observation spans an original game call. Never retry in the next interval. */
uint64_t ride_frame_epoch(void)
{
    return __atomic_load_n(&g_ride[32].events, __ATOMIC_ACQUIRE) >> 32;
}

void ride_frame_publish(uint64_t epoch, unsigned changes)
{
    RideSlot *s = &g_ride[32];
    uint64_t old = __atomic_load_n(&s->events, __ATOMIC_ACQUIRE);
    uint64_t flags = (uint64_t)changes << 12;
    while ((old >> 32) == epoch && (old & flags) != flags) {
        if (__atomic_compare_exchange_n(&s->events, &old, old | flags, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    }
}

unsigned ride_observed(unsigned index)
{
    return index <= 32 ? g_ride[index].observed : 0;
}

static uint32_t ride_drain(RideSlot *s)
{
    uint64_t old = __atomic_load_n(&s->peak, __ATOMIC_RELAXED);
    uint64_t next = ((old >> 32) + 1u) << 32;
    return (uint32_t)__atomic_exchange_n(&s->peak, next, __ATOMIC_ACQ_REL);
}

void ride_bind(unsigned i, uintptr_t body)
{
    if (i >= 32) return;
    RideSlot *s = &g_ride[i];
    if (body && body == __atomic_load_n(&s->body, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&s->body, 0, __ATOMIC_RELEASE);
    ride_drain(s);
    drain_events(s, 0);
    s->prev = (RideSample){ 0 };
    __atomic_store_n(&s->body, body, __ATOMIC_RELEASE);
}

int ride_find(uintptr_t body, unsigned count)
{
    if (!body) return -1;
    for (unsigned i = 0; i < count && i < 32; i++) {
        if (__atomic_load_n(&g_ride[i].body, __ATOMIC_ACQUIRE) == body) return (int)i;
    }
    return -1;
}

void ride_contact(uintptr_t body, const float before[3], const float after[3])
{
    int i = ride_find(body, 32);
    if (i < 0) return;
    RideSlot *s = &g_ride[i];
    uint64_t old = __atomic_load_n(&s->peak, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&s->body, __ATOMIC_ACQUIRE) != body) return;
    float chord2 = 0;
    for (int k = 0; k < 3; ++k) {
        float d = after[k] - before[k];
        chord2 += d * d;
    }
    if (!(chord2 >= 0 && chord2 <= 4.001f)) return;
    uint32_t code = 1u + (uint32_t)(chord2 * 1e8f + 0.5f);
    uint64_t generation = old >> 32;
    uint64_t next = (generation << 32) | code;
    while ((old >> 32) == generation && (uint32_t)old < code) {
        if (__atomic_compare_exchange_n(&s->peak, &old, next, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    }
}

static int sample_valid(const RideSample *v, uintptr_t body)
{
    return body && v && v->wheel_body == body && v->constraint && isfinite(v->d) && v->d >= 0 && v->u >= 0 &&
           v->u <= 1 && isfinite(v->v);
}

RideLinks ride_step(const SuspTraceInfo *tr, int continuous, unsigned tick, RideWindow *row)
{
    RideLinks links = { 0 };
    drain_events(&g_ride[32], continuous);
    /* The contact interval ends at this suspension sample. It may include
     * multiple manifolds and is not proof that any one caused the response. */
    for (unsigned i = 0; i < 32; ++i) {
        RideSlot *s = &g_ride[i];
        uintptr_t body = __atomic_load_n(&s->body, __ATOMIC_ACQUIRE);
        if (!body) continue;
        uint32_t peak = ride_drain(s);
        drain_events(s, continuous);
        const RideSample *cur = tr ? &tr->ride[i] : NULL;
        if (!sample_valid(cur, body)) {
            s->prev = (RideSample){ 0 };
            continue;
        }
        RideSample prev = s->prev;
        s->prev = *cur;
        if (!continuous || prev.wheel_body != body || prev.constraint != cur->constraint || prev.mount != cur->mount)
            continue;
        links.linked |= 1u << i;
        if (peak) links.terrain |= 1u << i;
        float jump = fabsf(cur->d - prev.d);
        int low = cur->d > 0 && cur->d < 0.60f;
        int deep = low && cur->u >= 0.90f;
        row->pairs++;
        row->terrain += peak != 0;
        row->changed += peak > 1;
        row->deep += deep;
        row->risk += deep || (jump > 1.20f && (low || (prev.d > 0 && prev.d < 0.60f)));
        if (row->pairs > 1 && jump <= row->jump) continue;
        row->jump = jump;
        row->index = i;
        row->tick = tick;
        row->prev_d = prev.d;
        row->d = cur->d;
        row->v = cur->v;
        row->u = cur->u;
        row->on_terrain = peak != 0;
        row->degrees = peak > 1 ? 114.59156f * asinf(minf_s(1.0f, sqrtf((float)(peak - 1) * 2.5e-9f))) : 0;
    }
    return links;
}
