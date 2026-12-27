"""Read-only project checks. Run check_env.cmd or python -B tools/check_env.py."""
from __future__ import annotations

import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

if __package__:
    from . import tool_temp
    from .zig_env import zig_environment
else:
    import tool_temp
    from zig_env import zig_environment

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
RE = Path(r"D:\RE-Tools")
WIN_PS = "powershell.exe"
PS_ARGS = ["-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass"]


def run(*args, env=None):
    if env is None:
        env = tool_temp.child_env()
    result = subprocess.run(args, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            encoding="utf-8", errors="replace", timeout=25)
    if result.returncode:
        raise RuntimeError(result.stdout.strip()[:320] or f"{args[0]} exited {result.returncode}")
    return result.stdout.strip()


def pwsh_environment():
    """Preserve the real module search order of pwsh -> Python -> Windows PowerShell."""
    env = os.environ.copy()
    if pwsh := shutil.which("pwsh"):
        env["PSMODULEPATH"] = run(pwsh, "-NoProfile", "-NonInteractive", "-Command",
                                  "[Console]::OutputEncoding=[Text.Encoding]::UTF8; [Console]::Write($env:PSModulePath)")
    return env


def probe_powershell(exe, env=None):
    data = b"SnowRunner compatibility test\n"
    with tool_temp.scratch(prefix="sr module test ") as temp:
        scratch = Path(temp)
        (scratch / "probe.txt").write_bytes(data)
        result = run(exe, *PS_ARGS, "-File", TOOLS / "tests/powershell_compat.ps1", "-Scratch", scratch,
                     env=tool_temp.child_env(scratch, base=env))
        version, _, digest = result.rpartition("\n")[2].partition(" ")
        if digest.upper() != hashlib.sha256(data).hexdigest().upper():
            raise ValueError("PowerShell and Python hash mismatch")
        with zipfile.ZipFile(scratch / "probe.zip") as archive:
            if "probe.txt" not in archive.namelist() or archive.read("probe.txt") != data:
                raise ValueError("Archive failed independent readback")
    return version + "  SHA-256 / ZIP / 6 commands OK"


def require_file(path):
    if not path.is_file() or not path.stat().st_size:
        raise FileNotFoundError(str(path))
    return str(path)


def version(name, fallback=None, expected=None):
    exe = require_file(fallback) if name == "zig" else (shutil.which(name) or fallback)
    if not exe:
        raise FileNotFoundError(f"{name} missing from PATH")
    if name == "zig":
        info = run(exe, "version", env=zig_environment(create=False))
    else:
        info = run(exe, "--version")
    if not info or (expected and info != expected):
        raise ValueError(f"expected {expected or 'version'}, got {info!r}")
    return " ".join(info.splitlines()[:2]).split(" (https:")[0][:100]


def check_python():
    for source in TOOLS.rglob("*.py"):
        compile(source.read_bytes(), str(source), "exec")
    return f"{sys.version.split()[0]}  {sys.executable}"


def check_duckdb():
    from log_lab import find_duckdb_exe
    path = find_duckdb_exe()
    if not path or os.getenv("SR_LOG_LAB_NO_DUCKDB") == "1":
        raise RuntimeError("Check SR_DUCKDB_EXE and SR_LOG_LAB_NO_DUCKDB")
    result = run(path, ":memory:", "-list", "-noheader", "-c", "SELECT version(), 1 + 2;")
    if not result.endswith("|3"):
        raise ValueError(result)
    return result.split("|")[0] + "  SQL OK"


def check_perfetto():
    from log_lab import _write_perfetto_json
    from perfetto_probe import check_timeline, find_processor

    processor = find_processor()
    if not processor:
        raise FileNotFoundError("Set SR_PERFETTO_EXE to trace_processor_shell.exe")
    return check_timeline(_write_perfetto_json, processor)


