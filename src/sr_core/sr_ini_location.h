#ifndef SR_INI_LOCATION_H
#define SR_INI_LOCATION_H
#include "sr_common.h"

/* suffix includes the slash. Only 240Hz and Coop historically read a
 * sibling INI. Never switch locations after the watch has been armed. */
static inline int sr_select_ini(const WCHAR *bin, const WCHAR *sibling, const WCHAR *suffix, WCHAR *dir, WCHAR *path,
                                WCHAR *name)
{
    const WCHAR *choices[] = { sibling, bin };
    unsigned int n = 0;
    dir[0] = path[0] = name[0] = 0;
    if (!bin[0] || suffix[0] != L'\\') return 0;
    while (suffix[n])
        ++n;
    if (n < 2 || n > 64) return 0;
    for (unsigned int i = 0; i < 2; ++i) {
        const WCHAR *base = choices[i];
        WCHAR candidate[MAX_PATH];
        unsigned int len = 0;
        if (!base) continue;
        while (base[len])
            ++len;
        if (!len || len + n >= MAX_PATH) return 0;
        join_w(candidate, MAX_PATH, base, suffix);
        DWORD attrs = GetFileAttributesW(candidate);
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND) return 0;
            if (!i) continue;
        } else if (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            return 0;
        join_w(dir, MAX_PATH, base, L"");
        join_w(path, MAX_PATH, candidate, L"");
        join_w(name, 64, suffix + 1, L"");
        return 1;
    }
    return 0;
}
#endif
