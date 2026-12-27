#ifndef SR_CORE_HOT_RELOAD_H
#define SR_CORE_HOT_RELOAD_H

/* ------------------------------------------------------------------ */
/* Generic INI directory watcher & foreground hotkey loop             */
/* ------------------------------------------------------------------ */
typedef HWND(WINAPI *PFN_SrGetForegroundWindow)(void);
typedef DWORD(WINAPI *PFN_SrGetWindowThreadProcessId)(HWND, LPDWORD);
typedef SHORT(WINAPI *PFN_SrGetAsyncKeyState)(int);

typedef struct {
    DWORD wt_lo;
    DWORD wt_hi;
    DWORD sz_lo;
} SrIniStamp;

typedef struct {
    const WCHAR *ini_dir;
    const WCHAR *ini_path;
    const WCHAR *ini_name;
    int watch_file;
    int watch_hotkeys;
    int beep_on_ok;
    int reload_vk; /* e.g. VK_F9 */
    int toggle_vk; /* e.g. VK_F10, or 0 if unused */
    volatile LONG *stop_flag;
    void *user_ctx;
    int (*on_reload)(void *user_ctx);
    int (*on_toggle)(void *user_ctx, DWORD *out_beep_hz);
    void (*on_flush_log)(void *user_ctx);
    void (*on_tick)(void *user_ctx, ULONGLONG now_ms);
} SrHotWatchConfig;

/* Resolve both bindings once at startup for the unified and standalone watchers. */
static inline void sr_bind_hotkeys(int parent, int reload, int toggle, int module_vk, int *reload_vk, int *toggle_vk)
{
    *reload_vk = parent && reload ? VK_F9 : 0;
    *toggle_vk = parent && toggle ? module_vk : 0;
}

static inline int sr_ini_get_stamp(const WCHAR *ini_path, SrIniStamp *st)
{
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!ini_path || !ini_path[0] || !GetFileAttributesExW(ini_path, GetFileExInfoStandard, &fad)) return 0;
    st->wt_lo = fad.ftLastWriteTime.dwLowDateTime;
    st->wt_hi = fad.ftLastWriteTime.dwHighDateTime;
    st->sz_lo = fad.nFileSizeLow;
    return 1;
}

static inline int sr_ini_stamp_changed(const SrIniStamp *a, const SrIniStamp *b)
{
    return a->wt_lo != b->wt_lo || a->wt_hi != b->wt_hi || a->sz_lo != b->sz_lo;
}

/* A failed sharing/byte-range lock can outlive the short snapshot retries.
 * Keep a separate stamp for retries. A new save gets its own retry budget. */
typedef struct {
    SrIniStamp stamp;
    unsigned int count;
} SrIniRetry;

static inline ULONGLONG sr_ini_retry_after(SrIniRetry *retry, const SrIniStamp *cur, DWORD error, ULONGLONG now)
{
    if (sr_ini_stamp_changed(&retry->stamp, cur)) {
        retry->stamp = *cur;
        retry->count = 0;
    }
    if ((error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) && retry->count < 4u) {
        return now + (250ULL << retry->count++);
    }
    retry->count = 0;
    return 0;
}

static inline WCHAR sr_wlower(WCHAR c)
{
    return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c;
}

static inline int sr_wname_eq_ci(const WCHAR *a, unsigned int n, const WCHAR *lit)
{
    unsigned int i;
    for (i = 0u; i < n; i++) {
        if (!lit[i] || sr_wlower(a[i]) != sr_wlower(lit[i])) return 0;
    }
    return lit[n] == 0;
}

static inline int sr_is_game_foreground(PFN_SrGetForegroundWindow pfn_fg, PFN_SrGetWindowThreadProcessId pfn_pid)
{
    HWND fg;
    DWORD pid = 0;
    if (!pfn_fg || !pfn_pid) return 0;
    fg = pfn_fg();
    if (!fg) return 0;
    pfn_pid(fg, &pid);
    return pid == GetCurrentProcessId();
}

