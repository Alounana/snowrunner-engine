"""Offline release inputs. The original archive is kept outside any loader search path."""
import hashlib
from pathlib import Path
import struct
import zipfile

SOURCE = Path(__file__).resolve().parents[1] / "third_party/asi_loader"
PREFIX = "ThirdParty/ASI-Loader/"
ARCHIVE = "Ultimate-ASI-Loader-NoPDB_x64.zip"
SHA = "D16E0FCCF13B92C07BAF41EF5B3394A085A03027F07186A1FC44085C574CA461"
FILES = {
    "dinput8.dll": "BADC560E509EB3DC416B9C0AA9D17541AB297FB38D2FDFAE52D9699D8C8AED1B",
    "LICENSE.txt": "CECA73C504E39084B0B80D2A437AEA9988313D1915418D3C629C3E4A8313F5A1",
    "NOTICES.txt": "56418A101EF8B1D49E78A09422EE1225CF45D578C1FFAEA034035E7F66AA3B56",
    "SOURCE.txt": "CC69A3C8858A83026027DFC2149E5A2184AC4E0C5BB9B9F1A6045B8DB5F1A802",
}
META = dict(version="10.1.4", architecture="x64", entry="dinput8.dll", archive_sha256=SHA,
            source="https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/v10.1.4/" + ARCHIVE,
            files=FILES)


def check(data, expected):
    if hashlib.sha256(data).hexdigest().upper() != expected:
        raise ValueError("Ultimate ASI Loader payload differs from the reviewed release")


def payload():
    archive = SOURCE / ARCHIVE
    check(archive.read_bytes(), SHA)
    with zipfile.ZipFile(archive) as z:
        if z.namelist() != ["dinput8.dll"]:
            raise ValueError("Unexpected upstream archive layout")
        dll = z.read("dinput8.dll")
    offset = struct.unpack_from("<I", dll, 60)[0]
    if (dll[:2] != b"MZ" or dll[offset:offset+6] != b"PE\0\0\x64\x86" or
            struct.unpack_from("<H", dll, offset+24)[0] != 0x20B or
            not struct.unpack_from("<H", dll, offset+22)[0] & 0x2000):
        raise ValueError("Expected x64 PE32+ DLL")
    for name, digest in FILES.items():
        data = dll if name == "dinput8.dll" else (SOURCE / name).read_bytes()
        check(data, digest)
        yield PREFIX + name, data


def verify(z, manifest):
    if manifest.get("asi_loader") != META or manifest.get("layout_version") != 2:
        raise ValueError("Missing or altered loader manifest")
    for name, digest in FILES.items():
        check(z.read(PREFIX + name), digest)
    check(z.read("README_安装说明.txt"), manifest["readme_sha256"])
    return {PREFIX + name for name in FILES}
