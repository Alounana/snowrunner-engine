/*
 * Offline unit test suite for src/sr_core/ generic micro-engine:
 *   1. test_batch_scan_256plus  (200-pattern batch scan > old 128 cap + sr_find_near)
 *   2. test_lde_decode           (26 x86-64 encodings incl. REX, SIB, RIP-rel, VEX)
 *   3. test_lde_snowrunner       (real game prologue lengths + trampoline emission)
 *   4. test_lde_trampoline_exec  (live execution of relocated jcc rel8 + RIP-rel fn)
 *   5. test_wx_and_txn           (SrWxMem + commit / unpatch / rollback incl. vtbl64)
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#include "../src/sr_core/sr_common.h"
#include "../src/sr_core/sr_ini.h"
#include "../src/sr_core/sr_pe_scan.h"
#include "tests/txn_fault_io.inc"
#define VirtualProtect txn_test_protect
#define ReadProcessMemory txn_test_read
#include "../src/sr_core/sr_mem.h"
#undef ReadProcessMemory
#undef VirtualProtect
#include "../src/sr_core/sr_lde.h"
#include "../src/sr_core/sr_cave_reloc.h"
#include "../src/sr_core/sr_patch_txn.h"
#include "../src/sr_core/sr_hot_reload.h"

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
        free(raw);
        return NULL;
    }
    fclose(f);

    dos = (IMAGE_DOS_HEADER *)raw;
    nt = (IMAGE_NT_HEADERS *)(raw + dos->e_lfanew);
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

static int test_batch_scan_256plus(void)
{
    enum { NPATS = 300, BUFSZ = 65536 };
    unsigned char *buf = (unsigned char *)calloc(1u, BUFSZ);
    Pat pats[NPATS];
    unsigned char *hits[NPATS];
    int cnts[NPATS];
    int k, bad = 0;
    unsigned char *near_hit = NULL;

    if (!buf) return 1;
    memset(buf, 0x90, BUFSZ);

    for (k = 0; k < NPATS; k++) {
        size_t off = (size_t)k * 128u + 16u;
        char hex[40];
        uint32_t tag = 0xA55A0000u + (uint32_t)k;
        buf[off + 0] = 0x48u;
        buf[off + 1] = 0x8Bu;
        buf[off + 2] = 0x05u;
        buf[off + 3] = (unsigned char)(tag & 0xFFu);
        buf[off + 4] = (unsigned char)((tag >> 8) & 0xFFu);
        buf[off + 5] = (unsigned char)((tag >> 16) & 0xFFu);
        buf[off + 6] = (unsigned char)((tag >> 24) & 0xFFu);
        buf[off + 7] = 0xC3u;
        snprintf(hex, sizeof(hex), "48 8B 05 %02X %02X %02X %02X C3", buf[off + 3], buf[off + 4], buf[off + 5],
                 buf[off + 6]);
        if (!pat_parse(hex, &pats[k])) {
            printf("  [scan256] pat_parse failed at %d\n", k);
            bad = 1;
        }
    }

    sr_pat_find_batch(pats, NPATS, buf, BUFSZ, hits, cnts);
    for (k = 0; k < NPATS; k++) {
        size_t want_off = (size_t)k * 128u + 16u;
        if (cnts[k] != 1 || hits[k] != buf + want_off) {
            printf("  [scan256] mismatch at k=%d cnt=%d\n", k, cnts[k]);
            bad = 1;
            break;
        }
    }

    if (sr_find_near("48 8B 05 ?? ?? ?? ?? C3", buf + 272, -16, 32, buf, BUFSZ, &near_hit) != 1 ||
        near_hit != buf + 2u * 128u + 16u) {
        printf("  [scan256] sr_find_near exact window failed\n");
        bad = 1;
    }
    if (sr_find_near("48 8B 05 ?? ?? ?? ?? C3", buf + 16, -64, 16, buf, BUFSZ, &near_hit) != 1 ||
        near_hit != buf + 16u) {
        printf("  [scan256] sr_find_near clamped lo failed\n");
        bad = 1;
    }

    free(buf);
    printf("[unit] test_batch_scan_256plus: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_lde_decode(void)
{
    typedef struct {
        const char *name;
        uint8_t bytes[16];
        uint8_t want_len;
        uint8_t want_flags;
        uint8_t want_disp_off;
    } Case;
    static const Case cases[] = {
        { "push_rbp", { 0x55 }, 1, 0, 0 },
        { "mov_rbp_rsp", { 0x48, 0x89, 0xE5 }, 3, 0, 0 },
        { "sub_rsp_i8", { 0x48, 0x83, 0xEC, 0x20 }, 4, 0, 0 },
        { "sub_rsp_i32", { 0x48, 0x81, 0xEC, 0xC0, 0x00, 0x00, 0x00 }, 7, 0, 0 },
        { "mov_rax_rip", { 0x48, 0x8B, 0x05, 0x12, 0x34, 0x56, 0x00 }, 7, SR_INSN_RIP_REL, 3 },
        { "lea_rcx_rip", { 0x48, 0x8D, 0x0D, 0x12, 0x34, 0x56, 0x00 }, 7, SR_INSN_RIP_REL, 3 },
        { "nop_10", { 0x66, 0x66, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 }, 10, 0, 0 },
        { "movabs_rax", { 0x48, 0xB8, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11 }, 10, 0, 0 },
        { "mov_eax_i32", { 0xB8, 0x11, 0x22, 0x33, 0x44 }, 5, 0, 0 },
        { "mov_ax_i16", { 0x66, 0xB8, 0x11, 0x22 }, 4, 0, 0 },
        { "test_cl_i8", { 0xF6, 0xC1, 0x04 }, 3, 0, 0 },
        { "not_cl", { 0xF6, 0xD1 }, 2, 0, 0 },
        { "test_eax_i32", { 0xF7, 0xC0, 0x01, 0x00, 0x00, 0x00 }, 6, 0, 0 },
        { "neg_eax", { 0xF7, 0xD8 }, 2, 0, 0 },
        { "mov_m32_i32", { 0xC7, 0x81, 0x88, 0x00, 0x00, 0x00, 0x9A, 0x99, 0x19, 0x3F }, 10, 0, 0 },
        { "call_rel32", { 0xE8, 0x10, 0x20, 0x30, 0x00 }, 5, SR_INSN_CALL_REL32, 1 },
        { "jmp_rel32", { 0xE9, 0x10, 0x20, 0x30, 0x00 }, 5, SR_INSN_JMP_REL32, 1 },
        { "jmp_rel8", { 0xEB, 0x05 }, 2, SR_INSN_JMP_REL8, 1 },
        { "jz_rel8", { 0x74, 0x0A }, 2, SR_INSN_JCC_REL8, 1 },
        { "jnz_rel32", { 0x0F, 0x85, 0x10, 0x00, 0x00, 0x00 }, 6, SR_INSN_JCC_REL32, 2 },
        { "movss_rip", { 0xF3, 0x0F, 0x10, 0x05, 0x10, 0x20, 0x30, 0x00 }, 8, SR_INSN_RIP_REL, 4 },
        { "palignr_0f3a", { 0x0F, 0x3A, 0x0F, 0xC1, 0x04 }, 5, 0, 0 },
        { "pshufb_0f38", { 0x0F, 0x38, 0x00, 0xC1 }, 4, 0, 0 },
        { "vzeroupper", { 0xC5, 0xF8, 0x77 }, 3, 0, 0 },
        { "vbroadcast_rip", { 0xC4, 0xE2, 0x79, 0x18, 0x05, 0x10, 0x20, 0x30, 0x00 }, 9, SR_INSN_RIP_REL, 5 },
        { "ret", { 0xC3 }, 1, SR_INSN_UNSAFE_CTRL, 0 },
    };
    unsigned int i;
    int bad = 0;

    for (i = 0u; i < (unsigned int)(sizeof(cases) / sizeof(cases[0])); i++) {
        SrInsnInfo info;
        uint8_t got = sr_lde_x64(cases[i].bytes, 15u, &info);
        if (got != cases[i].want_len || info.flags != cases[i].want_flags ||
            (cases[i].want_disp_off && info.disp_off != cases[i].want_disp_off)) {
            printf("  [lde] case '%s' failed: len=%u(want %u) flags=0x%X(want 0x%X) disp=%u(want %u)\n", cases[i].name,
                   got, cases[i].want_len, info.flags, cases[i].want_flags, info.disp_off, cases[i].want_disp_off);
            bad = 1;
        }
    }
    printf("[unit] test_lde_decode: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_lde_snowrunner_prologues(void)
{
    typedef struct {
        const char *name;
        unsigned int rva;
        unsigned int min_bytes;
        unsigned int want_stolen;
    } Target;
    static const Target tgts[] = {
        { "GEAR_params", 0x00D73DC0u, 5u, 5u },
        { "CRANE_ik", 0x00AE17E0u, 5u, 7u },
        { "CONTACT_aniso", 0x003AC1D0u, 11u, 11u },
    };
    unsigned int img = 0;
    unsigned char *base = map_exe("build/pristine_reconstructed.exe", &img);
    SrWxMem wx;
    unsigned char *cursor;
    const unsigned char *end;
    unsigned int i;
    int bad = 0;

    if (!base) return 1;
    if (!sr_wx_alloc(base, 0x1000u, 0u, 0u, &base, 1, &wx)) {
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    cursor = wx.code;
    end = wx.code + wx.code_size;

    for (i = 0u; i < (unsigned int)(sizeof(tgts) / sizeof(tgts[0])); i++) {
        const unsigned char *fn = base + tgts[i].rva;
        unsigned int stolen = 0u;
        unsigned char *tramp = NULL;
        if (!sr_lde_emit_trampoline(&cursor, end, fn, tgts[i].min_bytes, &stolen, &tramp) ||
            stolen != tgts[i].want_stolen || !tramp) {
            printf("  [lde_sr] %s @ %08X: stolen=%u (want %u) failed\n", tgts[i].name, tgts[i].rva, stolen,
                   tgts[i].want_stolen);
            bad = 1;
        }
    }

    sr_wx_free(&wx);
    VirtualFree(base, 0, MEM_RELEASE);
    printf("[unit] test_lde_snowrunner: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_lde_trampoline_exec(void)
{
    SrWxMem wx;
    unsigned char *fn, *val_ptr, *cursor, *tramp = NULL;
    unsigned int stolen = 0u;
    int32_t disp;
    typedef uint32_t (*TestFn)(uint32_t);
    TestFn f_orig, f_tramp;
    uint32_t r0a, r0b, r5a, r5b;
    int bad = 0;

    if (!sr_wx_alloc(NULL, 0x1000u, 0x1000u, 0u, NULL, 0, &wx)) return 1;
    fn = wx.code;
    val_ptr = wx.consts;
    {
        uint32_t v = 1000u;
        memcpy(val_ptr, &v, 4u);
    }

    /* fn(ecx):
     *   0: 85 C9              test ecx, ecx
     *   2: 74 09              jz +9 (-> offset 13: .zero)
     *   4: 8B 05 disp32       mov eax, [rip + disp32]  (next=10)
     *  10: 01 C8              add eax, ecx
     *  12: C3                 ret
     * .zero (13):
     *  13: B8 2A 00 00 00     mov eax, 42
     *  18: C3                 ret
     */
    fn[0] = 0x85u;
    fn[1] = 0xC9u;
    fn[2] = 0x74u;
    fn[3] = 0x09u;
    fn[4] = 0x8Bu;
    fn[5] = 0x05u;
    disp = (int32_t)(val_ptr - (fn + 10));
    memcpy(fn + 6, &disp, 4u);
    fn[10] = 0x01u;
    fn[11] = 0xC8u;
    fn[12] = 0xC3u;
    fn[13] = 0xB8u;
    fn[14] = 0x2Au;
    fn[15] = 0x00u;
    fn[16] = 0x00u;
    fn[17] = 0x00u;
    fn[18] = 0xC3u;

    cursor = wx.code + 0x100u;
    if (!sr_lde_emit_trampoline(&cursor, wx.code + wx.code_size, fn, 5u, &stolen, &tramp) || stolen != 10u || !tramp) {
        printf("  [lde_exec] emit_trampoline failed (stolen=%u)\n", stolen);
        sr_wx_free(&wx);
        return 1;
    }

    if (!sr_wx_protect_code_rx(&wx)) {
        sr_wx_free(&wx);
        return 1;
    }

    f_orig = (TestFn)(void *)fn;
    f_tramp = (TestFn)(void *)tramp;
    r0a = f_orig(0u);
    r0b = f_tramp(0u);
    r5a = f_orig(5u);
    r5b = f_tramp(5u);
    if (r0a != 42u || r0b != 42u || r5a != 1005u || r5b != 1005u) {
        printf("  [lde_exec] mismatch: orig(0)=%u tramp(0)=%u orig(5)=%u tramp(5)=%u\n", r0a, r0b, r5a, r5b);
        bad = 1;
    }

    sr_wx_free(&wx);
    printf("[unit] test_lde_trampoline_exec: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_wx_and_txn(void)
{
    SrWxMem wx;
    unsigned char target[64];
    unsigned char orig_target[64];
    const unsigned char *tptr = target;
    __attribute__((aligned(8))) uint64_t vtbl_slot = 0x1122334455667788ULL;
    SrPatchRecord recs[5];
    SrPatchTxn txn;
    MEMORY_BASIC_INFORMATION mbi;
    int bad = 0;

    memset(target, 0x90, sizeof(target));
    memcpy(orig_target, target, sizeof(target));

    if (!sr_wx_alloc(target, 0x1000u, 0x1000u, 0x1000u, &tptr, 1, &wx)) return 1;
    if (!sr_wx_protect_code_rx(&wx)) {
        sr_wx_free(&wx);
        return 1;
    }
    if (!VirtualQuery(wx.code, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_EXECUTE_READ) bad = 1;
    if (!VirtualQuery(wx.consts, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_READWRITE) bad = 1;
    if (!VirtualQuery(wx.state, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_READWRITE) bad = 1;
    if (!sr_wx_unprotect_code_rw(&wx)) bad = 1;
    if (!sr_wx_protect_code_rx(&wx)) bad = 1;

    sr_txn_init(&txn, recs, 5u);
    {
        const unsigned char inl[3] = { 0x8B, 0xD6, 0x90 };
        if (!sr_txn_add_disp32(&txn, 0, target + 0, wx.consts) || !sr_txn_add_imm4(&txn, 1, target + 8, 0xCAFEBABEu) ||
            !sr_txn_add_inline(&txn, 2, target + 16, inl, 3u) ||
            !sr_txn_add_rel32(&txn, 3, target + 24, 6u, wx.code, 0) ||
            !sr_txn_add_vtbl64(&txn, 4, &vtbl_slot, 0xAABBCCDDEEFF0011ULL)) {
            printf("  [wx_txn] add records failed\n");
            bad = 1;
        }
    }

    if (!sr_txn_commit(&txn, 0) || txn.applied != 5u || txn.failed != 0u) {
        printf("  [wx_txn] commit failed\n");
        bad = 1;
    }
    if (vtbl_slot != 0xAABBCCDDEEFF0011ULL) bad = 1;

    if (!sr_txn_unpatch(&txn, wx.code, wx.code_size, NULL, 0) || txn.applied != 0u) {
        printf("  [wx_txn] unpatch failed\n");
        bad = 1;
    }
    if (memcmp(target, orig_target, sizeof(target)) != 0 || vtbl_slot != 0x1122334455667788ULL) {
        printf("  [wx_txn] unpatch byte restore mismatch\n");
        bad = 1;
    }

    /* Rollback check: force failure on last record */
    sr_txn_init(&txn, recs, 5u);
    {
        const unsigned char inl[3] = { 0x8B, 0xD6, 0x90 };
        sr_txn_add_vtbl64(&txn, 0, &vtbl_slot, 0xAABBCCDDEEFF0011ULL);
        sr_txn_add_inline(&txn, 1, target + 16, inl, 3u);
        sr_txn_add_imm4(&txn, 2, target + 8, 0xCAFEBABEu);
        txn.recs[2].len = 65u; /* exceeds sr_write_mem 64B limit -> guaranteed failure */
    }
    if (sr_txn_commit(&txn, 0) != 0 || txn.applied != 0u || txn.failed != 1u ||
        memcmp(target, orig_target, sizeof(target)) != 0 || vtbl_slot != 0x1122334455667788ULL) {
        printf("  [wx_txn] rollback failed (applied=%u failed=%u)\n", txn.applied, txn.failed);
        bad = 1;
    }

    sr_wx_free(&wx);
    printf("[unit] test_wx_and_txn: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_legacy_ini_guard(void)
{
    int bad = 0;
    char reason[128];
    const char *ok_ini = "; Mode=auto\r\n"
                         "; ContactBounceScale=0.25\r\n"
                         "[240Hz]\r\n"
                         "Enabled=1\r\n"
                         "PhysicsHz=240\r\n"
                         "ContactBounceScale=1.00\r\n"
                         "WheelImpulseScale=1.00\r\n"
                         "WaterDrag=0.20\r\n"
                         "WinchReelMaxSpeed=1.30\r\n";
    const char *retired_cases[4] = { "Enabled=1\nMode=auto\nContactBounceScale=1.00\n", "Enabled=1\nRoadResist=0\n",
                                     "Enabled=1\nSuspDynamic=1\n", "Enabled=1\nSolver=1\n" };
    const char *combo1 = "Enabled=1\nPhysicsHz=240\nContactBounceScale=0.25\nWheelImpulseScale=0.25\n";
    const char *combo2 = "Enabled=1\nPhysicsHz=240\nContactBounceScale=0.25\nWaterDrag=0.15\n";
    const char *combo3 = "Enabled=1\nPhysicsHz=240\nWheelImpulseScale=0.25\nWheelWaterScale=0.25\nWheelMudScale=0.25\n";
    unsigned int i;

    if (sr_hz240_detect_legacy_ini(ok_ini, (DWORD)strlen(ok_ini), reason, (unsigned int)sizeof(reason)) != 0) {
        printf("  [legacy_ini] normal 2.2.0 INI falsely flagged: %s\n", reason);
        bad = 1;
    }
    for (i = 0u; i < 4u; i++) {
        if (sr_hz240_detect_legacy_ini(retired_cases[i], (DWORD)strlen(retired_cases[i]), reason,
                                       (unsigned int)sizeof(reason)) != 1) {
            printf("  [legacy_ini] retired case %u missed\n", i);
            bad = 1;
        }
    }
    if (sr_hz240_detect_legacy_ini(combo1, (DWORD)strlen(combo1), reason, (unsigned int)sizeof(reason)) != 1) {
        printf("  [legacy_ini] combo1 (cb<=0.30 & wi<=0.30) missed\n");
        bad = 1;
    }
    if (sr_hz240_detect_legacy_ini(combo2, (DWORD)strlen(combo2), reason, (unsigned int)sizeof(reason)) != 1) {
        printf("  [legacy_ini] combo2 (cb<=0.30 & wd<=0.30) missed\n");
        bad = 1;
    }
    if (sr_hz240_detect_legacy_ini(combo3, (DWORD)strlen(combo3), reason, (unsigned int)sizeof(reason)) != 1) {
        printf("  [legacy_ini] combo3 (wi & ww & wm<=0.30) missed\n");
        bad = 1;
    }

    {
        WCHAR tmp_dir[MAX_PATH], ini_p[MAX_PATH + 32], bak_p[MAX_PATH + 64], expected_bak[MAX_PATH + 64];
        DWORD td = GetTempPathW(MAX_PATH, tmp_dir);
        if (td == 0u || td >= MAX_PATH) {
            printf("  [legacy_ini] GetTempPathW failed\n");
            bad = 1;
        } else {
            HANDLE h;
            const char *payload = "Mode=auto\r\nContactBounceScale=0.25\r\n";
            DWORD plen = (DWORD)strlen(payload), nw = 0;
            join_w(ini_p, (unsigned int)(sizeof(ini_p) / sizeof(ini_p[0])), tmp_dir, L"sr_legacy_test_240Hz.ini");
            join_w(expected_bak, (unsigned int)(sizeof(expected_bak) / sizeof(expected_bak[0])), ini_p,
                   L".legacy_v1.bak");
            DeleteFileW(ini_p);
            DeleteFileW(expected_bak);

            h = CreateFileW(ini_p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h == INVALID_HANDLE_VALUE || !WriteFile(h, payload, plen, &nw, NULL) || nw != plen) {
                if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
                printf("  [legacy_ini] temp write failed\n");
                bad = 1;
            } else {
                CloseHandle(h);
                if (!sr_ini_backup_legacy(ini_p, bak_p, (unsigned int)(sizeof(bak_p) / sizeof(bak_p[0])))) {
                    printf("  [legacy_ini] sr_ini_backup_legacy failed\n");
                    bad = 1;
                } else {
                    char readback[128];
                    DWORD nr = 0;
                    if (GetFileAttributesW(ini_p) != INVALID_FILE_ATTRIBUTES) {
                        printf("  [legacy_ini] original temp INI still exists after backup\n");
                        bad = 1;
                    }
                    h = CreateFileW(expected_bak, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, NULL);
                    if (h == INVALID_HANDLE_VALUE) {
                        printf("  [legacy_ini] backup file missing\n");
                        bad = 1;
                    } else {
                        if (!ReadFile(h, readback, (DWORD)sizeof(readback) - 1u, &nr, NULL) || nr != plen ||
                            memcmp(readback, payload, plen) != 0) {
                            printf("  [legacy_ini] backup payload mismatch\n");
                            bad = 1;
                        }
                        CloseHandle(h);
                    }
                }
            }
            DeleteFileW(ini_p);
            DeleteFileW(expected_bak);
        }
    }

    printf("[unit] test_legacy_ini_guard: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

#include "tests/ini_snapshot_ut.inc"
#include "tests/txn_rollback_ut.inc"

int main(void)
{
    int bad = 0;
    bad |= test_batch_scan_256plus();
    bad |= test_lde_decode();
    bad |= test_lde_snowrunner_prologues();
    bad |= test_lde_trampoline_exec();
    bad |= test_wx_and_txn();
    bad |= test_txn_rollback();
    bad |= test_txn_ownership();
    bad |= test_legacy_ini_guard();
    bad |= test_ini_snapshot();
    printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
