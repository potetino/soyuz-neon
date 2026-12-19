#!/usr/bin/env python3
"""Обновление копии CF Союз-Неона 0.6 (DNFS v2). Без --output только проверка."""
import argparse
from binascii import crc_hqx
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import struct
from tempfile import NamedTemporaryFile

import dnfs2

BLOCK = dnfs2.BLOCK
PREFIX = dnfs2.BASE * BLOCK
MISSING = object()
CONFIG = "SYSTEM/CONFIG/"
INDEX = 736


def digest(path):
    h = sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def check_crc(body, name):
    if crc_hqx(body[:-2], 0xffff) != int.from_bytes(body[-2:], "little"):
        raise ValueError(f"Ошибка CRC в {name}")


def check_boot(data):
    """Check the HDD boot header, kernel sum, KIDX and every packed UR6 module."""
    count, expected, start = struct.unpack_from("<3H", data, 512 * BLOCK + 2)
    if start != 513 or not 1 <= count <= 91:
        raise ValueError("Неверное расположение ядра")
    kernel = data[start * BLOCK:(start + count) * BLOCK]
    if sum(w for w, in struct.iter_unpack("<H", kernel)) & 0xffff != expected:
        raise ValueError("Ошибка контрольной суммы ядра")
    table = data[INDEX * BLOCK:(INDEX + 1) * BLOCK]
    check_crc(table, "KIDX")
    tag, version, size = struct.unpack_from("<4sHH", table)
    if (tag, version) != (b"KIDX", 1) or not 1 <= size <= (BLOCK - 10) // 4:
        raise ValueError("Неверный каталог модулей")
    occupied = set()
    keys = set()
    for number in range(size):
        first, count = struct.unpack_from("<HH", table, 8 + 4 * number)
        end = first + count
        if (not 1 <= count <= 16 or not ((144 if size>=73 else 208 if size>=63 else 304) <= first < end <= 512 or 604 <= first < end <= INDEX or INDEX < first < end <= 1024)
                or occupied.intersection(range(first, end))):
            raise ValueError(f"Ошибка размещения модуля {number}")
        occupied.update(range(first, end))
        body = data[first * BLOCK:end * BLOCK]
        check_crc(body, f"модуле {number}")
        tag, slot, version, key = struct.unpack_from("<4sHHI", body, len(body) - 16)
        if (tag, slot, version) != (b"KMOD", number, 1):
            raise ValueError(f"Ошибка заголовка модуля {number}")
        keys.add(key)
    if len(keys) != 1:
        raise ValueError("Смешаны модули разных сборок")


def knowledge(files):
    """Read the same two generations as services/state.c, including wraparound."""
    records = []
    selected = None
    for slot in (4, 5):
        name = CONFIG + f"STATE{slot}.BIN"
        if name not in files:
            continue
        body = files[name]
        if not body or len(body) != BLOCK:
            raise ValueError(f"Повреждена база знаний в {name}")
        check_crc(body, name)
        magic, kind, version, generation, length, schema, revision = struct.unpack_from("<7H", body)
        if (magic, kind, version) != (0x4e44, 0x424b, 1) or (length, schema) not in ((410, 1), (498, 2)):
            raise ValueError(f"Несовместимая база знаний в {name}, формат {schema}, размер {length}")
        item = dict(slot=slot, generation=generation, schema=schema, revision=revision)
        if selected is None or 0 < (generation - selected["generation"]) % 65536 < 32768:
            selected = item
        records.append(item)
    return dict(active=selected, records=records)


def read_image(path):
    if not path.is_file() or path.stat().st_size < PREFIX:
        raise ValueError(f"Требуется обычный файл образа CF 0.6 — {path}")
    with path.open("rb") as stream:
        boot = stream.read(PREFIX)
    check_boot(boot)
    info, files = dnfs2.contents(path)
    if info["recovered_superblocks"] or info["recovered_slots"]:
        raise ValueError(f"Нарушено дублирование каталога DNFS в {path}. Сначала проверьте копию.")
    if not all(k in files and files[k] is None for k in ("SYSTEM", "SYSTEM/CORE", "SYSTEM/CONFIG")):
        raise ValueError(f"В {path} нет системных каталогов DNFS v2")
    return boot, info, files


