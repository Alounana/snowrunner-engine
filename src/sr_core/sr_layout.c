/* Shared startup preflight. Never load a path supplied by a receipt. */
#include <windows.h>
#include <bcrypt.h>
#include <wchar.h>
#include <wctype.h>
#include <stdlib.h>
#include "sr_layout.h"

SrLayout sr_live_layout;

static HANDLE open_image_or_record(const WCHAR *path, int probe_only)
{
    HANDLE f =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    BY_HANDLE_FILE_INFORMATION info;
    if (f != INVALID_HANDLE_VALUE &&
        (!GetFileInformationByHandle(f, &info) || (!probe_only && info.nNumberOfLinks != 1) ||
         !(info.nFileIndexHigh | info.nFileIndexLow) || info.nFileSizeHigh ||
         (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))) {
        CloseHandle(f);
        return INVALID_HANDLE_VALUE;
    }
    return f;
}

static HANDLE single_file(const WCHAR *path)
{
    return open_image_or_record(path, 0);
}

#include "sr_layout_record.h"

static int combine(WCHAR *path, const WCHAR *dir, const WCHAR *name)
{
    if (wcslen(dir) + wcslen(name) + (*name ? 2 : 1) > MAX_PATH) return 0;
    wcscpy(path, dir);
    if (*name) {
        wcscat(path, L"\\");
        wcscat(path, name);
    }
    return 1;
}

/* Verified directories and single generated or enumerated names only. Keep the loader's
 * path unchanged. Native evidence and inventory IO can use an extended drive path. */
int sr_layout_leaf(WCHAR *path, unsigned cap, const WCHAR *dir, const WCHAR *leaf)
{
    size_t n = wcslen(dir), len = wcslen(leaf);
    if (!n || !len || wcspbrk(leaf, L"\\/:") || !wcscmp(leaf, L".") || !wcscmp(leaf, L"..")) return 0;
    int extend = n + len + 1 >= MAX_PATH;
    if (extend && (n < 3 || dir[1] != L':' || dir[2] != L'\\')) return 0;
    if (n + len + (extend ? 6 : 2) > cap) return 0;
    wcscpy(path, extend ? L"\\\\?\\" : L"");
    wcscat(path, dir);
    wcscat(path, L"\\");
    wcscat(path, leaf);
    return 1;
}

/* -1 is unsafe or indeterminate. Only a genuinely missing entry returns 0. */
static int item(const WCHAR *dir, const WCHAR *name, int folder)
{
    WCHAR path[MAX_PATH];
    if (!combine(path, dir, name)) return -1;
    DWORD a = GetFileAttributesW(path);
    if (a == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -1;
    if ((a & FILE_ATTRIBUTE_REPARSE_POINT) || !!(a & FILE_ATTRIBUTE_DIRECTORY) != folder) return -1;
    if (!folder) {
        HANDLE f = single_file(path);
        if (f == INVALID_HANDLE_VALUE) return -1;
        CloseHandle(f);
    }
    return 1;
}

int sr_launch_identity(const WCHAR *path, char *proof)
{
    HANDLE f = single_file(path);
    if (f == INVALID_HANDLE_VALUE) return 0;
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    BYTE buf[16384], bytes[32];
    DWORD n;
    int ok = 0;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(f, &info)) goto done;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) ||
        BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0))
        goto done;
    for (;;) {
        if (!ReadFile(f, buf, sizeof(buf), &n, NULL)) goto done;
        if (!n) break;
        if (BCryptHashData(hash, buf, n, 0)) goto done;
    }
    if (BCryptFinishHash(hash, bytes, 32, 0)) goto done;
    for (int i = 0; i < 64; ++i)
        proof[i] = "0123456789ABCDEF"[(bytes[i / 2] >> (i % 2 ? 0 : 4)) & 15];
    DWORD ids[] = { info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow };
    for (unsigned i = 0; i < 24; i++)
        proof[64 + i] = "0123456789ABCDEF"[(ids[i / 8] >> (28 - 4 * (i % 8))) & 15];
    proof[88] = 0;
    ok = 1;
done:
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return ok;
}

