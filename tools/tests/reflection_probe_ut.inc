/* Offline controls. No live renderer or D3D device required. */
static unsigned ref_forwarded;
static void ref_mock_update(uintptr_t device, uintptr_t res, unsigned sub, uintptr_t box, const void *src,
                            unsigned pitch, unsigned depth)
{
    if (device && res == 42 && !sub && box == 9 && src == &ref_forwarded && pitch == 23 && depth == 17) ref_forwarded++;
}

static unsigned ref_bound;
static void ref_mock_bind(uintptr_t backend, unsigned mask, unsigned slot, const void *binding)
{
    uintptr_t p = (uintptr_t)binding;
    if (backend && mask == 3 && slot == 4 && sr_rd_ptr(p, 0) == 0x123400 && sr_rd_u32(p, 8) == 0 &&
        sr_rd_u32(p, 12) == REF_SIZE / 16)
        ref_bound++;
}

static int test_ref_reuse(void)
{
    static uintptr_t ctx[1640], backend[1170], table[4], vt[36], pool[4], stage[9], desc[3], effect[4];
    static unsigned char source[REF_SIZE], staging[REF_SIZE];
    uintptr_t c = (uintptr_t)ctx, cb = c + 10000, b = (uintptr_t)backend;
    uintptr_t base = (uintptr_t)&ref_mock_bind - 0x13e8fc0;
    RefPrevious p = { .valid = 1,
                      .ctx = c,
                      .backend = b,
                      .stage = (uintptr_t)stage,
                      .resource = 0x123400,
                      .pool = (uintptr_t)pool,
                      .table = (uintptr_t)table,
                      .index = 1,
                      .page = 1,
                      .desc = (uintptr_t)desc,
                      .cpu_data = (uintptr_t)staging,
                      .source = (uintptr_t)source,
                      .device = 0x100000,
                      .effect = (uintptr_t)effect,
                      .technique = 2 };
    int bad = 0;
    ctx[2] = b;
    ctx[13048 / 8] = p.effect;
    ctx[(88 * 37 + 72 + 32) / 8] = cb;
    ctx[(88 * 37 + 48) / 8] = 2;
    effect[3] = 37;
    backend[0] = (uintptr_t)vt;
    backend[0x2470 / 8] = p.device;
    vt[0x118 / 8] = (uintptr_t)&ref_mock_bind;
    ctx[1250] = 1;
    ctx[1251] = p.pool;
    ctx[1252] = p.stage;
    ctx[1254] = p.desc;
    ctx[1255] = p.source;
    desc[1] = 4ULL << 32;
    desc[2] = REF_SIZE / 4;
    pool[0] = p.table;
    pool[1] = (2ULL << 32) | 2;
    pool[2] = 1ULL << 32;
    pool[3] = (29ULL << 32) | 1;
    table[3] = p.stage;
    stage[1] = p.cpu_data;
    stage[3] = stage[7] = p.resource;
    stage[5] = stage[6] = 29;
#define TRY_BIND() ref_try_rebind(&p, cb, b, c, base)
#define MUTATE(x, mask)                                                                                                \
    do {                                                                                                               \
        (x) ^= (mask);                                                                                                 \
        if (TRY_BIND() != 0) bad = 1;                                                                                  \
        (x) ^= (mask);                                                                                                 \
    } while (0)
    ref_bound = 0;
    if (TRY_BIND() != 1 || ref_bound != 1) bad = 1;
    MUTATE(p.valid, 1);
    MUTATE(ctx[1250], 1);
    MUTATE(ctx[1257], 1);
    MUTATE(ctx[1253], 1);
    MUTATE(ctx[(88 * 37 + 48) / 8], 1);
    MUTATE(ctx[(88 * 37 + 72 + 32) / 8], 8);
    MUTATE(effect[3], 1);
    MUTATE(backend[0x2470 / 8], 8);
    MUTATE(vt[0x118 / 8], 1);
    MUTATE(table[3], 8);
    MUTATE(pool[1], 2);
    MUTATE(pool[2], 1ULL << 32);
    MUTATE(pool[3], 1);
    MUTATE(pool[3], 1ULL << 32);
    MUTATE(stage[3], 8);
    MUTATE(stage[5], 1ULL << 32);
    MUTATE(stage[6], 1);
    MUTATE(stage[7], 8);
    MUTATE(desc[1], 1ULL << 32);
    MUTATE(desc[2], 1);
    for (unsigned i = 0; i < REF_SIZE; ++i) {
        source[i] = 1;
        if (TRY_BIND() != -1) bad = 1;
        source[i] = 0;
        staging[i] = 1;
        if (TRY_BIND() != -1) bad = 1;
        staging[i] = 0;
    }
    if (ref_bound != 1 || TRY_BIND() != 1 || ref_bound != 2) bad = 1;
#undef MUTATE
#undef TRY_BIND
    printf("[unit] reflection full-slot rebind, page/offset/dirty and source guards: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_reflection_probe(void)
{
    RefCounts s = { 0 };
    RefPrevious prev = { 0 }, c = { .ctx = 1, .pool = 2, .valid = 1 };
    ref_compare(&prev, &s, &c, 0);
    c.stage++;
    ref_compare(&prev, &s, &c, 1);
    for (unsigned i = 0; i < REF_SIZE; ++i) {
        c.bytes[i] ^= 1;
        ref_compare(&prev, &s, &c, 1);
    }
    c.page++;
    ref_compare(&prev, &s, &c, 1);
    c.ctx++;
    ref_compare(&prev, &s, &c, 1);
    c.technique++;
    ref_compare(&prev, &s, &c, 1);
    ref_compare(&prev, &s, &c, 0);
    c.valid = 0;
    ref_compare(&prev, &s, &c, 1);
    c.valid = 1;
    ref_compare(&prev, &s, &c, 1);
    uintptr_t vtable[49] = { [48] = (uintptr_t)&ref_mock_update };
    uintptr_t device = (uintptr_t)vtable;
    ref_upload_hook((uintptr_t)&device, 42, 0, 9, &ref_forwarded, 23, 17);
    int bad = s.first != 6 || s.same != 1 || s.changed != REF_SIZE || s.rotated != 1 || s.broken != 4 ||
              s.missing != 1 || s.confirmed != s.first + s.same + s.changed || ref_forwarded != 1;
    printf("[unit] reflection byte equality, resets and forwarding: %s\n", bad ? "FAIL" : "PASS");
    return bad | test_ref_reuse();
}
