/*
 * candidate_proxy.c — Standalone per-target proxy loader for C2 candidates
 *                     (hid.dll / iphlpapi.dll / dbghelp.dll)
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Design highlights:
 *   1. Each candidate compiles into its own DLL with a generated export header/.def
 *      preserving named exports, NONAME ordinal-only slots, and forwarder semantics.
 *   2. Loads the genuine System32 module with LOAD_LIBRARY_SEARCH_SYSTEM32 (fallback
 *      LoadLibraryW on legacy systems), verifies mapped path and image bounds to
 *      prevent self-resolution or recursion.
 *   3. Cross-version safe resolution: named exports resolve by name; ordinal-only
 *      slots are cross-checked against the live System32 PE export directory so a
 *      slot reused by a different named export on another Windows build is rejected
 *      instead of mis-dispatched.
 *   4. Lock-free 4-instruction x64 fast tail-jump path; slow path preserves all
 *      argument registers (including XMM0..3) and LastError, guards same-thread
 *      reentrancy against self-deadlock, and sets real Win32 error codes (126/127)
 *      on genuine missing exports.
 *   5. Strictly separates system API forwarding from SR_Engine loading: pre-warms
 *      exports in the worker thread, gates engine startup with sr_process_is_game_host
 *      and sr_layout_resolve so helper binaries and faulted layouts never touch disk
 *      or disrupt system API forwarding.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>

#include "sr_core/sr_layout.h"
#include "sr_core/sr_process_gate.h"
#define SR_PROXY_QUERY_ONLY
#include "sr_core/sr_instance.h"

#ifdef SR_CANDIDATE_USE_GEN
#include "candidate_exports.h"
#else
/* Fallback placeholder for standalone static analysis (e.g. cppcheck on src/). */
#define SR_CAND_DLL_NAME_W L"hid.dll"
#define SR_CAND_DLL_NAME_A "hid.dll"
#define SR_CAND_EXPORT_BASE 1u
#define SR_CAND_EXPORT_COUNT 1u
#define SR_CAND_NAMED_COUNT 1u
#define SR_CAND_ORDINAL_ONLY_COUNT 0u
#define SR_CAND_FORWARDER_COUNT 0u
#define SR_CAND_ALIAS_GROUP_COUNT 0u
#define SR_CAND_EXPORT_LIST(X) X(0, 1u, 0u, "HidD_GetHidGuid", 0u, 0)
#define SR_CAND_THUNK_LIST(T) T(0)
#endif

#define SR_CAND_FLAG_ORDINAL_ONLY 1u
#define SR_CAND_FLAG_FORWARDER 2u

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800UL
#endif

typedef struct {
    unsigned short ordinal;
    unsigned short flags;
    const char *name;
    unsigned int leader;
} CandExportDesc;

#define AS_DESC(idx, ord, flg, nm, leader, error) { (unsigned short)(ord), (unsigned short)(flg), nm, leader },
static const CandExportDesc g_cand_descs[SR_CAND_EXPORT_COUNT] = { SR_CAND_EXPORT_LIST(AS_DESC) };
#undef AS_DESC

#define AS_ERROR(idx, ord, flg, nm, leader, error) error,
__attribute__((used)) const DWORD g_cand_error[SR_CAND_EXPORT_COUNT] = { SR_CAND_EXPORT_LIST(AS_ERROR) };
#undef AS_ERROR

__attribute__((used)) void *g_cand_fn[SR_CAND_EXPORT_COUNT];

static HMODULE g_self_mod = NULL;
static uintptr_t g_self_base = 0;
static size_t g_self_size = 0;

static HMODULE g_real_mod = NULL;
static volatile long g_ready = 0; /* 0=uninit, 1=resolving, 2=ready, 3=load_failed */
static volatile DWORD g_resolving_tid = 0;

static WCHAR cand_wlower(WCHAR c)
{
    return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c;
}

static int cand_fold_path(const WCHAR *src, WCHAR *dst, DWORD cap)
{
    DWORD out = 0;
    if (!src || !*src || !dst || cap == 0) return 0;
    if (src[0] == L'\\' && src[1] == L'\\' && src[2] == L'?' && src[3] == L'\\' && src[4] && src[5] == L':') {
        src += 4;
    }
    while (*src) {
        if (out + 1 >= cap) return 0;
        WCHAR c = *src++;
        if (c == L'/') c = L'\\';
        dst[out++] = c;
        if (c == L'\\') {
            while (src[0] == L'.' && (src[1] == L'\\' || src[1] == L'/'))
                src += 2;
        }
    }
    dst[out] = 0;
    return 1;
}

