"""Removal checks on the live fixture supplied by test_first_install.py."""
import json
import os
import re
import subprocess

from test_runtime_layout import tree


def exercise_removal(pkg, script, b, home, entry, toggle, batch, *,
                     recover_install, shared_toggle, preview_only):
    root = pkg.parent
    manifest = pkg / "RELEASE_MANIFEST.json"
    base = [script, "-GameBin", b, "-NonInteractive"]

    def call(args, ok=True):
        r = batch(args, cwd=pkg) if args[0] == script else subprocess.run(args, cwd=pkg, capture_output=True, timeout=45)
        assert (r.returncode == 0) == ok, (args, (r.stdout + r.stderr).decode("utf8", "replace"))
        return r.stdout

    def token(out):
        return re.search(rb"\[SNAPSHOT\] ([A-F0-9]{64})", out)[1].decode()

    def cycle(*options):
        plan = token(call([*base, *options, "-DryRun"]))
        call([*base, *options, "-ExpectedPlan", plan])

    def state():
        return tree(b), {p: (p.stat().st_ino, p.stat().st_mtime_ns) for p in b.rglob("*")}

    def preview(expect=None, paired=False, moves=3):
        prior = state()
        out = call([pkg / "SRConfig.exe", "--manage", b, "PreviewUninstall"], expect is not None)
        if expect:
            assert expect in out and out.count(b"[WOULD-MOVE]") == moves, out.decode()
        if paired:
            report = call([*base, "-LayoutAction", "PreviewUninstall", "-DryRun"], expect is not None)
            if expect:
                assert token(report) == token(out)
        assert prior == state()
        return out

    layout = home / "Runtime/layout.json"
    record = json.loads(layout.read_bytes())
    engine = b / record["engine_path"]
    park = home / "Runtime/SR_Engine.disabled"
    expected = b"[CONFIRM]" if entry in ("Auto", "Universal", "hid", "iphlpapi") else b"[EXISTING]"
    if recover_install:
        # Recreate an interruption between directory publish and final activation.
        (home / "Runtime/installed.json").rename(home / "Runtime/install.pending")
        last = record["files"][-1]["rel_dest"]
        (b / last).rename(home / "Runtime" / f'{len(record["files"])-1}.pending')
        call([*base, "-LayoutAction", "Status"])
        cycle("-LayoutAction", "RecoverInstall")
        assert (b / last).is_file() and (home / "Runtime/installed.json").is_file()
    settings = home / "Config/SR_Coop.ini"
    personal = b"; personal\r\n"
    settings.write_bytes(personal)
    if entry == "Auto":
        # Repeat installation must route to the same update plan, preserving personal data.
        before = state()
        repeat = token(call([*base, "-Entry", "Auto", "-DryRun"]))
        assert repeat == token(call([*base, "-LayoutAction", "Update", "-DryRun"]))
        assert state() == before
        call([*base, "-Entry", "Auto", "-ExpectedPlan", repeat])
        assert settings.read_bytes() == personal
        (home / "SRConfig.exe").unlink()
        cycle("-LayoutAction", "RepairPrograms")
        assert (home / "SRConfig.exe").read_bytes() == (pkg / "SRConfig.exe").read_bytes()
    alternative = entry in ("hid", "iphlpapi")
    if alternative:
        proxy = b / (entry + ".dll")
        original = (pkg / "candidates" / proxy.name).read_bytes()
        assert proxy.read_bytes() == original
        proxy.unlink()
        cycle("-LayoutAction", "RepairPrograms")
        assert proxy.read_bytes() == original
        proxy.unlink()
        cycle("-LayoutAction", "Update")
        assert proxy.read_bytes() == original
    assert settings.read_bytes() == personal
    active = preview(expected, True)
    assert b"active" in active and (b"[WOULD-MOVE] " + record["engine_path"].encode()) in active

    def check_stopped():
        assert b"withdrawn" in preview(expected, True)

    if shared_toggle:
        # CheckRoute and slot selection still run on this specific installation.
        before = state()
        report = call([*base, "-LayoutAction", "Withdraw", "-DryRun"])
        assert str(engine).encode() in report and str(park).encode() in report, report
        assert state() == before
        if preview_only:
            # NestedDll executes the active nested hosted removal/replay.
            assert (b / "SR_Hosted.v2").is_file() and settings.read_bytes() == personal
            return
    else:
        toggle(check_stopped)
    assert settings.read_bytes() == personal
    if entry == "Auto":
        neighbor = b / "neighbor.asi"
        neighbor.write_bytes(b"fixture")
        call([*base, "-LayoutAction", "UninstallEntry", "-DryRun"], False)
    cycle("-LayoutAction", "UninstallEntry" if entry == "Universal" or alternative else "Uninstall")
    if alternative:
        assert not proxy.exists()
    assert not engine.exists() and (home / "Runtime/removed.json").is_file()
    assert settings.read_bytes() == personal
    if entry == "Universal":
        assert not (b / "dinput8.dll").exists()
    if entry == "Auto":
        assert neighbor.read_bytes() == b"fixture"
        neighbor.unlink()
        vault = next(b.parent.glob(".SR-Recovery-*"))
        # Interrupted reverse replay. A replacement must survive and block completion.
        (vault / "2.disabled").rename(home / "README.txt")
        engine.write_bytes(b"changed")
        call([*base, "-LayoutAction", "RecoverUninstall", "-DryRun"], False)
        assert engine.read_bytes() == b"changed"
        engine.unlink()
    prior_reports = {p: p.read_bytes() for p in (home / "Diagnostics").glob("recovery-*.json")}
    assert len(prior_reports) == int(recover_install)
    cycle("-LayoutAction", "RecoverUninstall")
    if alternative:
        assert proxy.read_bytes() == original
    assert all(p.read_bytes() == data for p, data in prior_reports.items())
    reports = set((home / "Diagnostics").glob("recovery-*.json")).difference(prior_reports)
    assert len(reports) == 1, reports
    restored = json.loads(reports.pop().read_bytes())
    assert restored["operation"] == "recovery" and "卸载恢复" in restored["detail"]
    if entry == "HostedRoot":
        assert park.is_file() and not engine.exists()
        cycle("-LayoutAction", "Restore")
    assert engine.is_file() and not (home / "Runtime/removed.json").exists()
    assert settings.read_bytes() == personal
    if entry == "Auto":
        call([*base, "-LayoutAction", "PreviewUninstall"], False)
        for name in ("neighbor.asi", "winmm.dll", "dinput8.dll.spotter-backup", "global.ini",
                     "scripts/child/tool.cxx", "update/overrides/data.txt"):
            path = b / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"fixture")
            before = preview(b"[SHARED]", paired=name == "neighbor.asi")
            path.write_bytes(b"changed")
            assert token(before) != token(preview(b"[SHARED]"))
            path.unlink()
        for path in (engine, b / "version.dll", home / "SRConfig.exe"):
            other = path.with_name(path.name + ".other")
            path.rename(other)
            path.write_bytes(other.read_bytes())
            assert other.stat().st_ino != path.stat().st_ino
            shared = preview(b"[SHARED]")
            assert str(other.relative_to(b)).encode() in shared
            outside = root / "original"
            other.rename(outside)
            preview(b"[CONFIRM]")
            outside.rename(other)
            path.unlink()
            other.rename(path)
            os.link(path, other)
            preview()
            other.unlink()
        for path in (park, b / "scripts/child/renamed.dll", home / "Runtime/x.pending"):
            path.write_bytes(engine.read_bytes())
            preview()
            path.unlink()
        raw = layout.read_bytes()
        for key, val in (("state", "pending"), ("engine_path", r"..\other.asi")):
            layout.write_text(json.dumps({**record, key: val}))
            preview()
        record["files"][0]["rel_dest"] = r"..\unknown"
        layout.write_text(json.dumps(record))
        preview(paired=True)
        layout.write_bytes(raw)
        engine.rename(b / "missing.bin")
        preview(b"[CONFIRM]", moves=2)
        (b / "missing.bin").rename(engine)
        (home / "README.txt").write_bytes(b"mine")
        (home / "SRConfig.exe").unlink()
        (b / "SnowRunner.exe").write_bytes(b"game update")
        manifest.rename(pkg / "manifest.saved")
        before = state()
        token(call([*base, "-LayoutAction", "RecoverUpdate", "-DryRun"]))
        call([*base, "-LayoutAction", "Update", "-DryRun"], False)
        call([pkg / "SRConfig.exe", "--manage", b, "PreviewUninstall", "0"*64], False)
        assert state() == before
        preview(b"[CONFIRM]", True, moves=1)
        cycle("-LayoutAction", "Uninstall")
        assert (home / "README.txt").read_bytes() == b"mine"
        (pkg / "manifest.saved").rename(manifest)
        cycle("-LayoutAction", "Update")
        assert engine.is_file() and not (home / "Runtime/removed.json").exists()
        assert settings.read_bytes() == personal
        assert (home / "README.txt").read_bytes() == b"mine"
        for record_name in ("installed.json", "layout.json"):
            (home / "Runtime" / record_name).unlink()
        cycle("-LayoutAction", "Withdraw")
        assert park.is_file() and not engine.exists()
        cycle("-LayoutAction", "Restore")
        assert engine.is_file() and not park.exists()
    if entry in ("HostedAsi", "Universal"):
        # Old v2 paired the outer engine with a root-level data directory.
        if entry == "Universal":
            engine.rename(b / "plugins/SR_Engine.asi")
        raw = layout.read_text(encoding="utf8")
        prefix = str(home.relative_to(b).parent)
        raw = raw.replace(prefix + r"\\SR_Plugin\\SR_Engine.asi", r"plugins\\SR_Engine.asi")
        raw = raw.replace(prefix + r"\\SR_Plugin\\", "SR_Plugin\\\\")
        layout.write_text(raw, encoding="utf8")
        home.rename(b / "SR_Plugin")
        preview(None, True)


if __name__ == "__main__":
    raise SystemExit("Run python tools/test_first_install.py <release.zip> for the combined lifecycle.")