static inline void sr_hot_watch_loop(const SrHotWatchConfig *cfg)
{
    SrIniStamp last_stamp;
    SrIniRetry retry = { 0 };
    int has_stamp;
    ULONGLONG pending_ms = 0ULL, last_poll_ms = 0ULL;
    HANDLE h_dir = INVALID_HANDLE_VALUE;
    HANDLE h_evt = NULL;
    OVERLAPPED ov;
    __attribute__((aligned(4))) BYTE dir_buf[4096];
    DWORD bytes_ret = 0;
    int watch_armed = 0;
    HMODULE u32;
    PFN_SrGetForegroundWindow pfn_fg = NULL;
    PFN_SrGetWindowThreadProcessId pfn_pid = NULL;
    PFN_SrGetAsyncKeyState pfn_key = NULL;
    int prev_reload = 0, prev_toggle = 0;

    if (!cfg || !cfg->stop_flag) return;
    memset(&last_stamp, 0, sizeof(last_stamp));
    has_stamp = sr_ini_get_stamp(cfg->ini_path, &last_stamp);

    u32 = GetModuleHandleW(L"user32.dll");
    if (!u32) u32 = LoadLibraryW(L"user32.dll");
    if (u32) {
        pfn_fg = (PFN_SrGetForegroundWindow)(void *)GetProcAddress(u32, "GetForegroundWindow");
        pfn_pid = (PFN_SrGetWindowThreadProcessId)(void *)GetProcAddress(u32, "GetWindowThreadProcessId");
        pfn_key = (PFN_SrGetAsyncKeyState)(void *)GetProcAddress(u32, "GetAsyncKeyState");
    }

    if (cfg->watch_file && cfg->ini_dir && cfg->ini_dir[0]) {
        h_dir = CreateFileW(cfg->ini_dir, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
        if (h_dir != INVALID_HANDLE_VALUE) {
            h_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
            if (!h_evt) {
                CloseHandle(h_dir);
                h_dir = INVALID_HANDLE_VALUE;
            }
        }
    }

    while (__atomic_load_n(cfg->stop_flag, __ATOMIC_ACQUIRE) == 0) {
        ULONGLONG now = GetTickCount64();

        if (h_dir != INVALID_HANDLE_VALUE && !watch_armed) {
            memset(&ov, 0, sizeof(ov));
            ov.hEvent = h_evt;
            ResetEvent(h_evt);
            if (ReadDirectoryChangesW(h_dir, dir_buf, (DWORD)sizeof(dir_buf), FALSE,
                                      FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME |
                                          FILE_NOTIFY_CHANGE_SIZE,
                                      &bytes_ret, &ov, NULL)) {
                watch_armed = 1;
            } else {
                CloseHandle(h_dir);
                h_dir = INVALID_HANDLE_VALUE;
                CloseHandle(h_evt);
                h_evt = NULL;
            }
        }

        if (watch_armed) {
            DWORD wr = WaitForSingleObject(h_evt, 50);
            if (__atomic_load_n(cfg->stop_flag, __ATOMIC_ACQUIRE) != 0) break;
            if (wr == WAIT_OBJECT_0) {
                DWORD nb = 0;
                if (GetOverlappedResult(h_dir, &ov, &nb, FALSE) && nb > 0u) {
                    const BYTE *ptr = dir_buf;
                    for (;;) {
                        const FILE_NOTIFY_INFORMATION *fni = (const FILE_NOTIFY_INFORMATION *)ptr;
                        if (cfg->ini_name &&
                            sr_wname_eq_ci(fni->FileName, (unsigned int)(fni->FileNameLength / sizeof(WCHAR)),
                                           cfg->ini_name)) {
                            pending_ms = GetTickCount64() + 180ULL;
                        }
                        if (!fni->NextEntryOffset) break;
                        ptr += fni->NextEntryOffset;
                    }
                }
                watch_armed = 0;
            }
        } else {
            Sleep(50);
            if (__atomic_load_n(cfg->stop_flag, __ATOMIC_ACQUIRE) != 0) break;
            if (cfg->watch_file && !pending_ms && now >= last_poll_ms + 500ULL) {
                SrIniStamp cur;
                last_poll_ms = now;
                if (sr_ini_get_stamp(cfg->ini_path, &cur) && (!has_stamp || sr_ini_stamp_changed(&last_stamp, &cur))) {
                    pending_ms = now + 180ULL;
                }
            }
        }

        if (cfg->watch_file && pending_ms != 0ULL && GetTickCount64() >= pending_ms) {
            SrIniStamp cur;
            int got;
            pending_ms = 0ULL;
            got = sr_ini_get_stamp(cfg->ini_path, &cur);
            if (got && (!has_stamp || sr_ini_stamp_changed(&last_stamp, &cur))) {
                SetLastError(ERROR_SUCCESS);
                int ok = cfg->on_reload && cfg->on_reload(cfg->user_ctx);
                DWORD error = ok ? ERROR_SUCCESS : GetLastError();
                pending_ms = sr_ini_retry_after(&retry, &cur, error, GetTickCount64());
                if (!pending_ms) {
                    last_stamp = cur;
                    has_stamp = 1;
                }
                if (ok && cfg->beep_on_ok) Beep(660u, 50u);
                if (cfg->on_flush_log) cfg->on_flush_log(cfg->user_ctx);
            }
        }

        if (cfg->watch_hotkeys && pfn_key) {
            int fg = sr_is_game_foreground(pfn_fg, pfn_pid);
            int ctrl_down = (fg && (pfn_key(VK_CONTROL) & 0x8000)) ? 1 : 0;
            int cur_reload = (fg && cfg->reload_vk && (pfn_key(cfg->reload_vk) & 0x8000)) ? 1 : 0;
            int cur_toggle = (fg && cfg->toggle_vk && (pfn_key(cfg->toggle_vk) & 0x8000)) ? 1 : 0;

            if (ctrl_down && cur_reload && !prev_reload && cfg->on_reload) {
                SrIniStamp cur;
                int got = sr_ini_get_stamp(cfg->ini_path, &cur);
                SetLastError(ERROR_SUCCESS);
                int ok = cfg->on_reload(cfg->user_ctx);
                DWORD error = ok ? ERROR_SUCCESS : GetLastError();
                if (got) {
                    retry.count = 0;
                    pending_ms = cfg->watch_file ? sr_ini_retry_after(&retry, &cur, error, GetTickCount64()) : 0;
                    last_stamp = cur;
                    has_stamp = !pending_ms;
                }
                if (ok && cfg->beep_on_ok) Beep(660u, 50u);
                if (cfg->on_flush_log) cfg->on_flush_log(cfg->user_ctx);
            }
            if (ctrl_down && cur_toggle && !prev_toggle && cfg->on_toggle) {
                DWORD beep_hz = 880u;
                if (cfg->on_toggle(cfg->user_ctx, &beep_hz)) {
                    if (cfg->beep_on_ok) Beep(beep_hz, 60u);
                }
                if (cfg->on_flush_log) cfg->on_flush_log(cfg->user_ctx);
            }
            prev_reload = cur_reload;
            prev_toggle = cur_toggle;
        } else {
            prev_reload = 0;
            prev_toggle = 0;
        }
        if (cfg->on_tick) {
            cfg->on_tick(cfg->user_ctx, GetTickCount64());
        }
    }

    if (watch_armed && h_dir != INVALID_HANDLE_VALUE) {
        CancelIo(h_dir);
        if (h_evt) WaitForSingleObject(h_evt, 100);
    }
    if (h_evt) CloseHandle(h_evt);
    if (h_dir != INVALID_HANDLE_VALUE) CloseHandle(h_dir);
}

#endif /* SR_CORE_HOT_RELOAD_H */