static int engine_name(const WCHAR *s)
{
    return !_wcsicmp(s, L"SR_Engine.asi") || !_wcsicmp(s, L"SR_Engine.dll");
}

/* Detect renamed engines without mapping executable code. A declaration
 * identifies a candidate, never ownership or permission to replace it. */
static int declared(const WCHAR *path, int candidate_only)
{
    /* A renamed hard link can prove a conflict, never authorize loading. */
    HANDLE f = open_image_or_record(path, candidate_only);
    if (f == INVALID_HANDLE_VALUE) return 0;
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    DWORD n;
    int matches = 0;
    DWORD offset = 0, size = 0;
    if (ReadFile(f, &dos, sizeof dos, &n, NULL) && n == sizeof dos && dos.e_magic == IMAGE_DOS_SIGNATURE &&
        dos.e_lfanew > 0 && SetFilePointer(f, dos.e_lfanew, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
        ReadFile(f, &nt, sizeof nt, &n, NULL) && n == sizeof nt && nt.Signature == IMAGE_NT_SIGNATURE &&
        nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 && (nt.FileHeader.Characteristics & IMAGE_FILE_DLL) &&
        nt.FileHeader.SizeOfOptionalHeader == sizeof nt.OptionalHeader &&
        nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; i++) {
            IMAGE_SECTION_HEADER h;
            if (!ReadFile(f, &h, sizeof h, &n, NULL) || n != sizeof h) break;
            if (!memcmp(h.Name, ".srcfg\0", 8)) {
                if (candidate_only) {
                    CloseHandle(f);
                    return 1;
                }
                matches++;
                offset = h.PointerToRawData;
                size = h.Misc.VirtualSize <= h.SizeOfRawData ? h.Misc.VirtualSize : 0;
            }
        }
    }
    int valid = 0;
    if (matches == 1 && size > 1 && size <= 1048576 && offset <= LONG_MAX &&
        SetFilePointer(f, (LONG)offset, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER) {
        char *raw = malloc(size);
        WCHAR *wide = calloc(size, sizeof(WCHAR));
        if (raw && wide && ReadFile(f, raw, size, &n, NULL) && n == size && !raw[size - 1] &&
            !memchr(raw, 0, size - 1) &&
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, (int)size, wide, (int)size)) {
            const WCHAR *p = wide;
            valid = peek(&p) == '{' && skip_value(&p, 1) && !peek(&p) && wcsstr(wide, L"\"Format\"") &&
                    wcsstr(wide, L"\"Interface\"") && wcsstr(wide, L"\"Files\"") && wcsstr(wide, L"\"Build\"");
        }
        free(raw);
        free(wide);
    }
    CloseHandle(f);
    return valid;
}

static int reject(const WCHAR *why, const WCHAR *path)
{
    OutputDebugStringW(why);
    if (path) OutputDebugStringW(path);
    return 0;
}

typedef enum { STANDARD, HOST_ONLY, UPDATE_HOST, CONFLICT_ONLY } EngineRoute;

typedef struct {
    WCHAR found[MAX_PATH];
    EngineRoute route;
    int legacy;
} Inventory;

/* Match directory roles, not substrings in player-chosen names. */
static int reserved_child(const WCHAR *name)
{
    static const WCHAR *const roles[] = { L"bak",       L"backup",   L"backups",  L".cache",   L"log",     L"temp",
                                          L"tmp",       L"withdraw", L"撤回",     L"_backups", L"cache",   L"logs",
                                          L"SR_Logs",   L"rescue",   L"recovery", L"stage",    L"staging", L"pending",
                                          L"withdrawn", L"removed",  L"disabled", L"rollback", L"备份",    L"缓存",
                                          L"日志",      L"救援",     L"暂存",     L"已撤回" };
    if (!_wcsnicmp(name, L".sr-new-", 8)) return 1;
    for (unsigned i = 0; i < sizeof roles / sizeof roles[0]; ++i)
        if (!_wcsicmp(name, roles[i])) return 1;
    return 0;
}

/* A nonstandard SR_Plugin can contain evidence even after the engine moves away.
 * Inspect only its root, Config and Runtime. Never adopt it as another home. */
