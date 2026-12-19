#!/usr/bin/env python3
"""Exercise greetings and both Russian forms of manual handoff in NeonBTL."""
import argparse
import json
from pathlib import Path

from verify import LEGACY, Verify, digest
from verify_cards import apple_rows
from verify_layout import LayoutNeon, ask, data, expect
from verify_rev2 import ESC, byte


class GreetingNeon(LayoutNeon):
    def type(self, text):
        body, mark, tail = text.partition("!")
        super().type(body)
        if mark:
            self.press(0x102, 0x440)
            super().type(tail)


def run(v, harness):
    w, image, fd = v.images("dialog")
    with GreetingNeon(w, image, fd, extra=("-a2card", "-argon"), harness=harness, rom=LEGACY) as n:
        v.boot(n)
        for text, expected in (
            ("ПРИВЕТ!", "Привет!"),
            ("ЗДОРОВО", "Привет!"),
            ("Здарова, Неон!", "Привет!"),
            ("Здарово", "Привет!"),
            ("Салют", "Привет!"),
            ("Хай", "Привет!"),
            ("Приветик", "Привет!"),
            ("Здравствуй", "Здравствуйте!"),
            ("Здравствуйте", "Здравствуйте!"),
            ("Приветствую", "Здравствуйте!"),
            ("Доброго времени суток", "Здравствуйте!"),
            ("Доброе утро", "Доброе утро!"),
            ("Добрый день", "Добрый день!"),
            ("Добрый вечер, Неон", "Добрый вечер!"),
            ("Hello", "Hello! I'm a natural-language operating system."),
            ("Hi", "Hello! I'm a natural-language operating system."),
            ("Hey, Neon", "Hello! I'm a natural-language operating system."),
        ):
            ask(v, n, text, expected)
            intro = "natural-language operating system" if text.isascii() else "на естественном языке."
            final = v.screen(n).rsplit("> " + text, 1)
            assert len(final) == 2 and intro in final[1] and expected in final[1], final[-1]
            assert "NEODIA" not in final[1]

        ask(v, n, "Здорово работает", "Не понимаю слово")
        assert "Я операционная система" not in v.screen(n).rsplit("> Здорово работает", 1)[1]
        ask(v, n, "Сколько памяти NEODIA?", "Не понимаю слово <<neodia>>")

        ask(v, n, "Передай управление программой Блокнот", "Новый текст")
        n.press(0x608, 0x280)
        n.wait(65)
        assert byte(v, n, "window_active") == 2
        ask(v, n, "Вставь Привет, Неон", "Привет, Неон")
        assert "Я операционная система" not in v.screen(n)
        n.ask("Закрой программу", 55)
        n.ask("Не сохраняй", 55)
        assert byte(v, n, "window_active") == 0

        ask(v, n, "Отдай управление программой A2PICO", "A2PICO найдена.")
        assert byte(v, n, "window_active") == 1
        n.press(0x102)
        n.wait(560)
        n.ask("PRINT 276", 90)
        font = data(image, "APPS/A2PICO/A2ECHR.BIN")
        assert "276" in apple_rows(v, n, font)[0]
        n.press(0x608, 0x280)
        n.wait(65)
        assert byte(v, n, "window_active") == 2

        ask(v, n, "Отдай управление программой Аргон", "3 Опрос модема")
        assert byte(v, n, "window_active") == 1
        for key, response in (
            (0x102, "Мелодия YM2149"),
            (0x104, "Музыка остановлена."),
            (0x103, "ARGON NeonBTL"),
        ):
            n.press(key)
            expect(v, n, response, response)
        n.press(0x608, 0x280)
        n.wait(55)
        assert byte(v, n, "window_active") == 2
        ask(v, n, "Передай управление программой Аргон", "3 Опрос модема")
        assert byte(v, n, "window_active") == 1
        n.press(ESC)
        n.wait(50)
        assert byte(v, n, "window_active") == 0
        assert not n.word(v.sym["_fault_pc"])
        v.measure_stack(n, "dialog")
    return {"checks": list(v.cases), "apple_basic_result": 276, "stack_bytes": v.stacks,
            "image_sha256": digest(v.build / "NEODIA.img")}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("release", "harness", "work"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    verifier = Verify(args.release.resolve(), args.work.resolve())
    result = run(verifier, args.harness.resolve())
    (verifier.work / "greetings.json").write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
    print("Greetings, editor text, A2PICO manual BASIC, and Argon manual controls passed.")
