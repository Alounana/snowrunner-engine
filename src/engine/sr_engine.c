/*
 * SR_Engine Microkernel — Orchestrator, Overlap Guard & Multi-INI Watcher
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sr_engine.h"
#include "../sr_core/sr_instance.h"
#include "sr_log.h"
#include "sr_conflicts.h"
#include "sr_blackbox.h"
#include "sr_ipc.h"
#include <tlhelp32.h>
#include <string.h>
#include <math.h>
#include "../sr_core/sr_common.h"
#include "../sr_core/sr_pe_scan.h"
#include "../sr_core/sr_hot_reload.h"

/* Wait pattern: exact 240Hz S_P1 signature (src/hz240/layout.h) */
#define SR_ENGINE_BOOT_WAIT_PAT "84 C0 75 49 F3 0F 10 35 ?? ?? ?? ?? 66 66 0F 1F 84 00 00 00 00 00 49 8B 4F 20 80 3D"

const char *sr_engine_boot_wait_pattern(void)
{
    return SR_ENGINE_BOOT_WAIT_PAT;
}

/* ------------------------------------------------------------------ */
/* Formatting & Boot Log Helpers                                      */
/* ------------------------------------------------------------------ */
static char *eng_pu64_hex(char *p, char *end, uintptr_t v)
{
    static const char hx[] = "0123456789ABCDEF";
    int shift;
    int started = 0;
    if (p < end) *p++ = '0';
    if (p < end) *p++ = 'x';
    for (shift = (int)(sizeof(uintptr_t) * 8u - 4u); shift >= 0; shift -= 4) {
        unsigned int nib = (unsigned int)((v >> shift) & 0xFu);
        if (nib || started || shift == 0) {
            started = 1;
            if (p < end) *p++ = hx[nib];
        }
    }
    return p;
}

static char *eng_px32(char *p, char *end, unsigned int v)
{
    static const char hx[] = "0123456789ABCDEF";
    int i;
    for (i = 28; i >= 0 && p < end; i -= 4) {
        *p++ = hx[(v >> i) & 0xFu];
    }
    return p;
}

static char *eng_ps(char *p, char *end, const char *s)
{
    if (!s) return p;
    while (*s && p < end)
        *p++ = *s++;
    return p;
}

