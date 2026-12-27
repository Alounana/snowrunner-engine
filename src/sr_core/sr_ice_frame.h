#ifndef SR_ICE_FRAME_H
#define SR_ICE_FRAME_H
/* Values copied during the player action. Addresses are equality tokens. */
typedef struct {
    uintptr_t body;
    float point[3];
    unsigned wheel;
    float depth, load;
    uintptr_t wheel_body;
    float normal_jf;
} SrIceTouch;

typedef struct {
    uintptr_t body;
    unsigned grounded, layers, prop119, skipped, solved;
    float share, omega, forward[7], up[7];
    float rut_load, rut_x, rut_z;
} SrIceWheel;

typedef int (*SrIceProbe)(uintptr_t wheel, uintptr_t other, const float *cp, unsigned before, unsigned after);
extern volatile uintptr_t g_ice_probe;

typedef struct {
    const SrIceWheel *wheels;
    unsigned wheel_count;
    float throttle, brake, fwd[3];
    uintptr_t truck, chassis;
    float x, z, fx, fz, speed, rear, front, width;
    unsigned count, invalid;
    float drag_limit;
    SrIceTouch touches[64];
    unsigned center_count;
    float centers[32][2];
    unsigned active, used;
    float wheel_y[32];
    struct {
        uintptr_t body;
        unsigned layer, part;
        float point[3], j;
    } pressure[64];
} SrIceFrame;

/* A solved upward impulse can precede overlap. A speculative point
 * without force is insufficient. Never turn positive separation into sink. */
static inline int sr_ice_touch_valid(unsigned flags, float gap, float up, float j)
{
    if ((flags & 8) || !(gap > -2 && gap <= .03f)) return 0;
    return gap <= 0 || (!(flags & 1) && up >= .7f && up <= 1.01f && j > 0 && j < 1e7f);
}

typedef float (*SrIcePublish)(const SrIceFrame *);
typedef int (*SrIceSupport)(uintptr_t);
typedef struct {
    uintptr_t wheel;
    float x, z;
    int bx, bz, nx, nz, mud, water;
    unsigned q, delta;
} SrIceSoil;
typedef void (*SrIceSoilPublish)(const SrIceSoil *);
extern volatile uintptr_t g_ice_soil;
extern volatile uintptr_t g_ice_drive_support;
typedef void (*SrIceLoad)(uintptr_t listener, uintptr_t body, uintptr_t props, float y, float up, unsigned phase);
extern volatile uintptr_t g_ice_load;
extern volatile uintptr_t g_ice_support;
extern volatile uintptr_t g_ice_publish;
#endif
