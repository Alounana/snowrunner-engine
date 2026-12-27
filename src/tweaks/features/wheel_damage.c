#include "../tweaks_internal.h"

/* The wheel listener has already corrected separatingSpeed and selected
 * this event. Only scale ImpactInfo.damageMult, never the speed used for
 * contact selection, duplicate replacement or the listener cooldown. */
static void wheel_damage_hook_impl(uintptr_t wheel, unsigned char *event)
{
    const float start = 8.0f;
    float full = g_wheel_damage_full_speed;
    if (!g_enabled || !g_on[G_DAMAGE] || !(full > start && full <= 60.0f) || !event || event[0x3a] != 1 ||
        !ptr_ok(wheel) || twk_offroad_baseline_active())
        return;

    float speed = *(const float *)(event + 0x28);
    float mult = *(const float *)(event + 0x34);
    if (!(speed > start && speed < full) || !isfinite(mult) || mult <= 0.0f) return;
    uintptr_t body = sr_rd_ptr(wheel, OFF_WHEEL_WHEEL_BODY);
    if (!offroad_prof_is_player_wheel(body)) return;

    float fraction = (speed - start) / (full - start);
    float out = mult * (fraction * fraction);
    *(float *)(event + 0x34) = out;

    if (g_event_log && g_offroad_prof && mult <= 1000.0f) {
        char line[192], *p = ps(line, "[WheelDamage] t_ms=");
        p = twk_pu64_bounded(p, line + sizeof(line) - 1, GetTickCount64());
        p = px(px(ps(p, " body="), (unsigned)(body >> 32), 8), (unsigned)body, 8);
        p = pf2(ps(p, " speed="), speed);
        p = pf2(ps(p, " full="), full);
        p = pf2(ps(p, " in="), mult);
        p = pf2(ps(p, " out="), out);
        *p = 0;
        log_line(line);
    }
}

TWK_HOOK_WRAP_VOID(wheel_damage_hook, (uintptr_t wheel, unsigned char *event), (wheel, event))
