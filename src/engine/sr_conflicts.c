/* Watchdog-only observations. Never open a candidate for execution. */
#include "sr_engine.h"
#include "../sr_core/sr_layout.h"
#include "sr_log.h"
#include "sr_conflicts.h"
#include "../sr_core/sr_instance.h"
#include <math.h>
#include "../sr_core/sr_common.h"
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>

#define LIMIT 192
typedef struct {
    WCHAR name[MAX_PATH];
    int disk, mapped;
} Seen;
static Seen previous[LIMIT], current[LIMIT];
static unsigned count, prior, emitted, skipped, repeated;
static WCHAR root[MAX_PATH];
static char session[64];
static char engine_rel_path[260];
static char engine_ident[96];
static ULONGLONG next, last_ok;
static int duplicate, failed;
static unsigned long last_error;
static ULONGLONG heartbeat;
static int history_protected_flag, log_limit_flag;
static int incident_days_cached = -1;

static int is_essential_event(const char *event)
{
    return !strcmp(event, "end") || !strcmp(event, "observed") || !strcmp(event, "incomplete") ||
           !strcmp(event, "ui_reload") || !strcmp(event, "policy") || !strcmp(event, "settings") ||
           !strcmp(event, "capture_request") || !strcmp(event, "snapshot") || !strcmp(event, "reload_failed");
}

void sr_conflicts_event(const char *event, const char *detail, unsigned value)
{
    if (!strcmp(event, "incident_days"))
        incident_days_cached = (int)value;
    else if (!strcmp(event, "history_protected"))
        history_protected_flag = 1;
    else if (!strcmp(event, "log_limit"))
        log_limit_flag = 1;
    if (!*session) return;
    if (emitted >= 2048 && !is_essential_event(event)) {
        skipped++;
        return;
    }
    SYSTEMTIME t;
    TIME_ZONE_INFORMATION zone;
    DWORD kind = GetTimeZoneInformation(&zone);
    int offset = kind == TIME_ZONE_ID_INVALID
                     ? 0
                     : -(int)(zone.Bias + (kind == TIME_ZONE_ID_DAYLIGHT ? zone.DaylightBias : zone.StandardBias));
    GetLocalTime(&t);
    char line[896];
    int n = snprintf(line, sizeof line,
                     "{\"ts\":\"%04u-%02u-%02u %02u:%02u:%02u.%03u\",\"offset_min\":%d,\"session\":\"%s\",\"pid\":%lu,"
                     "\"build\":\"" SR_BUILD_ID "\",\"event\":\"%s\",\"detail\":\"%s\",\"value\":%u,"
                     "\"last_ok_ms\":%llu,\"dropped\":%u,\"unchanged\":%u}",
                     t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, offset, session,
                     GetCurrentProcessId(), event, detail, value, last_ok, skipped, repeated);
    if (n <= 0 || (size_t)n >= sizeof line) {
        skipped++;
        return;
    }
    ++emitted;
    sr_log_push(SR_LOG_CH_CONFLICT, 0, line, (unsigned)n);
}

static Seen *find(Seen *rows, unsigned size, const WCHAR *name)
{
    for (unsigned i = 0; i < size; ++i)
        if (!_wcsicmp(rows[i].name, name)) return &rows[i];
    return NULL;
}

static void note(const WCHAR *rel, int mapped)
{
    const WCHAR *dot = wcsrchr(rel, L'.');
    if (!dot || (_wcsicmp(dot, L".asi") && _wcsicmp(dot, L".dll"))) return;
    Seen *s = find(current, count, rel);
    if (!s) {
        if (count == LIMIT || wcslen(rel) >= MAX_PATH) {
            failed = 1;
            return;
        }
        s = &current[count++];
        memset(s, 0, sizeof *s);
        wcscpy(s->name, rel);
    }
    if (mapped)
        s->mapped = 1;
    else
        s->disk = 1;
}