static int unrelated_home(const WCHAR *dir, int root)
{
    static const WCHAR *const evidence[] = { L"240Hz.ini",          L"SR_Tweaks.ini",  L"SR_Coop.ini",
                                             L"SR_Engine.disabled", L"SR_Defaults.v2", L"SR_Switch.v2",
                                             L"removed.json",       L"layout.json",    L"installed.json" };
    WCHAR path[MAX_PATH];
    if (!combine(path, dir, L"*")) return 0;
    WIN32_FIND_DATAW data;
    HANDLE search = FindFirstFileW(path, &data);
    if (search == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    int ok = 0;
    do {
        const WCHAR *name = data.cFileName, *ext = wcsrchr(name, '.');
        if (engine_name(name) || (ext && !_wcsicmp(ext, L".pending"))) goto done;
        for (unsigned i = 0; i < sizeof evidence / sizeof evidence[0]; ++i)
            if (!_wcsicmp(name, evidence[i])) goto done;
        if (root && (!_wcsicmp(name, L"Config") || !_wcsicmp(name, L"Runtime")) &&
            (item(dir, name, 1) != 1 || !combine(path, dir, name) || !unrelated_home(path, 0)))
            goto done;
    } while (FindNextFileW(search, &data));
    ok = GetLastError() == ERROR_NO_MORE_FILES;
done:
    FindClose(search);
    return ok;
}

static int staging_suffix(const WCHAR *name)
{
    const WCHAR *ext = wcsrchr(name, '.');
    return ext && (!_wcsicmp(ext, L".pending") || !_wcsicmp(ext, L".tmp") || !_wcsicmp(ext, L".new") ||
                   !_wcsicmp(ext, L".part"));
}

/* Only attribute staging evidence to the update branch containing the candidate.
 * Ordinary unrelated .tmp files and similarly named player folders are harmless. */
static int update_residue(const WCHAR *name)
{
    if (!_wcsicmp(name, L"update.pending") || !_wcsicmp(name, L"install.pending") ||
        !_wcsicmp(name, L"removal.pending") || !_wcsnicmp(name, L".sr-new-", 8))
        return 1;
    return !_wcsnicmp(name, L"SR_Engine.", 10) && staging_suffix(name);
}

static int scan_folder(const WCHAR *bin, const WCHAR *sub, Inventory *inv, EngineRoute route)
{
    WCHAR dir[MAX_PATH], path[MAX_PATH];
    if (*sub) {
        int present = item(bin, sub, 1);
        if (present != 1) return present == 0;
    }
    if (!combine(dir, bin, sub) || !combine(path, dir, L"*")) return 0;
    WIN32_FIND_DATAW data;
    HANDLE search = FindFirstFileW(path, &data);
    if (search == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    int ok = 0, residue = 0, had_candidate = !!*inv->found;
    do {
        const WCHAR *name = data.cFileName, *ext = wcsrchr(name, '.');
        if (route == UPDATE_HOST && update_residue(name)) residue = 1;
        if ((route == HOST_ONLY || route == UPDATE_HOST) && !_wcsicmp(name, L"SR_Plugin") &&
            (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !combine(path, dir, name) ||
                !unrelated_home(path, 1)) {
                OutputDebugStringW(L"SR: verify nonstandard SR_Plugin under:");
                OutputDebugStringW(dir);
                goto done;
            }
        }
        /* Hosts can scan one child level. The dedicated home is checked separately. */
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            (!_wcsicmp(sub, L"plugins") || !_wcsicmp(sub, L"scripts") || !_wcsicmp(sub, L"update")) &&
            wcscmp(name, L".") && wcscmp(name, L"..") && (_wcsicmp(name, L"SR_Plugin") || !_wcsicmp(sub, L"update"))) {
            WCHAR child[MAX_PATH];
            if (wcschr(L". ", name[wcslen(name) - 1])) continue;
            EngineRoute child_route = route == UPDATE_HOST ? UPDATE_HOST : HOST_ONLY;
            if (reserved_child(name) || !_wcsicmp(name, L"SR_Plugin") || (route == UPDATE_HOST && staging_suffix(name)))
                child_route = CONFLICT_ONLY;
            if (!combine(child, sub, name) || !scan_folder(bin, child, inv, child_route)) goto done;
            continue;
        }
        if (!ext || (_wcsicmp(ext, L".asi") && _wcsicmp(ext, L".dll"))) continue;
        int match = engine_name(name);
        if (!match &&
            (!_wcsicmp(name, L"240Hz.asi") || !_wcsicmp(name, L"240Hz.dll") || !_wcsicmp(name, L"SR_Tweaks.asi") ||
             !_wcsicmp(name, L"SR_Tweaks.dll") || !_wcsicmp(name, L"SR_Coop.asi") || !_wcsicmp(name, L"SR_Coop.dll")))
            inv->legacy = 1;
        if (!combine(path, dir, name)) {
            WCHAR full[MAX_PATH * 2 + 6];
            if (match || !sr_layout_leaf(full, sizeof(full) / sizeof(WCHAR), dir, name) || declared(full, 1)) goto done;
            continue;
        }
        if (!match && ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !declared(path, 1))) continue;

        if (*inv->found) {
            reject(L"SR: multiple engine candidates:", inv->found);
            OutputDebugStringW(path);
            goto done;
        }
        if (item(dir, name, 0) != 1) {
            reject(L"SR: cannot verify unique regular engine file:", path);
            goto done;
        }
        wcscpy(inv->found, path);
        inv->route = route;
    } while (FindNextFileW(search, &data));
    ok = GetLastError() == ERROR_NO_MORE_FILES;
    if (ok && residue && !had_candidate && *inv->found && inv->route == UPDATE_HOST)
        ok = reject(L"SR: unfinished update beside engine, inspect:", dir);
done:
    FindClose(search);
    return ok;
}

