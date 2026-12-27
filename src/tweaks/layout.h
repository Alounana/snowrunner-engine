#ifndef TWEAKS_LAYOUT_H
#define TWEAKS_LAYOUT_H

/* ------------------------------------------------------------------ */
/* W^X memory layout, shared constants/state, and cave handles        */
/* ------------------------------------------------------------------ */
#define TWK_CODE_PAGE_SIZE 0x3000u
#define TWK_CONST_PAGE_SIZE 0x1000u
#define TWK_STATE_PAGE_SIZE 0x1000u
#define TWK_TXN_CAP 96u

enum { S_VT_ADDON_CONTACT = S_COUNT, S_VT_ADDON_TOI = S_COUNT + 1, S_VT_WHEEL_TOI = S_COUNT + 2 };

typedef struct {
    float tilt_stall_cos;
    float tilt_unpack_cos;
    float fuel_rate;
    float fuel_hud;
    float water_dmg;
    float water_paddle_thrust;
    float water_paddle_deep;
    float awd_idle_floor;
    float awd_idle_span;
    float tow_snap_slack;
    float inv_debris_max_mass;
    float tow_assist_throttle;
    float push_share;
    float wheel_stat_soft;
    float wheel_stat_imp_cap;
    float impact_wheel_terr_cap;
    float f_one;
    float f_zero;
    float inv_water_depth;
    float water_ramp_floor;
    float water_ramp_span;
    float f_three;
    float f_two;
    float impact_hard_pen_cap;
    float phys_act_margin;
    float trailer_break_thresh;
    uint8_t dmg_tpl[5 * 0x28];
} TweaksConsts;

_Static_assert(sizeof(TweaksConsts) <= TWK_CONST_PAGE_SIZE, "TweaksConsts must fit in 4KB RW const page");

typedef struct {
    __attribute__((aligned(64))) volatile LONG hook_inflight;
} TweaksState;

_Static_assert(sizeof(TweaksState) <= TWK_STATE_PAGE_SIZE, "TweaksState must fit in 4KB RW state page");

typedef struct {
    unsigned char *cDMG;
    unsigned char *cDMG_COUPLED;
    unsigned char *cWHEEL_DAMAGE;
    unsigned char *cDAMAGE_STORE;
    unsigned char *cRECOVER;
    unsigned char *cRECOVER_LOOSE;
    unsigned char *cAUTO_STEP_UP;
    unsigned char *cWATER_PADDLE;
    unsigned char *cGEAR_PARAMS;
    unsigned char *cCRANE_IK;
    unsigned char *cQUICK_WINCH;
    unsigned char *cLOW_DRIVE, *cGEAR_COAST;
    unsigned char *cDIFFLOCK_STEP;
    unsigned char *cAWD_FUEL;
    unsigned char *cCAM_SPRING_ARM;
    unsigned char *cSMART_SHIFT, *cSHIFT_TORQUE, *cSHIFT_HANDOVER;
    unsigned char *cTOW_STUCK;
    unsigned char *cDEBRIS_IMP;
    unsigned char *cWHEEL_SOFT;
    unsigned char *cTOW_SNAP_GRACE;
    unsigned char *cTOW_STEER_TRAIL;
    unsigned char *cHGEAR_STALL;
    unsigned char *cPUSH_SHARE;
    unsigned char *cWHEEL_DIG_FPS;
    unsigned char *cSOIL_WHEEL, *cSOIL_GATE, *cSOIL_END;
    unsigned char *ref_begin, *ref_load, *ref_draw, *ref_end, *ref_upload, *ref_slot;
    unsigned char *material_cb;
    unsigned char *cSHIFT_TIRE_SCALE;
    unsigned char *cCOCKPIT_VEL;
    unsigned char *cWHEEL_CONTACT;
    unsigned char *cHIGHWAY_FRIC;
    unsigned char *cSTEER;
    unsigned char *cTIRE_FRIC;
    unsigned char *cARTIC_STEER;
    unsigned char *cSCOUT_SNORKEL;
    unsigned char *cWATER_BODY_RAMP;
    unsigned char *cCONTACT_HARD_CAP;
    unsigned char *cCONTACT_ANISO;
    unsigned char *cMUD_THRUST_GATE, *cMUD_CONTACT;
    unsigned int gear_len;
    unsigned int crane_len;
    unsigned int aniso_len;
    unsigned int toi_len;
    unsigned char *curb_first, *curb_batch;
    unsigned char *saddle_world, *saddle_export;
    unsigned char *cWHEEL_TERRAIN_TOI;
} TwkCaveSet;

typedef SrWxMem TwkMem;

static inline TweaksConsts *twk_consts(TwkMem *m)
{
    return (TweaksConsts *)(void *)m->consts;
}

static inline TweaksState *twk_state(TwkMem *m)
{
    return (TweaksState *)(void *)m->state;
}

static inline int twk_alloc_wx(unsigned char *base, const Locate *L, TwkMem *out)
{
    const unsigned char *sites[S_COUNT];
    int n = 0, i;
    for (i = 0; i < S_COUNT; i++) {
        if (L && L->s[i].site) sites[n++] = L->s[i].site;
    }
    if (!sr_wx_alloc(base, TWK_CODE_PAGE_SIZE, TWK_CONST_PAGE_SIZE, TWK_STATE_PAGE_SIZE, sites, n, out)) return 0;
    memset(out->code, 0xCC, TWK_CODE_PAGE_SIZE);
    memset(out->consts, 0, TWK_CONST_PAGE_SIZE);
    memset(out->state, 0, TWK_STATE_PAGE_SIZE);
    return 1;
}

#endif /* TWEAKS_LAYOUT_H */
