#!/usr/bin/env python3
"""Build a freestanding PDP-11 guest and create a fresh Neon IDE image."""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess

import dnfs
import dnfs2
import fuzix_music
import language
import apps
import layout
import intents
import spelling
from splash_art import write_boot_title
from panel_art import write_panel_art

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_TOOLS = ROOT.parent / "neon/fuzix-toolchain/install/bin"
DEFAULT_RELEASE = ROOT / "build/neodia-0.6-cards"
SECTOR = 512
KERNEL_LBA = 513
KERNEL_LIMIT = 91
IDE_SECTORS = 1024
MODULE_LBA = dnfs.IDE_BASE + dnfs.BLOCKS
MODULE_EXTRA_LBA = 144
MODULE_BYTES = 8192
MODULE_FOOTER = struct.Struct("<4sHHIHH")
MODULE_INDEX = struct.Struct("<4sHH")


def universal_boot(work, service=False):
    """Build the FD0 loader independently of the CF kernel and its checksum."""
    work = Path(work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    prefix = toolchain()
    obj, elf = work / "fd0.o", work / "fd0.aout"
    run(prefix + "gcc", "-m45", "-Iinclude", "-DUNIVERSAL_FD0", *(["-DDISK_SERVICE"] if service else []), "-c", "boot/sector.S", "-o", obj)
    run(prefix + "ld", "-N", "-Ttext", "0", "-o", elf, obj)
    run(prefix + "objcopy", "-O", "binary", elf, work / "fd0.bin")
    (work / "fd0.symbols").write_bytes(run(prefix + "nm", "-n", elf))
    boot = (work / "fd0.bin").read_bytes()
    if len(boot) > SECTOR or boot[2:6] != b"UFD1":
        raise ValueError(f"Invalid universal FD0 loader ({len(boot)} bytes)")
    return boot.ljust(SECTOR, b"\0")


def run(*args):
    return subprocess.check_output(args, cwd=ROOT)


def toolchain():
    configured = os.environ.get("PDP11_PREFIX")
    if configured:
        return configured
    if shutil.which("pdp11-aout-gcc"):
        return "pdp11-aout-"
    return str(DEFAULT_TOOLS / "pdp11-aout-")


def neon_header():
    # Legacy 3F ROM partition table, one bootable HD0 starting at cylinder 1.
    # The layout is independent of the DNFS format.
    header = bytearray(SECTOR)
    struct.pack_into("<7H", header, 336, 32, 16, 2, IDE_SECTORS, 0, 0, 0)
    struct.pack_into("<10H", header, 350, 0o50001, 1, 0, 16, 0, 32, 0, 0, 512, 0)
    struct.pack_into("<H", header, 510, 0o123456)
    return header


def ide_image(boot, kernel):
    count = (len(kernel) + SECTOR - 1) // SECTOR
    if len(boot) > SECTOR or not 1 <= count <= KERNEL_LIMIT:
        raise ValueError(f"Boot sector {len(boot)} bytes, kernel {len(kernel)} bytes")
    boot = bytearray(boot.ljust(SECTOR, b"\0"))
    kernel = kernel.ljust(count * SECTOR, b"\0")
    checksum = sum(word for (word,) in struct.iter_unpack("<H", kernel)) & 0xFFFF
    struct.pack_into("<HHH", boot, 2, count, checksum, KERNEL_LBA)
    image = bytearray(IDE_SECTORS * SECTOR)
    image[:SECTOR] = neon_header()
    start = KERNEL_LBA * SECTOR
    image[start - SECTOR:start] = boot
    image[start:start + len(kernel)] = kernel
    return image


def generate_font(path):
    glyphs = {}
    for line in (ROOT / "data/font.txt").read_text().splitlines():
        if not line or line.startswith("# DN "):
            continue
        glyph, *rows = line.split()
        if rows[0].startswith("="):
            glyphs[glyph] = glyphs[rows[0][1:]]
            continue
        frame = glyph in "─│┌┐└┘┼"
        width = 8 if frame else 6 if any(int(row, 16) >= 32 for row in rows) else 5
        glyphs[glyph] = [int(f"{int(row, 16):0{width}b}"[::-1], 2) << (not frame) for row in rows]
    shapes = list(dict.fromkeys([(0,) * 8, *map(tuple, glyphs.values())]))
    with path.open("w", encoding="ascii") as out:
        out.write('#include "neon.h"\nconst u8 dn_font[][8] = {\n')
        for rows in shapes:
            # Prepack the six visible bits consumed by the VM1 row renderer.
            out.write(f"    {{{', '.join(str((pixel >> 1) & 63) for pixel in rows)}}},\n")
        out.write("};\nconst u8 dn_glyph[256] = {\n")
        for glyph, rows in glyphs.items():
            # Two display-only slots for the Russian angle quotation marks.
            code = {"«": 0xfa, "»": 0xfb}.get(glyph)
            if code is None:
                code = glyph.encode("cp866")[0]
            out.write(f"    [{code}] = {shapes.index(tuple(rows))},\n")
        out.write("};\n")


def driver_packages():
    for entry in json.loads((ROOT / "data/drivers.json").read_text()):
        identity, word, reply = [entry[key].encode("cp866") for key in ("id", "word", "reply")]
        if any(len(value) >= limit for value, limit in zip((identity, word, reply), (12, 16, 40))):
            raise ValueError(f"Driver strings exceed field width: {entry['file']}")
        payload = struct.pack("<4s7H2B12s16s40s", b"DNDV", 1,
                              int(entry["start"], 8), int(entry["end"], 8), 0, 0,
                              0x4132, entry["min_version"], 1, 2, identity, word, reply)
        yield entry["file"], 5, 0, payload


def symbol_table(prefix, path):
    return {name: int(value, 16) for value, _, name in
            (line.split(maxsplit=2) for line in run(prefix + "nm", "-n", path).decode().splitlines())
            if len(value) == 8}


def kernel_key(version):
    digest = sha256(version.encode())
    for name in ("ai", "apps", "boot", "data", "drivers", "include", "kernel", "modules", "services", "tools", "sdk"):
        for path in sorted((ROOT / name).glob("*")):
            if path.suffix in (".S", ".c", ".h", ".ld", ".json", ".txt", ".py", ".bin"):
                digest.update(path.relative_to(ROOT).as_posix().encode() + b"\0")
                digest.update(path.read_bytes())
    return int.from_bytes(digest.digest()[:4], "little")


def pack_module(prefix, flags, work, libgcc, key, slot, source):
    entry_obj = work / "module_entry.o"
    obj, linked, raw = (work / f"{source.stem}.{ext}" for ext in ("o", "aout", "bin"))
    run(prefix + "gcc", *flags, "-c", ROOT / "kernel/module_entry.S", "-o", entry_obj)
    run(prefix + "gcc", *flags, "-c", source, "-o", obj)
    objects = [entry_obj, obj]
    if source.stem == "argon_net":
        clock = work / "net_clock.o"
        run(prefix + "gcc", *flags, "-c", ROOT / "modules/net_clock.c", "-o", clock)
        objects.append(clock)
    if source.stem == "diagnostics":
        driver = work / "registry.o"
        run(prefix + "gcc", *flags, "-c", ROOT / "drivers/registry.c", "-o", driver)
        objects.append(driver)
    run(prefix + "ld", "-N", "-T", ROOT / "kernel/module.ld",
        "--just-symbols=" + str(work / "kernel.aout"), "-Map", linked.with_suffix(".map"),
        "-o", linked, *objects, libgcc)
    run(prefix + "objcopy", "-O", "binary", linked, raw)
    # load() zeroes the verified footer and the rest of the UR6 bank.
    # Omit only terminal zeroes; the linker still checks full runtime size.
    content = raw.read_bytes().rstrip(b"\0")
    size = (len(content) + MODULE_FOOTER.size + SECTOR - 1) // SECTOR * SECTOR
    if size > MODULE_BYTES:
        raise ValueError(f"Module {source} is {len(content)} bytes, limit {MODULE_BYTES - MODULE_FOOTER.size}")
    footer = MODULE_FOOTER.pack(b"KMOD", slot, 1, key, 0, 0)
    complete = bytearray(content.ljust(size - MODULE_FOOTER.size, b"\0") + footer)
    struct.pack_into("<H", complete, size - 2, dnfs.crc_hqx(complete[:-2], dnfs.CRC_START))
    return complete


def store_modules(system, modules, extra_start=MODULE_EXTRA_LBA):
    """Pack KIDX modules, including the former v1 area after the kernel.
    LBA 513..603 is reserved even when the current kernel is shorter.
    """
    extents = [[MODULE_LBA+1, IDE_SECTORS], [extra_start, KERNEL_LBA-1],
               [KERNEL_LBA+KERNEL_LIMIT, MODULE_LBA]]
    index = bytearray(SECTOR)
    MODULE_INDEX.pack_into(index, 0, b"KIDX", 1, len(modules))
    # Place large banks first. KIDX remains indexed by the original module
    # number. Backtrack over the three allowed regions if a hole is too small.
    from functools import lru_cache
    order=sorted(range(len(modules)), key=lambda k:-len(modules[k]))
    @lru_cache(None)
    def fit(pos, space):
        if pos==len(order):
            return ()
        need=len(modules[order[pos]])//SECTOR
        for i,n in enumerate(space):
            if n<need or n in space[:i]:
                continue
            tail=fit(pos+1,space[:i]+(n-need,)+space[i+1:])
            if tail is not None:
                return (i,)+tail
        return None
    space=tuple(b-a for a,b in extents)
    if sum(map(len,modules))>sum(space)*SECTOR:
        raise ValueError("Module area capacity exceeded")
    plan=fit(0,space)
    if plan is None:
        raise ValueError("Cannot place all modules in the three extents")
    for slot,area in zip(order,plan):
        payload=modules[slot]
        sectors = len(payload) // SECTOR
        if not 1 <= sectors <= 16 or len(payload) % SECTOR:
            raise ValueError("Invalid bank size")
        first=extents[area][0]
        extents[area][0]+=sectors
        if any(system[first*SECTOR:(first+sectors)*SECTOR]):
            raise ValueError("Module overlaps another disk structure")
        struct.pack_into("<HH", index, MODULE_INDEX.size + 4 * slot, first, sectors)
        system[first * SECTOR:(first + sectors) * SECTOR] = payload
    struct.pack_into("<H", index, SECTOR - 2, dnfs.crc_hqx(index[:-2], dnfs.CRC_START))
    system[MODULE_LBA * SECTOR:(MODULE_LBA + 1) * SECTOR] = index


def install_modules(system, prefix, flags, work, libgcc, key, names):
    modules = [pack_module(prefix, flags, work, libgcc, key, slot, ROOT / "modules" / f"{name}.c")
               for slot, name in enumerate(names)]
    store_modules(system, modules)
    memory_report(work, names, modules)


def memory_report(work, names, modules):
    """Report linked RAM including BSS, separately from the packed disk payloads."""
    symbols = {name: int(addr, 16) for addr, _, name in
               (line.split(maxsplit=2) for line in (work / "kernel.symbols").read_text().splitlines())
               if len(addr) == 8}
    floor = symbols["__stack_floor"]
    disk_bytes = (work / "kernel.bin").stat().st_size
    budget = {
        "resident_bytes": symbols["_bss_end"] - symbols["_start"],
        "resident_free_bytes": symbols["__stack_rescue"] - symbols["_bss_end"],
        "guard_bytes": floor - symbols["__stack_guard"],
        "rescue_bytes": symbols["__stack_guard"] - symbols["__stack_rescue"],
        "stack_bytes": symbols["__stack_top"] - floor,
        "kernel_image_bytes": disk_bytes,
        "kernel_image_free_bytes": KERNEL_LIMIT * SECTOR - disk_bytes,
        "module_sectors_available": IDE_SECTORS - MODULE_LBA - 1 + KERNEL_LBA - 1 - MODULE_EXTRA_LBA + MODULE_LBA - KERNEL_LBA - KERNEL_LIMIT,
        "modules": {},
    }
    for name, payload in zip(names, modules):
        layout = (work / f"{name}.map").read_text()
        end = int(re.search(r"0x([0-9a-fA-F]+)\s+_module_end =", layout)[1], 16)
        used = end - symbols["__stack_top"]
        budget["modules"][name] = dict(bytes=used, free_bytes=MODULE_BYTES - MODULE_FOOTER.size - used,
                                        sectors=len(payload) // SECTOR)
    budget["module_sectors_used"] = sum(item["sectors"] for item in budget["modules"].values())
    (work.parent / "memory.json").write_text(json.dumps(budget, indent=2) + "\n")


def native_program(prefix, flags, work, name, rights, source=None):
    stem = name.lower()
    obj, linked, raw = (work / f"{stem}.{ext}" for ext in ("o", "aout", "bin"))
    run(prefix + "gcc", *flags, "-c", source or ROOT / "apps" / f"{stem}.S", "-o", obj)
    run(prefix + "ld", "-N", "-T", ROOT / "apps/native.ld", "-o", linked, obj)
    run(prefix + "objcopy", "-O", "binary", linked, raw)
    symbols = symbol_table(prefix, linked)
    base, stack = 0xc018, 256
    text = symbols["_text_end"] - base
    data = symbols["_data_end"] - symbols["_text_end"]
    bss = symbols["_image_end"] - symbols["_data_end"]
    entry = symbols["_app_main"] - base
    payload = raw.read_bytes()
    if len(payload) != text + data or not 0 <= entry < text or base + text + data + bss + stack > 0xe000:
        raise ValueError(f"Invalid native executable layout for {name}")
    header = struct.pack("<4s10H", b"DNEX", 1, 1, text, data, bss, entry, stack, 1, rights, 0)
    return f"{name}.DNX", dnfs.TYPES["app"], 0, header + payload


def tour_text(path):
    messages = json.loads((ROOT / "data/tour.json").read_text())
    lines = []
    for key, message in messages.items():
        payload = message.replace("—", "-").replace("–", "-").encode("cp866")
        if len(payload) > 96:
            raise ValueError(f"Native output message {key} is too long")
        lines.append(f"#define TOUR_{key} " + ",".join(map(str, payload)))
        if key in ("RESOURCES", "VOLUME"):
            name = "RES" if key == "RESOURCES" else "VOL"
            field = b"000000000" if key == "VOLUME" else b"00000"
            first = payload.index(field)
            lines.append(f"#define TOUR_{name}_FIRST {first}")
            lines.append(f"#define TOUR_{name}_SECOND {payload.index(b'00000', first + len(field))}")
        if key == "RUNNING":
            lines.append(f"#define TOUR_RUNNING_AT {payload.index(b'00000')}")
    path.write_text("\n".join(lines) + "\n")


def build(output, bank_probe=False, cf_sectors=16_384, a2_project=None, fuzix_image=None, prince=None, playlist=None, songs=None):
    output.mkdir(parents=True, exist_ok=True)
    work = output / "build"
    work.mkdir(exist_ok=True)
    prefix = toolchain()
    gcc = prefix + "gcc"
    ld = prefix + "ld"
    version = run(gcc, "--version").decode().splitlines()[0]
    libgcc = run(gcc, "-print-libgcc-file-name").decode().strip()
    originals = fuzix_music.extract(fuzix_image) if fuzix_image and not bank_probe else {}
    music = {}
    if bool(playlist) != bool(songs):
        raise ValueError("Use --playlist and --songs together")
    if playlist and not bank_probe:
        for name, source in json.loads(playlist.read_text()).items():
            if Path(source).name != source or not dnfs.FILENAME.fullmatch(name) or not name.endswith(".MID"):
                raise ValueError(source)
            body = (songs / source).read_bytes()
            if not body.startswith(b"MThd") or len(body) < 14:
                raise ValueError(source)
            music[name] = body
    if music.keys() & originals.keys():
        raise ValueError("Playlist and FUZIX names overlap")
    music.update(originals)
    # Only ship measured durations for known files. No dependency on a host
    # audio decoder when rebuilding from the supplied track catalog.
    durations = json.loads((ROOT / "data/track_lengths.json").read_text())
    with (work / "track_lengths.h").open("w") as table:
        table.write("static const struct { u32 bytes; u16 crc, seconds; } lengths[] = {\n")
        for body in music.values():
            ms = durations.get(sha256(body).hexdigest(), 0)
            if 500 <= ms < 3600000:
                table.write("    {%dUL, %d, %d},\n" % (len(body), dnfs.crc_hqx(body, 65535), (ms+500)//1000))
        table.write("    {0,0,0}\n};\n")
    flags = [
        "-m45", "-msoft-float", "-Os", "-ffreestanding", "-fno-builtin",
        "-fno-delete-null-pointer-checks", "-fexec-charset=CP866", "-funsigned-char",
        "-Wall", "-Wextra", "-Werror", "-Iinclude", "-I" + str(work),
    ]
    run(gcc, *flags, "-c", "boot/sector.S", "-o", work / "sector.o")
    run(ld, "-N", "-Ttext", "0", "-o", work / "sector.aout", work / "sector.o")
    generate_font(work / "font.c")
    names = json.loads((ROOT / "data/names.json").read_text())
    if any(not dnfs.FILENAME.fullmatch(name) for pair in names.items() for name in pair):
        raise ValueError("Invalid name in data/names.json")
    aliases = "\n".join(f'    {{"{old}", "{new}"}},' for old, new in names.items())
    (work / "file_names.h").write_text("static const char *const file_aliases[][2] = {\n" + aliases + "\n};\n")
    key = kernel_key(version)
    (work / "module_key.h").write_text(f"#define MODULE_KEY 0x{key:08x}UL\n")
    lexicon, extra, lemmas, rules, word_count, lemma_count = language.compile_language(ROOT, work / "lex_ids.h")
    from wordbank import reference, morphology
    morphology(ROOT/"data/morph.tsv",work/"morph_data.h")
    reference(ROOT/'data/neon-reference.txt',work/'topics.h')
    intent_words = spelling.meanings(ROOT / "data", work)
    correction_forms = spelling.generate(ROOT / "data", work)
    intents.help_pages(ROOT / "data/help.txt", work / "help_pages.h")
    phrase_count = intents.generate(ROOT / "data/intents.txt", work / "intents.h",
                                    separate={"app": work / "app_aliases.h",
                                              "query": work / "queries.h"})
    phrase_count += intents.generate(ROOT / "data/app_intents.txt", work / "app_intents.h")
    with (work / "crc_table.h").open("w") as table:
        table.write("const u16 byte_crc[] = {\n")
        for first in range(0, 256, 8):
            row = [dnfs.crc_hqx(bytes([i]), 0) for i in range(first, first + 8)]
            table.write("    " + ", ".join(map(hex, row)) + ",\n")
        table.write("};\n")
    sources = ["kernel/entry.S", "kernel/bytes.S", "kernel/util.c", "kernel/banks.c"]
    if bank_probe:
        flags.append("-DDN_BANK_PROBE")
        sources.append("tests/bank_probe.c")
    else:
        sources += ["kernel/native_switch.S", "kernel/main.c", "kernel/module.c", "kernel/native.c",
                    "drivers/screen.c", "drivers/row.S", "drivers/input.c",
                    "drivers/clock.c", "drivers/disk.c",
                    "services/editor.c", "services/fs.c", "services/resource_tests.c",
                    "services/state.c", "services/app.c", "services/abi.c",
                    "ai/dialog.c", "ai/language.c", "ai/knowledge.c", work / "font.c"]
    objects = []
    for source in sources:
        obj = work / (Path(source).stem + ".o")
        run(gcc, *flags, "-c", source, "-o", obj)
        objects.append(obj)
    run(ld, "-N", "-T", "kernel/link.ld", "-Map", work / "kernel.map",
        "-o", work / "kernel.aout", *objects, libgcc)

    binaries = {}
    for name in ("sector", "kernel"):
        run(prefix + "objcopy", "-O", "binary", work / f"{name}.aout", work / f"{name}.bin")
        binaries[name] = (work / f"{name}.bin").read_bytes()
        symbols = run(prefix + "nm", "-n", work / f"{name}.aout")
        (work / f"{name}.symbols").write_bytes(symbols)
    system = ide_image(binaries["sector"], binaries["kernel"])
    core = {
        "SELF.TXT": (ROOT / "data/self.txt").read_text().encode("cp866"),
        "LEX.DAT": lexicon,
        "LEMMA.DAT": lemmas,
        "RULE.DAT": rules,
        "HELLO.TXT": (ROOT / "data/hello.txt").read_text().encode("cp866"),
    }
    if extra:
        core["FORMS.DAT"] = extra
    if not bank_probe:
        slides = (ROOT / "data/tour.bin").read_bytes()
        core["TOUR.BIN"] = slides.ljust((len(slides) + SECTOR - 1) // SECTOR * SECTOR, b"\0")
        core["LEARN.BIN"] = (ROOT / "data/learn.bin").read_bytes()
    boot = universal_boot(work)
    with (output / "SERVICE.dsk").open("wb") as maintenance:
        dnfs2.fd_image(maintenance, universal_boot(work / "service", True), [], serial=0xd1f0)
    (work / "du_boot.h").write_text("static const u8 loader[512]={" + ",".join(map(str,boot)) + "};\n")
    lesson = None
    native_apps = []
    if not bank_probe:
        write_boot_title(work / "boot_title_art.h")
        write_panel_art(ROOT / "data/panel-icons.json", work / "panel_art.h")
        install_modules(system, prefix, flags, work, libgcc, key,
                        ("native_tasks", "volume2", "browser", "notepad", "diagnostics", "gallery",
                         "grammar", "window", "snake", "manager", "text_window", "files_window",
                         "splash", "programs", "script_window", "fs_layout", "app_registry",
                         "system_tools", "calculator", "tree_copy", "bitmap", "archive_ui",
                         "archive_pack", "archive_unpack", "a2pico", "argon", "panel",
                         "phrases", "app_phrases", "help", "music", "argon_net", "spelling", "understand", "search", "learning", "music_dir",
                         "ncc", "ncmeta", "studio", "package", "sdk_video", "sdk_files", "lex_start", "resolve", "context", "book", "desk", "group", "sdk_store", "dialog_io", "coach", "morph", "guide", "plan", "rules", "batch", "goals", "assist", "house", "people", "day", "routine", "meaning", "when", "domestic", "voice", "disk", "disk_view", "disk_draw", "disk_io", "disk_media", "disk_layout", "disk_part"))
        tour_text(work / "tour_text.h")
        lesson = native_program(prefix, flags, work, "LEARN", 7)[3]
        native_apps = [native_program(prefix, flags, work, name, rights)
                       for name, rights in (("COUNT", 1), ("MEMORY", 3), ("TOUR", 7))]
    floppy_files = [
        *apps.compile_apps(ROOT / "data/apps.json"),
        *native_apps,
        *driver_packages(),
        ("SIGNAL.TXT", 1, 0, (ROOT / "data/signal.txt").read_text().encode("cp866")),
    ]
    with (output / "NEODIA.img").open("wb") as disk:
        disk.write(system)
        if not bank_probe:
            assets = {}
            if a2_project:
                for name, path, size in layout.A2_FILES:
                    payload = (a2_project / path).read_bytes()
                    if len(payload) != size:
                        raise ValueError(f"Invalid size of {path}")
                    assets[name] = payload
            if prince:
                if not a2_project:
                    raise ValueError("--prince requires --a2-project for the IIe ROM and font")
                for side, path in zip("AB", prince, strict=True):
                    raw = path.read_bytes()
                    if len(raw) != 35 * 6656 or (b"\xd5\xaa\x96" in raw[:6656]) != (side == "A"):
                        raise ValueError(f"Expected Prince of Persia NIB side {side} at {path}")
                    assets[f"PRINCE{side}.NIB"] = raw
            dnfs2.initialize(disk, cf_sectors - dnfs2.BASE, layout.entries(assets, music, core, lesson, bool(playlist), next(t[3] for t in native_apps if t[0]=="TOUR.DNX")))
    with (output / "NEODIA-DATA.dsk").open("wb") as floppy:
        dnfs2.fd_image(floppy, boot, [(0, name, data) for name, _, _, data in floppy_files])
    manifest = {
        "version": "0.6",
        "milestone": "bank-probe" if bank_probe else "cards",
        "abi_minor": 2,
        "text_rows": 26,
        "text_columns": 62,
        "text_top": 49,
        "text_left": 26,
        "video_pages": 5,
        "console_tas": 2 * 8192 + 4096,
        "ui_cells_arena_offset": 10 * 8192 + 4096,
        "row_scans": 8,
        "boot_bytes": len(binaries["sector"]),
        "fd0_loader": "UFD1",
        "fd0_boot_bytes": (work / "fd0.bin").stat().st_size,
        "ide_sectors": IDE_SECTORS if bank_probe else cf_sectors,
        "kernel_image_bytes": len(binaries["kernel"]),
        "filesystem": "DNFS v2",
        "lexical_forms": word_count, "correction_forms": correction_forms, "intent_words": intent_words, "phrase_variants": phrase_count,
        "lexical_entries": lemma_count,
        "toolchain": version,
    }
    if originals:
        manifest["fuzix_music_sha256"] = {name: sha256(body).hexdigest() for name, body in originals.items()}
    if playlist and music:
        manifest["playlist_sha256"] = {name: sha256(body).hexdigest() for name, body in music.items()}
    (output / "build.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--bank-probe", action="store_true", help="build the guest bank test instead of the shell")
    parser.add_argument("--cf-sectors", type=int, default=16_384, help="sectors in the new IDE image")
    parser.add_argument("--a2-project", type=Path, help="include local Apple IIe ROM, font, ProDOS and Karateka disks")
    parser.add_argument("--prince", type=Path, nargs=2, metavar=("SIDE_A", "SIDE_B"),
                        help="include the two original Prince of Persia NIB sides with --a2-project")
    parser.add_argument("--playlist", type=Path, help="JSON mapping of MIDI disk names to original files, replaces sample tracks")
    parser.add_argument("--songs", type=Path, help="directory containing the original MIDI files")
    parser.add_argument("--fuzix-music", type=Path, help="add all tracks from /usr/share/music of a local FUZIX image")
    args = parser.parse_args()
    default = ROOT / "build/bank-probe" if args.bank_probe else DEFAULT_RELEASE
    build((args.output or default).resolve(), args.bank_probe, args.cf_sectors,
          args.a2_project, args.fuzix_music, args.prince, args.playlist, args.songs)
