"""Developer preflight and recovery in disposable mock game directories only."""
import shutil
import subprocess
import tempfile
from pathlib import Path

from check_env import WIN_PS

ROOT = Path(__file__).resolve().parents[1]


def invoke(folder, *args, profile=True, blocked=False):
    script = "ini_profile.ps1" if profile else "deploy.ps1"
    options = [] if profile else ["-AllowDirty", "-AppendMissingIni"]
    result = subprocess.run([WIN_PS, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                             str(ROOT / "tools" / script), "-GameBin", str(folder), *options, *args],
                            cwd=ROOT, capture_output=True, timeout=45)
    assert bool(result.returncode) == blocked, (result.stdout, result.stderr)
    return result.stdout + result.stderr


def mock(root):
    folder = root / "steamapps/common/SnowRunner/Sources/Bin"
    folder.mkdir(parents=True)
    for name in ("SnowRunner.exe", "steam_api64.dll"):
        (folder / name).write_bytes(b"mock")
    return folder


def check_profile(folder, switch):
    home = folder / "plugins/SR_Plugin"
    config = home / "Config"
    config.mkdir(parents=True)
    shutil.copyfile(ROOT / "build/SR_Engine.asi", home / "SR_Engine.asi")
    (folder / "SR_Hosted.v2").touch()
    live = config / "240Hz.ini"
    live.write_bytes(b"Enabled=1\nCore=1\nPhysicsHz=240\nDrive=1\nDriveTorque=1\nEngine=1\n;personal")
    for name in ("SR_Tweaks.ini", "SR_Coop.ini"):
        (config / name).write_bytes(b";personal")
    original = {p: p.read_bytes() for p in config.iterdir()}

    def snapshot():
        return {p: (p.stat().st_mtime_ns, p.read_bytes() if p.is_file() else None)
                for p in folder.rglob("*")}

    before = snapshot()
    invoke(folder, "-Status")
    assert before == snapshot()
    invoke(folder, switch)
    tested = live.read_bytes()
    assert tested != original[live]
    before = snapshot()
    for target in ("Frontend", "Engine", "Both"):
        result = invoke(folder, "-Target", target, "-DryRun", profile=False, blocked=True)
        assert b"[GATE]" in result and b"ini_user_profile" in result, result
        assert before == snapshot()
    live.write_bytes(b"external")
    invoke(folder, "-Restore", blocked=True)
    assert live.read_bytes() == b"external"
    live.write_bytes(tested)
    invoke(folder, "-Restore")
    assert original == {p: p.read_bytes() for p in config.iterdir()}

    for rel in ("Runtime/update.pending", "Runtime/SR_Engine.disabled", "Runtime/SR_Defaults.v2",
                "Backups/busy", "Backups/save/pending.json"):
        blocker = home / rel
        blocker.parent.mkdir(parents=True, exist_ok=True)
        blocker.write_bytes(b"keep")
        before = snapshot()
        invoke(folder, switch, blocked=True)
        assert before == snapshot()
        blocker.unlink()

    # Stale 0-byte (even ReadOnly) Backups/busy self-heals cleanly without blocking profile switch.
    stale_busy = home / "Backups/busy"
    stale_busy.parent.mkdir(parents=True, exist_ok=True)
    stale_busy.write_bytes(b"")
    stale_busy.chmod(0o444)
    invoke(folder, switch)
    assert not stale_busy.exists(), "stale 0-byte busy must vanish after lease release"
    invoke(folder, "-Restore")
    assert original == {p: p.read_bytes() for p in config.iterdir()}


def test_deploy_lifecycle():
    (ROOT / "build/tmp").mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build/tmp") as tmp:
        for switch in ("-UseDefault", "-PowerTest"):
            check_profile(mock(Path(tmp) / switch), switch)
    print("PASS: profile recovery, pending operations and deployment previews")


if __name__ == "__main__":
    test_deploy_lifecycle()
