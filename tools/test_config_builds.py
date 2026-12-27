"""Exercise the production report against a registered offline editor fixture."""
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path

from config_ui_builds import ROOT, identity
from gen_cfg import generate_header, resolve_ini_jobs


def run(app, tests, temp):
    folder = temp / "登记 副本"
    folder.mkdir()
    report = temp / "差异.json"
    command = ["dotnet", app, "--capabilities", folder, report]
    source = ROOT / "build/SR_Engine.asi"
    subprocess.run(["dotnet", tests, "--config-fixture", folder, source], check=True)
    home = folder / "SR_Plugin"
    config = home / "Config"
    binary = home / source.name

    def snapshot():
        return {p: p.read_bytes() if p.is_file() else None for p in folder.rglob("*")}

    def inspect(state):
        before = snapshot()
        status = subprocess.run(command).returncode
        assert before == snapshot()
        if state == "Rejected":
            assert status == 1 and not report.exists()
            return
        assert status == 0
        data = json.loads(report.read_bytes())
        report.unlink()
        assert data["EngineState"] == state
        if state in ("Withdrawn", "Unknown"):
            assert data["Build"] is None
            assert data.get("VersionNotice")
            assert not data["ReadOnly"]
        else:
            assert not data["ReadOnly"] and data["Build"] == identity(ROOT)["Build"]
        if state != "Withdrawn" and binary.exists():
            assert data["Sha256"] == hashlib.sha256(binary.read_bytes()).hexdigest().upper()
        return {name: f["Keys"] for name, f in data["Files"].items()}

    current = {name: generate_header(schema)[1] for schema, name in resolve_ini_jobs(ROOT, None, ".")}
    for name, raw in current.items():
        (config / name).write_bytes(raw)
    result = inspect("Current")
    assert result.keys() == current.keys()
    for name, raw in current.items():
        keys = {s.split("=")[0].strip() for s in raw.decode("utf-8-sig").splitlines()
                if "=" in s and not s.startswith((";", "#"))}
        assert result[name].keys() == keys
        assert all(row["Support"] == "Supported" and row["Occurrences"] == 1 and row["CanEdit"]
                   for row in result[name].values())

    parked = home / "Runtime/SR_Engine.disabled"
    binary.rename(parked)
    inspect("Withdrawn")
    parked.rename(temp / "outside")
    # Even without an active engine binary, existing Config/*.ini remains inspectable/editable with a notice.
    inspect("Unknown")
    (temp / "outside").rename(binary)
    # A different file hash does not invalidate an intact .srcfg declaration.
    binary.write_bytes(source.read_bytes() + b"!")
    assert inspect("Current") == result
    binary.write_bytes(b"no engine declaration")
    inspect("Unknown")
    binary.write_bytes(source.read_bytes())
    hz, tw, coop = "240Hz.ini", "SR_Tweaks.ini", "SR_Coop.ini"
    (config / hz).write_bytes(b"\xef\xbb\xbf[other]\r Enabled =0\n[x]\neNABLED=1\r\n#Drive=1\ndriveTorqueScale=3\nDriveTorque=2")
    (config / tw).write_bytes(b"Enabled=1\nSuspDamperCurve=2\nSuspCompCurve=1\nSuspRebCurve=1")
    (config / coop).unlink()
    data = inspect("Current")
    assert data[hz]["Enabled"]["Occurrences"] == 2 and data[hz]["Enabled"]["CanEdit"]
    assert data[tw]["Enabled"]["CanEdit"]
    assert data[coop]["Enabled"]["Presence"] == "MissingFile" and not data[coop]["Enabled"]["CanEdit"]
    assert data[hz]["Drive"]["Presence"] == "MissingKey" and data[hz]["Drive"]["CanEdit"]
    for name, key in [(hz, "driveTorqueScale"), (tw, "SuspDamperCurve")]:
        assert data[name][key]["Support"] == "Unlisted" and not data[name][key]["CanEdit"]
    for name, key in [(hz, "DriveTorque"), (tw, "SuspCompCurve"), (tw, "SuspRebCurve")]:
        assert data[name][key]["CanEdit"]
    (config / coop).write_bytes(b"Enabled=1\xff")
    invalid = inspect("Current")[coop]["Enabled"]
    assert invalid["Presence"] == "Unreadable" and not invalid["CanEdit"]
    report.write_bytes(b"keep")
    assert subprocess.run(command).returncode == 1 and report.read_bytes() == b"keep"
    assert subprocess.run(command[:-1] + [config / coop]).returncode == 2
    print("PASS: current and modified engines, withdrawn, missing, unknown, unreadable, unlisted, duplicates and export guards")


import verify_engine as ve


def test_config_builds_capabilities():
    if not __debug__:
        raise RuntimeError("run without -O")
    app_info = ve.ensure_dotnet_profile("app-debug", root=ROOT)
    tests_info = ve.ensure_dotnet_profile("tests-debug", root=ROOT)
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
        root = Path(folder).resolve()
        run(Path(app_info["primary"]), Path(tests_info["primary"]), root)


if __name__ == "__main__":
    test_config_builds_capabilities()
