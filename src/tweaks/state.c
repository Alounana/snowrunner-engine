#define SR_CFG_IMPL
#include "tweaks_internal.h"

#if defined(SR_OFFLINE_EXPERIMENTS) || defined(SR_ENGINE_TEST_HOOKS)
int g_trace_log, g_diag_log, g_offroad_prof, g_offroad_prof_baseline;
#endif

/* ------------------------------------------------------------------ */
/* Pattern tables & shared runtime state definitions                  */
/* ------------------------------------------------------------------ */
const TwkSiteDesc g_twk_sites[S_COUNT] = {
    [S_TILT_UNPACK] = { "TILT_cargo_unpack",
                        "80 BE D2 06 00 00 00 74 ?? 80 BE D4 06 00 00 00 74 ?? 48 8D 95 D0 03 00 00 48 8B CE E8 ?? ?? "
                        "?? ?? F3 0F 10 40 14 0F 2F 05 ?? ?? ?? ?? 73 ??",
                        41, G_TILT_UNPACK },
    [S_TILT_STALL] = { "TILT_engine_stall",
                       "80 BE 4A 07 00 00 00 0F 85 ?? ?? ?? ?? F3 0F 10 85 54 02 00 00 0F 2F 05 ?? ?? ?? ?? 0F 83 ?? "
                       "?? ?? ??",
                       24, G_TILT_STALL },
    [S_AUTO_DOWNSHIFT] = { "AUTO_downshift",
                           "45 33 C9 4C 89 74 24 28 45 33 C0 ?? ?? 4C 89 74 24 20 E8 ?? ?? ?? ?? F3 0F 10 84 24 18 01 "
                           "00 00",
                           11, G_AUTO_DOWNSHIFT },
    [S_AUTO_STEP_UP] = { "AUTO_step_up",
                         "0F 28 74 24 70 44 0F 28 5C 24 20 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 47 68 0F 28 7C 24 60 48 "
                         "8B 9C 24 90",
                         11, G_AUTO_STEP_UP },
    [S_FUEL_RATE] = { "FUEL_rate",
                      "48 8B CE E8 ?? ?? ?? ?? F3 0F 10 B8 E8 05 00 00 F3 0F 59 35 ?? ?? ?? ?? F3 41 0F 59 F5 F3 0F 5C "
                      "FE",
                      20, G_FUEL },
    [S_FUEL_HUD] = { "FUEL_hud",
                     "F3 0F 10 4C 24 58 0F 2F 0D ?? ?? ?? ?? F3 0F 59 05 ?? ?? ?? ?? 76 08 F3 0F 5F 05 ?? ?? ?? ??", 17,
                     G_FUEL },
    [S_WATER_DMG] = { "WATER_dmg",
                      "66 41 0F 6E C7 0F 5B C0 F3 0F 5E C8 F3 0F 59 CA F3 0F 59 0D ?? ?? ?? ?? F3 0F 2C D1 85 D2 7E 0A "
                      "C7 86 18 01",
                      20, G_WATER_DMG },
    [S_WATER_PADDLE] = { "WATER_paddle",
                         "0F 28 C8 F3 41 0F 5C CA F3 0F 59 C9 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 0F "
                         "59 15 ?? ?? ?? ?? F3 0F 5D D4",
                         12, G_WATER_PADDLE },
    [S_GEAR_PARAMS] = { "GEAR_params",
                        "?? ?? ?? ?? ?? 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 45 33 D2 48 63 FA 48 8B E9 4D 85 "
                        "C0",
                        0, G_TIRE_RADIUS },
    [S_ANGVEL_TRUNC] = { "ANGVEL_trunc",
                         "F3 41 0F 5F C3 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 41 0F 11 08 41 0F 2F CD 73 04", 5,
                         G_TIRE_RADIUS },
    [S_CRANE_IK] = { "CRANE_ik",
                     "?? ?? ?? ?? ?? ?? ?? 55 53 41 54 41 55 48 8D A8 A8 FE FF FF 48 81 EC 38 02 00 00 48 83 79 08 00 "
                     "4C 8B E2 49 63 D8 4C 8B E9",
                     0, G_CRANE_LIFT },
    [S_QUICK_WINCH] = { "QUICK_winch",
                        "?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 41 0F 2F E5 73 13 45 8B FE 44 0F 28 EC EB 0A 48 BE "
                        "67 66 66 66 66 66 66 66 41 FF C6",
                        0, G_QUICK_WINCH },
    [S_DIFFLOCK_STEP] = { "DIFFLOCK_step",
                          "F3 0F 10 55 08 48 8B CB F3 0F 10 8C 24 60 01 00 00 E8 ?? ?? ?? ?? 8B 43 74 4C 8D 9C 24 38 "
                          "01 00 00",
                          17, G_DIFFLOCK },
    [S_OPENDIFF_FLOOR] = { "OPENDIFF_floor",
                           "48 8B 46 30 83 B8 E8 00 00 00 01 75 03 ?? ?? ?? F3 0F 5E C2 41 0F 28 DC F3 0F 5C D8 F3 0F "
                           "5F DC",
                           13, G_DIFFLOCK },
    [S_AWD_FUEL] = { "AWD_fuel",
                     "F3 0F 10 83 3C 0E 00 00 F3 0F 58 83 38 0E 00 00 F3 0F 59 F0 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8D "
                     "8B 50 01 00 00 E8 ?? ?? ?? ??",
                     20, G_REAL_AWD },
    [S_CAM_SPRING_ARM] = { "CAM_spring_arm",
                           "F3 0F 11 83 88 01 00 00 E9 85 02 00 00 ?? ?? ?? ?? ?? ?? ?? ?? F3 0F 5C 07 F3 0F 11 44 24 "
                           "30",
                           13, G_CAM_SPRING_ARM },
    [S_SMART_SHIFT] = { "SMART_shift",
                        "B8 FF FF FF FF 0F 42 F0 ?? ?? ?? ?? ?? ?? ?? ?? 74 3D 45 84 FF 75 38 8D 46 01 83 F8 01", 8,
                        G_SMART_SHIFT },
    [S_TOW_STUCK] = { "TOW_stuck",
                      "44 0F 2F CE ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 0F 5C 85 A0 00 00 00 73 05 0F 28 CE EB "
                      "09",
                      4, G_TOW_ASSIST },
    [S_TOW_PULL] = { "TOW_pull", "80 BF DC 00 00 00 00 74 0B 41 C7 46 0C ?? ?? ?? ?? 41 B4 01 48 8B 4F 08 E8", 13,
                     G_TOW_ASSIST },
    [S_DEBRIS_IMP] = { "DEBRIS_imp",
                       "0F 54 15 ?? ?? ?? ?? F3 0F 5D 53 28 F3 0F 11 53 28 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 49 8B 5B "
                       "28 49 8B 6B 30",
                       17, G_DEBRIS_IMPACT },
    [S_WHEEL_SOFT] = { "WHEEL_soft",
                       "F3 0F 5E B1 94 00 00 00 F3 0F 59 F2 F3 41 0F 5F F0 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 41 0F 28 FA "
                       "F3 0F 5C FE 48 8B 49 18",
                       17, G_WHEEL_SOFT_CLAMP },
    [S_TOW_SNAP] = { "TOW_snap",
                     "41 0F 28 C1 F3 0F 10 35 ?? ?? ?? ?? 48 8B 8E B0 08 00 00 44 0F 28 8C 24 20 01 00 00 F3 0F 5E F0 "
                     "F3 41 0F 59 F3",
                     8, G_TOW_SNAP },
    [S_TOW_SNAP_GRACE] = { "TOW_snap_grace",
                           "F3 44 0F 10 82 A8 00 00 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 44 0F 28 94 "
                           "24 10 01 00 00 44 0F 28 84 24 30 01 00 00",
                           9, G_TOW_SNAP },
    [S_TOW_STEER_TRAIL] = { "TOW_steer_trail",
                            "F3 0F 5C 44 24 70 F3 0F 5C 4C 24 78 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? E8 ?? "
                            "?? ?? ?? F3 0F 10 44 24 40 48 8D 95 90 00 00 00",
                            12, G_TOW_STEER_TRAIL },
    [S_OPEN_OVERSPEED] = { "OPEN_overspeed",
                           "80 78 12 00 74 15 F3 0F 10 8D 68 01 00 00 F3 41 0F 59 CD F3 0F 58 4C 24 48 EB 0B ?? ?? ?? "
                           "?? ?? ?? ?? ?? ?? ?? ?? F3 0F 5D C8 F3 41 0F 58 D5 41 0F 2F CB 73 06 41 0F 28 D3 EB 04 F3 "
                           "0F 5D D1",
                           27, G_ENGINE_BRAKE },
    [S_HGEAR_STALL] = { "HGEAR_stall",
                        "F3 0F 5C C8 F3 41 0F 5F CD F3 41 0F 11 8C 24 1C 01 00 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
                        "?? 48 8B 4E 20 E8 ?? ?? ?? ??",
                        19, G_HIGH_GEAR_DOWNSHIFT },
    [S_PUSH_SHARE] = { "PUSH_share",
                       "76 17 0F 59 2D ?? ?? ?? ?? 0F 29 6D F0 0F 57 C0 0F 59 E0 0F 29 65 90 EB 32 ?? ?? ?? ?? ?? ?? "
                       "?? 0F 59 E8 0F 29 6D F0 41 0F 28 CC F3 0F 5C CE",
                       25, G_PUSH_SHARE },
    [S_WHEEL_DIG_FPS] = { "WHEEL_dig_fps",
                          "44 0F 28 C1 0F 29 70 D8 48 8B 81 C8 02 00 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? F7 83 E4 "
                          "00 00 00 00 08 00 00 48 8B 8B C8 02 00 00 0F B7 81 D4 01 00 00",
                          15, G_WHEEL_DIG_FPS },
    [S_WHEEL_STATIC_SOFT] = { "WHEEL_static_soft",
                              "F3 0F 10 77 20 45 84 E4 75 15 0F 28 C6 F3 0F 59 05 ?? ?? ?? ?? F3 41 0F 5D C2 F3 0F 11 "
                              "47 20 49 8B D7",
                              17, G_WHEEL_SOFT_CLAMP },
    [S_SHIFT_TIRE_SCALE] = { "SHIFT_tire_scale",
                             "44 8B CB 44 0F 29 44 24 50 0F 57 F6 ?? ?? ?? ?? ?? ?? ?? ?? ?? 44 0F 29 4C 24 40 F3 44 "
                             "0F 10 0D ?? ?? ?? ??",
                             12, G_TIRE_RADIUS },
    [S_COCKPIT_VEL] = { "COCKPIT_vel",
                        "48 8B 49 08 45 33 C0 33 D2 ?? ?? ?? ?? ?? 8B 83 88 00 00 00 48 8D 8D E0 00 00 00 F2 0F 10 8B "
                        "80 00 00 00",
                        9, G_COCKPIT_SPEED_SHIFT },
    [S_WHEEL_SOFT_CB] = { "WHEEL_soft_cb",
                          "F3 41 0F 5D C2 F3 0F 11 47 20 49 8B D7 48 8B CF ?? ?? ?? ?? ?? F3 0F 11 77 20 49 8B 47 30 "
                          "F3 0F 10 00 F3 0F 58 87 A8 00 00 00",
                          16, G_TIRE_PROG },
    [S_HIGHWAY_FRIC] = { "HIGHWAY_fric",
                         "F3 0F 10 4D EC F3 0F 59 8F 50 01 00 00 F3 0F 58 D1 0F 54 15 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
                         "?? F3 0F 5C CA F3 0F 59 8F A4 00 00 00 F3 0F 59 15 ?? ?? ?? ?? F3 0F 58 CA",
                         24, G_HIGHWAY_FRIC },
    [S_STEER] = { "STEER_limit",
                  "40 38 AF D0 00 00 00 74 07 0F 2F F7 73 0C EB 05 0F 2F F7 76 05 F3 41 0F 59 F2 ?? ?? ?? ?? ?? ?? ?? "
                  "?? ?? ?? ?? ?? F3 0F 10 83 B0 00 00 00",
                  26, G_STEER },
    [S_TIRE_FRIC] = { "TIRE_fric",
                      "80 BF C0 01 00 00 00 74 11 80 BF D1 00 00 00 00 75 08 F3 0F 10 8F C4 01 00 00 ?? ?? ?? ?? ?? ?? "
                      "?? ?? ?? 48 8B 45 88 F3 0F 10 54 24 4C",
                      26, G_CORNER_SLIP },
    [S_ARTIC_STEER] = { "ARTIC_steer",
                        "E8 ?? ?? ?? ?? 85 C0 75 61 ?? ?? ?? ?? ?? ?? ?? F3 41 0F 58 C2 F3 0F 59 C7 41 0F 28 CA F3 0F "
                        "5C C8",
                        9, G_ARTIC_STEER },
    [S_SCOUT_SNORKEL] = { "SCOUT_snorkel",
                          "F3 0F 59 1D ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 44 0F 28 C6 F3 44 0F 5C C7 44 0F 2F 9E "
                          "30 07 00 00",
                          8, G_SCOUT_FLOAT },
    [S_WATER_AABB_FIX] = { "WATER_aabb_fix",
                           "48 8B 99 80 00 00 00 48 85 DB 74 ?? 8B B1 88 00 00 00 85 F6 74 09 E8 ?? ?? ?? ?? 3B F0 75 "
                           "?? 4C 39 A3 38 01 00 00 74 ?? 45 33 C9 4C 89 64 24 20 45 33 C0 48 8D 94 24 B0 00 00 00 48 "
                           "8B CB E8 ?? ?? ?? ?? 41 0F 2E C1 74 ?? F3 41 0F 58 C0 0F 2F 07 77 3E",
                           10, G_WATER_ENTRY },
    [S_WATER_BODY_RAMP] = { "WATER_body_ramp",
                            "0F 2F E8 76 0E F3 0F 5E C5 0F 28 C8 0F C6 C9 00 0F 59 E1 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
                            "?? ?? ?? ?? ?? 8B 85 B8 04 00 00 39 85 B0 04 00 00 75 14",
                            19, G_WATER_ENTRY },
    [S_CONTACT_HARD_CAP] = { "CONTACT_hard_cap",
                             "F3 0F 5D 4C 24 30 F3 0F 58 E1 F3 0F 5C D9 F3 0F 59 0D ?? ?? ?? ?? F3 0F 58 CA ?? ?? ?? "
                             "?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 83 7C 24 28 00 F3 0F 11 A5 B8 00 00 00 F3 0F 10 85 B8 00 "
                             "00 00 41 0F 57 DB",
                             26, G_IMPACT_RESHAPE },
    [S_CONTACT_ANISO] = { "CONTACT_aniso",
                          "CC CC CC CC ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 "
                          "90 48 81 EC 70 01 00 00 0F 29 70 B8 0F 29 78 A8 44 0F 29 40 98",
                          4, G_CORNER_SLIP },
    [S_MUD_CONTACT] = { "MUD_contact",
                        "89 87 88 01 00 00 F3 0F 10 05 ?? ?? ?? ?? EB 11 ?? ?? ?? ?? ?? ?? ?? ?? ?? "
                        "F3 0F 10 05 ?? ?? ?? ?? 0F 2F F0 0F 82 ?? ?? ?? ?? 80 BF F5 00 00 00 00",
                        16, G_MUD_CONTACT },
    [S_MUD_THRUST_GATE] = { "MUD_thrust_gate",
                            "44 0F 28 5C 24 40 44 0F 59 D8 F3 0F 10 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
                            "?? 0F 28 CE F3 0F 5C CF F3 0F 58 CE F3 0F 5C CF",
                            18, G_MUD_THRUST_FIX },
    [S_DEACT_CMP_ST] = { "DEACT_cmp_st",
                         "64 24 20 E8 ?? ?? ?? ?? 8B F8 83 FF ?? 7E 1B F6 43 32 0C 74 15 48 8B 4B 20 44 38 A1 45 01",
                         12, G_SLEEP_DELAY },
    [S_DEACT_CMP_MT1] = { "DEACT_cmp_mt1",
                          "89 B8 00 00 00 E8 ?? ?? ?? ?? 83 FB ?? 0F 8F 16 01 00 00 33 DB 89 5F 08 E9 0E 01 00 00", 12,
                          G_SLEEP_DELAY },
    [S_DEACT_CMP_MT2] = { "DEACT_cmp_mt2",
                          "7C 24 20 E8 ?? ?? ?? ?? 33 DB 83 F8 ?? 7F 03 89 5F 08 8B 0D ?? ?? ?? ?? FF 15", 12,
                          G_SLEEP_DELAY },
    [S_DEACT_CMP_JOB] = { "DEACT_cmp_job",
                          "88 7A 28 E9 ?? ?? ?? ?? 41 83 7A 5C ?? 7F 08 44 89 4A 08 49 8B 52 20 45 0F B7 42 58", 12,
                          G_SLEEP_DELAY },
    [S_DEACT_CMP_SP1] = { "DEACT_cmp_sp1",
                          "E1 7F 3A C8 44 0F 47 C7 41 83 E0 7F 41 80 F8 ?? 77 14 48 8B 45 A0 48 8B 08 4A 63 04 19", 15,
                          G_SLEEP_DELAY },
    [S_DEACT_CMP_SP2] = { "DEACT_cmp_sp2",
                          "E1 7F 3A C8 44 0F 47 CF 41 83 E1 7F 41 80 F9 ?? 77 09 48 8B 44 24 48 46 89 2C 80 41 0F B7 "
                          "87 00",
                          15, G_SLEEP_DELAY },
    [S_DEACT_CMP_SP3] = { "DEACT_cmp_sp3",
                          "E1 7F 3A C8 44 0F 47 CF 41 83 E1 7F 41 80 F9 ?? 77 09 48 8B 44 24 48 46 89 2C 80 41 0F B7 "
                          "87 00",
                          15, G_SLEEP_DELAY },
    [S_PHYS_ACT_MARGIN] = { "PHYS_act_margin",
                            "F3 0F 10 5C 24 50 F3 0F 10 05 ?? ?? ?? ?? F3 0F 5C D8 F3 0F 11 5C 24 50 F3 0F 10 4C 24 58",
                            10, G_WAKE_RADIUS },
    [S_CARGO_WAKE_ENTRY] = { "CARGO_wake_entry",
                             "E8 ?? ?? ?? ?? 80 BB ?? 00 00 00 00 74 1A 48 8B 8B 80 00 00 00 48 8B 89 30 02 00 00 E8 "
                             "?? ?? ?? ?? C6 83 D5 00 00 00 00",
                             7, G_WAKE_RADIUS },
    [S_DMG] = { "DMG_rebuild",
                "48 8B C8 E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 4C 3B F8 0F 84 ?? ?? ?? "
                "?? 49 8B 07 4C 8B B0 18 07 00 00",
                8, G_DAMAGE },
    [S_DAMAGE_STORE] = { "DMG_store",
                         "41 8B C6 48 C1 E8 08 48 05 00 00 80 FF 49 8D 0C C4 48 8B 16 E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? 48 "
                         "8B 1E",
                         0, G_DAMAGE },
    [S_WHEEL_DAMAGE] = { "WHEEL_damage",
                         "8B 4B 4C 83 E1 1F 80 7D 98 00 75 15 8D 41 F9 83 F8 01 0F 86 ?? ?? ?? ?? 83 F9 04 0F 84 "
                         "?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 4C 89 65 B0 4C 89 65 E0 49 8B CC FF 15",
                         33, G_DAMAGE },
    [S_DMG_COUPLED] = { "DMG_coupled",
                        "4C 8B C5 48 8B D6 FF 10 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 0F B6 D8 48 8B CE E8 ?? ?? ?? ?? "
                        "84 DB 74 68 0F B6 C3",
                        8, G_DAMAGE },
    [S_RECOVER] = { "RECOVER_keep_cargo", "4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? BA D5 EC E2 6B 48 8B CB E8", 0,
                    G_RECOVER },
    [S_RECOVER_UNPACKED] = { "RECOVER_keep_unpacked",
                             "48 83 EC 38 48 8B 0D ?? ?? ?? ?? 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 48 C7 44 24 "
                             "20 00 00 00 00 BA 1B 14 1F 33 48 8B 89 C0 01 00 00 E8 ?? ?? ?? ??",
                             0, G_RECOVER_UNPACKED },
    [S_SHIFT_HANDOVER] = { "SHIFT_handover",
                           "44 0F 2F 9E D8 00 00 00 73 0C ?? ?? ?? ?? ?? ?? ?? E9 E1 00 00 00 F3 0F 10 54 24 54", 10,
                           G_SMART_SHIFT },
    [S_SHIFT_TORQUE] = { "SHIFT_torque",
                         "45 0F 28 D3 ?? ?? ?? ?? ?? ?? ?? ?? 0F 2F C7 0F 86 ?? ?? ?? ?? 80 BF A4 01 00 00 00 0F 84", 4,
                         G_SMART_SHIFT },
    [S_SOIL_WHEEL] = { "SOIL_wheel",
                       "F3 0F 58 E9 0F 2F 2D ?? ?? ?? ?? 0F 86 ED 00 00 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? E9 D8 00 "
                       "00 00 44 8B C0",
                       17, G_TERRAIN_SMOOTH },
    [S_SOIL_GATE] = { "SOIL_gate", "F3 41 0F 58 C1 ?? ?? ?? ?? ?? ?? 0F 8E 84 02 00 00 48 8B 87 18 03 00 00", 5,
                      G_TERRAIN_SMOOTH },
    [S_SOIL_END] = { "SOIL_end",
                     "B3 01 EB 02 32 DB ?? ?? ?? ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 0F B6 C3 4C 8D 9C 24 20 01 00 00", 6,
                     G_TERRAIN_SMOOTH },
    [S_MATERIAL_CB] = { "MAT_cb", "45 33 C0 48 8B CD 48 89 7C 24 38 E8 76 F0 01 00 44 0F B6 43 49 48 8B F8 45 84 C0",
                        11, TWK_REF_DIAG },
    [S_REF_BEGIN] = { "REF_begin", "45 33 C9 49 8B D4 49 8B CE E8 07 D8 12 00 4D 8B CE 48 8B 45 E8 F3 0F 10 50 40", 9,
                      TWK_REF_DIAG },
    [S_REF_LOAD] = { "REF_load", "75 1B 8B 51 04 48 8B CB E8 F6 CD 0B 00 84 C0 75 0C 48 8D 0D", 8, TWK_REF_DIAG },
    [S_REF_DRAW] = { "REF_draw", "45 33 C0 41 8D 50 04 49 8B CE E8 5E C2 4E 00 FF C7 3B BE 90 01 00 00 7E 84", 10,
                     TWK_REF_DIAG },
    [S_REF_END] = { "REF_end", "48 8D 95 C0 02 00 00 48 8B CE E8 20 BF FF FF 8B D8 45 33 FF 85 C0 0F 84", 10,
                    TWK_REF_DIAG },
    [S_REF_UPLOAD] = { "REF_upload", "48 89 44 24 20 41 FF 92 80 01 00 00 8B 43 30 89 43 28 C7 43 2C 00 00 00 00", 5,
                       TWK_REF_DIAG },
    [S_REF_SLOT] = { "REF_slot",
                     "48 8B 0B 48 85 C9 74 09 48 8B 56 10 E8 FD 89 FF FF 48 83 C3 08 48 FF C7 48 3B FD 75 E3", 12,
                     TWK_REF_DIAG },
    [S_GEAR_COAST] = { "GEAR_coast",
                       "0F 58 C8 0F 58 CA 0F 29 4D 90 ?? ?? ?? ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 8B 50 01 00 00 48 8B "
                       "01 "
                       "48 8D 55 90",
                       10, G_LOW_RANGE_CAP },
    [S_LOW_DRIVE] = { "LOW_drive",
                      "?? ?? ?? ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 8B 50 01 00 00 48 8B 01 48 8D 55 90 FF 90 C8 00 00 00 "
                      "4C 8B 47 28",
                      0, G_LOW_RANGE_CAP },
    [S_CURB_FIRST] = { "CURB_first",
                       "?? ?? ?? ?? ?? ?? ?? 48 89 70 10 55 57 41 54 41 56 41 57 48 8D 68 A1 48 81 EC A0 00 00 00 48 "
                       "8B",
                       0, TWK_REF_DIAG },
    [S_CURB_BATCH] = { "CURB_batch",
                       "?? ?? ?? ?? ?? 48 89 4C 24 08 55 53 56 57 41 54 41 56 41 57 48 8D AC 24 10 F1 FF FF 48 81 EC "
                       "F0 0F 00 00",
                       0, TWK_REF_DIAG },
    [S_SADDLE_WORLD] = { "SADDLE_world",
                         "?? ?? ?? ?? ?? 48 89 74 24 10 57 48 83 EC 20 0F 28 D3 49 8B D8 48 8B FA 48 8B F1 E8 50 00 00 "
                         "00 85 C0 75 33",
                         0, TWK_REF_DIAG },
    [S_SADDLE_EXPORT] = { "SADDLE_export",
                          "?? ?? ?? ?? ?? ?? ?? 4C 89 40 18 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 48 FE FF FF "
                          "48 81 EC 78 02 00 00",
                          0, TWK_REF_DIAG },
    [S_WHEEL_TERRAIN_TOI] = { "WHEEL_TERRAIN_TOI",
                              "?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 41 56 48 81 EC 40 02 00 00 48 8B F9 49 "
                              "8B F1 8B 0D ?? ?? ?? ?? 4D 8B F0 48 8B EA FF 15",
                              0, G_TERRAIN_TOI },
    [S_TRAILER_BREAK_RAMP] = { "TRAILER_break_ramp",
                               "80 BB 30 08 00 00 00 74 13 80 BB 29 08 00 00 00 74 0A F3 0F 10 1D ?? ?? ?? ?? EB 03 0F "
                               "57 DB 48 8B 83 08 08 00 00",
                               22, G_TRAILER_DETACH },
    [S_TRAILER_BREAK_REMOTE] = { "TRAILER_break_remote",
                                 "80 BB 30 08 00 00 00 0F 29 74 24 30 0F 57 F6 74 0F 40 84 FF 75 0A F3 0F 10 1D ?? ?? "
                                 "?? "
                                 "?? EB 03 0F 57 DB 48 8B 83 08 08 00 00",
                                 26, G_TRAILER_DETACH },
    [S_TRAILER_BREAK_SET] = { "TRAILER_break_set",
                              "80 BB 30 08 00 00 00 0F 29 74 24 30 0F 57 F6 74 0F 40 84 FF 74 0A F3 0F 10 1D ?? ?? ?? "
                              "?? EB 03 0F 57 DB 48 8B 83 08 08 00 00",
                              26, G_TRAILER_DETACH }
};

