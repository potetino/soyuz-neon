#!/usr/bin/env python3
"""Prove that FD0 loads the CF kernel through the firmware without IDE boot."""

from argparse import ArgumentParser
from hashlib import file_digest
import json
from pathlib import Path
from shutil import copyfile
import struct

from PIL import Image

from verify import IDE, LEGACY, READY, ROM, SECTOR, Verify
from verify_layout import LayoutNeon, ask
from build import KERNEL_LBA, KERNEL_LIMIT, universal_boot
from neon import symbols
import dnfs
import dnfs2


def digest(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()


def check_contents(diskette, cf):
    raw = diskette.read_bytes()
    assert len(raw) == dnfs.FD_BLOCKS * SECTOR
    universal = raw[2:6] == b"UFD1"
    with cf.open("rb") as stream:
        stream.seek((KERNEL_LBA - 1) * SECTOR)
        descriptor = stream.read(SECTOR)
        assert descriptor[:2] == b"\x03\x01"
        if not universal:
            assert descriptor == raw[:SECTOR]
        sectors, checksum, lba = struct.unpack_from("<3H", descriptor, 2)
        assert 1 <= sectors <= KERNEL_LIMIT and lba == KERNEL_LBA
        words = struct.iter_unpack("<H", stream.read(sectors * SECTOR))
        assert sum(word for (word,) in words) & 0xffff == checksum
    if raw[SECTOR:SECTOR + 4] == b"DNF2":
        catalog = dnfs2.inspect(diskette, dnfs2.FD_BASE)
        assert not catalog["recovered_slots"] and not catalog["recovered_superblocks"]
        names = [entry["name"] for entry in catalog["entries"]]
    else:
        catalog = dnfs.inspect(raw[SECTOR:], 2)
        assert not catalog["warnings"]
        names = list(catalog["files"])
    assert "TOUR.DNX" in names
    return {"universal": universal, "bytes": len(raw), "kernel_lba": lba, "kernel_sectors": sectors,
            "kernel_checksum": checksum, "fd0_files": names}


def copy_images(v, name, diskette):
    folder, cf, fd = v.images(name)
    copyfile(diskette, fd)
    return folder, cf, fd


def screenshot(n, folder, output):
    n.shot("screen.ppm")
    n.trace()
    with Image.open(folder / "screen.ppm") as frame:
        frame.save(output)


def verify_boot(v, diskette, harness):
    result = []
    universal = diskette.read_bytes()[2:6] == b"UFD1"
    if universal:
        work = v.work / "loader"
        assert universal_boot(work) == diskette.read_bytes()[:SECTOR]
        v.boot_symbols = symbols(work / "fd0.symbols")
    for label, ram, rom, attach, clear in (
            ("cold-512", 512, LEGACY, True, False),
            ("cold-1024", 1024, LEGACY, True, False),
            ("cold-2048", 2048, LEGACY, True, False),
            ("cold-4096", 4096, LEGACY, True, False),
            ("fd0-only-boot-sector", 2048, LEGACY, True, True),
            ("stock-without-fd0", 2048, LEGACY, False, False),
            ("direct-3f-control", 2048, ROM, False, False)):
        folder, cf, fd = copy_images(v, label, diskette)
        if clear:
            # A universal boot needs the descriptor only. A legacy FD carries its own.
            with cf.open("r+b") as stream:
                stream.seek((KERNEL_LBA - 1) * SECTOR + (8 if universal else 0))
                stream.write(bytes(SECTOR - (8 if universal else 0)))
        before = digest(fd)
        with LayoutNeon(folder, cf, fd if attach else None, ram, harness=harness, rom=rom) as n:
            if not attach and rom == LEGACY:
                n.wait(1200)
                assert n.word(v.sym["_boot_probe"]) != READY, n.trace()
                seconds = None
            else:
                seconds = v.boot(n, ram)
                if attach:
                    ask(v, n, "Покажи игры на диске 0", "MAYAK.DNA")
                    ask(v, n, "Привет", "Я операционная система")
                if clear:
                    screenshot(n, folder, v.work / "fd0-shell.png")
            result.append(dict(test=label, rom=rom.name, ram_kib=ram,
                               fd0=attach, cf_boot_sector_zeroed=clear and not universal, cf_code_zeroed=clear, boot_seconds_upper=seconds,
                               reached_dialogue=seconds is not None))
        assert digest(fd) == before
    for label, status, options in (("no-cf", 2, ("-noide",)), ("corrupt-kernel", 3, ())):
        folder, cf, fd = copy_images(v, label, diskette)
        if not options:
            with cf.open("r+b") as stream:
                stream.seek(KERNEL_LBA * SECTOR + 10)
                original = stream.read(1)
                stream.seek(-1, 1)
                stream.write(bytes([original[0] ^ 1]))
        with LayoutNeon(folder, cf, fd, harness=harness, rom=LEGACY, extra=options) as n:
            n.wait(900)
            trace = n.trace()
            assert trace.startswith(f"U {v.boot_symbols['_boot_failed']:06o}:"), trace
            assert f"R0={status:06o}" in trace, trace
            assert n.word(v.sym["_boot_probe"]) != READY
            screenshot(n, folder, v.work / f"{label}.png")
            result.append(dict(test=label, rom=LEGACY.name, fd0=True,
                               reached_dialogue=False, boot_error=status, trace=trace))
    return result


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    for name in ("release", "diskette", "work", "harness"):
        parser.add_argument("--" + name, required=True, type=Path)
    args = parser.parse_args()
    v = Verify(args.release.resolve(), args.work.resolve())
    fd, harness = args.diskette.resolve(), args.harness.resolve()
    report = {"platform": "NeonBTL", "stock_rom_sha256": digest(LEGACY),
              "cf_sha256": digest(v.build / IDE), "fd0_sha256": digest(fd),
              **check_contents(fd, v.build / IDE), "cases": verify_boot(v, fd, harness)}
    (v.work / "fd0-boot.json").write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n")
    for case in report["cases"]:
        print(case)
