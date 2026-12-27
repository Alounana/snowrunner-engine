/* Failure evidence for the existing proxy. Never follow a link to write a diagnostic. */
#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include "sr_layout.h"

static HANDLE pin_directory(const WCHAR *path)
{
    HANDLE h = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(h, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

static int append_line(const WCHAR *path, const char *line, DWORD len, DWORD prefix_len)
{
    HANDLE f = CreateFileW(path, GENERIC_READ | FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD opened = GetLastError();
    BY_HANDLE_FILE_INFORMATION info;
    char prefix[64];
    DWORD n;
    int ok = 0;
    if (!GetFileInformationByHandle(f, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        goto done;
    /* An unrelated file with the expected name must stay untouched. */
    if (opened == ERROR_ALREADY_EXISTS && (prefix_len > sizeof(prefix) || !ReadFile(f, prefix, prefix_len, &n, NULL) ||
                                           n != prefix_len || memcmp(prefix, line, prefix_len)))
        goto done;
    ok = WriteFile(f, line, len, &n, NULL) && n == len;
done:
    CloseHandle(f);
    return ok;
}

int sr_loader_failure(const WCHAR *dir, const char *name, unsigned long error)
{
    static const char prefix[] = "proxy loader: failed to load ";
    char line[200];
    int len = snprintf(line, sizeof(line), "%s%s, GetLastError=%lu\r\n", prefix, name, error);
    if (len < 0 || (size_t)len >= sizeof(line)) return 0;
    OutputDebugStringA(line);

    WCHAR path[MAX_PATH + 32], parent[MAX_PATH];
    if (!dir || wcslen(dir) >= MAX_PATH || !sr_layout_leaf(path, MAX_PATH + 32, dir, L"proxy_loader.log")) return 0;
    wcscpy(parent, dir);
    HANDLE pins[MAX_PATH / 2 + 1];
    size_t count = 0;
    int ok = 0;
    /* Keep checked directories open without delete sharing through the append. */
    for (WCHAR *p = parent + 1;; ++p) {
        if (*p && *p != L'\\') continue;
        WCHAR saved = *p;
        *p = 0;
        if (p[-1] != ':') {
            if (count == sizeof(pins) / sizeof(*pins)) goto done;
            HANDLE h = pin_directory(parent);
            if (h == INVALID_HANDLE_VALUE) goto done;
            pins[count++] = h;
        }
        if (!saved) break;
        *p = saved;
    }
    ok = append_line(path, line, (DWORD)len, sizeof(prefix) - 1);
done:
    while (count)
        CloseHandle(pins[--count]);
    return ok;
}