_Static_assert(sizeof(g_twk_sites) / sizeof(g_twk_sites[0]) == S_COUNT, "g_twk_sites size mismatch");

WCHAR g_exe_dir[MAX_PATH];
WCHAR g_ini_dir[MAX_PATH];
WCHAR g_ini_name[64];
WCHAR g_ini_path[MAX_PATH + 24];
WCHAR g_log_path[MAX_PATH + 24];
HANDLE g_log = INVALID_HANDLE_VALUE;
volatile LONG g_log_lock = 0;
static TwkLogSinkFn g_twk_log_sink = NULL;
TwkBlackboxFn g_twk_bb_hook = NULL;

void twk_set_log_sink(TwkLogSinkFn fn)
{
    g_twk_log_sink = fn;
}

void twk_set_blackbox_hook(TwkBlackboxFn fn)
{
    g_twk_bb_hook = fn;
}
volatile LONG g_trace_lines = 0;
volatile ULONGLONG g_phys_tick_ms = 0;
volatile LONG g_stop_worker = 0;
volatile LONG *g_twk_inflight_ptr = NULL;

volatile LONG g_smart_shift_log_count = 0;
volatile LONG g_debris_log_count = 0;
volatile LONG g_tow_snap_log_count = 0;
volatile LONG g_hgear_log_count = 0;
volatile LONG g_auto_awd_log_count = 0;
volatile LONG g_crane_log_count = 0;
volatile LONG g_qw_log_count = 0;
volatile LONG g_tire_contact_log_count = 0;
volatile LONGLONG g_tire_contact_last_ms = 0;
volatile LONG g_wheel_dig_logged = 0;
volatile LONG g_chassis_skid_log_count = 0;
volatile LONGLONG g_chassis_skid_last_ms = 0;
volatile LONG g_mud_gate_log_count = 0;
volatile LONG g_mud_rhs_log_count = 0;
volatile LONG g_impact_log_count = 0;
volatile LONGLONG g_impact_last_ms = 0;
volatile LONG g_impact_damp_hits = 0;
volatile LONG g_dirt_slope_log_count = 0;
volatile LONGLONG g_dirt_slope_last_ms = 0;

