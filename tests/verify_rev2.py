#!/usr/bin/env python3
"""Test manual focus, built-in apps and the same CF image on 2 and 4 MiB."""

from argparse import ArgumentParser
from pathlib import Path
import json

from verify import FD, IDE, ROOT, Neon, Verify, digest, fixture
from verify_storage import contents
import build
import dnfs2

ABORT = (0x080, 0x280)
ESC, UP, DOWN, LEFT, RIGHT, TAB, BACK = 0x080, 0x610, 0x510, 0x420, 0x508, 0x180, 0x503


class ManualNeon(Neon):
    def press(self, scan, extra=None):
        super().press(scan, extra)
        self.wait(2)


def byte(v, n, name):
    return n.peek(v.sym["_" + name], 1)[0]


def app(v, n, name):
    n.ask(f"Передай управление программой {name}", 80)
    v.get(n, name, name.upper())
    assert byte(v, n, "window_active")


def leave(v, n, emergency=False):
    if emergency:
        n.press(*ABORT)
    else:
        n.press(ESC)
    n.wait(55)
    assert not byte(v, n, "window_active"), v.screen(n)
    assert not byte(v, n, "pointer_visible")


def hotkey(n, scan, modifiers=0x280):
    n.press(scan, modifiers)
    n.wait(18)


def video_address(n, pointer):
    return (int.from_bytes(n.ram(pointer, 4), "little") & 0xfffff) * 4


def boot_tables(v, n):
    table = (n.word(v.sym["_video_bank"]) << 8) + 2 * 8192
    console = v.tas
    return table + console, range(table + 0o10000, table + 8192)


def boot_and_splash(v, n, ram):
    n.wait(125)
    while byte(v, n, "phase") != 4 and n.frames < 670:
        n.wait(1)
    assert n.frames < 670, n.trace()
    address = n.word(v.sym["_video_bank"]) << 8
    console, title = boot_tables(v, n)
    while video_address(n, 0o10) not in title and n.frames < 750:
        n.wait(1)
    assert n.frames < 750, n.trace()
    assert not n.word(v.sym["_boot_probe"])
    start = n.frames
    n.wait(10)
    n.shot("01-splash.ppm")
    while video_address(n, 0o10) in title and n.frames < start + 190:
        n.wait(1)
    duration = n.frames - start
    assert duration == 175, duration
    assert video_address(n, 0o10) == console
    v.boot(n, ram)
    assert not v.screen(n).strip()
    assert not any(n.ram(address, 115 * 52))
    assert not byte(v, n, "pointer_visible")
    n.shot("02-dialogue.ppm")
    return duration


def editor(v, n):
    app(v, n, "Текстовый редактор")
    v.get(n, "editor-blank", "Новый текст")
    n.type("Привет")
    n.enter()
    n.type("NeoX")
    n.press(BACK)
    n.type("n")
    n.wait(20)
    v.get(n, "editor-bilingual", "Neon")
    hotkey(n, 0x404)
    v.get(n, "editor-save-name", "Имя на CF v2")
    n.ask("ПРОБА.ТКС", 50)
    v.get(n, "editor-saved", "Сохранено на CF v2.")
    leave(v, n)
    app(v, n, "Текстовый редактор")
    hotkey(n, 0x305)
    n.ask("ПРОБА.ТКС", 50)
    v.get(n, "editor-reopened", "Привет")
    n.type("Х")
    n.wait(12)
    n.press(ESC)
    n.wait(18)
    v.get(n, "editor-exit-confirmation", "Сохранить изменения перед выходом?")
    n.type("3")
    n.wait(18)
    assert byte(v, n, "window_active")
    n.press(ESC)
    n.wait(18)
    n.type("2")
    n.wait(45)
    assert not byte(v, n, "window_active")
    assert not byte(v, n, "pointer_visible")


def keys(n, text, wait=20):
    n.type(text)
    n.wait(wait)


def select_file(v, n, pane, name):
    n.press(RIGHT if pane else LEFT)
    n.wait(14)
    rows = v.text_rows(n)
    focus_col = 31 if pane else 1
    target = next(i for i, row in enumerate(rows[6:19], 6)
                  if name in row[focus_col:focus_col + 29])
    focus = next(i for i, row in enumerate(rows[6:19], 6) if row[focus_col] == ">")
    for _ in range(abs(target - focus)):
        n.press(DOWN if target > focus else UP)
        n.wait(12)
    assert v.text_rows(n)[target][focus_col] == ">"


