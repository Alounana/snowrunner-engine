#ifndef SR_CORE_COMMON_H
#define SR_CORE_COMMON_H

#define SR_OFFROAD_LINE_CAP 2304u
#define SR_STEP_LINE_CAP 11008u

/* Deterministic build fingerprint injected via -DSR_BUILD_ID_RAW=<hex> */
#ifndef SR_BUILD_ID_RAW
#define SR_BUILD_ID_RAW dev
#endif
#define SR_BUILD_STR1(x) #x
#define SR_BUILD_STR(x) SR_BUILD_STR1(x)
#ifndef SR_BUILD_ID
#define SR_BUILD_ID SR_BUILD_STR(SR_BUILD_ID_RAW)
#endif

/* ------------------------------------------------------------------ */
/* Shared LRU macro, string/number helpers, TTAS spinlock & logging   */
/* ------------------------------------------------------------------ */
#define LRU_FIND_OR_ALLOC(arr, cap, key_field, ts_field, key_val, out_ptr, out_hit)                                    \
    do {                                                                                                               \
        unsigned int _lru_i, _lru_n = (unsigned int)(cap);                                                             \
        unsigned int _lru_empty = _lru_n, _lru_old_i = 0u;                                                             \
        ULONGLONG _lru_oldest = ~0ULL;                                                                                 \
        __typeof__((arr)[0].key_field) _lru_k = (key_val);                                                             \
        __typeof__(&(arr)[0]) _lru_res = NULL;                                                                         \
        int _lru_h = 0;                                                                                                \
        for (_lru_i = 0u; _lru_i < _lru_n; _lru_i++) {                                                                 \
            if ((arr)[_lru_i].key_field == _lru_k) {                                                                   \
                _lru_res = &(arr)[_lru_i];                                                                             \
                _lru_h = 1;                                                                                            \
                break;                                                                                                 \
            }                                                                                                          \
            if (_lru_empty == _lru_n && (arr)[_lru_i].key_field == 0) _lru_empty = _lru_i;                             \
            if ((ULONGLONG)(arr)[_lru_i].ts_field < _lru_oldest) {                                                     \
                _lru_oldest = (ULONGLONG)(arr)[_lru_i].ts_field;                                                       \
                _lru_old_i = _lru_i;                                                                                   \
            }                                                                                                          \
        }                                                                                                              \
        if (!_lru_res) {                                                                                               \
            _lru_res = &(arr)[(_lru_empty < _lru_n) ? _lru_empty : _lru_old_i];                                        \
        }                                                                                                              \
        (out_ptr) = _lru_res;                                                                                          \
        (out_hit) = _lru_h;                                                                                            \
    } while (0)

static inline char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static inline int key_is(const char *k, unsigned int n, const char *lit)
{
    unsigned int i;
    for (i = 0; i < n; i++) {
        if (!lit[i] || lower(k[i]) != lower(lit[i])) return 0;
    }
    return lit[n] == 0;
}

