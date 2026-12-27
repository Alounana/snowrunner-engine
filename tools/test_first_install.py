"""Exercise the real offline zip on synthetic Steam directories. Never start the game."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import zipfile

from test_uninstall_preview import exercise_removal
from pack_release import build_mock_release_zip, run_batch, verify_release_zip
from test_runtime_layout import BUILD, ZIG, ROOT, tree

PROBE = r"""
#include <windows.h>
int wmain(int argc, wchar_t **argv) {
    if (argc != 3) return 1;
    // Static import. Exercise the installed proxy before any other explicit Win32 call.
    DWORD ignored = 0;
    if (!GetFileVersionInfoSizeW(argv[1], &ignored)) return 2;
    GetCommandLineW();
    GetModuleHandleW(NULL);
    Sleep(1500);
    HMODULE engine = GetModuleHandleW(L"SR_Engine.asi");
    wchar_t path[32768];
    if (!engine || !GetModuleFileNameW(engine, path, 32768)) return 3;
    return _wcsicmp(path, argv[2]) != 0;
}
"""


MODES = ("Auto", "HostedAsi", "HostedDll", "HostedRoot", "version", "dinput8",
         "hid", "iphlpapi", "NestedDll", "NestedRoot")
MOCK_SAFE_CASES = ("version_gate", "conflicts", "compat_matrix")


def _minimal_pe64(timestamp: int = 0x67000000, import_dll: str | None = None, delay_import: bool = False) -> bytes:
    buf = bytearray(0x600 if import_dll else 0x400)
    buf[0:2] = b"MZ"
    e_lfanew = 0x80
    struct.pack_into("<I", buf, 0x3C, e_lfanew)
    buf[e_lfanew:e_lfanew + 4] = b"PE\x00\x00"
    coff_off = e_lfanew + 4
    struct.pack_into("<HHIIIHH", buf, coff_off, 0x8664, 1, timestamp, 0, 0, 0xF0, 0x0022)
    opt_off = coff_off + 20
    struct.pack_into("<H", buf, opt_off, 0x20B)
    if import_dll:
        struct.pack_into("<I", buf, opt_off + 108, 16)  # NumberOfRvaAndSizes
        sec_off = opt_off + 0xF0
        struct.pack_into("<IIII", buf, sec_off + 8, 0x400, 0x1000, 0x400, 0x200)
        name_bytes = import_dll.encode("ascii") + b"\x00"
        buf[0x300:0x300 + len(name_bytes)] = name_bytes
        if delay_import:
            struct.pack_into("<II", buf, opt_off + 216, 0x1000, 0x40)
            struct.pack_into("<II", buf, 0x200, 1, 0x1100)  # grAttrs=RVA, szName RVA
        else:
            struct.pack_into("<II", buf, opt_off + 120, 0x1000, 0x28)
            struct.pack_into("<I", buf, 0x20C, 0x1100)      # Name RVA
    return bytes(buf)


def check_version_gate(root, pkg, script, batch, expected_hash):
    # 1. Unknown Steam hash with valid PE64: warns with diagnostics, installs, and enforces TOCTOU.
    unknown_bin = root / "未知Steam版本" / "Sources/Bin"
    unknown_bin.mkdir(parents=True)
    exe = unknown_bin / "SnowRunner.exe"
    pe_bytes = _minimal_pe64(0x67001234)
    actual_hash = hashlib.sha256(pe_bytes).hexdigest().upper()
    assert actual_hash != expected_hash
    exe.write_bytes(pe_bytes)
    (unknown_bin / "steam_api64.dll").touch()

    preview = batch([script, "-GameBin", unknown_bin, "-NonInteractive", "-Entry", "Auto", "-DryRun"], cwd=pkg, timeout=45)
    out = (preview.stdout + preview.stderr).decode("utf-8", "replace")
    assert preview.returncode == 0, out
    assert "[WARN]" in out and str(unknown_bin) in out and actual_hash in out and expected_hash in out, out
    token = re.search(r"\[SNAPSHOT\] ([A-F0-9]{64})", out)[1]

    # Mutating SnowRunner.exe between preview and apply must still fail TOCTOU check.
    exe.write_bytes(_minimal_pe64(0x67005678))
    stale = batch([script, "-GameBin", unknown_bin, "-NonInteractive", "-Entry", "Auto", "-ExpectedPlan", token], cwd=pkg, timeout=45)
    assert stale.returncode != 0, "accepted mutated SnowRunner.exe with stale preview token"
    exe.write_bytes(pe_bytes)
    applied = batch([script, "-GameBin", unknown_bin, "-NonInteractive", "-Entry", "Auto", "-ExpectedPlan", token], cwd=pkg, timeout=45)
    assert applied.returncode == 0, (applied.stdout + applied.stderr).decode("utf-8", "replace")
    assert (unknown_bin / "SR_Plugin/Runtime/installed.json").is_file()
    assert (unknown_bin / "SR_Plugin/SR_Engine.asi").is_file()

    # 2. Unknown Steam hash with non-PE64 SnowRunner.exe must block with diagnostics.
    corrupt_bin = root / "损坏Steam主程序" / "Sources/Bin"
    corrupt_bin.mkdir(parents=True)
    bad_bytes = b"NOT_A_VALID_PE_IMAGE"
    bad_hash = hashlib.sha256(bad_bytes).hexdigest().upper()
    (corrupt_bin / "SnowRunner.exe").write_bytes(bad_bytes)
    (corrupt_bin / "steam_api64.dll").touch()
    res = batch([script, "-GameBin", corrupt_bin, "-NonInteractive", "-Entry", "Auto", "-DryRun"], cwd=pkg, timeout=45)
    out = (res.stdout + res.stderr).decode("utf-8", "replace")
    assert res.returncode != 0 and "[BLOCKED]" in out and "PE64" in out and f"检测目录: {corrupt_bin}" in out and f"实际哈希: {bad_hash}" in out and f"期望哈希: {expected_hash}" in out, out

    # 3. Unknown platform (neither steam_api64.dll nor steamapps/common) must block with diagnostics.
    unk_plat_bin = root / "未知平台" / "Sources/Bin"
    unk_plat_bin.mkdir(parents=True)
    (unk_plat_bin / "SnowRunner.exe").write_bytes(pe_bytes)
    res = batch([script, "-GameBin", unk_plat_bin, "-NonInteractive", "-Entry", "Auto", "-DryRun"], cwd=pkg, timeout=45)
    out = (res.stdout + res.stderr).decode("utf-8", "replace")
    assert res.returncode != 0 and "[BLOCKED]" in out and "平台判定: Unknown" in out and f"检测目录: {unk_plat_bin}" in out and f"实际哈希: {actual_hash}" in out and f"期望哈希: {expected_hash}" in out, out

    # 4. Epic platform must remain blocked.
    epic_bin = root / "Epic版本" / "en_us/Sources/Bin"
    epic_bin.mkdir(parents=True)
    (epic_bin / "SnowRunner.exe").write_bytes(pe_bytes)
    (epic_bin / "EOSSDK-Win64-Shipping.dll").touch()
    res = batch([script, "-GameBin", epic_bin, "-NonInteractive", "-Entry", "Auto", "-DryRun"], cwd=pkg, timeout=45)
    out = (res.stdout + res.stderr).decode("utf-8", "replace")
    assert res.returncode != 0 and "[BLOCKED]" in out and "Epic" in out and str(epic_bin) in out, out
    print("steam version gate (unknown PE64 allow+TOCTOU, non-PE64/Unknown/Epic block) PASS", flush=True)


def check_compat_matrix(root, pkg, script, batch, frontend_tests=None, script_env=None):
    # Matrix 1: Moved Steam directory (no steamapps/common, no steam_api64.dll, EOSSDK present) recognized via PE delay import.
    moved_bin = root / "移动Steam目录" / "Sources/Bin"
    moved_bin.mkdir(parents=True)
    moved_pe = _minimal_pe64(0x67002222, import_dll="steam_api64.dll", delay_import=True)
    (moved_bin / "SnowRunner.exe").write_bytes(moved_pe)
    (moved_bin / "EOSSDK-Win64-Shipping.dll").touch()
    prev = batch([script, "-GameBin", moved_bin, "-NonInteractive", "-Entry", "Auto", "-DryRun"], cwd=pkg, timeout=45)
    out = (prev.stdout + prev.stderr).decode("utf-8", "replace")
    assert prev.returncode == 0 and "[WARN]" in out and "导入表" in out, out
    tok = re.search(r"\[SNAPSHOT\] ([A-F0-9]{64})", out)[1]
    ap = batch([script, "-GameBin", moved_bin, "-NonInteractive", "-Entry", "Auto", "-ExpectedPlan", tok], cwd=pkg, timeout=45)
    assert ap.returncode == 0, (ap.stdout + ap.stderr).decode("utf-8", "replace")
    assert (moved_bin / "SR_Plugin/Runtime/installed.json").is_file()

    # Matrix 1b: MS Store / XGP blocked with explicit platform diagnostics.
    ms_bin = root / "微软商店版" / "Sources/Bin"
    ms_bin.mkdir(parents=True)
    (ms_bin / "SnowRunner.exe").write_bytes(_minimal_pe64(0x67002223, import_dll="XGameRuntime.dll"))
    ms_res = batch([script, "-GameBin", ms_bin, "-NonInteractive", "-Entry", "Auto", "-DryRun"], cwd=pkg, timeout=45)
    ms_out = (ms_res.stdout + ms_res.stderr).decode("utf-8", "replace")
    assert ms_res.returncode != 0 and "[BLOCKED]" in ms_out and "Microsoft Store" in ms_out, ms_out

    # Matrix 2a: powrprof-only host: Auto blocks with actionable AutoCoexist hint; AutoCoexist selects version.dll & preserves powrprof.dll.
    pwr_bin = root / "仅PowrProf宿主" / "Sources/Bin"
    pwr_bin.mkdir(parents=True)
    (pwr_bin / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (pwr_bin / "steam_api64.dll").touch()
    pwr_file = pwr_bin / "powrprof.dll"
    pwr_file.write_bytes(b"third-party-powrprof")
    pwr_ino = pwr_file.stat().st_ino
    blk = batch([script, "-GameBin", pwr_bin, "-NonInteractive", "-Entry", "Auto", "-DryRun"], cwd=pkg, timeout=45)
    blk_out = (blk.stdout + blk.stderr).decode("utf-8", "replace")
    assert blk.returncode != 0 and "AutoCoexist" in blk_out and "version" in blk_out, blk_out

    if frontend_tests:
        before_wpf = tree(pwr_bin)
        stem = BUILD / "tmp" / "wpf_powrprof"
        stem.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["dotnet", frontend_tests, "--power-coexist-test", stem, pwr_bin, pkg],
                       check=True, timeout=60)
        assert tree(pwr_bin) == before_wpf
        print("WPF powrprof coexistence dialog and preview PASS", flush=True)

    co_prev = batch([script, "-GameBin", pwr_bin, "-NonInteractive", "-Entry", "AutoCoexist", "-DryRun"], cwd=pkg, timeout=45)
    co_out = (co_prev.stdout + co_prev.stderr).decode("utf-8", "replace")
    assert co_prev.returncode == 0 and "version.dll" in co_out, co_out
    co_tok = re.search(r"\[SNAPSHOT\] ([A-F0-9]{64})", co_out)[1]
    co_ap = batch([script, "-GameBin", pwr_bin, "-NonInteractive", "-Entry", "AutoCoexist", "-ExpectedPlan", co_tok], cwd=pkg, timeout=45)
    assert co_ap.returncode == 0, (co_ap.stdout + co_ap.stderr).decode("utf-8", "replace")
    assert pwr_file.read_bytes() == b"third-party-powrprof" and pwr_file.stat().st_ino == pwr_ino
    rec = json.loads((pwr_bin / "SR_Plugin/Runtime/layout.json").read_bytes())
    assert rec["proxy_entry"] == "version.dll" and rec["manual_proxy"] is True

    # Matrix 2b: Cascade when powrprof + version + dinput8 are occupied -> AutoCoexist selects hid.dll without touching third-party files.
    cas_bin = root / "多槽位级联共存" / "Sources/Bin"
    cas_bin.mkdir(parents=True)
    (cas_bin / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (cas_bin / "steam_api64.dll").touch()
    for name in ("powrprof.dll", "version.dll", "dinput8.dll"):
        (cas_bin / name).write_bytes(f"ext-{name}".encode())
    cas_prev = batch([script, "-GameBin", cas_bin, "-NonInteractive", "-Entry", "AutoCoexist", "-DryRun"], cwd=pkg, timeout=45)
    cas_out = (cas_prev.stdout + cas_prev.stderr).decode("utf-8", "replace")
    assert cas_prev.returncode == 0 and "hid.dll" in cas_out, cas_out
    cas_tok = re.search(r"\[SNAPSHOT\] ([A-F0-9]{64})", cas_out)[1]
    cas_ap = batch([script, "-GameBin", cas_bin, "-NonInteractive", "-Entry", "AutoCoexist", "-ExpectedPlan", cas_tok], cwd=pkg, timeout=45)
    assert cas_ap.returncode == 0, (cas_ap.stdout + cas_ap.stderr).decode("utf-8", "replace")
    assert (cas_bin / "hid.dll").is_file()
    for name in ("powrprof.dll", "version.dll", "dinput8.dll"):
        assert (cas_bin / name).read_bytes() == f"ext-{name}".encode()

    # Matrix 2c: All four own proxy slots occupied -> AutoCoexist blocks cleanly.
    full_bin = root / "全槽位占满" / "Sources/Bin"
    full_bin.mkdir(parents=True)
    (full_bin / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (full_bin / "steam_api64.dll").touch()
    for name in ("version.dll", "hid.dll", "iphlpapi.dll", "dinput8.dll"):
        (full_bin / name).write_bytes(b"ext")
    full_res = batch([script, "-GameBin", full_bin, "-NonInteractive", "-Entry", "AutoCoexist", "-DryRun"], cwd=pkg, timeout=45)
    assert full_res.returncode != 0 and "均已占用" in (full_res.stdout + full_res.stderr).decode("utf-8", "replace")

    # Matrix 2d: Non-standard host folder blocks hosted write but provides AutoCoexist alternative.
    ns_bin = root / "非标准宿主目录" / "Sources/Bin"
    (ns_bin / "modloader").mkdir(parents=True)
    (ns_bin / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (ns_bin / "steam_api64.dll").touch()
    ns_res = batch([script, "-GameBin", ns_bin, "-NonInteractive", "-Entry", "HostedAsi", "-HostFolder", "modloader", "-DryRun"], cwd=pkg, timeout=45)
    ns_out = (ns_res.stdout + ns_res.stderr).decode("utf-8", "replace")
    assert ns_res.returncode != 0 and "AutoCoexist" in ns_out, ns_out

    # Matrix 3a: Legacy test profile marker -> default blocks with guidance; RestoreUser restores personal INIs & archives marker.
    tp_bin = root / "测试配置恢复" / "Sources/Bin"
    tp_dir = tp_bin / "_backups/ini_user_profile"
    tp_dir.mkdir(parents=True)
    (tp_bin / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (tp_bin / "steam_api64.dll").touch()
    personal_240 = b"; personal-240\r\nPhysicsHz=165\r\n"
    personal_hash = hashlib.sha256(personal_240).hexdigest().upper()
    (tp_dir / "240Hz.ini").write_bytes(personal_240)
    marker = {
        "activated_at": "2026-12-25T00:00:00+08:00",
        "game_bin": str(tp_bin),
        "files": [
            {"name": "240Hz.ini", "existed": True, "orig_sha256": personal_hash, "test_sha256": "0" * 64},
            {"name": "SR_Tweaks.ini", "existed": False, "orig_sha256": "", "test_sha256": "0" * 64},
            {"name": "SR_Coop.ini", "existed": False, "orig_sha256": "", "test_sha256": "0" * 64},
        ],
    }
    (tp_dir / "ACTIVE_DEFAULT_PROFILE.json").write_text(json.dumps(marker, ensure_ascii=False), encoding="utf-8")
    tp_blk = batch([script, "-GameBin", tp_bin, "-NonInteractive", "-Entry", "Auto", "-DryRun"], cwd=pkg, timeout=45)
    tp_blk_out = (tp_blk.stdout + tp_blk.stderr).decode("utf-8", "replace")
    assert tp_blk.returncode != 0 and "RecoverTestProfile RestoreUser" in tp_blk_out, tp_blk_out

    before_tp = tree(tp_bin)
    tp_prev = batch([script, "-GameBin", tp_bin, "-NonInteractive", "-Entry", "Auto", "-RecoverTestProfile", "RestoreUser", "-DryRun"], cwd=pkg, timeout=45)
    tp_prev_out = (tp_prev.stdout + tp_prev.stderr).decode("utf-8", "replace")
    assert tp_prev.returncode == 0 and tree(tp_bin) == before_tp, tp_prev_out
    tp_tok = re.search(r"\[SNAPSHOT\] ([A-F0-9]{64})", tp_prev_out)[1]

    # Tampering with backup between preview and apply must fail TOCTOU check.
    (tp_dir / "240Hz.ini").write_bytes(b"tampered")
    tp_stale = batch([script, "-GameBin", tp_bin, "-NonInteractive", "-Entry", "Auto", "-RecoverTestProfile", "RestoreUser", "-ExpectedPlan", tp_tok], cwd=pkg, timeout=45)
    assert tp_stale.returncode != 0
    (tp_dir / "240Hz.ini").write_bytes(personal_240)

    tp_ap = batch([script, "-GameBin", tp_bin, "-NonInteractive", "-Entry", "Auto", "-RecoverTestProfile", "RestoreUser", "-ExpectedPlan", tp_tok], cwd=pkg, timeout=45)
    assert tp_ap.returncode == 0, (tp_ap.stdout + tp_ap.stderr).decode("utf-8", "replace")
    assert (tp_bin / "SR_Plugin/Config/240Hz.ini").read_bytes() == personal_240
    assert not (tp_bin / "_backups").exists()
    archived = list((tp_bin / "SR_Plugin/Backups").glob("recovered-test-profile-*/ACTIVE_DEFAULT_PROFILE.json"))
    assert len(archived) == 1

    # Matrix 3b: Corrupted POWER_TEST backup blocks RestoreUser but allows ArchiveKeepCurrent with preservation.
    pw_bin = root / "损坏Power测试配置" / "Sources/Bin"
    pw_dir = pw_bin / "_backups/ini_user_profile"
    pw_dir.mkdir(parents=True)
    (pw_bin / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (pw_bin / "steam_api64.dll").touch()
    (pw_dir / "240Hz.before_power.ini").write_bytes(b"corrupted-bytes")
    (pw_dir / "ACTIVE_POWER_TEST.json").write_text(
        json.dumps({"game_bin": str(pw_bin), "orig_sha256": "A" * 64, "test_sha256": "B" * 64}),
        encoding="utf-8",
    )
    pw_bad = batch([script, "-GameBin", pw_bin, "-NonInteractive", "-Entry", "Auto", "-RecoverTestProfile", "RestoreUser", "-DryRun"], cwd=pkg, timeout=45)
    assert pw_bad.returncode != 0 and "哈希不匹配" in (pw_bad.stdout + pw_bad.stderr).decode("utf-8", "replace")

    pw_prev = batch([script, "-GameBin", pw_bin, "-NonInteractive", "-Entry", "Auto", "-RecoverTestProfile", "ArchiveKeepCurrent", "-DryRun"], cwd=pkg, timeout=45)
    pw_out = (pw_prev.stdout + pw_prev.stderr).decode("utf-8", "replace")
    assert pw_prev.returncode == 0, pw_out
    pw_tok = re.search(r"\[SNAPSHOT\] ([A-F0-9]{64})", pw_out)[1]
    pw_ap = batch([script, "-GameBin", pw_bin, "-NonInteractive", "-Entry", "Auto", "-RecoverTestProfile", "ArchiveKeepCurrent", "-ExpectedPlan", pw_tok], cwd=pkg, timeout=45)
    assert pw_ap.returncode == 0, (pw_ap.stdout + pw_ap.stderr).decode("utf-8", "replace")
    assert not (pw_bin / "_backups").exists()
    pw_arch = list((pw_bin / "SR_Plugin/Backups").glob("recovered-test-profile-*/240Hz.before_power.ini"))
    assert len(pw_arch) == 1 and pw_arch[0].read_bytes() == b"corrupted-bytes"

    # Matrix 4: Interactive Read-Host flows via repo-root embedded script (clean Enter->VERSION+YES, powrprof Enter->VERSION+YES, test-profile RESTORE->VERSION+YES).
    raw_script = ROOT / "安装升级_Install.bat"
    inter_clean = root / "交互干净回车" / "Sources/Bin"
    inter_clean.mkdir(parents=True)
    (inter_clean / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (inter_clean / "steam_api64.dll").touch()
    ip0 = subprocess.run(["cmd", "/c", str(raw_script), "-GameBin", str(inter_clean)], cwd=pkg, env=script_env,
                         input=b"\r\nYES\r\n", stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    ip0_out = (ip0.stdout + ip0.stderr).decode("utf-8", "replace")
    assert ip0.returncode == 0, ip0_out
    assert (inter_clean / "version.dll").is_file() and (inter_clean / "SR_Plugin/Runtime/installed.json").is_file()

    inter_pwr = root / "交互PowrProf" / "Sources/Bin"
    inter_pwr.mkdir(parents=True)
    (inter_pwr / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (inter_pwr / "steam_api64.dll").touch()
    (inter_pwr / "powrprof.dll").write_bytes(b"third-party-pwr")
    ip1 = subprocess.run(["cmd", "/c", str(raw_script), "-GameBin", str(inter_pwr)], cwd=pkg, env=script_env,
                         input=b"\r\nYES\r\n", stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    ip1_out = (ip1.stdout + ip1.stderr).decode("utf-8", "replace")
    assert ip1.returncode == 0, ip1_out
    assert (inter_pwr / "version.dll").is_file() and (inter_pwr / "powrprof.dll").read_bytes() == b"third-party-pwr"
    assert (inter_pwr / "SR_Plugin/Runtime/installed.json").is_file()

    inter_tp = root / "交互测试配置恢复" / "Sources/Bin"
    inter_tp_dir = inter_tp / "_backups/ini_user_profile"
    inter_tp_dir.mkdir(parents=True)
    (inter_tp / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
    (inter_tp / "steam_api64.dll").touch()
    inter_ini = b"; interactive-user-240\r\nPhysicsHz=180\r\n"
    inter_uh = hashlib.sha256(inter_ini).hexdigest().upper()
    (inter_tp_dir / "240Hz.ini").write_bytes(inter_ini)
    (inter_tp_dir / "ACTIVE_DEFAULT_PROFILE.json").write_text(json.dumps({
        "activated_at": "2026-12-25T00:00:00Z", "game_bin": str(inter_tp),
        "files": [
            {"name": "240Hz.ini", "existed": True, "orig_sha256": inter_uh, "test_sha256": "0" * 64},
            {"name": "SR_Tweaks.ini", "existed": False, "orig_sha256": "", "test_sha256": "0" * 64},
            {"name": "SR_Coop.ini", "existed": False, "orig_sha256": "", "test_sha256": "0" * 64},
        ],
    }), encoding="utf-8")
    ip2 = subprocess.run(["cmd", "/c", str(raw_script), "-GameBin", str(inter_tp)], cwd=pkg, env=script_env,
                         input=b"RESTORE\r\nVERSION\r\nYES\r\n", stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    ip2_out = (ip2.stdout + ip2.stderr).decode("utf-8", "replace")
    assert ip2.returncode == 0, ip2_out
    assert (inter_tp / "SR_Plugin/Config/240Hz.ini").read_bytes() == inter_ini
    assert not (inter_tp / "_backups").exists()
    print("compat matrix (moved Steam PE import, AutoCoexist cascade, test-profile recovery, interactive Read-Host) PASS", flush=True)


def check_coexistence(root, pkg, game, call, frontend_tests):
    b = game("手动共存")
    (b / "powrprof.dll").write_bytes(b"other")
    call(b, "iphlpapi")
    (b / "powrprof.dll").unlink()
    host = b / "dinput8.dll"
    external = b"THIRD_PARTY_DINPUT8_HOST"
    host.write_bytes(external)
    call(b, "Auto", ok=False)
    call(b, "dinput8", ok=False)
    call(b, "hid")
    call(b, "version")
    token = call(b, "iphlpapi")
    host.write_bytes(b"external replacement")
    call(b, "iphlpapi", token, ok=False)
    host.write_bytes((pkg / "proxies/version.dll").read_bytes() + b"changed")
    call(b, "iphlpapi", ok=False)
    host.write_bytes(external)
    host_ini = b"[GlobalSets]\r\nLoadPlugins=1\r\n; personal\r\n"
    (b / "global.ini").write_bytes(host_ini)
    before = tree(b)
    plan = call(b, "iphlpapi")
    if frontend_tests:
        subprocess.run(["dotnet", frontend_tests, "--entry-test", root / "entry", b, pkg, plan],
                       check=True, timeout=60)
        print("WPF manual selection and matching release preview PASS", flush=True)
    else:
        print("SKIP WPF preview (script only)", flush=True)
    assert tree(b) == before
    call(b, "iphlpapi", plan)
    home = b / "SR_Plugin"
    proxy = b / "iphlpapi.dll"
    payload = (pkg / "proxies/iphlpapi.dll").read_bytes()
    assert host.read_bytes() == external and proxy.read_bytes() == payload
    assert (b / "global.ini").read_bytes() == host_ini
    record = json.loads((home / "Runtime/layout.json").read_bytes())
    assert record["manual_proxy"] and record["proxy_entry"] == proxy.name
    assert all(row["rel_dest"] != host.name for row in record["files"])
    assert record["engine_path"] == r"SR_Plugin\SR_Engine.asi"
    engine = home / "SR_Engine.asi"
    assert list(b.rglob("SR_Engine.asi")) == [engine]
    assert engine.read_bytes() == (pkg / "SR_Engine.asi").read_bytes()
    identity = (engine.stat().st_ino, host.stat().st_ino)
    settings = home / "Config/SR_Coop.ini"
    settings.write_bytes(b"; personal manual")
    proxy.unlink()
    call(b, None, call(b, None, action="RepairPrograms"), action="RepairPrograms")
    assert proxy.read_bytes() == payload and settings.read_bytes() == b"; personal manual"
    assert (engine.stat().st_ino, host.stat().st_ino) == identity
    assert host.read_bytes() == external and (b / "global.ini").read_bytes() == host_ini
    for receipt in ("installed.json", "layout.json"):
        (home / "Runtime" / receipt).unlink()
    (home / "SRConfig.exe").unlink()
    call(b, None, call(b, None, action="RepairPrograms"), action="RepairPrograms")
    record = json.loads((home / "Runtime/layout.json").read_bytes())
    assert record["mode"] == "proxy" and record["proxy_entry"] == proxy.name
    assert not next(row for row in record["files"] if row["rel_dest"] == proxy.name)["owned"]
    assert not (b / "SR_Hosted.v2").exists() and (home / "SRConfig.exe").is_file()
    assert host.read_bytes() == external and proxy.read_bytes() == payload
    assert (b / "global.ini").read_bytes() == host_ini
    assert settings.read_bytes() == b"; personal manual"
    print("manual coexistence, repair and unowned route reconstruction PASS", flush=True)


def _translate_to_srconfig_manage(exe: Path, args: list) -> list[str]:
    game_bin = str(args[args.index("-GameBin") + 1])
    layout_action = str(args[args.index("-LayoutAction") + 1]) if "-LayoutAction" in args else None
    dry_run = "-DryRun" in args
    expected = str(args[args.index("-ExpectedPlan") + 1]) if "-ExpectedPlan" in args else None
    if layout_action:
        cmd = [str(exe), "--manage", game_bin, layout_action]
        if layout_action == "RecoverInstall":
            if dry_run:
                cmd.append("-DryRun")
            if expected:
                cmd.extend(["-ExpectedPlan", expected])
        else:
            if expected and not dry_run:
                cmd.append(expected)
        return cmd
    cmd = [str(exe), "--manage", game_bin, "Install"]
    for flag in ("-Entry", "-HostFolder", "-RecoverTestProfile"):
        if flag in args:
            cmd.extend([flag, str(args[args.index(flag) + 1])])
    if dry_run:
        cmd.append("-DryRun")
    if expected:
        cmd.extend(["-ExpectedPlan", expected])
    return cmd


def run(root, archive, frontend_tests=None, cases=None, mock_defaults=None):
    os.environ["DOTNET_BUNDLE_EXTRACT_BASE_DIR"] = str(root / "extract")
    verify_release_zip(archive)
    pkg = root / "offline"
    with zipfile.ZipFile(archive) as z:
        z.extractall(pkg)
    manifest = pkg / "RELEASE_MANIFEST.json"
    data = json.loads(manifest.read_bytes())
    data["steam_exe_sha256"] = hashlib.sha256(b"MZ_MOCK").hexdigest().upper()
    manifest.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
    use_srconfig = mock_defaults is None
    script = (pkg / "SRConfig.exe") if use_srconfig else (ROOT / "安装升级_Install.bat")
    defaults_dir = mock_defaults or (BUILD / "gen")
    script_env = {**os.environ, "SR_PKG_DIR": str(pkg), "SR_DEFAULTS_DIR": str(defaults_dir)}

    selected = set(cases or (*MODES, "coexistence", "conflicts", "version_gate", "compat_matrix"))
    counts = Counter()

    def batch(args, **kwargs):
        if use_srconfig and args[0] == script:
            cmd = [str(a) for a in args] if (len(args) > 1 and args[1] == "--manage") else _translate_to_srconfig_manage(script, args)
            timeout = kwargs.get("timeout", 45)
            result = subprocess.run(cmd, cwd=kwargs.get("cwd", pkg), capture_output=True, timeout=timeout)
        else:
            env = kwargs.pop("env", None) or script_env
            result = run_batch(args, env=env, **kwargs)
        if result.returncode == 0 and "-ExpectedPlan" in args:
            folder = args[args.index("-GameBin") + 1].relative_to(root).parts[0]
            action = args[args.index("-LayoutAction") + 1] if "-LayoutAction" in args else "Install"
            if action == "Install" and counts[folder, action]:
                action = "RepeatInstall"
            counts[folder, action] += 1
            print(f"APPLY {folder} {action} #{counts[folder, action]}", flush=True)
        return result

    def game(case, steam_library=False):
        # A loose steam_api64.dll is an additional shared DLL for removal previews.
        folder = root / case
        if steam_library:
            folder /= "steamapps/common/雪"
        b = folder / "Sources/Bin"
        b.mkdir(parents=True)
        (b / "SnowRunner.exe").write_bytes(b"MZ_MOCK")
        if not steam_library:
            (b / "steam_api64.dll").touch()
        return b

    def call(b, entry, token=None, ok=True, action=None):
        args = [script, "-GameBin", b, "-NonInteractive", "-Entry", entry]
        if action:
            args[-2:] = ["-LayoutAction", action]
        if entry in ("HostedAsi", "NestedDll"):
            args.extend(["-HostFolder", "scripts"])
        if entry == "HostedDll":
            args.extend(["-HostFolder", "mods"])
        args.extend(["-ExpectedPlan", token] if token else ["-DryRun"])
        result = batch(args, cwd=pkg, timeout=45)
        output = result.stdout + result.stderr
        assert (result.returncode == 0) == ok, (args, result.returncode, output.decode("utf-8", "replace"))
        if ok and not token:
            if entry == "iphlpapi":
                assert "[PLAN] 唯一新增入口 iphlpapi.dll".encode() in output
            return re.search(rb"\[SNAPSHOT\] ([A-F0-9]{64})", output)[1].decode()

    if "version_gate" in selected:
        check_version_gate(root, pkg, script, batch, data["steam_exe_sha256"])
    if "compat_matrix" in selected:
        check_compat_matrix(root, pkg, script, batch, frontend_tests, script_env)
    if "coexistence" in selected:
        check_coexistence(root, pkg, game, call, frontend_tests)
        assert counts["手动共存", "Install"] == 1
    for mode in MODES:
        if mode not in selected:
            continue
        b = game("安装" + mode, steam_library=True)
        if mode in ("HostedAsi", "NestedDll"):
            (b / "scripts").mkdir()
        if mode == "HostedDll":
            (b / "mods").mkdir()
            (b / "dinput8.dll").write_bytes(b"existing host")
            (b / "global.ini").write_bytes(b"keep")
        original = tree(b)
        token = call(b, mode)
        assert tree(b) == original
        call(b, mode, token)
        home = b / {"HostedAsi": "scripts", "NestedDll": "scripts", "HostedDll": "mods"}.get(mode, "") / "SR_Plugin"
        record = json.loads((home / "Runtime/layout.json").read_bytes())
        assert record["layout_version"] == 2 and record["state"] == "complete"
        assert not (b / ".SRConfig").exists() and not (b / "_backups").exists()
        existing = mode.startswith(("Hosted", "Nested"))
        assert (b / "SR_Hosted.v2").exists() == existing
        if existing:
            assert record["proxy_entry"] == "" and record["loader_version"] == ""
            directory = home if mode.startswith("Nested") else home.parent
            leaf = "SR_Engine.dll" if mode.endswith("Dll") else "SR_Engine.asi"
            assert record["engine_path"] == str((directory / leaf).relative_to(b))
            assert (directory / leaf).read_bytes() == (pkg / "SR_Engine.asi").read_bytes()
        if mode == "Auto":
            assert record["proxy_entry"] == "version.dll" and not (b / "winmm.dll").exists()
        assert len(list(b.rglob("SR_Engine.*"))) == 1
        assert record["loader_origin"] == ("existing" if existing else "own")
        assert (home / "SRConfig.exe").stat().st_size == data["frontend"]["size"]
        cached = [pkg / "SR_Engine.asi", pkg / "SRConfig.exe"]
        if record["loader_origin"] == "own":
            source = pkg / "proxies" / (mode + ".dll") if mode in ("hid", "iphlpapi") else pkg / "proxies/version.dll"
            cached.append(source)
            entry = record["proxy_entry"]
            assert entry == ("version" if mode == "Auto" else mode) + ".dll"
            assert (b / entry).read_bytes() == source.read_bytes()
            assert [n for n in ("version.dll", "dinput8.dll", "hid.dll", "iphlpapi.dll") if (b / n).exists()] == [entry]
        for source in cached:
            expected = hashlib.sha256(source.read_bytes()).hexdigest().upper()
            with zipfile.ZipFile(home / ".Recovery" / (expected + ".zip")) as archive:
                assert archive.read("sha256").decode("ascii") == expected
                assert archive.read("payload") == source.read_bytes()
        for row in record["files"]:
            assert hashlib.sha256((b / row["rel_dest"]).read_bytes()).hexdigest().upper() == row["sha256"]
        if mode == "HostedDll":
            assert (b / "dinput8.dll").read_bytes() == b"existing host"
            assert (b / "global.ini").read_bytes() == b"keep"
            assert not (b / "winmm.dll").exists()
        if mode == "Auto":
            (root / "probe.c").write_text(PROBE, encoding="ascii")
            subprocess.run([ZIG, "cc", "-municode", "probe.c", "-lversion", "-o", b / "probe.exe"], cwd=root, check=True)
            system_dll = Path(os.environ["SystemRoot"]) / "System32/kernel32.dll"
            for _ in range(2):
                subprocess.run([b / "probe.exe", system_dll, b / record["engine_path"]], cwd=b, check=True, timeout=12)
                assert (home / "Config/SR_Coop.ini").is_file() and (home / "Logs/latest").is_dir()
            for session in ("latest", "prev"):
                assert (home / "Logs" / session / "plugin_conflicts.jsonl").stat().st_size > 0
            assert (home / "Logs/prev").is_dir() and not (b / "SR_Logs").exists()
            assert not list(b.glob("SR_*.ini"))
        if mode != "Auto":
            installed = tree(b)
            call(b, mode, ok=False)
            assert tree(b) == installed
        if mode in ("version", "dinput8"):
            print(mode, "explicit entry PASS", flush=True)
            continue

        settings = home / "Config/SR_Coop.ini"

        def toggle(check_stopped):
            def cycle(action, token=None, ok=True):
                return call(b, None, token, ok, action)

            engine = b / record["engine_path"]
            parked = home / "Runtime/SR_Engine.disabled"
            if mode in ("hid", "iphlpapi", "NestedRoot", "NestedDll"):
                cycle("Withdraw", cycle("Withdraw"))
                check_stopped()
                cycle("Restore", cycle("Restore"))
                assert engine.is_file() and not parked.exists()
                return
            (home / "Runtime/update.pending").write_bytes(b"{}")
            (home / "Backups/keep").write_bytes(b"backup")
            (home / "Logs/keep").write_bytes(b"log")
            cycle("Withdraw", ok=False)
            (home / "Runtime/update.pending").unlink()
            before = tree(b)
            preview = cycle("Withdraw")
            assert tree(b) == before
            if mode == "Auto":
                settings.write_bytes(b"changed")
                assert cycle("Withdraw") == preview
                assert engine.exists() and settings.read_bytes() == b"changed"
                settings.write_bytes(b"; personal\r\n")
                parked.write_bytes(b"occupied")
                cycle("Withdraw", ok=False)
                assert parked.read_bytes() == b"occupied"
                parked.unlink()
            cycle("Withdraw", preview)
            assert not engine.exists() and parked.is_file()
            stopped = tree(b)
            expected = before.copy()
            expected[str(parked.relative_to(b))] = expected.pop(record["engine_path"])
            route, = (home / "Runtime").glob("withdraw-*.txt")
            assert route.read_text(encoding="utf8") == record["engine_path"]
            before[str(route.relative_to(b))] = expected[str(route.relative_to(b))] = stopped[str(route.relative_to(b))]
            assert stopped == expected
            if mode == "Auto":
                probe = [b / "probe.exe", system_dll, engine]
                # Forwarding still works, but no engine is mapped and no new logs appear.
                assert subprocess.run(probe, cwd=b, timeout=12).returncode == 3
            check_stopped()
            restore = cycle("Restore")
            if mode == "HostedRoot":
                layout = home / "Runtime/layout.json"
                raw = layout.read_bytes()
                for bad in (dict(record, engine_path=r"..\SR_Engine.asi"), dict(record, state="pending"),
                            dict(record, files=record["files"] * 2)):
                    layout.write_text(json.dumps(bad), encoding="utf-8")
                    cycle("Restore", ok=False)
                layout.write_bytes(raw)
                pending = home / "Runtime/5.pending"
                pending.touch()
                cycle("Restore", ok=False)
                pending.unlink()
                marker = b / "SR_Hosted.v2"
                temp = marker.rename(b / "marker.saved")
                cycle("Restore", ok=False)
                temp.rename(marker)
            if mode == "HostedDll":
                cycle("Withdraw", ok=False)
                engine.write_bytes(b"occupied")
                cycle("Restore", restore, False)
                assert engine.read_bytes() == b"occupied"
                engine.unlink()
                other = b / "alias.asi"
                other.write_bytes(parked.read_bytes())
                cycle("Restore", ok=False)
                other = other.rename(b / "mods/alias.dll")
                cycle("Restore", ok=False)
                other.unlink()
                saved = parked.rename(parked.with_suffix(".saved"))
                parked.write_bytes(saved.read_bytes())
                cycle("Restore", restore, False)
                parked.unlink()
                saved.rename(parked)
                (b / "dinput8.dll").write_bytes(b"changed host binary")
                cycle("Restore", restore, False)
                (b / "dinput8.dll").write_bytes(b"existing host")
            assert tree(b) == stopped
            if mode == "HostedRoot":
                return  # Exercise uninstall while withdrawn, then restore after recovery.
            cycle("Restore", restore)
            assert tree(b) == before
            if mode == "Auto":
                subprocess.run(probe, cwd=b, check=True, timeout=12)

        # ToggleEngine uses the root ASI slot for every own proxy. NestedRoot
        # combines that slot with the hosted marker and nested route.
        shared_proxy = mode in ("hid", "iphlpapi") and "Auto" in selected
        shared_nested = mode == "NestedRoot" and {"Auto", "NestedDll", "HostedRoot"} <= selected
        if mode == "HostedDll":
            settings.write_bytes(b"; personal\r\n")
            toggle(lambda: None)
        else:
            # Both proxies use the same $proxySources lookup and pending move.
            recover_install = mode in ("Auto", "HostedAsi", "hid") or (
                mode == "iphlpapi" and "hid" not in selected)
            exercise_removal(pkg, script, b, home, mode, toggle, batch,
                             recover_install=recover_install, shared_toggle=shared_proxy or shared_nested,
                             preview_only=shared_nested)
        folder = "安装" + mode
        assert counts[folder, "Install"] == 1
        switches = 0 if shared_proxy or shared_nested else (2 if mode == "Auto" else 1)
        assert counts[folder, "Withdraw"] == counts[folder, "Restore"] == switches
        print(mode, "PASS", flush=True)

    if "conflicts" not in selected:
        return
    refused = game("拒绝入口")
    before = set(refused.iterdir())
    for rejected in ("winmm", "Universal"):
        call(refused, rejected, ok=False)
    assert set(refused.iterdir()) == before
    for rel, content in (("winmm.dll", (pkg / "proxies/version.dll").read_bytes()),
                         ("_backups/last_deploy.json", b"{}"), (".sr-trial.json", b"{}"),
                         ("SR_Engine.asi", (pkg / "SR_Engine.asi").read_bytes()),
                         ("scripts/SR_Probe_C_" + "a"*32 + ".asi", b"pending")):
        b = game("残留-" + Path(rel).name)
        (b / rel).parent.mkdir(exist_ok=True)
        (b / rel).write_bytes(content)
        before = tree(b)
        call(b, "HostedRoot", ok=False)
        assert tree(b) == before

    hazards = ("PowrProf.DLL", "dinput8.dll.Spotter-Backup", "powrprof.ini")
    for name in hazards:
        b = game("入口-" + name)
        f = b / name
        f.write_bytes(b"original")
        before = tree(b)
        call(b, "Auto", ok=False)
        if name.lower() == "powrprof.dll":
            call(b, "HostedRoot", ok=False)
            call(b, "NestedRoot", ok=False)
            assert tree(b) == before
            other = b / "DXGI.dll"
            other.write_bytes(b"other")
            token = call(b, "HostedRoot")
            other.unlink()
            call(b, "HostedRoot", token, ok=False)
            assert tree(b) == before
            other.write_bytes(b"other")
            before = tree(b)
        token = call(b, "HostedRoot")
        assert tree(b) == before
        f.write_bytes(b"modified")
        changed = tree(b)
        call(b, "HostedRoot", token, ok=False)
        assert tree(b) == changed
        # Re-preview each changed file in isolation before combining the successful write.
        call(b, "HostedRoot")
        assert tree(b) == changed

    b = game("入口-组合")
    for name in (*hazards, "DXGI.dll"):
        (b / name).write_bytes(name.encode())
    kept = {path: (path.stat().st_ino, path.read_bytes()) for path in b.iterdir()}
    call(b, "HostedRoot", call(b, "HostedRoot"))
    assert all((path.stat().st_ino, path.read_bytes()) == identity for path, identity in kept.items())
    assert (b / "SR_Engine.asi").read_bytes() == (pkg / "SR_Engine.asi").read_bytes()
    assert not any((b / n).exists() for n in ("version.dll", "dinput8.dll", "winmm.dll"))
    print("isolated host conflicts and combined preservation PASS", flush=True)

    b = game("冲突")
    token = call(b, "Auto")
    for name in ("version.dll", "update/global.ini", "scripts/sub/old.asi", "modloader/modloader.asi",
                 "plugins/old.cxx", "240Hz.ini"):
        f = b / name
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_bytes(b"keep")
        before = tree(b)
        call(b, "Auto", token, ok=False)
        assert tree(b) == before
        f.unlink()
    for name in ("proxies/version.dll", "proxies/hid.dll"):
        f = pkg / name
        raw = f.read_bytes()
        f.write_bytes(raw + b"!")
        call(b, "Auto", ok=False)
        f.write_bytes(raw)
    assert not (b / "SR_Plugin").exists()
    # Fail after external engine publication. Roll back only the files just created.
    fault_script = root / "fault_install.bat"
    raw = (ROOT / "安装升级_Install.bat").read_bytes()
    point = b"$op.live = $true"
    assert raw.count(point) == 1
    fault_script.write_bytes(raw.replace(point, point + b"\r\n                if ($op.rel -like '*.asi') {throw 'TEST'}"))
    b = game("回滚")
    (b / "scripts").mkdir()
    prev = run_batch([fault_script, "-GameBin", b, "-NonInteractive", "-Entry", "HostedAsi", "-HostFolder", "scripts", "-DryRun"],
                     cwd=pkg, env=script_env, timeout=45)
    assert prev.returncode == 0, (prev.stdout + prev.stderr).decode("utf-8", "replace")
    fault_tok = re.search(rb"\[SNAPSHOT\] ([A-F0-9]{64})", prev.stdout)[1].decode()
    fail_run = run_batch([fault_script, "-GameBin", b, "-NonInteractive", "-Entry", "HostedAsi", "-HostFolder", "scripts", "-ExpectedPlan", fault_tok],
                         cwd=pkg, env=script_env, timeout=45)
    assert fail_run.returncode != 0
    assert not any((b / f).exists() for f in ("scripts/SR_Plugin", "scripts/SR_Engine.asi", "SR_Hosted.v2"))
    assert list(b.glob(".sr-new-*/Runtime/layout.json"))
    call(b, None, call(b, None, action="RecoverInstall"), action="RecoverInstall")
    assert (b / "scripts/SR_Plugin/Runtime/installed.json").is_file()
    assert (b / "scripts/SR_Engine.asi").is_file()
    reports = list((b / "scripts/SR_Plugin/Diagnostics").glob("recovery-*.json"))
    assert len(reports) == 1 and json.loads(reports[0].read_bytes())["operation"] == "recovery"
    print("conflicts, tampering, rollback and staged recovery PASS")


if __name__ == "__main__":
    dirs = json.loads((ROOT / "tools/zig_dirs.json").read_text())
    for key in ("global", "local"):
        os.environ["ZIG_" + key.upper() + "_CACHE_DIR"] = str(ROOT / dirs[key + "_cache"])
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, help="path to release zip (omit when using --mock-zip)")
    parser.add_argument("--mock-zip", action="store_true",
                        help="build a lightweight synthetic zip from the live working tree (script-only cases)")
    parser.add_argument("--frontend-tests", type=Path, help="matching SRConfig.Tests.dll for WPF preview")
    parser.add_argument("--case", action="append", choices=(*MODES, "coexistence", "conflicts", "version_gate", "compat_matrix"),
                        help="repeat to combine cases, default runs all")
    args = parser.parse_args()
    if bool(args.archive) == bool(args.mock_zip):
        parser.error("specify either an archive path or --mock-zip (not both)")
    if args.mock_zip:
        if args.frontend_tests:
            parser.error("--mock-zip cannot be combined with --frontend-tests; pass a real release zip")
        if not args.case or not set(args.case) <= set(MOCK_SAFE_CASES):
            parser.error(f"--mock-zip only supports script-only --case values: {', '.join(MOCK_SAFE_CASES)}")
    BUILD.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        tmp_path = Path(tmp)
        archive = args.archive
        mock_defaults = None
        if args.mock_zip:
            archive, mock_repo, _ = build_mock_release_zip(ROOT, tmp_path / "mock_pkg")
            mock_defaults = mock_repo / "build/gen"
        run(tmp_path, archive, args.frontend_tests, args.case, mock_defaults=mock_defaults)
