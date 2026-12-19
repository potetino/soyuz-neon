#!/usr/bin/env python3
"""Switch actual guest states and compare the status-panel pixels in NeonBTL."""
from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import json
import struct

from PIL import Image

from verify import IDE, LEGACY, ROM, ROOT, Verify, digest, fixture
from verify_layout import LayoutNeon, ask, close, expect, paths
from verify_rev2 import ESC, byte
from verify_tour import wait_mode
from splash_art import neonbtl_rgb, rgb_vu1
import dnfs2


ART = json.loads((ROOT / "data/panel-icons.json").read_text())
COLORS = {".": (0, 0, 0), "g": neonbtl_rgb(rgb_vu1(136, 136, 136)), "w": neonbtl_rgb(0xffff)}


def double(image):
    return image.resize((image.width * 2, image.height * 2), Image.Resampling.NEAREST)


def icon(name, state):
    image = Image.new("RGB", (16, 16))
    image.putdata([COLORS[dot] for row in ART[name]["states"][state] for dot in row])
    return double(image).tobytes()


def caption_pixels(caption, width=40):
    glyphs = {}
    for row in (ROOT / "data/font.txt").read_text().splitlines():
        if row and not row.startswith("#"):
            char, *pixels = row.split()
            glyphs[char] = glyphs[pixels[0][1:]] if pixels[0].startswith("=") else [
                int(bits, 16) for bits in pixels]
    image = Image.new("RGB", (width, 8))
    x = 2
    for char in caption:
        if char == " ":
            x += 3
            continue
        for y, row in enumerate(glyphs[char][:8]):
            for dot in range(5):
                if row & (16 >> dot):
                    image.putpixel((x + dot, y), COLORS["w"])
        x += 6
    return double(image).tobytes()


class Capture:
    def __init__(self, verifier, neon, folder):
        self.v, self.n, self.folder = verifier, neon, folder
        self.checks = {}

    def frame(self):
        self.n.shot("panel.ppm")
        assert not self.n.word(self.v.sym["_fault_pc"]), self.n.trace()
        with Image.open(self.folder / "panel.ppm") as image:
            assert image.size == (832, 600)
            return image.convert("RGB")

    def check(self, label, *, frames=35, ram=None, **states):
        expected = {name: icon(name, state) for name, state in states.items()}
        for _ in range(frames + 1):
            image = self.frame()
            match = True
            for name, pixels in expected.items():
                x = ART[name]["x"] * 2
                if image.crop((x, 6, x + 32, 38)).tobytes() != pixels:
                    match = False
                    break
            if match:
                panel = image.crop((0, 0, 832, 44))
                assert {color for _, color in panel.getcolors()} == set(COLORS.values())
                assert not image.crop((0, 44, 832, 80)).getbbox(), "Panel overlaps the journal area"
                if ram is not None:
                    caption = f"{ram // 1024} МБ" if ram % 1024 == 0 else f"{ram} КиБ"
                    assert image.crop((192, 14, 272, 30)).tobytes() == caption_pixels(caption), (label, ram)
                    assert image.crop((80, 14, 144, 30)).tobytes() == caption_pixels("8 МГц", 32)
                image.save(self.folder / (label + ".png"))
                self.checks[label] = {"icons": states, "ram_kib": ram,
                                      "panel_sha256": sha256(panel.tobytes()).hexdigest()}
                return image
            self.n.wait(1)
        image.save(self.folder / ("failed-" + label + ".png"))
        raise AssertionError(f"{label}: {states!r}\n{self.v.screen(self.n)}")


def submit(n, text, hold=1):
    n.type(text)
    if hold > 1:
        n.wait(3)
        n.enter()
        return
    # Capture the one-frame transition into dialogue processing.
    n.send("hold 608")
    n.send("release")
    n.frames += 2