static int cand_path_ieq(const WCHAR *a, const WCHAR *b)
{
    WCHAR fa[MAX_PATH], fb[MAX_PATH];
    if (!cand_fold_path(a, fa, MAX_PATH) || !cand_fold_path(b, fb, MAX_PATH)) return 0;
    for (DWORD i = 0;; i++) {
        if (cand_wlower(fa[i]) != cand_wlower(fb[i])) return 0;
        if (fa[i] == 0) return 1;
    }
}

static size_t cand_pe_image_size(HMODULE mod)
{
    if (!mod) return 0;
    const unsigned char *base = (const unsigned char *)mod;
    IMAGE_DOS_HEADER dos;
    memcpy(&dos, base, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < (LONG)sizeof(IMAGE_DOS_HEADER) || dos.e_lfanew > 0x100000)
        return 0;
    IMAGE_NT_HEADERS64 nt;
    memcpy(&nt, base + (size_t)dos.e_lfanew, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;
    return (size_t)nt.OptionalHeader.SizeOfImage;
}

static int cand_is_self_address(const void *fn)
{
    if (!fn || !g_self_base || !g_self_size) return 0;
    uintptr_t addr = (uintptr_t)fn;
    return addr >= g_self_base && (addr - g_self_base) < g_self_size;
}

/*
 * Verify against the live System32 PE export directory that 'ordinal' is still an
 * active, non-empty, ordinal-only (unnamed) slot before calling GetProcAddress by
 * ordinal. Prevents cross-version ordinal collisions (e.g. dbghelp #1120).
 */
static int cand_verify_live_ordinal_only(HMODULE real_mod, unsigned short ordinal)
{
    size_t img_sz = cand_pe_image_size(real_mod);
    if (img_sz < sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64)) return 0;
    const unsigned char *base = (const unsigned char *)real_mod;
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    memcpy(&dos, base, sizeof(dos));
    memcpy(&nt, base + (size_t)dos.e_lfanew, sizeof(nt));
    if (nt.OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT) return 0;

    DWORD exp_rva = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    DWORD exp_sz = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size;
    if (!exp_rva || exp_sz < sizeof(IMAGE_EXPORT_DIRECTORY) ||
        (size_t)exp_rva + sizeof(IMAGE_EXPORT_DIRECTORY) > img_sz)
        return 0;

    IMAGE_EXPORT_DIRECTORY exp;
    memcpy(&exp, base + exp_rva, sizeof(exp));
    if (ordinal < exp.Base) return 0;
    DWORD func_idx = (DWORD)ordinal - exp.Base;
    if (func_idx >= exp.NumberOfFunctions) return 0;
    if (!exp.AddressOfFunctions || (size_t)exp.AddressOfFunctions + (size_t)exp.NumberOfFunctions * 4u > img_sz)
        return 0;

    DWORD fn_rva = 0;
    memcpy(&fn_rva, base + exp.AddressOfFunctions + (size_t)func_idx * 4u, sizeof(fn_rva));
    if (fn_rva == 0) return 0;

    if (exp.NumberOfNames > 0) {
        if (!exp.AddressOfNameOrdinals || (size_t)exp.AddressOfNameOrdinals + (size_t)exp.NumberOfNames * 2u > img_sz)
            return 0;
        const unsigned short *name_ords = (const unsigned short *)(base + exp.AddressOfNameOrdinals);
        for (DWORD i = 0; i < exp.NumberOfNames; i++) {
            if ((DWORD)name_ords[i] == func_idx) return 0; /* Named on this Windows build -> reject ordinal guess */
        }
    }
    return 1;
}

static void *cand_resolve_one(HMODULE real_mod, unsigned int idx)
{
    if (!real_mod || idx >= SR_CAND_EXPORT_COUNT) return NULL;
    const CandExportDesc *d = &g_cand_descs[idx];
    void *fn = NULL;
    if (d->flags & SR_CAND_FLAG_ORDINAL_ONLY) {
        if (cand_verify_live_ordinal_only(real_mod, d->ordinal)) {
            fn = (void *)GetProcAddress(real_mod, (LPCSTR)(uintptr_t)d->ordinal);
        }
    } else if (d->name) {
        fn = (void *)GetProcAddress(real_mod, d->name);
    }
    if (cand_is_self_address(fn)) return NULL;
    return fn;
}

/* One shared jump cannot distinguish the requested alias. Never guess if
 * another Windows build has split the group or reused an ordinal. */
