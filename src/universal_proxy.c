/*
 * universal_proxy.c — 三合一可靠自识别代理加载器（默认打包为 winmm.dll）
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * 特点：
 *   1. 仅保留实机验证不会被 Windows/Steam 抢先拉起的 3 个可靠系统 DLL 身份
 *      （无需重新编译，直接重命名即可切换）：
 *      winmm.dll（默认，全平台可靠且避开 version/dinput8/dxgi）
 *      / version.dll（全平台可靠） / dinput8.dll（Steam 可靠）
 *   2. 启动时读取自身文件名，仅加载并解析 System32 下对应的那一份系统 DLL；
 *   3. 全部 203 个导出采用纯 x64 汇编尾跳桩转发，完整保留寄存器、栈参数与浮点返回值；
 *   4. 加载 240Hz.asi / SR_Tweaks.asi 时依次扫描：
 *      - 游戏根目录（Sources\Bin\）
 *      - Sources\Bin\plugins\
 *      - Sources\Bin\scripts\
 *      且加载前检查 GetModuleHandleW，若已被其它 ASI 加载器先加载则安全跳过。
 */
#include <stddef.h>
#include <stdint.h>
#include "proxy_exports.h"

typedef unsigned long DWORD;
typedef int BOOL;
typedef void *HANDLE;
typedef void *HMODULE;
typedef void *HINSTANCE;
typedef void *LPVOID;
typedef unsigned int UINT;
typedef wchar_t WCHAR;
typedef DWORD(__stdcall *LPTHREAD_START_ROUTINE)(LPVOID);

#define WINAPI __stdcall
#define MAX_PATH 260
#define INVALID_FILE_ATTRIBUTES ((DWORD) - 1)
#define DLL_PROCESS_ATTACH 1
#define LOAD_WITH_ALTERED_SEARCH_PATH 0x00000008UL
#define TRUE 1

__declspec(dllimport) DWORD WINAPI GetModuleFileNameW(HMODULE, WCHAR *, DWORD);
__declspec(dllimport) HMODULE WINAPI GetModuleHandleW(const WCHAR *);
__declspec(dllimport) UINT WINAPI GetSystemDirectoryW(WCHAR *, UINT);
__declspec(dllimport) HMODULE WINAPI LoadLibraryW(const WCHAR *);
__declspec(dllimport) HMODULE WINAPI LoadLibraryExW(const WCHAR *, HANDLE, DWORD);
__declspec(dllimport) void *WINAPI GetProcAddress(HMODULE, const char *);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) HANDLE WINAPI CreateThread(LPVOID, size_t, LPTHREAD_START_ROUTINE, LPVOID, DWORD, DWORD *);
__declspec(dllimport) BOOL WINAPI DisableThreadLibraryCalls(HMODULE);
__declspec(dllimport) DWORD WINAPI GetFileAttributesW(const WCHAR *);
__declspec(dllimport) DWORD WINAPI GetLastError(void);
__declspec(dllimport) void WINAPI Sleep(DWORD);

__declspec(dllimport) DWORD WINAPI GetCurrentProcessId(void);
__declspec(dllimport) HANDLE WINAPI OpenEventW(DWORD, BOOL, const WCHAR *);
#include "sr_core/sr_layout.h"
#define SR_PROXY_QUERY_ONLY
#include "sr_core/sr_instance.h"

#define AS_NAME(n, idx) #n,
static const char *const g_names[PROXY_TOTAL_COUNT] = { PROXY_EXPORT_LIST(AS_NAME) };
#undef AS_NAME

__attribute__((used)) void *g_proxy_fn[PROXY_TOTAL_COUNT];
static HMODULE g_self_mod;

typedef struct {
    const WCHAR *name;
    int start;
    int count;
} ProxyIdentity;

static const ProxyIdentity g_identities[3] = {
    { L"winmm.dll", PROXY_WINMM_START, PROXY_WINMM_COUNT },
    { L"version.dll", PROXY_VERSION_START, PROXY_VERSION_COUNT },
    { L"dinput8.dll", PROXY_DINPUT8_START, PROXY_DINPUT8_COUNT },
};

static WCHAR wlower(WCHAR c)
{
    return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c;
}

