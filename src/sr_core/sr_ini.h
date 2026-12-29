#ifndef SR_CORE_INI_H
#define SR_CORE_INI_H

/* ------------------------------------------------------------------ */
/* Shared UTF-8 BOM-safe INI line parser                              */
/* ------------------------------------------------------------------ */
typedef void (*sr_ini_kv_fn)(const char *k, unsigned int kn, const char *v, unsigned int vn);
typedef void (*sr_ini_kv_ctx_fn)(const char *k, unsigned int kn, const char *v, unsigned int vn, void *ctx);

static inline void sr_parse_ini_ctx(const char *buf, DWORD n, int strip_inline_comment, sr_ini_kv_ctx_fn cb, void *ctx)
{
    const char *p = buf, *end = buf + n;
    if (n >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
    while (p < end) {
        const char *line = p, *le;
        while (p < end && *p != '\n' && *p != '\r')
            p++;
        le = p;
        while (p < end && (*p == '\r' || *p == '\n'))
            p++;
        while (line < le && (*line == ' ' || *line == '\t'))
            line++;
        while (le > line && (le[-1] == ' ' || le[-1] == '\t'))
            le--;
        if (line == le || *line == ';' || *line == '#' || *line == '[') continue;
        {
            const char *eq = line;
            while (eq < le && *eq != '=')
                eq++;
            if (eq == le) continue;
            {
                const char *ke = eq, *vs = eq + 1, *ve = le;
                while (ke > line && (ke[-1] == ' ' || ke[-1] == '\t'))
                    ke--;
                while (vs < ve && (*vs == ' ' || *vs == '\t'))
                    vs++;
                if (strip_inline_comment) {
                    const char *vc = vs;
                    while (vc < ve && *vc != ';' && *vc != '#')
                        vc++;
                    ve = vc;
                }
                while (ve > vs && (ve[-1] == ' ' || ve[-1] == '\t'))
                    ve--;
                cb(line, (unsigned int)(ke - line), vs, (unsigned int)(ve - vs), ctx);
            }
        }
    }
}

static inline void sr_ini_plain_cb_adapter(const char *k, unsigned int kn, const char *v, unsigned int vn, void *ctx)
{
    sr_ini_kv_fn fn = (sr_ini_kv_fn)ctx;
    if (fn) fn(k, kn, v, vn);
}

static inline void sr_parse_ini(const char *buf, DWORD n, int strip_inline_comment, sr_ini_kv_fn cb)
{
    sr_parse_ini_ctx(buf, n, strip_inline_comment, sr_ini_plain_cb_adapter, (void *)cb);
}

/* Hot reload requires whole tokens. The startup parser retains its legacy shorthand. */
static inline int sr_ini_bool_token(const char *v, unsigned int n)
{
    if (key_is(v, n, "1") || key_is(v, n, "yes") || key_is(v, n, "true") || key_is(v, n, "on") || key_is(v, n, "y") ||
        key_is(v, n, "t"))
        return 1;
    if (key_is(v, n, "0") || key_is(v, n, "no") || key_is(v, n, "false") || key_is(v, n, "off") || key_is(v, n, "n") ||
        key_is(v, n, "f"))
        return 0;
    return -1;
}

static inline int sr_ini_decimal_token(const char *v, unsigned int n)
{
    unsigned int i = (n && (v[0] == '+' || v[0] == '-')) ? 1u : 0u;
    while (i < n && v[i] >= '0' && v[i] <= '9')
        ++i;
    if (i < n && v[i] == '.') {
        ++i;
        while (i < n && v[i] >= '0' && v[i] <= '9')
            ++i;
    }
    return i == n; /* parse_float still requires at least one digit. */
}

/* Read a complete snapshot while writers are excluded. Never publish defaults on a failed reload. */
static inline void sr_ini_note_value(const char *k, unsigned int kn, const char *v, unsigned int vn, void *ctx)
{
    (void)k;
    (void)v;
    if (kn && vn) *(int *)ctx = 1;
}

static inline int sr_ini_prefer_english(void)
{
    return PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_CHINESE;
}

/* Publish complete defaults only. MoveFile never replaces a competing writer. */
static inline int sr_ini_create_default(const WCHAR *path, const char *bytes, DWORD size)
{
    WCHAR tmp[MAX_PATH];
    unsigned i = 0;
    if (!path || !path[0]) return 0;
    while (path[i] && i < MAX_PATH - 15) {
        tmp[i] = path[i];
        i++;
    }
    if (path[i]) return 0;
    DWORD seed = GetCurrentProcessId() ^ GetTickCount();
    tmp[i++] = L'.';
    for (unsigned j = 0; j < 8; j++)
        tmp[i++] = L"0123456789abcdef"[(seed >> (4 * j)) & 15];
    tmp[i++] = L'.';
    tmp[i++] = L't';
    tmp[i++] = L'm';
    tmp[i++] = L'p';
    tmp[i] = 0;
    HANDLE file = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    DWORD written = 0;
    int ok = WriteFile(file, bytes, size, &written, NULL) && written == size && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileW(tmp, path)) return 1;
    DeleteFileW(tmp);
    return 0;
}

