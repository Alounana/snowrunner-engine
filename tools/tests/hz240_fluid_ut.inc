/* Execute the actual templates against a synthetic wheel and frame. Compare the
 * gameplay register outputs with the observer connected and disconnected. */
static struct {
    uintptr_t body;
    uint32_t type, kind, hits;
    float v[24];
} fluid_result;
static volatile uintptr_t fluid_test_slot;

static void fluid_test_note(uintptr_t body, uint32_t type, const float *v, uint32_t kind)
{
    fluid_result.body = body;
    fluid_result.type = type;
    fluid_result.kind = kind;
    fluid_result.hits++;
    memcpy(fluid_result.v, v, (kind == 8 ? 4 : kind >= 5 ? 24 : (kind ? 3 : 6)) * sizeof(float));
}

static void fluid_test_change(uintptr_t body, uint32_t type, float *v, uint32_t kind)
{
    fluid_test_note(body, type, v, kind);
    if (kind == 8) v[2] = .5f;
    if (kind == 6 || kind == 7) v[2] = .25f;
    if (kind == 5) v[6] = .5f;
    if (!kind && v[5] > 0 && v[6] == 1 && v[7] == 0) {
        v[6] = 0.5f;
        v[7] = 0.25f;
    }
}

static const void *fluid_test_resolve(void *ctx, uint8_t target, const void *t0, const void *t1)
{
    if (target == CT_FLUID_OBSERVER) return (const void *)&fluid_test_slot;
    return resolve_cave_target_cb(ctx, target, t0, t1);
}

/* Windows x64: RCX entry, RDX aligned fixture, R8D channel. The simulated
 * jump entry has an extra 8 bytes of padding to match the game stack. */
__attribute__((naked)) static void fluid_test_run(void *entry, void *fixture, int kind)
{
    __asm__ volatile("push %rbx\n push %rbp\n push %rdi\n push %rsi\n push %r14\n sub $112, %rsp\n"
                     "movaps %xmm6, 64(%rsp)\n movaps %xmm14, 80(%rsp)\n"
                     "mov %rdx, %rbx\n mov %rdx, %rbp\n mov %rdx, %rdi\n mov %rdx, %rsi\n mov %rdx, %r14\n"
                     "movaps 64(%rbx), %xmm0\n movaps %xmm0, %xmm3\n movaps %xmm0, %xmm4\n movaps %xmm0, %xmm6\n"
                     "movaps %xmm0, %xmm1\n movaps %xmm0, 48(%rsp)\n"
                     "cmp $2, %r8d\n je 1f\n call *%rcx\n cmp $3, %r8d\n jb 3f\n movaps %xmm1, %xmm0\n jmp 2f\n 3: "
                     "test %r8d, %r8d\n jnz 2f\n movss %xmm1, 96(%rbx)\n movaps %xmm14, %xmm0\n jmp 2f\n"
                     "1: sub $8, %rsp\n call *%rcx\n add $8, %rsp\n movaps %xmm3, %xmm0\n"
                     "2: movaps %xmm0, 80(%rbx)\n movaps 48(%rsp), %xmm0\n movaps %xmm0, 112(%rbx)\n"
                     "movaps 64(%rsp), %xmm6\n movaps 80(%rsp), %xmm14\n"
                     "add $112, %rsp\n pop %r14\n pop %rsi\n pop %rdi\n pop %rbp\n pop %rbx\n ret\n");
}