static int w_ieq(const WCHAR *a, const WCHAR *b)
{
    while (*a && *b) {
        if (wlower(*a) != wlower(*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static const ProxyIdentity *detect_identity(void)
{
    WCHAR self_path[MAX_PATH];
    DWORD n, i;
    const WCHAR *base = self_path;
    if (!g_self_mod) return &g_identities[0];
    n = GetModuleFileNameW(g_self_mod, self_path, MAX_PATH);
    if (!n || n >= MAX_PATH) return &g_identities[0];
    for (i = n; i > 0; i--) {
        if (self_path[i - 1] == L'\\' || self_path[i - 1] == L'/') {
            base = &self_path[i];
            break;
        }
    }
    for (i = 0; i < 3; i++) {
        if (w_ieq(base, g_identities[i].name)) return &g_identities[i];
    }
    return &g_identities[0];
}

static int resolve_all(void)
{
    const ProxyIdentity *id = detect_identity();
    WCHAR path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    UINT name_len = 0;
    const WCHAR *s = id->name;
    HMODULE m;
    int i, end;

    while (s[name_len])
        name_len++;
    if (!n || n + 1 + name_len >= MAX_PATH) return 0;

    path[n++] = L'\\';
    for (i = 0; i < (int)name_len; i++)
        path[n + (UINT)i] = s[i];
    path[n + name_len] = 0;

    m = LoadLibraryW(path);
    if (!m) return 0;
    end = id->start + id->count;
    for (i = id->start; i < end; i++) {
        void *fn = GetProcAddress(m, g_names[i]);
        __atomic_store_n(&g_proxy_fn[i], fn, __ATOMIC_RELEASE);
    }
    return 1;
}

/* 3 态原子初始化（0=未开始，1=解析中，2=就绪），防止并发调用竞态。 */
static volatile long g_ready;
__attribute__((used)) void ensure_resolved(void)
{
    if (__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) == 2) return;
    if (__sync_bool_compare_and_swap(&g_ready, 0, 1)) {
        if (resolve_all()) {
            __atomic_store_n(&g_ready, 2, __ATOMIC_RELEASE);
        } else {
            __atomic_store_n(&g_ready, 0, __ATOMIC_RELEASE);
        }
    } else {
        while (__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) == 1)
            Sleep(0);
    }
}

/* ---- 203 个 x64 汇编尾跳转发桩 -------------------------------------- */
#define AS_THUNK(n, idx)                                                                                               \
    ".globl " #n "\n" #n ":\n"                                                                                         \
    "    movq g_proxy_fn+(" #idx "*8)(%rip), %rax\n"                                                                   \
    "    testq %rax, %rax\n"                                                                                           \
    "    jz 1f\n"                                                                                                      \
    "    jmpq *%rax\n"                                                                                                 \
    "1:\n"                                                                                                             \
    "    movl $" #idx ", %eax\n"                                                                                       \
    "    jmp proxy_slow_dispatch\n"

#define UPROXY_STR_(x) #x
#define UPROXY_STR(x) UPROXY_STR_(x)

__asm__(".text\n"
        "proxy_slow_dispatch:\n"
        "    pushq %rax\n"
        "    pushq %rcx\n"
        "    pushq %rdx\n"
        "    pushq %r8\n"
        "    pushq %r9\n"
        "    subq $0x60, %rsp\n"
        "    movaps %xmm0, 0x20(%rsp)\n"
        "    movaps %xmm1, 0x30(%rsp)\n"
        "    movaps %xmm2, 0x40(%rsp)\n"
        "    movaps %xmm3, 0x50(%rsp)\n"
        "    call ensure_resolved\n"
        "    movaps 0x20(%rsp), %xmm0\n"
        "    movaps 0x30(%rsp), %xmm1\n"
        "    movaps 0x40(%rsp), %xmm2\n"
        "    movaps 0x50(%rsp), %xmm3\n"
        "    addq $0x60, %rsp\n"
        "    popq %r9\n"
        "    popq %r8\n"
        "    popq %rdx\n"
        "    popq %rcx\n"
        "    popq %rax\n"
        "    movl %eax, %r11d\n"
        "    leaq g_proxy_fn(%rip), %r10\n"
        "    movq (%r10,%rax,8), %rax\n"
        "    testq %rax, %rax\n"
        "    jz 2f\n"
        "    jmpq *%rax\n"
        "2:\n"
        "    cmpl $" UPROXY_STR(PROXY_DINPUT8_START) ", %r11d\n"
                                                     "    jb 3f\n"
                                                     "    cmpl $(" UPROXY_STR(
                                                         PROXY_DINPUT8_START) " + 5), %r11d\n"
                                                                              "    jae 3f\n"
                                                                              "    movl $0x80004001, %eax\n"
                                                                              "    retq\n"
                                                                              "3:\n"
                                                                              "    xorl %eax, %eax\n"
                                                                              "    retq\n" PROXY_EXPORT_LIST(AS_THUNK));
#undef AS_THUNK

/* ---- 加载 240Hz.asi / SR_Tweaks.asi（根目录 / plugins / scripts） ---- */
static int try_load_asi(const WCHAR *dir, const WCHAR *mod_name, const char *label)
{
    static const WCHAR *const subdirs[3] = { L"\\", L"\\plugins\\", L"\\scripts\\" };
    WCHAR path[MAX_PATH + 64];
    int si;

    if (GetModuleHandleW(mod_name)) return 1;
    for (si = 0; si < 3; si++) {
        WCHAR *p = path;
        WCHAR *endp = path + MAX_PATH + 63;
        const WCHAR *sub = subdirs[si];
        const WCHAR *name = mod_name;
        DWORD i;
        HMODULE m;
        for (i = 0; dir[i] && p < endp; i++)
            *p++ = dir[i];
        while (*sub && p < endp)
            *p++ = *sub++;
        while (*name && p < endp)
            *p++ = *name++;
        *p = 0;
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) continue;
        if (sr_engine_present(NULL) || GetModuleHandleW(mod_name)) return 1;
        m = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!m) {
            sr_loader_failure(dir, label, GetLastError());
            return 0;
        }
        return 1;
    }
    return 0;
}

static DWORD WINAPI loader_thread(LPVOID param)
{
    WCHAR dir[MAX_PATH];
    DWORD n, i;
    (void)param;

    n = GetModuleFileNameW(NULL, dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return 0;
    for (i = n; i > 0; i--) {
        if (dir[i - 1] == L'\\' || dir[i - 1] == L'/') {
            dir[i - 1] = 0;
            break;
        }
    }

    SrLayout layout;
    if (!sr_layout_resolve(dir, NULL, &layout)) return 0;
    if (!sr_engine_present(NULL)) {
        if (layout.engine[0]) {
            sr_launch_attempt(&layout);
            if (!LoadLibraryExW(layout.engine, NULL, LOAD_WITH_ALTERED_SEARCH_PATH))
                sr_loader_failure(layout.runtime, "SR_Engine.asi", GetLastError());
        } else {
            try_load_asi(dir, L"240Hz.asi", "240Hz.asi");
            try_load_asi(dir, L"SR_Tweaks.asi", "SR_Tweaks.asi");
        }
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HANDLE t;
        g_self_mod = inst;
        DisableThreadLibraryCalls(inst);
        t = CreateThread(NULL, 0, loader_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
