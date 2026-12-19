#!/usr/bin/env python3
"""Build, inspect and migrate DNFS v2 volumes on regular image files."""

from argparse import ArgumentParser
from binascii import crc_hqx
from contextlib import contextmanager
import json
import os
from pathlib import Path
from shutil import copyfileobj
import struct
from tempfile import NamedTemporaryFile, TemporaryDirectory

import dnfs
import layout

BASE = 1024
FD_BASE = 1
BLOCK = 512
MAX_LBA = 0x10000000
MAX_SLOTS = 4096
SUPER = struct.Struct("<4s5HI")
ENTRY = struct.Struct("<6H2I14sH")
FILE, DIRECTORY = 1, 2


def framed(body):
    return (body + struct.pack("<H", crc_hqx(body, 0xffff))).ljust(BLOCK, b"\0")


def superblock(serial, generation, slots, used, sectors):
    return framed(SUPER.pack(b"DNF2", 2, serial, generation, slots, used, sectors))


def record(serial, index, generation, kind, parent, start, length, name, data_crc):
    return framed(ENTRY.pack(0x3245, serial, index, generation, kind, parent,
                             start, length, name.encode("cp866"), data_crc))


def initialize(out, sectors, entries, serial=0x6201, slots=None, base=BASE):
    """Create an offline volume after the immutable areas of a fresh image."""
    entries = list(entries)
    slots = slots if slots is not None else min(MAX_SLOTS, max(32, sectors // 64))
    if not 1 <= slots <= MAX_SLOTS or not 2 + 2 * slots < sectors <= MAX_LBA - base:
        raise ValueError("Invalid DNFS v2 geometry")
    if not 1 <= serial <= 0xffff or len(entries) > slots:
        raise ValueError("Invalid volume serial or too many entries")
    used = len(entries)
    cursor = 2 + 2 * slots
    seen, directories = set(), {0}
    for index, (parent, name, payload) in enumerate(entries, 1):
        if parent not in directories or not dnfs.FILENAME.fullmatch(name) or (parent, name) in seen:
            raise ValueError(f"Invalid or duplicate entry {name}")
        seen.add((parent, name))
        if payload is None:
            directories.add(index)
        count = (len(payload) + BLOCK - 1) // BLOCK if payload else 0
        if count > sectors - cursor:
            raise ValueError("DNFS v2 volume has insufficient space")
        if count:
            out.seek((base + cursor) * BLOCK)
            out.write(payload)
        entry = record(serial, index, 1, DIRECTORY if payload is None else FILE,
                       parent, cursor if count else 0, len(payload) if payload else 0,
                       name, crc_hqx(payload, 0xffff) if payload else 0xffff)
        out.seek((base + 2 * index) * BLOCK)
        out.write(entry * 2)
        cursor += count
    out.truncate((base + sectors) * BLOCK)
    out.seek(base * BLOCK)
    out.write(superblock(serial, 1, slots, used, sectors) * 2)


def fd_image(out, boot, entries, serial=0xd102, slots=32):
    if len(boot) != BLOCK:
        raise ValueError("Floppy image needs one complete bootstrap sector")
    out.write(boot)
    initialize(out, dnfs.FD_BLOCKS - FD_BASE, entries, serial=serial, slots=slots, base=FD_BASE)


def read_at(stream, lba):
    stream.seek(lba * BLOCK)
    return stream.read(BLOCK)


def checked(raw, struct_def):
    end = struct_def.size
    if len(raw) != BLOCK or crc_hqx(raw[:end], 0xffff) != struct.unpack_from("<H", raw, end)[0]:
        return None
    return struct_def.unpack_from(raw)


def choose(a, b, version_at):
    if a and b and a[version_at] == b[version_at] and a != b:
        raise ValueError("Conflicting copies with the same generation")
    if not a:
        return b
    return b if b and 0 < ((b[version_at] - a[version_at]) & 0xffff) < 0x8000 else a


def record_copies(image, serial, index, used, minimum, sectors, base=BASE):
    copies = []
    for copy in range(2):
        entry = checked(read_at(image, base + 2 * index + copy), ENTRY)
        if entry and entry[:3] == (0x3245, serial, index):
            _, _, _, _, kind, parent, start, length, raw, _ = entry
            name = raw.split(b"\0", 1)[0].decode("cp866")
            count = (length + BLOCK - 1) // BLOCK
            extent = minimum <= start and start + count <= sectors if count else start == 0
            live = kind in (FILE, DIRECTORY)
            if (kind <= 3 and parent <= used and parent != index and extent and
                    (kind == FILE or not count) and (not live or dnfs.FILENAME.fullmatch(name))):
                copies.append(entry)
                continue
        copies.append(None)
    return copies


def validate_tree(entries):
    nodes = {entry["id"]: entry for entry in entries}
    names = set()
    extents = sorted((e["start"], e["start"] + (e["size"] + BLOCK - 1) // BLOCK)
                     for e in entries if e["size"])
    if any(last > first for (_, last), (first, _) in zip(extents, extents[1:])):
        raise ValueError("Active file extents overlap")
    for entry in entries:
        key = entry["parent"], entry["name"]
        if key in names:
            raise ValueError(f"Name conflict in record {entry['id']}")
        names.add(key)
        ancestors = {entry["id"]}
        parent = entry["parent"]
        while parent:
            node = nodes.get(parent)
            if not node or node["kind"] != DIRECTORY or parent in ancestors:
                raise ValueError(f"Invalid parent chain at record {entry['id']}")
            ancestors.add(parent)
            parent = node["parent"]


def inspect(path, base=BASE):
    with path.open("rb") as image:
        supers = [checked(read_at(image, base + i), SUPER) for i in range(2)]
        supers = [s if s and s[0] == b"DNF2" and s[1] == 2 else None for s in supers]
        if supers[0] and supers[1] and any(supers[0][i] != supers[1][i] for i in (2, 4, 6)):
            raise ValueError("Superblocks describe different volumes")
        current = choose(*supers, 3)
        if not current:
            raise ValueError("No DNFS v2 superblock")
        _, _, serial, generation, slots, used, sectors = current
        min_data = 2 + 2 * slots
        if (not 1 <= slots <= MAX_SLOTS or used > slots or min_data >= sectors or
                base + sectors > path.stat().st_size // BLOCK):
            raise ValueError("Invalid superblock geometry")
        active, warnings = [], []
        for index in range(1, used + 1):
            copies = record_copies(image, serial, index, used, min_data, sectors, base)
            if None in copies:
                warnings.append(index)
            e = choose(*copies, 3)
            if not e:
                raise ValueError(f"Directory record {index} is damaged")
            _, _, _, _, kind, parent, start, length, raw_name, file_crc = e
            if kind in (0, 3):
                continue
            name = raw_name.split(b"\0")[0].decode("cp866")
            if kind == FILE:
                computed = 0xffff
                image.seek((base + start) * BLOCK)
                left = length
                while left:
                    block = image.read(min(left, 16384))
                    if not block:
                        raise ValueError(f"Truncated file {name}")
                    computed = crc_hqx(block, computed)
                    left -= len(block)
                if computed != file_crc:
                    raise ValueError(f"CRC mismatch in {name}")
            active.append(dict(id=index, parent=parent, name=name, kind=kind,
                               start=start, size=length, crc=file_crc))
    validate_tree(active)
    return dict(serial=serial, generation=generation, slots=slots, initialized=used,
                sectors=sectors, entries=active, recovered_slots=warnings,
                recovered_superblocks=[i for i, block in enumerate(supers) if block is None])


def contents(image, base=BASE):
    info = inspect(image, base)
    by_id = {item["id"]: item for item in info["entries"]}
    result = {}
    with image.open("rb") as stream:
        for item in info["entries"]:
            parts = [item["name"]]
            parent = item["parent"]
            while parent:
                directory = by_id[parent]
                parts.append(directory["name"])
                parent = directory["parent"]
            payload = None
            if item["kind"] == FILE:
                stream.seek((base + item["start"]) * BLOCK)
                payload = stream.read(item["size"])
            result["/".join(reversed(parts))] = payload
    return info, result


def tree_entries(files):
    parents = {"": 0}
    order = dict.fromkeys(["SYSTEM", "SYSTEM/CORE", *sorted(files, key=lambda path: path.count("/"))])
    for index, path in enumerate((path for path in order if path in files), 1):
        folder, _, name = path.rpartition("/")
        payload = files[path]
        yield parents[folder], name, payload
        if payload is None:
            parents[path] = index


def has_v2(image, base=BASE):
    with image.open("rb") as stream:
        for offset in (0, 1):
            record = checked(read_at(stream, base + offset), SUPER)
            if record and record[:2] == (b"DNF2", 2):
                return True
    return False


def has_core(template):
    if not has_v2(template):
        return False
    entries = {(item["parent"], item["name"]): item for item in inspect(template)["entries"]}
    return (2, "SELF.TXT") in entries and entries.get((1, "CORE"), {}).get("id") == 2


def upgrade_unified(template, source, output, total_sectors):
    """Migrate both old catalogs without retaining a v1 filesystem in the new image."""
    _, files = contents(template)
    uses_v2 = has_v2(source)
    if uses_v2:
        previous, old = contents(source)
        serial = previous["serial"] % 0xffff + 1
    else:
        old, serial = {}, 0x6202
    with source.open("rb") as original:
        original.seek(dnfs.IDE_BASE * BLOCK)
        v1 = original.read(dnfs.BLOCKS * BLOCK)
    if v1[:4] == b"DNFS" or v1[BLOCK:BLOCK + 4] == b"DNFS":
        legacy = dnfs.inspect(v1, 1)
        for name, item in legacy["files"].items():
            if not item["flags"]:
                old.setdefault("USER/DOCS/" + name, item["payload"])
        for slot in range(2, 6):
            state = v1[slot * BLOCK:(slot + 1) * BLOCK]
            if any(state):
                old.setdefault(f"SYSTEM/CONFIG/STATE{slot}.BIN", state)
    elif not uses_v2:
        raise ValueError("Source has neither a valid v1 catalog nor a DNFS v2 volume")

    saved = "BACKUP/PREV"
    for suffix in range(1, 10):
        if saved not in old and saved not in files:
            break
        saved = f"BACKUP/PREV{suffix}"
    if saved in old or saved in files:
        raise ValueError("No unused backup directory for conflicting files")
    moved = set()
    for path in sorted(old, key=lambda name: name.count("/")):
        body = old[path]
        parts = path.split("/")
        parent_preserved = any("/".join(parts[:depth]) in moved for depth in range(1, len(parts)))
        if not parent_preserved and (path not in files or files[path] == body):
            files[path] = body
            continue
        moved.add(path)
        for depth in range(1, len(parts)):
            files.setdefault(saved + "/" + "/".join(parts[:depth]), None)
        files[saved] = None
        files[saved + "/" + path] = body

    with image_copy(source, output) as (out, temporary), template.open("rb") as kernel:
        out.write(kernel.read(BASE * BLOCK))
        initialize(out, total_sectors - BASE, tree_entries(files), serial=serial)
        out.flush()
        report = inspect(temporary)
    return report


def migrate(template, source, output, total_sectors):
    """Preserve the source's v1 volume and populate its user files in a new v2."""
    if has_core(template):
        return upgrade_unified(template, source, output, total_sectors)
    with template.open("rb") as image:
        prefix = image.read(BASE * BLOCK)
    if len(prefix) != BASE * BLOCK:
        raise ValueError("Template does not contain the complete system area")
    with source.open("rb") as image:
        image.seek(dnfs.IDE_BASE * BLOCK)
        old = image.read(dnfs.BLOCKS * BLOCK)
    if len(old) != dnfs.BLOCKS * BLOCK:
        raise ValueError("Source is missing its complete v1 volume")
    v1 = dnfs.inspect(old, 1)
    entries = [(0, name, f["payload"]) for name, f in v1["files"].items() if not f["flags"]]
    v2_sectors = total_sectors - BASE
    if v2_sectors < 128 or total_sectors > MAX_LBA:
        raise ValueError("The requested image has insufficient space or exceeds LBA28")
    with output.open("xb") as target:
        target.write(prefix)
        target.seek(dnfs.IDE_BASE * BLOCK)
        target.write(old)
        initialize(target, v2_sectors, entries, serial=0x6202)
    return inspect(output)


def add_layout(image, previous, a2_assets=None):
    """Update only the private migration copy. Keep every original file extent."""
    add_entries(image, previous, layout.contents(a2_assets))


def add_entries(image, previous, contents):
    """Add paths to a copy of an existing volume, preserving live and backup extents."""
    serial, slots, used, sectors = (previous[k] for k in
                                   ("serial", "slots", "initialized", "sectors"))
    active = {(e["parent"], e["name"]): e for e in previous["entries"]}
    occupied = []
    minimum = 2 + 2 * slots
    for index in range(1, used + 1):
        for entry in record_copies(image, serial, index, used, minimum, sectors):
            if entry and entry[4] == FILE and entry[7]:
                occupied.append((entry[6], entry[6] + (entry[7] + BLOCK - 1) // BLOCK))
    occupied.sort()
    paths = {"": 0}
    for path, payload in contents.items():
        prefix, _, name = path.rpartition("/")
        parent = paths[prefix]
        kind = DIRECTORY if payload is None else FILE
        same = active.get((parent, name))
        if same:
            if same["kind"] != kind:
                raise ValueError(f"Existing object conflicts with {path}")
            paths[path] = same["id"]
            continue
        legacy = active.get((0, "ДОКИ")) if path == "USER/DOCS" else None
        if legacy and legacy["kind"] == DIRECTORY:
            index = legacy["id"]
            old = choose(*record_copies(image, serial, index, used, minimum, sectors), 3)
            generation = (old[3] + 1) & 0xffff
        else:
            used += 1
            if used > slots:
                raise ValueError(f"No free catalog slot for {path}")
            index, generation = used, 1
        size = len(payload) if payload else 0
        start, checksum = 0, 0xffff
        if size:
            count = (size + BLOCK - 1) // BLOCK
            start = minimum
            for first, last in occupied:
                if start + count <= first:
                    break
                start = max(start, last)
            if start + count > sectors:
                raise ValueError(f"No free disk space for {path}")
            occupied.append((start, start + count))
            occupied.sort()
            image.seek((BASE + start) * BLOCK)
            image.write(payload)
            checksum = crc_hqx(payload, 0xffff)
        encoded = record(serial, index, generation, kind, parent, start, size, name, checksum)
        image.seek((BASE + 2 * index) * BLOCK)
        image.write(encoded * 2)
        paths[path] = index
    new_generation = (previous["generation"] + 1) & 0xffff
    image.seek(BASE * BLOCK)
    image.write(superblock(serial, new_generation, slots, used, sectors) * 2)


def template_card_files(template):
    entries = inspect(template)["entries"]
    parent = 0
    for name in ("APPS", "A2PICO"):
        folder = next((e for e in entries if e["parent"] == parent and e["name"] == name
                       and e["kind"] == DIRECTORY), None)
        if not folder:
            return {}
        parent = folder["id"]
    assets = {}
    with template.open("rb") as stream:
        for name, _, size in layout.A2_FILES:
            item = next((e for e in entries if e["parent"] == parent and e["name"] == name), None)
            if item:
                if item["kind"] != FILE or item["size"] != size:
                    raise ValueError(f"Invalid A2PICO resource in template: {name}")
                stream.seek((BASE + item["start"]) * BLOCK)
                assets[name] = stream.read(size)
    return assets


def upgrade(template, source, output, organize=False):
    """Install the new system extents into a copy of an existing DNFS v1/v2 image."""
    if not template.is_file() or not source.is_file():
        raise ValueError("Template and source must be regular image files")
    if output.exists():
        raise FileExistsError(output)
    if has_core(template):
        return upgrade_unified(template, source, output, source.stat().st_size // BLOCK)
    v1_start = dnfs.IDE_BASE * BLOCK
    v1_end = v1_start + dnfs.BLOCKS * BLOCK
    with template.open("rb") as image:
        system = image.read(BASE * BLOCK)
    if len(system) != BASE * BLOCK or system[v1_end:v1_end + 4] != b"KIDX":
        raise ValueError("Template must contain the revision 2 kernel module index")
    expected = inspect(source)
    temporary = None
    try:
        with source.open("rb") as original, NamedTemporaryFile(
                dir=output.parent, prefix=f".{output.name}.", delete=False) as target:
            temporary = Path(target.name)
            original.seek(v1_start)
            v1 = original.read(v1_end - v1_start)
            dnfs.inspect(v1, 1)
            target.write(system[:v1_start])
            target.write(v1)
            target.write(system[v1_end:])
            original.seek(BASE * BLOCK)
            copyfileobj(original, target)
            target.flush()
            if inspect(temporary) != expected:
                raise ValueError("Data volume changed while the source image was copied")
            if organize:
                add_layout(target, expected, template_card_files(template))
            target.flush()
            os.fsync(target.fileno())
        actual = inspect(temporary)
        if not organize and actual != expected:
            raise ValueError("Data volume changed while the source image was copied")
        if organize:
            current = {entry["id"]: entry for entry in actual["entries"]}
            if any(current.get(entry["id"]) != entry for entry in expected["entries"]
                   if not (entry["name"] == "ДОКИ" and entry["kind"] == DIRECTORY and not entry["parent"])):
                raise ValueError("An original file or directory changed unexpectedly")
        os.link(temporary, output)
        return actual
    finally:
        if temporary:
            temporary.unlink()


@contextmanager
def image_copy(source, output):
    if not source.is_file():
        raise ValueError("Use a regular source image")
    if output.exists():
        raise FileExistsError(output)
    temporary = None
    try:
        with NamedTemporaryFile(dir=output.parent, prefix=f".{output.name}.", delete=False) as out:
            temporary = Path(out.name)
            yield out, temporary
            out.flush()
            os.fsync(out.fileno())
        os.link(temporary, output)
    finally:
        if temporary:
            temporary.unlink()


def repair(source, output):
    """Repair missing CRC-protected copies in a separate image after full verification."""
    before = inspect(source)
    serial, slots, used, sectors = (before[k] for k in ("serial", "slots", "initialized", "sectors"))
    with image_copy(source, output) as (out, temporary), source.open("rb") as image:
        copyfileobj(image, out)
        out.flush()
        if inspect(temporary) != before:
            raise ValueError("Source changed while it was copied")
        for i in before["recovered_superblocks"]:
            raw = read_at(out, BASE + (i ^ 1))
            out.seek((BASE + i) * BLOCK)
            out.write(raw)
        for slot in before["recovered_slots"]:
            entries = record_copies(out, serial, slot, used, 2 + 2 * slots, sectors)
            missing = entries.index(None)
            raw = read_at(out, BASE + 2 * slot + (missing ^ 1))
            out.seek((BASE + 2 * slot + missing) * BLOCK)
            out.write(raw)
        out.flush()
        after = inspect(temporary)
        if (after["recovered_slots"] or after["recovered_superblocks"] or
                after["entries"] != before["entries"]):
            raise ValueError("Repair did not preserve every active entry")
    return after


def format_copy(source, output):
    """Create a new DNFS v2 volume and leave the entire original image available."""
    if not source.is_file() or source.stat().st_size % BLOCK:
        raise ValueError("Use a regular, sector-aligned source image")
    sectors = source.stat().st_size // BLOCK - BASE
    with source.open("rb") as image:
        kernel = image.read(BASE * BLOCK)
    if len(kernel) != BASE * BLOCK or kernel[(dnfs.IDE_BASE + dnfs.BLOCKS) * BLOCK:][:4] != b"KIDX":
        raise ValueError("Source lacks a complete NEODIA system area")
    if has_core(source):
        previous, old = contents(source)
        core = {path.rsplit("/", 1)[-1]: body for path, body in old.items()
                if path.startswith("SYSTEM/CORE/") and body is not None}
        music = {path.rsplit("/", 1)[-1]: body for path, body in old.items()
                 if path.startswith("USER/MUSIC/") and body is not None and
                 path.rsplit("/", 1)[-1] in ("AXELF.MID", "ENTERTNR.MID", "MONDAY.MOD", "ASM94INV.MOD")}
        entries = layout.entries(template_card_files(source), music, core)
        # The bundled game belongs to the release and is bound to this kernel.
        if old.get("GAMES/CERTIS.DNX"):
            games = next(i for i, entry in enumerate(entries, 1) if entry == (0, "GAMES", None))
            entries.append((games, "CERTIS.DNX", old["GAMES/CERTIS.DNX"]))
        serial = previous["serial"] % 0xffff + 1
    else:
        dnfs.inspect(kernel[dnfs.IDE_BASE * BLOCK:], 1)
        entries = layout.entries()
        try:
            serial = inspect(source)["serial"] % 0xffff + 1
        except ValueError:
            serial = 0x6203
    with image_copy(source, output) as (out, temporary):
        out.write(kernel)
        initialize(out, sectors, entries, serial=serial)
        out.flush()
        result = inspect(temporary)
    return result


def upgrade_fd(template, source, output):
    """Copy the data disk with a matching boot sector and unchanged catalog/data."""
    if not template.is_file() or not source.is_file():
        raise ValueError("Use regular floppy images")
    with image_copy(source, output) as (out, _), template.open("rb") as boot, source.open("rb") as old:
        boot_data = boot.read(BLOCK)
        original = old.read(dnfs.FD_BLOCKS * BLOCK + 1)
        if len(boot_data) != BLOCK or len(original) != dnfs.FD_BLOCKS * BLOCK:
            raise ValueError("Expected a complete NEODIA floppy image")
        if has_v2(source, FD_BASE):
            inspect(source, FD_BASE)
        elif has_v2(template, FD_BASE):
            legacy = dnfs.inspect(original[BLOCK:], 2)
            files = []
            for name, item in legacy["files"].items():
                payload = item["payload"]
                if payload.startswith(b"DNEX") and len(payload) >= 24 and payload[20] & 8:
                    raise ValueError("Rebuild the streaming DNEX package against the new kernel")
                files.append((0, name, payload))
            fd_image(out, boot_data, files, serial=legacy["serial"])
            return {"output": str(output), "filesystem": "DNFS v2", "files": len(files)}
        else:
            dnfs.inspect(original[BLOCK:], 2)
        out.write(boot_data)
        out.write(original[BLOCK:])
    return {"output": str(output), "data_sectors_unchanged": dnfs.FD_BLOCKS - 1}


def pack_certis(system, game, output):
    if output.exists():
        raise FileExistsError(output)
    payload = game.read_bytes()
    if len(payload) < 24 or payload[:4] != b"DNEX" or len(payload) % BLOCK:
        raise ValueError("Expected a complete sector-aligned Certis DNEX package")
    text, data = struct.unpack_from("<HH", payload, 8)
    rights, crc = struct.unpack_from("<HH", payload, 20)
    if not rights & 8 or 24 + text + data >= len(payload) or crc_hqx(payload[24:24 + text + data], 0xffff) != crc:
        raise ValueError("The Certis launcher or its streaming rights are invalid")
    cf = system / "NEODIA.img"
    floppy = system / "NEODIA-DATA.dsk"
    before = inspect(cf)
    _, fd_files = contents(floppy, FD_BASE)
    with floppy.open("rb") as stream:
        boot = stream.read(BLOCK)
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent, prefix=".certis-") as work:
        stage = Path(work) / "package"
        stage.mkdir()
        with cf.open("rb") as source, (stage / cf.name).open("w+b") as target:
            copyfileobj(source, target)
            add_entries(target, before, {"GAMES": None, "GAMES/CERTIS.DNX": payload})
        fd_files["CERTIS.DNX"] = payload
        with (stage / floppy.name).open("wb") as stream:
            fd_image(stream, boot, tree_entries(fd_files), serial=0xc373)
        (stage / "CERTIS.DNX").write_bytes(payload)
        (stage / "build.json").write_bytes((system / "build.json").read_bytes())
        new_cf, cf_files = contents(stage / cf.name)
        _, new_fd = contents(stage / floppy.name, FD_BASE)
        if cf_files["GAMES/CERTIS.DNX"] != payload or new_fd["CERTIS.DNX"] != payload:
            raise ValueError("The integrated game differs from its native package")
        stage.rename(output)
    return {"images": [cf.name, floppy.name], "certis_bytes": len(payload), "cf_entries": len(new_cf["entries"])}


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    check = commands.add_parser("inspect")
    check.add_argument("image", type=Path)
    check.add_argument("--fd0", "--fd1", dest="floppy", action="store_true")
    copy = commands.add_parser("migrate")
    copy.add_argument("--template", required=True, type=Path)
    copy.add_argument("--source", required=True, type=Path)
    copy.add_argument("--output", required=True, type=Path)
    copy.add_argument("--sectors", type=int, required=True)
    update = commands.add_parser("upgrade")
    update.add_argument("--template", required=True, type=Path)
    update.add_argument("--source", required=True, type=Path)
    update.add_argument("--output", required=True, type=Path)
    update.add_argument("--organize", action="store_true",
                        help="Install the standard layout in the new image")
    update_fd = commands.add_parser("upgrade-fd")
    update_fd.add_argument("--template", required=True, type=Path)
    update_fd.add_argument("--source", required=True, type=Path)
    update_fd.add_argument("--output", required=True, type=Path)
    game = commands.add_parser("pack-certis")
    for name in ("system", "game", "output"):
        game.add_argument("--" + name, required=True, type=Path)
    for name in ("repair", "format"):
        operation = commands.add_parser(name)
        operation.add_argument("--source", required=True, type=Path)
        operation.add_argument("--output", required=True, type=Path)
        operation.add_argument("--confirm", required=True, action="store_true")
    args = parser.parse_args()
    if args.command == "inspect":
        report = inspect(args.image, FD_BASE if args.floppy else BASE)
    elif args.command == "migrate":
        report = migrate(args.template, args.source, args.output, args.sectors)
    elif args.command == "upgrade":
        report = upgrade(args.template, args.source, args.output, organize=args.organize)
    elif args.command == "upgrade-fd":
        report = upgrade_fd(args.template, args.source, args.output)
    elif args.command == "pack-certis":
        report = pack_certis(args.system, args.game, args.output)
    elif args.command == "repair":
        report = repair(args.source, args.output)
    else:
        report = format_copy(args.source, args.output)
    print(json.dumps(report, indent=2))
