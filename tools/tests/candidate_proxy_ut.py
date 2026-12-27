#!/usr/bin/env python3
"""Isolated offline regression suite for C2 candidate proxies (hid/iphlpapi).

Never touches any game directory or starts a game. Each candidate runs in isolated
temporary directories and fresh child processes.
"""

from __future__ import annotations

import argparse
import os
import shutil
import stat
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOLS_DIR = ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import gen_candidate_exports  # noqa: E402
import tool_temp  # noqa: E402


def audit_built_exports(target: str, candidate_dll: Path) -> None:
    sys_dll = gen_candidate_exports.resolve_system_dll(target)
    sys_info = gen_candidate_exports.read_export_table(sys_dll, dll_name=f"{target}.dll")
    built_info = gen_candidate_exports.read_export_table(candidate_dll, dll_name=f"{target}.dll")

    if built_info.base != sys_info.base:
        raise AssertionError(f"{target}: base mismatch built={built_info.base} vs sys={sys_info.base}")

    sys_named = {(s.ordinal, s.name) for s in sys_info.slots if s.name is not None}
    built_named = {(s.ordinal, s.name) for s in built_info.slots if s.name is not None}
    if built_named != sys_named:
        missing = sorted(sys_named - built_named)[:5]
        extra = sorted(built_named - sys_named)[:5]
        raise AssertionError(f"{target}: named export mismatch missing={missing} extra={extra}")

    sys_ord_only = {s.ordinal for s in sys_info.slots if s.name is None}
    built_ord_only = {s.ordinal for s in built_info.slots if s.name is None}
    if built_ord_only != sys_ord_only:
        raise AssertionError(
            f"{target}: NONAME ordinal mismatch built={sorted(built_ord_only)} vs sys={sorted(sys_ord_only)}"
        )

    if any(s.rva == 0 for s in built_info.slots):
        raise AssertionError(f"{target}: zero RVA found in built export table")
    if set(sys_info.alias_groups.values()) != set(built_info.alias_groups.values()):
        raise AssertionError(f"{target}: shared export addresses differ from System32")

    print(
        f"[{target}] export audit PASS: base={built_info.base}, named={len(built_named)}, "
        f"ord_only={len(built_ord_only)}, sys_forwarders="
        f"{sum(1 for s in sys_info.slots if s.flags & gen_candidate_exports.FLAG_FORWARDER)}"
    )


def run_harness(exe: Path, args: list[str], cwd: Path) -> None:
    cp = subprocess.run(
        [str(exe), *args],
        cwd=str(cwd),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
        check=False,
    )
    if cp.stdout:
        print(cp.stdout.rstrip())
    if cp.returncode != 0:
        if cp.stderr:
            print(cp.stderr.rstrip(), file=sys.stderr)
        raise AssertionError(f"Harness failed (rc={cp.returncode}): {exe.name} {' '.join(args)}")


def assert_tree_untouched(directory: Path, expected_names: set[str], label: str) -> None:
    actual = {p.name for p in directory.iterdir()} if directory.is_dir() else set()
    if actual != expected_names:
        raise AssertionError(f"{label}: unexpected filesystem mutation: expected={expected_names}, actual={actual}")


def make_readonly_tree(path: Path, readonly: bool) -> None:
    mode = stat.S_IREAD if readonly else (stat.S_IREAD | stat.S_IWRITE)
    for root, dirs, files in os.walk(path):
        for fn in files:
            os.chmod(Path(root) / fn, mode)
        for dn in dirs:
            os.chmod(Path(root) / dn, mode)
    os.chmod(path, mode)


def run_candidate_suite(target: str, dll_path: Path, harness_path: Path, engine_path: Path) -> None:
    audit_built_exports(target, dll_path)

    with tool_temp.scratch(prefix=f"sr_cand_{target}_") as tmp_dir:
        tmp = Path(tmp_dir)
        # 1. Process gate unit matrix (using real pristine sample if present).
        pristine = ROOT / "build" / "pristine_reconstructed.exe"
        gate_args = ["--test-process-gate"]
        if pristine.is_file():
            gate_args.append(str(pristine))
        run_harness(harness_path, gate_args, cwd=tmp)

        # 2. Isolated staging dir with valid SR_Plugin/SR_Engine.asi + empty Runtime.
        stage = tmp / "stage"
        plugin_dir = stage / "SR_Plugin"
        runtime_dir = plugin_dir / "Runtime"
        runtime_dir.mkdir(parents=True)
        cand_copy = stage / f"{target}.dll"
        shutil.copy2(dll_path, cand_copy)
        shutil.copy2(engine_path, plugin_dir / "SR_Engine.asi")

        # 2a. Helper process (crash_reporter.exe): concurrent calls, reload, zero writes, no engine.
        helper_exe = stage / "crash_reporter.exe"
        shutil.copy2(harness_path, helper_exe)
        run_harness(helper_exe, ["--exercise", target, str(cand_copy), "--rounds", "2"], cwd=stage)
        assert_tree_untouched(runtime_dir, set(), f"{target}/crash_reporter Runtime")
        assert_tree_untouched(plugin_dir, {"SR_Engine.asi", "Runtime"}, f"{target}/crash_reporter SR_Plugin")

        # 2b. Renamed non-game binary masquerading as SnowRunner.exe: must still isolate cleanly.
        spoof_exe = stage / "SnowRunner.exe"
        shutil.copy2(harness_path, spoof_exe)
        run_harness(spoof_exe, ["--exercise", target, str(cand_copy), "--rounds", "1"], cwd=stage)
        assert_tree_untouched(runtime_dir, set(), f"{target}/renamed-host Runtime")
        assert_tree_untouched(plugin_dir, {"SR_Engine.asi", "Runtime"}, f"{target}/renamed-host SR_Plugin")

        # 3. Faulted layout isolation (disabled, pending, hosted marker, missing engine, read-only dir).
        for marker_rel in (
            "SR_Plugin/Runtime/SR_Engine.disabled",
            "SR_Plugin/Runtime/update.pending",
            "SR_Hosted.v2",
        ):
            marker = stage / marker_rel
            marker.write_bytes(b"")
            run_harness(helper_exe, ["--exercise", target, str(cand_copy), "--rounds", "1"], cwd=stage)
            marker.unlink()

        (plugin_dir / "SR_Engine.asi").unlink()
        try:
            make_readonly_tree(plugin_dir, True)
            run_harness(helper_exe, ["--exercise", target, str(cand_copy), "--rounds", "1"], cwd=stage)
        finally:
            make_readonly_tree(plugin_dir, False)

    print(f"[{target}] candidate isolation & forwarding suite PASS")


def main() -> int:
    parser = argparse.ArgumentParser(description="Isolated C2 candidate proxy test suite")
    parser.add_argument("target", choices=sorted(gen_candidate_exports.CANDIDATE_DLLS))
    parser.add_argument("--dll", type=Path, required=True)
    parser.add_argument("--harness", type=Path, required=True)
    parser.add_argument("--engine", type=Path, required=True)
    args = parser.parse_args()
    run_candidate_suite(args.target, args.dll, args.harness, args.engine)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
