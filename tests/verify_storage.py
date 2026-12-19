#!/usr/bin/env python3
"""Exercise DNFS v2 and its user tools in NeonBTL on regular-file copies."""

from argparse import ArgumentParser
from pathlib import Path
import json
import os

from verify import HARNESS, ROOT, Neon, Verify, digest
import dnfs2


def contents(disk, name):
    entry = next(e for e in dnfs2.inspect(disk)["entries"] if e["name"] == name)
    with disk.open("rb") as image:
        image.seek((dnfs2.BASE + entry["start"]) * 512)
        return image.read(entry["size"])


def mount(v, n):
    v.boot(n)
    n.ask("файлы", 110)
    v.get(n, "storage-menu", "Файлы CF / Данные")


def notebook(v, harness):
    way, hd, fd = v.images("storage-notepad")
    directory, guide = ("ДОКИ", "СПРАВКА.ТКС") if v.cols != 48 else ("DOCS", "GUIDE.TXT")
    with Neon(way, hd, fd, harness=harness) as n:
        mount(v, n)
        n.ask(f"открой {directory}", 48)
        v.get(n, "storage-subdirectory", f"{guide} {len(contents(hd, guide))} Б")
        n.ask("папка WORK", 30)
        v.get(n, "storage-mkdir", "Папка создана.")
        n.ask("открой WORK", 40)
        n.ask("новый", 65)
        v.get(n, "notepad-new", "Новый текст")
        n.ask("вставь Первая", 20)
        n.press(0x510)
        v.get(n, "notepad-keyboard-next-line", "Строка 2")
        n.ask("вставь Вторая", 20)
        n.ask("строка 1", 15)
        n.ask("замени Проверка", 20)
        n.ask("сохрани как NOTE.TXT", 65)
        v.get(n, "notepad-save-as", "Сохранено NOTE.TXT")
        n.ask("замени Черновик", 20)
        n.press(0x080)
        v.get(n, "notepad-unsaved-confirmation", "Есть правки. Выйти без записи?")
        n.ask("да", 35)
        v.get(n, "notepad-return-to-directory", "Данные / WORK")
        n.ask("переименуй NOTE.TXT KEEP.TXT", 35)
        n.ask("да", 60)
        v.get(n, "storage-rename", "Переименовано.")
        n.ask("удали KEEP.TXT", 28)
        n.ask("да позже", 25)
        v.get(n, "storage-confirmation-requires-exact-answer", "Ответьте да или нет.")
        n.ask("нет", 28)
        v.get(n, "storage-delete-declined", "Отменено.")
        n.ask("копируй KEEP.TXT TEMP.TXT", 115)
        v.get(n, "storage-copy", "Скопировано TEMP.TXT")
        n.ask("удали TEMP.TXT", 30)
        n.ask("да", 45)
        v.get(n, "storage-delete", "Удалено.")
        v.measure_stack(n, "notepad")
    report = dnfs2.inspect(hd)
    assert {directory, "WORK", guide, "KEEP.TXT"} == {e["name"] for e in report["entries"]}
    assert contents(hd, "KEEP.TXT") == "Проверка\nВторая\n".encode("cp866")


def streaming(v, harness):
    way, hd, fd = v.images("storage-stream")
    blob = bytes(range(256)) * 281 + b"DNFS2"
    with hd.open("r+b") as image:
        dnfs2.initialize(image, 15360, [(0, "LONG.BIN", blob)] +
                         [(0, f"ITEM{i:02}.TXT", b"") for i in range(1, 20)])
    with Neon(way, hd, fd, harness=harness) as n:
        mount(v, n)
        n.ask("дальше", 65)
        v.get(n, "storage-catalog-pagination", "ITEM06.TXT")
        n.ask("копируй LONG.BIN ABORT.BIN", 0)
        n.press(0x080)
        n.wait(95)
        v.get(n, "storage-copy-cancel", "Копирование отменено.")
        n.ask("копируй LONG.BIN COPY.BIN", 1050)
        v.get(n, "storage-copy-large-file", "Скопировано COPY.BIN")
        v.measure_stack(n, "storage-stream")
    report = dnfs2.inspect(hd)
    assert report["initialized"] == 21 and "ABORT.BIN" not in {e["name"] for e in report["entries"]}
    assert len(blob) > 65536 and contents(hd, "COPY.BIN") == blob

    way, hd, fd = v.images("storage-full")
    with hd.open("r+b") as image:
        dnfs2.initialize(image, 128, [(0, "FULL.BIN", b"x" * (128 - 18) * 512)], slots=8)
    before = digest(hd)
    with Neon(way, hd, fd, harness=harness) as n:
        mount(v, n)
        n.ask("копируй FULL.BIN FAIL.BIN", 90)
        v.get(n, "storage-full", "На диске нет места")
    assert digest(hd) == before


