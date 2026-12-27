#include "../../src/tweaks/features/ride_frame.h"

/* Offline Havok fixtures. Keep result #0's residual different from result #1. */
static uint64_t __fastcall ride_ut_callback(void *listener,void *event)
{
    (void)listener;
    uint8_t *props=(uint8_t *)((uintptr_t *)event)[6];
    props[18]=118;
    props[19]&=~2u;
    return 47;
}

static void ride_ut_frame(uintptr_t p)
{
    for (unsigned i = 0; i < 3; ++i)
        sr_wr_f32(p, OFF_BODY_XFORM_C0 + 20 * i, 1);
}

static void ride_ut_link(uintptr_t e, uintptr_t inst, uintptr_t a, uintptr_t b, uintptr_t atom)
{
    *(uintptr_t *)e = inst;
    *(uintptr_t *)(e + 8) = *(uintptr_t *)(inst + 0x28) = a;
    *(uintptr_t *)(e + 16) = *(uintptr_t *)(inst + 0x30) = b;
    *(uintptr_t *)(e + 24) = atom;
    *(uintptr_t *)(inst + 0x60) = e;
}

#include "../../src/sr_core/sr_ice_frame.h"
static int ride_ut_ice(uintptr_t body) { return body != 0; }

static float ice_returned[4];
static void ride_ut_return(void *motion, const float *j)
{
    (void)motion;
    memcpy(ice_returned, j, sizeof ice_returned);
}

