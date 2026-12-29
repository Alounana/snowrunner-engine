const std = @import("std");

pub fn build(b: *std.Build) void {
    const target = b.resolveTargetQuery(.{
        .cpu_arch = .x86_64,
        .os_tag = .windows,
        .abi = .gnu,
    });
    const optimize: std.builtin.OptimizeMode = .ReleaseFast;
    const build_id = b.option([]const u8, "build-id", "Deterministic source/schema build fingerprint") orelse "dev";
    const build_id_def = b.fmt("-DSR_BUILD_ID_RAW={s}", .{build_id});

    const c_flags = &[_][]const u8{
        "-std=gnu11",
        "-O2",
        "-fno-stack-protector",
        "-Wall",
        "-Wextra",
        build_id_def,
    };
    const asm_flags = &[_][]const u8{
        "-Isrc/hz240",
        "-Isrc/sr_core",
    };

    // 0. Schema codegen (single source of truth -> generated headers + default INIs)
    const gen_hz = b.addSystemCommand(&.{"python"});
    gen_hz.addFileArg(b.path("tools/gen_cfg.py"));
    gen_hz.addFileInput(b.path("schema/i18n/en_headers.json"));
    gen_hz.addFileInput(b.path("tools/config_ui/catalog/en/rules.txt"));
    gen_hz.addArg("--schema");
    gen_hz.addFileArg(b.path("schema/hz240.cfg.json"));
    gen_hz.addArg("--pages");
    gen_hz.addFileArg(b.path("tools/config_ui/catalog/pages.txt"));
    gen_hz.addArg("--out");
    const hz_cfg_h = gen_hz.addOutputFileArg("hz240_cfg_gen.h");
    gen_hz.addArg("--ini-out");
    const hz_def_ini = gen_hz.addOutputFileArg("240Hz.default.ini");
    gen_hz.addArg("--ini-en-out");
    const hz_def_ini_en = gen_hz.addOutputFileArg("240Hz.en.default.ini");

    const twk_schema_slices = &[_][]const u8{
        "schema/tweaks/_meta.json",
        "schema/tweaks/drivetrain.json",
        "schema/tweaks/suspension.json",
        "schema/tweaks/tire_contact.json",
        "schema/tweaks/water_mud.json",
        "schema/tweaks/camera_tow_crane.json",
        "schema/tweaks/damage_qol.json",
    };

    const gen_twk = b.addSystemCommand(&.{"python"});
    gen_twk.addFileArg(b.path("tools/gen_cfg.py"));
    gen_twk.addFileInput(b.path("schema/i18n/en_headers.json"));
    gen_twk.addFileInput(b.path("tools/config_ui/catalog/en/rules.txt"));
    gen_twk.addArg("--schema");
    gen_twk.addDirectoryArg(b.path("schema/tweaks"));
    for (twk_schema_slices) |slice_path| {
        gen_twk.addFileInput(b.path(slice_path));
    }
    gen_twk.addArg("--pages");
    gen_twk.addFileArg(b.path("tools/config_ui/catalog/pages.txt"));
    gen_twk.addArg("--out");
    const twk_cfg_h = gen_twk.addOutputFileArg("tweaks_cfg_gen.h");
    gen_twk.addArg("--ini-out");
    const twk_def_ini = gen_twk.addOutputFileArg("SR_Tweaks.default.ini");
    gen_twk.addArg("--ini-en-out");
    const twk_def_ini_en = gen_twk.addOutputFileArg("SR_Tweaks.en.default.ini");

    const gen_coop = b.addSystemCommand(&.{"python"});
    gen_coop.addFileArg(b.path("tools/gen_cfg.py"));
    gen_coop.addFileInput(b.path("schema/i18n/en_headers.json"));
    gen_coop.addFileInput(b.path("tools/config_ui/catalog/en/rules.txt"));
    gen_coop.addArg("--schema");
    gen_coop.addFileArg(b.path("schema/coop.cfg.json"));
    gen_coop.addArg("--pages");
    gen_coop.addFileArg(b.path("tools/config_ui/catalog/pages.txt"));
    gen_coop.addArg("--out");
    const coop_cfg_h = gen_coop.addOutputFileArg("coop_cfg_gen.h");
    gen_coop.addArg("--ini-out");
    const coop_def_ini = gen_coop.addOutputFileArg("SR_Coop.default.ini");
    gen_coop.addArg("--ini-en-out");
    const coop_def_ini_en = gen_coop.addOutputFileArg("SR_Coop.en.default.ini");

    b.getInstallStep().dependOn(&b.addInstallFile(hz_cfg_h, "gen/hz240_cfg_gen.h").step);
    b.getInstallStep().dependOn(&b.addInstallFile(twk_cfg_h, "gen/tweaks_cfg_gen.h").step);
    b.getInstallStep().dependOn(&b.addInstallFile(coop_cfg_h, "gen/coop_cfg_gen.h").step);
    b.getInstallStep().dependOn(&b.addInstallFile(hz_def_ini, "gen/240Hz.default.ini").step);
    b.getInstallStep().dependOn(&b.addInstallFile(twk_def_ini, "gen/SR_Tweaks.default.ini").step);
    b.getInstallStep().dependOn(&b.addInstallFile(coop_def_ini, "gen/SR_Coop.default.ini").step);
    b.getInstallStep().dependOn(&b.addInstallFile(hz_def_ini_en, "gen/240Hz.en.default.ini").step);
    b.getInstallStep().dependOn(&b.addInstallFile(twk_def_ini_en, "gen/SR_Tweaks.en.default.ini").step);
    b.getInstallStep().dependOn(&b.addInstallFile(coop_def_ini_en, "gen/SR_Coop.en.default.ini").step);

    // 1. 240Hz.asi
    const mod_240 = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = true,
    });
    mod_240.addIncludePath(hz_cfg_h.dirname());
    const hz240 = b.addSharedLibrary(.{
        .name = "240Hz",
        .root_module = mod_240,
    });
    hz240.addCSourceFile(.{
        .file = b.path("src/240hz.c"),
        .flags = c_flags,
    });
    hz240.addCSourceFile(.{
        .file = b.path("src/hz240/caves.S"),
        .flags = asm_flags,
    });
    b.getInstallStep().dependOn(&b.addInstallFile(hz240.getEmittedBin(), "240Hz.asi").step);

    // 2. SR_Tweaks.asi (modular multi-TU C compilation + caves.S)
    const twk_caves_cc = b.addSystemCommand(&.{
        b.graph.zig_exe, "cc", "-target", "x86_64-windows-gnu", "-c",
    });
    twk_caves_cc.addPrefixedDirectoryArg("-I", b.path("src/tweaks"));
    twk_caves_cc.addPrefixedDirectoryArg("-I", b.path("src/sr_core"));
    twk_caves_cc.addFileArg(b.path("src/tweaks/caves.S"));
    twk_caves_cc.addArg("-o");
    const twk_caves_o = twk_caves_cc.addOutputFileArg("twk_caves.o");

    const twk_core_srcs = &[_][]const u8{
        "src/tweaks/state.c",
        "src/tweaks/scanner.c",
        "src/tweaks/emit_txn.c",
        "src/tweaks/hot_reload.c",
        "src/tweaks/features/damage_recover.c",
        "src/tweaks/features/impact_trace.c",
        "src/tweaks/features/curb_diag.c",
        "src/tweaks/features/wheel_damage.c",
        "src/tweaks/features/damage_batch.c",
        "src/tweaks/features/tire_gear_tc.c",
        "src/tweaks/features/gear_autoshift.c",
        "src/tweaks/features/ice_drive.c",
        "src/tweaks/features/saddle_diag.c",
        "src/tweaks/features/saddle_trial.c",
        "src/tweaks/features/shift_observer.c",
        "src/tweaks/features/shift_control.c",
        "src/tweaks/features/crane_winch.c",
        "src/tweaks/features/awd_difflock.c",
        "src/tweaks/features/engine_brake.c",
        "src/tweaks/features/low_range_diag.c",
        "src/tweaks/features/low_governor.c",
        "src/tweaks/features/scout_float.c",
        "src/tweaks/features/susp_core.c",
        "src/tweaks/features/susp_rally.c",
        "src/tweaks/features/frame_skyhook.c",
        "src/tweaks/features/level_assist.c",
        "src/tweaks/features/terrain_raycast.c",
        "src/tweaks/features/terrain_flow.c",
        "src/tweaks/features/air_steer.c",
        "src/tweaks/features/terrain_carry.c",
        "src/tweaks/features/impact_damp.c",
        "src/tweaks/features/dirt_slope.c",
        "src/tweaks/features/aniso_slip.c",
        "src/tweaks/features/tire_grip.c",
        "src/tweaks/features/mud_gate.c",
        "src/tweaks/features/step_orchestrator.c",
        "src/tweaks/features/camera_cockpit.c",
        "src/tweaks/features/tow_snap_trail.c",
        "src/tweaks/features/contact_wheel.c",
        "src/tweaks/features/contact_body.c",
        "src/tweaks/features/steer_limit.c",
        "src/tweaks/features/terrain_contact.c",
        "src/tweaks/features/rut_yield.c",
        "src/tweaks/features/rut_probe.c",
        "src/tweaks/features/soil_probe.c",
        "src/tweaks/features/reflection_probe.c",
        "src/tweaks/features/material_probe.c",
        "src/tweaks/features/ride_response.c",
        "src/tweaks/features/ride_diagnostics.c",
        "src/tweaks/features/ride_frame.c",
        "src/tweaks/features/offroad_prof.c",
        "src/tweaks/features/offroad_drag.c",
        "src/tweaks/features/fluid_ramp.c",
        "src/tweaks/features/water_entry.c",
        "src/tweaks/features/mud_entry.c",
        "src/tweaks/features/offroad_stability.c",
        "src/tweaks/truck_ctx.c",
        "src/tweaks/physics_math.c",
    };

    const mod_tweaks = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = true,
    });
    mod_tweaks.addIncludePath(twk_cfg_h.dirname());
    mod_tweaks.addIncludePath(b.path("src/tweaks"));
    const tweaks_asi = b.addSharedLibrary(.{
        .name = "SR_Tweaks",
        .root_module = mod_tweaks,
    });
    tweaks_asi.addCSourceFile(.{
        .file = b.path("src/sr_tweaks.c"),
        .flags = c_flags,
    });
    for (twk_core_srcs) |src_path| {
        tweaks_asi.addCSourceFile(.{
            .file = b.path(src_path),
            .flags = c_flags,
        });
    }
    tweaks_asi.addObjectFile(twk_caves_o);
    tweaks_asi.linkSystemLibrary("kernel32");
    tweaks_asi.linkSystemLibrary("user32");
    b.getInstallStep().dependOn(&b.addInstallFile(tweaks_asi.getEmittedBin(), "SR_Tweaks.asi").step);

    // 2b. SR_Coop.asi (standalone co-op netcode & remote sync plugin)
    const coop_caves_cc = b.addSystemCommand(&.{
        b.graph.zig_exe, "cc", "-target", "x86_64-windows-gnu", "-c",
    });
    coop_caves_cc.addPrefixedDirectoryArg("-I", b.path("src/coop"));
    coop_caves_cc.addPrefixedDirectoryArg("-I", b.path("src/sr_core"));
    coop_caves_cc.addFileArg(b.path("src/coop/caves.S"));
    coop_caves_cc.addArg("-o");
    const coop_caves_o = coop_caves_cc.addOutputFileArg("coop_caves.o");

    const coop_core_srcs = &[_][]const u8{
        "src/coop/coop_state.c",
        "src/coop/coop_redstone.c",
        "src/coop/coop_ownership.c",
        "src/coop/coop_net_hooks.c",
        "src/coop/coop_sync_hooks.c",
        "src/coop/coop_diag_hooks.c",
        "src/coop/coop_scanner.c",
        "src/coop/coop_emit_txn.c",
        "src/coop/coop_hot_reload.c",
        "src/coop/coop_diag.c",
    };

    const mod_coop = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = true,
    });
    mod_coop.addIncludePath(coop_cfg_h.dirname());
    mod_coop.addIncludePath(b.path("src/coop"));
    const coop_asi = b.addSharedLibrary(.{
        .name = "SR_Coop",
        .root_module = mod_coop,
    });
    coop_asi.addCSourceFile(.{
        .file = b.path("src/sr_coop.c"),
        .flags = c_flags,
    });
    for (coop_core_srcs) |src_path| {
        coop_asi.addCSourceFile(.{
            .file = b.path(src_path),
            .flags = c_flags,
        });
    }
    coop_asi.addObjectFile(coop_caves_o);
    coop_asi.linkSystemLibrary("kernel32");
    coop_asi.linkSystemLibrary("user32");
    b.getInstallStep().dependOn(&b.addInstallFile(coop_asi.getEmittedBin(), "SR_Coop.asi").step);

    // winmm.dll (universal 3-in-1 proxy loader using .def exports)
    const winmm_cmd = b.addSystemCommand(&.{
        b.graph.zig_exe, "cc",
        "-target", "x86_64-windows-gnu",
        "-shared", "-std=gnu11", "-O2", "-s",
        "-fno-stack-protector", "-Wall", "-Wextra",
        "-o",
    });
    const winmm_dll = winmm_cmd.addOutputFileArg("winmm.dll");
    winmm_cmd.addFileArg(b.path("src/universal_proxy.c"));
    winmm_cmd.addFileArg(b.path("src/sr_core/sr_layout.c"));
    winmm_cmd.addFileArg(b.path("src/sr_core/sr_loader_log.c"));
    winmm_cmd.addArg("-lbcrypt");
    winmm_cmd.addFileArg(b.path("src/universal_proxy.def"));
    b.getInstallStep().dependOn(&b.addInstallFile(winmm_dll, "winmm.dll").step);

    // Separate release payloads. Never place these DLLs next to the frontend.
    const candidates_step = b.step("candidates", "Build isolated C2 candidate proxies (hid/iphlpapi)");
    const cand_names = [_][]const u8{ "hid", "iphlpapi" };
    var cand_bins: [cand_names.len]std.Build.LazyPath = undefined;
    const cand_test_step = b.step("test-candidates", "Run isolated candidate proxy forwarding and isolation tests");
    inline for (cand_names, 0..) |cand, ci| {
        const gen_cand = b.addSystemCommand(&.{ "python", "-W", "error" });
        gen_cand.addFileArg(b.path("tools/gen_candidate_exports.py"));
        gen_cand.addArgs(&.{ "--target", cand, "--header-out" });
        const cand_hdr = gen_cand.addOutputFileArg(cand ++ "/candidate_exports.h");
        gen_cand.addArg("--def-out");
        const cand_def = gen_cand.addOutputFileArg(cand ++ "/" ++ cand ++ ".def");

        if (comptime std.mem.eql(u8, cand, "iphlpapi")) {
            const nested = b.addSystemCommand(&.{
                b.graph.zig_exe, "cc", "-target", "x86_64-windows-gnu", "-std=gnu11", "-O2",
                "-Wall", "-Wextra", "-DSR_CANDIDATE_USE_GEN", "-DSR_CANDIDATE_TEST", "-o",
            });
            const nested_exe = nested.addOutputFileArg("candidate_reentry_ut.exe");
            nested.addPrefixedDirectoryArg("-I", b.path("src"));
            nested.addPrefixedDirectoryArg("-I", cand_hdr.dirname());
            nested.addFileArg(b.path("tools/tests/candidate_reentry_ut.c"));
            nested.addFileArg(b.path("src/candidate_proxy.c"));
            nested.addFileArg(b.path("src/sr_core/sr_layout.c"));
            nested.addFileArg(b.path("src/sr_core/sr_loader_log.c"));
            nested.addFileArg(b.path("src/sr_core/sr_process_gate.c"));
            nested.addArg("-lbcrypt");
            const run_nested = b.addSystemCommand(&.{ "python", "-I", "-c", "import subprocess,sys; subprocess.run(sys.argv[1:],check=True,timeout=15)" });
            run_nested.addFileArg(nested_exe);
            run_nested.has_side_effects = true;
            cand_test_step.dependOn(&run_nested.step);
        }

        const inst_hdr = b.addInstallFile(cand_hdr, "gen/candidates/" ++ cand ++ "_exports.h");
        const inst_def = b.addInstallFile(cand_def, "gen/candidates/" ++ cand ++ ".def");
        candidates_step.dependOn(&inst_hdr.step);
        candidates_step.dependOn(&inst_def.step);
        b.getInstallStep().dependOn(&inst_hdr.step);
        b.getInstallStep().dependOn(&inst_def.step);

        const cand_cmd = b.addSystemCommand(&.{
            b.graph.zig_exe, "cc",
            "-target", "x86_64-windows-gnu",
            "-shared", "-std=gnu11", "-O2", "-s",
            "-fno-stack-protector", "-Wall", "-Wextra",
            "-DSR_CANDIDATE_USE_GEN",
            "-o",
        });
        const cand_dll = cand_cmd.addOutputFileArg(cand ++ ".dll");
        cand_cmd.addPrefixedDirectoryArg("-I", b.path("src"));
        cand_cmd.addPrefixedDirectoryArg("-I", cand_hdr.dirname());
        cand_cmd.addFileArg(b.path("src/candidate_proxy.c"));
        cand_cmd.addFileArg(b.path("src/sr_core/sr_layout.c"));
        cand_cmd.addFileArg(b.path("src/sr_core/sr_loader_log.c"));
        cand_cmd.addFileArg(b.path("src/sr_core/sr_process_gate.c"));
        cand_cmd.addArg("-lbcrypt");
        cand_cmd.addFileArg(cand_def);
        cand_bins[ci] = cand_dll;

        const inst_cand = b.addInstallFile(cand_dll, "candidates/" ++ cand ++ ".dll");
        candidates_step.dependOn(&inst_cand.step);
        b.getInstallStep().dependOn(&inst_cand.step);
    }

    // SR_Engine.asi (unified microkernel combining 240Hz + SR_Tweaks + SR_Coop)
    const mod_engine = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = true,
    });
    mod_engine.addIncludePath(hz_cfg_h.dirname());
    mod_engine.addIncludePath(twk_cfg_h.dirname());
    mod_engine.addIncludePath(coop_cfg_h.dirname());
    mod_engine.addIncludePath(b.path("src/tweaks"));
    mod_engine.addIncludePath(b.path("src/coop"));
    mod_engine.addIncludePath(b.path("src/engine"));
    const engine_asi = b.addSharedLibrary(.{
        .name = "SR_Engine",
        .root_module = mod_engine,
    });
    const contract = b.addSystemCommand(&.{ "python", "-X", "utf8" });
    contract.addFileArg(b.path("tools/export_config_ui.py"));
    contract.addArgs(&.{ "--engine", build_id });
    contract.addFileInput(b.path("tools/gen_cfg.py"));
    contract.addFileInput(b.path("tools/config_ui_rules.py"));
    contract.addFileInput(b.path("schema/hz240.cfg.json"));
    contract.addFileInput(b.path("schema/coop.cfg.json"));
    for (twk_schema_slices) |slice_path| contract.addFileInput(b.path(slice_path));
    for ([_][]const u8{ "pages.txt", "choices.txt", "rules.txt" }) |name| {
        contract.addFileInput(b.path(b.pathJoin(&.{ "tools/config_ui/catalog", name })));
    }
    engine_asi.addCSourceFile(.{
        .file = contract.addOutputFileArg("sr_contract.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/sr_engine_main.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/sr_engine.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/sr_log.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/sr_history.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/sr_conflicts.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/sr_ipc.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/sr_blackbox.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/mod_hz240.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/mod_tweaks.c"),
        .flags = c_flags,
    });
    engine_asi.addCSourceFile(.{
        .file = b.path("src/engine/mod_coop.c"),
        .flags = c_flags,
    });
    for (coop_core_srcs) |src_path| {
        engine_asi.addCSourceFile(.{
            .file = b.path(src_path),
            .flags = c_flags,
        });
    }
    for (twk_core_srcs) |src_path| {
        engine_asi.addCSourceFile(.{
            .file = b.path(src_path),
            .flags = c_flags,
        });
    }
    engine_asi.addCSourceFile(.{
        .file = b.path("src/hz240/caves.S"),
        .flags = asm_flags,
    });
    engine_asi.addObjectFile(twk_caves_o);
    engine_asi.addObjectFile(coop_caves_o);
    engine_asi.linkSystemLibrary("kernel32");
    engine_asi.linkSystemLibrary("bcrypt");
    engine_asi.addCSourceFile(.{
        .file = b.path("src/sr_core/sr_layout.c"),
        .flags = c_flags,
    });
    engine_asi.linkSystemLibrary("user32");
    b.getInstallStep().dependOn(&b.addInstallFile(engine_asi.getEmittedBin(), "SR_Engine.asi").step);

    // ------------------------------------------------------------------
    // Offline test suite: zig build test
    // ------------------------------------------------------------------
    const test_step = b.step("test", "Build and run offline scan & unit tests");
    const api_step = b.step("test-system-api", "Run isolated Windows API baselines and legacy export checks");
    inline for (.{ "hid", "iphlpapi", "legacy" }) |name| {
        const probe = b.addSystemCommand(&.{ "python", "-I", "-W", "error" });
        probe.addFileArg(b.path("tools/tests/system_api_ut.py"));
        probe.addArg(name);
        if (comptime std.mem.eql(u8, name, "legacy")) {
            probe.addFileArg(winmm_dll);
            test_step.dependOn(&probe.step);
        }
        probe.has_side_effects = true;
        b.step("test-api-" ++ name, "Run " ++ name ++ " interface checks").dependOn(&probe.step);
        api_step.dependOn(&probe.step);
    }

    // Native x64 test harness for candidate proxy concurrency, LastError & process gate checks
    const mod_cand_harness = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = false,
    });
    mod_cand_harness.addIncludePath(b.path("src"));
    const cand_harness = b.addExecutable(.{
        .name = "candidate_proxy_harness",
        .root_module = mod_cand_harness,
    });
    cand_harness.addCSourceFile(.{
        .file = b.path("tools/tests/candidate_proxy_harness.c"),
        .flags = c_flags,
    });
    cand_harness.addCSourceFile(.{
        .file = b.path("src/sr_core/sr_process_gate.c"),
        .flags = c_flags,
    });
    cand_harness.linkSystemLibrary("kernel32");
    cand_harness.linkSystemLibrary("shell32");
    const inst_cand_harness = b.addInstallFile(cand_harness.getEmittedBin(), "candidate_proxy_harness.exe");

    inline for (cand_names, 0..) |cand, ci| {
        const run_cand_ut = b.addSystemCommand(&.{ "python", "-I", "-W", "error" });
        run_cand_ut.addFileArg(b.path("tools/tests/candidate_proxy_ut.py"));
        run_cand_ut.addArg(cand);
        run_cand_ut.addArg("--dll");
        run_cand_ut.addFileArg(cand_bins[ci]);
        run_cand_ut.addArg("--harness");
        run_cand_ut.addFileArg(cand_harness.getEmittedBin());
        run_cand_ut.addArg("--engine");
        run_cand_ut.addFileArg(engine_asi.getEmittedBin());
        run_cand_ut.has_side_effects = true;
        run_cand_ut.step.dependOn(&inst_cand_harness.step);
        b.step("test-candidate-" ++ cand, "Run isolated C2 candidate tests for " ++ cand).dependOn(&run_cand_ut.step);
        cand_test_step.dependOn(&run_cand_ut.step);
    }
    test_step.dependOn(cand_test_step);

    // Test 0: test_sr_core.exe (sr_core unit suite: batch>128, LDE, W^X, Txn)
    const mod_tcore = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = false,
    });
    const tcore = b.addExecutable(.{
        .name = "test_sr_core",
        .root_module = mod_tcore,
    });
    tcore.addCSourceFile(.{
        .file = b.path("tools/test_sr_core.c"),
        .flags = c_flags,
    });
    const inst_tcore = b.addInstallFile(tcore.getEmittedBin(), "test_sr_core.exe");
    const run_tcore = b.addRunArtifact(tcore);
    run_tcore.setCwd(b.path("."));
    run_tcore.has_side_effects = true;
    run_tcore.step.dependOn(&inst_tcore.step);

    // Test 1: scan_test.exe (240Hz)
    const mod_t240 = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = false,
    });
    mod_t240.addIncludePath(hz_cfg_h.dirname());
    const t240 = b.addExecutable(.{
        .name = "scan_test",
        .root_module = mod_t240,
    });
    t240.addCSourceFile(.{
        .file = b.path("tools/scan_test.c"),
        .flags = c_flags,
    });
    t240.addCSourceFile(.{
        .file = b.path("src/hz240/caves.S"),
        .flags = asm_flags,
    });
    const inst_t240 = b.addInstallFile(t240.getEmittedBin(), "scan_test.exe");
    const run_t240 = b.addRunArtifact(t240);
    run_t240.setCwd(b.path("."));
    run_t240.has_side_effects = true;
    run_t240.step.dependOn(&inst_t240.step);
    run_t240.step.dependOn(&run_tcore.step);

    // Test 2: scan_test_tweaks.exe (SR_Tweaks modular build)
    const mod_tt = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = false,
    });
    mod_tt.addCMacro("TWK_TEST_WHEEL_DIG", "1");
    mod_tt.addCMacro("SR_OFFLINE_EXPERIMENTS", "1");
    mod_tt.addIncludePath(twk_cfg_h.dirname());
    mod_tt.addIncludePath(b.path("src/tweaks"));
    const tt = b.addExecutable(.{
        .name = "scan_test_tweaks",
        .root_module = mod_tt,
    });
    tt.addCSourceFile(.{
        .file = b.path("tools/scan_test_tweaks.c"),
        .flags = c_flags,
    });
    for (twk_core_srcs) |src_path| {
        tt.addCSourceFile(.{
            .file = b.path(src_path),
            .flags = c_flags,
        });
    }
    tt.addObjectFile(twk_caves_o);
    tt.linkSystemLibrary("kernel32");
    tt.linkSystemLibrary("user32");
    const inst_tt = b.addInstallFile(tt.getEmittedBin(), "scan_test_tweaks.exe");
    const run_tt = b.addRunArtifact(tt);
    run_tt.setCwd(b.path("."));
    run_tt.has_side_effects = true;
    run_tt.step.dependOn(&inst_tt.step);
    run_tt.step.dependOn(&run_t240.step);

    // Test 2b: scan_test_coop.exe (SR_Coop)
    const mod_tcoop = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = false,
    });
    mod_tcoop.addIncludePath(coop_cfg_h.dirname());
    mod_tcoop.addIncludePath(b.path("src/coop"));
    const tcoop = b.addExecutable(.{
        .name = "scan_test_coop",
        .root_module = mod_tcoop,
    });
    tcoop.addCSourceFile(.{
        .file = b.path("tools/scan_test_coop.c"),
        .flags = c_flags,
    });
    tcoop.addCSourceFile(.{
        .file = b.path("tools/tests/coop_diag_ut.c"),
        .flags = c_flags,
    });
    tcoop.addCSourceFile(.{
        .file = b.path("tools/tests/coop_phase3_ut.c"),
        .flags = c_flags,
    });
    for (coop_core_srcs) |src_path| {
        tcoop.addCSourceFile(.{
            .file = b.path(src_path),
            .flags = c_flags,
        });
    }
    tcoop.addObjectFile(coop_caves_o);
    tcoop.linkSystemLibrary("kernel32");
    tcoop.linkSystemLibrary("user32");
    const inst_tcoop = b.addInstallFile(tcoop.getEmittedBin(), "scan_test_coop.exe");
    const run_tcoop = b.addRunArtifact(tcoop);
    run_tcoop.setCwd(b.path("."));
    run_tcoop.has_side_effects = true;
    run_tcoop.step.dependOn(&inst_tcoop.step);
    run_tcoop.step.dependOn(&run_tt.step);

    // Test: physics_ut.exe (offline multi-Hz pure physics + TruckContext lifecycle)
    const mod_put = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = false,
    });
    const put = b.addExecutable(.{
        .name = "physics_ut",
        .root_module = mod_put,
    });
    put.addCSourceFile(.{
        .file = b.path("tools/physics_ut.c"),
        .flags = c_flags,
    });
    put.addCSourceFile(.{
        .file = b.path("src/tweaks/physics_math.c"),
        .flags = c_flags,
    });
    put.addCSourceFile(.{
        .file = b.path("src/tweaks/truck_ctx.c"),
        .flags = c_flags,
    });
    put.addCSourceFile(.{
        .file = b.path("src/tweaks/features/air_steer.c"),
        .flags = c_flags,
    });
    put.linkSystemLibrary("kernel32");
    const inst_put = b.addInstallFile(put.getEmittedBin(), "physics_ut.exe");
    const run_put = b.addRunArtifact(put);
    run_put.setCwd(b.path("."));
    run_put.has_side_effects = true;
    run_put.step.dependOn(&inst_put.step);
    run_put.step.dependOn(&run_tcoop.step);

    // Test: test_engine.exe (SR_Engine lifecycle + 3-plugin zero-overlap audit)
    const engine_test_flags = &[_][]const u8{
        "-std=gnu11",
        "-O2",
        "-fno-stack-protector",
        "-Wall",
        "-Wextra",
        "-DSR_ENGINE_TEST_HOOKS",
        build_id_def,
    };
    const mod_teng = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .strip = false,
    });
    mod_teng.addIncludePath(hz_cfg_h.dirname());
    mod_teng.addIncludePath(twk_cfg_h.dirname());
    mod_teng.addIncludePath(coop_cfg_h.dirname());
    mod_teng.addIncludePath(b.path("src/tweaks"));
    mod_teng.addIncludePath(b.path("src/coop"));
    mod_teng.addIncludePath(b.path("src/engine"));
    const teng = b.addExecutable(.{
        .name = "test_engine",
        .root_module = mod_teng,
    });
    teng.addCSourceFile(.{
        .file = b.path("tools/test_engine.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/sr_engine.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/sr_log.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/sr_history.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/sr_conflicts.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/sr_ipc.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/sr_blackbox.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/mod_hz240.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/mod_tweaks.c"),
        .flags = engine_test_flags,
    });
    teng.addCSourceFile(.{
        .file = b.path("src/engine/mod_coop.c"),
        .flags = engine_test_flags,
    });
    for (coop_core_srcs) |src_path| {
        teng.addCSourceFile(.{
            .file = b.path(src_path),
            .flags = engine_test_flags,
        });
    }
    for (twk_core_srcs) |src_path| {
        teng.addCSourceFile(.{
            .file = b.path(src_path),
            .flags = engine_test_flags,
        });
    }
    teng.addCSourceFile(.{
        .file = b.path("src/hz240/caves.S"),
        .flags = asm_flags,
    });
    teng.addObjectFile(twk_caves_o);
    teng.addObjectFile(coop_caves_o);
    teng.linkSystemLibrary("kernel32");
    teng.linkSystemLibrary("bcrypt");
    teng.addCSourceFile(.{
        .file = b.path("src/sr_core/sr_layout.c"),
        .flags = engine_test_flags,
    });
    teng.linkSystemLibrary("user32");
    teng.linkSystemLibrary("shell32");
    teng.addCSourceFile(.{
        .file = b.path("src/sr_core/sr_loader_log.c"),
        .flags = engine_test_flags,
    });
    const inst_teng = b.addInstallFile(teng.getEmittedBin(), "test_engine.exe");
    const run_teng = b.addRunArtifact(teng);
    run_teng.addArg("--layout-image");
    run_teng.addFileArg(engine_asi.getEmittedBin());
    run_teng.setCwd(b.path("."));
    run_teng.has_side_effects = true;
    run_teng.step.dependOn(&inst_teng.step);
    run_teng.step.dependOn(&run_put.step);

    test_step.dependOn(&run_teng.step);
}
