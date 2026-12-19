"""Measure intent accuracy and guest-frame latency against fixed, visible results."""
import argparse
import json
from pathlib import Path
import re
from statistics import median
from tempfile import TemporaryDirectory

from verify import IDE, FD, LEGACY, Verify, digest
from verify_greetings import GreetingNeon
from verify_rev2 import byte, ESC

CORPUS = Path(__file__).with_name("dialog_phrases.tsv")
TIMINGS = (
    ("dialog", "Кто ты?", "ПК"),
    ("dialog", "Привет", "Привет!"),
    ("dialog", "Сколько памяти?", "Ядро и экран"),
    ("launch", "Запусти программу Блокнот", "Новый текст"),
    ("launch", "Запусти программу Калькулятор", "КАЛЬКУЛЯТОР"),
    ("launch", "Запусти программу Файловый менеджер", "MAYAK.DNA"),
    ("list", "Покажи мои документы", "README.TXT"),
    ("list", "Покажи игры на диске 0", "MAYAK.DNA"),
)


def machine(v, harness):
    folder, image, disk = v.images("guest")
    guest = GreetingNeon(folder, image, disk, extra=("-a2card", "-argon"), harness=harness, rom=LEGACY)
    guest.hold_frames = 3
    return guest


def submit(v, n, text, expected=None):
    n.wait(20)
    n.type(text)
    n.wait(5)
    assert byte(v, n, "length") == len(text), (text, v.screen(n), n.trace())
    start = n.frames
    n.send("hold 608")
    n.frames += 1
    n.wait(2)
    n.send("release")
    n.frames += 1
    while n.frames - start < 6000:
        if not byte(v, n, "length"):
            if not expected or expected in v.screen(n):
                break
        n.wait(1 if expected else 8)
    else:
        raise AssertionError((text, expected, v.screen(n), n.trace()))
    elapsed = n.frames - start
    n.wait(24)
    assert not n.word(v.sym["_fault_pc"]), n.trace()
    return elapsed


def reset_focus(v, n):
    if "_chooser" in v.sym and byte(v,n,"chooser"):
        n.press(ESC)
        n.wait(45)
        assert not byte(v,n,"chooser")
    if "_help_open" in v.sym and byte(v, n, "help_open"):
        n.press(ESC)
        n.wait(45)
    if byte(v, n, "window_active"):
        n.press(ESC, 0x280)
        n.wait(60)
    if byte(v, n, "tool_mode"):
        n.press(ESC)
        n.wait(45)
    assert not byte(v, n, "window_active"), v.screen(n)


def recognize(v, harness, dest):
    rows = []
    with machine(v, harness) as n:
        v.boot(n)
        for line in CORPUS.read_text().splitlines():
            if not line or line.startswith("#"):
                continue
            intent, expected, phrases = line.split("\t")
            for phrase in phrases.split("|"):
                submit(v, n, phrase)
                screen = v.screen(n)
                mode = byte(v, n, "window_active")
                answer = screen.rsplit("> " + phrase + "\n", 1)[-1].strip()
                if not mode and intent not in ("apps", "help") and "> " + phrase + "\n" not in screen:
                    answer = ""
                ok = bool(re.search(expected, answer)) and (intent != "manual" or mode == 1)
                rows.append(dict(phrase=phrase, intent=intent, passed=ok, mode=mode, answer=answer[:210]))
                if not ok:
                    print("miss", phrase, repr(answer[:65]), flush=True)
                reset_focus(v, n)
            print(intent, len(rows), flush=True)
            dest.write_text(json.dumps(rows, ensure_ascii=False, indent=2) + "\n")
    return rows


def measure(v, harness, dest):
    result = []
    for category, text, marker in TIMINGS:
        frames = []
        for _ in range(3):
            with machine(v, harness) as n:
                v.boot(n)
                frames.append(submit(v, n, text, marker))
        print(text, frames, flush=True)
        result.append(dict(category=category, phrase=text, frames=frames, median_ms=40 * median(frames)))
        dest.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n")
    return result


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    for name in ("release", "harness", "work"):
        cli.add_argument("--" + name, type=Path, required=True)
    cli.add_argument("--kind", choices=("speed", "recognition"), required=True)
    args = cli.parse_args()
    out = args.work.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=out) as scratch:
        verifier = Verify(args.release.resolve(), Path(scratch))
        check = measure if args.kind == "speed" else recognize
        interim = out / (args.kind + ".partial")
        cases = check(verifier, args.harness.resolve(), interim)
        report = {"image_sha256": digest(args.release / IDE), "fd0_sha256": digest(args.release / FD),
                  "emulator_sha256": digest(args.harness), "corpus_sha256": digest(CORPUS),
                  "test_sha256": digest(Path(__file__)), "cases": cases}
        if args.kind == "recognition":
            report["correct"] = sum(c["passed"] for c in cases)
            print(report["correct"], "/", len(cases))
        (out / (args.kind + ".json")).write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
        interim.unlink()