static int test_ride_diagnostics(void)
{
#define LOAD_CHECK(x)                                                                                                  \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            printf("[unit] ride diagnostics failed at %d: %s\n", __LINE__, line);                                      \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
    uint64_t wheel[100] = { 0 }, mount[100] = { 0 }, data[48] = { 0 }, entries[20] = { 0 }, instance[14] = { 0 },
             collision[14] = { 0 };
    uint64_t atom[24] = { 0 }, modifier[6] = { 0 }, slave[1] = { 0 }, event[8] = { 0 };
    float runtime[12] = { 12.5f, 987.f, -3.75f };
    uintptr_t a = (uintptr_t)wheel, b = (uintptr_t)mount, c = (uintptr_t)data, e = (uintptr_t)entries;
    uintptr_t t = (uintptr_t)atom, m = (uintptr_t)modifier;
    char line[SR_STEP_LINE_CAP] = { 0 };
    TruckFrameSnapshot s = { .now_ms = 123, .main_body = b, .fwd = { 1, 0, 0 }, .angvel = { 2, 0, -1 } };
    SuspTraceInfo tr = { .ride_count = 1, .ride_pre_vy = -1, .ride_post_vy = -.5f };
    tr.ride[0] =
        (RideSample){ .wheel_body = a, .mount = b, .constraint = c, .wheel_vy = -2, .clearance = .01f, .measured = 1 };
    ride_ut_frame(a);
    ride_ut_frame(b);
    /* x = -(0.4 + 0.05 - 0.10) = -0.35. Project both local pivots. */
    sr_wr_f32(a, OFF_BODY_POS + 4, .4f);
    sr_wr_f32(c, OFF_CON_PIVOT_A + 4, .05f);
    sr_wr_f32(c, OFF_CON_ATT1, .1f);
    sr_wr_f32(c, OFF_CON_AXIS + 4, -1);
    sr_wr_f32(c, OFF_CON_SMIN, -.3f);
    sr_wr_f32(c, OFF_CON_SMAX, .05f);
    sr_wr_f32(c, OFF_CON_K, .1f);
    sr_wr_f32(c, OFF_CON_D, .25f);
    data[4] = 2;
    *(uint16_t *)(c + 0xb0) = 9;
    *(uint16_t *)(c + 0xc0) = 8;
    wheel[OFF_BODY_CONSTR_PTR / 8] = e;
    wheel[OFF_BODY_CONSTR_CNT / 8] = 2;
    wheel[0x118 / 8] = (uintptr_t)runtime;
    wheel[0x120 / 8] = sizeof(runtime);
    ride_ut_link(e, (uintptr_t)instance, a, b, c + 0x20);
    instance[3] = c;
    entries[7] = (uintptr_t)runtime;
    entries[8] = 48;

    /* One enabled point in a capacity-two atom, with a modifier and a
     * matching slave entry on B. Normal projection must change sign. */
    ride_ut_link(e + 80, (uintptr_t)collision, a, b, m);
    slave[0] = (uintptr_t)collision;
    mount[OFF_BODY_SLAVES / 8] = (uintptr_t)slave;
    mount[OFF_BODY_SLAVE_CNT / 8] = 1;
    modifier[0] = 31;
    modifier[3] = t;
    atom[0] = 30ULL | (176ULL << 16) | (1ULL << 32) | (2ULL << 48);
    atom[1] = 32ULL << 16;
    sr_wr_f32(t, 48 + 16, -.5f);
    sr_wr_f32(t, 48 + 20, .75f);
    sr_wr_f32(b, OFF_BODY_INV_MASS, .001f);
    sr_wr_f32(t, 48 + 28, -.015f);
    sr_wr_f32(t, 112, 200);
    {
        uintptr_t old_fn = g_ice_drive_support, truck[460] = {0}, act[32] = {0}, wh[100] = {0};
        int enabled = g_enabled, push = g_on[G_PUSH_SHARE];
        uintptr_t w = (uintptr_t)wh, ac = (uintptr_t)act;
        g_enabled = g_on[G_PUSH_SHARE] = 1;
        g_ice_drive_support = (uintptr_t)ride_ut_ice;
        *(unsigned *)(b + OFF_BODY_COLL_LAYER) = 5;
        *(unsigned *)((uintptr_t)truck + OFF_TRUCK_FLAGS) = 0x200;
        act[OFF_ACT_TRUCK / 8] = (uintptr_t)truck;
        *(int *)(ac + OFF_ACT_GEAR) = 4;
        wh[OFF_WHEEL_WHEEL_BODY / 8] = a;
        wh[OFF_WHEEL_CHASSIS_BODY / 8] = b;
        sr_wr_f32(w, OFF_WHEEL_TORQUE, .2f);
        sr_wr_f32(w, OFF_WHEEL_FORWARD, 1);
        sr_wr_f32(b, OFF_BODY_LINVEL, 10);
        float f[8] = {0,0,0,0,20,1,1,0};
        LOAD_CHECK(ride_ice_support_load(a) == 150);
        TruckFrameSnapshot driving = { .main_body=b, .v_fwd=9, .dt=.005f };
        LOAD_CHECK(ice_drag_limit(&driving)>90);
        driving.brake = .5f;
        LOAD_CHECK(!ice_drag_limit(&driving));
        driving.brake = 0;
        driving.handbrake = 1;
        LOAD_CHECK(!ice_drag_limit(&driving));
        driving.handbrake = 0;
        driving.v_fwd = 0;
        LOAD_CHECK(!ice_drag_limit(&driving));
        uintptr_t table[64] = { [OFF_MOTION_VT_APPLY_LIN / 8] = (uintptr_t)ride_ut_return };
        uintptr_t *vt = (uintptr_t *)(b + OFF_BODY_MOTION), saved_vt = *vt;
        *vt = (uintptr_t)table;
        ice_drag_return(b, .6f, .8f, 20);
        *vt = saved_vt;
        LOAD_CHECK(ice_returned[0]==12 && ice_returned[1]==0 && ice_returned[2]==16 && ice_returned[3]==0);
        ice_drive_hook(ac,w,f);
        LOAD_CHECK(f[0] == 10 && !f[1] && !f[2] && !f[3]);
        f[4] = 400;
        ice_drive_hook(ac,w,f);
        LOAD_CHECK(f[0] == 10);
        f[0] = 0;
        ice_drive_hook(ac,w,f);
        LOAD_CHECK(f[0] == 75);
        for (int k=0; k<12; ++k) {
            f[0] = 0;
            f[6] = k == 0 ? 0 : 1;
            f[7] = k == 1 ? 1 : 0;
            *(unsigned char *)(w+OFF_WHEEL_GROUNDED) = k == 2;
            *(unsigned char *)(ac+OFF_ACT_HANDBRAKE) = k == 3;
            *(int *)(ac+OFF_ACT_GEAR) = k == 4 ? -1 : 4;
            sr_wr_f32(b, OFF_BODY_LINVEL, k == 5 ? 0 : 10);
            *(unsigned *)(b+OFF_BODY_COLL_LAYER) = k == 6 ? 6 : 5;
            *(unsigned char *)(t+112+19) = k == 7 ? 1 : k == 8 ? 8 : 0;
            sr_wr_f32(t,112,k == 9 ? 0 : 200);
            *(unsigned char *)((uintptr_t)truck+OFF_TRUCK_IS_REMOTE) = k == 10;
            if (k == 11) g_ice_drive_support = 0;
            ice_drive_hook(ac,w,f);
            LOAD_CHECK(!f[0] && !f[1] && !f[2]);
        }
        sr_wr_f32(b,OFF_BODY_LINVEL,0);
        *(unsigned *)(b+OFF_BODY_COLL_LAYER) = 0;
        g_ice_drive_support = old_fn;
        g_on[G_PUSH_SHARE] = push;
        g_enabled = enabled;
    }
    *(uint8_t *)(t + 112 + 18) = 5;
    offroad_prof_reset();
    RideWindow row = { 0 };
    ride_bind(0, a);
    ride_step(&tr, 0, 1, &row);
    ride_event(a, RIDE_TOI_ADDED);
    ride_event(a, RIDE_TOI_FORWARD);
    ride_event(0, RIDE_PSI);
    RideLinks links = ride_step(&tr, 1, 2, &row);
    tr.ride[0].fast_j = .125f;
    tr.ride[0].geom_changed = 4;
    tr.ride[0].geom_state = 21;
    tr.front_state = 96;
    tr.ride[0].raw_smax = tr.ride[0].stock_smax = .1f;
    tr.ride[0].wrote_smax = .098f;
    *ride_diagnostics(line, &s, &tr, links) = 0;
    char *suffix = strrchr(line, ',');
    LOAD_CHECK(suffix && strstr(suffix, ",0/0/0//") && ut_count_char(line, ',')==7);
    char *policy = line;
    for(int i=0;i<4;i++) policy=strchr(policy,',')+1;
    LOAD_CHECK((atoi(policy) & 128) != 0);
    policy[-1]=0;
    LOAD_CHECK(!strcmp(line, ",123,1/1/-1000/2000/-1000/-500/1/1/-15000/-15/0/0/0//32/10000/0/0/0/0/0/0,0/0/0/10/-2000/-50/400/100000/"
                             "250000/1250/-375/1/1/15000/-15/5/-10000/15000/0/0/0/4/125/117/100000/100000/98000"));
    int release = g_impact_frame_release;
    g_impact_frame_release = 0;
    LOAD_CHECK(ride_main_support(a)==150 && ride_main_support(b)==0);
    {
        uintptr_t vt[24] = { 0 }, bv[12] = { 0 }, collection[12] = { 0 }, hf[22] = { 0 }, saved_base = g_terrain_base;
        g_terrain_base = (uintptr_t)vt - 0x225CA38u;
        *(uint32_t *)(b + OFF_BODY_COLL_LAYER) = 1;

        mount[4] = (uintptr_t)bv;
        bv[0] = g_terrain_base + 0x23C60C8u;
        bv[2] = 1031;
        bv[6] = (uintptr_t)collection;
        collection[0] = g_terrain_base + 0x23C5D78u;
        collection[6] = (uintptr_t)hf;
        hf[0] = (uintptr_t)vt;
        hf[2] = 1036;
        hf[18] = b;
        *(int *)((uintptr_t)hf + 0x3C) = 49;
        hf[8] = 49;
        vt[21] = g_terrain_base + 0xD47740u;

        g_impact_frame_release = 1;
        sr_wr_f32(t, 64, 0);
        sr_wr_f32(t, 68, 1);
        sr_wr_f32(a, OFF_BODY_LINVEL + 4, 1);
        LOAD_CHECK(ride_main_support(a) == 0);
        sr_wr_f32(b, OFF_BODY_INV_MASS, 0);
        LOAD_CHECK(ride_main_support(a) == 200);
        {
            int old_on = g_on[G_MUD_CONTACT], old_enabled = g_enabled;
            uintptr_t model[100] = { 0 }, wh[100] = { 0 }, first = (uintptr_t)model;
            model[OFF_WMODEL_WHEEL / 8] = (uintptr_t)wh;
            wh[OFF_WHEEL_WHEEL_BODY / 8] = a;
            TruckFrameSnapshot local = { .is_player = 1, .now_ms = GetTickCount64(), .wheels_beg = (uintptr_t)&first,
                                         .wheels_end = (uintptr_t)(&first + 1) };
            offroad_prof_register_player(&local);
            g_enabled = g_on[G_MUD_CONTACT] = 1;
            LOAD_CHECK(!mud_contact_block_hook(a));
            sr_wr_f32(t, 76, .002f);
            LOAD_CHECK(!mud_contact_block_hook(a));
            sr_wr_f32(t, 76, .0021f);
            LOAD_CHECK(mud_contact_block_hook(a) && !mud_contact_block_hook(b));
            sr_wr_f32(t, 76, 0);
            *(uint8_t *)(t + 112 + 19) = 1;
            LOAD_CHECK(!mud_contact_block_hook(a));
            *(uint8_t *)(t + 112 + 19) = 8;
            LOAD_CHECK(mud_contact_block_hook(a));
            *(uint8_t *)(t + 112 + 19) = 0;
            sr_wr_f32(t, 76, -.015f);
            sr_wr_f32(b, OFF_BODY_INV_MASS, .001f);
            LOAD_CHECK(mud_contact_block_hook(a));
            g_on[G_MUD_CONTACT] = 0;
            LOAD_CHECK(!mud_contact_block_hook(a));
            sr_wr_f32(b, OFF_BODY_INV_MASS, 0);
            g_on[G_MUD_CONTACT] = old_on;
            g_enabled = old_enabled;
        }
        sr_wr_f32(a, OFF_BODY_LINVEL + 4, -1);
        LOAD_CHECK(ride_main_support(a) == 0);
        sr_wr_f32(a, OFF_BODY_LINVEL + 4, 0);
        sr_wr_f32(b, OFF_BODY_INV_MASS, .001f);
        sr_wr_f32(t, 64, -.5f);
        sr_wr_f32(t, 68, .75f);
        g_impact_frame_release = 0;
        mount[4] = 0;
        *(uint32_t *)(b + OFF_BODY_COLL_LAYER) = 0;
        g_terrain_base = saved_base;
    }
    /* Same endpoint, different extrema. The unloaded zero-code point
     * must not donate its cap to the surviving upward hit. */
    uint64_t props[2]={103,0};
    wheel[OFF_BODY_PROPS_PTR/8]=(uintptr_t)props;
    wheel[OFF_BODY_PROPS_CNT/8]=1;
    *(uint16_t *)(t+4)=2;
    sr_wr_f32(t,48+16,.6f);
    sr_wr_f32(t,48+20,-.8f);
    sr_wr_f32(t,80+16,1);
    sr_wr_f32(t,144,300);
    *ride_diagnostics(line,&s,&tr,links)=0;
    LOAD_CHECK(strstr(line,",0/0/1/") && strstr(line,"/2/0/0/1/-60000/80000/0/0/0/0/-1500/20000/5/0/16000/-12000/0|1/0/2/"));
    LOAD_CHECK(strstr(line,"/30000/0/0/0/-30000/0,"));
    sr_wr_f32(t,144,0);
    wheel[OFF_BODY_PROPS_CNT/8]=33;
    props[0]=0;
    wheel[OFF_BODY_PROPS_PTR/8]=0;
    *ride_diagnostics(line,&s,&tr,links)=0;
    LOAD_CHECK(strstr(line,"/2/0/0//-60000/") && strstr(line,"/20000/5/0/16000/-12000/0|1/0/1/"));
    wheel[OFF_BODY_PROPS_CNT/8]=0;
    uint64_t rows[18]={0};
    uintptr_t rowbuf=(uintptr_t)rows;
    rows[0]=0x2001;
    rows[1]=t+112;
    rows[4]=0x16;
    sr_wr_f32(rowbuf,32+44,111.53125f);
    rows[10]=0x14;
    LOAD_CHECK(ride_frame_rows(t,1,rowbuf,rowbuf+128)==(FRAME_LIMITED|FRAME_PLAIN));
    LOAD_CHECK(ride_frame_rows(t,0,rowbuf+32,rowbuf+128)==(FRAME_LIMITED|FRAME_PLAIN));
    LOAD_CHECK(ride_frame_rows(t,1,rowbuf,rowbuf+127)==FRAME_REJECT);
    *(uint8_t *)(t+144+19)=2;
    LOAD_CHECK(ride_frame_rows(t,1,rowbuf,rowbuf+144)==FRAME_REJECT);
    rows[4]=0x18;
    LOAD_CHECK(ride_frame_rows(t,1,rowbuf,rowbuf+144)==FRAME_PAIR);
    rows[1]+=32;
    LOAD_CHECK(ride_frame_rows(t,1,rowbuf,rowbuf+144)==FRAME_REJECT);
    *(uint16_t *)(t+4)=1;
    sr_wr_f32(t,48+16,-.5f);
    sr_wr_f32(t,48+20,.75f);
    /* Feed a resolved upward contact to the actual launch controller.
     * The chassis state must not be shared between the test cases. */
    uintptr_t vt[32]={0}, chassis[128]={0};
    vt[OFF_MOTION_VT_APPLY_LIN/8]=(uintptr_t)force_ut_apply;
    wheel[OFF_BODY_MOTION/8]=(uintptr_t)vt;
    sr_wr_f32(a, OFF_BODY_INV_MASS,.001f);
    sr_wr_f32(a,OFF_BODY_LINVEL,6);
    int saved_rise=g_impact_body_rise;
    float saved_launch=g_impact_launch_damp, saved_limit=g_impact_launch_vy_thresh;
    g_impact_launch_damp=.75f;
    g_impact_launch_vy_thresh=.4f;
    int saved_energy = g_susp_energy_stop;
    for (int run = 0; run < 20; run++) {
        int mode = run % 10;
        float direction = run < 10 ? 1.f : -1.f;
        TruckContext ctx={0};
        SuspTraceInfo trace={0};
        TruckFrameSnapshot snap={.truck=b,.chassis=(uintptr_t)chassis,.main_body=a,.dt=1.f/240,
                                 .has_body=1,.is_player=1,.handbrake=mode==4};
        g_susp_energy_stop = mode >= 8;
        trace.rally.landing = mode >= 8 ? 1 : 0;
        sr_wr_f32(a, OFF_BODY_LINVEL, direction * (mode >= 8 ? 7 : 2));
        g_impact_body_rise=mode!=1;
        float vy = mode == 2 || mode == 9 ? -.1f : mode == 7 || mode == 8 ? .8f : .36f;
        sr_wr_f32(a,OFF_BODY_LINVEL+4,vy);
        sr_wr_f32(a,OFF_BODY_XFORM_C0+4,mode==3 ? direction * .2f : 0);
        ctx.impact_damp.valid=1;
        ctx.impact_damp.last_ms=GetTickCount64();
        ctx.impact_damp.prev_vy = vy - (mode == 8 ? .37f : .22f);
        force_ut_y=0;
        *(uint8_t *)(t+112+19)=mode==6 ? 1 : 0;
        TruckContext twin=ctx;
        impact_launch_damp_step(&ctx,&snap,mode==5 ? 1 : 0,&trace);
        float original_y=force_ut_y;
        force_ut_y=0;
        SuspTraceInfo observed={0};
        observed.rally = trace.rally;
        observed.launch.enabled=1;
        impact_launch_damp_step(&twin,&snap,mode==5 ? 1 : 0,&observed);
        LOAD_CHECK(force_ut_y==original_y && trace.body_trim==observed.body_trim && trace.imp_dv==observed.imp_dv &&
                   ctx.impact_damp.prev_vy==twin.impact_damp.prev_vy && ctx.impact_damp.vy_ref==twin.impact_damp.vy_ref);
        LOAD_CHECK(observed.launch.state==2 && observed.launch.selected==trace.imp_dv);
        LOAD_CHECK(mode!=0 || (observed.launch.blocked==0 && observed.launch.candidate==trace.body_trim));
        LOAD_CHECK(mode!=7 || ((observed.launch.blocked&4096) && observed.launch.old>observed.launch.candidate));
        LOAD_CHECK(mode!=6 || (observed.launch.blocked&2048));
        LOAD_CHECK(mode!=2 || ((observed.launch.blocked&256) && isnan(observed.launch.candidate)));
        LOAD_CHECK((trace.body_trim>0)==(mode==0));
        LOAD_CHECK((force_ut_y < 0) == (mode == 0 || mode == 7 || mode == 8));
        LOAD_CHECK(mode!=7 || fabsf(trace.imp_dv-.195f)<.00001f);
        LOAD_CHECK(mode != 8 || fabsf(trace.imp_dv - .2775f) < .00001f);
    }
    g_impact_frame_release = release;
    g_susp_energy_stop = saved_energy;
    g_impact_body_rise=saved_rise;
    g_impact_launch_damp=saved_launch;
    g_impact_launch_vy_thresh=saved_limit;
    sr_wr_f32(a,OFF_BODY_INV_MASS,0);
    sr_wr_f32(b, OFF_BODY_INV_MASS, 0);
    LOAD_CHECK(ride_contact_flags((uintptr_t)event, b) == (RIDE_STATIC | RIDE_TOI_NOTIFY));
    event[4] = 1;
    LOAD_CHECK(ride_contact_flags((uintptr_t)event, b) == (RIDE_STATIC | RIDE_TOI_SOLVE_CB));
    ride_step(&tr, 1, 3, &row);
    LOAD_CHECK(!ride_observed(0) && !ride_observed(32));
    ride_event(a, RIDE_PSI);
    ride_bind(0, b);
    LOAD_CHECK(!ride_observed(0));
    /* A short result arena, new/disabled contacts and invalid counts must
     * never produce a fake force or dereference outside their container. */
    wheel[0x120 / 8] = 8;
    *(uint8_t *)(t + 112 + 19) = 9;
    tr.ride[0].measured = 0;
    tr.ride[0].skip = RIDE_COOL;
    *ride_diagnostics(line, &s, &tr, links) = 0;
    LOAD_CHECK(strstr(line, ",0/64/0/10/-2000/-50/400/100000/250000///0/0/0//768"));
    atom[1] = 0;
    LOAD_CHECK(ride_main_support(a)==0);
    *ride_diagnostics(line, &s, &tr, links) = 0;
    LOAD_CHECK(strstr(line, "/250000///0/0///2048"));
    wheel[OFF_BODY_CONSTR_CNT / 8] = 129;
    data[22] = 0;
    *ride_diagnostics(line, &s, &tr, links) = 0;
    LOAD_CHECK(strstr(line, "/-2000///100000/250000///0/0///2048"));
    tr.ride_count = 32;
    for (unsigned i = 1; i < 32; i++)
        tr.ride[i] = tr.ride[0];
    char *end = ride_diagnostics(line, &s, &tr, links);
    *end = 0;
    LOAD_CHECK(end - line <= 260 + 32 * 230 + 1060 && ut_count_char(line, '|') == 31 && ut_count_char(line, ',') == 7);
    FrameGround ground={0};
    float heading[3]={.8f,-.6f,0};
    frame_grade(&ground,heading,-1,.6f,-.8f,0,200);
    frame_grade(&ground,heading,1,1,0,0,5000);
    frame_grade(&ground,heading,1,0,1,0,20);
    LOAD_CHECK(ground.weight==160 && fabsf(ground.grade-.75f)<1e-6f);
    /* Only player transforms can publish. A delayed worker cannot stamp the new step. */
    int oldprof=g_offroad_prof,oldbaseline=g_offroad_prof_baseline;
    g_offroad_prof=1;
    g_offroad_prof_baseline=0;
    offroad_prof_reset();
    s.is_player=1;
    s.now_ms=GetTickCount64();
    offroad_prof_register_player(&s);
    uintptr_t query[10]={0};
    rows[1]=t+112;
    rows[4]=0x16;
    atom[1]=32ULL<<16;
    *(uint8_t *)(t+112+19)=0;
    uint64_t epoch=ride_frame_epoch();
    query[8]=a+OFF_BODY_XFORM_C0;
    ride_frame_build(epoch,t,(uintptr_t)query,1,rowbuf,rowbuf+80);
    ride_step(NULL,1,4,&row);
    LOAD_CHECK(!ride_observed(32));
    query[9]=b+OFF_BODY_XFORM_C0;
    ride_frame_build(epoch,t,(uintptr_t)query,1,rowbuf,rowbuf+80);
    ride_step(NULL,1,5,&row);
    LOAD_CHECK(!ride_observed(32));
    ride_frame_build(ride_frame_epoch(),t,(uintptr_t)query,1,rowbuf,rowbuf+80);
    uintptr_t listener[2]={0,b};
    event[1]=a;
    event[2]=b;
    event[4]=2;
    event[5]=t+48;
    event[6]=t+112;
    sr_wr_f32(a,OFF_BODY_INV_MASS,.001f);
    *(uint8_t *)(t+112+19)=2;
    addon_contact_cb_fn original=g_orig_addon_contact_cb;
    g_orig_addon_contact_cb=ride_ut_callback;
    LOAD_CHECK(truck_body_contact_hook(listener,event)==47);
    g_orig_addon_contact_cb=original;
    ride_step(NULL,1,6,&row);
    LOAD_CHECK(ride_observed(32)==(RIDE_DYNAMIC|RIDE_PSI|((FRAME_LIMITED|FRAME_CAP_GAME|FRAME_FLAGS_GAME)<<12)));
    g_offroad_prof=oldprof;
    g_offroad_prof_baseline=oldbaseline;
    offroad_prof_reset();
    printf("[unit] ride diagnostics PASS\n");
#undef LOAD_CHECK
    return 0;
}
