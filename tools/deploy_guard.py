"""Read-only checks for log discovery and INI profile switching."""
import ctypes
import json
import stat
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
INIS = ("240Hz.ini", "SR_Coop.ini", "SR_Tweaks.ini")


def plain(path, directory=False):
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    if (info.st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT or
            not (stat.S_ISDIR(info.st_mode) if directory else stat.S_ISREG(info.st_mode)) or
            (not directory and (info.st_nlink != 1 or not info.st_ino))):
        raise ValueError(f"Unsafe path or hard link: {path}")
    return True


def unique_fields(pairs):
    if len({name.lower() for name, _ in pairs}) != len(pairs):
        raise ValueError("Duplicate installation field")
    return dict(pairs)


RESERVED = set(("bak backup backups .cache log temp tmp withdraw 撤回 _backups cache logs sr_logs rescue "
                "recovery stage staging pending withdrawn removed disabled rollback 备份 缓存 日志 救援 暂存 已撤回 sr_plugin").split())
STAGED = (".pending", ".tmp", ".new", ".part")


def host_roots(folder):
    extra = [folder / name for name in ("modloader", "update")]
    if plain(folder / "OptiScaler", True):
        extra.append(folder / "OptiScaler/plugins")
    for base in (folder / "plugins", folder / "scripts", folder / "update"):
        if plain(base, True):
            for p in base.iterdir():
                if p.name.lower() != "sr_plugin" and stat.S_ISDIR(p.lstat().st_mode):
                    extra.append(p)
            if base.name == "update" and plain(base / "SR_Plugin", True):
                extra.append(base / "SR_Plugin")
    for path in extra:
        if not plain(path, True):
            continue
        name = path.name.lower()
        reserved = (name in RESERVED or name.startswith(".sr-new-") or
                    path.parent == folder / "update" and name.endswith(STAGED))
        adjacent = path / "SR_Plugin"
        if not reserved and plain(adjacent, True):
            for sub in (adjacent, adjacent / "Config", adjacent / "Runtime"):
                if not plain(sub, True):
                    continue
                for p in sub.iterdir():
                    if p.name.lower().endswith(".pending") or p.name.lower() in (
                            "sr_engine.asi", "sr_engine.dll", "240hz.ini", "sr_tweaks.ini", "sr_coop.ini",
                            "sr_engine.disabled", "sr_defaults.v2", "sr_switch.v2", "removed.json", "layout.json", "installed.json"):
                        raise ValueError(f"Check nonstandard data: {p}")
        yield path, reserved


def inspect_layout(folder: Path, *, allow_empty_trial=False):
    """Locate data, never grant replacement rights based on discovery."""
    folder = folder.absolute()
    for parent in (*reversed(folder.parents), folder):
        if not plain(parent, True):
            raise ValueError(f"Missing directory: {parent}")
    roots = [folder / sub for sub in ("", "plugins", "scripts", "mods") if plain(folder / sub, True)]
    homes = [d / "SR_Plugin" for d in roots if plain(d / "SR_Plugin", True)]
    if len(homes) > 1 or (plain(folder / "_backups", True) and plain(folder / "_backups/last_deploy.json")):
        raise ValueError(f"Conflicting data roots: {homes}")
    extra = dict(host_roots(folder))
    candidates = []
    for d in roots + homes + list(extra):
        for path in d.iterdir():
            if path.suffix.lower() not in (".asi", ".dll"):
                continue
            if path.stem.lower() in ("240hz", "sr_tweaks", "sr_coop"):
                raise ValueError(f"Standalone module conflict: {path}")
            if path.stem.lower() == "sr_engine" or has_section(path, candidate=True):
                plain(path)
                candidates.append(path)
    if allow_empty_trial and not candidates:
        # Only the trial planner may propose a new engine, never infer ownership.
        candidates.append(folder / "SR_Plugin/SR_Engine.asi")
    if len(candidates) != 1 or candidates[0].stem.lower() != "sr_engine":
        raise ValueError(f"Expected one standard engine: {candidates}")
    engine = candidates[0]
    home = homes[0] if homes else (engine.parent if engine.parent in roots else folder) / "SR_Plugin"
    if extra.get(engine.parent) or len(str(engine).encode("utf-16-le")) >= 520:
        raise ValueError(f"Unsupported engine location: {engine}")
    if folder / "update" in engine.parents:
        for d in {folder / "update", engine.parent}:
            for p in d.iterdir():
                name = p.name.lower()
                if (name in ("install.pending", "update.pending", "removal.pending") or name.startswith(".sr-new-")
                        or name.startswith("sr_engine.") and name.endswith(STAGED)):
                    raise ValueError(f"Check staged update: {p}")
    plain(folder / "SR_Hosted.v2")
    runtime = home / "Runtime"
    if not plain(runtime, True) and plain(folder / "SR_Defaults.v2"):
        raise ValueError("Unresolved rescue marker")
    if plain(runtime, True):
        if any(runtime.glob("*.pending")) or any(plain(runtime / n) for n in ("removed.json", "SR_Engine.disabled")):
            raise ValueError(f"Inactive or incomplete: {runtime}")
        for name in ("layout.json", "installed.json"):
            rec = runtime / name
            if plain(rec):
                if rec.stat().st_size > 4194304:
                    raise ValueError(f"Oversized record: {rec}")
                record = json.loads(rec.read_bytes().decode("utf-8-sig"), object_pairs_hook=unique_fields)
                fields = ("game_bin", "engine_path", "mode", "loader_origin", "loader_version",
                          "proxy_entry", "engine_sha256")
                if (not isinstance(record, dict) or record.get("layout_version") != 2 or
                        record.get("state") != "complete" or
                        any(not isinstance(record.get(k), str) or "\0" in record[k] for k in fields)):
                    raise ValueError(f"Incomplete record: {rec}")
    for name in ("Config", "Logs", "Backups"):
        plain(home / name, True)
    for path in (home / "Logs/latest", home / "Logs/prev", home / "Logs/history"):
        plain(path, True)
    return home, engine