static inline int sr_ini_create_default_localized(const WCHAR *path, const char *zh_bytes, DWORD zh_size,
                                                  const char *en_bytes, DWORD en_size)
{
    if (en_bytes && en_size && sr_ini_prefer_english()) return sr_ini_create_default(path, en_bytes, en_size);
    return sr_ini_create_default(path, zh_bytes, zh_size);
}

static inline char *sr_ini_read_snapshot(const WCHAR *path, DWORD *length, int hot, int *missing)
{
    DWORD error = ERROR_INVALID_DATA;
    *length = 0;
    *missing = 0;
    if (!path || !*path) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return NULL;
    }
    for (int attempt = 0; attempt < (hot ? 3 : 1); ++attempt) {
        if (attempt) Sleep(50);
        HANDLE h =
            CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            error = GetLastError();
            *missing = error == ERROR_FILE_NOT_FOUND;
            continue;
        }
        *missing = 0;
        error = ERROR_INVALID_DATA;
        LARGE_INTEGER sz;
        DWORD got = 0;
        char *data = NULL;
        BY_HANDLE_FILE_INFORMATION info;
        if (GetFileInformationByHandle(h, &info) && info.nNumberOfLinks == 1 &&
            !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && GetFileSizeEx(h, &sz) && sz.QuadPart > 0 &&
            sz.QuadPart <= 4LL * 1024 * 1024) {
            data = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)sz.QuadPart + 1);
        }
        int ok = data && ReadFile(h, data, (DWORD)sz.QuadPart, &got, NULL);
        if (data && !ok) error = GetLastError();
        ok = ok && got == (DWORD)sz.QuadPart;
        CloseHandle(h);
        if (!data) continue;
        if (ok && hot) {
            int has_value = 0;
            sr_parse_ini_ctx(data, got, 1, sr_ini_note_value, &has_value);
            ok = has_value && !memchr(data, 0, got);
        }
        if (ok) {
            data[got] = 0;
            *length = got;
            return data;
        }
        HeapFree(GetProcessHeap(), 0, data);
    }
    SetLastError(error);
    return NULL;
}

typedef struct {
    int has_retired;
    char retired_key[48];
    int has_cb, has_wi, has_wd, has_md, has_ww, has_wm;
    float cb, wi, wd, md, ww, wm;
} SrHzLegacyScan;

static inline char *sr_ini_bappend(char *dst, char *end, const char *s)
{
    if (!dst || !end || !s) return dst;
    while (*s && dst < end)
        *dst++ = *s++;
    return dst;
}

