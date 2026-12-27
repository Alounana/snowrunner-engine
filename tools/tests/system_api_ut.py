"""Offline Windows API baselines. Never load a project DLL or start a game."""
import argparse
import ctypes as c
from pathlib import Path
import re
import sys
import uuid

ROOT = Path(__file__).resolve().parents[2]
DWORD = c.c_uint32
PTR = c.c_void_p


def require(ok, detail):
    if not ok:
        raise RuntimeError(detail)


def system_library(name):
    require(c.sizeof(PTR) == 8, "Windows x64 Python required")
    kernel = c.WinDLL("kernel32.dll", use_last_error=True)
    buf = c.create_unicode_buffer(32768)
    directory = kernel.GetSystemDirectoryW
    directory.argtypes = [c.c_wchar_p, DWORD]
    directory.restype = DWORD
    require(0 < directory(buf, len(buf)) < len(buf), "System directory unavailable")
    path = Path(buf.value) / (name + ".dll")
    lib = c.WinDLL(str(path), winmode=0x800, use_last_error=True)  # SYSTEM32 only
    mapped = kernel.GetModuleFileNameW
    mapped.argtypes = [PTR, c.c_wchar_p, DWORD]
    mapped.restype = DWORD
    require(0 < mapped(lib._handle, buf, len(buf)) < len(buf), "Module path unavailable")
    require(path.samefile(buf.value), f"Unexpected module: {buf.value}")
    print(buf.value)
    return lib


def hid(lib):
    guid = (DWORD * 4)()
    lib.HidD_GetHidGuid.argtypes = [PTR]
    lib.HidD_GetHidGuid.restype = None
    lib.HidD_GetHidGuid(c.byref(guid))
    require(str(uuid.UUID(bytes_le=bytes(guid))) == "4d1e55b2-f16f-11cf-88cb-001111000030",
            "Unexpected HID class GUID")
    fn = lib.HidD_GetProductString
    fn.argtypes = [PTR, PTR, DWORD]
    fn.restype = c.c_ubyte
    buf = c.create_unicode_buffer(128)
    c.set_last_error(0)
    result = fn(None, buf, c.sizeof(buf))
    error = c.get_last_error()
    require(not result and error, f"Invalid handle returned {result}, LastError={error}")
    print(f"Invalid handle LastError={error}")


def iphlpapi(lib):
    for name, prefix in (("GetAdaptersInfo", []), ("GetAdaptersAddresses", [DWORD, DWORD, PTR])):
        fn = getattr(lib, name)
        fn.argtypes = prefix + [PTR, c.POINTER(DWORD)]
        fn.restype = DWORD
        size = DWORD()
        status = fn(*([0] * len(prefix)), None, c.byref(size))
        print(f"{name} status={status} bytes={size.value}")
        # No adapters is a valid outcome. Never collect addresses.
        require(status == 232 or (status == 111 and size.value > 0), name)


def dbghelp(lib):
    # Single-threaded, no symbol server, dump or process attach.
    options = lib.SymGetOptions
    options.argtypes = []
    options.restype = DWORD
    require(options() == options(), "Unstable symbol options")
    header = lib.ImageNtHeader
    header.argtypes = [PTR]
    header.restype = PTR
    offset = DWORD.from_address(lib._handle + 0x3c).value
    require(header(lib._handle) == lib._handle + offset, "Incorrect NT header address")


def legacy(binary):
    sys.path.insert(0, str(ROOT / "tools"))
    from gen_proxy_exports import read_named_exports
    header = (ROOT / "src/proxy_exports.h").read_text(encoding="utf8")
    definition = (ROOT / "src/universal_proxy.def").read_text(encoding="utf8")
    names = [line.strip() for line in definition.splitlines()[2:] if line.strip()]
    entries = re.findall(r"X\((\w+), (\d+)\)", header)
    require(entries == [(name, str(i)) for i, name in enumerate(names)], "DEF/header mismatch")
    require(sorted(names) == sorted(read_named_exports(binary)), "Built exports differ from DEF")
    counts = dict(re.findall(r"#define PROXY_(\w+) (\d+)", header))
    pos = 0
    for dll, anchor in (("WINMM", "timeGetTime"), ("VERSION", "GetFileVersionInfoW"),
                        ("DINPUT8", "DirectInput8Create")):
        require(int(counts[dll + "_START"]) == pos, dll)
        end = pos + int(counts[dll + "_COUNT"])
        require(anchor in names[pos:end], f"{dll} identity mismatch")
        pos = end
    require(pos == len(names) == len(set(names)) == int(counts["TOTAL_COUNT"]), "Invalid ranges")


if __name__ == "__main__":
    cases = {"hid": hid, "iphlpapi": iphlpapi, "dbghelp": dbghelp}
    parser = argparse.ArgumentParser()
    parser.add_argument("case", choices=[*cases, "legacy"])
    parser.add_argument("binary", nargs="?", type=Path)
    args = parser.parse_args()
    if args.case == "legacy":
        legacy(args.binary or ROOT / "build/winmm.dll")
    else:
        cases[args.case](system_library(args.case))
    print(f"[{args.case}] PASS")
