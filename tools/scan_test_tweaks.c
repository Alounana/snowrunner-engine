/*
 * Offline harness: map a SnowRunner exe as an image and run SR_Tweaks's
 * pattern scanner over it.  Build:
 *   zig cc -target x86_64-windows-gnu -O2 -o build/scan_test_tweaks.exe tools/scan_test_tweaks.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "../src/tweaks/tweaks_internal.h"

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

static const unsigned int expect_rva[S_COUNT] = { 0xA5AAD9,
                                                  0xA5A896,
                                                  0xC4350C,
                                                  0xD73C94,
                                                  0xA5A6AA,
                                                  0xAE44F1,
                                                  0xA5B06E,
                                                  0xC544AB,
                                                  0xD73DC0,
                                                  0xC42125,
                                                  0xAE17E0,
                                                  0xA773E1,
                                                  0xC41CC6,
                                                  0xC42466,
                                                  0xD68C12,
                                                  0x8620DD,
                                                  0xC43552,
                                                  0xADF62D,
                                                  0xADF68F,
                                                  0xB9ECEA,
                                                  0xD41853,
                                                  0xD7AF44,
                                                  0xD7AFA1,
                                                  0xADF272,
                                                  0xC42C84,
                                                  0xA5C3B0,
                                                  0xC42AFB,
                                                  0xC24042,
                                                  0xD4198C,
                                                  0xD73B54,
                                                  0xA18802,
                                                  0xD419A0,
                                                  0xC42C14,
                                                  0xC41B2A,
                                                  0xC42C4E,
                                                  0xD6B9CD,
                                                  0xA5AFEE,
                                                  0xC6FCA5,
                                                  0xC55578,
                                                  0x3AC52E,
                                                  0x3AC1D0,
                                                  0xC543D9,
                                                  0x194A90D,
                                                  0x1970612,
                                                  0x1970707,
                                                  0x196502F,
                                                  0x1952810,
                                                  0x1952ACD,
                                                  0x1952F0D,
                                                  0x854914,
                                                  0xC5F3B1,
                                                  0xD75225,
                                                  0x16AECC9,
                                                  0xB997C0,
                                                  0x8EDC80,
                                                  0x194D650,
                                                  [S_SHIFT_TORQUE] = 0xC4293F,
                                                  [S_SHIFT_HANDOVER] = 0xC425C7,
                                                  [S_TRAILER_BREAK_RAMP] = 0xD5A3DE,
                                                  [S_TRAILER_BREAK_REMOTE] = 0xD59444,
                                                  [S_TRAILER_BREAK_SET] = 0xD5A1B6,
                                                  [S_SOIL_WHEEL] = 0xD413ED,
                                                  [S_SOIL_GATE] = 0xD13861,
                                                  [S_SOIL_END] = 0xD13AF3,
                                                  [S_REF_BEGIN] = 0xC72524,
                                                  [S_REF_LOAD] = 0xC72665,
                                                  [S_REF_DRAW] = 0xC726AD,
                                                  [S_REF_END] = 0xC726DB,
                                                  [S_REF_UPLOAD] = 0x13FD92E,
                                                  [S_REF_SLOT] = 0x116275E,
                                                  [S_MATERIAL_CB] = 0x1163F25,
                                                  [S_WHEEL_DAMAGE] = 0xD41E97,
                                                  [S_MUD_CONTACT] = 0xC53CA7,
                                                  [S_CURB_FIRST] = 0x194b660,
                                                  [S_CURB_BATCH] = 0x196db00,
                                                  [S_SADDLE_WORLD] = 0x193c4d0,
                                                  [S_GEAR_COAST] = 0xc42d5b,
                                                  [S_LOW_DRIVE] = 0xc42b2d,
                                                  [S_SADDLE_EXPORT] = 0x3c7290,
                                                  [S_DAMAGE_STORE] = 0x16A1B5C };

static int check_site(const char *tag, unsigned char *base, const Locate *L, int idx, int want_state)
{
    unsigned int rva;
    const char *sn = g_twk_sites[idx].name;
    if (!L->s[idx].found) {
        printf("  %-22s (%s: not found)\n", sn, tag);
        return 1;
    }
    rva = (unsigned int)(L->s[idx].site - base);
    printf("  %-22s rva=%08X state=%d\n", sn, rva, L->s[idx].state);
    if (rva != expect_rva[idx]) {
        printf("    ^ RVA MISMATCH (want %08X)\n", expect_rva[idx]);
        return 1;
    }
    if (want_state && L->s[idx].state != want_state) {
        printf("    ^ STATE MISMATCH (want %d)\n", want_state);
        return 1;
    }
    return 0;
}

static int check(const char *path, const char *label)
{
    unsigned int img = 0;
    unsigned char *base = map_exe(path, &img);
    Locate L;
    char err[512] = "";
    int ok, ok_dmg, ok_cpl, ok_rec, i, bad = 0;
    unsigned char *vm_exec = NULL, *get_member = NULL, *var_dtor = NULL, *push_frame = NULL, *pop_frame = NULL;
    static const int core_idx[] = { S_TILT_UNPACK,        S_TILT_STALL,
                                    S_AUTO_DOWNSHIFT,     S_AUTO_STEP_UP,
                                    S_FUEL_RATE,          S_FUEL_HUD,
                                    S_WATER_DMG,          S_WATER_PADDLE,
                                    S_GEAR_PARAMS,        S_ANGVEL_TRUNC,
                                    S_CRANE_IK,           S_QUICK_WINCH,
                                    S_DIFFLOCK_STEP,      S_OPENDIFF_FLOOR,
                                    S_AWD_FUEL,           S_CAM_SPRING_ARM,
                                    S_SMART_SHIFT,        S_TOW_STUCK,
                                    S_TOW_PULL,           S_DEBRIS_IMP,
                                    S_WHEEL_SOFT,         S_TOW_SNAP,
                                    S_TOW_SNAP_GRACE,     S_TOW_STEER_TRAIL,
                                    S_OPEN_OVERSPEED,     S_HGEAR_STALL,
                                    S_PUSH_SHARE,         S_WHEEL_DIG_FPS,
                                    S_WHEEL_STATIC_SOFT,  S_SHIFT_TIRE_SCALE,
                                    S_COCKPIT_VEL,        S_WHEEL_SOFT_CB,
                                    S_HIGHWAY_FRIC,       S_STEER,
                                    S_TIRE_FRIC,          S_ARTIC_STEER,
                                    S_SCOUT_SNORKEL,      S_WATER_AABB_FIX,
                                    S_WATER_BODY_RAMP,    S_CONTACT_HARD_CAP,
                                    S_CONTACT_ANISO,      S_MUD_THRUST_GATE,
                                    S_DEACT_CMP_ST,       S_DEACT_CMP_MT1,
                                    S_DEACT_CMP_MT2,      S_DEACT_CMP_JOB,
                                    S_DEACT_CMP_SP1,      S_DEACT_CMP_SP2,
                                    S_DEACT_CMP_SP3,      S_PHYS_ACT_MARGIN,
                                    S_CARGO_WAKE_ENTRY,   S_WHEEL_TERRAIN_TOI,
                                    S_SHIFT_TORQUE,       S_SHIFT_HANDOVER,
                                    S_TRAILER_BREAK_RAMP, S_TRAILER_BREAK_REMOTE,
                                    S_TRAILER_BREAK_SET,  S_SOIL_WHEEL,
                                    S_SOIL_GATE,          S_SOIL_END,
                                    S_REF_BEGIN,          S_REF_LOAD,
                                    S_REF_DRAW,           S_REF_END,
                                    S_REF_UPLOAD,         S_REF_SLOT,
                                    S_MATERIAL_CB,        S_WHEEL_DAMAGE,
                                    S_MUD_CONTACT,        S_SADDLE_WORLD,
                                    S_SADDLE_EXPORT,      S_LOW_DRIVE,
                                    S_GEAR_COAST,         S_CURB_FIRST,
                                    S_CURB_BATCH };

    if (!base) return 1;
    memset(&L, 0, sizeof(L));
    ok = find_core(base, img, &L, err, sizeof(err));
    printf("[%s] find_core=%d %s\n", label, ok, ok ? "" : err);
    if (!ok) {
        bad = 1;
        goto out;
    }

    for (i = S_REF_BEGIN; i <= S_REF_SLOT; i++) {
        if (L.s[i].found || !twk_site_unavailable(&L, i)) {
            printf("[%s] release find_core unexpectedly scanned research site %s\n", label, g_twk_sites[i].name);
            bad = 1;
        }
    }
    if (L.s[S_MATERIAL_CB].found || !twk_site_unavailable(&L, S_MATERIAL_CB)) {
        printf("[%s] release find_core unexpectedly scanned research site %s\n", label,
               g_twk_sites[S_MATERIAL_CB].name);
        bad = 1;
    }
    twk_locate_research_probes(base, img, &L);

    for (i = 0; i < (int)(sizeof(core_idx) / sizeof(core_idx[0])); i++) {
        bad |= check_site("core", base, &L, core_idx[i], ST_OLD);
    }

    if (strcmp(label, "dist_pristine") == 0) {
        /* map_exe copies sections without applying image relocations. */
        if (img < 0x225CC68u || *(const uintptr_t *)(base + 0x225CA38u + 0xA8) != 0x140D47740ULL ||
            *(const uintptr_t *)(base + 0x225CAF8u + 0xA8) != 0x140D47570ULL ||
            *(const uintptr_t *)(base + 0x225CBB8u + 0xA8) != 0x140D47670ULL) {
            printf("[unit] TerrainBlock height reader mismatch\n");
            bad = 1;
        }
    }
    printf("[%s] g_dmg_stall_flag_ptr=%08X\n", label,
           g_dmg_stall_flag_ptr ? (unsigned int)((const unsigned char *)g_dmg_stall_flag_ptr - base) : 0u);
    if (!g_dmg_stall_flag_ptr || (unsigned int)((const unsigned char *)g_dmg_stall_flag_ptr - base) != 0x2A9576Cu) {
        printf("    ^ DMG_STALL_FLAG_PTR RVA MISMATCH (want 02A9576C)\n");
        bad = 1;
    }

    printf("[%s] g_cam_raycast_fn=%08X\n", label,
           g_cam_raycast_fn ? (unsigned int)((unsigned char *)(void *)g_cam_raycast_fn - base) : 0u);
    if (!g_cam_raycast_fn || (unsigned int)((unsigned char *)(void *)g_cam_raycast_fn - base) != 0x890190u) {
        printf("    ^ CAM RAYCAST FN RVA MISMATCH (want 00890190)\n");
        bad = 1;
    }

    printf("[%s] g_orig_soft_contact_cb=%08X\n", label,
           g_orig_soft_contact_cb ? (unsigned int)((unsigned char *)(void *)g_orig_soft_contact_cb - base) : 0u);
    if (!g_orig_soft_contact_cb ||
        (unsigned int)((unsigned char *)(void *)g_orig_soft_contact_cb - base) != 0x000F9720u) {
        printf("    ^ SOFT CONTACT CB RVA MISMATCH (want 000F9720)\n");
        bad = 1;
    }

    printf("[%s] steer_set=%08X set_fric=%08X\n", label, g_steer_set_fn ? (unsigned int)(g_steer_set_fn - base) : 0u,
           g_set_fric_fn ? (unsigned int)(g_set_fric_fn - base) : 0u);
    if (!g_steer_set_fn || (unsigned int)(g_steer_set_fn - base) != 0x00186EE0u || !g_set_fric_fn ||
        (unsigned int)(g_set_fric_fn - base) != 0x019418B0u) {
        printf("    ^ STEER/FRIC HELPER RVA MISMATCH\n");
        bad = 1;
    }

    printf("[%s] g_mud_thrust_skip_target=%08X\n", label,
           g_mud_thrust_skip_target ? (unsigned int)(g_mud_thrust_skip_target - base) : 0u);
    if (!g_mud_thrust_skip_target || (unsigned int)(g_mud_thrust_skip_target - base) != 0x00C546F1u) {
        printf("    ^ MUD_THRUST_SKIP_TARGET RVA MISMATCH (want 00C546F1)\n");
        bad = 1;
    }

    printf("[%s] g_find_truck_desc=%08X\n", label,
           g_find_truck_desc ? (unsigned int)((unsigned char *)(void *)g_find_truck_desc - base) : 0u);
    if (!g_find_truck_desc || (unsigned int)((unsigned char *)(void *)g_find_truck_desc - base) != 0x00C40FF0u) {
        printf("    ^ FIND_TRUCK_DESC RVA MISMATCH (want 00C40FF0)\n");
        bad = 1;
    }

    {
        uintptr_t wheel_vt = 0;
        const unsigned char *soft_eff = NULL;
        int ok_vt, ok_se;
        err[0] = 0;
        ok_vt = locate_wheel_vtable(base, img, err, &wheel_vt);
        printf("[%s] locate_wheel_vtable=%d %s (vtbl_rva=%08X)\n", label, ok_vt, ok_vt ? "" : err,
               wheel_vt ? (unsigned int)(wheel_vt - (uintptr_t)base) : 0u);
        if (!ok_vt || !wheel_vt || (unsigned int)(wheel_vt - (uintptr_t)base) != 0x23DA318u) {
            printf("    ^ WHEEL VTABLE RVA MISMATCH (want 023DA318)\n");
            bad = 1;
        }
        err[0] = 0;
        ok_se = locate_soft_eff_site(base, img, err, &soft_eff);
        printf("[%s] locate_soft_eff_site=%d %s (rva=%08X)\n", label, ok_se, ok_se ? "" : err,
               soft_eff ? (unsigned int)(soft_eff - base) : 0u);
        if (!ok_se || !soft_eff || (unsigned int)(soft_eff - base) != 0x0019F96Cu) {
            printf("    ^ SOFT EFF SITE RVA MISMATCH (want 0019F96C)\n");
            bad = 1;
        }
        {
            uintptr_t addon_vt = 0, addon_cb = 0, ufloat8_fn = 0, addon_added = 0;
            uintptr_t w_vt = 0, w_cb = 0, w_added = 0;
            int ok_av, ok_wc;
            err[0] = 0;
            ok_av = locate_addon_contact_vtable(base, img, err, &addon_vt, &addon_cb, &ufloat8_fn, &addon_added);
            printf("[%s] locate_addon_contact_vtable=%d %s (vt=%08X cb=%08X added=%08X u8=%08X)\n", label, ok_av,
                   ok_av ? "" : err, addon_vt ? (unsigned int)(addon_vt - (uintptr_t)base) : 0u,
                   addon_cb ? (unsigned int)(addon_cb - (uintptr_t)base) : 0u,
                   addon_added ? (unsigned int)(addon_added - (uintptr_t)base) : 0u,
                   ufloat8_fn ? (unsigned int)(ufloat8_fn - (uintptr_t)base) : 0u);
            if (!ok_av || (unsigned int)(addon_vt - (uintptr_t)base) != 0x02267518u ||
                (unsigned int)(addon_cb - (uintptr_t)base) != 0x00D41500u ||
                (unsigned int)(addon_added - (uintptr_t)base) != 0x00D411A0u ||
                (unsigned int)(ufloat8_fn - (uintptr_t)base) != 0x018F3860u) {
                printf("    ^ ADDON CONTACT VTABLE/CB/ADDED/UFLOAT8 RVA MISMATCH\n");
                bad = 1;
            }
            err[0] = 0;
            ok_wc = locate_wheel_contact_vtable(base, img, err, &w_vt, &w_cb, &w_added);
            printf("[%s] locate_wheel_contact_vtable=%d %s (vt=%08X cb=%08X added=%08X)\n", label, ok_wc,
                   ok_wc ? "" : err, w_vt ? (unsigned int)(w_vt - (uintptr_t)base) : 0u,
                   w_cb ? (unsigned int)(w_cb - (uintptr_t)base) : 0u,
                   w_added ? (unsigned int)(w_added - (uintptr_t)base) : 0u);
            if (!ok_wc || (unsigned int)(w_vt - (uintptr_t)base) != 0x02269360u ||
                (unsigned int)(w_cb - (uintptr_t)base) != 0x00D41720u ||
                (unsigned int)(w_added - (uintptr_t)base) != 0x00D411A0u) {
                printf("    ^ WHEEL CONTACT VTABLE/CB/ADDED RVA MISMATCH\n");
                bad = 1;
            }
        }
    }

    {
        xml_child_fn xc = NULL;
        xml_float_fn xf = NULL;
        int ok_qw;
        err[0] = 0;
        ok_qw = find_qw_helpers(base, img, err, &xc, &xf);
        printf("[%s] find_qw_helpers=%d %s (child=%08X float=%08X beg=%08X end=%08X)\n", label, ok_qw, ok_qw ? "" : err,
               xc ? (unsigned int)((unsigned char *)(void *)xc - base) : 0u,
               xf ? (unsigned int)((unsigned char *)(void *)xf - base) : 0u,
               g_qw_plants_beg_ptr ? (unsigned int)((unsigned char *)g_qw_plants_beg_ptr - base) : 0u,
               g_qw_plants_end_ptr ? (unsigned int)((unsigned char *)g_qw_plants_end_ptr - base) : 0u);
        if (!ok_qw) bad = 1;
        if (!xc || (unsigned int)((unsigned char *)(void *)xc - base) != 0x1EDD530u || !xf ||
            (unsigned int)((unsigned char *)(void *)xf - base) != 0xDBF550u || !g_qw_plants_beg_ptr ||
            (unsigned int)((unsigned char *)g_qw_plants_beg_ptr - base) != 0x2A95338u || !g_qw_plants_end_ptr ||
            (unsigned int)((unsigned char *)g_qw_plants_end_ptr - base) != 0x2A95340u) {
            printf("    ^ QUICK_WINCH HELPER RVA MISMATCH\n");
            bad = 1;
        }
    }

    err[0] = 0;
    ok_dmg = find_dmg(base, &L, err);
    printf("[%s] find_dmg=%d %s\n", label, ok_dmg, ok_dmg ? "" : err);
    if (!ok_dmg)
        bad = 1;
    else
        bad |= check_site("dmg", base, &L, S_DMG, ST_OLD);

    err[0] = 0;
    ok_cpl = find_dmg_coupled(base, img, &L, err, &vm_exec, &get_member, &var_dtor, &push_frame, &pop_frame);
    printf("[%s] find_dmg_coupled=%d %s (vm=%08X get=%08X dtor=%08X push=%08X pop=%08X)\n", label, ok_cpl,
           ok_cpl ? "" : err, vm_exec ? (unsigned int)(vm_exec - base) : 0u,
           get_member ? (unsigned int)(get_member - base) : 0u, var_dtor ? (unsigned int)(var_dtor - base) : 0u,
           push_frame ? (unsigned int)(push_frame - base) : 0u, pop_frame ? (unsigned int)(pop_frame - base) : 0u);
    if (!ok_cpl)
        bad = 1;
    else
        bad |= check_site("dmg_coupled", base, &L, S_DMG_COUPLED, ST_OLD);
    bad |= check_site("damage_store", base, &L, S_DAMAGE_STORE, ST_OLD);
    if (!vm_exec || (unsigned int)(vm_exec - base) != 0x16A1290u || !get_member ||
        (unsigned int)(get_member - base) != 0x166ACD0u || !var_dtor || (unsigned int)(var_dtor - base) != 0x9D4130u ||
        !push_frame || (unsigned int)(push_frame - base) != 0x16B4350u || !pop_frame ||
        (unsigned int)(pop_frame - base) != 0x16B45B0u) {
        printf("    ^ DMG_COUPLED HELPER RVA MISMATCH\n");
        bad = 1;
    }

    err[0] = 0;
    ok_rec = find_recover(base, img, &L, err);
    printf("[%s] find_recover=%d %s\n", label, ok_rec, ok_rec ? "" : err);
    if (!ok_rec)
        bad = 1;
    else
        bad |= check_site("recover", base, &L, S_RECOVER, ST_OLD);

    {
        uintptr_t *strpool_ptr = NULL;
        int ok_unp;
        err[0] = 0;
        ok_unp = find_recover_unpacked(base, img, &L, err, &strpool_ptr);
        printf("[%s] find_recover_unpacked=%d %s (strpool_rva=%08X)\n", label, ok_unp, ok_unp ? "" : err,
               strpool_ptr ? (unsigned int)((unsigned char *)strpool_ptr - base) : 0u);
        if (!ok_unp)
            bad = 1;
        else
            bad |= check_site("recover_unpacked", base, &L, S_RECOVER_UNPACKED, ST_OLD);
        if (!strpool_ptr || (unsigned int)((unsigned char *)strpool_ptr - base) != 0x2B38E58u) {
            printf("    ^ STRPOOL PTR RVA MISMATCH (want 02B38E58)\n");
            bad = 1;
        }
    }