static int test_fluid_templates(const HzMem *original, unsigned char *base, const Locate *loc)
{
    SrCaveTable tbl = hz_cave_table();
    HzMem mem = { 0 };
    int bad = 0;
    if (!alloc_hz_mem(base, loc, &mem)) return 1;
    *mem.consts = *original->consts;
    mem.consts->water_active = 1;
    mem.consts->mud_active = 1;
    mem.consts->wheel_water_active = mem.consts->wheel_mud_active = 1;
    unsigned char *cursor = mem.code;
    *cursor++ = 0xC3; /* Return from the simulated JMP continuation. */
    void *probes[5];
    for (int k = 0; k < 5; k++) {
        int id = k == 3   ? CAVE_BODY_SUPPORT
                 : k == 4 ? CAVE_WHEEL_SUPPORT
                 : k == 0 ? CAVE_WATER
                          : (k == 1 ? CAVE_WHEEL_SUB_LIN : CAVE_WHEEL_SUB_THRUST);
        probes[k] =
            sr_cave_emit(&tbl, &cursor, mem.code + mem.code_cap, id, fluid_test_resolve, &mem, mem.code, NULL, &bad);
        if (!probes[k]) bad = 1;
    }
    if (!bad && protect_hz_code_rx(&mem)) {
        __attribute__((aligned(16))) float storage[352] = { 0 };
        float *data = storage + 16;
        ((uint32_t *)data)[-14] = 5;
        ((uint32_t *)data)[-13] = 2;
        data[0x180 / 4] = 4;
        data[0x134 / 4] = 2;
        data[0x148 / 4] = 1;
        data[0x94 / 4] = 0.6f;
        *(uintptr_t *)(data + 6) = (uintptr_t)data;
        data[16] = 2.0f;
        data[17] = -0.5f;
        data[65] = -2.25f;
        data[18] = 3.0f;
        for (unsigned int water = 0; water <= 1; water++) {
            *(uint32_t *)(data + 15) = 0x68u + water;
            for (unsigned int k = 0; k < 5; k++) {
                float expected[4];
                fluid_result.hits = 0;
                fluid_test_slot = 0;
                fluid_test_run(probes[k], data, k);
                memcpy(expected, data + 20, sizeof(expected));
                fluid_test_slot = (uintptr_t)fluid_test_note;
                fluid_test_run(probes[k], data, k);
                unsigned int channel = !water && k == 0 ? 5 : (k == 4 ? 6 + water : k);
                if (channel >= 5 && ((uint32_t *)fluid_result.v)[23] != 1) bad = 1;
                if (!water && k == 3) {
                    channel = 8;
                    if (fluid_result.v[2] != 1 || fluid_result.v[3] != 2) bad = 1;
                }
                if (channel == 5 && (fluid_result.v[12] != 4 || fluid_result.v[17] != 2 ||
                                     ((uint32_t *)fluid_result.v)[21] != 5 || ((uint32_t *)fluid_result.v)[22] != 2)) bad = 1;
                if (channel == 6 && (fluid_result.v[4] != 2 * mem.consts->wmud_lin[0] ||
                    fluid_result.v[6] != 3 * mem.consts->wmud_lin[0] || fluid_result.v[8] != 1 ||
                    fluid_result.v[17] != 0.6f || fluid_result.v[20] != 2)) bad = 1;
                if (k >= 3) {
                    float y = k == 3 ? (water ? mem.consts->water_vec[1] : mem.consts->mud_vec[1])
                                     : (water ? mem.consts->wwat_lin[1] : mem.consts->wmud_lin[1]);
                    if (expected[0] != 1.5f || memcmp(expected, data + 20, sizeof(expected)) ||
                        fluid_result.hits != 1 ||
                        (fluid_result.type != 0x68u + water ||
                         (fluid_result.kind != channel || fluid_result.body != (uintptr_t)data ||
                          fluid_result.v[0] != 2 * y || fluid_result.v[1] != -0.5f * y)))
                        bad = 1;
                    continue;
                }
                float scale = k == 2 ? (water ? mem.consts->wwat_lin[0] : mem.consts->wmud_lin[0]) : 1.0f;
                if (fluid_result.hits != 1 || fluid_result.kind != channel || fluid_result.body != (uintptr_t)data ||
                    fluid_result.type != 0x68u + water || memcmp(expected, data + 20, sizeof(expected)) ||
                    fabsf(fluid_result.v[0] - expected[0] * (k ? scale : 2.0f)) > 0.001f ||
                    fabsf(fluid_result.v[2] - expected[2] * (k ? scale : 3.0f)) > 0.001f ||
                    (!k && (fluid_result.v[1] != 2.0f * expected[1] || fluid_result.v[3] != 2.0f ||
                            fluid_result.v[4] != -2.25f || fluid_result.v[5] != expected[1])))
                    bad = 1;
            }
        }
        for (int water = 0; water < 2; ++water) {
            *(uint32_t *)(data + 15) = 0x68u + water;
            mem.consts->wheel_water_active = !water;
            mem.consts->wheel_mud_active = water;
            fluid_test_run(probes[4], data, 4);
            if (fluid_result.kind != 6u + (unsigned)water || ((uint32_t *)fluid_result.v)[23]) bad = 1;
        }
        mem.consts->wheel_water_active = mem.consts->wheel_mud_active = 1;
        fluid_test_slot = (uintptr_t)fluid_test_change;
        for (int i = 0; i < 3; ++i) {
            mem.consts->mud_active = i != 1;
            *(uint32_t *)(data + 15) = i == 2 ? 0x69u : 0x68u;
            fluid_test_run(probes[3], data, 3);
            if (data[20] != (i == 0 ? .5f : 1.5f) || data[17] != -.5f) bad = 1;
        }
        for (int i = 0; i < 3; ++i) {
            data[16] = 2;
            data[18] = 3;
            mem.consts->water_active = i != 1;
            *(uint32_t *)(data + 15) = i == 0 ? 0x68u : 0x69u;
            fluid_test_run(probes[4], data, 4);
            if (data[28] != .5f || data[29] != -.5f || data[30] != .75f || data[20] != 1.5f) bad = 1;
            fluid_test_run(probes[0], data, 0);
            if (data[16] != (i != 1 ? 1 : 2) || data[18] != (i != 1 ? 1.5f : 3) || data[24] != (i == 2 ? 2.25f : 2) ||
                data[17] != -0.5f)
                bad = 1;
        }
        fluid_test_slot = 0;
    } else
        bad = 1;
    free_hz_mem(&mem);
    printf("[unit] test_fluid_templates: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