find_truck_desc_fn g_find_truck_desc = NULL;

unsigned char *g_steer_set_fn = NULL;
unsigned char *g_set_fric_fn = NULL;

get_gear_params_fn g_orig_gear_params = NULL;
crane_ik_update_fn g_orig_crane_ik = NULL;
volatile float g_last_phys_dt = 1.0f / 60.0f;
volatile int g_have_phys_dt = 0;

xml_child_fn g_qw_xml_child = NULL;
xml_float_fn g_qw_xml_float = NULL;
uintptr_t *g_qw_plants_beg_ptr = NULL;
uintptr_t *g_qw_plants_end_ptr = NULL;

brake_step_fn g_orig_brake_step = NULL;
cam_raycast_fn g_cam_raycast_fn = NULL;
get_phys_mgr_fn g_get_phys_mgr_fn = NULL;
world_cast_ray_fn g_world_cast_ray_fn = NULL;
cam_add_hit_fn g_orig_cam_add_hit = NULL;
void *g_orig_cam_dtor = NULL;
void *g_static_cam_vft[2] = { NULL, NULL };

soft_contact_cb_fn g_orig_soft_contact_cb = NULL;
uintptr_t g_addon_contact_vtbl = 0;
addon_contact_cb_fn g_orig_addon_contact_cb = NULL;
contact_added_cb_fn g_orig_addon_added_cb = NULL;
uintptr_t g_wheel_contact_vtbl = 0;
contact_added_cb_fn g_orig_wheel_added_cb = NULL;
hk_ufloat8_fn g_ufloat8_from_float = NULL;
unsigned char g_chassis_skid_fric_u8 = 10u;
unsigned char *g_mud_thrust_skip_target = NULL;
unsigned char g_impact_chassis_fric_u8 = 68u;
add_toi_fn g_orig_add_toi = NULL;
uintptr_t g_terrain_base = 0;
contact_build_jac_fn g_orig_contact_build_jac = NULL;
unsigned char *g_recover_thunk = NULL;

