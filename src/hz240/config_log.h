#ifndef HZ240_CONFIG_LOG_H
#define HZ240_CONFIG_LOG_H

/* ------------------------------------------------------------------ */
/* runtime non-config globals (config fields in hz240_cfg_gen.h)      */
/* ------------------------------------------------------------------ */
static WCHAR g_exe_dir[MAX_PATH];
static WCHAR g_ini_path[MAX_PATH + 16];
static WCHAR g_ini_dir[MAX_PATH];
static WCHAR g_ini_name[64];
#ifndef SR_ENGINE_MODULE
static WCHAR g_log_path[MAX_PATH + 16];
static HANDLE g_log = INVALID_HANDLE_VALUE;
#endif
static HMODULE g_self_mod;
static float g_cam_fp_keep = 0.840896415f;
static float g_cam_fp_alpha = 0.159103585f;
static volatile uint32_t *g_phys_step_ptr = NULL; /* points to mem.state->phys_step */
static volatile LONG g_body_dig_logged = 0;
static volatile LONG g_trace_lines;
static volatile LONG g_240_trace_lock;
static char g_legacy_ini_warn[320];
typedef struct {
    uintptr_t veh;
    ULONGLONG last_ms;
} Trace240Slot;
#define TRACE240_SLOT_CAP 32
static Trace240Slot g_240_trace_slots[TRACE240_SLOT_CAP];

static inline void hz_all_reset_defaults(void)
{
    hz_cfg_reset_defaults();
    g_cam_fp_keep = 0.840896415f;
    g_cam_fp_alpha = 0.159103585f;
}

#define cfg_reset_defaults hz_all_reset_defaults
#define parse_ini hz_parse_ini

static int active_substeps(void)
{
    int n = g_on[G_CORE] ? (g_physics_hz / 60) : 1;
    if (n < 1) n = 1;
    if (n > 6) n = 6;
    return n;
}

static int active_microsteps(void)
{
    return (active_substeps() >= 2) ? 2 : 4;
}

static float active_b2_cap(void)
{
    int n = active_substeps();
    if (n <= 1) return 10.0f;
    float rhs_norm = 4.0f / (float)(n * active_microsteps());
    return g_on[G_CONTACT_REC] ? 0.95f / rhs_norm : 0.95f;
}

static int substep_cap_active(void)
{
    int cap = 3 * active_substeps();
    return g_on[G_CORE] && g_max_substeps > 0 && g_max_substeps < cap;
}

/* ------------------------------------------------------------------ */
/* logging (shared primitives in sr_common.h)                          */
/* ------------------------------------------------------------------ */
#ifdef SR_ENGINE_MODULE
static void log_open(void)
{
}
static void log_close(void)
{
}
static void log_write(const char *s, unsigned int n)
{
    if (g_log_on) sr_log_push(SR_LOG_CH_HZ240, 0, s, n);
}
static void log_line(const char *msg)
{
    if (g_log_on) sr_log_push_ts(SR_LOG_CH_HZ240, 0, msg);
}
#else
static volatile LONG g_log_lock;

static void log_open(void)
{
    sr_log_open(&g_log, g_log_path, g_log_on);
}
static void log_close(void)
{
    sr_log_close(&g_log, &g_log_lock);
}
static void log_write(const char *s, unsigned int n)
{
    sr_log_write(&g_log, &g_log_lock, s, n);
}
static void log_line(const char *msg)
{
    sr_log_line(&g_log, &g_log_lock, msg);
}
#endif

static void log_module_path(const char *label, HMODULE mod)
{
    WCHAR mw[MAX_PATH];
    DWORD mn;
    if (!mod) return;
    mn = GetModuleFileNameW(mod, mw, MAX_PATH);
    if (mn > 0 && mn < MAX_PATH) {
        char u8[MAX_PATH * 4];
        int n = WideCharToMultiByte(CP_UTF8, 0, mw, -1, u8, (int)sizeof(u8), NULL, NULL);
        if (n > 0) {
            char buf[MAX_PATH * 4 + 32];
            char *p = buf;
            p = ps(p, label);
            p = ps(p, ": ");
            p = ps(p, u8);
            log_write(buf, (unsigned int)(p - buf));
        }
    }
}

/* ------------------------------------------------------------------ */
/* INI load/save (schema parser & defaults in hz240_cfg_gen.h)         */
/* ------------------------------------------------------------------ */
static void write_default_ini(void)
{
    if (!sr_ini_create_default_localized(g_ini_path, g_default_ini, (DWORD)(sizeof(g_default_ini) - 1),
                                         g_default_ini_en, (DWORD)(sizeof(g_default_ini_en) - 1)))
        OutputDebugStringW(L"SR: cannot publish missing INI, using memory defaults");
}

