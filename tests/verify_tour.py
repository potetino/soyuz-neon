#!/usr/bin/env python3
"""Verify the native tutorial, rendered VU1 modes and built-in VI53 sound."""

from argparse import ArgumentParser
from array import array
from pathlib import Path
import json
import wave

from neon import PUNCT
from verify import ROOT, Neon, Verify


def value(n, sym):
    return n.peek(sym, 1)[0]


def wait_mode(v, n, wanted, max_frames=350):
    for _ in range(max_frames // 10 + 1):
        if value(n, v.sym["_graphics_active"]) == wanted:
            return
        n.wait(10)
    raise AssertionError((wanted, value(n, v.sym["_graphics_active"]), n.trace()))


def key(n, char):
    n.send(f"hold {PUNCT[char]:x}")
    n.wait(3)
    n.send("release")

def frame_colors(path):
    magic, geometry, width, pixels = path.read_bytes().split(b"\n", 3)
    assert magic == b"P6" and width == b"255"
    cols, rows = map(int, geometry.split())
    assert len(pixels) == 3 * cols * rows
    data = pixels[3 * cols * (rows // 4):3 * cols * (rows * 3 // 4)]
    return len({data[i:i + 3] for i in range(0, len(data), 3)})


def peak(path):
    with wave.open(str(path)) as source:
        assert source.getsampwidth() == 2
        pcm = array("h", source.readframes(source.getnframes()))
        return max((abs(s) for s in pcm), default=0)


def run(v):
    folder, h, f = v.images("tour")
    with Neon(folder, h, f) as n:
        v.boot(n)
        available = n.word(v.sym["_available"])
        seconds = n.word(v.sym["_clock_seconds"])
        n.ask("Запусти TOUR.DNX со второго диска", 155)
        v.get(n, "tour-live-ram", "Банки ОЗУ: 00256")
        v.get(n, "tour-live-volume", "DNFS v2: 07680 КиБ, записей 00002")
        n.shot("tour-menu.ppm")
        n.wait(160)
        assert value(n, v.sym["_graphics_active"]) == 0
        assert value(n, v.sym["_native_tasks"]) == 1
        v.cases["tour-pause"] = True
        key(n, "7")
        n.wait(50)
        v.get(n, "tour-live-task-count", "Активных нативных задач сейчас 00001")
        key(n, "8")
        n.wait(50)
        v.get(n, "tour-practice-page", "Сохрани как NOTE.TXT")
        for scene, (name, minimum) in enumerate((
            ("vm1", 2), ("vm2", 4), ("vm4", 16), ("vm8", 200),
        ), 1):
            key(n, str(scene))
            wait_mode(v, n, scene)
            n.shot(f"{name}.ppm")
            n.peek(v.sym["_graphics_active"], 1)
            count = frame_colors(folder / f"{name}.ppm")
            assert count >= minimum, (name, count)
            v.cases[f"tour-{name}-rendered-colors"] = count

        n.send("sound on")
        n.send("wavon")
        n.wait(30)
        n.send("wavoff")
        n.send("wavsave baseline.wav")
        key(n, "5")
        n.send("wavon")
        n.wait(200)
        n.send("wavoff")
        n.send("wavsave vi53.wav")
        n.peek(v.sym["_graphics_active"], 1)
        quiet, audible = peak(folder / "baseline.wav"), peak(folder / "vi53.wav")
        assert audible > quiet + 64, (quiet, audible)
        v.cases["tour-vi53-audible"] = [quiet, audible]
        key(n, "5")
        n.wait(160)
        n.send("wavon")
        n.wait(40)
        n.send("wavoff")
        n.send("wavsave muted.wav")
        n.peek(v.sym["_graphics_active"], 1)
        assert peak(folder / "muted.wav") <= quiet + 64
        v.cases["tour-vi53-mute"] = peak(folder / "muted.wav")

        key(n, " ")
        wait_mode(v, n, 0)
        assert value(n, v.sym["_native_tasks"]) == 1
        v.cases["tour-automatic-transition"] = True
        n.wait(75)
        key(n, "3")
        wait_mode(v, n, 3)
        key(n, "6")
        wait_mode(v, n, 0)
        n.wait(3)
        assert not value(n, v.sym["_native_capture"])
        assert not value(n, v.sym["_native_tasks"])
        assert n.word(v.sym["_available"]) == available - 3
        v.cases["tour-normal-release"] = True
        n.ask("Запусти TOUR.DNX со второго диска", 100)
        key(n, "4")
        wait_mode(v, n, 4)
        n.press(0x080)
        wait_mode(v, n, 0)
        assert not value(n, v.sym["_native_tasks"]) and not value(n, v.sym["_native_capture"])
        assert n.word(v.sym["_available"]) == available - 3
        assert n.word(v.sym["_clock_seconds"]) != seconds
        assert not n.word(v.sym["_fault_pc"])
        n.ask("помощь")
        v.get(n, "tour-escape-and-shell", "Кто ты? Сколько памяти?")
        v.measure_stack(n, "tour")
        n.shot("tour-restored.ppm")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--release", type=Path, default=ROOT / "archive/release/neodia-0.6-alpha4")
    parser.add_argument("--work", type=Path, default=ROOT / "build/tour-acceptance")
    args = parser.parse_args()
    v = Verify(args.release.resolve(), args.work.resolve())
    run(v)
    report = dict(scenarios=v.cases, stack_watermark_bytes=v.stacks, physical_machine="pending")
    (v.work / "tour.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print(f"{len(v.cases)} checks, report {v.work / 'tour.json'}")
