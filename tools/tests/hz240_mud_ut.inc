#include "hz240_mud_gpu_ut.inc"
/* Win64 frames model the five native call boundaries. */
__attribute__((naked)) static uintptr_t mud_enter(void *entry, void *capture, size_t n, void *dst)
{
    __asm__ volatile("push %rbx\n push %rdi\n push %rsi\n push %r12\n push %r13\n push %r15\n push %r14\n"
                     "sub $160,%rsp\n mov %rcx,%r14\n mov %rdx,%rbx\n mov %rdx,%rdi\n mov %rdx,%r13\n"
                     "mov %r9,%r15\n mov %r9,%rcx\n mov %rdx,%rax\n mov $23,%r12\n mov $42,%rsi\n"
                     "movq $0,32(%rsp)\n movl $512,136(%rsp)\n jmp *%r14\n");
}
__attribute__((naked)) static void mud_terrain_return(void)
{
    __asm__ volatile("add %r8,32(%rsp)\n mov 32(%rsp),%rax\n add $160,%rsp\n"
                     "pop %r14\n pop %r15\n pop %r13\n pop %r12\n pop %rsi\n pop %rdi\n pop %rbx\n ret\n");
}
__attribute__((naked)) static void mud_return(void)
{
    __asm__ volatile("mov 32(%rsp),%rax\n add $160,%rsp\n"
                     "pop %r14\n pop %r15\n pop %r13\n pop %r12\n pop %rsi\n pop %rdi\n pop %rbx\n ret\n");
}
static void *mud_native(void *dst, const void *src, size_t n)
{
    return memcpy(dst, src, n);
}

static int test_mud_trace(void)
{
    static unsigned char pixels[256 * 512];
    char raw[32];
    pixels[210 * 512 + 418] = 0x42;
    pixels[210 * 512 + 419] = 0x13;
    *ice_mud_sample(raw, pixels, sizeof pixels, 512) = 0;
    int bad = strcmp(raw, "42130000000000000000") != 0;
    *ice_mud_sample(raw, pixels, sizeof pixels - 1, 512) = 0;
    bad |= strcmp(raw, "NA") != 0;
    *ice_mud_sample(raw, pixels, sizeof pixels, 1024) = 0;
    bad |= strcmp(raw, "NA") != 0;
    bad |= !ice_mud_region((13u << 16) | 29) || !ice_mud_region((14u << 16) | 30);
    bad |= ice_mud_region((13u << 16) | 31) || ice_mud_region((12u << 16) | 29);
    unsigned first = ice_mud_ticket(4, 0), second = ice_mud_ticket(4, 0);
    bad |= !first || first == second || ice_mud_ticket(4, 1) != second;
    bad |= ice_mud_ticket(4, 1) || ice_mud_ticket(256, 0);

    int saved50 = ice50_armed;
    ice50_armed = 1;
    unsigned queued = ice_mud_ticket(5, 0);
    unsigned claimed = ice50_done(5, 0, 0, 0);
    unsigned reused = ice_mud_ticket(5, 0);
    bad |= !queued || claimed != queued || reused == queued;
    bad |= ice50_done(5, 0, claimed, 1) != queued;
    bad |= ice50_done(5, 0, 0, 0) != reused || ice50_done(5, 0, 0, 0) != 0;
    ice50_armed = saved50;

    Locate loc = { 0 };
    HzMem m = { 0 };
    if (!alloc_hz_mem((unsigned char *)(void *)GetModuleHandleW(NULL), &loc, &m)) return 1;
    unsigned char *c = m.code, *end = c + m.code_cap;
    void *surface = emit_cave(&c, end, CAVE_MUD_SURFACE, &m, (void *)mud_return, NULL, &bad);
    void *terrain = emit_cave(&c, end, CAVE_MUD_TERRAIN, &m, (void *)mud_terrain_return, NULL, &bad);
    void *queue = emit_cave(&c, end, CAVE_MUD_QUEUE, &m, (void *)mud_return, NULL, &bad);
    void *alt = emit_cave(&c, end, CAVE_MUD_ALT, &m, (void *)mud_return, NULL, &bad);
    void *copy = emit_cave(&c, end, CAVE_MUD_COPY, &m, (void *)mud_return, (void *)mud_native, &bad);
    if (bad || !surface || !terrain || !queue || !alt || !copy || !protect_hz_code_rx(&m)) {
        free_hz_mem(&m);
        return 1;
    }
    uintptr_t cap[12] = { 123, 7 }, dst[12] = { 0 };
    bad |= mud_enter(surface, cap, 8, dst) != 23;
    bad |= mud_enter(terrain, cap, 8, dst) != 50;
    bad |= mud_enter(queue, cap, 8, dst) != (uintptr_t)cap || !ice_mud_pending[7];
    LONG old = ice_mud_pending[7];
    bad |= mud_enter(alt, cap, 8, dst) != (uintptr_t)cap || ice_mud_pending[7] == old;
    mud_enter(copy, cap, 8, dst);
    bad |= dst[0] != 123 || dst[1] != 0 || ice_mud_pending[7] != 0;
    free_hz_mem(&m);
    return bad | test_mud_gpu();
}
