/* Bounded reader for the installer JSON. Decode UTF-8 and JSON escapes before
 * comparing paths. Legacy receipts may contain nested deployment inventories. */
#ifndef SR_LAYOUT_RECORD_H
#define SR_LAYOUT_RECORD_H

typedef struct {
    WCHAR version[16], state[32], bin[MAX_PATH], mode[32], engine[MAX_PATH], hash[65], host[MAX_PATH], origin[20],
        entry[32], loader[32];
} SrReceipt;

static WCHAR peek(const WCHAR **p)
{
    while (**p && wcschr(L" \t\r\n", **p))
        ++*p;
    return **p;
}

static int string_value(const WCHAR **p, WCHAR *dst, size_t cap)
{
    if (peek(p) != '"') return 0;
    ++*p;
    while (**p != '"') {
        WCHAR c = **p;
        if (c < 32) return 0;
        ++*p;
        if (c == '\\') {
            c = **p;
            if (!c) return 0;
            ++*p;
            if (c == 'u') {
                unsigned v = 0;
                for (int i = 0; i < 4; ++i) {
                    WCHAR h = **p;
                    if (!iswxdigit(h)) return 0;
                    v = 16 * v + (h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
                    ++*p;
                }
                if (!v) return 0;
                c = (WCHAR)v;
            } else {
                const WCHAR *esc = L"\"\\/bfnrt";
                const WCHAR *q = wcschr(esc, c);
                if (!q) return 0;
                c = L"\"\\/\b\f\n\r\t"[q - esc];
            }
        }
        if (dst) {
            if (cap <= 1) return 0;
            *dst++ = c;
            --cap;
        }
    }
    ++*p;
    if (dst) *dst = 0;
    return 1;
}

static int skip_value(const WCHAR **p, unsigned depth)
{
    if (depth > 64) return 0;
    WCHAR c = peek(p);
    if (c == '"') return string_value(p, NULL, 0);
    if (c == '{' || c == '[') {
        WCHAR end = c == '{' ? '}' : ']';
        ++*p;
        if (peek(p) != end) {
            for (;;) {
                if (c == '{') {
                    if (!string_value(p, NULL, 0) || peek(p) != ':') return 0;
                    ++*p;
                }
                if (!skip_value(p, depth + 1)) return 0;
                if (peek(p) == end) break;
                if (**p != ',') return 0;
                ++*p;
            }
        }
        ++*p;
        return 1;
    }
    if (!wcsncmp(*p, L"true", 4) || !wcsncmp(*p, L"null", 4)) {
        *p += 4;
        return 1;
    }
    if (!wcsncmp(*p, L"false", 5)) {
        *p += 5;
        return 1;
    }
    if (c == '-') ++*p;
    if (!iswdigit(**p)) return 0;
    if (**p == '0')
        ++*p;
    else
        while (iswdigit(**p))
            ++*p;
    if (**p == '.') {
        ++*p;
        if (!iswdigit(**p)) return 0;
        while (iswdigit(**p))
            ++*p;
    }
    if (**p == 'e' || **p == 'E') {
        ++*p;
        if (**p == '+' || **p == '-') ++*p;
        if (!iswdigit(**p)) return 0;
        while (iswdigit(**p))
            ++*p;
    }
    return 1;
}

static int parse_record(const WCHAR *p, SrReceipt *r)
{
    struct {
        const WCHAR *key;
        WCHAR *dst;
        size_t cap;
    } fields[] = { { L"layout_version", r->version, 16 },
                   { L"loader_origin", r->origin, 20 },
                   { L"proxy_entry", r->entry, 32 },
                   { L"loader_version", r->loader, 32 },
                   { L"state", r->state, 32 },
                   { L"game_bin", r->bin, MAX_PATH },
                   { L"mode", r->mode, 32 },
                   { L"engine_path", r->engine, MAX_PATH },
                   { L"engine_sha256", r->hash, 65 } };
    unsigned seen = 0;
    if (*p == 0xfeff) ++p;
    if (peek(&p) != '{') return 0;
    ++p;
    if (peek(&p) != '}')
        for (;;) {
            WCHAR key[256];
            if (!string_value(&p, key, 256) || peek(&p) != ':') return 0;
            ++p;
            unsigned i, count = 9;
            for (i = 0; i < count && _wcsicmp(key, fields[i].key); ++i) {
            }
            if (i == count) {
                if (!skip_value(&p, 1)) return 0;
            } else {
                if ((seen & (1u << i)) || (wcscmp(key, fields[i].key))) return 0;
                seen |= 1u << i;
                if (!i) {
                    if (peek(&p) != '2') return 0;
                    ++p;
                } else if (!string_value(&p, fields[i].dst, fields[i].cap))
                    return 0;
            }
            if (peek(&p) == '}') break;
            if (*p != ',') return 0;
            ++p;
        }
    ++p;
    return !peek(&p) && seen == 511;
}

static int read_record(const WCHAR *path, SrReceipt *r)
{
    HANDLE f = single_file(path);
    if (f == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER size;
    DWORD got;
    int ok = 0;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart <= 4 * 1024 * 1024) {
        DWORD n = size.LowPart;
        char *raw = malloc(n);
        WCHAR *wide = calloc(n + 1, sizeof(WCHAR));
        if (raw && wide && ReadFile(f, raw, n, &got, NULL) && got == n && !memchr(raw, 0, n) &&
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, (int)n, wide, (int)n))
            ok = parse_record(wide, r);
        free(wide);
        free(raw);
    }
    CloseHandle(f);
    return ok;
}
#endif
