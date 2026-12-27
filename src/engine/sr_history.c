/* Retire only complete, identified sessions. Never follow a junction or remove by path. */
#include "sr_history.h"
#include <string.h>
#include <wchar.h>

#define HISTORY_FILES 512
#define HISTORY_DIRS 128
#define HISTORY_INDEX L".sr-session"
typedef struct {
    DWORD volume, high, low;
    FILETIME created;
} Identity;
typedef struct {
    WCHAR name[20];
    uint64_t bytes;
    Identity id;
} Archive;
typedef struct {
    HANDLE files[HISTORY_FILES];
    Identity owners[HISTORY_FILES];
    DWORD count, used;
} Batch;

static HANDLE index_file = INVALID_HANDLE_VALUE;
static SRWLOCK index_lock = SRWLOCK_INIT;

static int join(WCHAR *out, const WCHAR *dir, const WCHAR *name)
{
    if (wcslen(dir) + wcslen(name) + 2 > MAX_PATH) return 0;
    wcscpy(out, dir);
    wcscat(out, L"\\");
    wcscat(out, name);
    return 1;
}

static int identify(HANDLE h, int dir, Identity *out, uint64_t *bytes)
{
    BY_HANDLE_FILE_INFORMATION i;
    if (!GetFileInformationByHandle(h, &i) || (i.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !!(i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != dir || (!dir && i.nNumberOfLinks != 1) ||
        !(i.nFileIndexHigh | i.nFileIndexLow))
        return 0;
    *out = (Identity){ i.dwVolumeSerialNumber, i.nFileIndexHigh, i.nFileIndexLow, i.ftCreationTime };
    if (bytes) *bytes = ((uint64_t)i.nFileSizeHigh << 32) | i.nFileSizeLow;
    return 1;
}

static HANDLE pin(const WCHAR *path, int dir, DWORD access, Identity *id, uint64_t *bytes)
{
    HANDLE h = CreateFileW(path, FILE_READ_ATTRIBUTES | access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | (dir ? FILE_FLAG_BACKUP_SEMANTICS : 0), NULL);
    if (h != INVALID_HANDLE_VALUE && !identify(h, dir, id, bytes)) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

static int append_id(const Identity *id)
{
    DWORD n;
    return WriteFile(index_file, id, sizeof(*id), &n, NULL) && n == sizeof(*id);
}

void sr_history_note(HANDLE file)
{
    Identity id;
    /* Crash and snapshot paths must not wait behind another writer. Missing IDs protect the session. */
    if (file == INVALID_HANDLE_VALUE || !TryAcquireSRWLockExclusive(&index_lock)) return;
    if (index_file != INVALID_HANDLE_VALUE && identify(file, 0, &id, NULL)) append_id(&id);
    ReleaseSRWLockExclusive(&index_lock);
}

void sr_history_end(void)
{
    AcquireSRWLockExclusive(&index_lock);
    if (index_file != INVALID_HANDLE_VALUE) CloseHandle(index_file);
    index_file = INVALID_HANDLE_VALUE;
    ReleaseSRWLockExclusive(&index_lock);
}

int sr_history_begin(const WCHAR *folder)
{
    WCHAR path[MAX_PATH];
    Identity session, ledger, shots;
    if (!join(path, folder, L"anomalies")) return 0;
    HANDLE dir = pin(folder, 1, 0, &session, NULL);
    if (dir == INVALID_HANDLE_VALUE) return 0;
    HANDLE nested = pin(path, 1, 0, &shots, NULL);
    int ok = 0;
    if (nested != INVALID_HANDLE_VALUE && join(path, folder, HISTORY_INDEX)) {
        AcquireSRWLockExclusive(&index_lock);
        index_file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        ok = identify(index_file, 0, &ledger, NULL) && append_id(&session) && append_id(&ledger) && append_id(&shots);
        ReleaseSRWLockExclusive(&index_lock);
    }
    if (nested != INVALID_HANDLE_VALUE) CloseHandle(nested);
    CloseHandle(dir);
    return ok;
}

static int stamp(const WCHAR *s)
{
    size_t n = wcslen(s);
    if (n != 15 && n != 18) return 0;
    for (size_t i = 0; i < n; i++)
        if ((i == 8 || i == 15) ? s[i] != L'_' : (s[i] < L'0' || s[i] > L'9')) return 0;
    return 1;
}

static int owned(const Batch *batch, const Identity *id)
{
    for (DWORD i = 0; i < batch->count; i++)
        if (!memcmp(&batch->owners[i], id, sizeof(*id))) return 1;
    return 0;
}

/* When collecting handles, hold the directory before children. Release in reverse order. */
static int scan(const WCHAR *dir, int nested, uint64_t *total, Batch *batch)
{
    WCHAR path[MAX_PATH];
    WIN32_FIND_DATAW fd;
    if (!join(path, dir, L"*")) return 0;
    HANDLE find = FindFirstFileW(path, &fd);
    if (find == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    int ok = 1;
    do {
        const WCHAR *name = fd.cFileName;
        if (!wcscmp(name, L".") || !wcscmp(name, L"..")) continue;
        if (!join(path, dir, name) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            ok = 0;
            break;
        }
        int sub = !!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
        if (sub && (nested || wcscmp(name, L"anomalies"))) {
            ok = 0;
            break;
        }
        if (batch && !nested && !wcscmp(name, HISTORY_INDEX)) continue;
        Identity id;
        uint64_t bytes = 0;
        HANDLE h = pin(path, sub, batch ? DELETE : 0, &id, &bytes);
        if (h == INVALID_HANDLE_VALUE) {
            ok = 0;
            break;
        }
        if (batch) {
            if (batch->used >= HISTORY_FILES || !owned(batch, &id) || (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) {
                CloseHandle(h);
                ok = 0;
                break;
            }
            batch->files[batch->used++] = h;
        }
        if (sub)
            ok = scan(path, 1, total, batch);
        else if (bytes > UINT64_MAX - *total)
            ok = 0;
        else
            *total += bytes;
        if (!batch) CloseHandle(h);
        if (!ok) break;
    } while (FindNextFileW(find, &fd));
    if (ok && GetLastError() != ERROR_NO_MORE_FILES) ok = 0;
    FindClose(find);
    return ok;
}

static int retire(const WCHAR *history, const Archive *a, Batch *batch)
{
    WCHAR folder[MAX_PATH], path[MAX_PATH];
    if (!join(folder, history, a->name) || !join(path, folder, HISTORY_INDEX)) return 0;
    Identity dir, ledger;
    uint64_t size = 0;
    HANDLE root = pin(folder, 1, DELETE, &dir, NULL);
    if (root == INVALID_HANDLE_VALUE) return 0;
    batch->used = 0;
    batch->files[batch->used++] = root;
    HANDLE file = pin(path, 0, GENERIC_READ | DELETE, &ledger, &size);
    int ok = 0;
    if (file != INVALID_HANDLE_VALUE) {
        batch->files[batch->used++] = file;
        DWORD n = 0;
        if (size >= 3 * sizeof(Identity) && size <= sizeof(batch->owners) && size % sizeof(Identity) == 0 &&
            ReadFile(file, batch->owners, (DWORD)size, &n, NULL) && n == size && !memcmp(&dir, &a->id, sizeof(dir)) &&
            !memcmp(&dir, &batch->owners[0], sizeof(dir)) && !memcmp(&ledger, &batch->owners[1], sizeof(ledger))) {
            batch->count = n / sizeof(Identity);
            ok = scan(folder, 0, &size, batch) && size == a->bytes;
        }
    }
    FILE_DISPOSITION_INFO remove = { TRUE };
    while (batch->used) {
        HANDLE h = batch->files[--batch->used];
        if (ok && !SetFileInformationByHandle(h, FileDispositionInfo, &remove, sizeof(remove))) ok = 0;
        CloseHandle(h);
    }
    return ok;
}

static int measure(const WCHAR *path, uint64_t *total, Identity *id)
{
    HANDLE h = pin(path, 1, 0, id, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int ok = scan(path, 0, total, NULL);
    CloseHandle(h);
    return ok;
}

static int collect(const WCHAR *history, Archive *list, unsigned *count, uint64_t *total)
{
    WCHAR path[MAX_PATH];
    WIN32_FIND_DATAW fd;
    if (!join(path, history, L"*")) return 0;
    HANDLE find = FindFirstFileW(path, &fd);
    if (find == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    int ok = 1;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (!stamp(fd.cFileName) || *count == HISTORY_DIRS || !join(path, history, fd.cFileName)) {
            ok = 0;
            continue;
        }
        Archive a = { 0 };
        wcscpy(a.name, fd.cFileName);
        if (!measure(path, &a.bytes, &a.id) || a.bytes > UINT64_MAX - *total) {
            ok = 0;
            continue;
        }
        *total += a.bytes;
        unsigned i = (*count)++;
        while (i && wcscmp(list[i - 1].name, a.name) > 0) {
            list[i] = list[i - 1];
            i--;
        }
        list[i] = a;
    } while (FindNextFileW(find, &fd));
    if (GetLastError() != ERROR_NO_MORE_FILES) ok = 0;
    FindClose(find);
    return ok;
}

static int trim_pinned(const WCHAR *logs, uint64_t limit, int live, unsigned keep)
{
    WCHAR path[MAX_PATH];
    Identity id;
    uint64_t total = 0;
    if (!join(path, logs, L"prev")) return 0;
    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES && !measure(path, &total, &id)) return 0;
    if (live) {
        if (wcslen(logs) >= MAX_PATH) return 0;
        wcscpy(path, logs);
        WCHAR *slash = wcsrchr(path, L'\\');
        if (!slash) return 0;
        *slash = 0;
        WCHAR reports[MAX_PATH];
        if (!join(reports, path, L"Diagnostics") || !measure(reports, &total, &id)) return 0;
    }
    if (!join(path, logs, L"history")) return 0;
    HANDLE root = pin(path, 1, 0, &id, NULL);
    if (root == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND && total <= limit;
    Archive list[HISTORY_DIRS];
    unsigned count = 0;
    int ok = collect(path, list, &count, &total);
    Batch *batch = HeapAlloc(GetProcessHeap(), 0, sizeof(Batch));
    if (batch) {
        unsigned remaining = count;
        for (unsigned i = 0; i < count && (remaining > keep || total > limit); i++) {
            if (!retire(path, &list[i], batch)) {
                ok = 0;
                continue;
            }
            remaining--;
            total -= list[i].bytes;
        }
        HeapFree(GetProcessHeap(), 0, batch);
    } else
        ok = 0;
    CloseHandle(root);
    return ok && total <= limit;
}

int sr_history_trim(const WCHAR *logs, uint64_t limit, int live, unsigned keep)
{
    Identity id;
    HANDLE root = pin(logs, 1, 0, &id, NULL);
    if (root == INVALID_HANDLE_VALUE) return 0;
    int ok = trim_pinned(logs, limit, live, keep);
    CloseHandle(root);
    return ok;
}
