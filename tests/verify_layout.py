#!/usr/bin/env python3
"""Acceptance checks for the layout milestone, using disposable image copies."""

from argparse import ArgumentParser
from pathlib import Path
import json
import os
import struct

from verify import FD, IDE, LEGACY, ROOT, Verify, digest
from verify_rev2 import ABORT, ManualNeon, byte, video_address
import dnfs2
import layout


def bmp():
    width, height = 96, 64
    pixels = b"".join(bytes([0x11 * (1 + row // 16 % 3)]) * (width // 2)
                      for row in range(height))
    palette = bytes.fromhex("00000000 2424ee00 42cc4200 f9902200")
    offset = 54 + len(palette)
    return (struct.pack("<2sIHHI", b"BM", offset + len(pixels), 0, 0, offset) +
            struct.pack("<IiiHHIIiiII", 40, width, height, 1, 4, 0, len(pixels), 0, 0, 4, 0)
            + palette + pixels)


PAYLOAD = (b"line\r\n" + bytes(470)) * 9 + bytes(range(256))
SCRIPT = b"DNAP\1\1\x09TEST PASS\0"


class LayoutNeon(ManualNeon):
    def type(self, text):
        previous = ""
        for char in text:
            if char.lower() == previous:
                self.wait(6)
            super().type(char)
            previous = char.lower()


def paths(image):
    report = dnfs2.inspect(image)
    nodes = {entry["id"]: entry for entry in report["entries"]}
    result = {}
    for node in nodes.values():
        names = [node["name"]]
        parent = node["parent"]
        while parent:
            names.append(nodes[parent]["name"])
            parent = nodes[parent]["parent"]
        result["/".join(reversed(names))] = node
    return result


def data(image, path):
    node = paths(image)[path]
    with image.open("rb") as reader:
        reader.seek((dnfs2.BASE + node["start"]) * dnfs2.BLOCK)
        return reader.read(node["size"])


def seed(image):
    entries = layout.entries()
    dirs = {e[1]: i for i, e in enumerate(entries, 1) if e[2] is None}
    backup = next(i for i, e in enumerate(entries, 1) if e == (0, "BACKUP", None))
    entries.extend([(dirs["IMAGES"], "TEST.BMP", bmp()),
                    (dirs["IMAGES"], "BAD.BMP", b"not a bitmap" * 10),
                    (backup, "BAD.DAR", b"DAR1" + b"\x03" * 22),
                    (dirs["DOCS"], "DATA.BIN", PAYLOAD)])
    for name, need in (("TEST", "-"), ("DEP", "TEST"), ("BROKEN", "MISSING")):
        folder = len(entries) + 1
        entries.extend([(dirs["DOWNLOAD"], name, None),
                        (folder, "APP.INF", layout.descriptor(
                            (name, "Пробная утилита " + name, "Test utility " + name,
                             "DEMO.DNA", "Проверка пакета", name.lower(), "DNA"),
                            requires=need)),
                        (folder, "DEMO.DNA", SCRIPT)])
    with image.open("r+b") as disk:
        dnfs2.initialize(disk, image.stat().st_size // 512 - dnfs2.BASE, entries)


def expect(v, n, label, wanted, max_frames=1500, submitted=False):
    for _ in range(max_frames // 20 + 1):
        screen = v.screen(n)
        if wanted in screen and (not submitted or not byte(v, n, "length")):
            v.cases[label] = screen
            return
        assert not n.word(v.sym["_fault_pc"]), screen
        n.wait(20)
    raise AssertionError(f"{label}: {wanted!r}\n{screen}")


def ask(v, n, command, wanted, max_frames=1500):
    n.wait(25)
    n.ask(command, 35)
    expect(v, n, command, wanted, max_frames, submitted=True)
    n.wait(30)


def close(v, n):
    n.ask("закрой программу", 60)
    for _ in range(75):
        if not byte(v, n, "window_active"):
            return
        n.wait(20)
    assert not byte(v, n, "window_active"), v.screen(n)


def commands(v, n):
    ask(v, n, "Покажи мои документы", "README.TXT")
    ask(v, n, "open /USER/PRESENTATIONS", "/PRESENT")
    ask(v, n, "открой /USER/ИЗОБРАЖЕНИЯ", "TEST.BMP")
    close(v, n)
    ask(v, n, "Найди файл test.bmp", "/USER/IMAGES/TEST.BMP")
    ask(v, n, "Запусти программу СЧЁТЧИК.ДНК", "COUNT 1")
    n.wait(250)
    ask(v, n, "Запусти программу МАЯК.ИГР", "Введите число")
    ask(v, n, "3", "Три. Канал открыт")
    n.wait(70)


def nested(v, n):
    ask(v, n, "mkdir /USER/DOCS/WORK", "Каталог создан.")
    ask(v, n, "создай каталог /USER/DOCS/WORK/ЁЖ", "Каталог создан.")
    ask(v, n, "create file /USER/DOCS/WORK/ЁЖ/NOTE.TXT", "Файл создан.")
    ask(v, n, "создай файл /USER/DOCS/WORK/ЁЖ/СЧЁТ.ТКС", "Файл создан.")
    ask(v, n, "edit file /USER/DOCS/WORK/ёж/счёт.ткс", "СЧЁТ.ТКС")
    ask(v, n, "вставь Ёжик Neon", "Ёжик Neon")
    ask(v, n, "сохрани текст", "Сохранено на CF v2.")
    close(v, n)
    ask(v, n, "Найди файл счёт.ткс", "/USER/DOCS/WORK/ЁЖ/СЧЁТ.ТКС")
    ask(v, n, "открой /USER/DOCS/WORK", "ЁЖ")
    ask(v, n, "переименуй ЁЖ в УЧЁТ", "Переименовано.")
    # Left pane is WORK. Open the backup directory on the right pane.
    ask(v, n, "сменить правый диск", "FD1")
    ask(v, n, "сменить правый диск", "> IDE/CF")
    n.ask("правая панель", 60)
    ask(v, n, "открой BACKUP", "/BACKUP")
    n.ask("левая панель", 50)
    ask(v, n, "скопируй УЧЁТ", "Скопировано.", 2500)
    ask(v, n, "перемести УЧЁТ", "Имя уже занято.")
    n.ask("правая панель", 60)
    ask(v, n, "переименуй УЧЁТ в COPY", "Переименовано.")
    n.ask("левая панель", 40)
    ask(v, n, "перемести УЧЁТ", "Перемещено.")
    n.ask("правая панель", 40)
    ask(v, n, "открой COPY", "NOTE.TXT")
    ask(v, n, "перемести СЧЁТ.ТКС", "Перемещено.")
    ask(v, n, "удали NOTE.TXT", "Удалить?")
    ask(v, n, "да", "Удалено.")
    n.ask("левая панель", 55)
    ask(v, n, "переименуй СЧЁТ.ТКС в NEW.TXT", "Переименовано.")
    ask(v, n, "удали NEW.TXT", "Удалить?")
    ask(v, n, "да", "Удалено.")
    n.ask("правая панель", 55)
    n.ask("назад", 55)
    ask(v, n, "удали COPY", "Удалить?")
    ask(v, n, "да", "Удалено.")
    close(v, n)


def registry(v, n):
    ask(v, n, "install program BROKEN", "не найден")
    ask(v, n, "install program TEST", "Установлено.")
    ask(v, n, "install program DEP", "Установлено.")
    ask(v, n, "show programs", "Пробная утилита TEST")
    ask(v, n, "найди программу TEST", "DEMO.DNA")
    ask(v, n, "run program TEST", "TEST PASS")
    ask(v, n, "unregister program TEST", "запрещают")
    ask(v, n, "uninstall program DEP", "Подтверди удаление DEP")
    ask(v, n, "confirm removal DEP", "Удалено.")
    ask(v, n, "unregister program TEST", "Регистрация снята.")
    ask(v, n, "run program TEST", "Программа не найдена.")
    ask(v, n, "register program TEST", "Зарегистрировано.")
    ask(v, n, "run program Test utility TEST", "TEST PASS")
    ask(v, n, "uninstall program TEST", "Подтверди удаление TEST")
    ask(v, n, "confirm removal TEST", "Удалено.")
    ask(v, n, "run program TEST", "Программа не найдена.")
    ask(v, n, "run program INSTALL", "Менеджер установки")
    n.shot("installer.ppm")
    close(v, n)


def utilities(v, n):
    ask(v, n, "run program settings", "Настройки системы")
    ask(v, n, "дата 2026-12-10", "2026.12.10")
    ask(v, n, "время 14:30:00", "Ручные часы")
    ask(v, n, "звук выкл", "Звук выключен")
    ask(v, n, "язык английский", "Английский")
    ask(v, n, "сохрани настройки", "Настройки сохранены.")
    n.shot("settings.ppm")
    close(v, n)
    ask(v, n, "run program monitor", "Свободно в пуле банков")
    expect(v, n, "monitor-v2-space", "CF v2, секторов свободно")
    n.shot("monitor.ppm")
    close(v, n)
    ask(v, n, "run program disk", "Только чтение")
    ask(v, n, "Проверь", "Проверка завершена.", 85000)
    n.shot("disk.ppm")
    close(v, n)
    ask(v, n, "run program calc", "КАЛЬКУЛЯТОР")
    ask(v, n, "sqrt 144", "Десятичная             |   12")
    ask(v, n, "0xff - 0b1", "Шестнадцатеричная      |   FE")
    expect(v, n, "calculator-binary", "Двоичная               |   11111110")
    ask(v, n, "2147483647 - -1", "Переполнение")
    ask(v, n, "5 / 0", "Деление на ноль")
    n.shot("calculator.ppm")
    close(v, n)


def media(v, n):
    ask(v, n, "run program viewer", "BMP без сжатия")
    ask(v, n, "open image /USER/IMAGES/BAD.BMP", "формат")
    n.ask("open image /USER/IMAGES/TEST.BMP", 45)
    for _ in range(100):
        if byte(v, n, "graphics_active") == 0xf0:
            break
        n.wait(20)
    assert byte(v, n, "graphics_active") == 0xf0, v.screen(n)
    assert video_address(n, 0o10) == (n.word(v.sym["_video_bank"]) << 8) + 16384 + (0o5700 if "_help_open" in v.sym else 0o4000)
    n.shot("bitmap.ppm")
    n.press(*ABORT)
    n.wait(75)
    assert not byte(v, n, "graphics_active") and not byte(v, n, "window_active")
    ask(v, n, "run program ARCHIVE", "Архиватор DAR")
    ask(v, n, "verify archive /BACKUP/BAD.DAR", "Ошибка формата")
    ask(v, n, "pack /USER/DOCS to /BACKUP/DOCS.DAR", "Запись проверена.", 4500)
    ask(v, n, "verify archive /BACKUP/DOCS.DAR", "Архив проверен.", 2500)
    ask(v, n, "unpack /BACKUP/DOCS.DAR to /TEMP/RESTORE", "Запись проверена.", 4500)
    n.shot("archiver.ppm")
    ask(v, n, "unpack /BACKUP/DOCS.DAR to /TEMP/RESTORE", "Имя уже занято.")
    n.ask("pack /USER/DOCS to /BACKUP/ABORT.DAR", 1)
    expect(v, n, "archive-started", "Чтение и проверка.", submitted=True)
    n.press(*ABORT)
    for _ in range(50):
        if not byte(v, n, "window_active"):
            break
        n.wait(10)
    assert not byte(v, n, "window_active"), v.screen(n)
    n.wait(40)
    ask(v, n, "run program BACKUP", "Резервное копирование")
    ask(v, n, "backup settings to SETUP.DAR", "Запись проверена.", 2400)
    ask(v, n, "backup knowledge to AI.DAR", "Запись проверена.", 2900)
    ask(v, n, "restore AI.DAR to /USER/AIOLD", "Запись проверена.", 3400)
    n.shot("backup.ppm")
    close(v, n)


def run(v, harness, ram):
    w, image, fd = v.images(str(ram))
    seed(image)
    with LayoutNeon(w, image, fd, ram, harness=harness) as n:
        v.boot(n, ram)
        commands(v, n)
        v.measure_stack(n, "legacy-and-paths")
        nested(v, n)
        v.measure_stack(n, "nested-file-operations")
        registry(v, n)
        v.measure_stack(n, "registry")
        utilities(v, n)
        v.measure_stack(n, "system-utilities")
        media(v, n)
        v.measure_stack(n, "layout")
    tree = paths(image)
    assert "BACKUP/ABORT.DAR" not in tree and "APPS/TEST" not in tree and "APPS/DEP" not in tree
    assert "BACKUP/COPY" not in tree
    assert data(image, "BACKUP/УЧЁТ/СЧЁТ.ТКС") == "Ёжик Neon".encode("cp866")
    assert data(image, "TEMP/RESTORE/DOCS/DATA.BIN") == PAYLOAD
    assert tree["BACKUP/DOCS.DAR"]["size"] < len(PAYLOAD)
    assert (data(image, "USER/AIOLD/AI/KNOW/LIVE.DNK") ==
            data(image, "AI/KNOW/LIVE.DNK"))
    with LayoutNeon(w, image, fd, ram, harness=harness) as n:
        v.boot(n, ram)
        ask(v, n, "найди файл счёт.ткс", "/BACKUP/УЧЁТ/СЧЁТ.ТКС")
        ask(v, n, "open /BACKUP/УЧЁТ/СЧЁТ.ТКС", "Ёжик Neon")
        close(v, n)
        ask(v, n, "run program settings", "Английский")
        expect(v, n, "settings-reboot", "Звук выключен")
        assert "Ручные часы" not in v.screen(n)
    return {"booted_after_changes": True, "stack_bytes": v.stacks.copy(), "checks": v.cases.copy()}


def fault_tests(v, model, stock):
    w, image, fd = v.images("readonly")
    before = digest(image)
    with LayoutNeon(w, image, fd, harness=stock, rom=LEGACY) as n:
        v.boot(n)
        ask(v, n, "создай файл /USER/DOCS/FAIL.TXT", "только для чтения")
    assert digest(image) == before

    w, image, fd = v.images("full")
    with image.open("r+b") as disk:
        dnfs2.initialize(disk, 128, [(0, "FULL.BIN", b"x" * (128 - 18) * 512)], slots=8)
    before = digest(image)
    with LayoutNeon(w, image, fd, harness=model) as n:
        v.boot(n)
        ask(v, n, "run program files", "FULL.BIN")
        ask(v, n, "сменить правый диск", "FD1")
        ask(v, n, "сменить правый диск", "> IDE/CF")
        n.ask("правая панель", 40)
        ask(v, n, "создай папку TEST", "Каталог создан.")
        n.ask("открой TEST", 90)
        n.ask("левая панель", 50)
        ask(v, n, "скопируй FULL.BIN", "Недостаточно места")
    assert not any(e["name"] == "FULL.BIN" and e["parent"] for e in dnfs2.inspect(image)["entries"])
    assert digest(image) != before  # Creating TEST was the only intended mutation.

    w, image, fd = v.images("failed-write")
    state = dnfs2.inspect(image)
    denied = dnfs2.BASE + 2 * (state["initialized"] + 1)
    before = digest(image)
    env = dict(os.environ, NEODIA_TEST_DENY_LBA=str(denied))
    with LayoutNeon(w, image, fd, harness=model, env=env) as n:
        v.boot(n)
        ask(v, n, "создай файл /USER/DOCS/FAIL.TXT", "Ошибка")
    assert "USER/DOCS/FAIL.TXT" not in paths(image)
    assert digest(image) == before

    w, image, fd = v.images("failed-superblock")
    original = dnfs2.inspect(image)
    env = dict(os.environ, NEODIA_TEST_DENY_LBA=str(dnfs2.BASE + 1))
    with LayoutNeon(w, image, fd, harness=model, env=env) as n:
        v.boot(n)
        ask(v, n, "создай файл /USER/DOCS/PENDING.TXT", "Ошибка")
    assert dnfs2.inspect(image) == original
    with LayoutNeon(w, image, fd, harness=model) as n:
        v.boot(n)
        ask(v, n, "Покажи мои документы", "README.TXT")
        assert "PENDING.TXT" not in v.screen(n)
        close(v, n)
        ask(v, n, "создай файл /USER/DOCS/RECOVER.TXT", "Файл создан.")
    assert "USER/DOCS/PENDING.TXT" not in paths(image)
    assert data(image, "USER/DOCS/RECOVER.TXT") == b""


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--release", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--harness", type=Path, required=True)
    parser.add_argument("--stock", type=Path, required=True)
    parser.add_argument("--ram", type=int, default=2048)
    args = parser.parse_args()
    v = Verify(args.release.resolve(), args.work.resolve())
    model, stock = args.harness.resolve(), args.stock.resolve()
    result = {"platform": "NeonBTL", "ram_kib": args.ram,
              **run(v, model, args.ram)}
    v.cases.clear()
    fault_tests(v, model, stock)
    result["faults"] = v.cases
    result["image_hashes"] = {name: digest(v.build / name) for name in (IDE, FD)}
    result_file = v.work / "verification.json"
    result_file.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
    print(f"{args.ram} KiB: {len(result['checks']) + len(result['faults'])} checks")
    print(result_file)