uintptr_t g_wheel_vtbl = 0;
const unsigned char *g_soft_eff_site = NULL;
volatile LONG g_susp_dyn_calls = 0;
volatile LONG g_diag_logs = 0;
volatile ULONGLONG g_diag_last_ms = 0;

const float *g_dmg_stall_flag_ptr = NULL;
unsigned char *g_set_gear_fn = NULL;
unsigned char *g_force_gear_reset_fn = NULL;
volatile LONG g_hgear_ui_lock = 0;
volatile LONG g_hgear_ui_sync_pending = 0;
volatile ULONGLONG g_hgear_ui_sync_ms = 0;
volatile ULONGLONG g_hgear_sync_alive_ms = 0;
volatile uintptr_t g_hgear_sync_truck = 0;
uintptr_t g_get_node_fn_desc = 0;
unsigned char *g_ssl_push_frame = NULL;
unsigned char *g_ssl_pop_frame = NULL;
volatile LONG g_auto_awd_ui_lock = 0;
volatile LONG g_auto_awd_ui_sync_pending = 0;
volatile LONG g_in_awd_ssl_call = 0;
ULONGLONG g_auto_awd_sync_ms = 0;
uintptr_t g_auto_awd_sync_truck = 0;
uintptr_t g_auto_awd_sync_action = 0;
int g_auto_awd_sync_want = 0;
volatile LONG g_auto_awd_sync_gen = 0;
uintptr_t g_tic_cls_desc = 0;
uintptr_t g_tic_change_awd_fn_desc = 0;
uint32_t g_tic_curr_truck_id = 0xFFFFFFFFu;
volatile LONG g_auto_awd_ui_log_count = 0;

