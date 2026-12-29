/*
 * test_engine.c — Offline integration suite for SR_Engine.asi + 3-plugin overlap audit
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>
#include "../src/engine/sr_engine.h"
#include "../src/engine/sr_log.h"
#include "../src/engine/sr_history.h"
#include "../src/engine/sr_blackbox.h"
#include "../src/engine/sr_conflicts.h"
#include "../src/engine/sr_ipc.h"
#include "../src/sr_core/sr_pe_scan.h"

#include "../src/coop/coop_diag.h"
extern const SrModule g_mod_hz240;
extern const SrModule g_mod_tweaks;
extern const SrModule g_mod_coop;
#include "tests/terrain_guard_ut.inc"

/* Test hooks exposed under -DSR_ENGINE_TEST_HOOKS */
void hz_test_tweak_const(float water_drag);
void hz_test_toggle_topology_group(int on);
float hz_test_get_water_vec0(void);

void twk_test_tweak_const(float fuel_mult);
void twk_test_toggle_topology_group(int on);
int twk_test_is_240hz_active(void);
float twk_test_get_fuel_hud(void);

void coop_test_tweak_const(int send_rate_hz);
void coop_test_toggle_topology_group(int on);
int coop_test_get_send_rate_hz(void);
int coop_test_get_interp_delay_ms(void);
void coop_test_set_diag_keep_on_toggle(int keep);
unsigned int coop_test_get_diag_applied(void);