out:
    printf("[%s] %s\n", label, bad ? "FAIL" : "PASS");
    VirtualFree(base, 0, MEM_RELEASE);
    return bad;
}

static void init_all_groups_for_test(void)
{
    int i;
    load_ini();
    g_enabled = 1;
    g_log_on = 0;
    g_log = INVALID_HANDLE_VALUE;
    for (i = 0; i < G_COUNT; i++)
        g_on[i] = 1;
}

static int setup_image_for_unit_test(const char *path, unsigned char **out_base, unsigned int *out_img, Locate *out_L)
{
    unsigned int img = 0;
    unsigned char *base = map_exe(path, &img);
    char err[512] = "";
    if (!base) return 0;
    memset(out_L, 0, sizeof(*out_L));
    init_all_groups_for_test();
    twk_reset_runtime_state();
    if (!find_core(base, img, out_L, err, sizeof(err))) {
        printf("[unit] find_core failed: %s\n", err);
        VirtualFree(base, 0, MEM_RELEASE);
        return 0;
    }
    twk_locate_optional(base, img, out_L);
    twk_locate_research_probes(base, img, out_L);
    *out_base = base;
    *out_img = img;
    return 1;
}

#include "tests/recover_reload_ut.inc"
#include "tests/saddle_diag_ut.inc"
#include "tests/curb_diag_ut.inc"