unsigned char *g_tpl = NULL;
volatile LONG g_dmg_calls = 0;
volatile LONG g_dmg_coupled_calls = 0;
unsigned char *g_ssl_vm_exec = NULL;
unsigned char *g_ssl_get_member = NULL;
unsigned char *g_variant_dtor = NULL;
volatile uintptr_t g_dist_fn_desc = 0;
volatile LONG g_coupled_cached = 0;
uint32_t g_coupled_pc = 0;
uint32_t g_id_truck = 18;
uint32_t g_id_dmgmult = 95;
uintptr_t *g_ssl_strpool_ptr = NULL;
volatile LONG g_recover_loose_calls = 0;
volatile LONG g_recover_loose_skipped = 0;

volatile uintptr_t g_impact_chassis_xforms[IMPACT_CHASSIS_CAP];
volatile uintptr_t g_impact_wheel_xforms[IMPACT_WHEEL_CAP];
volatile LONG g_aniso_active_cnt __attribute__((aligned(64))) = 0;

#include "../sr_core/sr_ini_location.h"

void init_paths(void)
{
    g_ini_path[0] = 0;
    if (!dir_of_module(NULL, g_exe_dir, MAX_PATH)) return;
    join_w(g_log_path, sizeof(g_log_path) / sizeof(WCHAR), g_exe_dir, L"\\SR_Tweaks.log");
    sr_select_ini(g_exe_dir, NULL, L"\\SR_Tweaks.ini", g_ini_dir, g_ini_path, g_ini_name);
}

