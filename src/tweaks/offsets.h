#pragma once

/* Named SnowRunner & Havok struct byte offsets used across 240Hz physics hot paths. */

/* TRUCK* (base vehicle object) */
#define OFF_TRUCK_CHASSIS 0x60u
#define OFF_TRUCK_ACTION 0x68u
#define OFF_TRUCK_DIFF_TYPE 0xE8u
#define OFF_TRUCK_ADDONS_BEG 0x1E8u
#define OFF_TRUCK_ADDONS_END 0x1F0u
#define OFF_TRUCK_WHEELS_BEG 0x200u
#define OFF_TRUCK_WHEELS_END 0x208u
#define OFF_TRUCK_IS_REMOTE 0x74Au
#define OFF_TRUCK_FLAGS 0x768u
#define OFF_TRUCK_IS_TRAILER 0xE10u
#define OFF_TRUCK_ACT_CUR 0xF9Cu
#define OFF_TRUCK_ACT_TGT 0xFA0u

/* TruckAction* (control/drivetrain action state) */
#define OFF_ACT_TRUCK 0x30u
#define OFF_ACT_LOW_MULT 0x38u
#define OFF_ACT_IS_AUTO 0x3Cu
#define OFF_ACT_STEER_IN 0x40u
#define OFF_ACT_HANDBRAKE 0x48u
#define OFF_ACT_AWD 0x49u
#define OFF_ACT_DIFFLOCK 0x4Au
#define OFF_ACT_BASE_TQ 0x50u
#define OFF_ACT_GEARS_BEG 0x58u
#define OFF_ACT_GEARS_END 0x60u
#define OFF_ACT_GEAR 0x74u
#define OFF_ACT_STEER_RAD 0xB0u
#define OFF_ACT_DRIVE_LOAD 0xB4u
#define OFF_ACT_SHIFT_BASE 0xC0u
#define OFF_ACT_SHIFT_CUT 0xD8u
#define OFF_ACT_TQ_SCALE 0xCCu
#define OFF_ACT_SHIFT_TIMER 0xDCu
#define OFF_ACT_PENDING_GEAR 0xE0u
#define OFF_ACT_ENG_HEALTH 0xD4u

/* ChassisModel* (truck + 0x60) */
#define OFF_CHASSIS_MODEL_KEY 0x588u
#define OFF_CHASSIS_MAIN_BODY 0x230u
#define OFF_CHASSIS_MB_BEG 0x248u
#define OFF_CHASSIS_MB_END 0x250u

/* WheelModel* (entry in truck wheels vector) */
#define OFF_WMODEL_WHEEL 0x2C8u

/* WheelPhysics* (wheel = wmodel + 0x2C8) */
#define OFF_WHEEL_CHASSIS_BODY 0x10u
#define OFF_WHEEL_WHEEL_BODY 0x18u
#define OFF_WHEEL_CONSTRAINT 0x28u
#define OFF_WHEEL_CLEARANCE 0x194u
#define OFF_WHEEL_RADIUS 0x94u
#define OFF_WHEEL_RADIUS_EFF 0x98u
#define OFF_WHEEL_MAX_STEER 0xB8u
#define OFF_WHEEL_BASE_K 0xBCu
#define OFF_WHEEL_BASE_D 0xC0u
#define OFF_WHEEL_IGNORE_ICE 0xD1u
#define OFF_WHEEL_ACT_STATE 0xD4u
#define OFF_WHEEL_TQ_TYPE 0xE8u
#define OFF_WHEEL_STEER_DIS 0xF5u
#define OFF_WHEEL_TORQUE 0x110u
#define OFF_WHEEL_FORWARD 0x148u
#define OFF_WHEEL_AXLE 0x154u
#define OFF_WHEEL_UP 0x160u
#define OFF_WHEEL_ANGVEL 0x16Cu
#define OFF_WHEEL_MUD_DEPTH 0x178u
#define OFF_WHEEL_WATER_DEPTH 0x17Cu
#define OFF_WHEEL_GROUNDED 0x1A4u
#define OFF_WHEEL_AVG_MASS 0x1B4u
#define OFF_WHEEL_ON_ICE 0x1C0u
#define OFF_WHEEL_ASPHALT 0x1C8u
#define OFF_WHEEL_DIG_FLAGS 0x1D4u