static int ensure_dir(const WCHAR *path)
{
    int exists = item(path, L"", 1);
    if (exists == 0) {
        CreateDirectoryW(path, NULL);
        exists = item(path, L"", 1);
    }
    return exists;
}

static int runtime_ok(SrLayout *out)
{
    WCHAR path[MAX_PATH];
    WIN32_FIND_DATAW data;
    if (!combine(path, out->runtime, L"*.pending")) return 0;
    HANDLE search = FindFirstFileW(path, &data);
    if (search != INVALID_HANDLE_VALUE) {
        FindClose(search);
        return reject(L"SR: pending transaction:", out->runtime);
    }
    if (GetLastError() != ERROR_FILE_NOT_FOUND || item(out->runtime, L"SR_Defaults.v2", 0) < 0)
        return reject(L"SR: cannot verify runtime or rescue state:", out->runtime);
    const WCHAR *markers[] = { L"removed.json", L"SR_Engine.disabled", L"SR_Switch.v2" };
    for (unsigned i = 0; i < sizeof markers / sizeof markers[0]; ++i) {
        int state = item(out->runtime, markers[i], 0);
        if (state < 0) return reject(L"SR: cannot verify runtime marker:", markers[i]);
        if (state) {
            if (!_wcsicmp(markers[i], L"SR_Engine.disabled")) return reject(L"SR: engine disabled:", out->runtime);
            if (!_wcsicmp(markers[i], L"removed.json")) return reject(L"SR: engine removed:", out->runtime);
            return reject(L"SR: interrupted rescue switch:", out->runtime);
        }
    }
    const WCHAR *records[] = { L"layout.json", L"installed.json" };
    SrReceipt first = { 0 };
    for (unsigned i = 0; i < 2; i++) {
        SrReceipt r = { 0 };
        int state = item(out->runtime, records[i], 0);
        if (!state) continue;
        if (state < 0 || !combine(path, out->runtime, records[i]) || !read_record(path, &r))
            return reject(L"SR: cannot verify installation record:", records[i]);
        if (wcscmp(r.state, L"complete")) return reject(L"SR: incomplete transaction:", path);
        /* Complete records are advisory. Never attribute a conflicting route to the live host. */
        if (first.state[0] && memcmp(&first, &r, sizeof r)) {
            out->origin[0] = out->entry[0] = out->loader[0] = 0;
            OutputDebugStringW(L"SR: conflicting installation records, loader origin unknown");
            continue;
        }
        first = r;
        wcscpy(out->origin, r.origin);
        wcscpy(out->entry, r.entry);
        wcscpy(out->loader, r.loader);
    }
    return !item(out->runtime, L"SR_Defaults.v2", 0) || item(out->backups, L"", 1) >= 0;
}