def main_screen(v, harness):
    folder, hd, fd = v.images("panel-work")
    with LayoutNeon(folder, hd, fd, harness=harness, rom=LEGACY, extra=("-a2card", "-argon")) as n:
        v.boot(n)
        c = Capture(v, n, folder)
        c.check("boot", ram=2048, cpu="active", keyboard="dialog", mouse="absent", a2="present",
                argon="present", cf="ready", fdd="absent", network="down", sound="ready", ai="ready")
        submit(n, "Привет")
        c.check("command", ai="busy")
        expect(v, n, "welcome", "Я операционная система")
        c.check("command-done", ai="ready")
        ask(v, n, "Журнал", "ЯДРО")
        image = c.check("journal", keyboard="dialog", ai="ready")
        assert image.crop((0, 80, 832, 96)).getbbox(), "Journal heading missing"
        n.press(ESC)
        n.wait(12)

        ask(v, n, "Отдай управление программой Файловый менеджер", "ФАЙЛОВЫЙ МЕНЕДЖЕР")
        c.check("keyboard-manual", keyboard="manual")
        speed = byte(v, n, "system_mouse") or 1
        n.send(f"mouse {52 // speed} {51 // speed} 0")
        n.wait(28)
        assert byte(v, n, "pointer_visible")
        c.check("manual", keyboard="manual", mouse="manual")
        n.send("hold 280")
        n.wait(5)
        n.send("hold 280 608")
        n.wait(18)
        n.send("release")
        c.check("control-returned", keyboard="dialog", mouse="inactive")
        assert not byte(v, n, "pointer_visible")
        close(v, n)

        submit(n, "Покажи игры на диске 0", n.hold_frames)
        # FD0 walks the v2 directory record sectors after the floppy spins up.
        c.check("fd-reading", fdd="read", frames=650)
        expect(v, n, "floppy-list", "Диск 0 / игры")
        c.check("fd-ready", fdd="ready")
        submit(n, "Найди файл README.TXT", n.hold_frames)
        c.check("cf-reading", cf="ready", frames=120)
        expect(v, n, "file-search", "README.TXT")
        submit(n, "Создай файл /USER/DOCS/PANEL.TXT", n.hold_frames)
        c.check("cf-writing", cf="ready", frames=180)
        # Creation from search opens the containing folder. The transient
        # dialog text is replaced by the newly created zero-length file.
        expect(v, n, "file-created", "PANEL.TXT")
        assert any("PANEL.TXT" in line and " 0|" in line for line in v.screen(n).splitlines())
        close(v, n)
        c.check("cf-ready", cf="ready")

        ask(v, n, "run program settings", "Настройки системы")
        ask(v, n, "звук выкл", "Звук выключен")
        c.check("sound-muted", sound="muted")
        ask(v, n, "звук вкл", "Звук включён")
        c.check("sound-ready", sound="ready")
        close(v, n)
        ask(v, n, "run program disk", "Только чтение")
        submit(n, "check", n.hold_frames)
        expect(v, n, "disk-check-started", "Идёт проверка")
        c.check("disk-check", ai="busy", cf="ready")
        # A full CF with the 120-track library exceeds the old 20,000-frame
        # timeout. Poll less often while the guest reads every file for CRC.
        for elapsed in range(0, 100000, 250):
            screen = v.screen(n)
            if "Проверка завершена." in screen:
                break
            assert not n.word(v.sym["_fault_pc"]), screen
            if elapsed % 5000 == 0:
                print(elapsed, next((s for s in screen.splitlines() if "Прочитано файлов" in s), ""))
            n.wait(250)
        else:
            raise AssertionError(f"disk-check-done: timeout\n{screen}")
        assert "повреждённые копии" not in screen, screen
        v.cases["disk-check-done"] = screen
        c.check("disk-check-done", ai="ready", cf="ready")
        close(v, n)

        n.ask("Запусти презентацию", 80)
        wait_mode(v, n, 1, max_frames=1800)
        image = c.frame()
        x = ART["cpu"]["x"] * 2
        assert image.crop((x, 6, x + 32, 38)).tobytes() != icon("cpu", "active")
        n.press(ESC)
        wait_mode(v, n, 0)
        c.check("tour-restored", cpu="active", ai="ready", ram=2048)
        v.measure_stack(n, "panel-work")
    assert "USER/DOCS/PANEL.TXT" in paths(hd)
    return c.checks


def boot_cases(v, harness):
    results = {}
    for ram, options in ((512, ()), (1024, ()), (4096, ("-a2card1615",))):
        folder, hd, _ = v.images(f"panel-ram-{ram}")
        with LayoutNeon(folder, hd, ram=ram, harness=harness, rom=ROM, extra=options) as n:
            v.boot(n, ram)
            c = Capture(v, n, folder)
            c.check("boot", ram=ram, cpu="active", a2="present" if options else "absent", argon="absent")
            if ram == 512:
                submit(n, "Покажи игры на диске 0", n.hold_frames)
                expect(v, n, "no-diskette", "Диск отсутствует.")
                c.check("fd-without-media", fdd="present")
            results[str(ram)] = c.checks
    folder, hd, fd = v.images("panel-safe")
    if json.loads((v.build / "build.json").read_text()).get("filesystem") == "DNFS v2":
        entry = paths(hd)["SYSTEM/CORE/LEX.DAT"]
        with hd.open("r+b") as disk:
            disk.seek((dnfs2.BASE + entry["start"]) * dnfs2.BLOCK)
            disk.write(b"Invalid dictionary")
    else:
        fixture(hd, {"LEX.DAT": (3, 1, b"Invalid dictionary")}, ide=True)
    with LayoutNeon(folder, hd, fd, harness=harness, rom=LEGACY) as n:
        v.boot(n)
        c = Capture(v, n, folder)
        c.check("safe-mode", ai="absent", ram=2048)
        results["safe-mode"] = c.checks

    folder, hd, fd = v.images("panel-damaged")
    with hd.open("r+b") as disk:
        disk.seek(736 * 512)
        index = disk.read(512)
        assert index[:4] == b"KIDX" and struct.unpack_from("<H", index, 6)[0] > 26
        first = struct.unpack_from("<H", index, 8 + 26 * 4)[0]
        disk.seek(first * 512)
        byte0 = disk.read(1)[0]
        disk.seek(first * 512)
        disk.write(bytes([byte0 ^ 1]))
    with LayoutNeon(folder, hd, fd, harness=harness, rom=LEGACY) as n:
        v.boot(n)
        v.memory_layout(n, 2048)
        assert not byte(v, n, "panel_online")
        image = Capture(v, n, folder).frame()
        assert image.crop((0, 0, 832, 44)).getbbox() is None
        ask(v, n, "Привет", "Я операционная система")
        results["damaged-module"] = {"dialogue_reached": True}
    return results


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    for name in ("release", "work", "harness"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--boot-harness", type=Path, help="Use a stock controller for boot checks")
    args = parser.parse_args()
    verifier = Verify(args.release.resolve(), args.work.resolve())
    harness = args.harness.resolve()
    report = {"platform": "NeonBTL", "image_sha256": digest(verifier.build / IDE),
              "work": main_screen(verifier, harness),
              "boot": boot_cases(verifier, (args.boot_harness or harness).resolve()),
              "stack_bytes": verifier.stacks}
    (verifier.work / "panel.json").write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n")
    print(f"{len(report['work'])} checked runtime frames, plus RAM, missing FD0 and fault cases.")
