/*
 * Offline harness: map a SnowRunner exe as an image and run the plugin's
 * pattern scanner over it.  Build:
 *   zig cc -target x86_64-windows-gnu -O2 -o build/scan_test.exe tools/scan_test.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include <windows.h>

/* Pull in the plugin's static scanner functions. */
#define SR_OFFLINE_EXPERIMENTS 1
#include "../src/240hz.c"

static unsigned char *map_exe(const char *path, unsigned int *out_img)
{
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *raw, *base;
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *sh;
    unsigned int i, img;

    if (!f) {
        printf("open failed: %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    raw = (unsigned char *)malloc((size_t)n);
    if (!raw || fread(raw, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        return NULL;
    }
    fclose(f);

    dos = (IMAGE_DOS_HEADER *)raw;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        printf("bad DOS header\n");
        free(raw);
        return NULL;
    }
    nt = (IMAGE_NT_HEADERS *)(raw + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        printf("bad NT header\n");
        free(raw);
        return NULL;
    }
    img = nt->OptionalHeader.SizeOfImage;
    base = (unsigned char *)VirtualAlloc(NULL, img, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!base) {
        free(raw);
        return NULL;
    }
    memset(base, 0, img);
    memcpy(base, raw, nt->OptionalHeader.SizeOfHeaders);
    sh = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sh++) {
        unsigned int sz = sh->SizeOfRawData;
        if (sh->Misc.VirtualSize && sh->Misc.VirtualSize < sz) sz = sh->Misc.VirtualSize;
        if (sz && sh->PointerToRawData + sz <= (unsigned int)n)
            memcpy(base + sh->VirtualAddress, raw + sh->PointerToRawData, sz);
    }
    free(raw);
    *out_img = img;
    return base;
}

static const unsigned int expect_rva[S_COUNT] = { 0xDE8CD2,
                                                  0x1945A38,
                                                  0xC2950E,
                                                  0xC2955D,
                                                  0xD08636,
                                                  0xC40C71,
                                                  0xD91270,
                                                  0xC2977A,
                                                  0xC55609,
                                                  0xE49FD9,
                                                  0xC430B1,
                                                  0xC4308D,
                                                  0xC430FF,
                                                  0xC42A61,
                                                  0xC42A1F,
                                                  0xC42CE2,
                                                  0x3AC570,
                                                  0x19FDEC,
                                                  0x19FE58,
                                                  0x39EFCA,
                                                  0x39F18A,
                                                  0x19F96C,
                                                  0x19FAAE,
                                                  0xD33E18,
                                                  0xC55EFC,
                                                  0xC546F1,
                                                  0xC54725,
                                                  0xC416D6,
                                                  0xC436BF,
                                                  0x1942A59,
                                                  0xA18AE6,
                                                  0xA18DD1,
                                                  0xA18DE3,
                                                  0xA18E7A,
                                                  0xA18F02,
                                                  0xA1922A,
                                                  0xA1928B,
                                                  0xA192FF,
                                                  0xA19362,
                                                  0xA19375,
                                                  0xA193FD,
                                                  0xD4189D,
                                                  0xD418AE,
                                                  0xDE8D07,
                                                  0xD414CC,
                                                  0xA18447,
                                                  0xA18310,
                                                  0xD41559,
                                                  0xC55C57,
                                                  0xC54538,
                                                  0xC418D3,
                                                  0xC419DB,
                                                  0xC42338,
                                                  0xC42348,
                                                  0xC424B3,
                                                  0xC424BB,
                                                  0x194C1D0,
                                                  0x194A64E,
                                                  0xA188C2,
                                                  0xDE8CAC,
                                                  0xC27B73,
                                                  0xC27C64,
                                                  0xC27D00,
                                                  0xC27D08,
                                                  0xC27D20,
                                                  0xD57C8F,
                                                  0xD53687,
                                                  0xA18314,
                                                  0xD6F6A5,
                                                  0xBA424E,
                                                  0xD5A3B2,
                                                  0xDF3524,
                                                  0x3AC4CF,
                                                  0x3AD353,
                                                  0xC428A9,
                                                  0xC41F4F,
                                                  0x3ACA4A,
                                                  0x3ACF61,
                                                  0x3AEA0E,
                                                  0x3AE489,
                                                  0x3B0A92,
                                                  0x3B048E,
                                                  0x3B2A5E,
                                                  0x3B243F,
                                                  0x3BCD1F,
                                                  0x19666D0,
                                                  0x196791E,
                                                  [S_BODY_SUPPORT] = 0xC555FF,
                                                  [S_WHEEL_SUPPORT] = 0xC5411F,
                                                  [S_ICE_ENTER] = 0xD33C48,
                                                  [S_ICE_SAMPLE] = 0xD33CD4,
                                                  [S_ICE_LINEAR] = 0xD33D6A,
                                                  [S_ICE_ANGULAR] = 0xD33D85,
                                                  [S_ICE_EXIT] = 0xD33E3F,
                                                  [S_ICE_BREAK] = 0xD55362,
                                                  [S_ICE_IDLE] = 0xD5353B,
                                                  [S_ICE_POSE] = 0xD52B10,
                                                  [S_ICE_LIST] = 0xD5328E,
                                                  [S_ICE_UNLOAD] = 0xD519E2,
                                                  [S_ICE_MOTION] = 0xD52FE1,
                                                  [S_ICE_REPLAY] = 0xD52670,
                                                  [S_ICE_RETIRED] = 0xD53569,
                                                  [S_ICE_CREATED] = 0xD524C4,
                                                  [S_ICE_OCC] = 0xD52FF5,
                                                  [S_ICE_REMOVED] = 0xBCCB6D,
                                                  [S_ICE_NEAR] = 0xC133B9,
                                                  [S_MUD_SURFACE] = 0xC38F59,
                                                  [S_MUD_TERRAIN] = 0xC157E9,
                                                  [S_MUD_QUEUE] = 0xC37FDE,
                                                  [S_MUD_ALT] = 0xC38792,
                                                  [S_MUD_COPY] = 0xD27926,
                                                  [S_MUD_START] = 0xC2ECC7,
                                                  [S_MUD_MODEL] = 0xC2EE2D,
                                                  [S_MUD_TREAD] = 0xC2F02B,
                                                  [S_MUD_END] = 0xC2F528,
                                                  [S_MUD_WHEEL] = 0xC35CA8,
                                                  [S_MUD_FINISH] = 0x13EA59D,
                                                  [S_MUD_EXEC] = 0x13EA87D,
                                                  [S_Z_TRUCK] = 0xC534AC,
                                                  [S_Z_AREA] = 0xC3109C,
                                                  [S_Z_MAIN] = 0xC31163,
                                                  [S_Z_BREAK] = 0xC3127D,
                                                  [S_Z_ADDON] = 0xC3146E,
                                                  [S_Z_BEGIN] = 0xC3177C,
                                                  [S_Z_INST] = 0xDC6AA9,
                                                  [S_Z_DRAW] = 0xDC6C49,
                                                  [S_Z_DONE] = 0xC317AD,
                                                  [S_SEAM_IN] = 0xC3331D,
                                                  [S_SEAM_OUT] = 0xC335B1,
                                                  [S_ICE50_PHYS] = 0xBDAFB0,
                                                  [S_ICE50_PRE] = 0xBD09D0,
                                                  [S_ICE50_DONE] = 0xD279B0,
                                                  [S_ICE50_SAVE_IN] = 0xA01840,
                                                  [S_ICE50_READ_IN] = 0x847D20,
                                                  [S_ICE50_SAVE_OUT] = 0xA02B55,
                                                  [S_ICE50_READ_OUT] = 0x84C2BE,
                                                  [S_ICE50_REPLAY] = 0xBF0FD1,
                                                  [S_ICE50_LIST] = 0xC132DA,
                                                  [S_ICE50_TICK] = 0xC17B31,
                                                  [S_ICE50_RAW] = 0xBD2A1F,
                                                  [S_ICE50_PARSE] = 0xBD0F6B,
                                                  [S_ICE50_LOAD] = 0x84B0CD,
                                                  [S_ICE50_OPEN] = 0xC2FDD4,
                                                  [S_ICE50_SKIPPED] = 0xC13364,
                                                  [S_ICE50_REFRESH] = 0xC3B740,
                                                  [S_ICE50_CLOSE] = 0xC3043C,
                                                  [S_ICE_IMPRINT] = 0xD4FAA5,
                                                  [S_ICE_SHOW] = 0xD50301,
                                                  [S_ICE_HIDE] = 0xD4FD41,
                                                  [S_ICE_APPLY] = 0xC42B90,
                                                  [S_ICE_EXTRA] = 0xC42D75,
                                                  [S_ICE_VIEW] = 0x856532,
                                                  [S_ICE_BLOCK] = 0xD517B6,
                                                  [S_ICE_REPLAYED] = 0xD52765 };

static int check_site(const char *tag, unsigned char *base, const Locate *L, int idx, int want_state)
{
    unsigned int rva;
    const char *sn = g_sites[idx].name;
    if (!L->s[idx].found) {
        printf("  %-16s (%s: not found)\n", sn, tag);
        return 1;
    }
    rva = (unsigned int)(L->s[idx].site - base);
    printf("  %-16s rva=%08X state=%d\n", sn, rva, L->s[idx].state);
    /* Save loading shares this lookup between poses and the live membership list. */
    if (rva < 0x9DC254u && rva + g_sites[idx].patch_len > 0x9DC220u) {
        printf("    ^ plant lookup must stay native\n");
        return 1;
    }
    if (rva != expect_rva[idx]) {
        printf("    ^ RVA MISMATCH (want %08X)\n", expect_rva[idx]);
        return 1;
    }
    if (want_state && L->s[idx].state != want_state) {
        printf("    ^ STATE MISMATCH (want %d)\n", want_state);
        return 1;
    }
    return 0;
}

static int check(const char *path, int want_p4, int want_core_state, const char *label)
{
    unsigned int img = 0;
    unsigned char *base = map_exe(path, &img);
    Locate L;
    char err[512] = "";
    LARGE_INTEGER freq, t0, t1;
    double ms;
    int ok, ok2, i, bad = 0;

    if (!base) return 1;
    memset(&L, 0, sizeof(L));
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    if (want_p4 && (!ice50_bind(base, img) || !ice50_state.pool_slot)) {
        printf("[ICE50] native dependency mismatch\n");
        bad = 1;
    }
    ice50_state.pool_slot = 0;
    ice50_state.exe = 0;
    ok = find_core(base, img, &L, err, sizeof(err));
    QueryPerformanceCounter(&t1);
    ms = freq.QuadPart ? ((double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart) : 0.0;
    printf("[%s] find_core=%d (%.2f ms) %s\n", label, ok, ms, ok ? "" : err);
    if (!ok) {
        bad = 1;
        goto out;
    }

    for (i = 0; i < S_COUNT; i++) {
        int exp_st;
        if (i == S_BREAKABLE && L.ice_set_broken != base + 0x1942670) {
            printf("  [IceBearing] native release target mismatch\n");
            bad = 1;
        }
        if (g_sites[i].flags & SFLAG_P4_ONLY) continue;
        exp_st = (i == S_HYD || i == S_WINCH_REEL || i >= S_BRAKE) ? ST_OLD : want_core_state;
        bad |= check_site("core", base, &L, i, exp_st);
    }

    ok2 = find_p4(base, &L, err);
    printf("[%s] find_p4=%d %s\n", label, ok2, ok2 ? "" : err);
    if (want_p4) {
        if (!ok2) {
            bad = 1;
        } else {
            bad |= check_site("p4", base, &L, S_P4, ST_OLD);
        }
    } else if (ok2) {
        printf("  expected p4 to be missing, but found it\n");
        bad = 1;
    }

    if (!bad && want_p4 && strcmp(label, "pristine") == 0) {
        int saved_on[G_COUNT];
        int saved_substeps = g_max_substeps;
        float saved_brake_v = g_brake_lock_v;
        memcpy(saved_on, g_on, sizeof(saved_on));
        for (i = 0; i < G_COUNT; i++)
            g_on[i] = 1;
        g_max_substeps = 8;
        g_brake_lock_v = 3.0f;
        {
            HzMem mem;
            if (!alloc_hz_mem(base, &L, &mem)) {
                printf("[%s] alloc_hz_mem FAILED\n", label);
                bad = 1;
            } else {
                CaveSet C;
                unsigned int used = 0;
                int ok_cave, ok_rx;
                MEMORY_BASIC_INFORMATION mbi;
                fill_shared_consts(&mem);
                ok_cave = emit_all_caves(&mem, &L, &C, &used);
                ok_rx = ok_cave ? protect_hz_code_rx(&mem) : 0;
                if (!ok_cave || used > (unsigned int)mem.code_cap || !ok_rx) {
                    printf("[%s] cave ok=%d rx=%d used=%u/%u bytes\n", label, ok_cave, ok_rx, used,
                           (unsigned int)mem.code_cap);
                    printf("  ^ CAVE OVERFLOW, EMIT FAIL, OR W^X PROTECT FAIL\n");
                    bad = 1;
                } else {
                    int wx_ok = 1;
                    if (!VirtualQuery(mem.code, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_EXECUTE_READ) {
                        printf("  ^ W^X FAIL: code Protect=0x%lX (want PAGE_EXECUTE_READ)\n",
                               (unsigned long)mbi.Protect);
                        wx_ok = 0;
                    }
                    if (!VirtualQuery(mem.consts, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_READWRITE) {
                        printf("  ^ W^X FAIL: consts Protect=0x%lX (want PAGE_READWRITE)\n",
                               (unsigned long)mbi.Protect);
                        wx_ok = 0;
                    }
                    if (!VirtualQuery(mem.state, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_READWRITE) {
                        printf("  ^ W^X FAIL: state Protect=0x%lX (want PAGE_READWRITE)\n", (unsigned long)mbi.Protect);
                        wx_ok = 0;
                    }
                    if (((uintptr_t)mem.consts & 0xFFFu) != 0u || ((uintptr_t)mem.state & 0xFFFu) != 0u ||
                        (unsigned char *)mem.consts == mem.code ||
                        (unsigned char *)mem.state == (unsigned char *)mem.consts) {
                        printf("  ^ W^X FAIL: region alignment/separation invalid\n");
                        wx_ok = 0;
                    }
                    if (!wx_ok) bad = 1;
                    printf("[%s] cave ok=%d used=%u/%u bytes (W^X %s)\n", label, ok_cave, used,
                           (unsigned int)mem.code_cap, wx_ok ? "ok" : "FAIL");
                }
                g_phys_step_ptr = NULL;
                free_hz_mem(&mem);
            }
        }
        memcpy(g_on, saved_on, sizeof(saved_on));
        g_max_substeps = saved_substeps;
        g_brake_lock_v = saved_brake_v;
    }

out:
    printf("[%s] %s\n", label, bad ? "FAIL" : "PASS");
    VirtualFree(base, 0, MEM_RELEASE);
    return bad;
}

static int feq(float a, float b, float eps)
{
    float d = a - b;
    return (d < 0.0f ? -d : d) <= eps;
}

static int test_ini(void)
{
    int bad = 0;
    const char cfg[] = "\xEF\xBB\xBF"
                       "# comment line\n"
                       "; semicolon comment\n"
                       "Enabled = 0\n"
                       "Mud = true\n"
                       "PhysicsHz = 180\n"
                       "PhysicsHz = 144\n"
                       "TraceIntervalMs = 999\n"
                       "DriveTorque = 2.0\n"
                       "WinchReelMaxSpeed = 2.4\n"
                       "WaterDrag = 1.5\n"
                       "WaterBuoyancy = 0.8\n"
                       "WaterDrag = 2.0\n"
                       "MudDrag = 0.0\n"
                       "BrakeLockMaxSpeed = 0.2\n"
                       "MaxSubstepsPerFrame = 1\n"
                       "MaxSubstepsPerFrame = 8\n"
                       "Core = 0\n"
                       "CameraSmooth = 1\n";

    cfg_reset_defaults();
    g_enabled = 1;
    g_mud_on = 0;
    g_on[G_CORE] = 1;
    g_on[G_CAMERA] = 0;

    parse_ini(cfg, (DWORD)(sizeof(cfg) - 1));

    if (g_enabled != 0) {
        printf("  [INI] Enabled failed (%d)\n", g_enabled);
        bad = 1;
    }
    if (g_mud_on != 1) {
        printf("  [INI] Mud=true failed (%d)\n", g_mud_on);
        bad = 1;
    }
    if (g_physics_hz != 180) {
        printf("  [INI] PhysicsHz accept/reject failed (%d)\n", g_physics_hz);
        bad = 1;
    }
    if (g_trace_interval != 250) {
        printf("  [INI] TraceIntervalMs failed (%d)\n", g_trace_interval);
        bad = 1;
    }
    if (!feq(g_drive_torque_scale, 2.00f, 1e-4f)) {
        printf("  [INI] DriveTorque failed (%.4f)\n", g_drive_torque_scale);
        bad = 1;
    }
    if (!feq(g_winch_reel_max_speed, 2.40f, 1e-4f)) {
        printf("  [INI] WinchReelMaxSpeed failed (%.4f)\n", g_winch_reel_max_speed);
        bad = 1;
    }
    if (!feq(g_water_drag, 2.0f, 1e-4f) || !feq(g_water_buoyancy, 0.8f, 1e-4f)) {
        printf("  [INI] WaterDrag/Buoyancy coupling failed (%.3f/%.3f)\n", g_water_drag, g_water_buoyancy);
        bad = 1;
    }
    if (!feq(g_mud_drag, 0.0f, 1e-4f) || !feq(g_mud_support, 0.20f, 1e-4f)) {
        printf("  [INI] MudDrag/Support floor failed (%.3f/%.3f)\n", g_mud_drag, g_mud_support);
        bad = 1;
    }
    if (!feq(g_brake_lock_v, 0.0f, 1e-4f)) {
        printf("  [INI] BrakeLockMaxSpeed reject failed\n");
        bad = 1;
    }
    if (g_max_substeps != 8) {
        printf("  [INI] MaxSubstepsPerFrame failed (%d)\n", g_max_substeps);
        bad = 1;
    }
    if (g_on[G_CORE] != 0 || g_on[G_CAMERA] != 1) {
        printf("  [INI] group flags failed (%d/%d)\n", g_on[G_CORE], g_on[G_CAMERA]);
        bad = 1;
    }
    cfg_reset_defaults();
    printf("[unit] test_ini: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

#include "tests/hz240_physics_ut.inc"
#include "tests/hz240_ice_ut.inc"
#include "tests/hz240_ice50_ut.inc"

#include "tests/hz240_runtime_ut.inc"

static int run_unit_tests(void)
{
    int bad = 0;
    bad |= test_ini();
    bad |= test_hz_cfg_schema_roundtrip();
    bad |= test_substance_scale();
    bad |= test_physics_hz();
    bad |= test_hot_reload();
    bad |= test_txn_roundtrip();
    bad |= test_cave_exec();
    bad |= test_body_dig();
    bad |= test_breakable();
    bad |= test_ice_trace();
    bad |= test_ice50_distance();
    bad |= test_ice50_scene();
    bad |= test_winch_reel();
    bad |= test_fric_accum();
    bad |= test_contact_pen_vel_split();
    bad |= test_hooks_runtime_invariants();
    return bad;
}

#include "tests/ini_reload_ut.inc"

#include "tests/hz_release_ut.inc"

int main(int argc, char **argv)
{
    int bad = 0;
    if (argc >= 3 && strcmp(argv[1], "--exe") == 0) {
        bad = check(argv[2], 1, ST_OLD, "target_exe");
        printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
        return bad ? 1 : 0;
    }
    bad |= check("build/pristine_reconstructed.exe", 1, ST_OLD, "pristine");
    bad |= check("build/patched_sim.exe", 0, ST_NEW, "patched_sim");
    {
        FILE *f = fopen("dist/SnowRunner_pristine.exe", "rb");
        if (f) {
            fclose(f);
            bad |= check("dist/SnowRunner_pristine.exe", 1, ST_OLD, "dist_pristine");
        }
    }
    bad |= run_unit_tests();
    bad |= test_release_config();
    bad |= test_hot_candidate(hz_parse_ini, hz_parse_hot_ini, "Core=1\nEnabled=banana", "PhysicsHz=60x");
    cfg_reset_defaults();
    printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
