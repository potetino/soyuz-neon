#!/usr/bin/env python3
"""Compile the local NeonBTL board and headless runner without source patches."""
from pathlib import Path
import argparse
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_NEON = ROOT.parent / "neonblt"
PREAMBLE = """#include "stdafx.h"
#include "Emubase.h"
typedef uint32_t quint32;
typedef uint16_t quint16;
typedef uint8_t quint8;
extern CMotherboard* g_pBoard;
const int NEON_SCREEN_WIDTH = 832;
const int NEON_SCREEN_HEIGHT = 300;
typedef void (CALLBACK* SCREEN_LINE_CALLBACK)(uint32_t*, const quint32*, int);
"""


def rtc_model(source, target):
    board = source.read_text(encoding="utf-8-sig")
    edits = [
        ("#include <ctime>", "#include <ctime>\n#include <cstdlib>\n#include <cstring>\n"
         "static uint64_t guestRtcTicks;\n"
         "static const char* const rtcMode = std::getenv(\"NEODIA_TEST_RTC\");"),
        ("        m_frameticks++;", "        m_frameticks++;\n        ++guestRtcTicks;"),
        ("uint8_t CMotherboard::ProcessRtcRead(uint16_t address) const\n{",
         "uint8_t CMotherboard::ProcessRtcRead(uint16_t address) const\n{\n"
         "    if ((m_PPIC & 1) || (rtcMode && std::strcmp(rtcMode, \"absent\") == 0))\n"
         "        return static_cast<uint8_t>(address);"),
        ("        return m_rtcmemory[address - 14];\n\n"
         "    time_t tnow = time(0);\n    struct tm* lnow = localtime(&tnow);",
         "        return m_rtcmemory[address - 14];\n\n"
         "    bool stopped = rtcMode && std::strcmp(rtcMode, \"frozen\") == 0;\n"
         "    time_t tnow = 45296 + (stopped ? 0 : guestRtcTicks / FRAME_TICKS_PER_SEC);\n"
         "    struct tm* lnow = gmtime(&tnow);"),
        ("void CMotherboard::ProcessRtcWrite(uint16_t address, uint8_t byte)\n{",
         "void CMotherboard::ProcessRtcWrite(uint16_t address, uint8_t byte)\n{\n"
         "    if (m_PPIC & 1)\n        return;"),
    ]
    for before, after in edits:
        if board.count(before) != 1:
            raise ValueError(f"RTC model does not match NeonBTL source at {before!r}")
        board = board.replace(before, after)
    target.write_text(board)


def ata_model(source, target):
    hard = source.read_text(encoding="utf-8-sig")
    if "m_standardAta" in hard:
        marker = "    if (m_okReadOnly || !SeekSector() ||"
        if hard.count(marker) != 1:
            raise ValueError("ATA error injection does not match the NeonBTL sector writer")
        replacement = (
            '    const char* denied = std::getenv("NEODIA_TEST_DENY_LBA");\n'
            "    if ((denied && m_lba == std::strtoul(denied, nullptr, 10)) || m_okReadOnly || !SeekSector() ||"
        )
        target.write_text("#include <cstdlib>\n" + hard.replace(marker, replacement))
        return
    edits = [
        ("    uint32_t totalsectors = (uint32_t)m_numcylinders * (uint32_t)m_numheads * (uint32_t)m_numsectors;",
         "    long position = ::ftell(m_fpFile);\n"
         "    ::fseek(m_fpFile, 0, SEEK_END);\n"
         "    uint32_t totalsectors = ::ftell(m_fpFile) / IDE_DISK_SECTOR_SIZE;\n"
         "    ::fseek(m_fpFile, position, SEEK_SET);"),
        ("        m_bufferoffset = 0;\n        m_sectorcount = 1;\n        m_status |= IDE_STATUS_BUFFER_READY",
         "        m_bufferoffset = 0;\n        m_sectorcount = 0;\n        m_status |= IDE_STATUS_BUFFER_READY"),
        ("    InvertBuffer(m_buffer);", "    // Return the ATA words in their normal polarity."),
        ("    pwBuffer[53] = 1;  // Words 54-58 are valid",
         "    pwBuffer[53] = 1;  // Words 54-58 are valid\n"
         "    pwBuffer[83] = 0x5000;  // Valid and FLUSH CACHE supported"),
        ("    size_t dwBytesWritten = ::fwrite(m_buffer, 1, IDE_DISK_SECTOR_SIZE, m_fpFile);",
         "    const char* deny = std::getenv(\"NEODIA_TEST_DENY_LBA\");\n"
         "    size_t dwBytesWritten = deny && (unsigned long)fileOffset / IDE_DISK_SECTOR_SIZE ==\n"
         "        std::strtoul(deny, nullptr, 10) ? 0 : ::fwrite(m_buffer, 1, IDE_DISK_SECTOR_SIZE, m_fpFile);"),
        ("    case IDE_COMMAND_IDENTIFY:\n",
         "    case 0xe7: // ATA FLUSH CACHE\n"
         "        if (::fflush(m_fpFile)) {\n"
         "            m_status |= IDE_STATUS_ERROR;\n"
         "            m_error = IDE_ERROR_BAD_SECTOR;\n"
         "        } else {\n"
         "            m_status &= ~IDE_STATUS_ERROR;\n"
         "            m_error = IDE_ERROR_NONE;\n"
         "        }\n"
         "        break;\n"
         "    case IDE_COMMAND_IDENTIFY:\n"),
    ]
    for before, after in edits:
        if hard.count(before) != 1:
            raise ValueError(f"ATA model does not match NeonBTL source at {before!r}")
        hard = hard.replace(before, after)
    target.write_text("#include <cstdlib>\n" + hard)