def file_manager(v, n):
    app(v, n, "Файловый менеджер")
    v.get(n, "independent-panels", "CF система")
    keys(n, "2")
    v.get(n, "legacy-diskette", "СЧЁТЧИК.ДНК")
    keys(n, "2")
    n.enter()
    n.wait(24)
    v.get(n, "opened-directory-on-right", "СПРАВКА.ТКС")
    n.press(TAB)
    n.wait(12)
    select_file(v, n, 0, "ПРОБА.ТКС")
    keys(n, "5", 55)
    v.get(n, "copy", "Скопировано.")
    keys(n, "5")
    v.get(n, "replace-confirmation", "Перезаписать?")
    keys(n, "2")
    keys(n, "5")
    keys(n, "1", 55)
    v.get(n, "copy-replaced", "Скопировано.")
    select_file(v, n, 1, "ПРОБА.ТКС")
    keys(n, "7")
    n.ask("КОПИЯ.ТКС", 48)
    v.get(n, "rename", "КОПИЯ.ТКС")
    select_file(v, n, 0, "ПРОБА.ТКС")
    keys(n, "6", 55)
    v.get(n, "move", "Перемещено.")
    select_file(v, n, 1, "ПРОБА.ТКС")
    keys(n, "8")
    v.get(n, "delete-confirmation", "Удалить?")
    keys(n, "2")
    keys(n, "8")
    keys(n, "1", 50)
    v.get(n, "delete", "Удалено.")
    keys(n, "9")
    n.ask("ПАПКА", 45)
    v.get(n, "make-directory", "Каталог создан.")
    select_file(v, n, 1, "КОПИЯ.ТКС")
    keys(n, "4", 70)
    v.get(n, "text-open-from-file-manager", "ТЕКСТОВЫЙ РЕДАКТОР")
    n.press(ESC)
    n.wait(75)
    v.get(n, "return-to-file-manager", "ФАЙЛОВЫЙ МЕНЕДЖЕР")
    n.shot("03-files.ppm")
    leave(v, n)
    app(v, n, "Файловый менеджер")
    keys(n, "2", 60)
    v.get(n, "programs-on-fd", "СЧЁТЧИК.ДНК")
    select_file(v, n, 1, "СЧЁТЧИК.ДНК")
    keys(n, "0", 60)
    v.get(n, "execute-from-file-manager", "COUNT 1")
    assert not byte(v, n, "window_active")


def mouse_move(v, n, dx, dy, expected=None):
    n.send(f"mouse {dx} {dy} 0")
    n.wait(20)
    if expected is None:
        return
    for _ in range(8):
        if (n.word(v.sym["_pointer_x"]), n.word(v.sym["_pointer_y"])) == expected:
            assert byte(v, n, "pointer_visible")
            return
        n.wait(5)
    raise AssertionError(f"Pointer did not reach {expected}")


def snake(v, n):
    free = n.word(v.sym["_available"])
    app(v, n, "Змейка")
    v.get(n, "snake-start", "Съедено: 000")
    state = v.screen(n)
    n.enter()
    n.wait(18)
    assert state != v.screen(n)
    n.press(UP)
    n.wait(105)
    n.shot("04-snake.ppm")
    mouse_move(v, n, 8, -8, (212, 145))
    for _ in range(2):
        mouse_move(v, n, 0, -95)
    assert not byte(v, n, "pointer_visible")
    leave(v, n, emergency=True)
    assert n.word(v.sym["_available"]) == free
    app(v, n, "Змейка")
    mouse_move(v, n, 100, -100, (304, 53))
    mouse_move(v, n, 47, 0, (351, 53))
    n.send("mouse 0 0 1")
    n.wait(55)
    assert not byte(v, n, "window_active")
    assert not byte(v, n, "pointer_visible")
    n.send("mouse 0 0 0")
    assert n.word(v.sym["_available"]) == free


def make_sleepers(folder, fd):
    source = folder / "sleeper.S"
    source.write_text(
        '#include "native.h"\n.text\n.globl _app_main\n'
        '_app_main: mov $NATIVE_SLEEP,r0\nmov $60,r1\ntrap $0\nbr _app_main\n'
    )
    payload = build.native_program(build.toolchain(), ["-m45", "-Iinclude"], folder,
                                   "SLEEP", 0, source)[3]
    fixture(fd, {"SLEEP1.DNX": (4, 0, payload), "SLEEP2.DNX": (4, 0, payload)})


