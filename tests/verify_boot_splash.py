#!/usr/bin/env python3
"""Verify all startup-title pixels and time the physical TAS root in NeonBTL."""

from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
from hashlib import file_digest, sha256
from pathlib import Path
import json
import struct
import subprocess

import numpy as np
from PIL import Image

from verify import FD, IDE, LEGACY, READY, ROM, ROOT, Neon, Verify
from verify_rev2 import boot_tables, byte, video_address
from splash_art import (CELL, DISPLAY_WIDTH, SCAN_START, SCAN_WIDTH, SLOGAN_TOP,
                        TITLE_TOP, WAVE_WIDTH, boot_palette, neonbtl_rgb, raster,
                        slogan_palette, slogan_rows)

FRAME_US = 40_000
SHOW_US = 7_000_000
TITLE_FRAMES = SHOW_US // FRAME_US
CASES = ((2048, False), (4096, False), (2048, True), (4096, True))


def trace_tas_frame(neon):
    neon.send("tastrace 1")
    neon.frames += 1
    events = []
    while True:
        row = neon.proc.stdout.readline().strip()
        if row == "tastrace-end":
            return events
        parts = row.split()
        if len(parts) != 2 or not all(part.isdecimal() for part in parts):
            raise RuntimeError(f"Bad TAS trace reply: {row!r}. Rebuild the NeonBTL harness.")
        events.append(tuple(map(int, parts)))


def screenshot(neon, folder, name):
    neon.shot(name)
    video_address(neon, 0o10)  # Synchronize with the runner after the write.
    return Image.open(folder / name)


def check_pixels(frame, index, mask, colors, slogan):
    pixels = np.asarray(frame)
    assert pixels.shape == (600, 832, 3)
    expected = np.zeros((300, DISPLAY_WIDTH, 3), dtype=np.uint8)
    phase = index * 3 % WAVE_WIDTH
    ink = colors[1 + ((np.arange(DISPLAY_WIDTH) - phase) % WAVE_WIDTH) // 16]
    expected[TITLE_TOP:TITLE_TOP + CELL] = mask[..., None] * ink
    # Coverage is constant, while the leading three bands use successive inks.
    age = index - SCAN_START - np.arange(DISPLAY_WIDTH) // SCAN_WIDTH
    tint = np.select([age == 1, age == 2, age == 3], [12, 8, 4], default=0)
    indices = np.where(age > 0, slogan + tint, 0)
    palette = np.asarray([neonbtl_rgb(c) for c in slogan_palette()], dtype=np.uint8)
    expected[SLOGAN_TOP:SLOGAN_TOP + len(slogan)] = palette[indices]
    assert np.array_equal(pixels, expected.repeat(2, axis=0).repeat(2, axis=1)), f"Raster at frame {index}"
    return sha256(pixels.tobytes()).hexdigest()


def show_case(v, harness, ram, stock, media):
    name = f"{ram}-{'stock' if stock else '3F'}"
    folder, hd, fd = v.images(name)
    with Neon(folder, hd, fd if stock else None, ram, rom=LEGACY if stock else ROM,
              harness=harness) as neon:
        neon.wait(125)
        while byte(v, neon, "phase") != 4 and neon.frames < 800:
            neon.wait(1)
        assert neon.frames < 800, neon.trace()
        console, title = boot_tables(v, neon)
        mask = np.unpackbits(np.frombuffer(b"".join(raster(1)), dtype=np.uint8),
                             bitorder="little").reshape(CELL, DISPLAY_WIDTH)
        mask[:, 1::2] = 0
        slogan = np.array([list(row) for row in slogan_rows()], dtype=np.uint8)
        colors = np.array([neonbtl_rgb(word) for word in boot_palette()], dtype=np.uint8)
        trace, hashes = [], []
        for _ in range(TITLE_FRAMES + 100):
            trace.extend(trace_tas_frame(neon))
            root = video_address(neon, 0o10)
            if root == console:
                assert hashes, "Console opened before the title"
                break
            if root in title:
                with screenshot(neon, folder, "frame.ppm") as frame:
                    hashes.append(check_pixels(frame, len(hashes), mask, colors, slogan))
                    if media:
                        frame.save(folder / f"boot-{len(hashes) - 1:03}.png")
                        if len(hashes) == 1 + SCAN_START + DISPLAY_WIDTH // SCAN_WIDTH + 3:
                            frame.save(media / "splash.png")
        assert len(hashes) == TITLE_FRAMES, (name, len(hashes))
        samples = [(t, root) for t, root in trace if root in title]
        assert len(samples) == TITLE_FRAMES and len({root for _, root in samples}) == 3, name
        start = samples[0][0]
        end = next(t for t, root in trace if root == console)
        error = end - start - SHOW_US
        jitter = max(abs(t - start - i * FRAME_US) for i, (t, _) in enumerate(samples))
        assert abs(error) <= 250 and jitter <= 500, (name, error, jitter)
        if media:
            for i in range(25):
                with screenshot(neon, folder, "shell.ppm") as frame:
                    frame.save(folder / f"boot-{TITLE_FRAMES + i:03}.png")
                    if i == 0:
                        frame.save(media / "interface.png")
                neon.wait(1)

        v.boot(neon, ram)
        assert neon.word(v.sym["_boot_probe"]) == READY
        assert video_address(neon, 0o10) == console
        palette = video_address(neon, 0o04)
        assert palette == console - v.tas
        assert not any(neon.ram(palette + 128, 32) + neon.ram(palette + 384, 32))
        assert not byte(v, neon, "graphics_active") and not v.screen(neon).strip()
        free = v.memory_layout(neon, ram)["free_pages"]
        for letter in "ресурсы":
            neon.type(letter)
            neon.wait(3)
        assert byte(v, neon, "length") == 7
        neon.enter()
        neon.wait(100)
        assert "РЕСУРСЫ" in v.screen(neon), v.screen(neon)
    if media:
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-framerate", "25", "-i", str(folder / "boot-%03d.png"),
                        "-c:v", "libx264", "-vf", "scale=out_color_matrix=bt709,format=yuv420p",
                        "-color_primaries", "bt709", "-colorspace", "bt709", "-color_trc", "bt709",
                        "-crf", "14", "-movflags", "+faststart", str(media / "boot.mp4")], check=True)
    print(f"{name}: {TITLE_FRAMES} frames, {end - start} us, {free} banks free", flush=True)
    return {"ram_kib": ram, "rom": "stock" if stock else "3F", "visible_frames": len(hashes),
            "start_us": start, "console_us": end, "duration_us": end - start,
            "max_frame_offset_us": jitter, "free_banks": free,
            "frames_sha256": sha256("".join(hashes).encode()).hexdigest()}


