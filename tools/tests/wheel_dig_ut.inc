/* Select one 64-byte position per 32 KiB block so the two XOR hash terms cancel. */
static _Alignas(64) unsigned char dig_storage[11 * 32768];
static void *dig_wheels[9];
static int dig_interleave, dig_error;

static unsigned dig_step(unsigned i, float dt)
{
    uint16_t *flags = (uint16_t *)((unsigned char *)dig_wheels[i] + 0x1D4);
    *flags = 5;
    wheel_dig_fps_hook(dig_wheels[i], dt);
    return *flags;
}

static DWORD WINAPI dig_refresh_base(void *unused)
{
    (void)unused;
    return dig_step(0, 0.015625f) != 5;
}

/* Pause the ninth insert before lock acquisition until another thread touches the oldest wheel. */
void test_wheel_dig_before_lock(void *wheel)
{
    if (!dig_interleave || wheel != dig_wheels[8]) return;
    DWORD result = 1;
    HANDLE thread = CreateThread(NULL, 0, dig_refresh_base, NULL, 0, NULL);
    if (thread) {
        WaitForSingleObject(thread, INFINITE);
        GetExitCodeThread(thread, &result);
        CloseHandle(thread);
    }
    dig_error |= result != 0;
}

static int test_wheel_dig_bucket(void)
{
    int bad = 0;
    float saved = g_wheel_dig_rate_hz;
    g_wheel_dig_rate_hz = 16.0f;
    uintptr_t block = ((uintptr_t)dig_storage + 32767u) & ~(uintptr_t)32767u;
    for (unsigned i = 0; i < 9; ++i, block += 32768u)
        dig_wheels[i] = (void *)(block + (((block >> 15) & 511u) << 6));
    for (int concurrent = 0; concurrent <= 1; ++concurrent) {
        tow_snap_trail_reset();
        for (unsigned i = 0; i < 8; ++i) bad |= dig_step(i, 0.03125f) != 5;
        if (!concurrent) bad |= dig_refresh_base(NULL) != 0;
        dig_interleave = concurrent;
        bad |= dig_step(8, 0.03125f) != 5;
        dig_interleave = 0;
        /* Retained wheels finish their period. Probe the evicted wheel last to avoid a second eviction. */
        unsigned base = dig_step(0, 0.015625f);
        for (unsigned i = 2; i <= 8; ++i) bad |= dig_step(i, 0.03125f) != 4;
        unsigned victim = dig_step(1, 0.03125f);
        printf("wheel dig bucket concurrent=%d base=%u victim=%u thread_error=%d\n", concurrent, base, victim,
               dig_error);
        bad |= base != 4 || victim != 5 || dig_error;
    }
    tow_snap_trail_reset();
    g_wheel_dig_rate_hz = saved;
    return bad;
}
