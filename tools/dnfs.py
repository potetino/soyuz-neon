#!/usr/bin/env python3
"""Pack and verify blank DNFS images. Data volumes use Neon FD1 geometry."""

from argparse import ArgumentParser
from binascii import crc_hqx
from pathlib import Path
import json
import re
import struct

BLOCK = 512
BLOCKS = 128
FD_BLOCKS = 1600  # 80 cylinders × 2 sides × 10 sectors
DATA_START = 6
FILES = 16
FILE_LIMIT = 16384
CRC_START = 0xFFFF
IDE_BASE = 608
ENTRY = struct.Struct("<14sBBHHHH")
HEADER = struct.Struct("<4s6H")
FILENAME = re.compile(r"[A-ZА-ЯЁ0-9_]{1,8}(?:\.[A-ZА-ЯЁ0-9_]{1,3})?")
TYPES = {"text": 1, "game": 2, "system": 3, "app": 4, "driver": 5}


def pack(files, kind, serial, boot=None):
    if kind not in (1, 2) or not 1 <= serial <= 0xFFFF or len(files) > FILES:
        raise ValueError("Invalid volume header")
    image = bytearray((FD_BLOCKS - 1 if kind == 2 else BLOCKS) * BLOCK)
    catalog = bytearray(BLOCK)
    HEADER.pack_into(catalog, 0, b"DNFS", 1, 1, BLOCKS, serial, kind, 0)
    block = DATA_START
    names = set()
    for idx, (name, file_type, flags, payload) in enumerate(files, 1):
        if not FILENAME.fullmatch(name) or name in names:
            raise ValueError(f"Invalid or duplicate name {name!r}")
        names.add(name)
        if file_type not in TYPES.values() or flags not in (0, 1) or len(payload) > FILE_LIMIT:
            raise ValueError(f"Invalid flags, size or type for {name}")
        count = (len(payload) + BLOCK - 1) // BLOCK
        if block + count > BLOCKS:
            raise ValueError("Volume does not have space for all entries")
        ENTRY.pack_into(catalog, HEADER.size + (idx - 1) * ENTRY.size,
                        name.encode("cp866"), file_type, flags, block if count else 0,
                        len(payload), crc_hqx(payload, CRC_START), idx)
        image[block * BLOCK:block * BLOCK + len(payload)] = payload
        block += count
    struct.pack_into("<H", catalog, BLOCK - 2, crc_hqx(catalog[:-2], CRC_START))
    image[:BLOCK] = catalog
    image[BLOCK:2 * BLOCK] = catalog
    if kind == 2:
        return (boot or bytes(BLOCK)) + image
    return image


def catalog(data, slot, kind):
    raw = data[slot * BLOCK:(slot + 1) * BLOCK]
    if len(raw) != BLOCK or crc_hqx(raw[:-2], CRC_START) != struct.unpack_from("<H", raw, BLOCK - 2)[0]:
        raise ValueError("Catalog CRC mismatch")
    magic, version, generation, capacity, serial, kind_found, reserved = HEADER.unpack_from(raw)
    if (magic, version, capacity, kind_found, reserved) != (b"DNFS", 1, BLOCKS, kind, 0) or not serial:
        raise ValueError("Invalid DNFS header")
    files = {}
    ids, used = set(), set()
    for idx in range(FILES):
        name_bytes, file_type, flags, start, size, crc, identity = ENTRY.unpack_from(
            raw, HEADER.size + idx * ENTRY.size)
        if not name_bytes[0]:
            continue
        name = name_bytes.split(b"\0", 1)[0].decode("cp866")
        if (not FILENAME.fullmatch(name) or name in files or identity in ids or not identity
                or file_type not in TYPES.values() or flags not in (0, 1) or size > FILE_LIMIT):
            raise ValueError(f"Invalid metadata: {name!r}")
        count = (size + BLOCK - 1) // BLOCK
        if (count and (start < DATA_START or start + count > BLOCKS)) or (not count and start):
            raise ValueError(f"Invalid extent for {name}")
        extent = set(range(start, start + count))
        if used & extent:
            raise ValueError(f"Overlapping extent for {name}")
        used.update(extent)
        ids.add(identity)
        files[name] = (file_type, flags, start, size, crc, identity)
    return generation, serial, files


def inspect(data, kind):
    if len(data) < BLOCKS * BLOCK:
        raise ValueError("Truncated disk")
    valid, invalid = [], []
    for i in range(2):
        try:
            valid.append((i, catalog(data, i, kind)))
        except (UnicodeError, ValueError) as error:
            invalid.append(f"{i}: {error}")
    if not valid:
        raise ValueError("Both catalogs are invalid: " + ", ".join(invalid))
    slot, (generation, serial, files) = valid[0]
    if len(valid) == 2:
        generation2, serial2, files2 = valid[1][1]
        if serial != serial2:
            raise ValueError("Conflicting volume identifiers")
        if 0 < (generation2 - generation) & 0xFFFF < 0x8000:
            slot, generation, files = 1, generation2, files2
    results = {}
    for name, (file_type, flags, start, size, crc, identity) in files.items():
        payload = bytes(data[start * BLOCK:start * BLOCK + size])
        if crc_hqx(payload, CRC_START) != crc:
            raise ValueError(f"Data CRC mismatch for {name}")
        results[name] = dict(type=file_type, flags=flags, start=start, size=size,
                             crc=crc, serial=identity, payload=payload)
    return dict(generation=generation, serial=serial, active=slot, warnings=invalid, files=results)


def volume(path, ide):
    source = path.read_bytes()
    return source[IDE_BASE * BLOCK:] if ide else source[BLOCK:]


def main():
    parser = ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="mode", required=True)
    verify = sub.add_parser("verify")
    verify.add_argument("image", type=Path)
    verify.add_argument("--ide", action="store_true")
    extract = sub.add_parser("extract")
    extract.add_argument("image", type=Path)
    extract.add_argument("filename")
    extract.add_argument("output", type=Path)
    extract.add_argument("--ide", action="store_true")
    make = sub.add_parser("pack-data")
    make.add_argument("manifest", type=Path)
    make.add_argument("output", type=Path)
    make.add_argument("--boot-image", type=Path)
    args = parser.parse_args()
    try:
        if args.mode == "pack-data":
            manifest = json.loads(args.manifest.read_text())
            files = [(f["name"], TYPES[f["type"]], 0,
                      (args.manifest.parent / f["source"]).read_bytes()) for f in manifest["files"]]
            boot = None
            if args.boot_image:
                start = 512 * BLOCK
                boot = args.boot_image.read_bytes()[start:start + BLOCK]
                if len(boot) != BLOCK:
                    raise ValueError("Truncated boot image")
            with args.output.open("xb") as stream:
                stream.write(pack(files, 2, manifest["serial"], boot))
            return
        info = inspect(volume(args.image, args.ide), 1 if args.ide else 2)
        if args.mode == "extract":
            payload = info["files"][args.filename.upper()]["payload"]
            with args.output.open("xb") as stream:
                stream.write(payload)
        else:
            for entry in info["files"].values():
                del entry["payload"]
            print(json.dumps(info, indent=2, ensure_ascii=False))
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f"DNFS: {error}\n")


if __name__ == "__main__":
    main()