def recover(v, harness):
    way, hd, fd = v.images("storage-recover")
    with hd.open("r+b") as image:
        dnfs2.initialize(image, 15360, [(0, "OLD.TXT", "Старое\r\n".encode("cp866"))])
    with Neon(way, hd, fd, harness=harness) as n:
        mount(v, n)
        n.ask("открой OLD.TXT", 70)
        v.get(n, "notepad-opens-crlf", "Старое")
        n.ask("замени Новое", 34)
        n.ask("сохрани", 75)
        v.get(n, "storage-replace-verified", "Сохранено OLD.TXT")
    assert contents(hd, "OLD.TXT") == "Новое\n".encode("cp866")
    with hd.open("r+b") as image:
        image.seek((dnfs2.BASE + 3) * 512 + 16)
        image.write(b"\xff\xff")
    assert contents(hd, "OLD.TXT") == "Старое\r\n".encode("cp866")
    with Neon(way, hd, fd, harness=harness) as n:
        mount(v, n)
        n.ask("открой OLD.TXT", 70)
        v.get(n, "storage-recover-torn-entry", "Старое")

    way, hd, fd = v.images("storage-grow-rollback")
    with hd.open("r+b") as image:
        dnfs2.initialize(image, 15360, [(0, "ORPHAN.TXT", b"pending")])
        image.seek(dnfs2.BASE * 512)
        image.write(dnfs2.superblock(0x6201, 1, 240, 0, 15360))
        image.write(b"\xff" * 512)
    with Neon(way, hd, fd, harness=harness) as n:
        mount(v, n)
        v.get(n, "storage-unpublished-entry-hidden", "Файлов на этой странице нет.")
        n.ask("папка FRESH", 60)
        v.get(n, "storage-reuse-unpublished-slot", "Папка создана.")
    assert [e["name"] for e in dnfs2.inspect(hd)["entries"]] == ["FRESH"]


def read_only_and_migration(v):
    way, hd, fd = v.images("storage-stock-controller")
    before = digest(hd)
    with Neon(way, hd, fd) as n:
        mount(v, n)
        n.ask("папка BLOCKED", 35)
        v.get(n, "storage-unverified-controller-read-only", "Том доступен только для чтения.")
    assert digest(hd) == before
    source = ROOT / "release/neodia-0.5/NEODIA.img"
    if source.is_file():
        output = way / "migrated.img"
        if output.exists():
            output = way / f"migrated-{os.getpid()}.img"
        report = dnfs2.migrate(hd, source, output, 16384)
        start, end = 608 * 512, 736 * 512
        assert source.read_bytes()[start:end] == output.read_bytes()[start:end]
        assert any(e["name"] == "HELLO.TXT" for e in report["entries"])
        v.cases["storage-v1-migration"] = report


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--release", type=Path, default=ROOT / "archive/release/neodia-0.6-alpha4")
    parser.add_argument("--work", type=Path, default=ROOT / "build/storage-acceptance")
    parser.add_argument("--ata-harness", type=Path, required=True)
    args = parser.parse_args()
    v = Verify(args.release.resolve(), args.work.resolve())
    ata = args.ata_harness.resolve()
    notebook(v, ata)
    streaming(v, ata)
    recover(v, ata)
    read_only_and_migration(v)
    report = dict(scenarios=v.cases, stack_watermark_bytes=v.stacks,
                  harness_sha256=digest(HARNESS), ata_harness_sha256=digest(ata),
                  physical_machine="pending")
    (v.work / "storage.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print(f"{len(v.cases)} checks, report {v.work / 'storage.json'}")
