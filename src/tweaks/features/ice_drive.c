#include "../tweaks_internal.h"
#include "../../sr_core/sr_ice_frame.h"

/* StActions: cancel only the net opposing normal impulse. The solver
 * retains ownership of load, lateral force, friction and breakage. */
float ice_drag_limit(const TruckFrameSnapshot *s)
{
    if (!g_enabled || twk_offroad_baseline_active() || s->handbrake || !(fabsf(s->brake) <= .01f) ||
        !(fabsf(s->v_fwd) > 1 && fabsf(s->v_fwd) < 100 && s->dt > 0 && s->dt <= .05f) || !ptr_ok(s->main_body))
        return 0;
    float inv = twk_body_inv_mass(s->main_body);
    return inv > 0 && isfinite(inv) ? 19.62f * s->dt / inv : 0;
}

void ice_drag_return(uintptr_t chassis, float x, float z, float impulse)
{
    uintptr_t motion = chassis + OFF_BODY_MOTION, vt = sr_rd_ptr(motion, 0);
    if (!ptr_ok(vt)) return;
    uintptr_t fn = sr_rd_ptr(vt, OFF_MOTION_VT_APPLY_LIN);
    if (!ptr_ok(fn)) return;
    __attribute__((aligned(16))) float j[4] = { x * impulse, 0, z * impulse, 0 };
    ((hk_apply_imp_fn)fn)((void *)motion, j);
}

/* C42AFB, before PushShare. frame[0..3] is the local XMM5 spill, followed
 * by torque * dt, speed blend and this call's throttle and brake. Never
 * publish synthetic ground/load or write back to the wheel. */
static void ice_drive_hook_impl(uintptr_t action, uintptr_t wheel, float *frame)
{
    if (!__atomic_load_n(&g_ice_drive_support, __ATOMIC_ACQUIRE) || !g_enabled || !g_on[G_PUSH_SHARE] ||
        !ptr_ok(action) || !ptr_ok(wheel) || !frame || twk_offroad_baseline_active())
        return;
    if (frame[0] != 0 || frame[1] != 0 || frame[2] != 0 || frame[3] != 0 ||
        !(frame[4] > 0 && frame[4] < 1e7f && frame[5] > 0 && frame[5] <= 1 && frame[6] > .05f && frame[6] <= 1.01f &&
          fabsf(frame[7]) <= .01f))
        return;
    if (twk_act_gear(action) < 1 || sr_rd_u8(action, OFF_ACT_HANDBRAKE) || sr_rd_u8(wheel, OFF_WHEEL_GROUNDED) ||
        !(sr_rd_f32(wheel, OFF_WHEEL_TORQUE) > 0))
        return;
    uintptr_t truck = twk_act_truck(action);
    if (!ptr_ok(truck) || twk_truck_is_remote(truck) || twk_truck_is_trailer(truck) || !twk_truck_is_player(truck))
        return;

    uintptr_t chassis = sr_rd_ptr(wheel, OFF_WHEEL_CHASSIS_BODY);
    if (!ptr_ok(chassis)) return;
    const float *forward = (const float *)(chassis + OFF_BODY_XFORM_C0);
    const float *velocity = twk_body_linvel(chassis);
    float x = sr_rd_f32(wheel, OFF_WHEEL_FORWARD), z = sr_rd_f32(wheel, OFF_WHEEL_FORWARD + 8);
    float len2 = x * x + z * z;
    if (!(len2 > .64f && len2 <= 1.02f && x * forward[0] + z * forward[2] > .6f &&
          velocity[0] * forward[0] + velocity[2] * forward[2] > 3.f))
        return;
    float load = ride_ice_support_load(sr_rd_ptr(wheel, OFF_WHEEL_WHEEL_BODY));
    if (!(load > 0 && load < 1e7f)) return;

    /* DRIVE_reaction = DRIVE_dt / 2. Unit load is the native ceiling.
     * Also limit the replacement by this wheel's solved upward impulse.
     * The original speed blend and configured split still follow. */
    float scale = .5f * fminf(frame[4], load) / sqrtf(len2);
    frame[0] = x * scale;
    frame[2] = z * scale;
}

TWK_HOOK_WRAP_VOID(ice_drive_hook, (uintptr_t action, uintptr_t wheel, float *frame), (action, wheel, frame))
