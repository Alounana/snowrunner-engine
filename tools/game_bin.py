"""Steam installation discovery shared by maintenance scripts."""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import sys
import stat


def steam_roots():
    if os.name != "nt":
        return
    import ctypes
    import winreg

    for hive, key, value in (
        (winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam", "SteamPath"),
        (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath"),
        (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam", "InstallPath"),
    ):
        try:
            with winreg.OpenKey(hive, key) as handle:
                yield Path(winreg.QueryValueEx(handle, value)[0])
        except OSError:
            continue
    for var in ("ProgramFiles(x86)", "ProgramFiles"):
        if os.getenv(var):
            yield Path(os.environ[var]) / "Steam"
    kernel = ctypes.windll.kernel32
    drives = kernel.GetLogicalDrives()
    for i in range(26):
        root = f"{chr(65+i)}:\\"
        if drives & (1 << i) and kernel.GetDriveTypeW(root) == 3:
            yield Path(root) / "Steam"
            yield Path(root) / "SteamLibrary"


def steam_bins(roots):
    libraries = set(roots)
    for steam in tuple(libraries):
        try:
            text = (steam / "steamapps/libraryfolders.vdf").read_text(encoding="utf-8-sig")
        except (OSError, UnicodeError):
            continue
        for match in re.findall(r'"path"\s*"([^"]+)"', text, re.I):
            library = Path(match.replace("\\\\", "\\"))
            if library.is_absolute():
                libraries.add(library)
    for lib in libraries:
        yield lib / "steamapps/common/SnowRunner/Sources/Bin"


def validate_bin(folder: Path) -> Path:
    # Resolve would silently follow a junction before the deployment guard could see it.
    folder = Path(os.path.abspath(folder))
    for part in (*reversed(folder.parents), folder, folder / "SnowRunner.exe"):
        info = part.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError(f"Select the actual Steam directory, not a link: {part}")
    if not (folder / "SnowRunner.exe").is_file():
        raise ValueError(f"SnowRunner.exe not found in {folder}")
    path = folder.as_posix().lower()
    steam = (folder / "steam_api64.dll").is_file()
    if ("/epic games/" in path or path.endswith("/en_us/sources/bin")
            or any((d / ".egstore").is_dir() for d in (folder, folder.parent, folder.parent.parent))
            or ((folder / "EOSSDK-Win64-Shipping.dll").is_file() and not steam)):
        raise ValueError(f"Epic installation unsupported: {folder}")
    if not steam and "/steamapps/common/" not in path:
        raise ValueError(f"Cannot confirm Steam installation: {folder}")
    return folder


def discover(roots) -> Path:
    found = set()
    for folder in steam_bins(roots):
        try:
            found.add(validate_bin(folder))
        except (OSError, ValueError):
            continue
    if len(found) != 1:
        raise ValueError(f"Found {len(found)} Steam installations of SnowRunner. Specify GameBin or SNOWRUNNER_GAME_BIN. Candidates: {sorted(map(str, found))}")
    return found.pop()


def resolve_game_bin(explicit: str | None = None) -> Path:
    hint = explicit or os.getenv("SNOWRUNNER_GAME_BIN")
    return validate_bin(Path(hint)) if hint else discover(steam_roots())


def self_test(root: Path) -> None:
    apps = root / "Steam/steamapps"
    apps.mkdir(parents=True)
    library = root / "测试 Library [A] & (B)!"
    (apps / "libraryfolders.vdf").write_text('"path" ' + json.dumps(str(library), ensure_ascii=False), encoding="utf-8")
    one, two = [base / "steamapps/common/SnowRunner/Sources/Bin" for base in (library, apps.parent)]
    for folder in (one, two):
        folder.mkdir(parents=True)
        (folder / "SnowRunner.exe").touch()
        if folder == one:
            assert discover([apps.parent]) == one.resolve()
    try:
        discover([apps.parent])
    except ValueError:
        pass
    else:
        raise AssertionError("ambiguous installations")
    (two.parent.parent / ".egstore").mkdir()
    assert discover([apps.parent]) == one.resolve()
    try:
        resolve_game_bin(str(two))
    except ValueError:
        pass
    else:
        raise AssertionError("explicit Epic installation")


if __name__ == "__main__":
    try:
        result = resolve_game_bin(sys.argv[1] if len(sys.argv) > 1 else None)
    except (OSError, ValueError) as error:
        print(json.dumps({"error": str(error)}))
        sys.exit(1)
    print(json.dumps({"path": str(result)}))