def build(root, output, model=False, ata=False, mouse=False, net=False, a2_timing=False, argon_stats=False, fd_model=False):
    scripts = root / "tests"
    emulator = root / "emulator"
    core = emulator / "emubase"
    output.parent.mkdir(exist_ok=True, parents=True)
    renderer = (emulator / "Emulator.cpp").read_text(encoding="utf-8-sig")
    start = renderer.index("uint32_t Color16Convert(uint16_t color)")
    end = renderer.index("void CALLBACK PrepareScreenLine1040x750(uint32_t* pImageBits,"
                         " const uint32_t* pLineBits, int line)\n{")
    screen = output.parent / "neon_renderer.cpp"
    screen.write_text(PREAMBLE + renderer[start:end])
    sources = [core / name for name in (
        "Board.cpp", "Processor.cpp", "Floppy.cpp", "Hard.cpp", "Disasm.cpp",
        "pit8253.cpp", "NeonSound.cpp", "A2Card.cpp", "Usart8251.cpp")]
    flags, libraries = [], []
    if (core / "ArgonCard.cpp").exists():
        sources.append(core / "ArgonCard.cpp")
    if (core / "ArgonPlay.cpp").exists():
        sources.append(core / "ArgonPlay.cpp")
        if net:
            from argon_net_model import model as net_model
            target = output.parent / "ArgonPlayNet.cpp"
            net_model(sources[-1], target)
            sources[-1] = target
        xmp = output.parent / "libargon-xmp.a"
        subprocess.run([str(emulator / "third_party/libxmp-lite/build.sh"), str(xmp)], check=True)
        libraries.append(str(xmp))
        flags.extend(("-DLIBXMP_STATIC", "-DNEONH_DEFAULT_BANK=" + json.dumps(
            str(emulator / "third_party/soundfont/TimGM6mb.sf2"))))
    if model:
        board = output.parent / "neon_rtc_model.cpp"
        rtc_model(sources[0], board)
        sources[0] = board
    if ata:
        index = sources.index(core / "Hard.cpp")
        hard = output.parent / "neon_ata_model.cpp"
        ata_model(sources[index], hard)
        sources[index] = hard
    runner = scripts / "neonh.cpp"
    code = runner.read_text(encoding="utf-8-sig")
    marker = '        else if (cmd == "peeku"'
    if marker not in code:
        marker = '        else if (cmd == "peek" || cmd == "peeku")'
    if code.count(marker) != 1:
        raise ValueError("Memory inspection command does not match NeonBTL headless runner")
    memory_command = ('        else if (cmd == "ramhex") { unsigned address = 0, length = 0;\n'
                      '            if (sscanf(arg.c_str(), "%x %u", &address, &length) == 2 &&\n'
                      '                address < 0x400000 && length <= 8192 && length <= 0x400000 - address)\n'
                      '                for (unsigned i = 0; i < length; i++)\n'
                      '                    printf("%02x", (unsigned)g_pBoard->GetRAMByteView(address + i));\n'
                      '            puts("");\n'
                      '        }\n')
    code = code.replace(marker, memory_command + marker)
    marker = '        else if (cmd == "shot")'
    if code.count(marker) != 1:
        raise ValueError("Screenshot command does not match NeonBTL headless runner")
    timing_command = '''        else if (cmd == "tastrace") {
            auto tas = []() -> uint32_t {
                return (g_pBoard->GetRAMWordView(010) |
                    (uint32_t)(g_pBoard->GetRAMWordView(012) & 15) << 16) << 2;
            };
            uint32_t previous = tas();
            for (int frames = atoi(arg.c_str()); frames > 0; ) {
                if (!g_pBoard->SystemTicks(1)) { puts("tastrace-break"); break; }
                int tick = g_pBoard->GetFrameTicks();
                if (tick == 0) { ++g_frameCount; --frames; }
                uint32_t root = tas();
                if (root != previous) {
                    printf("%llu %u\\n", ((unsigned long long)g_frameCount * FRAME_TICKS + tick) * 2,
                           (unsigned)root);
                    previous = root;
                }
            }
            puts("tastrace-end");
        }
'''
    code = code.replace(marker, timing_command + marker)
    if mouse:
        marker = '        else if (cmd == "key")'
        if code.count(marker) != 1:
            raise ValueError("Mouse command does not match NeonBTL headless runner")
        mouse_command = ('        else if (cmd == "mouse") { int dx, dy, mask;\n'
                         '            if (sscanf(arg.c_str(), "%d %d %d", &dx, &dy, &mask) == 3)\n'
                         '                g_pBoard->MouseMove(dx, dy, mask & 1, mask & 2); }\n')
        code = code.replace(marker, mouse_command + marker)
        from disk_probe import add_probe
        code = add_probe(code)
    if argon_stats:
        from argon_bus import instrument
        index = sources.index(core / "ArgonCard.cpp")
        card = output.parent / "ArgonStats.cpp"
        code = instrument(sources[index], code, card)
        sources[index] = card
    if a2_timing:
        from a2_timing import instrument
        board = output.parent / "neon_a2_timing.cpp"
        code = instrument(sources[0], code, board)
        sources[0] = board
    if fd_model:
        from fd765_model import instrument, count_buffers
        fd_board = output.parent / "FDTestBoard.cpp"
        count_buffers(sources[0],fd_board)
        sources[0] = fd_board
        index = sources.index(core / "Floppy.cpp")
        floppy = output.parent / "FloppyModel.cpp"
        code = instrument(sources[index], code, floppy)
        sources[index] = floppy
    runner = output.parent / "neon_test_runner.cpp"
    runner.write_text(code)
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++17", "-O2", "-w", *flags,
                    "-I", str(scripts), "-I", str(core),
                    "-DNEONH_DEFAULT_ROM=" + json.dumps(str(emulator / "pk11.rom")),
                    "-o", str(output), str(runner), str(screen),
                    *map(str, sources), str(emulator / "serialhost.cpp"), *libraries], check=True)
    print(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(os.environ.get("NEONBTL_ROOT", DEFAULT_NEON)))
    parser.add_argument("--output", type=Path, default=ROOT / "build/neonh")
    parser.add_argument("--rtc-model", action="store_true",
                        help="model the PC0 gate and RTC failures in a private board copy")
    parser.add_argument("--ata-model", action="store_true",
                        help="return a normal ATA IDENTIFY record in a private controller copy")
    parser.add_argument("--mouse-input", action="store_true",
                        help="expose the board's MSX mouse in the headless input stream")
    parser.add_argument("--argon-net", action="store_true",
                        help="model NET v2 with loopback TCP and a fixed UTC timestamp")
    parser.add_argument("--a2-timing", action="store_true", help="expose A2PICO stream counters in a private build")
    parser.add_argument("--argon-stats", action="store_true", help="count Argon bus transfers in a private build")
    parser.add_argument("--fd-model", action="store_true", help="inject 765 delays and media failures in a private copy")
    args = parser.parse_args()
    build(args.root.resolve(), args.output.resolve(), args.rtc_model, args.ata_model, args.mouse_input, args.argon_net, args.a2_timing, args.argon_stats, args.fd_model)