static int load_ini_ex(int is_hot_reload)
{
    DWORD n;
    int missing;
    char reason[128];
    char *buf = sr_ini_read_snapshot(g_ini_path, &n, is_hot_reload, &missing);
    if (!is_hot_reload) g_legacy_ini_warn[0] = 0;
    if (!buf) {
        if (is_hot_reload) {
            DWORD error = GetLastError();
            log_line("[HotReload] INI unavailable or incomplete, keeping active configuration");
            SetLastError(error);
            return 0;
        }
        hz_all_reset_defaults();
        if (missing) write_default_ini();
        hz_parse_ini(g_default_ini, (DWORD)(sizeof(g_default_ini) - 1));
        hz_cfg_apply_constraints();
        return 1;
    }
    if (sr_hz240_detect_legacy_ini(buf, n, reason, (unsigned int)sizeof(reason))) {
        HeapFree(GetProcessHeap(), 0, buf);
        if (is_hot_reload) {
            char warn[320], *wp = warn, *wend = warn + sizeof(warn) - 1u;
            wp = sr_ini_bappend(wp, wend, "[WRN][CFG] hot-reload rejected legacy 1.x 240Hz.ini (");
            wp = sr_ini_bappend(wp, wend, reason);
            wp = sr_ini_bappend(wp, wend, "); keeping current active config");
            *wp = 0;
            log_line(warn);
#ifdef SR_ENGINE_MODULE
            sr_log_push_ts(SR_LOG_CH_BOOT, 0, warn);
            sr_log_drain();
#endif
            return 0;
        }
        {
            char *wp = g_legacy_ini_warn, *wend = g_legacy_ini_warn + sizeof(g_legacy_ini_warn) - 1u;
            wp = sr_ini_bappend(wp, wend, "[WRN][CFG] legacy 1.x 240Hz.ini intercepted (");
            wp = sr_ini_bappend(wp, wend, reason);
            wp = sr_ini_bappend(wp, wend, "); INI untouched, using in-memory defaults");
            *wp = 0;
        }
        hz_all_reset_defaults();
        hz_parse_ini(g_default_ini, (DWORD)(sizeof(g_default_ini) - 1));
        hz_cfg_apply_constraints();
        return 1;
    }

    if (is_hot_reload) {
        int valid = hz_parse_hot_ini(buf, n);
        HeapFree(GetProcessHeap(), 0, buf);
        if (!valid) {
            log_line("[HotReload] Invalid Enabled or no valid keys, keeping active configuration");
            SetLastError(ERROR_INVALID_DATA);
            return 0;
        }
    } else {
        hz_all_reset_defaults();
        hz_parse_ini(buf, n);
        HeapFree(GetProcessHeap(), 0, buf);
    }
    hz_cfg_apply_constraints();

    if (g_contact_bounce_scale < 0.50f || g_wheel_impulse_scale < 0.50f || g_water_drag < 0.50f || g_mud_drag < 0.50f ||
        g_wheel_water_scale < 0.50f || g_wheel_mud_scale < 0.50f) {
        char warn[320], *wp = warn, *wend = warn + sizeof(warn) - 1u;
        int first = 1;
        wp = sr_ini_bappend(wp, wend, "[WRN][CFG] low 240Hz scale (<0.50) active:");
        if (g_contact_bounce_scale < 0.50f && (size_t)(wend - wp) > 30u) {
            wp = sr_ini_bappend(wp, wend, first ? " ContactBounceScale=" : ", ContactBounceScale=");
            wp = pf2(wp, g_contact_bounce_scale);
            first = 0;
        }
        if (g_wheel_impulse_scale < 0.50f && (size_t)(wend - wp) > 30u) {
            wp = sr_ini_bappend(wp, wend, first ? " WheelImpulseScale=" : ", WheelImpulseScale=");
            wp = pf2(wp, g_wheel_impulse_scale);
            first = 0;
        }
        if (g_water_drag < 0.50f && (size_t)(wend - wp) > 24u) {
            wp = sr_ini_bappend(wp, wend, first ? " WaterDrag=" : ", WaterDrag=");
            wp = pf2(wp, g_water_drag);
            first = 0;
        }
        if (g_mud_drag < 0.50f && (size_t)(wend - wp) > 24u) {
            wp = sr_ini_bappend(wp, wend, first ? " MudDrag=" : ", MudDrag=");
            wp = pf2(wp, g_mud_drag);
            first = 0;
        }
        if (g_wheel_water_scale < 0.50f && (size_t)(wend - wp) > 30u) {
            wp = sr_ini_bappend(wp, wend, first ? " WheelWaterScale=" : ", WheelWaterScale=");
            wp = pf2(wp, g_wheel_water_scale);
            first = 0;
        }
        if (g_wheel_mud_scale < 0.50f && (size_t)(wend - wp) > 30u) {
            wp = sr_ini_bappend(wp, wend, first ? " WheelMudScale=" : ", WheelMudScale=");
            wp = pf2(wp, g_wheel_mud_scale);
        }
        *wp = 0;
        if (is_hot_reload) {
            log_line(warn);
#ifdef SR_ENGINE_MODULE
            sr_log_push_ts(SR_LOG_CH_BOOT, 0, warn);
            sr_log_drain();
#endif
        } else {
            char *gp = g_legacy_ini_warn, *gend = g_legacy_ini_warn + sizeof(g_legacy_ini_warn) - 1u;
            gp = sr_ini_bappend(gp, gend, warn);
            *gp = 0;
        }
    }
    return 1;
}