static void observe_folder(const WCHAR *folder)
{
    WCHAR path[MAX_PATH], rel[MAX_PATH];
    if (wcslen(root) + wcslen(folder) + 5 >= MAX_PATH) {
        failed = 1;
        return;
    }
    wcscpy(path, root);
    if (*folder) {
        wcscat(path, L"\\");
        wcscat(path, folder);
        DWORD attr = GetFileAttributesW(path);
        if (attr == INVALID_FILE_ATTRIBUTES) {
            DWORD err = GetLastError();
            if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) failed = 1;
            return;
        }
        if ((attr & FILE_ATTRIBUTE_REPARSE_POINT) || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            failed = 1;
            return;
        }
    }
    wcscat(path, L"\\*");
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW(path, &f);
    if (h == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) failed = 1;
        return;
    }
    unsigned scanned = 0;
    do {
        if (++scanned > 1024) {
            failed = 1;
            break;
        }
        if (f.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (wcslen(folder) + wcslen(f.cFileName) + 2 >= MAX_PATH) {
            failed = 1;
            continue;
        }
        wcscpy(rel, folder);
        if (*folder) wcscat(rel, L"\\");
        wcscat(rel, f.cFileName);
        note(rel, 0);
    } while (FindNextFileW(h, &f));
    if (GetLastError() != ERROR_NO_MORE_FILES) failed = 1;
    FindClose(h);
}

static void change(Seen *s, const char *kind)
{
    char path[196];
    if (!WideCharToMultiByte(CP_UTF8, 0, s->name, -1, path, sizeof path, NULL, NULL)) {
        skipped++;
        return;
    }
    for (char *p = path; *p; ++p) {
        if (*p == '\\') *p = '/';
        if (*p == '"' || (unsigned char)*p < 32) *p = '_';
    }
    sr_conflicts_event(kind, path, 0);
}

void sr_conflicts_poll(ULONGLONG now)
{
    if (!*session || now < next) return;
    next = now + 15000;
    failed = 0;
    count = 0;
    WCHAR duplicate_name[64];
    sr_instance_name(duplicate_name, 'D');
    HANDLE rejected = duplicate ? NULL : OpenEventW(SYNCHRONIZE, FALSE, duplicate_name);
    if (rejected) {
        CloseHandle(rejected);
        sr_conflicts_event("duplicate_rejected", "engine", 1);
        duplicate = 1;
    }
    static const WCHAR *const dirs[] = { L"", L"plugins", L"scripts", L"mods", L"update", L"SR_Plugin" };
    for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        observe_folder(dirs[i]);
    size_t len = wcslen(root);
    WCHAR data[MAX_PATH];
    if (!_wcsnicmp(root, sr_live_layout.runtime, len) && wcslen(sr_live_layout.runtime) > len + 1) {
        wcscpy(data, sr_live_layout.runtime + len + 1);
        WCHAR *sep = wcsrchr(data, L'\\');
        if (sep) {
            *sep = 0;
            if (wcschr(data, L'\\') && !failed) observe_folder(data);
        }
    }
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (h == INVALID_HANDLE_VALUE)
        failed = 1;
    else {
        MODULEENTRY32W m = { 0 };
        m.dwSize = sizeof m;
        if (Module32FirstW(h, &m)) {
            do {
                if (!_wcsnicmp(root, m.szExePath, len) && m.szExePath[len] == '\\') note(m.szExePath + len + 1, 1);
            } while (Module32NextW(h, &m));
            if (GetLastError() != ERROR_NO_MORE_FILES) failed = 1;
        } else
            failed = 1;
        CloseHandle(h);
    }
    if (failed) {
        if (!last_error || now >= heartbeat)
            sr_conflicts_event("incomplete", "access_or_limit", count);
        else
            repeated++;
        if (!last_error || now >= heartbeat) heartbeat = now + 60000;
        last_error = 1;
        return;
    }
    for (unsigned i = 0; i < count; i++) {
        Seen *s = &current[i], *old = find(previous, prior, s->name);
        if (s->disk && (!old || !old->disk)) change(s, "disk_seen");
        if (s->mapped && (!old || !old->mapped)) change(s, "mapped_seen");
        if (old && old->disk == s->disk && old->mapped == s->mapped) repeated++;
    }
    for (unsigned i = 0; i < prior; i++) {
        Seen *s = &previous[i], *cur = find(current, count, s->name);
        if (s->disk && (!cur || !cur->disk)) change(s, "disk_absent");
        if (s->mapped && (!cur || !cur->mapped)) change(s, "mapped_absent");
    }
    memcpy(previous, current, count * sizeof(Seen));
    prior = count;
    unsigned long was_error = last_error;
    last_error = 0;
    last_ok = now;
    if (was_error || now >= heartbeat) {
        sr_conflicts_event("observed", "disk_and_process", count);
        heartbeat = now + 60000;
    }
}