static void *cand_resolve_entry(HMODULE real_mod, unsigned int idx)
{
    if (!real_mod || idx >= SR_CAND_EXPORT_COUNT || g_cand_descs[idx].leader != idx) return NULL;
    void *fn = cand_resolve_one(real_mod, idx);
    if (!fn) return NULL;
    for (unsigned int i = idx + 1; i < SR_CAND_EXPORT_COUNT; ++i) {
        if (g_cand_descs[i].leader == idx && cand_resolve_one(real_mod, i) != fn) {
            OutputDebugStringW(L"SR: system export aliases changed; rebuild " SR_CAND_DLL_NAME_W);
            return NULL;
        }
    }
    return fn;
}

#ifdef SR_CANDIDATE_TEST
extern void cand_test_reenter(HMODULE original);
#endif

static int cand_load_and_resolve_all(void)
{
    WCHAR sys_path[MAX_PATH], mapped_path[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys_path, MAX_PATH);
    const WCHAR *dll_name = SR_CAND_DLL_NAME_W;
    UINT name_len = 0;
    while (dll_name[name_len])
        name_len++;
    if (!n || n + 1u + name_len >= MAX_PATH) return 0;

    sys_path[n++] = L'\\';
    for (UINT i = 0; i <= name_len; i++)
        sys_path[n + i] = dll_name[i];

#ifdef SR_CANDIDATE_TEST
    cand_test_reenter(NULL);
#endif
    HMODULE m = LoadLibraryExW(sys_path, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m && GetLastError() == ERROR_INVALID_PARAMETER) {
        m = LoadLibraryW(sys_path);
    }
    if (!m || m == g_self_mod) return 0;

    DWORD mn = GetModuleFileNameW(m, mapped_path, MAX_PATH);
    if (!mn || mn >= MAX_PATH || !cand_path_ieq(mapped_path, sys_path)) {
        FreeLibrary(m);
        return 0;
    }

    __atomic_store_n(&g_real_mod, m, __ATOMIC_RELEASE);
#ifdef SR_CANDIDATE_TEST
    cand_test_reenter(m);
#endif
    for (unsigned int i = 0; i < SR_CAND_EXPORT_COUNT; i++) {
        void *fn = cand_resolve_entry(m, i);
        __atomic_store_n(&g_cand_fn[i], fn, __ATOMIC_RELEASE);
    }
    return 1;
}

__attribute__((used)) void *cand_resolve_slot(unsigned int idx)
{
    DWORD saved_err = GetLastError();
    long state = __atomic_load_n(&g_ready, __ATOMIC_ACQUIRE);

    if (state == 0) {
        if (__sync_bool_compare_and_swap(&g_ready, 0, 1)) {
            __atomic_store_n(&g_resolving_tid, GetCurrentThreadId(), __ATOMIC_RELEASE);
            int ok = cand_load_and_resolve_all();
            __atomic_store_n(&g_resolving_tid, 0u, __ATOMIC_RELEASE);
            state = ok ? 2 : 3;
            __atomic_store_n(&g_ready, state, __ATOMIC_RELEASE);
        } else {
            state = __atomic_load_n(&g_ready, __ATOMIC_ACQUIRE);
        }
    }

    if (state == 1) {
        if (GetCurrentThreadId() == __atomic_load_n(&g_resolving_tid, __ATOMIC_ACQUIRE)) {
            /* Same-thread reentrancy during LoadLibrary/GetProcAddress: never self-deadlock. */
            if (idx == 0xFFFFFFFFu) {
                SetLastError(saved_err);
                return NULL;
            }
            HMODULE m = __atomic_load_n(&g_real_mod, __ATOMIC_ACQUIRE);
            void *fn = cand_resolve_entry(m, idx);
            if (fn) {
                __atomic_store_n(&g_cand_fn[idx], fn, __ATOMIC_RELEASE);
                SetLastError(saved_err);
                return fn;
            }
            SetLastError(ERROR_PROC_NOT_FOUND);
            return NULL;
        }
        while ((state = __atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) == 1)
            Sleep(0);
    }

    if (idx == 0xFFFFFFFFu) {
        SetLastError(saved_err);
        return NULL;
    }
    if (idx < SR_CAND_EXPORT_COUNT) {
        void *fn = __atomic_load_n(&g_cand_fn[idx], __ATOMIC_ACQUIRE);
        if (fn) {
            SetLastError(saved_err);
            return fn;
        }
    }
    SetLastError(state == 3 ? ERROR_MOD_NOT_FOUND : ERROR_PROC_NOT_FOUND);
    return NULL;
}