def damaged_title(v, harness):
    folder, hd, _ = v.images("corrupt-splash-module")
    with hd.open("r+b") as image:
        image.seek(736 * 512)
        table = image.read(512)
        magic, version, count = struct.unpack_from("<4sHH", table)
        splash_slot = 12
        assert (magic, version) == (b"KIDX", 1) and count > splash_slot
        first, _ = struct.unpack_from("<HH", table, 8 + splash_slot * 4)
        image.seek(first * 512)
        old = image.read(1)[0]
        image.seek(first * 512)
        image.write(bytes([old ^ 1]))
    with Neon(folder, hd, ram=2048, harness=harness) as neon:
        v.boot(neon, 2048)
        console, _ = boot_tables(v, neon)
        assert video_address(neon, 0o10) == console
        return v.memory_layout(neon, 2048)["free_pages"]


def verify(release, work, harness, media):
    v = Verify(release, work)
    if media:
        media.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(4) as pool:
        cases = [pool.submit(show_case, v, harness, ram, stock,
                             media if (ram, stock) == CASES[0] else None)
                 for ram, stock in CASES]
        results = [case.result() for case in cases]
    assert len({result["frames_sha256"] for result in results}) == 1
    free_on_error = damaged_title(v, harness)
    assert free_on_error == results[0]["free_banks"]
    hashes = {}
    for name in (IDE, FD):
        with (release / name).open("rb") as image:
            hashes[name] = file_digest(image, "sha256").hexdigest()
    report = {"emulator": "NeonBTL", "physical_hardware": "untested", "images_sha256": hashes,
              "target_duration_us": SHOW_US, "runs": results,
              "damaged_splash": {"console_reached": True, "free_banks": free_on_error}}
    (work / "verification.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--release", type=Path, default=ROOT / "build/neodia-0.6-rev2" if (ROOT / "build/neodia-0.6-rev2").is_dir()
                        else ROOT / "archive/build/neodia-0.6-rev2")
    parser.add_argument("--work", type=Path, default=ROOT / "build/rev2-splash-timing")
    parser.add_argument("--harness", type=Path, required=True)
    parser.add_argument("--media", type=Path)
    args = parser.parse_args()
    verify(args.release.resolve(), args.work.resolve(), args.harness.resolve(),
           args.media.resolve() if args.media else None)
