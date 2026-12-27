"""Launch the built proxy/engine in isolated child processes, never the game."""
import hashlib
import os
import json
from pathlib import Path
from deploy_guard import inspect_layout
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
ZIG = BUILD / "zig/zig-x86_64-windows-0.14.1/zig.exe"
ENGINE = BUILD / "SR_Engine.asi"
INIS = ("240Hz.ini", "SR_Tweaks.ini", "SR_Coop.ini")
HOST = r"""
#include <windows.h>
#include "sr_layout.h"
int wmain(int argc, wchar_t **argv) {
    if (argc == 4) {
        SrLayout paths;
        if (!sr_layout_resolve(argv[2], *argv[3] ? argv[3] : NULL, &paths)) return 1;
        if (!wcscmp(argv[1], L"evidence")) {
            WCHAR proof[MAX_PATH + 79];
            if (!sr_layout_leaf(proof, MAX_PATH + 79, paths.backups,
                L"proof-0000000000000000000000000000000000000000000000000000000000000000.bin") ||
                GetFileAttributesW(proof) == INVALID_FILE_ATTRIBUTES) return 3;
            sr_launch_attempt(&paths);
        }
        return 0;
    }
    WIN32_FILE_ATTRIBUTE_DATA old, fresh;
    BOOL existed = argc > 2 && GetFileAttributesExW(argv[2], GetFileExInfoStandard, &old);
    if (argc < 2 || !LoadLibraryW(argv[1])) return 2;
    if (argc > 2) {
        for (int i = 0; i < 400; ++i) {
            int j = 2;
            for (; j < argc && GetFileAttributesW(argv[j]) != INVALID_FILE_ATTRIBUTES; ++j) {}
            if (j == argc && GetFileAttributesExW(argv[2], GetFileExInfoStandard, &fresh) &&
                (!existed || CompareFileTime(&old.ftLastWriteTime, &fresh.ftLastWriteTime)) &&
                (GetModuleHandleW(L"SR_Engine.asi") || GetModuleHandleW(L"SR_Engine.dll"))) break;
            if (i == 399) return 4;
            Sleep(20);
        }
    } else Sleep(750);
    return GetModuleHandleW(L"SR_Engine.asi") || GetModuleHandleW(L"SR_Engine.dll") || GetModuleHandleW(L"custom.dll") ? 0 : 1;
}
"""


def tree(folder):
    return {str(f.relative_to(folder)): hashlib.sha256(f.read_bytes()).digest() if f.is_file() else None
            for f in folder.rglob("*")}


