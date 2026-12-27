#ifndef SR_INSTANCE_H
#define SR_INSTANCE_H

/* Shared with the CRT-free proxy. DllMain attachments are serialized by
 * Windows. No waits, disk IO or logging under the loader lock. */
static inline void sr_instance_name(WCHAR *name, WCHAR role)
{
    DWORD pid = GetCurrentProcessId();
    const WCHAR *prefix = L"Local\\SnowRunner.SR.v1.";
    while (*prefix)
        *name++ = *prefix++;
    *name++ = role;
    for (unsigned int i = 0; i < 8; ++i) {
        *name++ = L"0123456789ABCDEF"[pid & 15u];
        pid >>= 4;
    }
    *name = 0;
}

static inline int sr_instance_present(WCHAR role)
{
    WCHAR name[64];
    sr_instance_name(name, role);
    HANDLE h = OpenEventW(0x00100000u, 0, name); /* SYNCHRONIZE */
    if (!h) return GetLastError() != 2u;         /* Only FILE_NOT_FOUND means absent. */
    CloseHandle(h);
    return 1;
}

static inline int sr_engine_present(HMODULE self)
{
    HMODULE asi = GetModuleHandleW(L"SR_Engine.asi");
    HMODULE dll = GetModuleHandleW(L"SR_Engine.dll");
    return (asi && asi != self) || (dll && dll != self) || sr_instance_present('E');
}

#ifndef SR_PROXY_QUERY_ONLY
static inline HANDLE sr_instance_claim(WCHAR role)
{
    WCHAR name[64];
    sr_instance_name(name, role);
    HANDLE h = CreateEventW(NULL, TRUE, FALSE, name);
    if (h && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(h);
        return NULL;
    }
    return h;
}

/* Keep one handle per active role until process exit, even if a worker
 * returns early. A failed boot may have already touched shared state. */
static inline void sr_start_once(HMODULE self, WCHAR role, LPTHREAD_START_ROUTINE worker)
{
    if (sr_engine_present(self)) {
        if (role == 'E') (void)sr_instance_claim('D');
        return;
    }
    HANDLE owner = sr_instance_claim(role);
    if (!owner) return;
    HANDLE thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (thread)
        CloseHandle(thread);
    else
        CloseHandle(owner);
}

static inline int sr_standalone_present(void)
{
    return sr_instance_present('H') || sr_instance_present('T') || sr_instance_present('C');
}
#endif
#endif