/* ---- Generated x64 tail-jump thunks ---------------------------------- */
#define AS_CAND_THUNK(idx)                                                                                             \
    ".globl sr_cand_thunk_" #idx "\n"                                                                                  \
    "sr_cand_thunk_" #idx ":\n"                                                                                        \
    "    movq g_cand_fn+(" #idx "*8)(%rip), %rax\n"                                                                    \
    "    testq %rax, %rax\n"                                                                                           \
    "    jz 1f\n"                                                                                                      \
    "    jmpq *%rax\n"                                                                                                 \
    "1:\n"                                                                                                             \
    "    movl $" #idx ", %eax\n"                                                                                       \
    "    jmp cand_slow_dispatch\n"

__asm__(".text\n"
        "cand_slow_dispatch:\n"
        "    pushq %rax\n"
        "    pushq %rcx\n"
        "    pushq %rdx\n"
        "    pushq %r8\n"
        "    pushq %r9\n"
        "    pushq %r10\n"
        "    pushq %r11\n"
        "    subq $0x60, %rsp\n"
        "    movaps %xmm0, 0x20(%rsp)\n"
        "    movaps %xmm1, 0x30(%rsp)\n"
        "    movaps %xmm2, 0x40(%rsp)\n"
        "    movaps %xmm3, 0x50(%rsp)\n"
        "    movl %eax, %ecx\n"
        "    call cand_resolve_slot\n"
        "    movaps 0x20(%rsp), %xmm0\n"
        "    movaps 0x30(%rsp), %xmm1\n"
        "    movaps 0x40(%rsp), %xmm2\n"
        "    movaps 0x50(%rsp), %xmm3\n"
        "    addq $0x60, %rsp\n"
        "    popq %r11\n"
        "    popq %r10\n"
        "    popq %r9\n"
        "    popq %r8\n"
        "    popq %rdx\n"
        "    popq %rcx\n"
        "    popq %r11\n" /* Saved slot index; r11 is volatile on Windows x64. */
        "    testq %rax, %rax\n"
        "    jz 2f\n"
        "    jmpq *%rax\n"
        "2:\n"
        "    leaq g_cand_error(%rip), %r10\n"
        "    movl (%r10,%r11,4), %eax\n"
        "    retq\n" SR_CAND_THUNK_LIST(AS_CAND_THUNK));
#undef AS_CAND_THUNK

static DWORD WINAPI cand_loader_thread(LPVOID param)
{
    HMODULE pin = (HMODULE)param;
    WCHAR dir[MAX_PATH];

    /* 1. Pre-warm real System32 exports before any crash/diagnostic path fires. */
    (void)cand_resolve_slot(0xFFFFFFFFu);

    /* 2. Strict process gate: helper EXEs and renamed non-game binaries touch nothing. */
    if (!sr_process_is_game_host(g_self_mod, dir, MAX_PATH)) {
        OutputDebugStringW(L"SR: candidate proxy (" SR_CAND_DLL_NAME_W L") skipped non-game host process");
    } else {
        SrLayout layout;
        if (sr_layout_resolve(dir, NULL, &layout) && layout.engine[0]) {
            if (sr_engine_present(NULL)) {
                OutputDebugStringW(L"SR: candidate proxy (" SR_CAND_DLL_NAME_W L") engine already present, skipped");
            } else {
                OutputDebugStringW(L"SR: candidate proxy (" SR_CAND_DLL_NAME_W L") loading engine");
                sr_launch_attempt(&layout);
                if (!LoadLibraryExW(layout.engine, NULL, LOAD_WITH_ALTERED_SEARCH_PATH)) {
                    sr_loader_failure(layout.runtime, "SR_Engine.asi", GetLastError());
                }
            }
        }
    }

    if (pin) FreeLibraryAndExitThread(pin, 0);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HMODULE pin = NULL;
        HANDLE t;
        g_self_mod = (HMODULE)inst;
        g_self_base = (uintptr_t)inst;
        g_self_size = cand_pe_image_size(g_self_mod);
        DisableThreadLibraryCalls(inst);

        /* Pin module across worker lifetime so early FreeLibrary cannot unmap running code. */
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&g_self_mod, &pin)) {
            pin = NULL;
        }
        t = CreateThread(NULL, 0, cand_loader_thread, pin, 0, NULL);
        if (t) {
            CloseHandle(t);
        } else if (pin) {
            /* Do not FreeLibrary inside DllMain; fallback safely to lazy slow-path resolution. */
            (void)pin;
        }
    }
    return TRUE;
}
