#ifndef SR_ICE50_DISTANCE_H
#define SR_ICE50_DISTANCE_H

typedef struct {
    float x0, z0, x1, z1;
} Ice50Box;

enum Ice50Reason { ICE50_DRIVE, ICE50_MAP, ICE50_RESTART };
enum Ice50Zone { ICE50_UNKNOWN, ICE50_GUARD, ICE50_NEAR, ICE50_FAR };

static int ice50_valid_box(Ice50Box b)
{
    return b.x0 <= b.x1 && b.z0 <= b.z1 && b.x0 > -1e6f && b.z0 > -1e6f && b.x1 < 1e6f && b.z1 < 1e6f;
}

/* Horizontal gap between closed footprints. Include parked vehicles and detached trailers. */
static enum Ice50Zone ice50_zone(Ice50Box target, const Ice50Box *fleet, unsigned count)
{
    if (!fleet || !count || !ice50_valid_box(target)) return ICE50_UNKNOWN;
    double nearest = 1e20;
    for (unsigned i = 0; i < count; ++i) {
        Ice50Box b = fleet[i];
        if (!ice50_valid_box(b)) return ICE50_UNKNOWN;
        double dx = b.x0 > target.x1 ? (double)b.x0 - target.x1 : target.x0 > b.x1 ? (double)target.x0 - b.x1 : 0;
        double dz = b.z0 > target.z1 ? (double)b.z0 - target.z1 : target.z0 > b.z1 ? (double)target.z0 - b.z1 : 0;
        double sq = dx * dx + dz * dz;
        if (sq < nearest) nearest = sq;
    }
    return nearest <= 100 ? ICE50_GUARD : nearest < 10000 ? ICE50_NEAR : ICE50_FAR;
}

/* Distance alone never authorizes a terrain write. */
static int ice50_candidate(enum Ice50Reason reason, enum Ice50Zone zone, int complete)
{
    if (!complete || (zone != ICE50_FAR && zone != ICE50_NEAR)) return 0;
    return reason == ICE50_MAP || reason == ICE50_RESTART || (reason == ICE50_DRIVE && zone == ICE50_FAR);
}
#endif