def manager(v, n):
    for name in ("SLEEP1", "SLEEP2"):
        n.ask(f"Запусти {name}.DNX со второго диска", 55)
    assert byte(v, n, "native_tasks") == 2, v.screen(n)
    app(v, n, "Менеджер приложений")
    v.get(n, "manager-two-live-tasks", "SLEEP2.DNX")
    keys(n, "2")
    v.get(n, "kernel-protected", "Действие запрещено.")
    for _ in range(2):
        n.press(DOWN)
        n.wait(14)
    assert any(row.startswith("|> SLEEP1.DNX") for row in v.text_rows(n))
    keys(n, "2")
    v.get(n, "force-confirmation", "Принудительно завершить SLEEP1.DNX")
    keys(n, "1", 34)
    assert byte(v, n, "native_tasks") == 1
    v.get(n, "unselected-task-remains", "SLEEP2.DNX")
    keys(n, "1", 34)
    assert not byte(v, n, "native_tasks")
    n.shot("05-manager.ppm")
    leave(v, n)


def run(v, harness, ram):
    folder, hd, fd = v.images(f"ram-{ram}")
    make_sleepers(folder, fd)
    with ManualNeon(folder, hd, fd, ram, harness=harness) as n:
        splash_frames = boot_and_splash(v, n, ram)
        n.ask("ресурсы", 48)
        n.ask("2", 85)
        v.get(n, "ata-identify", "Ёмкость ATA 244.1 МиБ")
        n.ask("Передай управление программой менеджер", 45)
        v.get(n, "ambiguous-request", "Какой программе передать управление?")
        n.ask("Передай управление программой отсутствует", 45)
        v.get(n, "no-such-app", "Оконное приложение с таким именем не найдено.")
        editor(v, n)
        file_manager(v, n)
        n.press(ESC)
        n.wait(45)
        snake(v, n)
        manager(v, n)
        assert not n.word(v.sym["_fault_pc"])
        v.measure_stack(n, "rev2")
    report = dnfs2.inspect(hd)
    assert report["sectors"] == 500000 - dnfs2.BASE
    assert contents(hd, "КОПИЯ.ТКС") == "Привет\nNeon".encode("cp866")
    assert not any(e["name"] == "ПРОБА.ТКС" for e in report["entries"])
    assert any(e["name"] == "ПАПКА" for e in report["entries"])
    return {"ram_kib": ram, "splash_frames": splash_frames, "checks": v.cases.copy(),
            "peak_stack_bytes": v.stacks["rev2"], "ata_sectors": hd.stat().st_size // 512}


def boundary(v, harness):
    folder, hd, _ = v.images("short-device")
    with hd.open("r+b") as image:
        image.truncate(hd.stat().st_size - 512)
    with ManualNeon(folder, hd, ram=2048, harness=harness) as n:
        v.boot(n)
        app(v, n, "Файловый менеджер")
        v.get(n, "volume-outside-device", "Ошибка чтения тома")
        keys(n, "2", 45)
        assert "СЧЁТЧИК.ДНК" not in v.screen(n)
        assert not n.word(v.sym["_fault_pc"])


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--release", type=Path, default=ROOT / "build/neodia-0.6-rev2" if (ROOT / "build/neodia-0.6-rev2").is_dir()
                        else ROOT / "archive/build/neodia-0.6-rev2")
    parser.add_argument("--work", type=Path, default=ROOT / "build/rev2-acceptance")
    parser.add_argument("--harness", type=Path, required=True)
    args = parser.parse_args()
    v = Verify(args.release.resolve(), args.work.resolve())
    reports = []
    for ram in (2048, 4096):
        v.cases.clear()
        reports.append(run(v, args.harness.resolve(), ram))
        print(f"{ram} KiB: {len(reports[-1]['checks'])} checks", flush=True)
    boundary(v, args.harness.resolve())
    path = v.work / "verification.json"
    path.write_text(json.dumps({"platform": "NeonBTL", "images_sha256": {
        name: digest(v.build / name) for name in (IDE, FD)}, "ram": reports,
        "truncated_device": v.cases["volume-outside-device"]}, ensure_ascii=False, indent=2) + "\n")
    print(path)
