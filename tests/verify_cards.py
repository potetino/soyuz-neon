#!/usr/bin/env python3
"""Boot a release on the NeonBTL board and verify both expansion cards."""
import argparse
import array
import concurrent.futures
import json
import math
from pathlib import Path
import socket
import struct
import subprocess
import wave

from verify import LEGACY, Verify, digest
from verify_layout import LayoutNeon, ask, close, data, expect
from verify_panel import Capture
from verify_rev2 import ABORT, video_address


def apple_rows(v, n, font):
    """Read back the Neon scanout through its descriptors and identify Apple glyphs."""
    # Follow the active TAS to the first Apple line instead of assuming a TAO offset.
    tas = video_address(n, 0o10)
    table = video_address(n, tas + 4 * (2 + v.text_top + v.row_scans))
    desc = struct.unpack("<192I", n.ram(table, 768))
    alphabet = {tuple(b & 127 for b in font[(i+128)*8:(i+129)*8]): chr(i) for i in range(32, 127)}
    rows, modes = [], set()
    for row in range(24):
        raster = []
        for line in desc[row*8:row*8+8]:
            mode = (line >> 22) & 15
            if mode not in (13, 14):
                return [], []
            modes.add(mode)
            plane = n.ram((line & 0xfffff)*4 + 24, 160)
            bits = 4 if mode == 14 else 2
            dots = [int(bool(b >> i & ((1 << bits)-1))) for b in plane for i in range(0, 8, bits)]
            margin = 20 if mode == 14 else 40
            raster.append(dots[margin:len(dots)-margin])
        text = ""
        for col in range(len(raster[0])//7):
            glyph = tuple(sum(dot << i for i, dot in enumerate(scan[col*7:col*7+7])) for scan in raster)
            text += alphabet.get(glyph, alphabet.get(tuple(b ^ 127 for b in glyph), "?"))
        rows.append(text.rstrip())
    return rows, sorted(modes)


def spectrum(path, tones, *, last_note=False):
    with wave.open(str(path)) as stream:
        rate = stream.getframerate()
        assert stream.getnchannels() == 1 and stream.getsampwidth() == 2
        samples = array.array("h", stream.readframes(stream.getnframes()))
    if last_note:
        # The built-in melody begins on the current quarter and ends on a full note.
        active = next(i for i in range(len(samples) - 1, -1, -1) if abs(samples[i]) > 600)
        chunk = samples[active-rate//6:active-rate//25]
    else:
        active = next(i for i, x in enumerate(samples) if abs(x) > 600)
        chunk = samples[active+rate//25:active+rate//25+rate//8]
    amps = {}
    for hz in tones:
        real = sum(x * math.cos(2*math.pi*hz*i/rate) for i, x in enumerate(chunk))
        imag = sum(x * math.sin(2*math.pi*hz*i/rate) for i, x in enumerate(chunk))
        amps[hz] = round(2*math.hypot(real, imag)/len(chunk))
    assert min(amps.values()) > 150, amps
    assert max(map(abs, samples[-rate//4:])) < 100, "PSG did not go quiet"
    return {"hz_and_amplitudes": amps, "sample_rate": rate, "frames": len(samples)}


def echo(listener):
    client, _ = listener.accept()
    with client:
        client.settimeout(35)
        with client.makefile("rb") as reader:
            request = reader.readline(100)
            assert request == b"Neon 2026\r\n", request
            client.sendall(b"ACK Neon 2026\r\n")
            assert reader.read(1) == b"", "guest did not disconnect"
            return request.decode("ascii")


def run(v, harness):
    test = {}
    w, hd, fd = v.images("cards")
    font = data(hd, "APPS/A2PICO/A2ECHR.BIN")
    with socket.socket() as server, concurrent.futures.ThreadPoolExecutor(1) as pool:
        server.bind(("127.0.0.1", 0))
        port = server.getsockname()[1]
        server.listen(1)
        server.settimeout(75)
        with LayoutNeon(w, hd, fd, extra=("-a2card", "-argon"), harness=harness, rom=LEGACY) as n:
            v.boot(n)
            panel = Capture(v, n, w) if "_panel_online" in v.sym else None

            def icons(label, *, frames=35, **states):
                if panel:
                    panel.check(label, frames=frames, **states)

            icons("boards-detected", a2="present", argon="present", network="down")
            ask(v, n, "Запусти программу Аргон", "АРГОН найдена.")
            icons("argon-ready", argon="ready", network="down", sound="ready")
            ask(v, n, "модем", "ARGON NeonBTL")
            reply = pool.submit(echo, server)
            ask(v, n, f"connect 127.0.0.1:{port}", "TCP: открыт")
            ask(v, n, "send Neon 2026", "ACK Neon 2026")
            n.shot("argon-tcp.ppm")
            icons("tcp-open", argon="ready", network="connected")
            ask(v, n, "отключись", "TCP: закрыт")
            icons("tcp-closed", network="down")
            test["tcp_request_received_by_host"] = reply.result(15)
            server.close()
            ask(v, n, f"connect 127.0.0.1:{port}", "Соединение не установлено.")
            icons("tcp-refused", network="down")
            ask(v, n, "играй EMPTY.PSG", "Объект не найден")
            n.send("sound on")
            for command, end, path, tones in [
                    ("music", "Мелодия завершена.", "melody.wav", [262]),
                    ("играй NEON.PSG", "Файл PSG доигран.", "neon-psg.wav", [262, 131, 174])]:
                n.send("wavon")
                n.ask(command, 6 if panel else 145)
                icons(path.removesuffix(".wav") + "-playing", frames=170, sound="playing")
                expect(v, n, command, end)
                n.wait(25)
                n.send("wavoff")
                n.send("wavsave " + path)
                n.word(v.sym["_fault_pc"])
                test[path] = spectrum(w / path, tones, last_note=path == "melody.wav")
                icons(path.removesuffix(".wav") + "-done", sound="ready")
            n.shot("argon-music.ppm")
            close(v,n)
            icons("argon-released", argon="present", sound="ready", network="down")
            ask(v,n,"run program A2PICO","A2PICO найдена.")
            icons("apple-before-boot", a2="present")
            n.ask("basic", 550)
            n.ask("apple PRINT 12345", 100)
            rows, modes = apple_rows(v, n, font)
            assert "12345" in rows and modes == [14], rows
            test["apple_basic"] = rows
            n.shot("apple-basic.ppm")
            icons("apple-basic", a2="ready", keyboard="dialog")
            n.ask("control program A2PICO", 100)
            n.ask("PRINT 54321", 40)
            rows, _ = apple_rows(v, n, font)
            assert "54321" in rows, rows
            n.type("PR")
            n.press(0x103, 0x440)  # Shift+3 is the Apple # in PR#3.
            n.type("3")
            n.enter()
            n.wait(40)
            n.ask("PRINT 8080", 60)
            rows, modes = apple_rows(v, n, font)
            assert "8080" in rows and 13 in modes, (rows, modes)
            test["manual_80_columns"] = rows
            n.shot("apple-80.ppm")
            icons("apple-manual", a2="ready", keyboard="manual")
            n.press(0x608, 0x280)
            n.wait(60)
            n.ask("boot disk", 2200)
            rows, modes = apple_rows(v, n, font)
            assert any("/PRODOS.2.4.2" in row for row in rows), rows
            test["apple_prodos"] = rows
            n.shot("prodos.ppm")
            icons("apple-prodos", a2="ready", keyboard="dialog")
            n.press(*ABORT)
            n.wait(75)
            assert not n.word(v.sym["_fault_pc"])
            icons("apple-released", a2="present", keyboard="dialog")
            if panel:
                test["panel"] = panel.checks
            v.measure_stack(n, "cards")
    for label, options, target, status in [
        ("empty-a2", (), "a2pico", "Карта A2PICO не найдена."),
        ("empty-argon", (), "argon", "Карта АРГОН не найдена."),
        ("second-slot", ("-a2card1615",), "a2pico", "A2PICO найдена."),
    ]:
        w,h,f = v.images(label)
        with LayoutNeon(w,h,f,harness=harness,extra=options,rom=LEGACY) as n:
            v.boot(n)
            ask(v,n,"run program "+target,status)
            if label == "second-slot":
                n.ask("basic", 550)
                n.ask("apple PRINT 75", 100)
                assert "75" in apple_rows(v,n,font)[0]
            close(v,n)
            assert not n.word(v.sym["_fault_pc"])
            v.measure_stack(n,label)
    clash = subprocess.run([harness, "-a2card1615", "-argon"], input="", text=True,
                           capture_output=True, timeout=10)
    assert clash.returncode == 2 and "conflict" in clash.stderr, clash
    return dict(test, checks=list(v.cases), stack_bytes=v.stacks, slot_conflict=clash.stderr.strip(),
                image_sha256=digest(v.build/"NEODIA.img"), emulator_sha256=digest(harness))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("release","harness","work"):
        parser.add_argument("--"+name, type=Path, required=True)
    args = parser.parse_args()
    verifier = Verify(args.release.resolve(), args.work.resolve())
    result = run(verifier, args.harness.resolve())
    (verifier.work/"cards.json").write_text(json.dumps(result, indent=2, ensure_ascii=False)+"\n")
    print("Both card windows, Apple BASIC, ProDOS, TCP, PSG audio, absent and conflicting cards passed.")
