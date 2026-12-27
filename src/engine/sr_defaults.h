#ifndef SR_DEFAULTS_H
#define SR_DEFAULTS_H
#include <windows.h>
#include <string.h>
#include <bcrypt.h>
#include "../sr_core/sr_layout.h"

/* Read exactly once before module configuration. Zero means personal INIs. */
extern unsigned sr_defaults_mode;
extern unsigned sr_rescue_detail;
extern unsigned sr_defaults_disable_mask;

/* E = standard plus one optional diagnostic launch. Never rewrite the owned marker. */
static inline int sr_detail_valid(const char *data, DWORD size, ULONGLONG now)
{
    ULONGLONG expiry;
    if (size != 49 || (memcmp(data, "SR666V3:E", 9) && memcmp(data, "SR666V4:E", 9))) return 0;
    for (unsigned i = 9; i < 41; ++i) {
        char c = data[i];
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return 0;
    }
    memcpy(&expiry, data + 41, sizeof(expiry));
    return !now || (expiry > now && expiry - now <= 36000000000ULL);
}

static inline unsigned sr_claim_detail(const char *data, DWORD size)
{
    FILETIME ft;
    ULONGLONG now;
    GetSystemTimeAsFileTime(&ft);
    memcpy(&now, &ft, sizeof(now));
    if (!sr_detail_valid(data, size, now)) return 0;
    WCHAR path[MAX_PATH + 4 + 45], leaf[45] = L"detail-";
    for (unsigned i = 0; i < 32; ++i)
        leaf[7 + i] = (WCHAR)data[9 + i];
    wcscpy(leaf + 39, L".used");
    if (!sr_layout_leaf(path, sizeof(path) / sizeof(WCHAR), sr_live_layout.runtime, leaf)) return 0;
    HANDLE claim = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (claim == INVALID_HANDLE_VALUE) return 0;
    int ok = FlushFileBuffers(claim);
    CloseHandle(claim);
    return ok != 0;
}

enum { SR_STANDARD = 1, SR_CAUTIOUS, SR_NORMAL, SR_REJECTED };
typedef struct {
    char *bytes;
    DWORD count;
} SrTrialIni;
extern SrTrialIni sr_trial[3];
extern char sr_attempt[33];
unsigned sr_ice_state(void);
unsigned sr_tweak_state(void);
unsigned sr_detail_state(void);

static inline int sr_sha256(const char *data, DWORD n, BYTE *out)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    int ok = !BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) &&
             !BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) && !BCryptHashData(hash, (BYTE *)data, n, 0) &&
             !BCryptFinishHash(hash, out, 32, 0);
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

extern const char sr_trial_schema[65];
/* Fixed record: mode, attempt, expiry, local case GUID, round, reserved, trial schema,
 * three ordered proof digests (Hz, Tweaks, Coop), SHA256 of all preceding bytes. */