static void load_ini(void)
{
    (void)load_ini_ex(0);
}

/* ------------------------------------------------------------------ */
/* paths                                                               */
/* ------------------------------------------------------------------ */
#include "../sr_core/sr_ini_location.h"

static void init_paths(void)
{
    WCHAR mod_dir[MAX_PATH];
    g_ini_path[0] = 0;
    if (!dir_of_module(NULL, g_exe_dir, MAX_PATH)) return;
#ifndef SR_ENGINE_MODULE
    join_w(g_log_path, sizeof(g_log_path) / sizeof(WCHAR), g_exe_dir, L"\\240Hz.log");
#endif
    if (g_self_mod && !dir_of_module(g_self_mod, mod_dir, MAX_PATH)) return;
    sr_select_ini(g_exe_dir, g_self_mod ? mod_dir : NULL, L"\\240Hz.ini", g_ini_dir, g_ini_path, g_ini_name);
}

static void log_startup_info(unsigned char *base, unsigned int img)
{
    char line[1600];
    char *p;

    p = line;
    p = ptime(p);
#ifdef SR_ENGINE_MODULE
    p = ps(p, "  240Hz plugin " PLUGIN_VER " (build=" SR_BUILD_ID ", SR_Engine module, scan-only, W^X)");
#else
    p = ps(p, "  240Hz plugin " PLUGIN_VER " (build=" SR_BUILD_ID ", scan-only, W^X)");
#endif
    log_write(line, (unsigned int)(p - line));
    p = line;
    p = ps(p, "exe dir: ");
    {
        char u8[MAX_PATH * 4];
        int n = WideCharToMultiByte(CP_UTF8, 0, g_exe_dir, -1, u8, (int)sizeof(u8), NULL, NULL);
        if (n > 0) p = ps(p, u8);
    }
    log_write(line, (unsigned int)(p - line));
    log_module_path("self", g_self_mod);
    {
        char u8[MAX_PATH * 4];
        int n = WideCharToMultiByte(CP_UTF8, 0, g_ini_path, -1, u8, (int)sizeof(u8), NULL, NULL);
        if (n > 0) {
            p = line;
            p = ps(p, "ini: ");
            p = ps(p, u8);
            log_write(line, (unsigned int)(p - line));
        }
    }
    if (g_legacy_ini_warn[0]) {
        log_line(g_legacy_ini_warn);
#ifdef SR_ENGINE_MODULE
        sr_log_push_ts(SR_LOG_CH_BOOT, 0, g_legacy_ini_warn);
        sr_log_drain();
#endif
    }
    {
        static const WCHAR *const mods_w[] = { L"CargoStrap.dll",    L"Cargo3x3_Safe.asi", L"240Hz.asi",
                                               L"SR_Tweaks.asi",     L"SR_Tweaks.dll",     L"SR_Coop.asi",
                                               L"NextGenTuning.asi", L"Gauges.asi",        L"SMT.asi",
                                               L"dinput8.dll",       L"dxgi.dll",          L"powrprof.dll",
                                               L"version.dll",       L"winmm.dll",         L"wintrust.dll" };
        static const char *const mods_a[] = { "CargoStrap.dll",    "Cargo3x3_Safe.asi", "240Hz.asi",
                                              "SR_Tweaks.asi",     "SR_Tweaks.dll",     "SR_Coop.asi",
                                              "NextGenTuning.asi", "Gauges.asi",        "SMT.asi",
                                              "dinput8.dll",       "dxgi.dll",          "powrprof.dll",
                                              "version.dll",       "winmm.dll",         "wintrust.dll" };
        static const unsigned char mods_log_path[] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1 };
        const unsigned int mod_cnt = (unsigned int)(sizeof(mods_w) / sizeof(mods_w[0]));
        HMODULE hms[sizeof(mods_w) / sizeof(mods_w[0])];
        unsigned int mi;
        int any = 0;
        p = line;
        p = ps(p, "co-loaded:");
        for (mi = 0; mi < mod_cnt; mi++) {
            hms[mi] = GetModuleHandleW(mods_w[mi]);
            if (hms[mi]) {
                *p++ = ' ';
                p = ps(p, mods_a[mi]);
                any = 1;
            }
        }
        if (!any) p = ps(p, " none");
        log_write(line, (unsigned int)(p - line));
        for (mi = 0; mi < mod_cnt; mi++) {
            if (hms[mi] && mods_log_path[mi]) log_module_path(mods_a[mi], hms[mi]);
        }
    }
    p = line;
    p = ps(p, "image base: ");
    p = px(p, (unsigned int)((uintptr_t)base >> 32), 8);
    *p++ = ':';
    p = px(p, (unsigned int)(uintptr_t)base, 8);
    p = ps(p, "  size: ");
    p = px(p, img, 8);
    p = ps(p, "  timestamp: ");
    p = px(p, image_timestamp(base), 8);
    log_write(line, (unsigned int)(p - line));

    p = line;
    p = ps(p, "mode: scan-only  physics_hz=");
    p = pu(p, (unsigned int)(g_on[G_CORE] ? g_physics_hz : 60));
    p = ps(p, " (N=");
    p = pu(p, (unsigned int)active_substeps());
    p = ps(p, ", micro=");
    p = pu(p, (unsigned int)active_microsteps());
    p = ps(p, ")");
    log_write(line, (unsigned int)(p - line));
    {
        int nsub = active_substeps();
        float inv_n = 1.0f / (float)nsub;
        float r_wxz = g_on[G_WATER] ? (60.0f * inv_n * g_water_drag) : 60.0f;
        float r_wy = g_on[G_WATER] ? (60.0f * inv_n * g_water_buoyancy) : 60.0f;
        float r_mxz = g_mud_on ? (60.0f * inv_n * g_mud_drag) : 60.0f;
        float r_my = g_mud_on ? (60.0f * inv_n * g_mud_support) : 60.0f;
        p = line;
        p = ps(p, "drag: water_on=");
        p = pu(p, (unsigned int)g_on[G_WATER]);
        p = ps(p, " water_xz=");
        p = pf2(p, g_water_drag);
        p = ps(p, " water_y=");
        p = pf2(p, g_water_buoyancy);
        p = ps(p, " (raw ");
        p = pf2(p, r_wxz);
        p = ps(p, "/");
        p = pf2(p, r_wy);
        p = ps(p, ")  mud_on=");
        p = pu(p, (unsigned int)g_mud_on);
        p = ps(p, " mud_xz=");
        p = pf2(p, g_mud_drag);
        p = ps(p, " mud_y=");
        p = pf2(p, g_mud_support);
        p = ps(p, " (raw ");
        p = pf2(p, r_mxz);
        p = ps(p, "/");
        p = pf2(p, r_my);
        p = ps(p, ")");
        log_write(line, (unsigned int)(p - line));
    }
    p = line;
    p = ps(p, "susp: strength=");
    p = pf2(p, g_susp_strength);
    p = ps(p, "  damping=");
    p = pf2(p, g_susp_damping);
    p = ps(p, "  b1_cap=");
    p = pf2(p, 1.00f);
    p = ps(p, "  b2_cap=");
    p = pf2(p, active_b2_cap());
    log_write(line, (unsigned int)(p - line));
    p = line;
    p = ps(p, "contact_rec: on=");
    p = pu(p, (unsigned int)g_on[G_CONTACT_REC]);
    p = ps(p, "  contact_bounce=");
    p = pf2(p, g_contact_bounce_scale);
    p = ps(p, "  limit_bounce=");
    p = pf2(p, g_limit_bounce_scale);
    p = ps(p, "  breakable=");
    p = pu(p, (unsigned int)g_on[G_BREAKABLE]);
    p = ps(p, "(");
    p = pf2(p, g_breakable_scale);
    p = ps(p, "x)");
    p = ps(p, "  cam_smooth=");
    p = pu(p, (unsigned int)g_on[G_CAMERA]);
    p = ps(p, "  wheel_imp=");
    p = pu(p, (unsigned int)g_on[G_WHEEL_IMP]);
    p = ps(p, "(");
    p = pf2(p, g_wheel_impulse_scale);
    p = ps(p, "x)");
    p = ps(p, "  body_dig=");
    p = pu(p, (unsigned int)g_on[G_BODY_DIG]);
    p = ps(p, "(");
    p = pf2(p, g_body_dig_impact_bypass);
    p = ps(p, ")");
    p = ps(p, "  max_substeps=");
    p = pu(p, (unsigned int)g_max_substeps);
    if (substep_cap_active()) {
        p = ps(p, "(");
        p = pf2(p, (float)(60 * active_substeps()) / (float)g_max_substeps);
        p = ps(p, "fps)");
    } else {
        p = ps(p, "(vanilla_20fps)");
    }
    log_write(line, (unsigned int)(p - line));
    hz_cfg_log_dump(log_write);
}

#endif /* HZ240_CONFIG_LOG_H */