void sr_conflicts_start(const WCHAR *bin)
{
    FILETIME ft;
    FILETIME end, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &ft, &end, &kernel, &user)) ft.dwLowDateTime = ft.dwHighDateTime = 0;
    snprintf(session, sizeof session, "%lu-%08lx%08lx", GetCurrentProcessId(), ft.dwHighDateTime, ft.dwLowDateTime);
    WCHAR *out = root;
    for (const WCHAR *p = bin; *p; ++p) {
        *out++ = *p;
        if (*p == L'\\')
            while (p[1] == L'.' && p[2] == L'\\')
                p += 2;
    }
    *out = 0;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)GetModuleHandleW(NULL);
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const char *)dos + dos->e_lfanew);
    sr_conflicts_event("start", sr_live_layout.hosted ? "hosted" : "proxy", nt->FileHeader.TimeDateStamp);
    size_t prefix = wcslen(root);
    engine_rel_path[0] = 0;
    engine_ident[0] = 0;
    history_protected_flag = 0;
    log_limit_flag = 0;
    incident_days_cached = -1;
    if (!_wcsnicmp(root, sr_live_layout.engine, prefix) && sr_live_layout.engine[prefix] == L'\\') {
        Seen engine = { 0 };
        wcscpy(engine.name, sr_live_layout.engine + prefix + 1);
        if (WideCharToMultiByte(CP_UTF8, 0, engine.name, -1, engine_rel_path, sizeof engine_rel_path, NULL, NULL) > 0) {
            for (char *ep = engine_rel_path; *ep; ++ep) {
                if (*ep == '\\') *ep = '/';
            }
        }
        change(&engine, "engine_path");
        char proof[89];
        if (sr_launch_identity(sr_live_layout.engine, proof)) {
            strncpy(engine_ident, proof, sizeof(engine_ident) - 1u);
            engine_ident[sizeof(engine_ident) - 1u] = 0;
            sr_conflicts_event("engine_identity", proof, 0);
        }
    }
    if (!wcscmp(sr_live_layout.origin, L"bundled"))
        sr_conflicts_event("registered", "dinput8.dll UAL 10.1.4 x64", 0);
    else if (!wcscmp(sr_live_layout.origin, L"own")) {
        char entry[32];
        if (WideCharToMultiByte(CP_UTF8, 0, sr_live_layout.entry, -1, entry, sizeof entry, NULL, NULL))
            sr_conflicts_event("registered", entry, 0);
    } else
        sr_conflicts_event("existing_host", "identity_unconfirmed", 0);
    sr_log_push_ts(SR_LOG_CH_BOOT, 0, session);
    sr_conflicts_poll(GetTickCount64());
}

void sr_conflicts_snapshot(SrConflictSnapshot *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    strncpy(out->session, session, sizeof(out->session) - 1u);
    strncpy(out->engine_path, engine_rel_path, sizeof(out->engine_path) - 1u);
    strncpy(out->engine_identity, engine_ident, sizeof(out->engine_identity) - 1u);
    out->last_ok_ms = last_ok;
    out->observed_count = prior;
    out->duplicate_rejected = duplicate;
    out->incomplete = last_error != 0;
    out->history_protected = history_protected_flag;
    out->log_limit_hit = log_limit_flag;
    out->incident_days = incident_days_cached;
}
