#include "../../src/sr_core/sr_instance.h"
#include "../../src/sr_core/sr_ini_location.h"

static int test_engine_location(void)
{
    WCHAR bin[MAX_PATH], mods[MAX_PATH], root[MAX_PATH], local[MAX_PATH], dir[MAX_PATH], path[MAX_PATH], name[64];
    int bad = 0;
    for (int pass = 0; pass < 2; pass++) {
        sr_live_layout.version = 2;
        sr_live_layout.runtime_missing = 1;
        if (sr_log_init(NULL) || sr_log_is_ready() || *sr_log_get_anomalies_dir() || sr_defaults_read()) bad = 1;
        sr_log_push_ts(SR_LOG_CH_BOOT, 0, "unavailable");
        sr_log_drain();
        sr_log_flush_sync();
        sr_log_shutdown();
        if (sr_select_ini(L"", NULL, L"\\240Hz.ini", dir, path, name) || *path) bad = 1;
        memset(&sr_live_layout, 0, sizeof sr_live_layout);
    }
    HANDLE legacy = sr_instance_claim('T');
    if (!legacy || !sr_standalone_present() || sr_engine_present(NULL)) bad = 1;
    if (legacy) CloseHandle(legacy);
    HANDLE first = sr_instance_claim('E');
    HANDLE second = sr_instance_claim('E');
    if (!first || second || !sr_engine_present(NULL) || sr_standalone_present()) bad = 1;
    if (second) CloseHandle(second);
    if (first) CloseHandle(first);
    if (sr_engine_present(NULL)) bad = 1;

    swprintf(bin, MAX_PATH, L"build\\location_%lu", GetCurrentProcessId());
    join_w(mods, MAX_PATH, bin, L"\\mods");
    join_w(root, MAX_PATH, bin, L"\\240Hz.ini");
    join_w(local, MAX_PATH, mods, L"\\240Hz.ini");
    if (!CreateDirectoryW(bin, NULL)) return 1;
    if (!CreateDirectoryW(mods, NULL)) {
        RemoveDirectoryW(bin);
        return 1;
    }
    for (int mask = 0; mask < 4; ++mask) {
        HANDLE a = INVALID_HANDLE_VALUE, b = INVALID_HANDLE_VALUE;
        if (mask & 1) a = CreateFileW(root, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (mask & 2) b = CreateFileW(local, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if ((mask & 1) && a == INVALID_HANDLE_VALUE) bad = 1;
        if ((mask & 2) && b == INVALID_HANDLE_VALUE) bad = 1;
        if (!sr_select_ini(bin, mods, L"\\240Hz.ini", dir, path, name) || wcscmp(dir, (mask & 2) ? mods : bin) ||
            wcscmp(path, (mask & 2) ? local : root) || wcscmp(name, L"240Hz.ini"))
            bad = 1;
        if (!sr_select_ini(bin, NULL, L"\\240Hz.ini", dir, path, name) || wcscmp(path, root)) bad = 1;
        if (a != INVALID_HANDLE_VALUE) {
            CloseHandle(a);
            if (!DeleteFileW(root)) bad = 1;
        }
        if (b != INVALID_HANDLE_VALUE) {
            CloseHandle(b);
            if (!DeleteFileW(local)) bad = 1;
        }
    }
    if (!CreateDirectoryW(local, NULL))
        bad = 1;
    else {
        if (sr_select_ini(bin, mods, L"\\240Hz.ini", dir, path, name) || path[0]) bad = 1;
        RemoveDirectoryW(local);
    }
    RemoveDirectoryW(mods);
    RemoveDirectoryW(bin);
    printf("engine instance and INI resolution: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