def check_hook():
    hook = Path(run("git", "rev-parse", "--git-path", "hooks/pre-commit"))
    if not hook.is_absolute():
        hook = ROOT / hook
    if hook.read_bytes().replace(b"\r\n", b"\n") != (TOOLS / "git_hooks/pre-commit").read_bytes().replace(b"\r\n", b"\n"):
        raise ValueError("Hook differs from tools/git_hooks/pre-commit")
    return str(hook)


def check_image():
    from check_game_update import parse_pe_metadata
    path = ROOT / "dist/SnowRunner_pristine.exe"
    meta = parse_pe_metadata(path)
    if meta["machine"] != "0x8664" or not meta["text_section"]:
        raise ValueError(f"Unexpected baseline image: {path}")
    return str(path)


def check_outputs():
    from check_game_update import TEST_SUITES
    generated = ["build/pristine_reconstructed.exe", "build/patched_sim.exe",
                 "build/physics_ut.exe", "build/test_sr_core.exe", *(file for _, file in TEST_SUITES)]
    for entry in generated:
        require_file(ROOT / entry)
    return "Test binaries and fixtures present"


def check_steam():
    from game_bin import resolve_game_bin
    return str(resolve_game_bin())


def check_viewer(pattern):
    for path in RE.glob(pattern):
        if path.is_file() and path.stat().st_size:
            return str(path)
    raise FileNotFoundError(str(RE / pattern))


def main():
    counts = {"OK": 0, "WARN": 0, "FAIL": 0}

    def check(label, fn, *args, optional=False):
        try:
            message = fn(*args)
            status = "OK"
        except (OSError, RuntimeError, ValueError, SyntaxError, ImportError, subprocess.SubprocessError,
                zipfile.BadZipFile, AssertionError, KeyError) as exc:
            status = "WARN" if optional else "FAIL"
            message = str(exc) or f"{label} validation failed"
        counts[status] += 1
        print(f"[{status}] {label}  {message}", flush=True)
        return status == "OK"

    print("=== SnowRunner / Development ===")
    check("Python", check_python)
    check("Git", version, "git")
    check("Zig", version, "zig", ROOT / "build/zig/zig-x86_64-windows-0.14.1/zig.exe", "0.14.1")
    for name in ("clang-format", "clang-tidy", "llvm-objdump"):
        check(name, version, name, RE / "LLVM/bin" / (name + ".exe"))
    check("Cppcheck", version, "cppcheck", RE / "Cppcheck/cppcheck.exe")
    check("Baseline", check_image)
    check("Windows PowerShell", probe_powershell, WIN_PS)
    if check("PowerShell 7", probe_powershell, "pwsh", optional=True):
        check("pwsh -> Python -> Windows PowerShell", lambda: probe_powershell(WIN_PS, pwsh_environment()))
    print("=== SnowRunner / Workflow and optional viewers ===")
    check("Offline outputs", check_outputs, optional=True)
    check("Git pre-commit", check_hook, optional=True)
    check("Steam Bin", check_steam, optional=True)
    check("DuckDB", check_duckdb, optional=True)
    check("Perfetto", check_perfetto, optional=True)
    for name, path in (
        ("IDA", "ida/ida.exe"),
        ("Ghidra", "ghidra_*/ghidra_*/ghidraRun.bat"),
        ("Cheat Engine", "Cheat Engine */Cheat Engine */Cheat Engine.exe"),
        ("x64dbg", "*/release/x64/x64dbg.exe"),
        ("ReClass", "ReClass.NET/x64/ReClass.NET.exe"),
        ("PlotJuggler", "PlotJuggler4/bin/PlotJuggler4.exe"),
        ("VisiData", "VisiData/venv/Scripts/vd.exe"),
        ("klogg", "klogg/klogg.exe"),
        ("LogExpert", "LogExpert*/LogExpert.exe"),
    ):
        check(name + " (file)", check_viewer, path, optional=True)
    print("  ".join(f"{key}={value}" for key, value in counts.items()))
    return int(counts["FAIL"] > 0)


if __name__ == "__main__":
    sys.exit(main())