def has_section(path, candidate=False):
    if not plain(path):
        return False
    with path.open("rb") as f:
        if f.read(2) != b"MZ":
            return False
        f.seek(60)
        f.seek(int.from_bytes(f.read(4), "little"))
        header = f.read(24)
        if len(header) != 24 or header[:4] != b"PE\0\0":
            return False
        f.seek(int.from_bytes(header[20:22], "little"), 1)
        count = int.from_bytes(header[6:8], "little")
        matches = [h for _ in range(count) if (h := f.read(40))[:8] == b".srcfg\0\0"]
        if candidate:
            return bool(matches) and header[4:6] == b"\x64\x86" and bool(header[23] & 32)
        if len(matches) != 1 or len(matches[0]) != 40:
            return False
        section = matches[0]
        size = int.from_bytes(section[8:12], "little")
        if not 1 < size <= min(1048576, int.from_bytes(section[16:20], "little")):
            return False
        f.seek(int.from_bytes(section[20:24], "little"))
        data = f.read(size)
        if len(data) != size or data[-1]:
            return False
        try:
            obj = json.loads(data[:-1])
            return isinstance(obj, dict) and {"Format", "Interface", "Files", "Build"} <= obj.keys()
        except (ValueError, RecursionError):
            return False


def release_home(folder: Path) -> Path:
    return inspect_layout(folder)[0]


def _check_busy_lease(busy: Path):
    if not plain(busy):
        return
    if busy.lstat().st_size > 0:
        raise ValueError(f"Non-empty busy lock file: {busy}")
    if sys.platform != "win32":
        raise ValueError(f"Configuration busy: {busy}")
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateFileW.argtypes = [
        ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p,
        ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p,
    ]
    kernel32.CreateFileW.restype = ctypes.c_void_p
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.restype = ctypes.c_int
    invalid = ctypes.c_void_p(-1).value
    # Read-only exclusive probe: never modifies/deletes, works on ReadOnly 0-byte files,
    # and reliably detects active FileShare.None leases (ERROR_SHARING_VIOLATION=32).
    for wait_s in (0.025, 0.05, None):
        handle = kernel32.CreateFileW(str(busy), 0x80000000, 0, None, 3, 0, None)
        if handle != invalid:
            kernel32.CloseHandle(handle)
            return  # stale 0-byte leftover, no active holder
        err = ctypes.get_last_error()
        if err == 2:  # ERROR_FILE_NOT_FOUND
            return
        if err in (32, 33):  # ERROR_SHARING_VIOLATION / ERROR_LOCK_VIOLATION
            raise ValueError(f"Configuration busy (active lock, Win32={err}): {busy}")
        if err == 5 and wait_s is not None:  # transient STATUS_DELETE_PENDING
            time.sleep(wait_s)
            continue
        raise ValueError(f"Configuration busy or access denied (Win32={err}): {busy}")


def profile_home(folder, locked):
    home, engine = inspect_layout(folder)
    runtime = home / "Runtime"
    if not has_section(engine) or any(plain(runtime / n) for n in ("SR_Defaults.v2", "SR_Switch.v2")):
        raise ValueError("Missing engine declaration or override in progress")
    archive = home / "Backups"
    if not locked:
        _check_busy_lease(archive / "busy")
    for group in (archive.iterdir() if plain(archive, True) else ()):
        if group.is_dir() and plain(group, True) and plain(group / "pending.json"):
            raise ValueError(f"Incomplete save: {group}")
    profile = archive / "ini_user_profile"
    if plain(profile, True):
        for item in profile.iterdir():
            plain(item)
    for name in INIS:
        if not plain(home / "Config" / name):
            raise ValueError(f"Missing personal INI: {name}")
        for base in (folder, folder / "plugins", folder / "scripts", folder / "mods", home):
            if plain(base / name):
                raise ValueError(f"Loose configuration: {base / name}")
    return home


if __name__ == "__main__":
    try:
        print(profile_home(Path(sys.argv[1]), "--locked" in sys.argv).relative_to(Path(sys.argv[1])))
    except (OSError, ValueError, TypeError, KeyError, AttributeError) as error:
        sys.exit(f"[BLOCKED] {error}")