def exercise(root, mode):
    bin_dir = root / ("隔离-" + mode)
    bin_dir.mkdir()
    home = (bin_dir / "mods" if mode in ("nested", "outer") else bin_dir) / "SR_Plugin"
    root_host = mode == "root"
    hosted = root_host or mode in ("hosted", "nested", "outer")
    dedicated = mode != "legacy"
    exe = bin_dir / "probe.exe"
    shutil.copyfile(root / "probe.exe", exe)
    engine = bin_dir / ENGINE.name if root_host else (bin_dir / "mods/宿主/SR_Engine.dll" if hosted else
              (home if dedicated else bin_dir) / ENGINE.name)
    if mode in ("nested", "outer"):
        engine = (home if mode == "nested" else home.parent) / "SR_Engine.dll"
    engine.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(ENGINE, engine)
    entry = engine if hosted else bin_dir / "winmm.dll"
    if not hosted:
        shutil.copyfile(BUILD / "winmm.dll", entry)
    config = home / "Config" if dedicated else bin_dir
    logs = home / "Logs" if dedicated else bin_dir / "SR_Logs"
    runtime = home / "Runtime" if dedicated else bin_dir
    marker = bin_dir / "SR_Hosted.v2"
    if dedicated:
        for d in ("Config", "Logs", "Runtime", "Backups", "Diagnostics", "Feedback"):
            (home / d).mkdir(parents=True)
        if hosted:
            marker.touch()
        record = runtime / "layout.json"
        data = dict(layout_version=2, state="complete", game_bin=str(bin_dir), mode="hosted" if hosted else mode,
                    loader_origin="existing" if hosted else "own", proxy_entry="" if hosted else "winmm.dll",
                    loader_version="", engine_path=str(engine.relative_to(bin_dir)), engine_sha256=hashlib.sha256(engine.read_bytes()).hexdigest())
        record.write_text(json.dumps(data), encoding="utf-8")
        shutil.copyfile(record, runtime / "installed.json")
        (bin_dir / "SR_Defaults.v2").write_bytes(b"SR666V2:S")
        (bin_dir / "SR_GuestSix.once").touch()
        (bin_dir / "240Hz.ini").write_bytes(b"old")
        shutil.copyfile(engine, home / "Backups/ignored.asi")
    else:
        (bin_dir / "_backups").mkdir()
        (bin_dir / "_backups/last_deploy.json").write_bytes(b'{"layout_version":1,"files":[{"ok":true}]}')

    def run(ok):
        before = tree(bin_dir)
        required = [logs / "latest/plugin_conflicts.jsonl", *(config / name for name in INIS)] if ok else []
        result = subprocess.run([exe, entry, *required], cwd=bin_dir, timeout=12)
        assert result.returncode == (0 if ok or hosted else 1), (
            mode, result.returncode, ok, [str(p) for p in required if not p.exists()], list(tree(bin_dir)))
        if not ok:
            assert tree(bin_dir) == before, (mode, "unexpected writes")
            return
        assert (logs / "latest").is_dir() and all((config / name).is_file() for name in INIS), mode
        if dedicated:
            assert not (bin_dir / "SR_Logs").exists()
            assert (bin_dir / "240Hz.ini").read_bytes() == b"old"
            assert not any((bin_dir / name).exists() for name in INIS[1:])
            assert (bin_dir / "SR_GuestSix.once").exists()

    if not dedicated or mode == "hosted":
        run(False)
        print(mode, "refused PASS")
        return
    if dedicated:
        dotted = str(bin_dir.parent) + "\\.\\" + bin_dir.name
        for image in ([str(engine)] if hosted else ["", str(engine)]):
            subprocess.run([exe, "resolve", dotted, image], cwd=bin_dir, check=True, timeout=10)
        if hosted:
            assert subprocess.run([exe, "resolve", dotted, ""], cwd=bin_dir, timeout=10).returncode == 1
    duplicate = bin_dir / "scripts/SR_Engine.dll"
    duplicate.parent.mkdir()
    shutil.copyfile(engine, duplicate)
    run(False)
    duplicate.unlink()
    renamed = bin_dir / "copy.dll"
    shutil.copyfile(engine, renamed)
    run(False)
    renamed.unlink()
    for folder in ("plugins/custom", "scripts/custom", "update/custom", "modloader", "OptiScaler/plugins"):
        extra = bin_dir / folder / "other.asi"
        extra.parent.mkdir(parents=True, exist_ok=True)
        extra.write_bytes(engine.read_bytes() + b"local build")
        run(False)
        extra.unlink()
        extra.parent.rmdir()
    if dedicated:
        sibling = runtime / "installed.json"
        original = record.read_bytes()
        for single, other in ((record, sibling), (sibling, record)):
            other.unlink()
            run(True)
            assert not other.exists()
            for bad in (b"", original[:-1], b"{}", b"unknown"):
                other.write_bytes(bad)
                run(False)
                assert other.read_bytes() == bad and single.read_bytes() == original
            other.write_bytes(original)
        for change in (dict(layout_version=3), dict(state="pending")):
            record.write_text(json.dumps(dict(data, **change)), encoding="utf-8")
            run(False)
        record.write_text(json.dumps(data)[:-1] + ', "mode":"proxy"}', encoding="utf-8")
        run(False)
        record.write_text(json.dumps(dict(data, game_bin="elsewhere", engine_sha256="0" * 64)), encoding="utf-8")
        run(True)
        record.unlink()
        run(True)
        (runtime / "installed.json").unlink()
        for name in INIS:
            (config / name).unlink()
        hardlink = config / "240Hz.ini"
        os.link(bin_dir / "240Hz.ini", hardlink)
        run(True)
        assert hardlink.read_bytes() == b"old"
        hardlink.unlink()
        shutil.rmtree(config)
        run(True)
        if hosted:
            marker.unlink()
            run(True)
            marker.touch()
            extra = bin_dir / "scripts/SR_Plugin"
            extra.mkdir()
            run(False)
            extra.rmdir()
    run(True)
    run(True)
    assert (logs / "prev").is_dir()
    if dedicated:
        for name in INIS:
            (config / name).unlink()
        (runtime / "SR_Defaults.v2").write_bytes(b"SR666V2:S")
        assert subprocess.run([exe, entry], cwd=bin_dir, timeout=10).returncode == 0
        assert not any(config.iterdir())
    print(mode, "PASS")