void write_default_ini(void)
{
    if (!sr_ini_create_default_localized(g_ini_path, g_default_ini, (DWORD)(sizeof(g_default_ini) - 1),
                                         g_default_ini_en, (DWORD)(sizeof(g_default_ini_en) - 1)))
        OutputDebugStringW(L"SR: cannot publish missing INI, using memory defaults");
}

static int read_config(int hot)
{
    DWORD n;
    int missing;
    char *buf = sr_ini_read_snapshot(g_ini_path, &n, hot, &missing);
    if (!buf && hot) {
        DWORD error = GetLastError();
        log_line("[HotReload] INI unavailable or incomplete, keeping active configuration");
        SetLastError(error);
        return 0;
    }
    if (hot) {
        int valid = twk_parse_hot_ini(buf, n);
        HeapFree(GetProcessHeap(), 0, buf);
        if (!valid) {
            log_line("[HotReload] Invalid Enabled or no valid keys, keeping active configuration");
            SetLastError(ERROR_INVALID_DATA);
            return 0;
        }
        twk_cfg_apply_constraints();
        return 1;
    }
    twk_cfg_reset_defaults();
    if (buf) {
        twk_parse_ini(buf, n);
        HeapFree(GetProcessHeap(), 0, buf);
    } else {
        if (missing) write_default_ini();
        twk_parse_ini(g_default_ini, (DWORD)(sizeof(g_default_ini) - 1));
    }
    twk_cfg_apply_constraints();
    return 1;
}