/* hkpRigidBody* */
#define OFF_BODY_COLL_LAYER 0x4Cu
#define OFF_BODY_PROPS_PTR 0xB8u
#define OFF_BODY_PROPS_CNT 0xC0u
#define OFF_BODY_CONSTR_PTR 0xF8u
#define OFF_BODY_CONSTR_CNT 0x100u
#define OFF_BODY_SLAVES 0x108u
#define OFF_BODY_SLAVE_CNT 0x110u
#define OFF_BODY_MOTION 0x150u
#define OFF_BODY_MOTION_TYPE 0x160u
#define OFF_BODY_XFORM_C0 0x170u
#define OFF_BODY_XFORM_C1 0x180u
#define OFF_BODY_XFORM_C2 0x190u
#define OFF_BODY_POS 0x1A0u
#define OFF_BODY_COM 0x1C0u
#define OFF_BODY_INV_MASS 0x22Cu
#define OFF_BODY_LINVEL 0x230u
#define OFF_BODY_ANGVEL 0x240u

/* hkpWheelConstraintData* */
#define OFF_CON_PIVOT_A 0x60u
#define OFF_CON_AXIS 0x70u
#define OFF_CON_ATT 0xA0u
#define OFF_CON_ATT1 0xA4u
#define OFF_CON_SMIN 0xB4u
#define OFF_CON_SMAX 0xB8u
#define OFF_CON_K 0xC4u
#define OFF_CON_D 0xC8u

/* hkpMotion vtable offsets */
#define OFF_MOTION_VT_INERTIA 0x48u
#define OFF_MOTION_VT_SET_AV 0xA0u
#define OFF_MOTION_VT_APPLY_LIN 0xB8u
#define OFF_MOTION_VT_APPLY_POINT 0xC0u
#define OFF_MOTION_VT_APPLY_ANG 0xC8u

/* ------------------------------------------------------------------ */
/* Zero-overhead typed accessors (use after ptr_ok() validation)      */
/* ------------------------------------------------------------------ */
static inline unsigned char sr_rd_u8(uintptr_t base, size_t off)
{
    return *(const unsigned char *)(base + off);
}

static inline uint32_t sr_rd_u32(uintptr_t base, size_t off)
{
    return *(const uint32_t *)(base + off);
}

static inline int32_t sr_rd_i32(uintptr_t base, size_t off)
{
    return *(const int32_t *)(base + off);
}

static inline float sr_rd_f32(uintptr_t base, size_t off)
{
    return *(const float *)(base + off);
}

static inline uintptr_t sr_rd_ptr(uintptr_t base, size_t off)
{
    return *(const uintptr_t *)(base + off);
}

static inline void sr_wr_f32(uintptr_t base, size_t off, float v)
{
    *(float *)(base + off) = v;
}

static inline uintptr_t twk_truck_chassis(uintptr_t truck)
{
    return sr_rd_ptr(truck, OFF_TRUCK_CHASSIS);
}

static inline uintptr_t twk_truck_action(uintptr_t truck)
{
    return sr_rd_ptr(truck, OFF_TRUCK_ACTION);
}

static inline uintptr_t twk_chassis_main_body(uintptr_t chassis)
{
    return sr_rd_ptr(chassis, OFF_CHASSIS_MAIN_BODY);
}

static inline unsigned char twk_truck_is_remote(uintptr_t truck)
{
    return sr_rd_u8(truck, OFF_TRUCK_IS_REMOTE);
}

static inline unsigned char twk_truck_is_trailer(uintptr_t truck)
{
    return sr_rd_u8(truck, OFF_TRUCK_IS_TRAILER);
}

static inline int twk_truck_is_player(uintptr_t truck)
{
    return (sr_rd_u32(truck, OFF_TRUCK_FLAGS) & 0x200u) != 0u;
}

static inline uintptr_t twk_act_truck(uintptr_t action)
{
    return sr_rd_ptr(action, OFF_ACT_TRUCK);
}

static inline int32_t twk_act_gear(uintptr_t action)
{
    return sr_rd_i32(action, OFF_ACT_GEAR);
}

static inline const float *twk_body_linvel(uintptr_t body)
{
    return (const float *)(body + OFF_BODY_LINVEL);
}

static inline const float *twk_body_angvel(uintptr_t body)
{
    return (const float *)(body + OFF_BODY_ANGVEL);
}

static inline const float *twk_body_pos(uintptr_t body)
{
    return (const float *)(body + OFF_BODY_POS);
}

static inline float twk_body_inv_mass(uintptr_t body)
{
    return sr_rd_f32(body, OFF_BODY_INV_MASS);
}
