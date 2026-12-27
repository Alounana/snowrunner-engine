static uint64_t batch_truck;
static unsigned char __fastcall batch_member(uintptr_t cls, const void *ctx, uintptr_t obj, unsigned id, uint64_t *v)
{
    (void)cls;
    (void)ctx;
    (void)obj;
    *v = batch_truck;
    return id != 18;
}
static void __fastcall batch_drop(uint64_t *value)
{
    *value = 0;
}

static int test_damage_batch(void)
{
    TwkCfg saved = g_twk_cfg;
    uintptr_t *old_pool = g_ssl_strpool_ptr;
    unsigned char *get = g_ssl_get_member, *drop = g_variant_dtor;
    int bad = 0;
    damage_batch_reset();
    for (int i = 0; i < 2; ++i) {
        damage_batch_reset();
        bad |= damage_batch_filter_at(1, 0, 10, 5, 100) != 10;
        bad |= damage_batch_filter_at(1, 0, 4, 5, 600) != 0;
        bad |= damage_batch_filter_at(1, 1, 11, 5, 700) != 11;
        bad |= damage_batch_filter_at(1, 0, 8, 5, 1100 + i) != 8 * i;
        bad |= damage_batch_filter_at(1, 1, 12, 5, 1200) != 1;
    }
    damage_batch_reset();
    bad |= damage_batch_filter(1,4,6,5) != 6 || damage_batch_filter(1,4,6,5) != 0;
    bad |= damage_batch_filter(1,0,5,5) != 5 || damage_batch_filter(1,0,7,5) != 2;
    bad |= damage_batch_filter(2,0,7,5) != 7 || damage_batch_filter(1,4,26,5) != 20;
    bad |= damage_batch_filter(1,1,3,5) != 0 || damage_batch_filter(1,1,3,5) != 0;
    bad |= damage_batch_filter(1,2,3,0) != 3 || damage_batch_filter(1,2,3,0) != 0;

    const uint64_t integer = 1ULL<<48, object = 32ULL<<48;
    uint32_t code[1103] = {0}, name = sizeof("TruckDamageHandler");
    const uint32_t wheel[] = {0x80000e06,0x80000028,0x80001435,0x80000008,0x80000204,0x80019f0d,0x7fffe43b};
    const uint32_t direct[] = {0x8000040a,0x80000024,0x7fffef07,0x80000008,0x80000204,0x80019f0d,0x7fffef3b};
    const uint32_t drain[] = {0x80000501,0x80000101,0x80000107,0x80000008,0x80000104,0x8001cb0d,0x7fffff3b};
    memcpy(code+836,wheel,sizeof(wheel));
    memcpy(code+1096,direct,sizeof(direct));
    memcpy(code,drain,sizeof(drain));
    uintptr_t pool = (uintptr_t)"TruckDamageHandler\0ProcessImpacts\0VisualizeDamageDatas";
    uintptr_t cls[14]={[12]=40}, handler[8]={[3]=(uintptr_t)cls};
    uintptr_t fn[14]={[8]=(uintptr_t)&name,[9]=(uintptr_t)cls,[12]=(uintptr_t)code};
    uint64_t stack[40]={0};
    uintptr_t frame[4]={(uintptr_t)&stack[39],(uintptr_t)fn,0,0};
    uintptr_t ctx[7]={[3]=(uintptr_t)stack,[6]=(uintptr_t)frame};
    uintptr_t native[256]={[OFF_TRUCK_CHASSIS/8]=(uintptr_t)cls}, ref=(uintptr_t)native;
    uintptr_t truck[12]={[2]=1,[7]=(uintptr_t)&ref};
    stack[39]=object|(uintptr_t)handler;
    batch_truck=object|(uintptr_t)truck;
    g_ssl_strpool_ptr=&pool;
    g_ssl_get_member=(unsigned char *)&batch_member;
    g_variant_dtor=(unsigned char *)&batch_drop;
    g_on[G_DAMAGE]=1;
    g_dmg=.5f;
    g_dmg_min_threshold=10;
    for(unsigned target=1;target<=3;++target){
        frame[2]=target==3?842:1102;
        stack[19]=integer|target;
        stack[0]=integer|4;
        damage_store_hook(ctx,(unsigned)frame[2]);
        bad |= stack[0]!=integer;
        stack[0]=integer|6;
        damage_store_hook(ctx,(unsigned)frame[2]);
        bad |= stack[0]!=(integer|6);
        stack[0]=integer|7;
        damage_store_hook(ctx,(unsigned)frame[2]);
        bad |= stack[0]!=(integer|1);
    }
    name+=sizeof("ProcessImpacts");
    frame[2]=6;
    damage_store_hook(ctx,6);
    bad |= damage_batch_filter((uintptr_t)handler,3,6,5)!=6;
    name-=sizeof("ProcessImpacts");
    frame[2]=842;
    stack[0]=integer|1;
    ((unsigned char *)native)[OFF_TRUCK_IS_REMOTE]=1;
    damage_store_hook(ctx,842);
    bad |= stack[0]!=(integer|1);
    ((unsigned char *)native)[OFF_TRUCK_IS_REMOTE]=0;
    code[841]^=1;
    damage_store_hook(ctx,842);
    bad |= stack[0]!=(integer|1);
    g_ssl_strpool_ptr=old_pool;
    g_ssl_get_member=get;
    g_variant_dtor=drop;
    g_twk_cfg=saved;
    damage_batch_reset();
    printf("[unit] damage direct stores and batch peaks: %s\n", bad?"FAIL":"PASS");
    return bad;
}