static inline unsigned sr_defaults_decode(const char *data, DWORD size)
{
    BYTE digest[32];
    int v4 = size == 361 && !memcmp(data, "SR666V4:", 8);
    if (size != 361 || (!v4 && memcmp(data, "SR666V3:", 8)) || !sr_sha256(data, 329, digest) ||
        memcmp(digest, data + 329, 32) || !memcmp(data + 49, (BYTE[16]){ 0 }, 16) ||
        !memcmp(data + 65, (BYTE[4]){ 0 }, 4) || (!v4 && memcmp(data + 69, (BYTE[4]){ 0 }, 4)) ||
        memcmp(data + 73, data[8] == 'N' ? sr_trial_schema : (char[64]){ 0 }, 64))
        return 0;
    memcpy(&sr_defaults_disable_mask, data + 69, sizeof(sr_defaults_disable_mask));
    for (int i = 9; i < 41; i++)
        if (!((data[i] >= '0' && data[i] <= '9') || (data[i] >= 'a' && data[i] <= 'f'))) return 0;
    if (data[8] == 'E' ? !sr_detail_valid(data, 49, 0) : memcmp(data + 41, "\0\0\0\0\0\0\0", 8)) return 0;
    for (int i = 137; i < 329; i++) {
        char c = data[i];
        if (data[8] == 'N' ? !((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')) : c != 0) return 0;
    }
    switch (data[8]) {
    case 'S':
    case 'E': return SR_STANDARD;
    case 'C': return SR_CAUTIOUS;
    case 'N': return SR_NORMAL;
    default: return 0;
    }
}

static inline int sr_read_trial(SrTrialIni *ini, const char *hex)
{
    WCHAR path[MAX_PATH + 4 + 75], leaf[75] = L"proof-";
    for (unsigned i = 0; i < 64; i++)
        leaf[6 + i] = hex[i];
    wcscpy(leaf + 70, L".bin");
    if (!sr_layout_leaf(path, sizeof(path) / sizeof(WCHAR), sr_live_layout.backups, leaf)) return 0;
    HANDLE file =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    BYTE digest[32];
    int ok = GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
             !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
             !info.nFileSizeHigh && info.nFileSizeLow && info.nFileSizeLow <= 4194304 &&
             (ini->bytes = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, info.nFileSizeLow + 1)) &&
             ReadFile(file, ini->bytes, info.nFileSizeLow, &ini->count, NULL) && ini->count == info.nFileSizeLow &&
             !memchr(ini->bytes, 0, ini->count) && sr_sha256(ini->bytes, ini->count, digest);
    CloseHandle(file);
    for (int i = 0; ok && i < 64; ++i)
        ok = hex[i] == "0123456789ABCDEF"[(digest[i / 2] >> (i % 2 ? 0 : 4)) & 15];
    return ok;
}

static inline void sr_trial_free(void)
{
    for (unsigned i = 0; i < 3; i++) {
        if (sr_trial[i].bytes) HeapFree(GetProcessHeap(), 0, sr_trial[i].bytes);
        sr_trial[i] = (SrTrialIni){ 0 };
    }
}

static inline int sr_terrain_setting(int personal)
{
    return sr_defaults_mode ? 0 : personal;
}

static inline unsigned sr_defaults_read(void)
{
    WCHAR path[MAX_PATH];
    const WCHAR name[] = L"\\SR_Defaults.v2";
    if (sr_live_layout.runtime_missing) return 0;
    size_t n = wcslen(sr_live_layout.runtime);
    if (!n || n + sizeof(name) / sizeof(WCHAR) > MAX_PATH) return SR_REJECTED;
    memcpy(path, sr_live_layout.runtime, n * sizeof(WCHAR));
    memcpy(path + n, name, sizeof(name));
    HANDLE file =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return SR_REJECTED;
        /* The previous marker is parked under this name until its successor is live. */
        wcscpy(path + n, L"\\SR_Switch.v2");
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND)
            return SR_REJECTED;
        memcpy(path + n, name, sizeof(name));
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND)
            return SR_REJECTED;
        return 0;
    }
    BY_HANDLE_FILE_INFORMATION info;
    DWORD size = 0;
    char data[362];
    int ok = GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
             !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
             ReadFile(file, data, sizeof(data), &size, NULL);
    unsigned mode = ok ? sr_defaults_decode(data, size) : 0;
    if (mode == SR_NORMAL)
        for (unsigned i = 0; i < 3; i++)
            if (!sr_read_trial(&sr_trial[i], data + 137 + 64 * i)) {
                mode = 0;
                break;
            }
    if (mode) {
        memcpy(sr_attempt, data + 9, 32);
        sr_rescue_detail = sr_claim_detail(data, 49);
    }
    CloseHandle(file);
    return mode ? mode : SR_REJECTED;
}

/* Non-destructive live reload of SR_Defaults.v2.
 * Returns: 1 = state changed (caller reloads modules then calls sr_trial_free),
 *          0 = unchanged (sr_trial already freed),
 *         -1 = rejected/transient (previous globals preserved for retry). */
static inline int sr_defaults_reload_live(void)
{
    unsigned prev_mode = sr_defaults_mode;
    unsigned prev_detail = sr_rescue_detail;
    unsigned prev_mask = sr_defaults_disable_mask;
    char prev_attempt[33];
    memcpy(prev_attempt, sr_attempt, sizeof(prev_attempt));

    sr_trial_free();
    sr_defaults_disable_mask = 0;
    sr_rescue_detail = 0;
    unsigned next_mode = sr_defaults_read();
    if (next_mode == SR_REJECTED) {
        sr_trial_free();
        sr_defaults_mode = prev_mode;
        sr_rescue_detail = prev_detail;
        sr_defaults_disable_mask = prev_mask;
        memcpy(sr_attempt, prev_attempt, sizeof(prev_attempt));
        return -1;
    }
    if (next_mode == 0) {
        sr_trial_free();
        sr_defaults_mode = 0;
        sr_rescue_detail = 0;
        sr_defaults_disable_mask = 0;
        memset(sr_attempt, 0, sizeof(sr_attempt));
        return (prev_mode != 0 || prev_mask != 0) ? 1 : 0;
    }
    sr_defaults_mode = next_mode;
    if (next_mode != prev_mode || sr_defaults_disable_mask != prev_mask || sr_rescue_detail != prev_detail ||
        memcmp(sr_attempt, prev_attempt, 32) != 0) {
        return 1;
    }
    sr_trial_free();
    return 0;
}
#endif