void load_ini(void)
{
    (void)read_config(0);
}

int twk_reload_ini(void)
{
    return read_config(1);
}

void log_open(void)
{
    if (g_twk_log_sink) return;
    sr_log_open(&g_log, g_log_path, g_log_on);
}
void log_close(void)
{
    if (g_twk_log_sink) return;
    sr_log_close(&g_log, &g_log_lock);
}
void log_write(const char *s, unsigned int n)
{
    if (g_twk_log_sink) {
        if (g_log_on && s && n) g_twk_log_sink(0, 0, s, n);
        return;
    }
    sr_log_write(&g_log, &g_log_lock, s, n);
}
void log_line(const char *msg)
{
    if (g_twk_log_sink) {
        if (g_log_on && msg) {
            int is_tr = (memcmp(msg, "[TRACE]", 7u) == 0) ? 1 : 0;
            g_twk_log_sink(is_tr, 1, msg, (unsigned int)strlen(msg));
        }
        return;
    }
    sr_log_line(&g_log, &g_log_lock, msg);
}

void twk_offroad_step_line(const char *s, unsigned int n)
{
    if (g_twk_log_sink && g_log_on && s && n) g_twk_log_sink(3, 0, s, n);
}

void twk_rut_line(const char *s, unsigned int n)
{
    if (g_twk_log_sink && g_log_on && s && n) g_twk_log_sink(4, 0, s, n);
}

void twk_soil_line(const char *s, unsigned int n)
{
    if (g_twk_log_sink && g_log_on && s && n) g_twk_log_sink(5, 0, s, n);
}

void twk_offroad_log_line(const char *s, unsigned int n)
{
    if (!g_twk_log_sink || !g_log_on || !s || !n) return;
    g_twk_log_sink(2, 0, s, n);
}

TwkHookHitStat g_twk_hook_stats[TWK_HID_COUNT] = {
#define TWK_HOOK_HIT_INIT(fn) { #fn, 0ULL },
    TWK_HOOK_HIT_LIST(TWK_HOOK_HIT_INIT)
#undef TWK_HOOK_HIT_INIT
};

char *twk_pu64_bounded(char *p, char *end, uint64_t v)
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

static char *twk_ps_bounded(char *p, char *end, const char *s)
{
    if (!s) return p;
    while (*s && p < end)
        *p++ = *s++;
    return p;
}

void twk_reset_hook_hits(void)
{
    unsigned int i;
    for (i = 0u; i < (unsigned int)TWK_HID_COUNT; i++) {
        __atomic_store_n(&g_twk_hook_stats[i].hits, 0ULL, __ATOMIC_RELAXED);
    }
}

uint64_t twk_total_hook_hits(void)
{
    unsigned int i;
    uint64_t total = 0ULL;
    for (i = 0u; i < (unsigned int)TWK_HID_COUNT; i++) {
        total += __atomic_load_n(&g_twk_hook_stats[i].hits, __ATOMIC_RELAXED);
    }
    return total;
}

