"""Script NeonBTL's unmodified headless runner through its keyboard matrix."""

from pathlib import Path
import os
import re
import subprocess

ROOT = Path(__file__).resolve().parent.parent
NEON = Path(os.environ.get("NEONBTL_ROOT", ROOT.parent / "neonblt"))
HARNESS = Path(os.environ.get("NEONH", NEON / "tests/build/neonh"))
ROM = Path(os.environ.get("NEON_ROM", NEON / "emulator/pk11-alt.rom"))
LAT = dict(zip("abcdefghijklmnopqrstuvwxyz", (
    0x303, 0x320, 0x202, 0x206, 0x108, 0x201, 0x205, 0x620, 0x308, 0x101, 0x203,
    0x220, 0x403, 0x210, 0x305, 0x208, 0x301, 0x310, 0x404, 0x410, 0x204, 0x506,
    0x304, 0x405, 0x302, 0x606)))
RUS = dict(zip("абвгдежзийклмнопрстуфхцчшщъыьэюя", (
    0x303, 0x320, 0x304, 0x205, 0x206, 0x108, 0x506, 0x606, 0x308, 0x101, 0x203,
    0x220, 0x403, 0x210, 0x305, 0x208, 0x310, 0x404, 0x410, 0x204, 0x201, 0x620,
    0x202, 0x402, 0x120, 0x106, 0x605, 0x302, 0x405, 0x520, 0x306, 0x301)))
PUNCT = dict(zip("1234567890 .-_,:;/?", (
    0x102, 0x104, 0x103, 0x008, 0x110, 0x105, 0x020, 0x006, 0x706, 0x720,
    0x408, 0x505, 0x705, 0x605, 0x406, 0x708, 0x001, 0x710, 0x710)))
PEEK = re.compile(r"([0-7]{6}): ([0-7]{6}) type=\d+")
COLS, ROWS = 48, 23
TALK_COLS, OPS_X = 29, 31


def symbols(path):
    table = {}
    for line in path.read_text().splitlines():
        value, kind, name = line.split(maxsplit=2)
        if kind in "tTdDbBaA":
            table[name] = int(value, 16)
    return table


class Neon:
    def __init__(self, work, hd, fd=None, ram=2048, extra=(), rom=None, harness=None, env=None):
        self.cmd = [str(harness or HARNESS), "-rom", str(rom or ROM), "-ram", str(ram), "-hd", str(hd)]
        if fd:
            self.cmd += ["-fd0", str(fd)]
        self.cmd.extend(extra)
        self.proc = subprocess.Popen(self.cmd, cwd=work, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                     text=True, bufsize=1, env=env)
        self.rus = True
        self.frames = 0
        self.hold_frames = int(os.environ.get("NEODIA_TEST_KEY_HOLD", "1"))
        self.command_settle = int(os.environ.get("NEODIA_TEST_COMMAND_SETTLE", "10"))
        self.send("sound off")

    def __enter__(self):
        return self

    def __exit__(self, *_):
        try:
            if self.proc.poll() is None:
                self.send("quit")
            self.proc.communicate(timeout=5)
        except (OSError, subprocess.TimeoutExpired):
            self.proc.kill()
            self.proc.communicate(timeout=5)

    def send(self, line):
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    def wait(self, n):
        self.frames += n
        self.send(f"wait {n}")

    def press(self, scan, extra=None):
        mods = () if extra is None else (extra,) if isinstance(extra, int) else extra
        self.send("hold " + " ".join(f"{key:x}" for key in (scan, *mods)))
        if self.hold_frames > 1:
            self.wait(self.hold_frames - 1)
        self.send("release")
        self.frames += 2

    def type(self, text):
        for c in text:
            lower = c.lower()
            if lower in LAT or lower in RUS or c == "_" or lower == "ё":
                wanted = lower in RUS or lower == "ё"
                if wanted != self.rus:
                    self.press(0x480, 0x440)
                    self.rus = wanted
            if lower == "ё":
                self.press(0x108, (0x280,) if c == lower else (0x280, 0x440))
            elif c in "+*%":
                self.press({"+": 0x001, "*": 0x708, "%": 0x110}[c], 0x440)
            elif lower in RUS:
                self.press(RUS[lower], None if c == lower else 0x440)
            elif lower in LAT:
                self.press(LAT[lower], None if c == lower else 0x440)
            else:
                self.press(PUNCT[c], 0x440 if c == "?" else None)

    def enter(self):
        self.press(0x608)

    def ask(self, text, settle=None):
        self.type(text)
        self.enter()
        self.wait(self.command_settle if settle is None else settle)

    def peek(self, address, size=2):
        words = (size + (address & 1) + 1) // 2
        start = address & ~1
        self.send(f"peeku {start:06o} {words}")
        buf = bytearray()
        for i in range(words):
            line = self.proc.stdout.readline()
            match = PEEK.fullmatch(line.strip())
            if not match or int(match.group(1), 8) != start + 2 * i:
                raise RuntimeError(f"Bad emulator reply: {line!r}")
            buf.extend(int(match.group(2), 8).to_bytes(2, "little"))
        return bytes(buf[address & 1: (address & 1) + size])

    def word(self, address):
        return int.from_bytes(self.peek(address), "little")

    def ram(self, address, length):
        self.send(f"ramhex {address:x} {length}")
        result = bytes.fromhex(self.proc.stdout.readline())
        assert len(result) == length
        return result

    def rows(self, address, count=ROWS, width=COLS, *, physical=False):
        read = self.ram if physical else self.peek
        data = read(address, width * count).decode("cp866")
        data = data.translate(str.maketrans(bytes([0xfa, 0xfb]).decode("cp866"), "«»"))
        return [data[i:i + width] for i in range(0, len(data), width)]

    def screen(self, address, continued, count=ROWS, width=COLS, *, physical=False):
        rows = self.rows(address, count, width, physical=physical)
        wrap = self.peek(continued, count)
        lines = []
        for row, join in zip(rows, wrap):
            join &= 3
            left = (row[:TALK_COLS] if width == COLS else row).rstrip()
            if lines and join:
                lines[-1] += (" " if join == 2 else "") + left
            else:
                lines.append(left)
        return "\n".join(lines).rstrip()

    def operations(self, address, count=ROWS):
        return "\n".join(row[OPS_X:].rstrip() for row in self.rows(address, count)).rstrip()

    def shot(self, path):
        self.send(f"shot {path}")

    def trace(self):
        self.send("trace 1")
        return self.proc.stdout.readline().strip()