static int test_twk_wx_and_caves(const char *path)
{
    unsigned char *base = NULL;
    unsigned int img = 0, used = 0;
    Locate L;
    TwkMem mem;
    TwkCaveSet C;
    MEMORY_BASIC_INFORMATION mbi;
    char err[256] = "";
    int bad = 0;

    if (!setup_image_for_unit_test(path, &base, &img, &L)) return 1;
    if (!twk_alloc_wx(base, &L, &mem)) {
        printf("[unit] twk_alloc_wx failed\n");
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }

    twk_fill_consts(&mem);
    int old_prof = g_offroad_prof, old_rut = g_soil_rut_limit, old_handover = g_shift_handover;
    g_shift_handover = 1;
    g_offroad_prof = 1;
    if (ref_ready(&L) || material_ready(&L)) bad = 1;
    ref_arm(&L, 1);
    L.s[S_REF_UPLOAD].state = ST_BAD;
    if (!twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || C.ref_begin || C.ref_draw || C.ref_upload ||
        C.material_cb)
        bad = 1;
    L.s[S_REF_UPLOAD].state = ST_OLD;
    L.s[S_REF_SLOT].state = ST_BAD;
    if (ref_ready(&L)) bad = 1;
    L.s[S_REF_SLOT].state = ST_OLD;
    low_trial_configure(NULL, 3);
    saddle_trial_init(NULL);
    L.curb = 1;
    L.saddle = 1;
    material_arm(&L, 1);
    L.s[S_MATERIAL_CB].state = ST_BAD;
    if (material_ready(&L)) bad = 1;
    L.s[S_MATERIAL_CB].state = ST_OLD;
    if (!twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err))) {
        printf("[unit] emit_all_caves(all=1) failed: %s\n", err);
        bad = 1;
    }
    if (!sr_wx_protect_code_rx(&mem)) {
        printf("[unit] sr_wx_protect_code_rx failed\n");
        bad = 1;
    }
    if (!VirtualQuery(mem.code, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_EXECUTE_READ) {
        printf("[unit] W^X code protect mismatch (got 0x%lx)\n", mbi.Protect);
        bad = 1;
    }
    if (!VirtualQuery(mem.consts, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_READWRITE) {
        printf("[unit] W^X consts protect mismatch (got 0x%lx)\n", mbi.Protect);
        bad = 1;
    }
    if (!VirtualQuery(mem.state, &mbi, sizeof(mbi)) || mbi.Protect != PAGE_READWRITE) {
        printf("[unit] W^X state protect mismatch (got 0x%lx)\n", mbi.Protect);
        bad = 1;
    }
    bad |= test_curb();
    bad |= test_saddle((uintptr_t)base);
    if (!C.curb_first || !C.curb_batch || !C.saddle_world || !C.saddle_export || !C.cLOW_DRIVE || !C.cGEAR_COAST)
        bad = 1;
    low_trial_configure(NULL, 0);
    if (C.gear_len != 5u || C.crane_len != 7u || C.aniso_len != 11u || C.toi_len != 15u || !C.cWHEEL_TERRAIN_TOI) {
        printf("[unit] LDE stolen len mismatch (gear=%u crane=%u aniso=%u)\n", C.gear_len, C.crane_len, C.aniso_len);
        bad = 1;
    }
    if (!C.cDAMAGE_STORE || !C.cWHEEL_DAMAGE || !C.cDMG || !C.cDMG_COUPLED || !C.cRECOVER || !C.cRECOVER_LOOSE ||
        !C.cMUD_CONTACT || !C.cMUD_THRUST_GATE || !C.cCONTACT_HARD_CAP || !C.cSHIFT_HANDOVER || !C.cSHIFT_TORQUE ||
        !C.cSOIL_WHEEL || !C.cSOIL_GATE || !C.cSOIL_END || !C.cWHEEL_SOFT || !C.ref_begin || !C.ref_end ||
        !C.ref_draw || !C.ref_load || !C.ref_upload || !C.ref_slot || !C.material_cb || C.cTIRE_FRIC != NULL) {
        printf("[unit] expected cave pointer missing (cTIRE_FRIC should be NULL when aniso active)\n");
        bad = 1;
    }

    /* Check remaining WheelSoft variants + CornerSlip fallback when ContactAniso unavailable */
    if (!sr_wx_unprotect_code_rw(&mem)) {
        printf("[unit] sr_wx_unprotect_code_rw failed\n");
        bad = 1;
    } else {
        L.s[S_SOIL_GATE].state = ST_BAD;
        if (!twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || C.cSOIL_WHEEL || C.cSOIL_GATE ||
            C.cSOIL_END) {
            printf("[unit] incomplete soil group must be skipped\n");
            bad = 1;
        }
        L.s[S_SOIL_GATE].state = ST_OLD;
        g_on[G_IMPACT_RESHAPE] = 0;
        g_offroad_prof = 0;
        if (!twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || !C.cSOIL_WHEEL || !C.cSOIL_GATE ||
            !C.cSOIL_END) {
            printf("[unit] default soil hooks require no profiler\n");
            bad = 1;
        }
        g_soil_rut_limit = 0;
        g_shift_handover = 0;
        if (!twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || !C.cWHEEL_SOFT || C.cSHIFT_TORQUE ||
            C.cSHIFT_HANDOVER || C.cSOIL_WHEEL || C.cSOIL_GATE || C.cSOIL_END) {
            printf("[unit] emit_all_caves(wheel_soft clamp-only) failed: %s\n", err);
            bad = 1;
        }
        g_on[G_WHEEL_SOFT_CLAMP] = 0;
        g_on[G_IMPACT_RESHAPE] = 1;
        if (!twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || !C.cWHEEL_SOFT) {
            printf("[unit] emit_all_caves(wheel_soft reshape-only) failed: %s\n", err);
            bad = 1;
        }
        g_on[G_MUD_THRUST_FIX] = 0;
        L.s[S_CONTACT_ANISO].found = 0;
        if (!twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || C.cCONTACT_ANISO || !C.cTIRE_FRIC) {
            printf("[unit] emit_all_caves(TIRE_FRIC fallback) failed: %s\n", err);
            bad = 1;
        }
    }

    g_soil_rut_limit = old_rut;
    g_offroad_prof = old_prof;
    g_shift_handover = old_handover;
    /* The optional diagnostic must not block either loader if the native
     * reader changes. Simulate a mismatch on the private test image. */
    base[0xd13861] ^= 1;
    if (!find_core(base, img, &L, err, sizeof(err)) || !twk_site_unavailable(&L, S_SOIL_WHEEL) ||
        !twk_site_unavailable(&L, S_SOIL_GATE) || !twk_site_unavailable(&L, S_SOIL_END) ||
        twk_site_unavailable(&L, S_WHEEL_TERRAIN_TOI)) {
        printf("[unit] partial soil scan not isolated\n");
        bad = 1;
    }
    base[0xd13861] ^= 1;
    base[0xd41cb8] ^= 1;
    if (!find_core(base, img, &L, err, sizeof(err)) || !twk_site_unavailable(&L, S_WHEEL_DAMAGE) ||
        twk_site_unavailable(&L, S_WHEEL_TERRAIN_TOI))
        bad = 1;
    base[0xd41cb8] ^= 1;
    printf("[unit] test_twk_wx_and_caves: used=%u/%u B -> %s\n", used, TWK_CODE_PAGE_SIZE, bad ? "FAIL" : "PASS");
    sr_wx_free(&mem);
    VirtualFree(base, 0, MEM_RELEASE);
    return bad;
}

#include "tests/water_options_ut.inc"

static int test_twk_txn_roundtrip(const char *path)
{
    unsigned char *base = NULL, *orig_snap = NULL;
    unsigned int img = 0, used = 0;
    Locate L;
    TwkMem mem;
    TwkCaveSet C;
    SrPatchTxn txn;
    SrPatchRecord recs[TWK_TXN_CAP];
    char err[256] = "";
    int bad = 0;

    if (!setup_image_for_unit_test(path, &base, &img, &L)) return 1;
    orig_snap = (unsigned char *)malloc(img);
    if (!orig_snap) {
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    memcpy(orig_snap, base, img);

    if (!twk_alloc_wx(base, &L, &mem)) {
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    twk_fill_consts(&mem);
    int saved_prof = g_offroad_prof;
    L.curb = 1;
    L.saddle = 1;
    ref_arm(&L, 1);
    material_arm(&L, 1);
    g_offroad_prof = 1;
    bad |= test_water_options(&L, &mem, &C, &txn, recs);
    int emitted = twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err));
    g_offroad_prof = saved_prof;
    if (!emitted || !sr_wx_protect_code_rx(&mem) || !twk_txn_prepare(&L, &mem, &C, &txn, recs, TWK_TXN_CAP)) {
        printf("[unit] txn_prepare setup failed: %s\n", err);
        sr_wx_free(&mem);
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }

    if (!twk_txn_commit(&txn, 0) || txn.applied < 40u || txn.failed != 0u) {
        printf("[unit] twk_txn_commit failed (applied=%u failed=%u)\n", txn.applied, txn.failed);
        bad = 1;
    }
    if (memcmp(base, orig_snap, img) == 0) {
        printf("[unit] image unchanged after commit!\n");
        bad = 1;
    }
    {
        int32_t disp = 0;
        const unsigned char *target;
        m_copy(&disp, L.s[S_TILT_STALL].site, 4u);
        target = L.s[S_TILT_STALL].site + 4 + disp;
        if (target != (const unsigned char *)&twk_consts(&mem)->tilt_stall_cos || L.s[S_GEAR_PARAMS].site[0] != 0xE9u ||
            L.s[S_SOIL_WHEEL].site[0] != 0xe9 || L.s[S_SOIL_GATE].site[0] != 0xe9 || L.s[S_SOIL_END].site[0] != 0xe9 ||
            !C.ref_slot || !memcmp(base + 0x116275e, orig_snap + 0x116275e, 5) || !C.ref_upload ||
            L.s[S_REF_UPLOAD].site[0] != 0xe8 || L.s[S_REF_UPLOAD].site[5] != 0x90 ||
            L.s[S_REF_UPLOAD].site[6] != 0x90 || !memcmp(base + 0xc726ad, orig_snap + 0xc726ad, 5) ||
            memcmp(base + 0xd414cc, orig_snap + 0xd414cc, 14) != 0 ||
            *(const uint64_t *)g_addon_contact_vtbl != (uint64_t)(uintptr_t)&truck_body_contact_hook) {
            printf("[unit] committed patch target check failed\n");
            bad = 1;
        }
        m_copy(&disp, L.s[S_MATERIAL_CB].site + 1, 4u);
        if (L.s[S_MUD_CONTACT].site[0] != 0xe9) bad = 1;
        if (L.s[S_DAMAGE_STORE].site[0] != 0xe9 || L.s[S_WHEEL_DAMAGE].site[0] != 0xe9) bad = 1;
        if (L.s[S_MATERIAL_CB].site[0] != 0xe8 || L.s[S_MATERIAL_CB].site + 5 + disp != C.material_cb) bad = 1;
        m_copy(&disp, L.s[S_TRAILER_BREAK_RAMP].site, 4u);
        target = L.s[S_TRAILER_BREAK_RAMP].site + 4 + disp;
        if (target != (const unsigned char *)&twk_consts(&mem)->trailer_break_thresh) {
            printf("[unit] committed trailer break target check failed\n");
            bad = 1;
        }
    }
    if (!twk_txn_unpatch(&txn, &mem, 0) || txn.applied != 0u || memcmp(base, orig_snap, img) != 0) {
        printf("[unit] twk_txn_unpatch failed pristine restore (applied=%u)\n", txn.applied);
        bad = 1;
    }

    /* Forced commit failure on final synthetic record -> verify atomic rollback */
    if (!bad && txn.count < TWK_TXN_CAP) {
        uint8_t dummy[4] = { 1, 2, 3, 4 };
        recs[txn.count].site_idx = 999;
        recs[txn.count].addr = (unsigned char *)(uintptr_t)0x10000u;
        recs[txn.count].len = 4u;
        recs[txn.count].kind = SR_PK_INLINE;
        m_copy(recs[txn.count].patched, dummy, 4u);
        txn.count++;
        if (sr_txn_commit(&txn, 0)) {
            printf("[unit] expected forced failure to return 0\n");
            bad = 1;
        }
        if (txn.applied != 0u || memcmp(base, orig_snap, img) != 0) {
            printf("[unit] rollback after commit failure did not restore image!\n");
            bad = 1;
        }
    }

    printf("[unit] test_twk_txn_roundtrip -> %s\n", bad ? "FAIL" : "PASS");
    sr_wx_free(&mem);
    free(orig_snap);
    VirtualFree(base, 0, MEM_RELEASE);
    return bad;
}

static float *seed_repatch_frame(void);

static int test_twk_hot_reload(const char *path)
{
    unsigned char *base = NULL, *orig_snap = NULL;
    unsigned int img = 0, used = 0;
    Locate L;
    TwkMem mem;
    TwkCaveSet C;
    SrPatchTxn txn;
    SrPatchRecord recs[TWK_TXN_CAP];
    TweaksTopology cur_topo;
    int ab_bypassed = 0, dirty_bypass = 0;
    char err[256] = "";
    int bad = 0;

    if (!setup_image_for_unit_test(path, &base, &img, &L)) return 1;
    orig_snap = (unsigned char *)malloc(img);
    if (!orig_snap) {
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    memcpy(orig_snap, base, img);

    g_on[G_AUTO_AWD] = 0;
    g_on[G_MUD_THRUST_FIX] = 0;

    if (!twk_alloc_wx(base, &L, &mem)) {
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    twk_fill_consts(&mem);
    if (!twk_emit_all_caves(&L, &mem, &C, &used, err, sizeof(err)) || !sr_wx_protect_code_rx(&mem) ||
        !twk_txn_prepare(&L, &mem, &C, &txn, recs, TWK_TXN_CAP) || !twk_txn_commit(&txn, 0)) {
        printf("[unit] hot_reload init failed: %s\n", err);
        sr_wx_free(&mem);
        free(orig_snap);
        VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    twk_capture_topology(&cur_topo);

    /* Restore all but the final site, then reload the same topology. */
    {
        unsigned int expected = txn.count;
        sr_txn_restore(&txn, expected ? expected - 1u : 0u);
        if (expected < 2u || txn.applied != 1u ||
            twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
                TWK_HR_REPATCHED ||
            txn.count != expected || txn.applied != expected) {
            printf("[unit] tweaks partial unload reload: %u/%u\n", txn.applied, expected);
            bad = 1;
        }
        for (unsigned int i = 0; i < txn.count; i++) {
            const SrPatchRecord *rec = &txn.recs[i];
            if (!rec->applied || memcmp(rec->addr, rec->patched, rec->len)) bad = 1;
        }
    }

    bad |= test_recover_reload(&L, &mem, &txn, recs, &cur_topo, &ab_bypassed, &dirty_bypass, base, orig_snap);

    /* A. Fast consts update */
    g_dmg = 0.25f;
    g_fuel_mult = 0.50f;
    g_push_share = 0.20f;
    g_wake_margin = 28.0f;
    if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
        TWK_HR_FAST_CONSTS) {
        printf("[unit] expected TWK_HR_FAST_CONSTS\n");
        bad = 1;
    }
    if (fabsf(twk_consts(&mem)->fuel_hud - 30.0f) > 0.01f || fabsf(twk_consts(&mem)->push_share - 0.20f) > 0.001f ||
        fabsf(twk_consts(&mem)->phys_act_margin - 28.0f) > 0.001f) {
        printf("[unit] fast consts values did not update\n");
        bad = 1;
    }

    /* Force emission failure after the old sites are restored and code becomes RW. */
    {
        SIZE_T capacity = mem.code_size;
        MEMORY_BASIC_INFORMATION page = { 0 };
        int previous = g_on[G_FUEL];
        g_on[G_FUEL] = 0;
        mem.code_size = 1;
        if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
                TWK_HR_FAIL ||
            txn.applied || !VirtualQuery(mem.code, &page, sizeof(page)) || page.Protect != PAGE_READWRITE ||
            !twk_hot_toggle_ab(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            !ab_bypassed) {
            printf("[unit] twk emission failure setup failed\n");
            bad = 1;
        }
        if (twk_hot_toggle_ab(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            !ab_bypassed || txn.applied || memcmp(base, orig_snap, img)) {
            printf("[unit] twk unsafe resume: applied=%u dirty=%d\n", txn.applied, dirty_bypass);
            bad = 1;
        }
        mem.code_size = capacity;
        if (!twk_hot_toggle_ab(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
            ab_bypassed || dirty_bypass || !txn.applied || txn.applied != txn.count ||
            !VirtualQuery(mem.code, &page, sizeof(page)) || page.Protect != PAGE_EXECUTE_READ) {
            printf("[unit] twk rebuild retry failed\n");
            bad = 1;
        }
        g_on[G_FUEL] = previous;
        if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
            TWK_HR_REPATCHED)
            bad = 1;
    }

    /* A one-record transaction cannot prepare this topology. Inspect before retry. */
    {
        float *damping = seed_repatch_frame();
        if (*damping == 500.f) bad = 1;
        g_on[G_FUEL] = 0;
        if (twk_hot_apply_config(&L, &mem, &txn, recs, 1, &cur_topo, &ab_bypassed, &dirty_bypass, 0) != TWK_HR_FAIL ||
            txn.applied || txn.count != 1 || !dirty_bypass || *damping != 500.f || memcmp(base, orig_snap, img)) {
            printf("[unit] prepare failure left frame damping %.3f\n", *damping);
            bad = 1;
        }
    }

    /* B. Topology change repatch */
    g_on[G_FUEL] = 0;
    g_on[G_MUD_THRUST_FIX] = 1;
    g_tow_pull_throttle = 0.85f;
    g_sleep_time_scale = 3.0f;
    if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
        TWK_HR_REPATCHED) {
        printf("[unit] expected TWK_HR_REPATCHED\n");
        bad = 1;
    }
    if (L.s[S_MUD_THRUST_GATE].site[0] != 0xE9u ||
        memcmp(L.s[S_FUEL_RATE].site, orig_snap + (L.s[S_FUEL_RATE].site - base), 4u) != 0 ||
        L.s[S_DEACT_CMP_MT1].site[0] != 17u || L.s[S_DEACT_CMP_SP3].site[0] != 17u ||
        L.s[S_CARGO_WAKE_ENTRY].site[0] != 0xD4u) {
        printf("[unit] repatch state mismatch after Fuel=0, MudThrust=1, SleepScale=3\n");
        bad = 1;
    }

    /* C. A/B OFF -> staged config -> A/B ON */
    if (!twk_hot_toggle_ab(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
        !ab_bypassed || memcmp(base, orig_snap, img) != 0) {
        printf("[unit] A/B toggle OFF failed\n");
        bad = 1;
    }
    g_on[G_FUEL] = 1;
    g_water_dmg_mult = 2.0f;
    if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
            TWK_HR_BYPASSED_DEFERRED ||
        !dirty_bypass || memcmp(base, orig_snap, img) != 0) {
        printf("[unit] staged reload while A/B OFF failed\n");
        bad = 1;
    }
    if (!twk_hot_toggle_ab(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) ||
        ab_bypassed || dirty_bypass ||
        memcmp(L.s[S_FUEL_RATE].site, orig_snap + (L.s[S_FUEL_RATE].site - base), 4u) == 0) {
        printf("[unit] A/B toggle ON resume failed\n");
        bad = 1;
    }

    /* C2. WheelSoftClamp and TerrainFlow each trigger S_WHEEL_SOFT_CB when all other shared entries + prof are off */
    {
        int saved_prof_c2 = g_offroad_prof;
        int saved_clamp_c2 = g_on[G_WHEEL_SOFT_CLAMP];
        g_offroad_prof = 0;
        g_on[G_TIRE_PROG] = 0;
        g_on[G_SEAM_WELD] = 0;
        g_on[G_TERRAIN_SMOOTH] = 0;
        g_on[G_ASPHALT_SUPPORT] = 0;
        g_on[G_IMPACT_RESHAPE] = 0;
        g_on[G_FALLEN_TREE] = 0;
        g_on[G_STATIC_SURF] = 0;
        g_on[G_WHEEL_SOFT_CLAMP] = 0;
        g_chassis_skid_on = 0;
        g_on[G_SUSP_DYN] = 1;
        g_tflow_on = 0;
        if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
                TWK_HR_REPATCHED ||
            memcmp(L.s[S_WHEEL_SOFT_CB].site, orig_snap + (L.s[S_WHEEL_SOFT_CB].site - base), 5u) != 0) {
            printf("[unit] WheelSoftClamp=0/TerrainFlow=0 baseline did not detach S_WHEEL_SOFT_CB\n");
            bad = 1;
        }
        g_on[G_WHEEL_SOFT_CLAMP] = 1;
        if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
                TWK_HR_REPATCHED ||
            memcmp(L.s[S_WHEEL_SOFT].site, orig_snap + (L.s[S_WHEEL_SOFT].site - base), 5u) == 0 ||
            memcmp(L.s[S_WHEEL_SOFT_CB].site, orig_snap + (L.s[S_WHEEL_SOFT_CB].site - base), 5u) == 0) {
            printf("[unit] WheelSoftClamp=1 alone did not attach S_WHEEL_SOFT_CB\n");
            bad = 1;
        }
        g_on[G_WHEEL_SOFT_CLAMP] = 0;
        if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
                TWK_HR_REPATCHED ||
            memcmp(L.s[S_WHEEL_SOFT_CB].site, orig_snap + (L.s[S_WHEEL_SOFT_CB].site - base), 5u) != 0) {
            printf("[unit] WheelSoftClamp=1->0 did not detach S_WHEEL_SOFT_CB\n");
            bad = 1;
        }
        g_tflow_on = 1;
        if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
                TWK_HR_REPATCHED ||
            memcmp(L.s[S_WHEEL_SOFT_CB].site, orig_snap + (L.s[S_WHEEL_SOFT_CB].site - base), 5u) == 0) {
            printf("[unit] TerrainFlow=0->1 did not trigger TWK_HR_REPATCHED (wheel_contact_need)\n");
            bad = 1;
        }
        g_on[G_WHEEL_SOFT_CLAMP] = saved_clamp_c2;
        g_offroad_prof = saved_prof_c2;
    }
    {
        volatile LONG *inf = twk_hook_enter();
        if (inf != &twk_state(&mem)->hook_inflight || twk_state(&mem)->hook_inflight != 1) {
            printf("[unit] twk_hook_enter did not increment hook_inflight\n");
            bad = 1;
        }
        twk_hook_leave(inf);
        if (twk_state(&mem)->hook_inflight != 0) {
            printf("[unit] twk_hook_leave did not decrement hook_inflight\n");
            bad = 1;
        }
    }

    /* D. Enabled=0 -> full vanilla restore + block A/B toggle */
    g_enabled = 0;
    if (twk_hot_apply_config(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) !=
            TWK_HR_REPATCHED ||
        txn.applied != 0u || ab_bypassed != 0 || txn.count != 0u || memcmp(base, orig_snap, img) != 0) {
        printf("[unit] Enabled=0 restore failed\n");
        bad = 1;
    }
    if (twk_hot_toggle_ab(&L, &mem, &txn, recs, TWK_TXN_CAP, &cur_topo, &ab_bypassed, &dirty_bypass, 0) != 0 ||
        txn.applied != 0u) {
        printf("[unit] twk_hot_toggle_ab should return 0 when Enabled=0\n");
        bad = 1;
    }

    printf("[unit] test_twk_hot_reload -> %s\n", bad ? "FAIL" : "PASS");
    __atomic_store_n(&g_twk_inflight_ptr, NULL, __ATOMIC_RELEASE);
    sr_wx_free(&mem);
    free(orig_snap);
    VirtualFree(base, 0, MEM_RELEASE);
    return bad;
}