void twk_log_hook_hits_summary(const char *reason)
{
    unsigned int i, active = 0u, zero_cnt = 0u;
    uint64_t counts[TWK_HID_COUNT];
    char buf[440] = { 0 }, *p, *end;
    int first_line = 1, has_tokens = 0;

    for (i = 0u; i < (unsigned int)TWK_HID_COUNT; i++) {
        counts[i] = __atomic_load_n(&g_twk_hook_stats[i].hits, __ATOMIC_RELAXED);
        if (counts[i] > 0ULL)
            active++;
        else
            zero_cnt++;
    }

    end = buf + sizeof(buf) - 1u;
    p = buf;
    p = twk_ps_bounded(p, end, "[SUMMARY][HITS] reason=");
    p = twk_ps_bounded(p, end, reason ? reason : "unknown");
    p = twk_ps_bounded(p, end, " active=");
    p = twk_pu64_bounded(p, end, (uint64_t)active);
    p = twk_ps_bounded(p, end, "/");
    p = twk_pu64_bounded(p, end, (uint64_t)TWK_HID_COUNT);

    for (i = 0u; i < (unsigned int)TWK_HID_COUNT; i++) {
        char tok[96] = { 0 }, *tp = tok, *tend = tok + sizeof(tok) - 1u;
        size_t tlen;
        if (counts[i] == 0ULL) continue;
        tp = twk_ps_bounded(tp, tend, " ");
        tp = twk_ps_bounded(tp, tend, g_twk_hook_stats[i].name);
        tp = twk_ps_bounded(tp, tend, "=");
        tp = twk_pu64_bounded(tp, tend, counts[i]);
        *tp = 0;
        tlen = (size_t)(tp - tok);
        if ((size_t)(end - p) < tlen && has_tokens) {
            *p = 0;
            log_line(buf);
            p = buf;
            p = twk_ps_bounded(p, end, "[SUMMARY][HITS] (cont)");
            first_line = 0;
        }
        p = twk_ps_bounded(p, end, tok);
        has_tokens = 1;
    }
    if (first_line || has_tokens) {
        *p = 0;
        log_line(buf);
    }

    if (zero_cnt > 0u) {
        p = buf;
        p = twk_ps_bounded(p, end, "[SUMMARY][ZERO_HITS] reason=");
        p = twk_ps_bounded(p, end, reason ? reason : "unknown");
        has_tokens = 0;
        for (i = 0u; i < (unsigned int)TWK_HID_COUNT; i++) {
            char tok[64] = { 0 }, *tp = tok, *tend = tok + sizeof(tok) - 1u;
            size_t tlen;
            if (counts[i] > 0ULL) continue;
            tp = twk_ps_bounded(tp, tend, " ");
            tp = twk_ps_bounded(tp, tend, g_twk_hook_stats[i].name);
            *tp = 0;
            tlen = (size_t)(tp - tok);
            if ((size_t)(end - p) < tlen && has_tokens) {
                *p = 0;
                log_write(buf, (unsigned int)(p - buf));
                p = buf;
                p = twk_ps_bounded(p, end, "[SUMMARY][ZERO_HITS] (cont)");
            }
            p = twk_ps_bounded(p, end, tok);
            has_tokens = 1;
        }
        if (has_tokens) {
            *p = 0;
            log_write(buf, (unsigned int)(p - buf));
        }
    }
}

void twk_reset_runtime_state(void)
{
    __atomic_store_n(&g_twk_inflight_ptr, NULL, __ATOMIC_RELEASE);
    twk_reset_hook_hits();
    g_phys_tick_ms = 0;
    g_have_phys_dt = 0;
    g_last_phys_dt = 1.0f / 60.0f;
    g_trace_lines = 0;
    g_mud_gate_log_count = 0;
    g_mud_rhs_log_count = 0;
    g_smart_shift_log_count = 0;
    g_debris_log_count = 0;
    g_tow_snap_log_count = 0;
    g_tire_contact_log_count = 0;
    g_tire_contact_last_ms = 0;
    g_wheel_dig_logged = 0;
    g_wheel_vtbl = 0;
    g_soft_eff_site = NULL;
    g_addon_contact_vtbl = 0;
    g_orig_addon_contact_cb = NULL;
    g_orig_addon_added_cb = NULL;
    g_wheel_contact_vtbl = 0;
    g_orig_wheel_added_cb = NULL;
    g_ufloat8_from_float = NULL;
    curb_reset();
    g_orig_add_toi = NULL;
    g_terrain_base = 0;
    g_orig_contact_build_jac = NULL;
    g_recover_thunk = NULL;
    g_chassis_skid_fric_u8 = 10u;
    g_chassis_skid_log_count = 0;
    g_chassis_skid_last_ms = 0;
    g_impact_chassis_fric_u8 = 68u;
    g_impact_log_count = 0;
    g_impact_last_ms = 0;
    g_impact_damp_hits = 0;
    g_susp_dyn_calls = 0;
    g_diag_logs = 0;
    g_diag_last_ms = 0;

    g_ssl_strpool_ptr = NULL;
    g_ssl_vm_exec = NULL;
    g_ssl_get_member = NULL;
    g_variant_dtor = NULL;
    g_ssl_push_frame = NULL;
    g_ssl_pop_frame = NULL;
    g_dist_fn_desc = 0;
    g_coupled_cached = 0;
    g_dmg_calls = 0;
    g_dmg_coupled_calls = 0;
    g_force_gear_reset_fn = NULL;
    g_hgear_ui_lock = 0;
    g_hgear_ui_sync_pending = 0;
    g_hgear_ui_sync_ms = 0;
    g_hgear_sync_alive_ms = 0;
    g_hgear_sync_truck = 0;
    g_get_node_fn_desc = 0;
    g_auto_awd_ui_lock = 0;
    g_auto_awd_ui_sync_pending = 0;
    g_in_awd_ssl_call = 0;
    g_auto_awd_sync_ms = 0;
    g_auto_awd_sync_truck = 0;
    g_auto_awd_sync_action = 0;
    g_auto_awd_sync_want = 0;
    g_auto_awd_sync_gen = 0;
    g_tic_cls_desc = 0;
    g_tic_change_awd_fn_desc = 0;
    g_tic_curr_truck_id = 0xFFFFFFFFu;
    g_auto_awd_ui_log_count = 0;
    g_recover_loose_calls = 0;
    g_recover_loose_skipped = 0;
    g_qw_xml_child = NULL;
    g_qw_xml_float = NULL;
    g_qw_log_count = 0;
    g_crane_log_count = 0;
    g_hgear_log_count = 0;
    g_auto_awd_log_count = 0;
    g_dirt_slope_log_count = 0;
    g_dirt_slope_last_ms = 0;
    memset((void *)g_impact_chassis_xforms, 0, sizeof(g_impact_chassis_xforms));
    memset((void *)g_impact_wheel_xforms, 0, sizeof(g_impact_wheel_xforms));

    twk_truck_ctx_reset_all();
    damage_recover_reset();
    gear_autoshift_reset();
    crane_winch_reset();
    engine_brake_reset();
    susp_chassis_reset();
    frame_skyhook_reset();
    terrain_flow_reset();
    impact_damp_reset();
    dirt_slope_reset();
    aniso_slip_reset();
    mud_gate_reset();
    camera_cockpit_reset();
    tow_snap_trail_reset();
    steer_limit_reset();
    offroad_prof_reset();
}