static char *eng_pi(char *p, char *end, int v)
{
    char t[16];
    int i = 0;
    unsigned int u;
    if (v < 0) {
        if (p < end) *p++ = '-';
        u = (unsigned int)(-(int64_t)v);
    } else {
        u = (unsigned int)v;
    }
    if (!u) {
        if (p < end) *p++ = '0';
        return p;
    }
    while (u && i < (int)sizeof(t)) {
        t[i++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (i > 0 && p < end)
        *p++ = t[--i];
    return p;
}

static void eng_log_line(const char *msg)
{
    sr_log_push_ts(SR_LOG_CH_BOOT, 0, msg);
    sr_log_drain();
}

static WCHAR eng_wlower(WCHAR c)
{
    return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c;
}

static int eng_wcsicmp(const WCHAR *a, const WCHAR *b)
{
    while (*a && *b) {
        WCHAR ca = eng_wlower(*a++);
        WCHAR cb = eng_wlower(*b++);
        if (ca != cb) return (int)ca - (int)cb;
    }
    return (int)eng_wlower(*a) - (int)eng_wlower(*b);
}

static int eng_wstarts_i(const WCHAR *s, const WCHAR *prefix)
{
    while (*prefix) {
        if (!*s || eng_wlower(*s++) != eng_wlower(*prefix++)) return 0;
    }
    return 1;
}

static int eng_wends_i(const WCHAR *s, const WCHAR *suffix)
{
    size_t sl = 0u, xl = 0u;
    while (s[sl])
        sl++;
    while (suffix[xl])
        xl++;
    if (sl < xl) return 0;
    return eng_wcsicmp(s + (sl - xl), suffix) == 0;
}

static const WCHAR *eng_wstrstr_i(const WCHAR *hay, const WCHAR *needle)
{
    size_t nl = 0u;
    if (!needle[0]) return hay;
    while (needle[nl])
        nl++;
    for (; *hay; hay++) {
        size_t k = 0u;
        while (k < nl && hay[k] && eng_wlower(hay[k]) == eng_wlower(needle[k]))
            k++;
        if (k == nl) return hay;
    }
    return NULL;
}

static void eng_log_third_party_modules(void)
{
    static const WCHAR *const hook_dlls[] = { L"winmm.dll",    L"dinput8.dll",   L"version.dll",  L"hid.dll",
                                              L"iphlpapi.dll", L"dbghelp.dll",   L"dxgi.dll",     L"d3d11.dll",
                                              L"opengl32.dll", L"xinput1_3.dll", L"xinput1_4.dll" };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    MODULEENTRY32W me;
    WCHAR win_dir[MAX_PATH];
    UINT wn = GetWindowsDirectoryW(win_dir, MAX_PATH);
    char line[440], *p, *end;
    int any = 0;

    if (wn >= MAX_PATH) win_dir[0] = 0;
    if (snap == INVALID_HANDLE_VALUE) return;

    memset(&me, 0, sizeof(me));
    me.dwSize = sizeof(me);

    p = line;
    end = line + sizeof(line) - 1u;
    p = eng_ps(p, end, "[INF][ENV] third-party:");

    if (Module32FirstW(snap, &me)) {
        do {
            const WCHAR *full = me.szExePath;
            const WCHAR *base_w = me.szModule;
            const WCHAR *rel_w;
            int match = 0;
            unsigned int hi;

            if (eng_wcsicmp(base_w, L"SnowRunner.exe") == 0 || eng_wcsicmp(base_w, L"SR_Engine.asi") == 0) {
                continue;
            }

            if (eng_wends_i(full, L".asi") || eng_wstrstr_i(full, L"\\mods\\") || eng_wstrstr_i(full, L"\\plugins\\")) {
                match = 1;
            } else {
                for (hi = 0u; hi < (unsigned int)(sizeof(hook_dlls) / sizeof(hook_dlls[0])); hi++) {
                    if (eng_wcsicmp(base_w, hook_dlls[hi]) == 0) {
                        if (!win_dir[0] || !eng_wstarts_i(full, win_dir)) {
                            match = 1;
                        }
                        break;
                    }
                }
            }

            if (!match) continue;
            rel_w = eng_wstrstr_i(full, L"\\mods\\");
            if (rel_w) {
                rel_w++; /* "mods\..." */
            } else {
                rel_w = eng_wstrstr_i(full, L"\\plugins\\");
                if (rel_w)
                    rel_w++; /* "plugins\..." */
                else
                    rel_w = base_w;
            }

            {
                char u8[MAX_PATH * 2];
                char item[MAX_PATH * 2 + 32], *ip = item, *iend = item + sizeof(item) - 1u;
                int nu = WideCharToMultiByte(CP_UTF8, 0, rel_w, -1, u8, (int)sizeof(u8), NULL, NULL);
                if (nu <= 0 || !u8[0]) continue;
                ip = eng_ps(ip, iend, " ");
                ip = eng_ps(ip, iend, u8);
                ip = eng_ps(ip, iend, "@");
                ip = eng_pu64_hex(ip, iend, (uintptr_t)me.modBaseAddr);
                *ip = 0;

                if ((size_t)(end - p) < (size_t)(ip - item) + 2u && any) {
                    *p = 0;
                    eng_log_line(line);
                    p = line;
                    end = line + sizeof(line) - 1u;
                    p = eng_ps(p, end, "[INF][ENV] third-party (cont):");
                }
                p = eng_ps(p, end, item);
                any = 1;
            }
        } while (Module32NextW(snap, &me));
    }

    CloseHandle(snap);
    if (!any) {
        p = eng_ps(p, end, " none");
    }
    *p = 0;
    eng_log_line(line);
}

static void eng_log_boot_env(unsigned char *base, unsigned int img)
{
    static const WCHAR *const probes_w[] = { L"Cargo3x3_Safe.asi", L"240Hz.asi",   L"SR_Tweaks.asi", L"SR_Coop.asi",
                                             L"winmm.dll",         L"dinput8.dll", L"version.dll" };
    static const char *const probes_a[] = { "Cargo3x3_Safe.asi", "240Hz.asi",   "SR_Tweaks.asi", "SR_Coop.asi",
                                            "winmm.dll",         "dinput8.dll", "version.dll" };
    char line[320], *p, *end;
    unsigned int i;
    int any = 0;

    p = line;
    end = line + sizeof(line) - 1u;
    p = eng_ps(p, end, "[INF][ENV] image_base=");
    p = eng_pu64_hex(p, end, (uintptr_t)base);
    p = eng_ps(p, end, " size=0x");
    p = eng_px32(p, end, img);
    p = eng_ps(p, end, " timestamp=0x");
    p = eng_px32(p, end, image_timestamp(base));
    *p = 0;
    eng_log_line(line);

    p = line;
    end = line + sizeof(line) - 1u;
    p = eng_ps(p, end, "[INF][ENV] co-loaded:");
    for (i = 0u; i < (unsigned int)(sizeof(probes_w) / sizeof(probes_w[0])); i++) {
        if (GetModuleHandleW(probes_w[i])) {
            p = eng_ps(p, end, " ");
            p = eng_ps(p, end, probes_a[i]);
            any = 1;
        }
    }
    if (!any) p = eng_ps(p, end, " none");
    *p = 0;
    eng_log_line(line);
    eng_log_third_party_modules();
}

int sr_engine_log_path(const char *label, const WCHAR *path)
{
    char line[MAX_PATH * 4 + 96], *end = line + sizeof(line) - 1;
    char *p = eng_ps(line, end, "[PATH] ");
    p = eng_ps(p, end, label);
    p = eng_ps(p, end, sr_defaults_mode ? " (rescue) " : " ");
    if (!path[0] || !WideCharToMultiByte(CP_UTF8, 0, path, -1, p, (int)(end - p), NULL, NULL)) {
        *eng_ps(p, end, "[ERR] unavailable or unsafe") = 0;
        eng_log_line(line);
        return 0;
    }
    eng_log_line(line);
    return 1;
}

static int eng_check_legacy_plugin_conflict(HMODULE self_mod)
{
    static const struct {
        const WCHAR *name;
        const char *label;
    } conflicts[] = { { L"240Hz.asi", "240Hz.asi" },         { L"240Hz.dll", "240Hz.dll" },
                      { L"SR_Tweaks.asi", "SR_Tweaks.asi" }, { L"SR_Tweaks.dll", "SR_Tweaks.dll" },
                      { L"SR_Coop.asi", "SR_Coop.asi" },     { L"SR_Coop.dll", "SR_Coop.dll" } };
    unsigned int i;
    int found = sr_standalone_present();
    if (found) eng_log_line("[ERR][ENV] standalone instance active");

    for (i = 0u; i < (unsigned int)(sizeof(conflicts) / sizeof(conflicts[0])); i++) {
        HMODULE hm = GetModuleHandleW(conflicts[i].name);
        if (hm && hm != self_mod) {
            WCHAR mw[MAX_PATH];
            char u8[MAX_PATH * 4];
            char line[MAX_PATH * 4 + 96], *p = line, *end = line + sizeof(line) - 1u;
            DWORD mn = GetModuleFileNameW(hm, mw, MAX_PATH);
            u8[0] = 0;
            if (mn > 0u && mn < MAX_PATH) {
                if (WideCharToMultiByte(CP_UTF8, 0, mw, -1, u8, (int)sizeof(u8), NULL, NULL) <= 0) {
                    u8[0] = 0;
                }
            }
            p = eng_ps(p, end, "[ERR][ENV] conflicting standalone plugin loaded: ");
            p = eng_ps(p, end, conflicts[i].label);
            p = eng_ps(p, end, " (");
            p = eng_ps(p, end, u8[0] ? u8 : "<unknown>");
            p = eng_ps(p, end, ")");
            *p = 0;
            eng_log_line(line);
            found = 1;
        }
    }
    if (found) {
        eng_log_line("[ERR][ENV] aborting SR_Engine boot to prevent double-patch race; delete legacy standalone "
                     ".asi/.dll and restart.");
    }
    return found;
}

/* ------------------------------------------------------------------ */
/* Module registration & priority sort                                */
/* ------------------------------------------------------------------ */
static void eng_sort_mods(SrEngineState *eng, const SrModule *const *mods, unsigned int mod_count)
{
    unsigned int i, j;
    memset(eng, 0, sizeof(*eng));
    if (mod_count > SR_ENGINE_MAX_MODS) mod_count = SR_ENGINE_MAX_MODS;
    for (i = 0u; i < mod_count; i++) {
        if (!mods[i]) continue;
        eng->mods[eng->mod_count++] = mods[i];
    }
    for (i = 1u; i < eng->mod_count; i++) {
        const SrModule *key = eng->mods[i];
        j = i;
        while (j > 0u && eng->mods[j - 1u]->priority > key->priority) {
            eng->mods[j] = eng->mods[j - 1u];
            j--;
        }
        eng->mods[j] = key;
    }
}

/* ------------------------------------------------------------------ */
/* Cross-module address overlap detector                              */
/* ------------------------------------------------------------------ */
int sr_engine_check_no_overlap(const SrPatchRange *ranges, unsigned int count, char *err, unsigned int errn)
{
    unsigned int i, j;
    if (err && errn) err[0] = 0;
    if (!ranges || count < 2u) return 1;

    for (i = 0u; i < count; i++) {
        uintptr_t a0 = ranges[i].start;
        uintptr_t a1 = a0 + (uintptr_t)ranges[i].len;
        if (!ranges[i].len) continue;
        for (j = i + 1u; j < count; j++) {
            uintptr_t b0 = ranges[j].start;
            uintptr_t b1 = b0 + (uintptr_t)ranges[j].len;
            if (!ranges[j].len) continue;
            if (a0 < b1 && b0 < a1) {
                if (err && errn) {
                    char *p = err, *end = err + errn - 1u;
                    p = eng_ps(p, end, "overlap ");
                    p = eng_ps(p, end, ranges[i].mod_name ? ranges[i].mod_name : "?");
                    p = eng_ps(p, end, " site=");
                    p = eng_pi(p, end, ranges[i].site_id);
                    p = eng_ps(p, end, " [");
                    p = eng_pu64_hex(p, end, a0);
                    p = eng_ps(p, end, "..");
                    p = eng_pu64_hex(p, end, a1);
                    p = eng_ps(p, end, ") vs ");
                    p = eng_ps(p, end, ranges[j].mod_name ? ranges[j].mod_name : "?");
                    p = eng_ps(p, end, " site=");
                    p = eng_pi(p, end, ranges[j].site_id);
                    p = eng_ps(p, end, " [");
                    p = eng_pu64_hex(p, end, b0);
                    p = eng_ps(p, end, "..");
                    p = eng_pu64_hex(p, end, b1);
                    p = eng_ps(p, end, ")");
                    *p = 0;
                }
                return 0;
            }
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Shared prepare -> overlap audit -> serial commit pipeline          */
/* ------------------------------------------------------------------ */
static void eng_shutdown_all(SrEngineState *eng)
{
    unsigned int i;
    for (i = eng->mod_count; i > 0u; i--) {
        unsigned int idx = i - 1u;
        if (eng->mod_status[idx] == SR_MOD_OK && eng->mods[idx]->shutdown) {
            eng->mods[idx]->shutdown(&eng->host);
        }
        eng->mod_status[idx] = SR_MOD_DISABLED;
        eng->mod_prepared[idx] = 0;
        eng->mod_committed[idx] = 0;
    }
}

SrTrialIni sr_trial[3];
char sr_attempt[33];
unsigned sr_defaults_mode;
unsigned sr_rescue_detail;
unsigned sr_defaults_disable_mask;

static int eng_run_pipeline(SrEngineState *eng, int skip_wait, int log_live, char *err, unsigned int errn)
{
    unsigned int i;
    unsigned int active = 0u;
    SrPatchRange ranges[256];
    unsigned int total_ranges = 0u;
    char ov_err[256];
    char line[320], *p, *end;
    ULONGLONG t0, t_wait = 0ULL, t_scan = 0ULL, t_commit = 0ULL;

    if (err && errn) err[0] = 0;

    sr_rescue_detail = 0;
    sr_defaults_disable_mask = 0;
    sr_defaults_mode = eng->host.offline_test ? 0u : sr_defaults_read();
    if (sr_defaults_mode == SR_REJECTED) {
        sr_trial_free();
        sr_conflicts_event("abort", "invalid_rescue_request", 0);
        return 0;
    }
    if (log_live && sr_defaults_mode) {
        if (sr_defaults_disable_mask) {
            p = line;
            end = line + sizeof(line) - 1u;
            p = eng_ps(p, end, "[666] Rescue active, reload and toggles locked, disable_mask=0x");
            p = eng_px32(p, end, sr_defaults_disable_mask);
            *p = 0;
            eng_log_line(line);
        } else {
            eng_log_line("[666] Rescue active, reload and toggles locked");
        }
    }

    /* Stage 1: init_config for every registered module */
    for (i = 0u; i < eng->mod_count; i++) {
        const SrModule *m = eng->mods[i];
        int rc = m->init_config ? m->init_config(&eng->host) : SR_MOD_OK;
        eng->mod_status[i] = rc;
        if (rc == SR_MOD_OK) {
            active++;
        } else {
            if (log_live) {
                p = line;
                end = line + sizeof(line) - 1u;
                p = eng_ps(p, end, m->name);
                p = eng_ps(p, end, rc == SR_MOD_DISABLED ? ": disabled in config" : ": init_config failed");
                *p = 0;
                eng_log_line(line);
            } else if (rc == SR_MOD_ERR && err && errn && !err[0]) {
                char *ep = err, *ee = err + errn - 1u;
                ep = eng_ps(ep, ee, m->name);
                ep = eng_ps(ep, ee, ": init_config failed");
                *ep = 0;
            }
        }
    }
    if (log_live) sr_log_drain();

    sr_trial_free();
    if (active == 0u) {
        if (log_live) eng_log_line("all modules disabled; microkernel exiting cleanly.");
        return 1;
    }

    /* Single SteamStub wait (only in live game mode) */
    if (!skip_wait) {
        t0 = GetTickCount64();
        eng->host.timedout = !sr_wait_for_pattern(eng->host.base, SR_ENGINE_BOOT_WAIT_PAT, 480u, 250u);
        t_wait = GetTickCount64() - t0;
        eng->host.img = image_size(eng->host.base);
        if (!eng->host.img) {
            if (log_live) eng_log_line("ABORT: invalid PE image size after SteamStub wait.");
            eng_shutdown_all(eng);
            return 0;
        }
        if (log_live && eng->host.timedout) {
            eng_log_line("[WRN][BOOT] SteamStub probe not seen for 120s; scanning image anyway.");
        }
    }

    /* Stage 2: serial scan (sorted by priority) */
    t0 = GetTickCount64();
    active = 0u;
    for (i = 0u; i < eng->mod_count; i++) {
        const SrModule *m = eng->mods[i];
        int rc;
        if (eng->mod_status[i] != SR_MOD_OK) continue;
        rc = m->scan ? m->scan(&eng->host) : SR_MOD_OK;
        if (rc != SR_MOD_OK) {
            eng->mod_status[i] = rc;
            if (m->shutdown) m->shutdown(&eng->host);
            if (log_live) {
                p = line;
                end = line + sizeof(line) - 1u;
                p = eng_ps(p, end, m->name);
                p = eng_ps(p, end, rc == SR_MOD_DISABLED ? ": skipped after scan" : ": scan failed (isolated)");
                *p = 0;
                eng_log_line(line);
            } else if (rc == SR_MOD_ERR && err && errn && !err[0]) {
                char *ep = err, *ee = err + errn - 1u;
                ep = eng_ps(ep, ee, m->name);
                ep = eng_ps(ep, ee, ": scan failed");
                *ep = 0;
            }
        } else {
            active++;
        }
    }
    t_scan = GetTickCount64() - t0;
    if (log_live) sr_log_drain();

    if (active == 0u) {
        if (log_live) eng_log_line("no scannable active modules remain; exiting cleanly.");
        return 1;
    }

    /* Stage 3: serial prepare (W^X alloc + cave emit + txn_prepare) */
    t0 = GetTickCount64();
    for (i = 0u; i < eng->mod_count; i++) {
        const SrModule *m = eng->mods[i];
        int rc;
        if (eng->mod_status[i] != SR_MOD_OK) continue;
        rc = m->prepare ? m->prepare(&eng->host) : SR_MOD_OK;
        if (rc != SR_MOD_OK) {
            eng->mod_status[i] = SR_MOD_ERR;
            if (m->shutdown) m->shutdown(&eng->host);
            if (log_live) {
                p = line;
                end = line + sizeof(line) - 1u;
                p = eng_ps(p, end, m->name);
                p = eng_ps(p, end, ": prepare failed (isolated)");
                *p = 0;
                eng_log_line(line);
            } else if (err && errn && !err[0]) {
                char *ep = err, *ee = err + errn - 1u;
                ep = eng_ps(ep, ee, m->name);
                ep = eng_ps(ep, ee, ": prepare failed");
                *ep = 0;
            }
        } else {
            eng->mod_prepared[i] = 1;
        }
    }
    if (log_live) sr_log_drain();

    /* Stage 4: Pre-commit cross-module zero-overlap verification */
    for (i = 0u; i < eng->mod_count; i++) {
        const SrModule *m = eng->mods[i];
        if (eng->mod_status[i] != SR_MOD_OK || !eng->mod_prepared[i]) continue;
        if (m->export_patch_ranges && total_ranges < 256u) {
            total_ranges += m->export_patch_ranges(ranges + total_ranges, 256u - total_ranges);
        }
    }
    if (!sr_engine_check_no_overlap(ranges, total_ranges, ov_err, sizeof(ov_err))) {
        if (log_live) {
            p = line;
            end = line + sizeof(line) - 1u;
            p = eng_ps(p, end, "ABORT: cross-module ");
            p = eng_ps(p, end, ov_err);
            *p = 0;
            eng_log_line(line);
        }
        if (err && errn) {
            char *ep = err, *ee = err + errn - 1u;
            ep = eng_ps(ep, ee, ov_err);
            *ep = 0;
        }
        eng_shutdown_all(eng);
        return 0;
    }

    if (log_live && eng_check_legacy_plugin_conflict(eng->host.self_mod)) {
        eng_shutdown_all(eng);
        return 0;
    }

    /* Stage 5: serial commit (eliminates concurrent SuspendThread deadlocks) */
    {
        unsigned int committed = 0u;
        for (i = 0u; i < eng->mod_count; i++) {
            const SrModule *m = eng->mods[i];
            int rc;
            if (eng->mod_status[i] != SR_MOD_OK || !eng->mod_prepared[i]) continue;
            rc = m->commit ? m->commit(&eng->host) : SR_MOD_OK;
            if (rc != SR_MOD_OK) {
                eng->mod_status[i] = SR_MOD_ERR;
                if (m->shutdown) m->shutdown(&eng->host);
                if (log_live) {
                    p = line;
                    end = line + sizeof(line) - 1u;
                    p = eng_ps(p, end, m->name);
                    p = eng_ps(p, end, ": commit failed (shutdown attempted)");
                    *p = 0;
                    eng_log_line(line);
                } else if (err && errn && !err[0]) {
                    char *ep = err, *ee = err + errn - 1u;
                    ep = eng_ps(ep, ee, m->name);
                    ep = eng_ps(ep, ee, ": commit failed");
                    *ep = 0;
                }
            } else {
                eng->mod_committed[i] = 1;
                committed++;
            }
        }
        t_commit = GetTickCount64() - t0;
        if (log_live) {
            p = line;
            end = line + sizeof(line) - 1u;
            p = eng_ps(p, end, "[INF][BOOT] commit ok (modules=");
            p = eng_pi(p, end, (int)committed);
            p = eng_ps(p, end, ", disjoint_ranges=");
            p = eng_pi(p, end, (int)total_ranges);
            p = eng_ps(p, end, ", wait_ms=");
            p = eng_pi(p, end, (int)t_wait);
            p = eng_ps(p, end, ", scan_ms=");
            p = eng_pi(p, end, (int)t_scan);
            p = eng_ps(p, end, ", commit_ms=");
            p = eng_pi(p, end, (int)t_commit);
            p = eng_ps(p, end, ")");
            *p = 0;
            eng_log_line(line);
            sr_log_flush_buffers();
        }
        if (committed == 0u) return 0;
    }

    return 1;
}

/* ------------------------------------------------------------------ */
/* Unified Multi-INI Directory Watcher & Hotkey Dispatcher            */
/* ------------------------------------------------------------------ */
static int eng_wstr_eq_ci(const WCHAR *a, const WCHAR *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (sr_wlower(*a) != sr_wlower(*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

typedef struct {
    int active;
    SrWatchInfo info;
    SrIniStamp last_stamp;
    SrIniRetry retry;
    int has_stamp;
    ULONGLONG pending_ms;
    int dir_slot;
    int prev_toggle;
} EngModWatch;

static void eng_refresh_watch_info(const SrEngineState *eng, EngModWatch *mw, unsigned int *any_watch_file,
                                   unsigned int *any_reload, unsigned int *any_toggle)
{
    unsigned int i;
    *any_watch_file = 0u;
    *any_reload = 0u;
    *any_toggle = 0u;
    for (i = 0u; i < eng->mod_count; i++) {
        if (!mw[i].active) continue;
        if (eng->mods[i]->get_watch_info) {
            SrWatchInfo current = { 0 };
            eng->mods[i]->get_watch_info(&current);
            mw[i].info.watch_file = current.watch_file;
            mw[i].info.beep_on_ok = current.beep_on_ok;
            mw[i].info.reload_vk = current.reload_vk;
            mw[i].info.toggle_vk = current.toggle_vk;
            mw[i].info.log_on = current.log_on;
        }
        if (mw[i].info.watch_file && mw[i].dir_slot >= 0) *any_watch_file = 1u;
        if (mw[i].info.reload_vk) *any_reload = 1u;
        if (mw[i].info.toggle_vk) *any_toggle = 1u;
    }
}

typedef struct {
    const WCHAR *dir_path;
    HANDLE h_dir;
    HANDLE h_evt;
    OVERLAPPED ov;
    __attribute__((aligned(4))) BYTE buf[4096];
    int armed;
} EngDirWatch;

static void eng_broadcast_peer_state(const SrEngineState *eng, const char *mod_name, int enabled)
{
    unsigned int j;
    if (!eng || !mod_name) return;
    for (j = 0u; j < eng->mod_count; j++) {
        if (eng->mod_status[j] == SR_MOD_OK && eng->mod_committed[j] && eng->mods[j]->on_peer_state_change) {
            eng->mods[j]->on_peer_state_change(&eng->host, mod_name, enabled);
        }
    }
}

static int eng_module_active(const SrEngineState *eng, unsigned int i)
{
    return eng->mod_status[i] == SR_MOD_OK && eng->mod_committed[i] &&
           (!eng->mods[i]->is_active || eng->mods[i]->is_active());
}

void sr_engine_broadcast_states(const SrEngineState *eng)
{
    unsigned int i;
    if (!eng) return;
    for (i = 0u; i < eng->mod_count; i++) {
        int en = eng_module_active(eng, i);
        eng_broadcast_peer_state(eng, eng->mods[i]->name, en);
    }
    if (!eng->host.offline_test) {
        eng_broadcast_peer_state(eng, "Cargo3x3_Safe", GetModuleHandleW(L"Cargo3x3_Safe.asi") ? 1 : 0);
    }
}

static const char *eng_policy_name(void)
{
    return sr_defaults_mode == SR_NORMAL     ? "normal"
           : sr_defaults_mode == SR_CAUTIOUS ? "cautious"
           : sr_defaults_mode                ? "standard"
                                             : "personal";
}

static unsigned eng_settings_flags(void)
{
    return sr_ice_state() | sr_tweak_state() | sr_detail_state();
}

static void eng_emit_policy_settings(void)
{
    sr_conflicts_event("policy", eng_policy_name(), sr_rescue_detail);
    sr_conflicts_event("settings", sr_defaults_mode ? sr_attempt : "personal", eng_settings_flags());
}

typedef struct {
    SrEngineState *eng;
    EngModWatch *mw;
    unsigned int *any_watch_file;
    unsigned int *any_reload;
    unsigned int *any_toggle;
    const WCHAR *rescue_path;
    SrIniStamp *rescue_stamp;
    SrIniRetry *rescue_retry;
    int *rescue_has_stamp;
    ULONGLONG *rescue_pending_ms;
    ULONGLONG boot_ms;
    uint32_t reload_seq;
    int last_reload_ok;
    unsigned int last_reload_cnt;
    char last_reload_fail_mod[32];
    DWORD last_reload_err;
    uint32_t capture_seq;
    int last_capture_ok;
    unsigned int last_capture_id;
    char last_capture_reason[32];
    char last_capture_file[128];
} EngIpcCtx;

static char *eng_pu64_dec(char *p, char *end, ULONGLONG v)
{
    char t[24];
    int i = 0;
    if (!v) {
        if (p < end) *p++ = '0';
        return p;
    }
    while (v && i < (int)sizeof(t)) {
        t[i++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    }
    while (i > 0 && p < end)
        *p++ = t[--i];
    return p;
}

static void eng_copy_ascii(char *dst, size_t cap, const char *src)
{
    size_t i = 0u;
    if (!dst || !cap) return;
    if (!src) {
        dst[0] = 0;
        return;
    }
    while (src[i] && i + 1u < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static unsigned eng_ipc_format_response(const EngIpcCtx *ic, const char *cmd, uint32_t seq, int ok,
                                        const char *extra_fields, char *out, unsigned cap)
{
    SrConflictSnapshot cs;
    ULONGLONG now = GetTickCount64();
    ULONGLONG uptime = now >= ic->boot_ms ? (now - ic->boot_ms) : 0ULL;
    char *p, *end;
    unsigned int i;

    if (!out || cap < 64u) return 0u;
    p = out;
    end = out + cap - 2u; /* reserve '\n' and '\0' */
    sr_conflicts_snapshot(&cs);

    p = eng_ps(p, end, "{\"v\":1,\"ok\":");
    p = eng_ps(p, end, ok ? "true" : "false");
    p = eng_ps(p, end, ",\"cmd\":\"");
    p = sr_ipc_json_escape(p, end, cmd);
    p = eng_ps(p, end, "\",\"seq\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)seq);
    p = eng_ps(p, end, ",\"session\":\"");
    p = sr_ipc_json_escape(p, end, cs.session);
    p = eng_ps(p, end, "\",\"pid\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)GetCurrentProcessId());
    p = eng_ps(p, end, ",\"build\":\"" SR_BUILD_ID "\",\"engine_path\":\"");
    p = sr_ipc_json_escape(p, end, cs.engine_path);
    p = eng_ps(p, end, "\",\"engine_identity\":\"");
    p = sr_ipc_json_escape(p, end, cs.engine_identity);
    p = eng_ps(p, end, "\",\"phase\":\"ready\",\"tick_ms\":");
    p = eng_pu64_dec(p, end, now);
    p = eng_ps(p, end, ",\"uptime_ms\":");
    p = eng_pu64_dec(p, end, uptime);
    p = eng_ps(p, end, ",\"last_ok_ms\":");
    p = eng_pu64_dec(p, end, cs.last_ok_ms);
    p = eng_ps(p, end, ",\"observed_count\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)cs.observed_count);
    p = eng_ps(p, end, ",\"warnings\":{\"duplicate_rejected\":");
    p = eng_ps(p, end, cs.duplicate_rejected ? "true" : "false");
    p = eng_ps(p, end, ",\"incomplete\":");
    p = eng_ps(p, end, cs.incomplete ? "true" : "false");
    p = eng_ps(p, end, ",\"history_protected\":");
    p = eng_ps(p, end, cs.history_protected ? "true" : "false");
    p = eng_ps(p, end, ",\"log_limit\":");
    p = eng_ps(p, end, cs.log_limit_hit ? "true" : "false");
    p = eng_ps(p, end, ",\"incident_days\":");
    p = eng_pi(p, end, cs.incident_days);
    p = eng_ps(p, end, "},\"modules\":[");
    for (i = 0u; i < ic->eng->mod_count; ++i) {
        int w_active = (ic->mw && ic->mw[i].active) ? 1 : 0;
        if (i > 0u) p = eng_ps(p, end, ",");
        p = eng_ps(p, end, "{\"name\":\"");
        p = sr_ipc_json_escape(p, end, ic->eng->mods[i]->name);
        p = eng_ps(p, end, "\",\"status\":");
        p = eng_pi(p, end, ic->eng->mod_status[i]);
        p = eng_ps(p, end, ",\"committed\":");
        p = eng_ps(p, end, ic->eng->mod_committed[i] ? "true" : "false");
        p = eng_ps(p, end, ",\"active\":");
        p = eng_ps(p, end, eng_module_active(ic->eng, i) ? "true" : "false");
        p = eng_ps(p, end, ",\"watch_file\":");
        p = eng_ps(p, end, (w_active && ic->mw[i].info.watch_file) ? "true" : "false");
        p = eng_ps(p, end, ",\"reload_hotkey\":");
        p = eng_ps(p, end, (w_active && ic->mw[i].info.reload_vk) ? "true" : "false");
        p = eng_ps(p, end, ",\"toggle_hotkey\":");
        p = eng_ps(p, end, (w_active && ic->mw[i].info.toggle_vk) ? "true" : "false");
        p = eng_ps(p, end, ",\"log_on\":");
        p = eng_ps(p, end, (w_active && ic->mw[i].info.log_on) ? "true" : "false");
        p = eng_ps(p, end, "}");
    }
    p = eng_ps(p, end, "],\"rescue\":{\"policy\":\"");
    p = sr_ipc_json_escape(p, end, eng_policy_name());
    p = eng_ps(p, end, "\",\"attempt\":\"");
    p = sr_ipc_json_escape(p, end, sr_defaults_mode ? sr_attempt : "personal");
    p = eng_ps(p, end, "\",\"disable_mask\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)sr_defaults_disable_mask);
    p = eng_ps(p, end, ",\"flags\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)eng_settings_flags());
    p = eng_ps(p, end, ",\"claimed\":");
    p = eng_ps(p, end, sr_rescue_detail ? "true" : "false");
    p = eng_ps(p, end, "},\"last_reload\":{\"seq\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)ic->reload_seq);
    p = eng_ps(p, end, ",\"ok\":");
    p = eng_ps(p, end, ic->last_reload_ok ? "true" : "false");
    p = eng_ps(p, end, ",\"reloaded\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)ic->last_reload_cnt);
    p = eng_ps(p, end, ",\"failed_mod\":\"");
    p = sr_ipc_json_escape(p, end, ic->last_reload_fail_mod);
    p = eng_ps(p, end, "\",\"error\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)ic->last_reload_err);
    p = eng_ps(p, end, "},\"last_capture\":{\"seq\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)ic->capture_seq);
    p = eng_ps(p, end, ",\"ok\":");
    p = eng_ps(p, end, ic->last_capture_ok ? "true" : "false");
    p = eng_ps(p, end, ",\"id\":");
    p = eng_pu64_dec(p, end, (ULONGLONG)ic->last_capture_id);
    p = eng_ps(p, end, ",\"reason\":\"");
    p = sr_ipc_json_escape(p, end, ic->last_capture_reason);
    p = eng_ps(p, end, "\",\"file\":\"");
    p = sr_ipc_json_escape(p, end, ic->last_capture_file);
    p = eng_ps(p, end, "\"}");
    if (extra_fields && extra_fields[0]) {
        p = eng_ps(p, end, ",");
        p = eng_ps(p, end, extra_fields);
    }
    p = eng_ps(p, end, "}");
    if (p >= end) return 0u;
    *p++ = '\n';
    *p = 0;
    return (unsigned)(p - out);
}

static void eng_exec_reload_all(EngIpcCtx *ic, int emit_ui_event)
{
    unsigned int i;
    int do_beep = 0, any_ok = 0;
    unsigned int ok_cnt = 0u;
    char first_fail[32] = { 0 };
    DWORD first_err = 0u;

    if (ic->rescue_path && ic->rescue_path[0]) {
        int rescue_rc = sr_defaults_reload_live();
        if (rescue_rc >= 0) {
            ic->rescue_retry->count = 0;
            *ic->rescue_pending_ms = 0ULL;
            *ic->rescue_has_stamp = sr_ini_get_stamp(ic->rescue_path, ic->rescue_stamp);
        }
    }
    for (i = 0u; i < ic->eng->mod_count; i++) {
        SrIniStamp cur;
        int got = 0, ok = 0;
        if (ic->eng->mod_status[i] != SR_MOD_OK || !ic->eng->mod_committed[i] || !ic->eng->mods[i]->on_reload) continue;
        if (!sr_defaults_mode && ic->mw[i].active) got = sr_ini_get_stamp(ic->mw[i].info.ini_path, &cur);
        SetLastError(ERROR_SUCCESS);
        ok = ic->eng->mods[i]->on_reload(&ic->eng->host);
        DWORD error = ok ? ERROR_SUCCESS : GetLastError();
        if (!ok) {
            sr_conflicts_event("reload_failed", ic->eng->mods[i]->name, error);
            if (!first_fail[0]) {
                eng_copy_ascii(first_fail, sizeof(first_fail), ic->eng->mods[i]->name);
                first_err = error;
            }
        }
        if (!sr_defaults_mode && ic->mw[i].active && got) {
            ic->mw[i].retry.count = 0;
            ic->mw[i].pending_ms =
                ic->mw[i].info.watch_file ? sr_ini_retry_after(&ic->mw[i].retry, &cur, error, GetTickCount64()) : 0;
            ic->mw[i].last_stamp = cur;
            ic->mw[i].has_stamp = !ic->mw[i].pending_ms;
        }
        if (ok) {
            any_ok = 1;
            ok_cnt++;
            if (ic->mw[i].active && ic->mw[i].info.beep_on_ok) do_beep = 1;
        }
        if (ic->eng->mods[i]->on_flush_log) ic->eng->mods[i]->on_flush_log();
    }
    sr_trial_free();
    eng_refresh_watch_info(ic->eng, ic->mw, ic->any_watch_file, ic->any_reload, ic->any_toggle);
    if (any_ok) sr_engine_broadcast_states(ic->eng);
    if (any_ok && do_beep) Beep(660u, 50u);
    eng_emit_policy_settings();

    ic->reload_seq++;
    ic->last_reload_ok = (any_ok && !first_fail[0]) ? 1 : 0;
    ic->last_reload_cnt = ok_cnt;
    eng_copy_ascii(ic->last_reload_fail_mod, sizeof(ic->last_reload_fail_mod), first_fail);
    ic->last_reload_err = first_err;

    if (emit_ui_event) {
        sr_conflicts_event("ui_reload", ic->last_reload_ok ? "ok" : "failed", ok_cnt);
        eng_log_line(sr_defaults_mode ? "[INF][HOT] IPC reload (rescue) completed"
                                      : "[INF][HOT] IPC serial reload completed");
        sr_log_flush_buffers();
    }
}

static void eng_exec_capture_manual(EngIpcCtx *ic)
{
    unsigned int i;
    ic->capture_seq++;
    ic->last_capture_ok = 0;
    ic->last_capture_id = 0u;
    ic->last_capture_file[0] = 0;
    if (!sr_manual_snapshot_enabled()) {
        sr_bb_manual_disabled();
        ic->last_capture_id = sr_bb_capture_id();
        eng_copy_ascii(ic->last_capture_reason, sizeof(ic->last_capture_reason), "disabled");
        sr_log_flush_buffers();
        return;
    }
    const WCHAR *anom_dir = sr_log_get_anomalies_dir();
    unsigned cap_id = 0u;
    int cap_reason = SR_BB_CAP_IO_ERROR;
    char cap_file[128] = { 0 };
    int captured =
        sr_bb_export_manual_now(anom_dir, GetTickCount64(), &cap_id, cap_file, sizeof(cap_file), &cap_reason);
    ic->last_capture_id = cap_id;
    eng_copy_ascii(ic->last_capture_file, sizeof(ic->last_capture_file), cap_file);
    if (captured) {
        ic->last_capture_ok = 1;
        eng_copy_ascii(ic->last_capture_reason, sizeof(ic->last_capture_reason), "ok");
        for (i = 0u; i < ic->eng->mod_count; i++) {
            if (ic->mw[i].active && ic->mw[i].info.beep_on_ok) {
                Beep(1046u, 60u);
                break;
            }
        }
        for (i = 0u; i < ic->eng->mod_count; i++) {
            if (ic->eng->mod_status[i] == SR_MOD_OK && ic->eng->mod_committed[i] && ic->eng->mods[i]->on_snapshot) {
                ic->eng->mods[i]->on_snapshot(&ic->eng->host, cap_id, anom_dir);
            }
        }
    } else {
        const char *reason = cap_reason == SR_BB_CAP_BUDGET ? "manual_budget" : "io_error";
        eng_copy_ascii(ic->last_capture_reason, sizeof(ic->last_capture_reason), reason);
    }
    sr_log_flush_buffers();
}

static unsigned eng_ipc_on_command(void *ctx, int cmd, uint32_t seq, char *out, unsigned cap)
{
    EngIpcCtx *ic = (EngIpcCtx *)ctx;
    char extra[256];
    char *ep, *eend;
    if (!ic || !ic->eng) return 0u;

    if (cmd == SR_IPC_CMD_STATUS) {
        return eng_ipc_format_response(ic, "status", seq, 1, NULL, out, cap);
    }
    if (cmd == SR_IPC_CMD_RELOAD) {
        eng_exec_reload_all(ic, 1);
        ep = extra;
        eend = extra + sizeof(extra) - 1u;
        ep = eng_ps(ep, eend, "\"reloaded\":");
        ep = eng_pu64_dec(ep, eend, (ULONGLONG)ic->last_reload_cnt);
        ep = eng_ps(ep, eend, ",\"failed_mod\":\"");
        ep = sr_ipc_json_escape(ep, eend, ic->last_reload_fail_mod);
        ep = eng_ps(ep, eend, "\",\"error\":");
        ep = eng_pu64_dec(ep, eend, (ULONGLONG)ic->last_reload_err);
        *ep = 0;
        return eng_ipc_format_response(ic, "reload", seq, ic->last_reload_ok, extra, out, cap);
    }
    if (cmd == SR_IPC_CMD_CAPTURE) {
        eng_exec_capture_manual(ic);
        ep = extra;
        eend = extra + sizeof(extra) - 1u;
        ep = eng_ps(ep, eend, "\"capture_id\":");
        ep = eng_pu64_dec(ep, eend, (ULONGLONG)ic->last_capture_id);
        ep = eng_ps(ep, eend, ",\"reason\":\"");
        ep = sr_ipc_json_escape(ep, eend, ic->last_capture_reason);
        ep = eng_ps(ep, eend, "\",\"file\":\"");
        ep = sr_ipc_json_escape(ep, eend, ic->last_capture_file);
        ep = eng_ps(ep, eend, "\"");
        *ep = 0;
        return eng_ipc_format_response(ic, "capture", seq, ic->last_capture_ok, extra, out, cap);
    }
    if (cmd == SR_IPC_CMD_RESCUE_SYNC) {
        int rc = -1;
        unsigned int attempt;
        for (attempt = 0u; attempt < 4u; ++attempt) {
            rc = (ic->rescue_path && ic->rescue_path[0]) ? sr_defaults_reload_live() : 0;
            if (rc >= 0) break;
            Sleep(20u);
        }
        int ok = 0;
        int changed = 0;
        unsigned int ok_cnt = 0u;
        char fail_mod[32] = { 0 };
        DWORD fail_err = 0u;
        const char *reason = "rejected";

        if (rc >= 0) {
            SrIniStamp cur = { 0 };
            int got = (ic->rescue_path && ic->rescue_path[0]) ? sr_ini_get_stamp(ic->rescue_path, &cur) : 0;
            ic->rescue_retry->count = 0;
            *ic->rescue_pending_ms = 0ULL;
            *ic->rescue_has_stamp = got;
            *ic->rescue_stamp = cur;
            changed = (rc > 0) ? 1 : 0;
            if (changed) {
                unsigned int i;
                for (i = 0u; i < ic->eng->mod_count; i++) {
                    if (ic->eng->mod_status[i] != SR_MOD_OK || !ic->eng->mod_committed[i] ||
                        !ic->eng->mods[i]->on_reload)
                        continue;
                    SetLastError(ERROR_SUCCESS);
                    int mod_ok = ic->eng->mods[i]->on_reload(&ic->eng->host);
                    DWORD error = mod_ok ? ERROR_SUCCESS : GetLastError();
                    if (mod_ok) {
                        ok_cnt++;
                    } else {
                        sr_conflicts_event("reload_failed", ic->eng->mods[i]->name, error);
                        if (!fail_mod[0]) {
                            eng_copy_ascii(fail_mod, sizeof(fail_mod), ic->eng->mods[i]->name);
                            fail_err = error;
                        }
                    }
                    if (!sr_defaults_mode && ic->mw[i].active) {
                        ic->mw[i].pending_ms = 0ULL;
                        ic->mw[i].has_stamp = sr_ini_get_stamp(ic->mw[i].info.ini_path, &ic->mw[i].last_stamp);
                    }
                    if (ic->eng->mods[i]->on_flush_log) ic->eng->mods[i]->on_flush_log();
                }
                sr_trial_free();
                eng_refresh_watch_info(ic->eng, ic->mw, ic->any_watch_file, ic->any_reload, ic->any_toggle);
                sr_engine_broadcast_states(ic->eng);
                eng_emit_policy_settings();
                {
                    char msg[200], *mp = msg, *mend = msg + sizeof(msg) - 1u;
                    mp = eng_ps(mp, mend, "[INF][HOT][666] IPC rescue sync -> mode=");
                    mp = eng_pi(mp, mend, (int)sr_defaults_mode);
                    mp = eng_ps(mp, mend, " disable_mask=0x");
                    mp = eng_px32(mp, mend, sr_defaults_disable_mask);
                    mp = eng_ps(mp, mend, " reloaded=");
                    mp = eng_pi(mp, mend, (int)ok_cnt);
                    *mp = 0;
                    eng_log_line(msg);
                    sr_log_flush_buffers();
                }
                ok = !fail_mod[0];
                reason = ok ? "ok" : "reload_failed";
            } else {
                sr_trial_free();
                ok = 1;
                reason = "unchanged";
            }
        }
        ep = extra;
        eend = extra + sizeof(extra) - 1u;
        ep = eng_ps(ep, eend, "\"changed\":");
        ep = eng_ps(ep, eend, changed ? "true" : "false");
        ep = eng_ps(ep, eend, ",\"reloaded\":");
        ep = eng_pu64_dec(ep, eend, (ULONGLONG)ok_cnt);
        ep = eng_ps(ep, eend, ",\"reason\":\"");
        ep = sr_ipc_json_escape(ep, eend, reason);
        ep = eng_ps(ep, eend, "\",\"failed_mod\":\"");
        ep = sr_ipc_json_escape(ep, eend, fail_mod);
        ep = eng_ps(ep, eend, "\",\"error\":");
        ep = eng_pu64_dec(ep, eend, (ULONGLONG)fail_err);
        *ep = 0;
        return eng_ipc_format_response(ic, "rescue_sync", seq, ok, extra, out, cap);
    }
    return 0u;
}

static void eng_watch_loop(SrEngineState *eng)
{
    enum { ENG_MAX_DIRS = SR_ENGINE_MAX_MODS + 1 };
    EngModWatch mw[SR_ENGINE_MAX_MODS];
    EngDirWatch dw[ENG_MAX_DIRS];
    unsigned int dw_cnt = 0u;
    unsigned int any_watch_file = 0u, any_reload = 0u, any_toggle = 0u;
    unsigned int i, d;
    ULONGLONG last_poll_ms = 0ULL;
    WCHAR rescue_path[MAX_PATH] = { 0 };
    int rescue_dir_slot = -1;
    SrIniStamp rescue_stamp = { 0 };
    SrIniRetry rescue_retry = { 0 };
    int rescue_has_stamp = 0;
    ULONGLONG rescue_pending_ms = 0ULL;
    HMODULE u32;
    PFN_SrGetForegroundWindow pfn_fg = NULL;
    PFN_SrGetWindowThreadProcessId pfn_pid = NULL;
    PFN_SrGetAsyncKeyState pfn_key = NULL;
    int prev_reload = 0, prev_f12 = 0;

    memset(mw, 0, sizeof(mw));
    memset(dw, 0, sizeof(dw));
    for (i = 0u; i < (unsigned int)ENG_MAX_DIRS; i++)
        dw[i].h_dir = INVALID_HANDLE_VALUE;

    for (i = 0u; i < eng->mod_count; i++) {
        mw[i].dir_slot = -1;
        if (eng->mod_status[i] != SR_MOD_OK || !eng->mod_committed[i]) continue;
        if (!eng->mods[i]->get_watch_info || !eng->mods[i]->get_watch_info(&mw[i].info)) continue;
        mw[i].active = 1;
        mw[i].has_stamp = sr_ini_get_stamp(mw[i].info.ini_path, &mw[i].last_stamp);
        if (mw[i].info.reload_vk) any_reload = 1u;
        if (mw[i].info.toggle_vk) any_toggle = 1u;

        if (mw[i].info.watch_file) any_watch_file = 1u;

        if (mw[i].info.ini_dir && mw[i].info.ini_dir[0]) {
            int found_slot = -1;
            for (d = 0u; d < dw_cnt; d++) {
                if (eng_wstr_eq_ci(dw[d].dir_path, mw[i].info.ini_dir)) {
                    found_slot = (int)d;
                    break;
                }
            }
            if (found_slot < 0 && dw_cnt < (unsigned int)ENG_MAX_DIRS) {
                HANDLE h_dir = CreateFileW(mw[i].info.ini_dir, FILE_LIST_DIRECTORY,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
                if (h_dir != INVALID_HANDLE_VALUE) {
                    HANDLE h_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
                    if (h_evt) {
                        dw[dw_cnt].dir_path = mw[i].info.ini_dir;
                        dw[dw_cnt].h_dir = h_dir;
                        dw[dw_cnt].h_evt = h_evt;
                        found_slot = (int)dw_cnt;
                        dw_cnt++;
                    } else {
                        CloseHandle(h_dir);
                    }
                }
            }
            mw[i].dir_slot = found_slot;
        }
    }

    if (!eng->host.offline_test && !sr_live_layout.runtime_missing && sr_live_layout.runtime[0]) {
        const WCHAR rname[] = L"\\SR_Defaults.v2";
        size_t rn = wcslen(sr_live_layout.runtime);
        if (rn + sizeof(rname) / sizeof(WCHAR) <= MAX_PATH) {
            int found_slot = -1;
            memcpy(rescue_path, sr_live_layout.runtime, rn * sizeof(WCHAR));
            memcpy(rescue_path + rn, rname, sizeof(rname));
            rescue_has_stamp = sr_ini_get_stamp(rescue_path, &rescue_stamp);
            for (d = 0u; d < dw_cnt; d++) {
                if (eng_wstr_eq_ci(dw[d].dir_path, sr_live_layout.runtime)) {
                    found_slot = (int)d;
                    break;
                }
            }
            if (found_slot < 0 && dw_cnt < (unsigned int)ENG_MAX_DIRS) {
                HANDLE h_dir = CreateFileW(sr_live_layout.runtime, FILE_LIST_DIRECTORY,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
                if (h_dir != INVALID_HANDLE_VALUE) {
                    HANDLE h_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
                    if (h_evt) {
                        dw[dw_cnt].dir_path = sr_live_layout.runtime;
                        dw[dw_cnt].h_dir = h_dir;
                        dw[dw_cnt].h_evt = h_evt;
                        found_slot = (int)dw_cnt;
                        dw_cnt++;
                    } else {
                        CloseHandle(h_dir);
                    }
                }
            }
            rescue_dir_slot = found_slot;
        }
    }

    u32 = GetModuleHandleW(L"user32.dll");
    if (!u32) u32 = LoadLibraryW(L"user32.dll");
    if (u32) {
        pfn_fg = (PFN_SrGetForegroundWindow)(void *)GetProcAddress(u32, "GetForegroundWindow");
        pfn_pid = (PFN_SrGetWindowThreadProcessId)(void *)GetProcAddress(u32, "GetWindowThreadProcessId");
        pfn_key = (PFN_SrGetAsyncKeyState)(void *)GetProcAddress(u32, "GetAsyncKeyState");
    }

    eng_log_line("[INF][WATCH] unified async logger & watchdog active (Ctrl+F8=SR_Coop, "
                 "Ctrl+F9=reload, Ctrl+F10=240Hz, Ctrl+F11=SR_Tweaks, Ctrl+F12=Blackbox)");
    sr_engine_broadcast_states(eng);
    SrIpcServer ipc = { 0 };
    if (sr_ipc_open(&ipc, NULL)) {
        eng_log_line("[INF][IPC] named pipe v1 listening");
    } else {
        eng_log_line("[WRN][IPC] named pipe unavailable; running standalone");
    }
    EngIpcCtx ipc_ctx = { 0 };
    ipc_ctx.eng = eng;
    ipc_ctx.mw = mw;
    ipc_ctx.any_watch_file = &any_watch_file;
    ipc_ctx.any_reload = &any_reload;
    ipc_ctx.any_toggle = &any_toggle;
    ipc_ctx.rescue_path = rescue_path;
    ipc_ctx.rescue_stamp = &rescue_stamp;
    ipc_ctx.rescue_retry = &rescue_retry;
    ipc_ctx.rescue_has_stamp = &rescue_has_stamp;
    ipc_ctx.rescue_pending_ms = &rescue_pending_ms;
    ipc_ctx.boot_ms = GetTickCount64();

    while (__atomic_load_n(eng->host.stop_flag, __ATOMIC_ACQUIRE) == 0) {
        ULONGLONG now;
        HANDLE wait_evts[ENG_MAX_DIRS + 1];
        DWORD wait_cnt = 0u;
        unsigned int evt_to_dw[ENG_MAX_DIRS + 1];
        DWORD ipc_wait_slot = (DWORD)-1;

        for (d = 0u; d < dw_cnt; d++) {
            if (dw[d].h_dir != INVALID_HANDLE_VALUE && !dw[d].armed) {
                DWORD bytes_ret = 0;
                memset(&dw[d].ov, 0, sizeof(dw[d].ov));
                dw[d].ov.hEvent = dw[d].h_evt;
                ResetEvent(dw[d].h_evt);
                if (ReadDirectoryChangesW(dw[d].h_dir, dw[d].buf, (DWORD)sizeof(dw[d].buf), FALSE,
                                          FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME |
                                              FILE_NOTIFY_CHANGE_SIZE,
                                          &bytes_ret, &dw[d].ov, NULL)) {
                    dw[d].armed = 1;
                } else {
                    CloseHandle(dw[d].h_dir);
                    dw[d].h_dir = INVALID_HANDLE_VALUE;
                    CloseHandle(dw[d].h_evt);
                    dw[d].h_evt = NULL;
                }
            }
            if (dw[d].armed && dw[d].h_evt) {
                evt_to_dw[wait_cnt] = d;
                wait_evts[wait_cnt++] = dw[d].h_evt;
            }
        }
        {
            HANDLE ipc_evt = sr_ipc_wait_handle(&ipc);
            if (ipc_evt) {
                ipc_wait_slot = wait_cnt;
                evt_to_dw[wait_cnt] = (unsigned int)ENG_MAX_DIRS;
                wait_evts[wait_cnt++] = ipc_evt;
            }
        }

        if (wait_cnt > 0u) {
            DWORD wr = WaitForMultipleObjects(wait_cnt, wait_evts, FALSE, 50u);
            if (__atomic_load_n(eng->host.stop_flag, __ATOMIC_ACQUIRE) != 0) break;
            if (wr >= WAIT_OBJECT_0 && wr < WAIT_OBJECT_0 + wait_cnt) {
                DWORD slot_idx = wr - WAIT_OBJECT_0;
                if (slot_idx == ipc_wait_slot) {
                    sr_ipc_poll(&ipc, eng_ipc_on_command, &ipc_ctx);
                } else {
                    unsigned int hit_slot = evt_to_dw[slot_idx];
                    DWORD nb = 0;
                    if (GetOverlappedResult(dw[hit_slot].h_dir, &dw[hit_slot].ov, &nb, FALSE) && nb > 0u) {
                        const BYTE *ptr = dw[hit_slot].buf;
                        for (;;) {
                            const FILE_NOTIFY_INFORMATION *fni = (const FILE_NOTIFY_INFORMATION *)ptr;
                            unsigned int fn_chars = (unsigned int)(fni->FileNameLength / sizeof(WCHAR));
                            if (rescue_dir_slot == (int)hit_slot &&
                                (sr_wname_eq_ci(fni->FileName, fn_chars, L"SR_Defaults.v2") ||
                                 sr_wname_eq_ci(fni->FileName, fn_chars, L"SR_Switch.v2"))) {
                                rescue_pending_ms = GetTickCount64() + 180ULL;
                            }
                            if (!sr_defaults_mode) {
                                for (i = 0u; i < eng->mod_count; i++) {
                                    if (mw[i].active && mw[i].info.watch_file && mw[i].dir_slot == (int)hit_slot &&
                                        mw[i].info.ini_name &&
                                        sr_wname_eq_ci(fni->FileName, fn_chars, mw[i].info.ini_name)) {
                                        mw[i].pending_ms = GetTickCount64() + 180ULL;
                                    }
                                }
                            }
                            if (!fni->NextEntryOffset) break;
                            ptr += fni->NextEntryOffset;
                        }
                    }
                    dw[hit_slot].armed = 0;
                }
            }
        } else {
            Sleep(50u);
            if (__atomic_load_n(eng->host.stop_flag, __ATOMIC_ACQUIRE) != 0) break;
        }
        sr_ipc_poll(&ipc, eng_ipc_on_command, &ipc_ctx);

        /* Fallback stamp polling every 500ms */
        now = GetTickCount64();
        if (now >= last_poll_ms + 500ULL) {
            last_poll_ms = now;
            if (rescue_path[0] && rescue_pending_ms == 0ULL) {
                SrIniStamp cur = { 0 };
                int got = sr_ini_get_stamp(rescue_path, &cur);
                if (got != rescue_has_stamp || (got && sr_ini_stamp_changed(&rescue_stamp, &cur))) {
                    rescue_pending_ms = now + 180ULL;
                }
            }
            if (!sr_defaults_mode && any_watch_file) {
                for (i = 0u; i < eng->mod_count; i++) {
                    SrIniStamp cur;
                    if (!mw[i].active || !mw[i].info.watch_file || mw[i].pending_ms != 0ULL) continue;
                    if (sr_ini_get_stamp(mw[i].info.ini_path, &cur) &&
                        (!mw[i].has_stamp || sr_ini_stamp_changed(&mw[i].last_stamp, &cur))) {
                        mw[i].pending_ms = now + 180ULL;
                    }
                }
            }
        }

        /* Process debounced live SR_Defaults.v2 rescue hot-reload */
        now = GetTickCount64();
        if (rescue_path[0] && rescue_pending_ms != 0ULL && now >= rescue_pending_ms) {
            SrIniStamp cur = { 0 };
            int got = sr_ini_get_stamp(rescue_path, &cur);
            rescue_pending_ms = 0ULL;
            if (got != rescue_has_stamp || (got && sr_ini_stamp_changed(&rescue_stamp, &cur))) {
                int rc = sr_defaults_reload_live();
                if (rc < 0) {
                    rescue_pending_ms = sr_ini_retry_after(&rescue_retry, &cur, ERROR_SHARING_VIOLATION, now);
                } else {
                    rescue_retry.count = 0;
                    rescue_has_stamp = got;
                    rescue_stamp = cur;
                    if (rc > 0) {
                        char msg[200], *p, *end;
                        unsigned int ok_cnt = 0u;
                        for (i = 0u; i < eng->mod_count; i++) {
                            if (eng->mod_status[i] != SR_MOD_OK || !eng->mod_committed[i] || !eng->mods[i]->on_reload)
                                continue;
                            if (eng->mods[i]->on_reload(&eng->host)) ok_cnt++;
                            if (!sr_defaults_mode && mw[i].active) {
                                mw[i].pending_ms = 0ULL;
                                mw[i].has_stamp = sr_ini_get_stamp(mw[i].info.ini_path, &mw[i].last_stamp);
                            }
                            if (eng->mods[i]->on_flush_log) eng->mods[i]->on_flush_log();
                        }
                        sr_trial_free();
                        eng_refresh_watch_info(eng, mw, &any_watch_file, &any_reload, &any_toggle);
                        sr_engine_broadcast_states(eng);
                        eng_emit_policy_settings();
                        p = msg;
                        end = msg + sizeof(msg) - 1u;
                        p = eng_ps(p, end, "[INF][HOT][666] live rescue reload -> mode=");
                        p = eng_pi(p, end, (int)sr_defaults_mode);
                        p = eng_ps(p, end, " disable_mask=0x");
                        p = eng_px32(p, end, sr_defaults_disable_mask);
                        p = eng_ps(p, end, " reloaded=");
                        p = eng_pi(p, end, (int)ok_cnt);
                        *p = 0;
                        eng_log_line(msg);
                        sr_log_flush_buffers();
                    }
                }
            }
        }

        /* Process debounced auto INI reloads (normal mode only) */
        now = GetTickCount64();
        for (i = 0u; !sr_defaults_mode && i < eng->mod_count; i++) {
            SrIniStamp cur;
            int got;
            if (!mw[i].active || !mw[i].info.watch_file || mw[i].pending_ms == 0ULL || now < mw[i].pending_ms) {
                continue;
            }
            mw[i].pending_ms = 0ULL;
            got = sr_ini_get_stamp(mw[i].info.ini_path, &cur);
            if (got && (!mw[i].has_stamp || sr_ini_stamp_changed(&mw[i].last_stamp, &cur))) {
                char msg[160], *p, *end;
                int ok = 0;
                SetLastError(ERROR_SUCCESS);
                if (eng->mods[i]->on_reload) ok = eng->mods[i]->on_reload(&eng->host);
                DWORD error = ok ? ERROR_SUCCESS : GetLastError();
                if (!ok) sr_conflicts_event("reload_failed", eng->mods[i]->name, error);
                mw[i].pending_ms = sr_ini_retry_after(&mw[i].retry, &cur, error, GetTickCount64());
                if (!mw[i].pending_ms) {
                    mw[i].last_stamp = cur;
                    mw[i].has_stamp = 1;
                }
                eng_broadcast_peer_state(eng, eng->mods[i]->name, eng_module_active(eng, i));
                if (ok) eng_refresh_watch_info(eng, mw, &any_watch_file, &any_reload, &any_toggle);
                if (ok && mw[i].info.beep_on_ok) Beep(660u, 50u);
                p = msg;
                end = msg + sizeof(msg) - 1u;
                p = eng_ps(p, end, "[INF][HOT] auto-reload ");
                p = eng_ps(p, end, eng->mods[i]->name);
                p = eng_ps(p, end, ok ? " -> ok" : " -> FAILED");
                *p = 0;
                eng_log_line(msg);
                if (eng->mods[i]->on_flush_log) eng->mods[i]->on_flush_log();
            }
        }

        int capture_requested = 0;
        /* Foreground hotkeys */
        if (pfn_key) {
            int fg = sr_is_game_foreground(pfn_fg, pfn_pid);
            int ctrl_down = (fg && (pfn_key(VK_CONTROL) & 0x8000)) ? 1 : 0;
            int cur_reload = (any_reload && fg && (pfn_key(VK_F9) & 0x8000)) ? 1 : 0;
            int cur_f12 = (fg && (pfn_key(VK_F12) & 0x8000)) ? 1 : 0;

            if (!sr_defaults_mode && ctrl_down && cur_reload && !prev_reload) {
                int do_beep = 0, any_ok = 0;
                for (i = 0u; i < eng->mod_count; i++) {
                    SrIniStamp cur;
                    if (!mw[i].active || !mw[i].info.reload_vk || !eng->mods[i]->on_reload) continue;
                    int got = sr_ini_get_stamp(mw[i].info.ini_path, &cur);
                    SetLastError(ERROR_SUCCESS);
                    int ok = eng->mods[i]->on_reload(&eng->host);
                    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
                    if (!ok) sr_conflicts_event("reload_failed", eng->mods[i]->name, error);
                    if (got) {
                        mw[i].retry.count = 0;
                        mw[i].pending_ms =
                            mw[i].info.watch_file ? sr_ini_retry_after(&mw[i].retry, &cur, error, GetTickCount64()) : 0;
                        mw[i].last_stamp = cur;
                        mw[i].has_stamp = !mw[i].pending_ms;
                    }
                    if (ok) {
                        any_ok = 1;
                        if (mw[i].info.beep_on_ok) do_beep = 1;
                    }
                    if (eng->mods[i]->on_flush_log) eng->mods[i]->on_flush_log();
                }
                if (any_ok) {
                    eng_refresh_watch_info(eng, mw, &any_watch_file, &any_reload, &any_toggle);
                    sr_engine_broadcast_states(eng);
                }
                if (any_ok && do_beep) Beep(660u, 50u);
                eng_log_line("[INF][HOT] Ctrl+F9 serial reload completed");
            }
            prev_reload = cur_reload;

            if (!sr_defaults_mode && any_toggle) {
                for (i = 0u; i < eng->mod_count; i++) {
                    int vk = mw[i].active ? mw[i].info.toggle_vk : 0;
                    int cur_tog = (fg && vk && (pfn_key(vk) & 0x8000)) ? 1 : 0;
                    if (ctrl_down && cur_tog && !mw[i].prev_toggle && eng->mods[i]->on_toggle) {
                        DWORD beep_hz = 880u;
                        int ok = eng->mods[i]->on_toggle(&eng->host, &beep_hz);
                        char msg[160], *p, *end;
                        if (ok && mw[i].info.beep_on_ok && beep_hz) Beep(beep_hz, 60u);
                        p = msg;
                        end = msg + sizeof(msg) - 1u;
                        p = eng_ps(p, end, "[INF][HOT] Ctrl+");
                        p = eng_ps(p, end,
                                   vk == VK_F8 ? "F8 " : (vk == VK_F10 ? "F10 " : (vk == VK_F11 ? "F11 " : "KEY ")));
                        p = eng_ps(p, end, eng->mods[i]->name);
                        p = eng_ps(p, end, ok ? ((beep_hz == 440u) ? " -> OFF" : " -> ON") : " -> FAILED");
                        *p = 0;
                        eng_log_line(msg);
                        if (ok) {
                            eng_broadcast_peer_state(eng, eng->mods[i]->name, eng_module_active(eng, i));
                        }
                        if (eng->mods[i]->on_flush_log) eng->mods[i]->on_flush_log();
                    }
                    mw[i].prev_toggle = cur_tog;
                }
            }

            if (ctrl_down && cur_f12 && !prev_f12) capture_requested = 1;
            prev_f12 = cur_f12;
        } else {
            prev_reload = 0;
            prev_f12 = 0;
            for (i = 0u; i < eng->mod_count; i++)
                mw[i].prev_toggle = 0;
        }

        if (capture_requested) {
            eng_exec_capture_manual(&ipc_ctx);
        }

        /* Drain async logs + poll timed anomaly blackbox exports + module ticks */
        sr_log_drain();
        now = GetTickCount64();
        sr_log_report_limits();
        sr_conflicts_poll(now);
        sr_bb_poll_export(sr_log_get_anomalies_dir(), now, NULL, 0u);
        for (i = 0u; i < eng->mod_count; i++) {
            if (eng->mod_status[i] == SR_MOD_OK && eng->mod_committed[i] && eng->mods[i]->on_tick) {
                eng->mods[i]->on_tick(&eng->host, now);
            }
        }
    }

    sr_ipc_close(&ipc);
    for (d = 0u; d < dw_cnt; d++) {
        if (dw[d].armed && dw[d].h_dir != INVALID_HANDLE_VALUE) {
            CancelIo(dw[d].h_dir);
            if (dw[d].h_evt) WaitForSingleObject(dw[d].h_evt, 100u);
        }
        if (dw[d].h_evt) CloseHandle(dw[d].h_evt);
        if (dw[d].h_dir != INVALID_HANDLE_VALUE) CloseHandle(dw[d].h_dir);
    }
}

/* ------------------------------------------------------------------ */
/* Public Live & Offline Entrypoints                                  */
/* ------------------------------------------------------------------ */
int sr_engine_run_live(HMODULE self_mod, const SrModule *const *mods, unsigned int mod_count, volatile LONG *stop_flag)
{
    SrEngineState eng;
    unsigned char *base;
    unsigned int i;
    char line[256], *p, *end;

    OutputDebugStringW(L"SR: engine worker started");
    Sleep(150u);
    WCHAR bin[MAX_PATH], image[MAX_PATH];
    DWORD n = GetModuleFileNameW(self_mod, image, MAX_PATH);
    if (!n || n >= MAX_PATH || !dir_of_module(NULL, bin, MAX_PATH)) {
        OutputDebugStringW(L"SR: cannot read complete game or engine path");
        return 0;
    }
    OutputDebugStringW(image);
    if (!sr_layout_resolve(bin, image, &sr_live_layout)) return 0;
    OutputDebugStringW(L"SR: engine layout accepted");
    sr_launch_attempt(&sr_live_layout);
    if (!sr_log_init(NULL)) OutputDebugStringW(L"SR: boot log unavailable, continuing");
    sr_conflicts_start(bin);
    sr_bb_observe(sr_conflicts_event);
    sr_bb_reset();
    sr_log_install_crash_handler(sr_bb_dump_recent_to_handle);

    eng_sort_mods(&eng, mods, mod_count);
    p = line;
    end = line + sizeof(line) - 1u;
    p = eng_ps(p, end, "SR_Engine v" SR_ENGINE_VER " (build=" SR_BUILD_ID ") starting (modules=");
    for (i = 0u; i < eng.mod_count; i++) {
        if (i > 0u) p = eng_ps(p, end, ", ");
        p = eng_ps(p, end, eng.mods[i]->name);
    }
    p = eng_ps(p, end, ")");
    *p = 0;
    eng_log_line(line);

    base = (unsigned char *)GetModuleHandleW(NULL);
    if (!base) {
        eng_log_line("ABORT: GetModuleHandleW(NULL) failed.");
        sr_conflicts_event("abort", "missing_image", 0);
        sr_log_remove_crash_handler();
        sr_log_shutdown();
        return 0;
    }

    eng.host.self_mod = self_mod;
    eng.host.base = base;
    eng.host.img = image_size(base);
    eng.host.timedout = 0;
    eng.host.offline_test = 0;
    eng.host.stop_flag = stop_flag;

    sr_engine_log_path("SR_Engine", image);
    eng_log_boot_env(base, eng.host.img);

    if (eng_check_legacy_plugin_conflict(self_mod)) {
        sr_conflicts_event("abort", "standalone_detected", 0);
        sr_log_remove_crash_handler();
        sr_log_shutdown();
        return 0;
    }

    if (!eng_run_pipeline(&eng, 0, 1, NULL, 0u)) {
        sr_conflicts_event("abort", "initialization", 0);
        sr_log_remove_crash_handler();
        sr_log_shutdown();
        return 0;
    }

    sr_log_rearm_crash_handler();
    eng_log_line("[INF][WATCH] crash handler re-armed (UEF + fatal-only VEH)");

    for (i = 0; i < eng.mod_count; ++i)
        sr_conflicts_event(eng.mod_committed[i] ? "initialized" : "skipped", eng.mods[i]->name,
                           (unsigned)eng.mod_status[i]);
    sr_log_report_limits();
    eng_emit_policy_settings();
    sr_conflicts_event("ready", "module_initialization_complete", eng.mod_count);
    OutputDebugStringW(L"SR: module initialization complete");
    eng_watch_loop(&eng);
    sr_conflicts_event("end", "watchdog_stop", 0);
    eng_shutdown_all(&eng);
    sr_log_remove_crash_handler();
    sr_log_shutdown();
    return 1;
}

int sr_engine_offline_start(SrEngineState *eng, unsigned char *base, unsigned int img, const SrModule *const *mods,
                            unsigned int mod_count, char *err, unsigned int errn)
{
    if (!eng || !base || !img) return 0;
    eng_sort_mods(eng, mods, mod_count);
    eng->host.self_mod = NULL;
    eng->host.base = base;
    eng->host.img = img;
    eng->host.timedout = 0;
    eng->host.offline_test = 1;
    eng->host.stop_flag = NULL;
    return eng_run_pipeline(eng, 1, 0, err, errn);
}

int sr_engine_offline_collect_ranges(const SrEngineState *eng, SrPatchRange *out, unsigned int cap,
                                     unsigned int *out_cnt)
{
    unsigned int total = 0u, i;
    if (out_cnt) *out_cnt = 0u;
    if (!eng || !out || !cap) return 0;
    for (i = 0u; i < eng->mod_count; i++) {
        const SrModule *m = eng->mods[i];
        if (eng->mod_status[i] != SR_MOD_OK || !eng->mod_prepared[i]) continue;
        if (m->export_patch_ranges && total < cap) {
            total += m->export_patch_ranges(out + total, cap - total);
        }
    }
    if (out_cnt) *out_cnt = total;
    return 1;
}

unsigned sr_engine_offline_format_status(SrEngineState *eng, char *out, unsigned cap)
{
    EngModWatch mw[SR_ENGINE_MAX_MODS];
    EngIpcCtx ic;
    unsigned int i;
    if (!eng || !out || cap < 64u) return 0u;
    memset(mw, 0, sizeof(mw));
    memset(&ic, 0, sizeof(ic));
    for (i = 0u; i < eng->mod_count; i++) {
        mw[i].dir_slot = -1;
        if (eng->mod_status[i] != SR_MOD_OK || !eng->mod_committed[i]) continue;
        if (!eng->mods[i]->get_watch_info || !eng->mods[i]->get_watch_info(&mw[i].info)) continue;
        mw[i].active = 1;
    }
    ic.eng = eng;
    ic.mw = mw;
    ic.boot_ms = GetTickCount64();
    return eng_ipc_format_response(&ic, "status", 1u, 1, NULL, out, cap);
}

void sr_engine_offline_shutdown(SrEngineState *eng)
{
    if (!eng) return;
    eng_shutdown_all(eng);
}