def shared_cases(base, ui):
    """One matrix for the native resolver, editor and Python. No DLL is loaded."""
    for i, rel in enumerate(("SR_Engine.asi", "SR_Plugin/SR_Engine.asi",
                             "plugins/SR_Engine.dll", "mods/SR_Plugin/SR_Engine.asi")):
        root = base / str(i)
        engine = root / rel
        engine.parent.mkdir(parents=True)
        shutil.copyfile(ENGINE, engine)
        home = engine.parent if engine.parent.name == "SR_Plugin" else engine.parent / "SR_Plugin"

        def check(allowed):
            before = tree(root)
            try:
                resolved = inspect_layout(root)
            except ValueError:
                resolved = None
            assert resolved == ((home, engine) if allowed else None)
            assert (subprocess.run([ui, "--layout-test", root, home, engine], check=False).returncode == 0) == allowed
            assert before == tree(root)
            assert (subprocess.run([base / "probe.exe", "resolve", root, engine]).returncode == 0) == allowed
            if not allowed:
                assert before == tree(root)

        check(True)
        check(True)
        # The editor must still be able to resume the rescue switch.
        switch = home / "Runtime/SR_Switch.v2"
        switch.touch()
        before = tree(root)
        assert subprocess.run([base / "probe.exe", "resolve", root, engine]).returncode != 0
        assert before == tree(root)
        switch.unlink()
        for path in (home / "Runtime/install.pending", home / "Runtime/update.pending",
                     home / "Runtime/removal.pending",
                     home / "Runtime/SR_Engine.disabled", home / "Runtime/removed.json", root / "SR_Engine.dll"):
            path.touch()
            check(False)
            path.unlink()
        for n in INIS:
            (home / "Config" / n).write_bytes(b"Enabled=0")
            check(True)
            assert (home / "Config" / n).read_bytes() == b"Enabled=0"


def hosted_positions(base, ui):
    """Shared editor and native cases. Proxy authorization remains native-only."""
    folders = ("plugins/中文 [1] & Mods", "scripts/BackupTruck", "modloader",
               "OptiScaler/plugins", "update", "update/中文 [1] & Mods")
    for i, folder in enumerate(folders):
        for suffix in (".asi", ".dll"):
            root = base / f"host-{i}{suffix}"
            parent = root / folder
            parent.mkdir(parents=True)
            engine = parent / ("SR_Engine" + suffix)
            renamed = parent / ("other" + suffix)
            shutil.copyfile(ENGINE, renamed)

            home = root / "SR_Plugin"

            def resolve(image, allowed):
                before = tree(root)
                if image:
                    try:
                        resolved = inspect_layout(root)
                    except ValueError:
                        resolved = None
                    assert resolved == ((home, image) if allowed else None), (image, resolved)
                    preview = subprocess.run([ui, "--layout-test", root, home, image], timeout=10)
                    assert preview.returncode == (0 if allowed else 1), (image, preview.returncode)
                    assert tree(root) == before
                result = subprocess.run([base / "probe.exe", "resolve", root, image], timeout=10)
                assert result.returncode == (0 if allowed else 1), (parent, image)
                if not allowed:
                    assert tree(root) == before

            resolve(renamed, False)
            renamed.rename(engine)
            resolve("", False)
            resolve(engine, True)
            assert (root / "SR_Plugin/Config").is_dir()
            assert not (parent / "SR_Plugin").exists()
            resolve(engine, True)
            personal = home / "Config/SR_Coop.ini"
            personal.write_bytes(b"personal")
            target = root / "mods/SR_Plugin"
            target.parent.mkdir()
            home.rename(target)
            home = target
            resolve(engine, True)
            assert (home / "Config/SR_Coop.ini").read_bytes() == b"personal"
            for item in (home / "Runtime/SR_Engine.disabled", home / "Runtime/install.pending",
                         parent / "SR_Plugin/Runtime/SR_Defaults.v2", root / "SR_Engine.dll"):
                item.parent.mkdir(parents=True, exist_ok=True)
                item.touch()
                resolve(engine, False)
                item.unlink()
            if folder.startswith("update"):
                pending = root / "update/SR_Engine.dll.new"
                pending.touch()
                resolve(engine, False)
                pending.unlink()
            resolve(engine, True)
            shutil.copyfile(engine, renamed)
            resolve(engine, False)
            # A second link outside the inventory must not hide a renamed declaration.
            link = base / f"link-{i}{suffix}"
            os.link(renamed, link)
            resolve(engine, False)
            link.unlink()
    print("single hosted engine positions PASS")