def merge(base, local, release):
    """Treat absence, an empty file and a directory as three different values."""
    merged, conflicts, saved, updated = {}, [], [], []
    for path in dict.fromkeys((*release, *local, *base)):
        old, user, new = (tree.get(path, MISSING) for tree in (base, local, release))
        protected = path.startswith("SYSTEM/CORE/") or path == "SYSTEM/BOOT.TXT" or (
            path.endswith(".DNX") and (path in base or path in release))
        # Only update unmodified, already-present bundled media. Respect
        # removals (including entire directories), replacements and additions.
        # Never replace a locally installed game with a newly linked binary.
        media = path.split("/", 1)[0] == "GAMES" or any(
            path == root or path.startswith(root + "/") for root in ("USER/MUSIC", "USER/IMAGES"))
        if media and user != new and (user != old or user is MISSING or new is MISSING):
            chosen = user
            saved.append(path)
        elif user == old:
            chosen = new
            if old != new:
                updated.append(path)
        elif user == new:
            chosen = user
        elif old == new and not protected:
            chosen = user
            saved.append(path)
        else:
            conflicts.append(path)
            continue
        if chosen is not MISSING:
            merged[path] = chosen
    for path in merged:
        folder = path.rpartition("/")[0]
        if folder and merged.get(folder, MISSING) is not None:
            conflicts.append(folder)
    return merged, sorted(set(conflicts)), sorted(saved), sorted(updated)


def update(base, source, release, output=None):
    if output is not None and os.path.lexists(output):
        raise FileExistsError(f"Выходной файл уже существует — {output}")
    before, _, previous = read_image(base)
    if not source.is_file():
        raise ValueError("Работать можно только с копией CF в обычном файле")
    original_hash = digest(source)
    current, geometry, local = read_image(source)
    if source.stat().st_size > (dnfs2.BASE + geometry["sectors"]) * BLOCK:
        with source.open("rb") as stream:
            stream.seek((dnfs2.BASE + geometry["sectors"]) * BLOCK)
            if any(stream.read(BLOCK)[:4] == b"DUP2" for _ in range(2)):
                raise ValueError("Карта с дополнительными томами. Обновление только одного тома запрещено.")
    if current != before:
        raise ValueError("Исходная сборка не совпадает с системной областью пользовательской копии")
    boot, _, new = read_image(release)
    # Never treat somebody's saved session or dictionary as a factory default.
    for files in (previous, new):
        for slot in (2, 3, 4, 5):
            if CONFIG + f"STATE{slot}.BIN" in files:
                raise ValueError("В эталонном образе есть пользовательское состояние. Нужен чистый релиз.")
    state = knowledge(local)
    merged, conflicts, saved, updated = merge(previous, local, new)
    report = dict(source_sha256=original_hash, knowledge=state, conflicts=conflicts,
                  kept_local=[name for name in saved if name in local],
                  deleted_locally=[name for name in saved if name not in local],
                  release_changes=updated, written=False)
    if conflicts:
        return report
    if 'AI/DICT/BASE.DIC' in new:
        # Validate the combined quota and both generations before publishing
        # an upgrade, including locally added files in the reserved namespace.
        from kb_backup import MASK, validate
        report["book_after"] = validate({k: v for k, v in merged.items() if MASK.fullmatch(k)})
    entries = list(dnfs2.tree_entries(merged))
    slots, sectors = geometry["slots"], geometry["sectors"]
    used = 2 + 2 * slots + sum((len(body) + BLOCK - 1) // BLOCK for body in merged.values() if body)
    if len(entries) > slots or used > sectors:
        raise ValueError(f"Недостаточно места. Записей {len(entries)}/{slots}, секторов {used}/{sectors}")
    report.update(knowledge_after=knowledge(merged), free_bytes=(sectors - used) * BLOCK,
                  entries=len(entries), free_entries=slots - len(entries))
    if output is None:
        return report
    if shutil.disk_usage(output.parent).free < (dnfs2.BASE + sectors) * BLOCK:
        raise ValueError("Недостаточно места на компьютере для нового образа")
    # No overwrite, even if another process creates output while we are checking.
    with NamedTemporaryFile(dir=output.parent, prefix=".neon-") as out:
        path = Path(out.name)
        out.write(boot)
        dnfs2.initialize(out, sectors, entries, serial=geometry["serial"] % 0xffff + 1, slots=slots)
        out.flush()
        os.fsync(out.fileno())
        new_boot, _, actual = read_image(path)
        if new_boot != boot or actual != merged:
            raise ValueError("Проверка записанного образа не пройдена")
        report["output_sha256"] = digest(path)
        if digest(source) != original_hash:
            raise ValueError("Исходный образ изменился во время обновления")
        os.link(path, output)
    report["written"] = True
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag, help_text in [("base", "чистый предыдущий релиз"), ("source", "копия карты с данными"),
                            ("release", "чистый новый релиз"), ("output", "новое имя выходного образа")]:
        parser.add_argument("--" + flag, type=Path, required=flag != "output", help=help_text)
    try:
        result = update(**vars(parser.parse_args()))
    except (ValueError, OSError) as error:
        parser.error(str(error))
    print(json.dumps(result, indent=2, ensure_ascii=False))
    return 2 if result["conflicts"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
