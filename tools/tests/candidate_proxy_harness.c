/*
 * candidate_proxy_harness.c — Native x64 test harness for C2 candidate proxies
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Exercises:
 *   1. Read-only sr_process_match_game_image / sr_process_is_game_host checks
 *      (including stripped-.rsrc copies and non-game/renamed counterexamples).
 *   2. 8-thread concurrent first-call race against freshly loaded candidate DLLs,
 *      verifying return values, LastError preservation, and register/stack safety.
 *   3. Module origin verification (both candidate DLL and System32 original mapped;
 *      SR_Engine.asi never mapped in helper or renamed non-game hosts).
 *   4. Clean FreeLibrary unload and second-round reload stability.
 */
#include <windows.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tlhelp32.h>
#include <wchar.h>

#include "sr_core/sr_process_gate.h"

#define CONCURRENT_THREADS 8

typedef void(WINAPI *PFN_HidD_GetHidGuid)(GUID *);
typedef unsigned char(WINAPI *PFN_HidD_GetProductString)(HANDLE, void *, ULONG);
typedef ULONG(WINAPI *PFN_GetAdaptersInfo)(void *, ULONG *);
typedef ULONG(WINAPI *PFN_GetAdaptersAddresses)(ULONG, ULONG, void *, void *, ULONG *);
typedef ULONG(WINAPI *PFN_ConvertInterfaceIndexToLuid)(ULONG, uint64_t *);
typedef DWORD(WINAPI *PFN_SymGetOptions)(void);
typedef IMAGE_NT_HEADERS64 *(WINAPI *PFN_ImageNtHeader)(void *);
typedef void *(WINAPI *PFN_ImageDirectoryEntryToData)(void *, unsigned char, unsigned short, ULONG *);

typedef struct {
    const char *target;
    HMODULE proxy;
    HANDLE start_evt;
    volatile LONG fail_count;
} WorkerCtx;

static int path_ieq_w(const WCHAR *a, const WCHAR *b)
{
    return _wcsicmp(a, b) == 0;
}