static inline char *ps(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

static inline char *pu(char *p, unsigned int v)
{
    char t[12];
    int i = 0;
    if (!v) {
        *p++ = '0';
        return p;
    }
    while (v) {
        t[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (i)
        *p++ = t[--i];
    return p;
}

static inline char *px(char *p, unsigned int v, int digits)
{
    static const char h[] = "0123456789ABCDEF";
    int i;
    for (i = (digits - 1) * 4; i >= 0; i -= 4)
        *p++ = h[(v >> i) & 0xF];
    return p;
}

static inline char *pud(char *p, unsigned int v, int digits)
{
    char t[12];
    int i = 0, d;
    if (!v) {
        while (digits-- > 1)
            *p++ = '0';
        *p++ = '0';
        return p;
    }
    while (v) {
        t[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    for (d = digits - i; d > 0; d--)
        *p++ = '0';
    while (i)
        *p++ = t[--i];
    return p;
}

static inline char *ptime(char *p)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    p = pud(p, st.wYear, 4);
    *p++ = '-';
    p = pud(p, st.wMonth, 2);
    *p++ = '-';
    p = pud(p, st.wDay, 2);
    *p++ = ' ';
    p = pud(p, st.wHour, 2);
    *p++ = ':';
    p = pud(p, st.wMinute, 2);
    *p++ = ':';
    p = pud(p, st.wSecond, 2);
    *p++ = '.';
    p = pud(p, st.wMilliseconds, 3);
    return p;
}

static inline char *pf2(char *p, float f)
{
    unsigned int ip, fp;
    if (!isfinite(f)) return ps(p, "NaN");
    if (f < 0.0f) {
        *p++ = '-';
        f = -f;
    }
    if (f > 4000000000.0f) return ps(p, "OVF");
    ip = (unsigned int)f;
    fp = (unsigned int)((f - (float)ip) * 100.0f + 0.5f);
    if (fp >= 100u) {
        ip++;
        fp -= 100u;
    }
    p = pu(p, ip);
    *p++ = '.';
    if (fp < 10u) *p++ = '0';
    p = pu(p, fp);
    return p;
}

static inline int parse_float(const char *v, unsigned int vn, float *out)
{
    unsigned int i = 0;
    int neg = 0, any = 0;
    double val = 0.0, scale = 1.0;
    while (i < vn && (v[i] == ' ' || v[i] == 9))
        i++;
    if (i < vn && (v[i] == '-' || v[i] == '+')) {
        neg = (v[i] == '-');
        i++;
    }
    while (i < vn && v[i] >= '0' && v[i] <= '9') {
        val = val * 10.0 + (double)(v[i] - '0');
        i++;
        any = 1;
    }
    if (i < vn && v[i] == '.') {
        i++;
        while (i < vn && v[i] >= '0' && v[i] <= '9') {
            val = val * 10.0 + (double)(v[i] - '0');
            scale *= 10.0;
            i++;
            any = 1;
        }
    }
    if (!any) return 0;
    val /= scale;
    *out = neg ? -(float)val : (float)val;
    return 1;
}

static inline int parse_bool(const char *v, unsigned int n)
{
    if (!n) return -1;
    switch (lower(v[0])) {
    case '1':
    case 'y':
    case 't': return 1;
    case '0':
    case 'n':
    case 'f': return 0;
    case 'o': return (n >= 2 && lower(v[1]) == 'n') ? 1 : 0;
    default: return -1;
    }
}

static inline int ptr_ok(uintptr_t p)
{
    return p >= 0x10000ULL && p <= 0x00007FFFFFFFFFFFULL && (p & 3ULL) == 0ULL;
}

static inline int ptr_ok_byte(uintptr_t p)
{
    return p >= 0x10000ULL && p <= 0x00007FFFFFFFFFFFULL;
}

static inline int dir_of_module(HMODULE mod, WCHAR *out, DWORD cap)
{
    DWORD n = GetModuleFileNameW(mod, out, cap);
    DWORD i;
    if (!n || n >= cap) {
        out[0] = 0;
        return 0;
    }
    for (i = n; i > 0; i--) {
        if (out[i - 1] == L'\\' || out[i - 1] == L'/') {
            out[i - 1] = 0;
            return 1;
        }
    }
    return 1;
}

static inline void join_w(WCHAR *dst, unsigned int cap, const WCHAR *dir, const WCHAR *suffix)
{
    unsigned int k = 0;
    while (*dir && k + 1 < cap)
        dst[k++] = *dir++;
    while (*suffix && k + 1 < cap)
        dst[k++] = *suffix++;
    dst[k] = 0;
}

/* ------------------------------------------------------------------ */
/* TTAS + YieldProcessor() lightweight spinlock                        */
/* ------------------------------------------------------------------ */
static inline void spin_lock_acquire(volatile LONG *lk)
{
    unsigned int spins = 0u;
    for (;;) {
        if (__atomic_load_n(lk, __ATOMIC_RELAXED) == 0 && InterlockedExchange(lk, 1) == 0) return;
        while (__atomic_load_n(lk, __ATOMIC_RELAXED) != 0) {
            if (spins < 32u) {
                YieldProcessor();
                spins++;
            } else {
                SwitchToThread();
                spins = 0u;
            }
        }
    }
}

static inline void spin_lock_release(volatile LONG *lk)
{
    __atomic_store_n(lk, 0, __ATOMIC_RELEASE);
}

/* ------------------------------------------------------------------ */
/* Shared thread-safe buffered logging primitives                      */
/* ------------------------------------------------------------------ */
static inline void sr_log_open(HANDLE *h, const WCHAR *path, int on)
{
    if (!on) return;
    *h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static inline void sr_log_close(HANDLE *h, volatile LONG *lk)
{
    spin_lock_acquire(lk);
    if (*h != INVALID_HANDLE_VALUE) {
        CloseHandle(*h);
        *h = INVALID_HANDLE_VALUE;
    }
    spin_lock_release(lk);
}

static inline void sr_log_write(HANDLE *h, volatile LONG *lk, const char *s, unsigned int n)
{
    DWORD w = 0;
    char tmp[1024];
    if (*h == INVALID_HANDLE_VALUE) return;
    if (n <= (unsigned int)(sizeof(tmp) - 2u)) {
        memcpy(tmp, s, n);
        tmp[n] = '\r';
        tmp[n + 1u] = '\n';
        spin_lock_acquire(lk);
        if (*h != INVALID_HANDLE_VALUE) {
            WriteFile(*h, tmp, n + 2u, &w, NULL);
        }
        spin_lock_release(lk);
        return;
    }
    spin_lock_acquire(lk);
    if (*h != INVALID_HANDLE_VALUE) {
        WriteFile(*h, s, n, &w, NULL);
        WriteFile(*h, "\r\n", 2, &w, NULL);
    }
    spin_lock_release(lk);
}

static inline void sr_log_line(HANDLE *h, volatile LONG *lk, const char *msg)
{
    char buf[640];
    char *p = buf;
    if (*h == INVALID_HANDLE_VALUE) return;
    p = ptime(p);
    *p++ = ' ';
    *p++ = ' ';
    while (*msg && p < buf + sizeof(buf) - 1)
        *p++ = *msg++;
    sr_log_write(h, lk, buf, (unsigned int)(p - buf));
}

#endif /* SR_CORE_COMMON_H */