static int test_twk_cfg_schema_roundtrip(void)
{
    int bad = 0;

    /* 1. Mutate fields & groups, reset, parse g_default_ini -> must match g_twk_cfg_defaults bit-for-bit */
    g_dmg = 7.5f;
    g_fuel_mult = 3.25f;
    g_sleep_time_scale = 2.0f;
    g_wake_margin = 10.0f;
    g_on[G_AUTO_AWD] = 0;
    g_on[G_MUD_THRUST_FIX] = 1;
    g_on[G_DAMAGE] = 0;
    g_on[G_SLEEP_DELAY] = 0;
    g_on[G_WAKE_RADIUS] = 0;
    twk_cfg_reset_defaults();
    if (g_on[G_AUTO_AWD] != 1 || g_on[G_MUD_THRUST_FIX] != 0 || g_on[G_DAMAGE] != 1 || g_on[G_SLEEP_DELAY] != 1 ||
        g_on[G_WAKE_RADIUS] != 1 || g_on[G_TRAILER_DETACH] != 1 || fabsf(g_sleep_time_scale - 5.0f) > 1e-5f ||
        fabsf(g_wake_margin - 20.0f) > 1e-5f || fabsf(g_trailer_detach_threshold - 0.0f) > 1e-5f) {
        printf("  [Schema] reset_defaults group defaults failed\n");
        bad = 1;
    }
    twk_parse_ini(g_default_ini, (DWORD)(sizeof(g_default_ini) - 1));
    twk_cfg_apply_constraints();
    if (memcmp(&g_twk_cfg, &g_twk_cfg_defaults, sizeof(g_twk_cfg)) != 0) {
        printf("  [Schema] tweaks default INI roundtrip mismatch\n");
        bad = 1;
    }

    /* 2. Out-of-range rejection, ignored obsolete name, constraints */
    {
        static const char custom[] = "DamageMultiplier=99.0\r\n"
                                     "ScoutFloatMargin=1.80\r\n"
                                     "SuspDamperCurve=2\r\n"
                                     "TireProgStart=0.20\r\n"
                                     "TireProgFull=0.10\r\n"
                                     "TrailerDetachThreshold=64000.0\r\n";
        twk_cfg_reset_defaults();
        twk_parse_ini(custom, (DWORD)(sizeof(custom) - 1));
        twk_cfg_apply_constraints();
        if (fabsf(g_dmg - 0.5f) > 1e-5f || fabsf(g_scout_float_margin - 0.30f) > 1e-5f) {
            printf("  [Schema] out-of-range rejection failed\n");
            bad = 1;
        }
        if (fabsf(g_trailer_detach_threshold - 64000.0f) > 1e-2f) {
            printf("  [Schema] TrailerDetachThreshold valid parse failed\n");
            bad = 1;
        }
        {
            static TweaksConsts tc_chk;
            TwkMem mem_chk = { 0 };
            mem_chk.consts = (void *)&tc_chk;
            twk_fill_consts(&mem_chk);
            if (fabsf(tc_chk.trailer_break_thresh - 64000.0f) > 1e-2f) {
                printf("  [Schema] twk_fill_consts positive trailer_break_thresh failed\n");
                bad = 1;
            }
            g_trailer_detach_threshold = -10.0f;
            twk_fill_consts(&mem_chk);
            if (tc_chk.trailer_break_thresh != 0.0f) {
                printf("  [Schema] twk_fill_consts clamp trailer_break_thresh=0 failed\n");
                bad = 1;
            }
        }
        if (g_susp_comp_curve != 1 || g_susp_reb_curve != 1) {
            printf("  [Schema] obsolete name changed curves (comp=%d reb=%d)\n", g_susp_comp_curve, g_susp_reb_curve);
            bad = 1;
        }
        if (fabsf(g_tire_prog_full - 0.22f) > 1e-5f) {
            printf("  [Schema] constraint clamp failed (full=%.3f)\n", g_tire_prog_full);
            bad = 1;
        }
        {
            static const char bad_tr[] = "TrailerDetachThreshold=999999.0\r\n";
            twk_cfg_reset_defaults();
            twk_parse_ini(bad_tr, (DWORD)(sizeof(bad_tr) - 1));
            if (g_trailer_detach_threshold != 0.0f) {
                printf("  [Schema] TrailerDetachThreshold out-of-range rejection failed\n");
                bad = 1;
            }
        }
    }

    twk_cfg_reset_defaults();
    if (memcmp(&g_twk_cfg, &g_twk_cfg_defaults, sizeof(g_twk_cfg)) != 0) {
        printf("  [Schema] reset_defaults parity failed\n");
        bad = 1;
    }

    printf("[unit] test_twk_cfg_schema_roundtrip -> %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

#include "tests/low_governor_ut.inc"
static int test_twk_hook_hit_telemetry(void)
{
    int bad = 0;
    unsigned int i;
    bad |= test_low_governor();
    if ((unsigned int)TWK_HID_COUNT != 52u) {
        printf("  [Telemetry] expected 52 hooks, got %u\n", (unsigned int)TWK_HID_COUNT);
        bad = 1;
    }
    twk_reset_hook_hits();
    for (i = 0u; i < (unsigned int)TWK_HID_COUNT; i++) {
        if (!g_twk_hook_stats[i].name || g_twk_hook_stats[i].hits != 0ULL) {
            bad = 1;
        }
    }
    if (strcmp(g_twk_hook_stats[TWK_HID_add_toi_filter_hook].name, "add_toi_filter_hook") != 0) bad = 1;
    if (strcmp(g_twk_hook_stats[TWK_HID_material_cb_hook].name, "material_cb_hook") != 0) bad = 1;
    if (mud_contact_block_hook(0) || g_twk_hook_stats[TWK_HID_mud_contact_block_hook].hits != 1ULL) bad = 1;
    wheel_damage_hook(0, NULL);
    if (g_twk_hook_stats[TWK_HID_wheel_damage_hook].hits != 1ULL ||
        strcmp(g_twk_hook_stats[TWK_HID_wheel_damage_hook].name, "wheel_damage_hook") != 0)
        bad = 1;
    shift_handover_hook(0, 0);
    if (g_twk_hook_stats[TWK_HID_shift_handover_hook].hits != 1ULL) bad = 1;
    low_drive_hook(0, 0, 0, 0);
    if (g_twk_hook_stats[TWK_HID_low_drive_hook].hits != 1ULL) bad = 1;
    ice_drive_hook(0, 0, NULL);
    if (g_twk_hook_stats[TWK_HID_ice_drive_hook].hits != 1ULL) bad = 1;
    shift_torque_hook(0, 0);
    if (g_twk_hook_stats[TWK_HID_shift_torque_hook].hits != 1ULL) bad = 1;
    offroad_fluid_hook(0, 0, NULL, 0);
    if (g_twk_hook_stats[TWK_HID_offroad_fluid_hook].hits != 1ULL) bad = 1;
    g_twk_hook_stats[TWK_HID_steer_limit_hook].hits = 42ULL;
    twk_log_hook_hits_summary("ut");
    twk_reset_hook_hits();
    if (g_twk_hook_stats[TWK_HID_steer_limit_hook].hits != 0ULL) {
        bad = 1;
    }
    printf("[unit] test_twk_hook_hit_telemetry -> %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_twk_live_restore_guards(void)
{
    int bad = 0;
    uint8_t rw_buf[64];

    memset(rw_buf, 0, sizeof(rw_buf));
    if (!sr_mem_is_rw((uintptr_t)rw_buf, sizeof(rw_buf))) {
        printf("  [LiveRestore] stack RW buffer rejected by sr_mem_is_rw\n");
        bad = 1;
    }
    if (sr_mem_is_rw(0u, 16u) || sr_mem_is_rw(0x1000u, 16u) || sr_mem_is_rw(0x10000000ULL, 16u)) {
        printf("  [LiveRestore] invalid/unmapped range accepted by sr_mem_is_rw\n");
        bad = 1;
    }

    susp_chassis_reset();
    frame_skyhook_reset();
    crane_winch_reset();
    if (susp_restore_all_live() != 0 || frame_restore_all_live() != 0 || crane_restore_all_live() != 0) {
        printf("  [LiveRestore] non-zero restore count on reset state\n");
        bad = 1;
    }

    printf("[unit] test_twk_live_restore_guards -> %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

#include "tests/static_surface_ut.inc"
#include "tests/tweaks_live_ut.inc"
#include "tests/scout_float_ut.inc"
#include "tests/susp_rally_ut.inc"
#include "tests/tire_grip_ut.inc"
#include "tests/rut_yield_ut.inc"
#include "tests/rut_probe_ut.inc"
#include "tests/soil_probe_ut.inc"
#include "tests/reflection_probe_ut.inc"
#include "tests/material_probe_ut.inc"
#include "tests/damage_event_ut.inc"
#include "tests/damage_batch_ut.inc"
#include "tests/wheel_damage_ut.inc"
#include "tests/wheel_dig_ut.inc"

#include "tests/ini_reload_ut.inc"
#include "tests/tweaks_motor_ut.inc"
#include "tests/tweaks_sampling_ut.inc"

#include "tests/twk_release_ut.inc"

int main(int argc, char **argv)
{
    int bad = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 3 && strcmp(argv[1], "--exe") == 0) {
        bad = check(argv[2], "target_exe");
        printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
        return bad ? 1 : 0;
    }
    bad |= check("build/pristine_reconstructed.exe", "pristine");
    bad |= check("build/patched_sim.exe", "patched_sim");
    {
        FILE *f = fopen("dist/SnowRunner_pristine.exe", "rb");
        if (f) {
            fclose(f);
            bad |= check("dist/SnowRunner_pristine.exe", "dist_pristine");
        }
    }
    bad |= test_twk_cfg_schema_roundtrip();
    bad |= test_twk_hook_hit_telemetry();
    bad |= test_twk_live_restore_guards();
    bad |= test_contact_rates();
    bad |= test_static_surface();
    bad |= test_scout_and_loose();
    bad |= test_float_load();
    bad |= test_frame_transition();
    bad |= test_susp_transition(.035f, .22f);
    bad |= test_susp_transition(.12f, .45f);
    bad |= test_susp_rally();
    bad |= test_tire_grip();
    bad |= test_rut_yield();
    bad |= test_rut_probe();
    bad |= test_soil_probe();
    bad |= test_reflection_probe();
    bad |= test_material_probe();
    bad |= test_twk_wx_and_caves("build/pristine_reconstructed.exe");
    bad |= test_twk_txn_roundtrip("build/pristine_reconstructed.exe");
    bad |= test_twk_hot_reload("build/pristine_reconstructed.exe");
    bad |= test_release_config();
    bad |= test_hot_candidate(twk_parse_ini, twk_parse_hot_ini, "CraneLift=1\nEnabled=banana", "CraneMinTau=0.5x");
    twk_cfg_reset_defaults();
    bad |= test_motor_transitions();
    bad |= test_awd_resume();
    bad |= test_awd_difflock_interactions();
    bad |= test_rejected_frames();
    bad |= test_damage_events();
    bad |= test_damage_batch();
    bad |= test_wheel_damage_curve();
    bad |= test_wheel_dig_bucket();
    printf("OVERALL: %s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