static int resolve(const WCHAR *bin, const WCHAR *self, SrLayout *out)
{
    static const WCHAR *const dirs[] = { L"", L"plugins", L"scripts", L"mods", L"update", L"modloader" };
    WCHAR path[MAX_PATH];

    Inventory inv = { 0 };
    memset(out, 0, sizeof(*out));
    if (!bin || !*bin || wcslen(bin) >= MAX_PATH) return 0;
    wcscpy(path, bin);
    for (WCHAR *p = path + 1;; ++p) {
        WCHAR c = *p;
        if (c && c != '\\') continue;
        *p = 0;
        if (p[-1] != ':' && item(path, L"", 1) != 1) return 0;
        if (!c) break;
        *p = c;
    }
    WCHAR relative[MAX_PATH] = L"";
    for (unsigned i = 0; i < 4; ++i) {
        if (i) {
            int parent = item(bin, dirs[i], 1);
            if (parent < 0) return 0;
            if (!parent) continue;
        }
        WCHAR candidate[MAX_PATH];
        if (!i)
            wcscpy(candidate, L"SR_Plugin");
        else if (!combine(candidate, dirs[i], L"SR_Plugin"))
            return 0;
        int present = item(bin, candidate, 1);
        if (present < 0) return reject(L"SR: cannot verify data directory:", candidate);
        if (present && *relative) {
            reject(L"SR: multiple data directories:", relative);
            return reject(L"SR: second data directory:", candidate);
        }
        if (present) wcscpy(relative, candidate);
    }

    int old = item(bin, L"_backups", 1);
    if (old == 1) old = item(bin, L"_backups\\last_deploy.json", 0);
    int marker = item(bin, L"SR_Hosted.v2", 0);
    if (old || marker < 0) return reject(L"SR: verify legacy deployment or host marker:", bin);
    if (!self && marker) return reject(L"SR: hosted layout, proxy will not load:", bin);
    for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        EngineRoute route = !_wcsicmp(dirs[i], L"modloader") ? HOST_ONLY
                            : !_wcsicmp(dirs[i], L"update")  ? UPDATE_HOST
                                                             : STANDARD;
        if (!scan_folder(bin, dirs[i], &inv, route)) return reject(L"SR: inventory check failed:", dirs[i]);
    }
    /* Never follow a junction in the intermediate component or enumerate OptiScaler itself. */
    int opti = item(bin, L"OptiScaler", 1);
    if (opti < 0 || (opti && !scan_folder(bin, L"OptiScaler\\plugins", &inv, HOST_ONLY)))
        return reject(L"SR: cannot verify OptiScaler plugin inventory under:", bin);
    if (*relative && !scan_folder(bin, relative, &inv, STANDARD)) return 0;
    if (inv.legacy) return reject(L"SR: standalone module conflicts with engine under:", bin);
    if (inv.route == CONFLICT_ONLY) return reject(L"SR: reserved or staging directory:", inv.found);
    if (!*inv.found || (self && _wcsicmp(self, inv.found)))
        return reject(L"SR: unsupported engine path or no matching candidate:", self ? self : inv.found);
    WCHAR parent[MAX_PATH], home[MAX_PATH];
    wcscpy(parent, inv.found);
    WCHAR *leaf = wcsrchr(parent, '\\');
    if (!leaf || !engine_name(leaf + 1)) return reject(L"SR: unsupported engine name:", inv.found);
    *leaf = 0;
    if (*relative) {
        if (!combine(home, bin, relative)) return 0;
    } else if (!combine(home, inv.route != STANDARD ? bin : parent, L"SR_Plugin"))
        return 0;

    /* Only a running image can establish a non-adjacent pairing. */
    if (!self && (inv.route != STANDARD || _wcsicmp(leaf + 1, L"SR_Engine.asi") ||
                  (_wcsicmp(home, parent) && (!combine(path, parent, L"SR_Plugin") || _wcsicmp(path, home))) ||
                  !declared(inv.found, 0)))
        return reject(L"SR: outside proxy loading rules:", inv.found);
    wcscpy(out->engine, inv.found);
    /* Longest mandatory safety check, including when Runtime has not been created yet. */
    if (!combine(path, home, L"Runtime\\SR_Engine.disabled")) {
        OutputDebugStringW(L"SR: move game to a shorter path; cannot check Runtime\\SR_Engine.disabled under:");
        OutputDebugStringW(home);
        return 0;
    }
    out->hosted = marker || _wcsicmp(parent, home) != 0 || _wcsicmp(home + wcslen(bin) + 1, L"SR_Plugin") != 0;
    if (!combine(out->runtime, home, L"Runtime") || !combine(out->config, home, L"Config") ||
        !combine(out->backups, home, L"Backups") || !combine(out->logs, home, L"Logs"))
        return 0;
    int present = item(home, L"", 1);
    if (present < 0) return 0;
    int runtime = present ? item(out->runtime, L"", 1) : 0;
    if (runtime < 0 || (runtime && !runtime_ok(out))) return 0;
    out->version = 2;
    if (!runtime && item(bin, L"SR_Defaults.v2", 0)) {
        OutputDebugStringW(L"SR: loose rescue marker, verify data location");
        return 0;
    }
    if (!self) return 1;
    if (!present) present = ensure_dir(home);
    if (present < 0) return 0;
    if (!runtime && present) {
        runtime = ensure_dir(out->runtime);
        if (runtime < 0 || (runtime && !runtime_ok(out))) return 0;
    }
    out->runtime_missing = !runtime;
    if (!present || ensure_dir(out->config) != 1) out->config[0] = 0;
    if (!present || ensure_dir(out->logs) != 1 || item(out->logs, L"latest", 1) < 0 ||
        item(out->logs, L"prev", 1) < 0 || item(out->logs, L"history", 1) < 0)
        out->logs[0] = 0;
    return 1;
}