static int verify_mapped_modules(const WCHAR *candidate_path, const WCHAR *dll_name)
{
    WCHAR sys_dir[MAX_PATH], sys_expected[MAX_PATH], cand_full[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys_dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return 0;
    if (_snwprintf(sys_expected, MAX_PATH, L"%ls\\%ls", sys_dir, dll_name) <= 0) return 0;
    if (!GetFullPathNameW(candidate_path, MAX_PATH, cand_full, NULL)) return 0;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return 0;

    MODULEENTRY32W me;
    me.dwSize = sizeof(me);
    int seen_cand = 0, seen_sys = 0, seen_engine = 0;
    if (Module32FirstW(snap, &me)) {
        do {
            if (path_ieq_w(me.szExePath, cand_full)) seen_cand = 1;
            if (path_ieq_w(me.szExePath, sys_expected)) seen_sys = 1;
            if (_wcsicmp(me.szModule, L"SR_Engine.asi") == 0 || _wcsicmp(me.szModule, L"SR_Engine.dll") == 0)
                seen_engine = 1;
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);

    if (!seen_cand) {
        fprintf(stderr, "[harness] FAIL: candidate DLL not found in module snapshot\n");
        return 0;
    }
    if (!seen_sys) {
        fprintf(stderr, "[harness] FAIL: System32 original DLL not found in module snapshot\n");
        return 0;
    }
    if (seen_engine) {
        fprintf(stderr, "[harness] FAIL: SR_Engine unexpectedly mapped in non-game host\n");
        return 0;
    }
    return 1;
}

static int exercise_hid_once(HMODULE proxy)
{
    static const GUID expected_guid = {
        0x4d1e55b2u, 0xf16fu, 0x11cfu, { 0x88, 0xcb, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30 }
    };
    PFN_HidD_GetHidGuid p_guid = (PFN_HidD_GetHidGuid)(void *)GetProcAddress(proxy, "HidD_GetHidGuid");
    PFN_HidD_GetProductString p_prod =
        (PFN_HidD_GetProductString)(void *)GetProcAddress(proxy, "HidD_GetProductString");
    if (!p_guid || !p_prod) return 0;

    GUID guid;
    memset(&guid, 0, sizeof(guid));
    SetLastError(0x2468u);
    p_guid(&guid);
    if (GetLastError() != 0x2468u) return 0;
    if (memcmp(&guid, &expected_guid, sizeof(guid)) != 0) return 0;

    WCHAR buf[64];
    SetLastError(0x13579u);
    unsigned char ok = p_prod(NULL, buf, (ULONG)sizeof(buf));
    DWORD err = GetLastError();
    if (ok != 0 || err != ERROR_INVALID_HANDLE) return 0;
    return 1;
}

static int exercise_iphlpapi_once(HMODULE proxy)
{
    PFN_GetAdaptersInfo p_info = (PFN_GetAdaptersInfo)(void *)GetProcAddress(proxy, "GetAdaptersInfo");
    PFN_GetAdaptersAddresses p_addr = (PFN_GetAdaptersAddresses)(void *)GetProcAddress(proxy, "GetAdaptersAddresses");
    PFN_ConvertInterfaceIndexToLuid p_luid =
        (PFN_ConvertInterfaceIndexToLuid)(void *)GetProcAddress(proxy, "ConvertInterfaceIndexToLuid");
    if (!p_info || !p_addr || !p_luid) return 0;

    ULONG sz1 = 0;
    ULONG st1 = p_info(NULL, &sz1);
    if (!(st1 == ERROR_NO_DATA || (st1 == ERROR_BUFFER_OVERFLOW && sz1 > 0))) return 0;

    ULONG sz2 = 0;
    ULONG st2 = p_addr(0, 0, NULL, NULL, &sz2);
    if (!(st2 == ERROR_NO_DATA || (st2 == ERROR_BUFFER_OVERFLOW && sz2 > 0))) return 0;

    uint64_t luid = 0;
    if (p_luid(0, &luid) != ERROR_FILE_NOT_FOUND) return 0;
    if (p_luid(0, NULL) != ERROR_INVALID_PARAMETER) return 0;
    return 1;
}

static int exercise_dbghelp_once(HMODULE proxy)
{
    PFN_SymGetOptions p_opts = (PFN_SymGetOptions)(void *)GetProcAddress(proxy, "SymGetOptions");
    PFN_ImageNtHeader p_nth = (PFN_ImageNtHeader)(void *)GetProcAddress(proxy, "ImageNtHeader");
    PFN_ImageDirectoryEntryToData p_dir =
        (PFN_ImageDirectoryEntryToData)(void *)GetProcAddress(proxy, "ImageDirectoryEntryToData");
    if (!p_opts || !p_nth || !p_dir) return 0;

    DWORD o1 = p_opts();
    DWORD o2 = p_opts();
    if (o1 != o2) return 0;

    IMAGE_DOS_HEADER dos;
    memcpy(&dos, (const void *)proxy, sizeof(dos));
    IMAGE_NT_HEADERS64 *nt = p_nth((void *)proxy);
    if ((const unsigned char *)nt != (const unsigned char *)proxy + (size_t)dos.e_lfanew) return 0;

    ULONG exp_sz = 0;
    void *exp_dir = p_dir((void *)proxy, 1, IMAGE_DIRECTORY_ENTRY_EXPORT, &exp_sz);
    if (!exp_dir || exp_sz < sizeof(IMAGE_EXPORT_DIRECTORY)) return 0;
    return 1;
}

static DWORD WINAPI concurrent_worker(LPVOID arg)
{
    WorkerCtx *ctx = (WorkerCtx *)arg;
    WaitForSingleObject(ctx->start_evt, 10000u);
    int ok = 0;
    if (strcmp(ctx->target, "hid") == 0)
        ok = exercise_hid_once(ctx->proxy);
    else if (strcmp(ctx->target, "iphlpapi") == 0)
        ok = exercise_iphlpapi_once(ctx->proxy);
    else if (strcmp(ctx->target, "dbghelp") == 0)
        ok = exercise_dbghelp_once(ctx->proxy);
    if (!ok) InterlockedIncrement(&ctx->fail_count);
    return 0;
}

static int verify_dbghelp_extras(HMODULE proxy)
{
    if (!GetProcAddress(proxy, "MiniDumpWriteDump")) return 0;
    if (!GetProcAddress(proxy, "MiniDumpReadDumpStream")) return 0;
    /* Verify ordinal-only slots imported by dbgeng.dll exist in export table without guessing prototypes. */
    static const unsigned short dbgeng_ords[] = { 1102u, 1103u, 1116u, 1119u, 1120u };
    for (size_t i = 0; i < sizeof(dbgeng_ords) / sizeof(dbgeng_ords[0]); i++) {
        if (!GetProcAddress(proxy, (LPCSTR)(uintptr_t)dbgeng_ords[i])) {
            fprintf(stderr, "[harness] FAIL: dbghelp ordinal #%u not exported\n", dbgeng_ords[i]);
            return 0;
        }
    }
    /* Resolving forwarded MiniDump* exports must bring in System32\dbgcore.dll, never a local hijack. */
    HMODULE dbgcore = GetModuleHandleW(L"dbgcore.dll");
    if (dbgcore) {
        WCHAR sys_dir[MAX_PATH], expected[MAX_PATH], actual[MAX_PATH];
        UINT n = GetSystemDirectoryW(sys_dir, MAX_PATH);
        if (!n || n >= MAX_PATH || _snwprintf(expected, MAX_PATH, L"%ls\\dbgcore.dll", sys_dir) <= 0 ||
            !GetModuleFileNameW(dbgcore, actual, MAX_PATH) || !path_ieq_w(actual, expected)) {
            fprintf(stderr, "[harness] FAIL: unexpected dbgcore.dll origin\n");
            return 0;
        }
    }
    return 1;
}

static int run_exercise(const char *target, const WCHAR *dll_path, int rounds)
{
    const WCHAR *dll_name = NULL;
    if (strcmp(target, "hid") == 0)
        dll_name = L"hid.dll";
    else if (strcmp(target, "iphlpapi") == 0)
        dll_name = L"iphlpapi.dll";
    else if (strcmp(target, "dbghelp") == 0)
        dll_name = L"dbghelp.dll";
    else {
        fprintf(stderr, "[harness] Unknown target: %s\n", target);
        return 1;
    }

    for (int r = 0; r < rounds; r++) {
        HMODULE proxy = LoadLibraryW(dll_path);
        if (!proxy) {
            fprintf(stderr, "[harness] LoadLibraryW failed (round %d, err=%lu)\n", r + 1, GetLastError());
            return 1;
        }

        WorkerCtx ctx;
        ctx.target = target;
        ctx.proxy = proxy;
        ctx.fail_count = 0;
        ctx.start_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (!ctx.start_evt) {
            FreeLibrary(proxy);
            return 1;
        }

        HANDLE threads[CONCURRENT_THREADS];
        for (int i = 0; i < CONCURRENT_THREADS; i++) {
            threads[i] = CreateThread(NULL, 0, concurrent_worker, &ctx, 0, NULL);
            if (!threads[i]) {
                SetEvent(ctx.start_evt);
                for (int j = 0; j < i; j++) {
                    WaitForSingleObject(threads[j], 10000u);
                    CloseHandle(threads[j]);
                }
                CloseHandle(ctx.start_evt);
                FreeLibrary(proxy);
                return 1;
            }
        }

        SetEvent(ctx.start_evt);
        DWORD wait_rc = WaitForMultipleObjects(CONCURRENT_THREADS, threads, TRUE, 15000u);
        for (int i = 0; i < CONCURRENT_THREADS; i++)
            CloseHandle(threads[i]);
        CloseHandle(ctx.start_evt);

        if (wait_rc != WAIT_OBJECT_0 || ctx.fail_count != 0) {
            fprintf(stderr, "[harness] FAIL: concurrent exercise wait=%lu fails=%ld (round %d)\n", wait_rc,
                    (long)ctx.fail_count, r + 1);
            FreeLibrary(proxy);
            return 1;
        }

        if (strcmp(target, "dbghelp") == 0 && !verify_dbghelp_extras(proxy)) {
            FreeLibrary(proxy);
            return 1;
        }

        /* Allow the proxy's background worker to complete its process gate check & exit cleanly. */
        Sleep(100u);

        if (!verify_mapped_modules(dll_path, dll_name)) {
            FreeLibrary(proxy);
            return 1;
        }

        if (!FreeLibrary(proxy)) {
            fprintf(stderr, "[harness] FreeLibrary failed (err=%lu)\n", GetLastError());
            return 1;
        }
    }

    printf("[harness] %s exercise (%d round(s), %d concurrent threads): PASS\n", target, rounds, CONCURRENT_THREADS);
    return 0;
}

static unsigned char *build_synthetic_exe(size_t *out_sz, const char *const *imports, size_t n_imp, int is_dll,
                                          WORD machine)
{
    const size_t raw_off = 0x200;
    const size_t sec_rva = 0x1000;
    const size_t sec_sz = 0x400;
    size_t total = raw_off + sec_sz;
    unsigned char *buf = (unsigned char *)calloc(1u, total);
    if (!buf) return NULL;

    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)buf;
    dos->e_magic = IMAGE_DOS_SIGNATURE;
    dos->e_lfanew = 0x80;

    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(buf + 0x80);
    nt->Signature = IMAGE_NT_SIGNATURE;
    nt->FileHeader.Machine = machine;
    nt->FileHeader.NumberOfSections = 1;
    nt->FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
    nt->FileHeader.Characteristics = (WORD)(IMAGE_FILE_EXECUTABLE_IMAGE | (is_dll ? IMAGE_FILE_DLL : 0));
    nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt->OptionalHeader.SizeOfImage = (DWORD)(sec_rva + sec_sz);
    nt->OptionalHeader.NumberOfRvaAndSizes = 16;
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = (DWORD)sec_rva;
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size =
        (DWORD)((n_imp + 1u) * sizeof(IMAGE_IMPORT_DESCRIPTOR));

    IMAGE_SECTION_HEADER *sec =
        (IMAGE_SECTION_HEADER *)((unsigned char *)&nt->OptionalHeader + nt->FileHeader.SizeOfOptionalHeader);
    memcpy(sec->Name, ".idata\0\0", 8u);
    sec->Misc.VirtualSize = (DWORD)sec_sz;
    sec->VirtualAddress = (DWORD)sec_rva;
    sec->SizeOfRawData = (DWORD)sec_sz;
    sec->PointerToRawData = (DWORD)raw_off;

    IMAGE_IMPORT_DESCRIPTOR *descs = (IMAGE_IMPORT_DESCRIPTOR *)(buf + raw_off);
    size_t str_cursor = (n_imp + 1u) * sizeof(IMAGE_IMPORT_DESCRIPTOR);
    for (size_t i = 0; i < n_imp; i++) {
        size_t len = strlen(imports[i]) + 1u;
        descs[i].Name = (DWORD)(sec_rva + str_cursor);
        memcpy(buf + raw_off + str_cursor, imports[i], len);
        str_cursor += len;
    }

    *out_sz = total;
    return buf;
}

static int run_process_gate_tests(const WCHAR *real_exe_path)
{
    /* 1. Self process (helper harness) must be rejected. */
    WCHAR dir[MAX_PATH];
    wcscpy(dir, L"stale");
    if (sr_process_is_game_host(GetModuleHandleW(NULL), dir, MAX_PATH) || dir[0] != 0) {
        fprintf(stderr, "[harness] FAIL: helper process was accepted as game host\n");
        return 1;
    }

    /* 2. Synthetic PE64 matrix (no .rsrc version resource required). */
    const char *good_imps[] = { "KERNEL32.dll", "d3d11.dll", "DINPUT8.DLL", "HFFBSDK.dll" };
    const char *helper_imps[] = { "KERNEL32.dll", "d3d11.dll", "dinput8.dll" };
    size_t sz = 0;
    unsigned char *good = build_synthetic_exe(&sz, good_imps, 4, 0, IMAGE_FILE_MACHINE_AMD64);
    if (!good) return 1;
    int ok = 1;
    if (!sr_process_match_game_image(L"D:\\Copy\\Sources\\Bin\\SnowRunner.exe", good, sz, 0)) ok = 0;
    if (!sr_process_match_game_image(L"D:\\Copy\\.\\Sources\\Bin\\.\\SNOWRUNNER.EXE", good, sz, 0)) ok = 0;
    if (sr_process_match_game_image(L"D:\\Copy\\Sources\\Bin\\crash_reporter.exe", good, sz, 0)) ok = 0;
    if (sr_process_match_game_image(L"D:\\Copy\\Sources\\Bin\\SnowRunner.exe", good, 64u, 0)) ok = 0;
    free(good);

    unsigned char *missing_rt = build_synthetic_exe(&sz, helper_imps, 3, 0, IMAGE_FILE_MACHINE_AMD64);
    if (!missing_rt) return 1;
    if (sr_process_match_game_image(L"D:\\Copy\\Sources\\Bin\\SnowRunner.exe", missing_rt, sz, 0)) ok = 0;
    free(missing_rt);

    unsigned char *as_dll = build_synthetic_exe(&sz, good_imps, 4, 1, IMAGE_FILE_MACHINE_AMD64);
    if (!as_dll) return 1;
    if (sr_process_match_game_image(L"D:\\Copy\\Sources\\Bin\\SnowRunner.exe", as_dll, sz, 0)) ok = 0;
    free(as_dll);

    unsigned char *as_x86 = build_synthetic_exe(&sz, good_imps, 4, 0, IMAGE_FILE_MACHINE_I386);
    if (!as_x86) return 1;
    if (sr_process_match_game_image(L"D:\\Copy\\Sources\\Bin\\SnowRunner.exe", as_x86, sz, 0)) ok = 0;
    free(as_x86);

    if (!ok) {
        fprintf(stderr, "[harness] FAIL: synthetic process gate matrix failed\n");
        return 1;
    }

    /* 3. Optional real pristine SnowRunner binary check (raw file + real mapped image + stripped .rsrc). */
    if (real_exe_path && *real_exe_path) {
        HANDLE f =
            CreateFileW(real_exe_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER fsz;
            if (GetFileSizeEx(f, &fsz) && fsz.QuadPart > 0 && fsz.QuadPart < 128LL * 1024LL * 1024LL) {
                size_t len = (size_t)fsz.QuadPart;
                unsigned char *img = (unsigned char *)malloc(len);
                DWORD got = 0;
                if (img && ReadFile(f, img, (DWORD)len, &got, NULL) && got == (DWORD)len) {
                    if (!sr_process_match_game_image(L"E:\\AltCopy\\Sources\\Bin\\SnowRunner.exe", img, len, 0)) ok = 0;
                    if (!sr_process_match_game_image(L"\\\\?\\E:\\AltCopy\\.\\Sources\\Bin\\SnowRunner.exe", img, len,
                                                     0))
                        ok = 0;
                    if (sr_process_match_game_image(L"E:\\AltCopy\\Sources\\Bin\\crash_reporter.exe", img, len, 0))
                        ok = 0;
                    /* Zero out .rsrc directory to prove version resource is not required. */
                    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)img;
                    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(img + dos->e_lfanew);
                    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE].VirtualAddress = 0;
                    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE].Size = 0;
                    if (!sr_process_match_game_image(L"E:\\AltCopy\\Sources\\Bin\\SnowRunner.exe", img, len, 0)) ok = 0;
                } else {
                    ok = 0;
                }
                free(img);
            }
            CloseHandle(f);
        }

        /* Verify the live virtual-memory RVA path (is_mapped_image=1) against a real OS image mapping. */
        HMODULE mapped = LoadLibraryExW(real_exe_path, NULL, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        if (mapped) {
            const unsigned char *base = (const unsigned char *)((uintptr_t)mapped & ~(uintptr_t)3u);
            IMAGE_DOS_HEADER dos;
            memcpy(&dos, base, sizeof(dos));
            if (dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= (LONG)sizeof(IMAGE_DOS_HEADER)) {
                IMAGE_NT_HEADERS64 nt;
                memcpy(&nt, base + (size_t)dos.e_lfanew, sizeof(nt));
                size_t img_sz = (size_t)nt.OptionalHeader.SizeOfImage;
                if (!sr_process_match_game_image(L"E:\\AltCopy\\Sources\\Bin\\SnowRunner.exe", base, img_sz, 1)) ok = 0;
                if (sr_process_match_game_image(L"E:\\AltCopy\\Sources\\Bin\\crash_reporter.exe", base, img_sz, 1))
                    ok = 0;
            } else {
                ok = 0;
            }
            FreeLibrary(mapped);
        } else {
            ok = 0;
        }
        if (!ok) {
            fprintf(stderr, "[harness] FAIL: real game image process gate check failed\n");
            return 1;
        }
    }

    printf("[harness] process gate matrix: PASS\n");
    return 0;
}

int main(void)
{
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    int rc = 2;
    if (argc >= 2 && wcscmp(argv[1], L"--test-process-gate") == 0) {
        rc = run_process_gate_tests(argc >= 3 ? argv[2] : NULL);
    } else if (argc >= 4 && wcscmp(argv[1], L"--exercise") == 0) {
        char target[32];
        if (WideCharToMultiByte(CP_ACP, 0, argv[2], -1, target, (int)sizeof(target), NULL, NULL) <= 0) {
            LocalFree(argv);
            return 1;
        }
        int rounds = 1;
        if (argc >= 6 && wcscmp(argv[4], L"--rounds") == 0) {
            rounds = _wtoi(argv[5]);
            if (rounds < 1) rounds = 1;
        }
        rc = run_exercise(target, argv[3], rounds);
    } else {
        fprintf(stderr,
                "Usage:\n  %ls --test-process-gate [pe_path]\n  %ls --exercise <hid|iphlpapi|dbghelp> <dll_path> "
                "[--rounds N]\n",
                argv[0], argv[0]);
    }
    LocalFree(argv);
    return rc;
}