def boundary_cases(base, ui):
    """Only resolve paths. The guard must fit before any directories are created."""
    stale = base / "old" / "SR_Plugin"
    stale.mkdir(parents=True)
    (stale / "personal").write_bytes(b"keep")
    old = tree(stale.parent)
    for limit in (259, 260):
        prefix = base / "库 [A] & (1)!"
        suffix = Path("plugins/SR_Plugin/Runtime/SR_Engine.disabled")
        pad = limit - len(str(prefix / "X" / suffix).encode("utf-16-le")) // 2 + 1
        assert pad > 0
        root = prefix / ("路" * pad)
        home = root / "plugins/SR_Plugin"
        home.mkdir(parents=True)
        engine = home / ENGINE.name
        shutil.copyfile(ENGINE, engine)
        before = tree(root)
        probe = [base / "probe.exe", "resolve", root, engine]
        assert (subprocess.run(probe).returncode == 0) == (limit == 259)
        if limit == 260:
            assert subprocess.run([ui, "--layout-test", root, home, engine]).returncode == 1
            assert before == tree(root)
            continue
        (home / "Backups").mkdir()
        (home / "Backups" / ("proof-" + "0" * 64 + ".bin")).write_bytes(b"local")
        subprocess.run([base / "probe.exe", "evidence", root, engine], check=True)
        assert len(list((home / "Runtime").glob("launch-*.attempt"))) == 1
        record = dict(layout_version=2, state="complete", game_bin=str(stale.parent),
                      mode="hosted", loader_origin="existing", proxy_entry="", loader_version="",
                      engine_path=str(engine.relative_to(root)), engine_sha256="")
        (home / "Runtime/installed.json").write_text(json.dumps(record), encoding="utf-8")
        before = tree(root)
        assert inspect_layout(root) == (home, engine)
        subprocess.run([ui, "--layout-test", root, home, engine], check=True)
        assert before == tree(root)
        subprocess.run(probe, check=True)
        other = home / ("long" * 12 + ".dll")
        other.write_bytes(b"unrelated")
        subprocess.run(probe, check=True)
        shutil.copyfile(engine, other)
        assert subprocess.run(probe).returncode != 0
        assert tree(stale.parent) == old
    print("path boundary and moved directory PASS")


if __name__ == "__main__":
    dirs = json.loads((ROOT / "tools/zig_dirs.json").read_text())
    for var, name in (("ZIG_GLOBAL_CACHE_DIR", "global_cache"), ("ZIG_LOCAL_CACHE_DIR", "local_cache")):
        os.environ[var] = str(ROOT / dirs[name])
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        base = Path(tmp)
        (base / "probe.c").write_text(HOST, encoding="ascii")
        subprocess.run([ZIG, "cc", "-municode", "probe.c", "-I", ROOT / "src/sr_core",
                        ROOT / "src/sr_core/sr_layout.c", "-lbcrypt", "-o", "probe.exe"], cwd=base, check=True)
        ui = ROOT / "tools/config_ui/App/bin/Tests/Release/net9.0-windows/SRConfig.Tests.exe"
        boundary_cases(base, ui)
        shared_cases(base, ui)
        hosted_positions(base, ui)
        for kind in ("legacy", "proxy", "hosted", "root", "nested", "outer"):
            exercise(base, kind)