/* Steam may preserve a single-dot component in the EXE path but omit it
 * from DLL paths. Only fold that component in OS paths, never in records. */
static int module_path(const WCHAR *src, WCHAR *dst)
{
    if (!src || wcslen(src) >= MAX_PATH) return 0;
    while (*src) {
        *dst++ = *src++;
        if (src[-1] == L'\\')
            while (src[0] == L'.' && src[1] == L'\\')
                src += 2;
    }
    *dst = 0;
    return 1;
}

int sr_layout_resolve(const WCHAR *bin, const WCHAR *self, SrLayout *out)
{
    WCHAR dir[MAX_PATH], image[MAX_PATH];
    if (module_path(bin, dir) && (!self || module_path(self, image)) && resolve(dir, self ? image : NULL, out))
        return 1;
    /* A failed retry must not expose a prior or partially validated route. */
    memset(out, 0, sizeof(*out));
    return reject(L"SR: layout rejected; cannot establish safe startup under:", bin);
}

/* Only a verified runtime directory may receive an attempt marker. No existing file is opened for writing. */
void sr_launch_attempt(const SrLayout *layout)
{
    if (!layout->runtime[0] || layout->runtime_missing) return;
    FILETIME start, end, kernel, user;
    WCHAR path[MAX_PATH + 4 + 48], leaf[48] = L"launch-";
    if (!GetProcessTimes(GetCurrentProcess(), &start, &end, &kernel, &user)) return;
    DWORD parts[] = { start.dwHighDateTime, start.dwLowDateTime, GetCurrentProcessId() };
    unsigned n = 7;
    for (unsigned i = 0; i < 3; i++) {
        if (i == 2) leaf[n++] = L'-';
        for (int j = 28; j >= 0; j -= 4)
            leaf[n++] = L"0123456789ABCDEF"[(parts[i] >> j) & 15];
    }
    wcscpy(leaf + n, L".attempt");
    if (!sr_layout_leaf(path, sizeof(path) / sizeof(WCHAR), layout->runtime, leaf)) return;
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}