static unsigned char *map_exe(const char *path, unsigned int *out_img)
{
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *raw, *base;
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *sh;
    unsigned int i, img;

    if (!f) {
        printf("open failed: %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    raw = (unsigned char *)malloc((size_t)n);
    if (!raw || fread(raw, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(raw);
        return NULL;
    }
    fclose(f);

    dos = (IMAGE_DOS_HEADER *)raw;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        printf("bad DOS header\n");
        free(raw);
        return NULL;
    }
    nt = (IMAGE_NT_HEADERS *)(raw + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        printf("bad NT header\n");
        free(raw);
        return NULL;
    }
    img = nt->OptionalHeader.SizeOfImage;
    base = (unsigned char *)VirtualAlloc(NULL, img, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!base) {
        free(raw);
        return NULL;
    }
    memset(base, 0, img);
    memcpy(base, raw, nt->OptionalHeader.SizeOfHeaders);
    sh = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sh++) {
        unsigned int sz = sh->SizeOfRawData;
        if (sh->Misc.VirtualSize && sh->Misc.VirtualSize < sz) sz = sh->Misc.VirtualSize;
        if (sz && sh->PointerToRawData + sz <= (unsigned int)n)
            memcpy(base + sh->VirtualAddress, raw + sh->PointerToRawData, sz);
    }
    free(raw);
    *out_img = img;
    return base;
}

static int test_synthetic_overlap_detector(void)
{
    int bad = 0;
    char err[256] = "";
    SrPatchRange ok_ranges[2] = { { 0x140001000ULL, 5u, "ModA", 1 }, { 0x140001005ULL, 7u, "ModB", 2 } };
    SrPatchRange hit_ranges[2] = { { 0x140001000ULL, 6u, "ModA", 1 }, { 0x140001005ULL, 5u, "ModB", 2 } };

    if (!sr_engine_check_no_overlap(ok_ranges, 2u, err, sizeof(err))) {
        printf("[unit] adjacent ranges falsely flagged: %s\n", err);
        bad = 1;
    }
    if (sr_engine_check_no_overlap(hit_ranges, 2u, err, sizeof(err))) {
        printf("[unit] 1-byte overlap missed!\n");
        bad = 1;
    }
    printf("[unit] test_synthetic_overlap_detector: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

/* Keep a live branch into the cave but change its padding before shutdown. */
static int test_shutdown_conflict(SrEngineState *eng)
{
    SrPatchRange ranges[256];
    unsigned int count = g_mod_hz240.export_patch_ranges(ranges, 256u);
    for (unsigned int i = 0; i < count; i++) {
        unsigned char *site = (unsigned char *)ranges[i].start;
        unsigned int last = ranges[i].len - 1u;
        MEMORY_BASIC_INFORMATION before, after;
        int32_t disp;
        if (ranges[i].len <= 5 || site[0] != 0xE9 || site[last] != 0x90) continue;
        memcpy(&disp, site + 1, sizeof(disp));
        void *target = (void *)((uintptr_t)site + 5 + disp);
        if (!VirtualQuery(target, &before, sizeof(before)) || before.Protect != PAGE_EXECUTE_READ) continue;
        site[last] = 0xCC;
        DWORD beep = 0;
        int toggled = g_mod_hz240.on_toggle(&eng->host, &beep);
        int reloaded = g_mod_hz240.on_reload(&eng->host);
        sr_engine_offline_shutdown(eng);
        int retained = VirtualQuery(target, &after, sizeof(after)) && after.State == MEM_COMMIT &&
                       after.AllocationBase == before.AllocationBase && after.Protect == PAGE_EXECUTE_READ;
        printf("[engine] shutdown conflict: tail=%02X retained=%d\n", site[last], retained);
        if (!retained || site[last] != 0xCC) return 1;
        site[last] = 0x90;
        g_mod_hz240.shutdown(&eng->host);
        return toggled || reloaded || !VirtualQuery(target, &after, sizeof(after)) || after.State != MEM_FREE;
    }
    sr_engine_offline_shutdown(eng);
    return 1;
}

static int test_pristine_image(const char *path, const char *label, int conflict)
{
    unsigned int img = 0;
    unsigned char *base = map_exe(path, &img);
    unsigned char *orig_copy = NULL;
    const SrModule *mods[3] = { &g_mod_coop, &g_mod_tweaks,
                                &g_mod_hz240 }; /* intentionally reversed to verify priority sort */
    SrEngineState eng;
    SrPatchRange ranges[256];
    unsigned int eng_cnt = 0u;
    char err[256] = "";
    DWORD beep_hz = 0u;
    int bad = 0;

    if (!base) return 1;
    orig_copy = (unsigned char *)malloc(img);
    if (!orig_copy) {
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    memcpy(orig_copy, base, img);

    /* 1. Start SR_Engine (240Hz priority 10 -> SR_Tweaks priority 20 -> SR_Coop priority 30) */
    if (!sr_engine_offline_start(&eng, base, img, mods, 3u, err, sizeof(err))) {
        printf("[%s] sr_engine_offline_start FAILED: %s\n", label, err);
        free(orig_copy);
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    if (eng.mods[0] != &g_mod_hz240 || eng.mods[1] != &g_mod_tweaks || eng.mods[2] != &g_mod_coop ||
        eng.mod_status[0] != SR_MOD_OK || eng.mod_status[1] != SR_MOD_OK || eng.mod_status[2] != SR_MOD_OK) {
        printf("[%s] priority sort or status check FAILED\n", label);
        bad = 1;
    }

    extern volatile LONG g_ice_peer_seen;
    extern volatile uintptr_t g_ice_load;
    if (!g_ice_load || g_mod_tweaks.on_hotkey) bad = 1;
    for (unsigned i = 0; i < 3; ++i) {
        SrWatchInfo info = { 0 };
        if (!eng.mods[i]->get_watch_info(&info) || info.watch_file != 1 || info.log_on != 0 ||
            info.reload_vk != VK_F9 ||
            info.toggle_vk != (i == 0   ? VK_F10
                               : i == 1 ? VK_F11
                                        : VK_F8))
            bad = 1;
    }
    {
        char status_json[SR_IPC_MAX_RESP_BYTES];
        unsigned sn = sr_engine_offline_format_status(&eng, status_json, (unsigned)sizeof(status_json));
        if (sn == 0u ||
            !strstr(status_json,
                    "\"name\":\"240Hz\",\"status\":1,\"committed\":true,\"active\":true,"
                    "\"watch_file\":true,\"reload_hotkey\":true,\"toggle_hotkey\":true,\"log_on\":false") ||
            !strstr(status_json,
                    "\"name\":\"SR_Tweaks\",\"status\":1,\"committed\":true,\"active\":true,"
                    "\"watch_file\":true,\"reload_hotkey\":true,\"toggle_hotkey\":true,\"log_on\":false") ||
            !strstr(status_json,
                    "\"name\":\"SR_Coop\",\"status\":1,\"committed\":true,\"active\":true,"
                    "\"watch_file\":true,\"reload_hotkey\":true,\"toggle_hotkey\":true,\"log_on\":false")) {
            printf("[%s] IPC status module watch_file/hotkeys/log_on check FAILED (%s)\n", label, status_json);
            bad = 1;
        }
    }
    if (!sr_engine_local_trial_allowed()) {
        printf("[%s] local trial guard did not arm with live peer probe\n", label);
        bad = 1;
    }
    if (!sr_engine_ice_allowed() || !sr_engine_terrain_trial_allowed()) bad = 1;
    sr_defaults_mode = 1;
    if (sr_engine_ice_allowed() || sr_engine_terrain_trial_allowed() || sr_terrain_setting(1)) bad = 1;
    sr_defaults_mode = 0;
    InterlockedExchange(&g_ice_peer_seen, 1);
    if (sr_engine_local_trial_allowed()) bad = 1;
    bad |= test_terrain_gate();
    InterlockedExchange(&g_ice_peer_seen, 0);

    /* 2. Cross-module cooperation: SR_Tweaks sees 240Hz soft_eff JMP (0xE9) */
    if (twk_test_is_240hz_active() != 1) {
        printf("[%s] twk_test_is_240hz_active() != 1 after serial commit\n", label);
        bad = 1;
    }

    /* 3. Strict engine zero address-range overlap (240Hz + SR_Tweaks + SR_Coop) */
    sr_engine_offline_collect_ranges(&eng, ranges, 256u, &eng_cnt);
    if (!sr_engine_check_no_overlap(ranges, eng_cnt, err, sizeof(err))) {
        printf("[%s] engine OVERLAP DETECTED: %s\n", label, err);
        bad = 1;
    }

    /* 4. Single-module A/B toggle (Ctrl+F10 -> 240Hz OFF, SR_Tweaks/SR_Coop stay ON) */
    if (!g_mod_hz240.on_toggle(&eng.host, &beep_hz) || beep_hz != 440u || twk_test_is_240hz_active() != 0 ||
        memcmp(base, orig_copy, img) == 0) {
        printf("[%s] 240Hz A/B toggle OFF check FAILED (beep=%u)\n", label, (unsigned int)beep_hz);
        bad = 1;
    }
    if (!g_mod_hz240.on_reload(&eng.host) || g_mod_hz240.is_active()) bad = 1;
    sr_engine_broadcast_states(&eng);
    {
        extern volatile uintptr_t g_ice_soil;
        if (g_ice_load || g_ice_soil) bad = 1;
    }
    if ((sr_coop_diag_get_mods_mask() & COOP_MOD_BIT_240HZ) || !(sr_coop_diag_get_mods_mask() & COOP_MOD_BIT_SR_TWEAKS))
        bad = 1;
    if (!g_mod_hz240.on_toggle(&eng.host, &beep_hz) || beep_hz != 880u || twk_test_is_240hz_active() != 1) {
        printf("[%s] 240Hz A/B toggle ON check FAILED\n", label);
        bad = 1;
    }

    if (!g_ice_load) bad = 1;
    /* Single-module A/B toggle (Ctrl+F11 -> SR_Tweaks OFF -> ON) */
    if (!g_mod_tweaks.on_toggle(&eng.host, &beep_hz) || beep_hz != 440u) {
        printf("[%s] SR_Tweaks A/B toggle OFF FAILED\n", label);
        bad = 1;
    }
    sr_engine_broadcast_states(&eng);
    if ((sr_coop_diag_get_mods_mask() & COOP_MOD_BIT_SR_TWEAKS) || !(sr_coop_diag_get_mods_mask() & COOP_MOD_BIT_240HZ))
        bad = 1;
    if (!g_mod_tweaks.on_toggle(&eng.host, &beep_hz) || beep_hz != 880u) {
        printf("[%s] SR_Tweaks A/B toggle ON FAILED\n", label);
        bad = 1;
    }

    /* Single-module A/B toggle (Ctrl+F8 -> SR_Coop OFF -> ON, CoopDiag kept alive when KeepOnToggle=1) */
    {
        static uint32_t coop_mesh[1200];
        void coop_test_mesh_unreg_peer(void *mesh, uint32_t peer_id);
        memset(coop_mesh, 0, sizeof(coop_mesh));
        coop_mesh[0x40u / 4u] = 2u;
        coop_mesh[0x68u / 4u] = 1u;
        coop_mesh[4568u / 4u] = 1u;
        coop_mesh[0xC40u / 4u] = 1u;
        InterlockedExchange(&g_ice_peer_seen, 1);
        sr_coop_diag_set_role_host(1);
        coop_test_terrain_sample(coop_mesh, 1);
        if (!sr_engine_ice_allowed() || !sr_engine_terrain_trial_allowed()) {
            printf("[%s] Co-op terrain role did not arm before A/B toggle\n", label);
            bad = 1;
        }
        coop_test_set_diag_keep_on_toggle(1);
        if (!g_mod_coop.on_toggle(&eng.host, &beep_hz) || beep_hz != 440u || coop_test_get_diag_applied() != 36u) {
            printf("[%s] SR_Coop A/B toggle OFF FAILED (diag_applied=%u)\n", label, coop_test_get_diag_applied());
            bad = 1;
        }
        if (sr_engine_local_trial_allowed() || sr_engine_ice_allowed()) bad = 1;
        if (!g_mod_coop.on_toggle(&eng.host, &beep_hz) || beep_hz != 880u || coop_test_get_diag_applied() != 36u) {
            printf("[%s] SR_Coop A/B toggle ON FAILED (diag_applied=%u)\n", label, coop_test_get_diag_applied());
            bad = 1;
        }
        if (!sr_engine_ice_allowed() || !sr_engine_terrain_trial_allowed()) {
            printf("[%s] Co-op terrain role lost after KeepOnToggle A/B resume\n", label);
            bad = 1;
        }
        /* Fast-const Co-op reload while in Co-op must preserve terrain role */
        coop_test_tweak_const(90);
        if (!g_mod_coop.on_reload(&eng.host) || coop_test_get_send_rate_hz() != 90 || !sr_engine_ice_allowed() ||
            !sr_engine_terrain_trial_allowed()) {
            printf("[%s] Co-op fast-const reload lost terrain role\n", label);
            bad = 1;
        }
        /* Leaving Co-op completely (0 peers, 0 active) must recover local single-player terrain assists */
        coop_mesh[4568u / 4u] = 0u;
        coop_mesh[0xC40u / 4u] = 0u;
        coop_test_mesh_unreg_peer(coop_mesh, 1u);
        if (!sr_engine_local_trial_allowed() || !sr_engine_ice_allowed() || !sr_engine_terrain_trial_allowed()) {
            printf("[%s] Co-op leave did not recover single-player terrain gate\n", label);
            bad = 1;
        }
    }

    /* 5. Ctrl+F9 serial reload: fast const update -> topology repatch -> restore */
    hz_test_tweak_const(2.0f);
    twk_test_tweak_const(0.50f);
    coop_test_tweak_const(90);
    if (!g_mod_hz240.on_reload(&eng.host) || !g_mod_tweaks.on_reload(&eng.host) || !g_mod_coop.on_reload(&eng.host) ||
        fabsf(hz_test_get_water_vec0() - 30.0f) > 1e-3f || fabsf(twk_test_get_fuel_hud() - 30.0f) > 1e-2f ||
        coop_test_get_send_rate_hz() != 90) {
        printf("[%s] Ctrl+F9 fast-consts reload FAILED (water=%.2f fuel=%.2f coop_hz=%d)\n", label,
               hz_test_get_water_vec0(), twk_test_get_fuel_hud(), coop_test_get_send_rate_hz());
        bad = 1;
    }

    hz_test_toggle_topology_group(0);
    twk_test_toggle_topology_group(0);
    coop_test_toggle_topology_group(0);
    if (!g_mod_hz240.on_reload(&eng.host) || !g_mod_tweaks.on_reload(&eng.host) || !g_mod_coop.on_reload(&eng.host)) {
        printf("[%s] Ctrl+F9 topology-off repatch FAILED\n", label);
        bad = 1;
    }
    hz_test_toggle_topology_group(1);
    twk_test_toggle_topology_group(1);
    coop_test_toggle_topology_group(1);
    if (!g_mod_hz240.on_reload(&eng.host) || !g_mod_tweaks.on_reload(&eng.host) || !g_mod_coop.on_reload(&eng.host)) {
        printf("[%s] Ctrl+F9 topology-restore repatch FAILED\n", label);
        bad = 1;
    }

    /* 6. Shutdown & byte-exact rollback audit */
    if (conflict)
        bad |= test_shutdown_conflict(&eng);
    else
        sr_engine_offline_shutdown(&eng);
    if (memcmp(base, orig_copy, img) != 0) {
        printf("[%s] shutdown rollback did NOT restore exact original image bytes\n", label);
        bad = 1;
    }

    printf("[%s] ranges=%u -> %s\n", label, eng_cnt, bad ? "FAIL" : "PASS");

    free(orig_copy);
    VirtualFree(base, 0, MEM_RELEASE);
    return bad;
}

static int test_patched_sim_isolation(const char *path)
{
    unsigned int img = 0;
    unsigned char *base = map_exe(path, &img);
    unsigned char *orig_copy = NULL;
    const SrModule *mods[3] = { &g_mod_hz240, &g_mod_tweaks, &g_mod_coop };
    SrEngineState eng;
    char err[256] = "";
    int bad = 0;

    if (!base) return 1;
    orig_copy = (unsigned char *)malloc(img);
    if (!orig_copy) {
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    memcpy(orig_copy, base, img);

    if (!sr_engine_offline_start(&eng, base, img, mods, 3u, err, sizeof(err))) {
        printf("[patched_sim] sr_engine_offline_start FAILED: %s\n", err);
        free(orig_copy);
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    if (eng.mod_status[0] != SR_MOD_ERR || eng.mod_status[1] != SR_MOD_OK || !eng.mod_committed[1] ||
        eng.mod_status[2] != SR_MOD_OK || !eng.mod_committed[2]) {
        printf("[patched_sim] expected 240Hz=ERR(%d) and SR_Tweaks=OK(%d/%d) SR_Coop=OK(%d/%d)\n", eng.mod_status[0],
               eng.mod_status[1], eng.mod_committed[1], eng.mod_status[2], eng.mod_committed[2]);
        bad = 1;
    }
    sr_engine_offline_shutdown(&eng);
    if (memcmp(base, orig_copy, img) != 0) {
        printf("[patched_sim] shutdown rollback FAILED\n");
        bad = 1;
    }
    printf("[patched_sim] module skip isolation -> %s\n", bad ? "FAIL" : "PASS");
    free(orig_copy);
    VirtualFree(base, 0, MEM_RELEASE);
    return bad;
}

static void rm_tree_recursive_w(const WCHAR *path)
{
    WCHAR pat[MAX_PATH + 64];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;
    _snwprintf(pat, sizeof(pat) / sizeof(pat[0]) - 1, L"%ls\\*", path);
    pat[sizeof(pat) / sizeof(pat[0]) - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            WCHAR sub[MAX_PATH + 64];
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            _snwprintf(sub, sizeof(sub) / sizeof(sub[0]) - 1, L"%ls\\%ls", path, fd.cFileName);
            sub[sizeof(sub) / sizeof(sub[0]) - 1] = 0;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                rm_tree_recursive_w(sub);
            } else {
                SetFileAttributesW(sub, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(sub);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(path);
}

static int file_contains_ascii_w(const WCHAR *path, const char *needle)
{
    FILE *f = _wfopen(path, L"rb");
    char buf[8192];
    size_t n;
    if (!f) return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    return strstr(buf, needle) != NULL;
}

static int test_boot_wait_pattern(const char *path, const char *label)
{
    unsigned int img = 0;
    unsigned char *base = map_exe(path, &img);
    unsigned char *text = NULL;
    SIZE_T tlen = 0;
    Pat pat;
    unsigned char *hit = NULL;
    int cnt = 0;
    int bad = 0;

    if (!base) return 1;
    if (!pat_parse(sr_engine_boot_wait_pattern(), &pat) || !text_range(base, &text, &tlen)) {
        printf("[%s] boot_wait_pattern parse/text_range FAILED\n", label);
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    cnt = pat_find(&pat, text, tlen, &hit);
    if (cnt != 1 || !hit) {
        printf("[%s] boot_wait_pattern matched %d times (expected 1!)\n", label, cnt);
        bad = 1;
    } else {
        printf("[%s] boot_wait_pattern matched once @ RVA 0x%08X -> PASS\n", label, (unsigned int)(hit - base));
    }
    VirtualFree(base, 0, MEM_RELEASE);
    return bad;
}

static int test_async_log_and_rotation(void)
{
    const WCHAR *root = L"build\\tmp\\test_sr_logs_ut";
    WCHAR p_boot[MAX_PATH], p_hz[MAX_PATH], p_twk[MAX_PATH], p_tr[MAX_PATH], p_coop[MAX_PATH], p_prev[MAX_PATH],
        p_prev_coop[MAX_PATH];
    int bad = 0;

    rm_tree_recursive_w(root);
    CreateDirectoryW(L"build\\tmp", NULL);
    CreateDirectoryW(root, NULL);

    if (!sr_log_init(root)) {
        printf("[unit] sr_log_init #1 FAILED\n");
        rm_tree_recursive_w(root);
        return 1;
    }
    sr_log_push_ts(SR_LOG_CH_BOOT, 0, "boot_session_1");
    sr_log_push_ts(SR_LOG_CH_HZ240, 0, "hz240_line_1");
    sr_log_push_ts(SR_LOG_CH_TWEAKS, 0, "tweaks_line_1");
    sr_log_push_ts(SR_LOG_CH_TRACE, 1, "[TRACE] trace_line_1");
    sr_log_push_ts(SR_LOG_CH_COOP, 0, "coop_line_1");
    sr_log_drain();
    sr_log_shutdown();

    _snwprintf(p_boot, MAX_PATH, L"%ls\\SR_Logs\\latest\\boot.log", root);
    _snwprintf(p_hz, MAX_PATH, L"%ls\\SR_Logs\\latest\\240hz.log", root);
    _snwprintf(p_twk, MAX_PATH, L"%ls\\SR_Logs\\latest\\tweaks.log", root);
    _snwprintf(p_tr, MAX_PATH, L"%ls\\SR_Logs\\latest\\trace.log", root);
    _snwprintf(p_coop, MAX_PATH, L"%ls\\SR_Logs\\latest\\coop.log", root);
    _snwprintf(p_prev, MAX_PATH, L"%ls\\SR_Logs\\prev\\boot.log", root);
    _snwprintf(p_prev_coop, MAX_PATH, L"%ls\\SR_Logs\\prev\\coop.log", root);

    if (!file_contains_ascii_w(p_boot, "boot_session_1") || !file_contains_ascii_w(p_hz, "hz240_line_1") ||
        !file_contains_ascii_w(p_twk, "tweaks_line_1") || !file_contains_ascii_w(p_tr, "trace_line_1") ||
        !file_contains_ascii_w(p_coop, "coop_line_1")) {
        printf("[unit] sr_log multi-channel separation check FAILED\n");
        bad = 1;
    }

    if (!sr_log_init(root)) {
        printf("[unit] sr_log_init #2 (rotation) FAILED\n");
        bad = 1;
    } else {
        sr_log_push_ts(SR_LOG_CH_BOOT, 0, "boot_session_2");
        sr_log_push_ts(SR_LOG_CH_COOP, 0, "coop_line_2");
        sr_log_shutdown();
        if (!file_contains_ascii_w(p_prev, "boot_session_1") || !file_contains_ascii_w(p_prev_coop, "coop_line_1") ||
            !file_contains_ascii_w(p_boot, "boot_session_2") || !file_contains_ascii_w(p_coop, "coop_line_2") ||
            file_contains_ascii_w(p_boot, "boot_session_1")) {
            printf("[unit] sr_log latest->prev rotation FAILED\n");
            bad = 1;
        }
    }

    /* Sessions 3..9: verify history/ retention capped at SR_LOG_MAX_HISTORY (6) */
    {
        unsigned int sess;
        for (sess = 3u; sess <= 9u; sess++) {
            char msg[64];
            if (!sr_log_init(root)) {
                printf("[unit] sr_log_init #%u FAILED\n", sess);
                bad = 1;
                break;
            }
            _snprintf(msg, sizeof(msg), "boot_session_%u", sess);
            sr_log_push_ts(SR_LOG_CH_BOOT, 0, msg);
            sr_log_shutdown();
        }
        if (!file_contains_ascii_w(p_boot, "boot_session_9") || !file_contains_ascii_w(p_prev, "boot_session_8")) {
            printf("[unit] sr_log session 8/9 rotation FAILED\n");
            bad = 1;
        } else {
            WCHAR hist_pat[MAX_PATH];
            WIN32_FIND_DATAW fd;
            HANDLE h;
            WCHAR oldest[MAX_PATH] = { 0 }, unknown[MAX_PATH] = { 0 }, newest[MAX_PATH] = { 0 };
            unsigned int hcnt = 0u, found_s1 = 0u, found_s2 = 0u, found_s7 = 0u;
            _snwprintf(hist_pat, MAX_PATH, L"%ls\\SR_Logs\\history\\*", root);
            h = FindFirstFileW(hist_pat, &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    WCHAR hb[MAX_PATH];
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                    if ((fd.cFileName[0] == L'.' && fd.cFileName[1] == 0) ||
                        (fd.cFileName[0] == L'.' && fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)) {
                        continue;
                    }
                    hcnt++;
                    _snwprintf(hb, MAX_PATH, L"%ls\\SR_Logs\\history\\%ls\\boot.log", root, fd.cFileName);
                    if (file_contains_ascii_w(hb, "boot_session_1")) found_s1++;
                    if (file_contains_ascii_w(hb, "boot_session_2")) {
                        found_s2++;
                        wcscpy(oldest, hb);
                        _snwprintf(unknown, MAX_PATH, L"%ls\\SR_Logs\\history\\%ls\\private.txt", root, fd.cFileName);
                    }
                    if (file_contains_ascii_w(hb, "boot_session_7")) {
                        found_s7++;
                        wcscpy(newest, hb);
                    }
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            if (hcnt != SR_LOG_MAX_HISTORY || found_s1 != 0u || found_s2 != 1u || found_s7 != 1u) {
                printf("[unit] sr_log history prune check FAILED (hcnt=%u s1=%u s2=%u s7=%u)\n", hcnt, found_s1,
                       found_s2, found_s7);
                bad = 1;
            } else {
                WCHAR logs[MAX_PATH];
                _snwprintf(logs, MAX_PATH, L"%ls\\SR_Logs", root);
                HANDLE extra = CreateFileW(unknown, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
                if (extra == INVALID_HANDLE_VALUE)
                    bad = 1;
                else {
                    CloseHandle(extra);
                    if (sr_history_trim(logs, 1, 0, SR_LOG_MAX_HISTORY) ||
                        GetFileAttributesW(unknown) == INVALID_FILE_ATTRIBUTES ||
                        !file_contains_ascii_w(oldest, "boot_session_2") ||
                        GetFileAttributesW(newest) != INVALID_FILE_ATTRIBUTES)
                        bad = 1;
                    if (!DeleteFileW(unknown)) bad = 1;
                    if (!CreateHardLinkW(unknown, oldest, NULL))
                        bad = 1;
                    else {
                        if (sr_history_trim(logs, 1, 0, SR_LOG_MAX_HISTORY) ||
                            !file_contains_ascii_w(oldest, "boot_session_2"))
                            bad = 1;
                        if (!DeleteFileW(unknown)) bad = 1;
                    }
                    /* Protected prev exceeds one byte even after retiring all eligible archives. */
                    if (sr_history_trim(logs, 1, 0, SR_LOG_MAX_HISTORY) ||
                        GetFileAttributesW(oldest) != INVALID_FILE_ATTRIBUTES ||
                        !file_contains_ascii_w(p_prev, "boot_session_8") ||
                        !file_contains_ascii_w(p_boot, "boot_session_9"))
                        bad = 1;
                }
            }
        }
    }

    rm_tree_recursive_w(root);
    printf("[unit] test_async_log_and_rotation: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static SrBbInput make_norm_bb(ULONGLONG now_ms, uintptr_t truck, float dt)
{
    SrBbInput in;
    memset(&in, 0, sizeof(in));
    in.now_ms = now_ms;
    in.truck = truck;
    in.linvel[0] = 10.0f;
    in.spd_3d = 10.0f;
    in.dt = dt;
    in.throttle = 0.5f;
    in.gear = 3;
    return in;
}

#include "tests/log_limit_ut.inc"
#include "tests/blackbox_capture_ut.inc"
#include "tests/blackbox_impact_ut.inc"
#include "tests/blackbox_rotation_ut.inc"
#include "tests/offroad_prof_ut.inc"
#include "tests/ride_response_ut.inc"
#include "tests/ride_diagnostics_ut.inc"
#include "tests/terrain_carry_ut.inc"

static int test_blackbox_and_anomaly_watchdog(void)
{
    const WCHAR *log_root = L"build\\tmp\\test_sr_bb_log_ut";
    const WCHAR *anom_dir = L"build\\tmp\\test_sr_bb_ut";
    WCHAR out_path[MAX_PATH] = L"";
    unsigned int i, mask;
    int bad = 0;

    rm_tree_recursive_w(log_root);
    rm_tree_recursive_w(anom_dir);
    CreateDirectoryW(L"build\\tmp", NULL);
    CreateDirectoryW(log_root, NULL);
    sr_log_init(log_root);
    sr_bb_reset();

    /* 1. Normal samples produce 0 triggers */
    for (i = 0u; i < 20u; i++) {
        SrBbInput in = make_norm_bb(1000ULL + (ULONGLONG)i * 100ULL, 0x1000ULL, 1.0f / 240.0f);
        if (sr_bb_record_and_check(&in) != SR_ANOM_NONE) {
            printf("[unit] blackbox false trigger on normal sample %u\n", i);
            bad = 1;
        }
    }

    /* 2. Launch spike triggers SR_ANOM_LAUNCH_SPIKE and captures +5s post window */
    {
        SrBbInput spike = make_norm_bb(3100ULL, 0x1000ULL, 1.0f / 240.0f);
        spike.linvel[1] = 11.5f;
        spike.spd_3d = 15.2f;
        mask = sr_bb_record_and_check(&spike);
        if ((mask & SR_ANOM_LAUNCH_SPIKE) == 0u) {
            printf("[unit] blackbox missed LAUNCH_SPIKE (mask=0x%X)\n", mask);
            bad = 1;
        }
    }
    if (sr_bb_poll_export(anom_dir, 4000ULL, out_path, MAX_PATH) != 0) {
        printf("[unit] blackbox exported too early before +5s window\n");
        bad = 1;
    }
    {
        SrBbInput post = make_norm_bb(8200ULL, 0x1000ULL, 1.0f / 240.0f);
        sr_bb_record_and_check(&post);
        if (!sr_bb_poll_export(anom_dir, 8200ULL, out_path, MAX_PATH) ||
            !file_contains_ascii_w(out_path, "exported_at=") || !file_contains_ascii_w(out_path, ">>> TRIGGER <<<") ||
            !file_contains_ascii_w(out_path, "LAUNCH_SPIKE")) {
            printf("[unit] blackbox +5s post-trigger export FAILED\n");
            bad = 1;
        } else {
            WCHAR boot_p[MAX_PATH];
            const WCHAR *bname = out_path;
            const WCHAR *scan = out_path;
            char needle[160];
            char fname_u8[128];
            while (*scan) {
                if (*scan == L'\\' || *scan == L'/') bname = scan + 1;
                scan++;
            }
            fname_u8[0] = 0;
            WideCharToMultiByte(CP_UTF8, 0, bname, -1, fname_u8, (int)sizeof(fname_u8), NULL, NULL);
            _snprintf(needle, sizeof(needle), "snapshot saved -> anomalies\\%s", fname_u8);
            sr_log_drain();
            sr_log_flush_buffers();
            _snwprintf(boot_p, MAX_PATH, L"%ls\\SR_Logs\\latest\\boot.log", log_root);
            if (!fname_u8[0] || !file_contains_ascii_w(boot_p, needle)) {
                printf("[unit] blackbox exact filename in boot.log FAILED (%s)\n", needle);
                bad = 1;
            }
        }
    }

    /* 3. Verify remaining 5 detectors */
    {
        SrBbInput in_nan = make_norm_bb(9000ULL, 0x2000ULL, 1.0f / 240.0f);
        SrBbInput in_spin = make_norm_bb(9200ULL, 0x2000ULL, 1.0f / 240.0f);
        SrBbInput in_susp = make_norm_bb(9400ULL, 0x2000ULL, 1.0f / 240.0f);
        SrBbInput in_dt = make_norm_bb(9600ULL, 0x2000ULL, 0.25f);
        in_nan.pos[0] = NAN;
        if ((sr_bb_record_and_check(&in_nan) & SR_ANOM_NAN_INF) == 0u) bad = 1;
        SrBbInput fast = make_norm_bb(9100ULL, 0x2700ULL, 1.f / 240);
        fast.spd_3d = 0.f;
        fast.linvel[0] = 100.f;
        if (!(sr_bb_record_and_check(&fast) & SR_ANOM_LAUNCH_SPIKE)) bad = 1;
        fast.invalid_body = 1;
        if (!(sr_bb_record_and_check(&fast) & SR_ANOM_NAN_INF)) bad = 1;
        in_spin.angvel[2] = 12.0f;
        if ((sr_bb_record_and_check(&in_spin) & SR_ANOM_SPIN_SPIKE) == 0u) bad = 1;
        in_susp.susp_hit = 1;
        in_susp.susp_k = 9.5f;
        in_susp.susp_d = 1.0f;
        if ((sr_bb_record_and_check(&in_susp) & SR_ANOM_SUSP_SATURATE) == 0u) bad = 1;
        if ((sr_bb_record_and_check(&in_dt) & SR_ANOM_DT_ANOMALY) == 0u) bad = 1;

        /* Parked truck (spd=0.02, vy=0.01) with >=20 impact_damp hits must NOT false-trigger SUSP_SATURATE;
           moving truck (spd=5.0) with >=20 hits in 1s MUST trigger SUSP_SATURATE */
        {
            SrBbInput p0 = make_norm_bb(20000ULL, 0x4000ULL, 1.0f / 240.0f);
            SrBbInput p1 = make_norm_bb(20500ULL, 0x4000ULL, 1.0f / 240.0f);
            SrBbInput m0 = make_norm_bb(21000ULL, 0x4000ULL, 1.0f / 240.0f);
            SrBbInput m1 = make_norm_bb(21500ULL, 0x4000ULL, 1.0f / 240.0f);
            p0.spd_3d = 0.02f;
            p0.linvel[1] = 0.01f;
            p0.impact_damp_hits = 10u;
            p1.spd_3d = 0.02f;
            p1.linvel[1] = 0.01f;
            p1.impact_damp_hits = 45u;
            m0.spd_3d = 5.0f;
            m0.impact_damp_hits = 45u;
            m1.spd_3d = 5.0f;
            m1.impact_damp_hits = 70u;
            if ((sr_bb_record_and_check(&p0) & SR_ANOM_SUSP_SATURATE) != 0u ||
                (sr_bb_record_and_check(&p1) & SR_ANOM_SUSP_SATURATE) != 0u) {
                printf("[unit] blackbox parked truck false-triggered SUSP_SATURATE\n");
                bad = 1;
            }
            (void)sr_bb_record_and_check(&m0);
            if ((sr_bb_record_and_check(&m1) & SR_ANOM_SUSP_SATURATE) == 0u) {
                printf("[unit] blackbox moving truck missed SUSP_SATURATE burst\n");
                bad = 1;
            }
        }

        for (int dir = -1; dir <= 1; dir += 2) {
            for (i = 0u; i < 9u; i++) {
                SrBbInput mono = make_norm_bb(10000ULL + i * 200ULL, dir > 0 ? 0x3200ULL : 0x3100ULL, 1.f / 240);
                mono.gear = dir > 0 ? (int)i + 1 : 9 - (int)i;
                if (sr_bb_record_and_check(&mono) & SR_ANOM_GEAR_HUNT) bad = 1;
            }
        }
        /* Gear hunt: >= 6 shifts inside 3s on separate truck */
        {
            unsigned int hunt_seen = 0u;
            for (i = 0u; i < 7u; i++) {
                SrBbInput in_g = make_norm_bb(10000ULL + (ULONGLONG)i * 200ULL, 0x3000ULL, 1.0f / 240.0f);
                in_g.gear = (int32_t)((i & 1u) ? 2 : 3);
                hunt_seen |= sr_bb_record_and_check(&in_g);
            }
            if ((hunt_seen & SR_ANOM_GEAR_HUNT) == 0u) {
                printf("[unit] blackbox missed GEAR_HUNT\n");
                bad = 1;
            }
        }
    }

    /* 4. Manual Ctrl+F12 snapshot export */
    sr_bb_request_manual_export();
    if (!sr_bb_poll_export(anom_dir, 12000ULL, out_path, MAX_PATH) || !file_contains_ascii_w(out_path, "Ctrl+F12")) {
        printf("[unit] blackbox manual Ctrl+F12 export FAILED\n");
        bad = 1;
    }

    sr_bb_reset();
    sr_bb_configure(0, 1, 6);
    SrBbInput disabled = make_norm_bb(10000, 0x1000, .01f);
    disabled.linvel[1] = 11.5f;
    disabled.spd_3d = 15.2f;
    if (!(sr_bb_record_and_check(&disabled) & SR_ANOM_LAUNCH_SPIKE) || watch_export_at(anom_dir, 16000, 0)) bad = 1;
    sr_bb_request_manual_export();
    bad |= watch_export_at(anom_dir, 17000, 1);
    sr_bb_request_manual_export();
    bad |= watch_export_at(anom_dir, 18000, 0);
    sr_bb_reset();
    sr_bb_configure(2, 0, 12);
    for (unsigned step = 0; step < 4; step++) {
        SrBbInput spike = make_norm_bb(20000 + step * 7000, 0x4000 + step, .01f);
        spike.linvel[1] = 11.5f;
        spike.spd_3d = 15.2f;
        sr_bb_record_and_check(&spike);
        bad |= watch_export_at(anom_dir, 25001 + step * 7000, step == 0 || step == 2);
    }
    sr_bb_request_manual_export();
    bad |= watch_export_at(anom_dir, 60000, 0);
    sr_bb_reset();
    bad |= test_sustained_capture(anom_dir);
    bad |= test_impact_watch(anom_dir);
    bad |= test_watch_rotation(anom_dir);
    sr_log_shutdown();
    rm_tree_recursive_w(log_root);
    rm_tree_recursive_w(anom_dir);
    sr_bb_reset();
    printf("[unit] test_blackbox_and_anomaly_watchdog: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static void dummy_crash_dumper_a(HANDLE h)
{
    DWORD wr = 0;
    static const char msg[] = "dumper_a_payload\r\n";
    WriteFile(h, msg, (DWORD)(sizeof(msg) - 1u), &wr, NULL);
}

static void dummy_crash_dumper_b(HANDLE h)
{
    DWORD wr = 0;
    static const char msg[] = "dumper_b_payload\r\n";
    WriteFile(h, msg, (DWORD)(sizeof(msg) - 1u), &wr, NULL);
}

static int test_crash_dumper_registry(void)
{
    int bad = 0;
    if (!sr_log_register_crash_dumper("UT_A", dummy_crash_dumper_a) ||
        !sr_log_register_crash_dumper("UT_B", dummy_crash_dumper_b) ||
        !sr_log_register_crash_dumper("UT_A", dummy_crash_dumper_a)) {
        printf("[unit] sr_log_register_crash_dumper failed\n");
        bad = 1;
    }
    sr_log_unregister_crash_dumper("UT_A");
    sr_log_unregister_crash_dumper("UT_B");
    if (!sr_log_is_fatal_veh_code(EXCEPTION_ACCESS_VIOLATION) ||
        !sr_log_is_fatal_veh_code(EXCEPTION_ILLEGAL_INSTRUCTION) ||
        !sr_log_is_fatal_veh_code(EXCEPTION_STACK_OVERFLOW) || sr_log_is_fatal_veh_code(0xE06D7363u) ||
        sr_log_is_fatal_veh_code(0x406D1388u) || sr_log_is_fatal_veh_code(STATUS_GUARD_PAGE_VIOLATION) ||
        sr_log_is_fatal_veh_code(EXCEPTION_BREAKPOINT)) {
        printf("[unit] sr_log_is_fatal_veh_code filter check FAILED\n");
        bad = 1;
    }
    sr_log_install_crash_handler(dummy_crash_dumper_a);
    sr_log_rearm_crash_handler();
    sr_log_remove_crash_handler();
    {
        char cbuf[64];
        if (!sr_log_register_cave_range("UT_CAVE", (uintptr_t)0x12340000ULL, 0x2000u) ||
            !sr_log_format_cave_addr((uintptr_t)0x12340123ULL, cbuf, (unsigned int)sizeof(cbuf)) ||
            strcmp(cbuf, "UT_CAVE+0x00000123") != 0 ||
            sr_log_format_cave_addr((uintptr_t)0x12342000ULL, cbuf, (unsigned int)sizeof(cbuf)) != 0) {
            printf("[unit] sr_log_register_cave_range / format FAILED\n");
            bad = 1;
        }
        sr_log_unregister_cave_range("UT_CAVE");
        if (sr_log_format_cave_addr((uintptr_t)0x12340123ULL, cbuf, (unsigned int)sizeof(cbuf)) != 0) {
            printf("[unit] sr_log_unregister_cave_range FAILED\n");
            bad = 1;
        }
    }
    {
        CONTEXT ctx;
        char bt[1024];
        memset(&ctx, 0, sizeof(ctx));
        memset(bt, 0, sizeof(bt));
        RtlCaptureContext(&ctx);
        if (sr_log_format_backtrace_ctx(&ctx, bt, (unsigned int)sizeof(bt), 8u) == 0u || !strstr(bt, "#00") ||
            !strstr(bt, "+0x")) {
            printf("[unit] sr_log_format_backtrace_ctx check FAILED:\n%s\n", bt);
            bad = 1;
        }
    }
    printf("[unit] test_crash_dumper_registry: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

typedef struct {
    volatile LONG stop;
    SrIpcServer srv;
    int calls[5];
} TestIpcServerState;

static unsigned test_ipc_handler(void *ctx, int cmd, uint32_t seq, char *out, unsigned cap)
{
    TestIpcServerState *st = (TestIpcServerState *)ctx;
    if (cmd >= 1 && cmd <= 4) st->calls[cmd]++;
    const char *name = cmd == SR_IPC_CMD_STATUS        ? "status"
                       : cmd == SR_IPC_CMD_RELOAD      ? "reload"
                       : cmd == SR_IPC_CMD_CAPTURE     ? "capture"
                       : cmd == SR_IPC_CMD_RESCUE_SYNC ? "rescue_sync"
                                                       : "unknown";
    int n = snprintf(out, cap, "{\"v\":1,\"ok\":true,\"cmd\":\"%s\",\"seq\":%u}\n", name, (unsigned)seq);
    return (n > 0 && (unsigned)n < cap) ? (unsigned)n : 0u;
}

static DWORD WINAPI test_ipc_server_thread(LPVOID param)
{
    TestIpcServerState *st = (TestIpcServerState *)param;
    while (__atomic_load_n(&st->stop, __ATOMIC_ACQUIRE) == 0) {
        HANDLE h = sr_ipc_wait_handle(&st->srv);
        if (h) WaitForSingleObject(h, 20u);
        sr_ipc_poll(&st->srv, test_ipc_handler, st);
    }
    return 0;
}

static int test_ipc_roundtrip(const char *pipe_name, const char *req, char *resp, unsigned cap)
{
    HANDLE h = CreateFileA(pipe_name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        if (!WaitNamedPipeA(pipe_name, 1000u)) return 0;
        h = CreateFileA(pipe_name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) return 0;
    }
    DWORD req_len = (DWORD)strlen(req), wr = 0, rd = 0;
    int ok = WriteFile(h, req, req_len, &wr, NULL) && wr == req_len;
    unsigned total = 0u;
    while (ok && total + 1u < cap) {
        if (!ReadFile(h, resp + total, cap - 1u - total, &rd, NULL) || rd == 0u) break;
        total += rd;
        if (memchr(resp, '\n', total)) break;
    }
    resp[total] = 0;
    CloseHandle(h);
    return ok && total > 0u;
}

static int test_ipc_named_pipe(void)
{
    char pipe_name[96];
    SrIpcServer dup = { 0 };
    TestIpcServerState st;
    int bad = 0;
    memset(&st, 0, sizeof(st));
    sr_ipc_pipe_name(GetCurrentProcessId(), pipe_name, sizeof(pipe_name));

    if (!sr_ipc_open(&st.srv, NULL)) {
        printf("[unit] test_ipc_named_pipe: sr_ipc_open FAILED\n");
        return 1;
    }
    if (sr_ipc_open(&dup, NULL)) {
        printf("[unit] test_ipc_named_pipe: duplicate pipe unexpectedly succeeded\n");
        sr_ipc_close(&dup);
        bad = 1;
    }

    HANDLE th = CreateThread(NULL, 0, test_ipc_server_thread, &st, 0, NULL);
    if (!th) {
        sr_ipc_close(&st.srv);
        return 1;
    }

    char resp[512];
    if (!test_ipc_roundtrip(pipe_name, "{\"cmd\":\"status\"}\n", resp, sizeof(resp)) || !strstr(resp, "\"ok\":true") ||
        !strstr(resp, "\"cmd\":\"status\"")) {
        printf("[unit] test_ipc_named_pipe: status failed (%s)\n", resp);
        bad = 1;
    }
    if (!test_ipc_roundtrip(pipe_name, "{\"cmd\":\"reload\"}\n", resp, sizeof(resp)) ||
        !strstr(resp, "\"cmd\":\"reload\"")) {
        printf("[unit] test_ipc_named_pipe: reload failed (%s)\n", resp);
        bad = 1;
    }
    if (!test_ipc_roundtrip(pipe_name, "{\"cmd\":\"capture\"}\n", resp, sizeof(resp)) ||
        !strstr(resp, "\"cmd\":\"capture\"")) {
        printf("[unit] test_ipc_named_pipe: capture failed (%s)\n", resp);
        bad = 1;
    }
    if (!test_ipc_roundtrip(pipe_name, "{\"cmd\":\"rescue_sync\"}\n", resp, sizeof(resp)) ||
        !strstr(resp, "\"cmd\":\"rescue_sync\"")) {
        printf("[unit] test_ipc_named_pipe: rescue_sync failed (%s)\n", resp);
        bad = 1;
    }
    if (!test_ipc_roundtrip(pipe_name, "{\"cmd\":\"evil_exec\"}\n", resp, sizeof(resp)) ||
        !strstr(resp, "\"ok\":false") || !strstr(resp, "bad_request")) {
        printf("[unit] test_ipc_named_pipe: bad_request defense failed (%s)\n", resp);
        bad = 1;
    }
    /* Silent client connect-and-hold must time out cleanly without stalling subsequent clients. */
    {
        HANDLE silent = CreateFileA(pipe_name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (silent != INVALID_HANDLE_VALUE) {
            Sleep(320u);
            CloseHandle(silent);
        }
        if (!test_ipc_roundtrip(pipe_name, "{\"cmd\":\"status\"}\n", resp, sizeof(resp)) ||
            !strstr(resp, "\"ok\":true")) {
            printf("[unit] test_ipc_named_pipe: recovery after silent client failed (%s)\n", resp);
            bad = 1;
        }
    }

    __atomic_store_n(&st.stop, 1, __ATOMIC_RELEASE);
    WaitForSingleObject(th, 2000u);
    CloseHandle(th);
    sr_ipc_close(&st.srv);

    if (st.calls[SR_IPC_CMD_STATUS] != 2 || st.calls[SR_IPC_CMD_RELOAD] != 1 || st.calls[SR_IPC_CMD_CAPTURE] != 1 ||
        st.calls[SR_IPC_CMD_RESCUE_SYNC] != 1) {
        printf("[unit] test_ipc_named_pipe: call counts mismatch (%d,%d,%d,%d)\n", st.calls[1], st.calls[2],
               st.calls[3], st.calls[4]);
        bad = 1;
    }

    printf("[unit] test_ipc_named_pipe: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_conflicts_essential_events(void)
{
    const WCHAR *log_root = L"build\\tmp\\test_sr_conflicts_ut";
    WCHAR conflict_path[MAX_PATH];
    int bad = 0;

    rm_tree_recursive_w(log_root);
    CreateDirectoryW(L"build\\tmp", NULL);
    CreateDirectoryW(log_root, NULL);
    if (!sr_log_init(log_root)) {
        printf("[unit] test_conflicts_essential_events: sr_log_init FAILED\n");
        return 1;
    }
    sr_log_set_limit(SR_LOG_CH_CONFLICT, 8u);
    sr_conflicts_start(log_root);
    sr_log_drain();
    for (unsigned int i = 0u; i < 2100u; ++i) {
        sr_conflicts_event("disk_seen", "noise.asi", i);
        if ((i & 127u) == 127u) sr_log_drain();
    }
    sr_log_drain();
    sr_conflicts_event("policy", "cautious", 0u);
    sr_conflicts_event("settings", "0123456789abcdef0123456789abcdef", 36u);
    sr_conflicts_event("ui_reload", "ok", 3u);
    sr_conflicts_poll(GetTickCount64() + 120000ULL);
    sr_conflicts_event("end", "watchdog_stop", 0u);
    sr_log_flush_buffers();
    sr_log_shutdown();

    _snwprintf(conflict_path, MAX_PATH, L"%ls\\SR_Logs\\latest\\plugin_conflicts.jsonl", log_root);
    {
        FILE *cf = _wfopen(conflict_path, L"rb");
        if (!cf) {
            printf("[unit] test_conflicts_essential_events: failed to open plugin_conflicts.jsonl\n");
            bad = 1;
        } else {
            char line[1024];
            unsigned int line_no = 0u, observed_cnt = 0u;
            int has_policy = 0, has_settings = 0, has_reload = 0, has_post_observed = 0, has_zero_tick = 0;
            while (fgets(line, (int)sizeof(line), cf)) {
                line_no++;
                if (strstr(line, "\"event\":\"policy\",\"detail\":\"cautious\"") && line_no > 2048u) has_policy = 1;
                if (strstr(line, "\"event\":\"settings\",\"detail\":\"0123456789abcdef0123456789abcdef\"") &&
                    line_no > 2048u)
                    has_settings = 1;
                if (strstr(line, "\"event\":\"ui_reload\",\"detail\":\"ok\",\"value\":3") && line_no > 2048u)
                    has_reload = 1;
                if (strstr(line, "\"event\":\"observed\",\"detail\":\"disk_and_process\"")) {
                    observed_cnt++;
                    if (line_no > 2048u) has_post_observed = 1;
                    if (strstr(line, "\"last_ok_ms\":0")) has_zero_tick = 1;
                }
            }
            fclose(cf);
            if (!has_policy || !has_settings || !has_reload || observed_cnt < 2u || !has_post_observed ||
                has_zero_tick) {
                printf("[unit] test_conflicts_essential_events: lines=%u policy=%d settings=%d reload=%d "
                       "observed=%u post_obs=%d zero_tick=%d\n",
                       line_no, has_policy, has_settings, has_reload, observed_cnt, has_post_observed, has_zero_tick);
                bad = 1;
            }
        }
    }
    rm_tree_recursive_w(log_root);
    printf("[unit] test_conflicts_essential_events: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

#include "tests/engine_location_ut.inc"
#include "tests/runtime_layout_ut.inc"

int main(int argc, char **argv)
{
    int bad = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 3 && strcmp(argv[1], "--exe") == 0) {
        bad |= test_boot_wait_pattern(argv[2], "target_exe");
        bad |= test_pristine_image(argv[2], "target_exe", 0);
        printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
        return bad ? 1 : 0;
    }
    bad |= test_rescue_config();
    bad |= test_engine_location();
    bad |= test_runtime_layout(argc == 3 && !strcmp(argv[1], "--layout-image"));
    bad |= test_synthetic_overlap_detector();
    bad |= test_boot_wait_pattern("build/pristine_reconstructed.exe", "pristine");
    bad |= test_async_log_and_rotation();
    bad |= test_session_limits();
    bad |= test_crash_dumper_registry();
    bad |= test_ipc_named_pipe();
    bad |= test_conflicts_essential_events();
    bad |= test_blackbox_and_anomaly_watchdog();
    bad |= test_offroad_prof_and_lazy_log();
    bad |= test_ride_response();
    bad |= test_ride_diagnostics();
    bad |= test_terrain_carry();
    bad |= test_pristine_image("build/pristine_reconstructed.exe", "pristine", 0);
    bad |= test_pristine_image("build/pristine_reconstructed.exe", "conflict", 1);
    bad |= test_patched_sim_isolation("build/patched_sim.exe");
    {
        FILE *f = fopen("dist/SnowRunner_pristine.exe", "rb");
        if (f) {
            fclose(f);
            bad |= test_boot_wait_pattern("dist/SnowRunner_pristine.exe", "dist_pristine");
            bad |= test_pristine_image("dist/SnowRunner_pristine.exe", "dist_pristine", 0);
        }
    }
    printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