static inline void sr_hz240_legacy_scan_cb(const char *k, unsigned int kn, const char *v, unsigned int vn, void *ctx)
{
    static const char *const retired_keys[] = { "Mode",         "RoadResist",       "Solver",           "SuspDynamic",
                                                "FrameDynamic", "Skyhook",          "SteerControl",     "CornerSlip",
                                                "Damage",       "DamageMultiplier", "RecoverKeepCargo", "CoopSyncFix" };
    SrHzLegacyScan *st = (SrHzLegacyScan *)ctx;
    unsigned int i;
    float fval = 0.0f;

    if (!st || !kn) return;
    if (!st->has_retired) {
        for (i = 0u; i < (unsigned int)(sizeof(retired_keys) / sizeof(retired_keys[0])); i++) {
            if (key_is(k, kn, retired_keys[i])) {
                unsigned int ci = 0u;
                const char *rk = retired_keys[i];
                st->has_retired = 1;
                while (rk[ci] && ci + 1u < (unsigned int)sizeof(st->retired_key)) {
                    st->retired_key[ci] = rk[ci];
                    ci++;
                }
                st->retired_key[ci] = 0;
                return;
            }
        }
    }
    if (!parse_float(v, vn, &fval)) return;
    if (key_is(k, kn, "ContactBounceScale")) {
        st->has_cb = 1;
        st->cb = fval;
    } else if (key_is(k, kn, "WheelImpulseScale")) {
        st->has_wi = 1;
        st->wi = fval;
    } else if (key_is(k, kn, "WaterDrag")) {
        st->has_wd = 1;
        st->wd = fval;
    } else if (key_is(k, kn, "MudDrag")) {
        st->has_md = 1;
        st->md = fval;
    } else if (key_is(k, kn, "WheelWaterScale")) {
        st->has_ww = 1;
        st->ww = fval;
    } else if (key_is(k, kn, "WheelMudScale")) {
        st->has_wm = 1;
        st->wm = fval;
    }
}

static inline int sr_hz240_detect_legacy_ini(const char *buf, DWORD n, char *reason, unsigned int reason_cap)
{
    SrHzLegacyScan st;
    const char *msg = NULL;

    if (reason && reason_cap > 0u) reason[0] = 0;
    if (!buf || !n) return 0;

    memset(&st, 0, sizeof(st));
    sr_parse_ini_ctx(buf, n, 1, sr_hz240_legacy_scan_cb, &st);

    if (st.has_retired) {
        if (reason && reason_cap > 0u) {
            char *p = reason;
            char *end = reason + reason_cap - 1u;
            p = sr_ini_bappend(p, end, "retired key: ");
            p = sr_ini_bappend(p, end, st.retired_key);
            *p = 0;
        }
        return 1;
    }

    if ((st.has_cb && st.cb <= 0.30f) && (st.has_wi && st.wi <= 0.30f)) {
        msg = "1.x scale combo: ContactBounceScale<=0.30 & WheelImpulseScale<=0.30";
    } else if ((st.has_cb && st.cb <= 0.30f) && ((st.has_wd && st.wd <= 0.30f) || (st.has_md && st.md <= 0.30f) ||
                                                 (st.has_ww && st.ww <= 0.30f) || (st.has_wm && st.wm <= 0.30f))) {
        msg = "1.x scale combo: ContactBounceScale<=0.30 & drag/wheel<=0.30";
    } else if ((st.has_wi && st.wi <= 0.30f) && (st.has_ww && st.ww <= 0.30f) && (st.has_wm && st.wm <= 0.30f)) {
        msg = "1.x scale combo: WheelImpulseScale & WheelWater/Mud<=0.30";
    }

    if (msg) {
        if (reason && reason_cap > 0u) {
            char *p = reason;
            char *end = reason + reason_cap - 1u;
            p = sr_ini_bappend(p, end, msg);
            *p = 0;
        }
        return 1;
    }
    return 0;
}

static inline int sr_ini_backup_legacy(const WCHAR *ini_path, WCHAR *out_bak, unsigned int bak_cap)
{
    WCHAR bak[MAX_PATH + 32];
    if (out_bak && bak_cap > 0u) out_bak[0] = 0;
    if (!ini_path || !ini_path[0]) return 0;
    join_w(bak, (unsigned int)(sizeof(bak) / sizeof(bak[0])), ini_path, L".legacy_v1.bak");
    if (!MoveFileExW(ini_path, bak, MOVEFILE_REPLACE_EXISTING)) return 0;
    if (out_bak && bak_cap > 0u) {
        join_w(out_bak, bak_cap, bak, L"");
    }
    return 1;
}

#endif /* SR_CORE_INI_H */
