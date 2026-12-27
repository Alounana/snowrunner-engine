#pragma once

/* One diagnostic hit at most per physics step, even for simultaneous cuts. */
static inline int twk_impact_step_hit(float cut_rev, float cut_vy, float cut_w)
{
    return cut_rev > 0.01f || cut_vy > 0.01f || cut_w > 0.01f;
}
