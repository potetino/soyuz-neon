#!/usr/bin/env python3
"""Run DN acceptance scenarios in NeonBTL on private image copies."""
from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from pathlib import Path
from zipfile import ZipFile
import json
import os
import re
import shutil
import struct
import sys
import time

from neon import Neon, HARNESS, ROM, NEON, symbols, ROOT
sys.path.insert(0, str(ROOT / "tools"))
import dnfs

READY = 0o44116
IDE = "NEODIA.img"
FD = "NEODIA-DATA.dsk"
LEGACY = NEON / "emulator/pk11.rom"
PREVIOUS = ROOT / "archive/release/neodia-0.3"
STABLE = ROOT / "release/neodia-0.5"
SECTOR = dnfs.BLOCK
LOCAL_NAMES = json.loads((ROOT / "data/names.json").read_text())


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def files(path, ide):
    return dnfs.inspect(dnfs.volume(path, ide), 1 if ide else 2)


def previous_image():
    archive = PREVIOUS / "NEODIA-0.3.zip"
    if not archive.is_file():
        return None
    folder = "NEODIA-0.3/release/neodia-0.3/"
    with ZipFile(archive) as package:
        image = package.read(folder + IDE)
        report = json.loads(package.read(folder + "verification.json"))
    assert sha256(image).hexdigest() == report["images_sha256"][IDE]
    return image


def fixture(path, additions, ide=False):
    original = path.read_bytes()
    info = files(path, ide)
    additions = {LOCAL_NAMES.get(name, name) if name not in info["files"] and
                 LOCAL_NAMES.get(name) in info["files"] else name: data
                 for name, data in additions.items()}
    entries = [(name, f["type"], f["flags"], f["payload"]) for name, f in info["files"].items()
               if name not in additions]
    entries.extend((name, *data) for name, data in additions.items())
    if ide:
        start = dnfs.IDE_BASE * SECTOR
        packed = dnfs.pack(entries, 1, info["serial"])
        path.write_bytes(original[:start] + packed + original[start + len(packed):])
    else:
        path.write_bytes(dnfs.pack(entries, 2, info["serial"], original[:SECTOR]))


def stack_peak(n, sym):
    if "__stack_floor" not in sym and "__stack_top" not in sym:
        # Releases before the linker exported bounds used a fixed 2 KiB stack.
        assert "__stack_guard" not in sym
        floor, top = 0o134000, 0o140000
    else:
        floor, top = sym["__stack_floor"], sym["__stack_top"]
    assert floor < top and not (floor | top) & 1
    if "__stack_guard" in sym:
        guard = sym["__stack_guard"]
        assert n.peek(guard, floor-guard) == b"\xaa" * (floor-guard), "Stack guard overwritten"
        low = n.word(sym["_stack_min"])
        assert floor <= low <= top
    else:
        low = top
    stack = n.peek(floor, top-floor)
    offset = next((i for i in range(0, len(stack), 2) if stack[i:i+2] != b"\xaa\xaa"), len(stack))
    assert offset > 0, "Stack watermark reached its floor"
    return top - min(floor + offset, low)


class Verify:
    def __init__(self, build, work):
        self.build, self.work = build, work
        self.work.mkdir(parents=True, exist_ok=True)
        manifest = json.loads((build / "build.json").read_text())
        self.version = manifest["version"]
        self.card_revision = "1.8" if manifest.get("milestone") == "cards" else "1.1"
        self.layout = manifest.get("milestone") in ("layout", "cards")
        self.rev2 = manifest.get("milestone") in ("rev2", "layout", "cards")
        self.abi_minor = manifest.get("abi_minor", 1)
        self.rows = manifest.get("text_rows", 23)
        self.cols = manifest.get("text_columns", 48)
        self.text_top = manifest.get("text_top", 24)
        self.row_scans = manifest.get("row_scans", 10)
        self.video_pages = manifest.get("video_pages", 3)
        self.sym = symbols(build / "build/kernel.symbols")
        self.tas = manifest.get("console_tas", 0o1000 if "_help_open" in self.sym else 0o2000)
        self.cells_offset = manifest.get("ui_cells_arena_offset")
        self.boot_symbols = symbols(build / "build/sector.symbols")
        self.previous_image = previous_image()
        self.cases = {}
        self.latency = None
        self.stacks = {}

    def images(self, name):
        folder = self.work / name
        folder.mkdir(exist_ok=True)
        h, f = folder / IDE, folder / FD
        # Private copy-on-write clones keep concurrent 250 MiB CF tests small.
        import subprocess
        if (sys.platform != 'darwin' or h.exists() or
                subprocess.run(['/bin/cp','-c',self.build/IDE,h]).returncode):
            shutil.copyfile(self.build / IDE, h)
        shutil.copyfile(self.build / FD, f)
        return folder, h, f

    def boot(self, n, ram=2048):
        n.wait(150)
        while n.word(self.sym["_boot_probe"]) != READY and n.frames < 1200:
            n.wait(5)
        assert n.word(self.sym["_boot_probe"]) == READY, n.trace()
        assert n.word(self.sym["_trap_count"]) == 1, "BPT"
        assert n.word(self.sym["_boot_abi"]) == 1, "TRAP and mailbox size"
        assert n.word(self.sym["_ram_banks"]) == ram // 8, n.trace()
        assert not n.word(self.sym["_fault_pc"]), n.trace()
        return round(n.frames * 0.04, 2)

    def abi_info(self, n):
        return struct.unpack("<4H", n.peek(self.sym["_abi_mailbox"] + 566, 8))

    def cell_address(self, n):
        if self.cells_offset is None:
            return self.sym["_ui_cells"]
        return (n.word(self.sym["_arena_bank"]) << 8) + self.cells_offset

    def text_rows(self, n):
        return n.rows(self.cell_address(n), self.rows, self.cols, physical=self.cells_offset is not None)

    def screen(self, n):
        return n.screen(self.cell_address(n), self.sym["_ui_continued"], self.rows, self.cols,
                        physical=self.cells_offset is not None)

    def operations(self, n):
        if self.cols != 48:
            bank, width, head, count, back = struct.unpack("<H4B", n.peek(self.sym["_operations"], 6))
            address = (n.word(self.sym["_arena_bank"]) + bank) << 8
            size = width + 1
            contents = n.ram(address, 128 * size)
            shown = min(count - back, self.rows)
            first = head + 1 - back - shown
            indexes = [((first + i) & 127) * size for i in range(shown)]
            return "\n".join(contents[i + 1:i + size].decode("cp866").rstrip() for i in indexes)
        return n.operations(self.sym["_ui_cells"], self.rows)

    def name(self, name):
        return LOCAL_NAMES.get(name, name) if self.cols != 48 and not self.layout else name

    def get(self, n, label, phrase):
        if self.cols != 48 and not self.layout:
            for old, new in LOCAL_NAMES.items():
                phrase = phrase.replace(old, new)
        screen = self.screen(n)
        for _ in range(14):
            if phrase in screen:
                break
            n.wait(3)
            screen = self.screen(n)
        assert phrase in screen, f"{label}: {phrase!r}\n{screen}"
        self.cases[label] = screen

    def operation(self, n, label, pattern):
        import re
        if self.cols != 48 and not self.layout:
            for old, new in LOCAL_NAMES.items():
                pattern = pattern.replace(re.escape(old), re.escape(new))
        for _ in range(10):
            text = self.operations(n)
            if re.search(pattern, text):
                self.cases[label] = text
                return
            n.wait(3)
        raise AssertionError(f"{label}: {pattern!r}\n{text}")

    def measure_stack(self, n, name):
        self.stacks[name] = stack_peak(n, self.sym)

    def cold_one(self, setup):
        index, ram, diskette, stock = setup
        folder, h, f = self.images(f"cold-{index:02d}")
        rom = LEGACY if stock else ROM
        with Neon(folder, h, f if diskette else None, ram, rom=rom) as n:
            elapsed = self.boot(n, ram)
            if self.rev2:
                assert not self.screen(n).strip()
            else:
                assert "Готов к работе" in self.screen(n)
            assert n.peek(self.sym["_safe_mode"], 1) == b"\0", self.operations(n)
            map_bytes = n.word(self.sym["_rom_map_bytes"])
            assert map_bytes * 32 == ram, (rom.name, ram, map_bytes)
            memory = self.memory_layout(n, ram) if "_system_pages" in self.sym else {}
        return dict(number=index, ram_kib=ram, fd1=diskette, rom=rom.name,
                    firmware_map_bytes=map_bytes, elapsed_upper_s=elapsed, **memory)

    def memory_layout(self, n, ram):
        arena, pages, video, fixed, free = [
            n.word(self.sym["_" + s]) for s in
            ("arena_bank", "arena_pages", "video_bank", "system_pages", "available")
        ]
        a, v = arena << 8, video << 8
        assert a % 4096 == v % 4096 == 0
        assert a + pages * 8192 <= ram * 1024
        assert v > 0 and v + self.video_pages * 8192 <= ram * 1024
        reserved = 10 if self.cols == 48 else 11
        if fixed == reserved + self.video_pages:
            assert v == a + reserved * 8192
        else:
            assert fixed == reserved and (v + self.video_pages * 8192 <= a or a + pages * 8192 <= v)
        panel_banks = n.peek(self.sym["_panel_online"], 1)[0] if "_panel_online" in self.sym else 0
        # The dialogue build keeps grammar, the v2 volume and phrase index warm.
        cached = 3 if "_help_open" in self.sym else int(self.cols != 48)
        budget = self.build / "memory.json"
        if budget.is_file():
            names = list(json.loads(budget.read_text())["modules"])
            if "music_dir" in names:
                # MOD_PHRASES.WARMUP calls MOD_UNDERSTAND. Check each
                # 4-byte BankRef serial, including the missing-panel case.
                warm = {"volume2", "grammar", "phrases", "understand"}
                loaded = {name for i, name in enumerate(names)
                          if n.word(self.sym["_modules"] + 4*i + 2)}
                extra_pages = 0
                if "_dictionary" in self.sym and ram>=2048:
                    warm.add("resolve")
                    # Layer has a BankRef and six u16 fields. Count leases from the
                    # explicit page count, not the measured free-space result.
                    for i in range(2):
                        layer=self.sym["_dictionary"] + i*16
                        if n.word(layer+2):
                            loaded_pages=n.word(layer+12)
                            assert loaded_pages>0
                            cached_pages=(loaded_pages+15)//16
                            extra_pages+=cached_pages
                assert loaded == (warm | ({"panel"} if panel_banks else set())), loaded
                cached = len(warm) + extra_pages
        assert free == pages - fixed - cached - panel_banks and free >= 9, (ram, pages, fixed, free)
        return dict(arena_ur=arena, video_ur=video, arena_pages=pages,
                    system_pages=fixed, free_pages=free)

    def cold(self):
        matrix = [
            (512, True, False), (512, False, False), (1024, True, False),
            (2048, False, False), (2048, True, False), (4096, True, False),
            (4096, False, False), (512, True, True), (2048, True, True), (4096, True, True),
        ]
        with ThreadPoolExecutor(max_workers=4) as pool:
            return list(pool.map(self.cold_one, ((i, *m) for i, m in enumerate(matrix, 1))))

    def resources(self, ata_harness=None):
        folder, h, _ = self.images("resources")
        with Neon(folder, h) as n:
            self.boot(n)
            if self.rev2:
                n.ask("ресурсы", 55)
            if "_system_pages" in self.sym:
                memory = self.memory_layout(n, 2048)
                free = memory["free_pages"]
                capacity = memory["arena_pages"] - memory["system_pages"]
                assert self.abi_info(n) == (256, 2048, capacity, free)
                self.cases["abi-1.1-meminfo"] = [256, 2048, capacity, free]
            self.get(n, "resources-memory", "1 ОЗУ 2048 КиБ по ПЗУ")
            initial = files(h, True)["files"]
            free_blocks = dnfs.BLOCKS - dnfs.DATA_START - sum((f["size"] + 511) // 512 for f in initial.values())
            self.get(n, "resources-free-space", f"2 CF {free_blocks / 2:g} КиБ свободно")
            self.get(n, "resources-defer-floppy", "3 FD1 опрос по выбору")
            assert n.word(self.sym["_rom_map_bytes"]) == 64
            n.shot("01-resources.ppm")
            n.ask("1", 25)
            if "_system_pages" in self.sym:
                reserve = (10 if self.cols == 48 else 11) * 8 + self.video_pages * 8
                self.get(n, "resources-reservation", f"Ядро и экран {reserve} КиБ")
                remaining = n.word(self.sym["_available"]) * 8
                total_pool = capacity * 8
                self.get(n, "resources-bank-pool", f"Пул {total_pool} КиБ\nСвободно {remaining} КиБ")
                n.shot("02-memory.ppm")
                self.measure_stack(n, "memory-info")
            else:
                self.get(n, "resources-reservation", "Выделено NEODIA 96 КиБ")
            n.ask("2", 90)
            self.get(n, "resources-legacy-ata", "Ёмкость ATA не получена.")
            self.get(n, "resources-volume-capacity", "Том DNFS 64 КиБ")
            self.get(n, "resources-files", "HELLO.TXT")
            n.ask("3", 55)
            self.get(n, "resources-no-floppy", "Диск отсутствует.")
            n.ask("ресурсы", 35)
            self.get(n, "resources-refresh", "3 FD1 нет дискеты")
            if "_system_pages" in self.sym:
                n.ask("кто ты")
                self.get(n, "resources-identity", "Н1806ВМ2")
                assert self.abi_info(n) == (6, 0, 1, self.abi_minor)
                self.cases["abi-1.1-sysinfo"] = [6, 0, 1, self.abi_minor]
                n.type("состояние")
                n.press(0x610)
                n.wait(10)
                assert n.peek(self.sym["_input"], 7).decode("cp866") == "кто ты\0"
                n.press(0x510)
                n.wait(10)
                assert n.peek(self.sym["_input"], 10).decode("cp866") == "состояние\0"
                self.cases["banked-editor-history-and-draft"] = "Восстановлены команда и черновик"

        if ata_harness:
            folder, h, _ = self.images("ata-capacity")
            with h.open("r+b") as image:
                image.truncate(261619712)
            with Neon(folder, h, harness=ata_harness) as n:
                self.boot(n)
                if self.rev2:
                    n.ask("ресурсы", 55)
                n.ask("2", 80)
                self.get(n, "resources-media-capacity", "Ёмкость ATA 249.5 МиБ")
                self.get(n, "resources-partition-capacity", "Том DNFS 64 КиБ")
                n.shot("02-card.ppm")

        folder, h, f = self.images("resource-tests")
        before = [digest(path) for path in (h, f)]
        with Neon(folder, h, f) as n:
            self.boot(n)
            if self.cols != 48:
                n.ask("ресурсы", 65)
            free = n.word(self.sym["_available"]) if "_available" in self.sym else 0
            n.ask("6", 100)
            self.get(n, "resources-test-memory", "ОЗУ 2 КиБ OK")
            self.get(n, "resources-test-cf", "Каталог CF OK")
            self.get(n, "resources-test-fd1", "Каталог FD1 OK")
            self.get(n, "resources-test-clock", "Таймер ВИ53 OK")
            self.get(n, "resources-test-await-key", "ВК: тест ввода. АР2: выход.")
            assert "Клав. ВВ79 OK" not in self.screen(n)
            n.enter()
            self.get(n, "resources-test-key", "Клав. ВВ79 OK")
            self.get(n, "resources-test-complete", "Тесты завершены.")
            self.operation(n, "resources-test-live-log", r"ТЕСТ\s+OK\n\s+Клав\. ВВ79")
            n.shot("03-tests.ppm")
            n.ask("тесты", 100)
            n.press(0x080)
            self.get(n, "resources-test-cancel", "Тесты отменены.")
            n.ask("помощь")
            self.get(n, "resources-return-to-dialogue", "Кто ты? Сколько памяти?")
            self.measure_stack(n, "resources")
            if free:
                assert free == n.word(self.sym["_available"])
                self.cases["resources-test-released-bank"] = free
        assert before == [digest(path) for path in (h, f)]
        self.cases["resources-tests-read-only"] = before

    def stable_volume(self):
        baseline_symbols = STABLE / "build/kernel.symbols"
        if "_system_pages" not in self.sym or not baseline_symbols.is_file():
            return
        folder, h, f = self.images("volume-from-0.5")
        h.write_bytes((STABLE / IDE).read_bytes())
        shutil.copyfile(STABLE / FD, f)
        original = symbols(baseline_symbols)
        with Neon(folder, h, f) as n:
            n.wait(620)
            assert n.word(original["_boot_probe"]) == READY, n.trace()
            n.ask("Запомни факт оператор александр")
            n.ask("да", 38)
            assert "Изменение знаний сохранено." in n.screen(original["_ui_cells"], original["_ui_continued"])
            n.ask("Покажи игры на втором диске", 45)
            assert "ORBITA.DNA" in n.screen(original["_ui_cells"], original["_ui_continued"])
        start = dnfs.IDE_BASE * SECTOR
        end = start + dnfs.BLOCKS * SECTOR
        old_volume = h.read_bytes()[start:end]
        current = (self.build / IDE).read_bytes()
        with h.open("r+b") as disk:
            disk.write(current[:start])
            disk.seek(end)
            disk.write(current[end:])
        shutil.copyfile(self.build / FD, f)
        assert h.read_bytes()[start:end] == old_volume
        with Neon(folder, h, f) as n:
            self.boot(n)
            assert n.peek(self.sym["_safe_mode"], 1) == b"\0"
            self.get(n, "0.5-volume-restored-context", "Контекст восстановлен.")
            n.ask("знания")
            self.get(n, "0.5-volume-retained-fact", "оператор = александр")
            n.ask("Запусти первую", 45)
            self.get(n, "0.5-volume-retained-app-selection", "МАЯК. Дежурство у сигнальной станции.")

    def removable_catalogs(self):
        for damaged in (False, True):
            folder, h, f = self.images(f"fd-secondary-{int(damaged)}")
            image = bytearray(f.read_bytes())
            second = bytearray(image[2 * SECTOR:3 * SECTOR])
            field = second.index(self.name("SIGNAL.TXT").encode("cp866"))
            second[field:field + 14] = b"SECOND.TXT".ljust(14, b"\0")
            struct.pack_into("<H", second, 6, 2)
            struct.pack_into("<H", second, SECTOR - 2, dnfs.crc_hqx(second[:-2], dnfs.CRC_START))
            image[2 * SECTOR:3 * SECTOR] = second
            if damaged:
                image[SECTOR] ^= 1
            f.write_bytes(image)
            before = digest(f)
            with Neon(folder, h, f) as n:
                self.boot(n)
                n.ask("Прочитай SECOND.TXT со второго диска", 50)
                label = "fd-mount-from-secondary" if damaged else "fd-mount-newer-secondary"
                self.get(n, label, "Проверка связи. Маяк на связи.")
            assert digest(f) == before

    def clock_recovery(self, harness):
        def shown_time(n, table):
            hours, minutes_seconds = struct.unpack("<HH", n.peek(table["_rtc_now"], 4))
            return f"{hours:02}:{minutes_seconds >> 8:02}:{minutes_seconds & 255:02}"

        legacy_symbols_path = PREVIOUS / "build/kernel.symbols"
        if self.previous_image and legacy_symbols_path.is_file():
            folder, h, _ = self.images("clock-regression-0.3")
            h.write_bytes(self.previous_image)
            legacy_symbols = symbols(legacy_symbols_path)
            with Neon(folder, h, ram=512, harness=harness) as n:
                n.wait(550)
                assert n.word(legacy_symbols["_boot_probe"]) == READY
                assert shown_time(n, legacy_symbols) == "04:02:00"
                n.wait(50)
                assert shown_time(n, legacy_symbols) == "04:02:00"
            self.cases["clock-gate-on-0.3"] = "04:02:00 remained unchanged across two seconds"

        for mode in ("gated", "absent", "frozen"):
            folder, h, _ = self.images(f"clock-{mode}")
            env = dict(os.environ, NEODIA_TEST_RTC=mode)
            with Neon(folder, h, ram=512, harness=harness, env=env) as n:
                self.boot(n, 512)
                n.wait(250 if mode == "frozen" else 35)
                assert n.peek(self.sym["_clock_elapsed"], 1)[0] == (mode != "gated")
                before = shown_time(n, self.sym)
                counter = n.word(self.sym["_clock_seconds"])
                n.wait(50)
                after = shown_time(n, self.sym)
                assert before != after and n.word(self.sym["_clock_seconds"]) - counter == 2
                if mode == "gated":
                    assert after.startswith("12:35:")
                self.cases[f"clock-{mode}-advances"] = [before, after]
                n.ask("помощь")
                self.get(n, f"keyboard-clock-{mode}", "Кто ты? Сколько памяти?")
                if mode == "absent":
                    n.ask("Удали HELLO.TXT на первом диске")
                    self.get(n, "confirm-clock-absent", "Разрешить удаление HELLO.TXT")
                    n.wait(900)
                    self.get(n, "confirm-expires-without-rtc", "Время на ответ истекло.")
                    n.ask("время", 45)
                    self.operation(n, "fallback-clock-command", r"ЧАСЫ\s+OK")
                    assert re.search(r"\+\d{2}:\d{2}:\d{2}", self.screen(n)), self.screen(n)
                    n.shot("04-clock-fallback.ppm")
            assert self.name("HELLO.TXT") in files(h, True)["files"]

    def flow(self):
        folder, h, f = self.images("dialog")
        with Neon(folder, h, f) as n:
            self.boot(n)
            n.shot("01-ready.ppm")
            n.type("Кто ты?")
            start = n.frames
            n.enter()
            while "ПК-11/16" not in self.screen(n) and n.frames - start < 50:
                n.wait(1)
            self.get(n, "sysinfo", "ПК-11/16 Союз-Неон")
            self.latency = round((n.frames - start) * 0.04, 2)
            assert self.latency <= 2
            n.ask("Сколько памяти?")
            self.get(n, "memory", "2048 КиБ")
            n.ask("Ёмкость")
            self.get(n, "russian-and-unknown", "Не понимаю слово" if self.cols != 48 else "Есть незнакомые слова.")
            n.ask("Состояние")
            n.press(0x610)
            n.enter()
            n.wait(40)
            self.get(n, "command-history", "Текущий диск: 1")

            n.ask("Покажи игры на втором диске", 22)
            self.get(n, "filelist", "2   ORBITA.DNA")
            n.ask("Запусти её")
            self.get(n, "ambiguity", "Какой объект?")
            n.press(0x080)
            self.get(n, "cancel-clarification", "Отменено.")
            n.ask("Запусти первую")
            self.get(n, "app-start", "Дежурство у сигнальной станции.")
            n.ask("3", 18)
            self.get(n, "app-return", "Приложение завершилось. Диалог открыт.")
            n.ask("Скопируй её на первый диск", 0)
            self.operation(n, "copy-active-journal", r"КОПИЯ\s+\.\.\.\n\s+MAYAK\.DNA")
            n.wait(65)
            self.get(n, "copy", "Скопировано и проверено: MAYAK.DNA")
            self.operation(n, "copy-result-journal", r"КОПИЯ\s+OK\n\s+MAYAK\.DNA")
            n.shot("02-dialog.ppm")
            n.ask("Скопируй её на первый диск")
            self.get(n, "overwrite-prompt", "Разрешить перезапись MAYAK.DNA")
            n.ask("нет")
            self.get(n, "overwrite-declined", "Отменено.")
            n.ask("Скопируй её на первый диск")
            n.ask("да", 65)
            self.get(n, "overwrite-approved", "Скопировано и проверено: MAYAK.DNA")
            n.ask("Прочитай SIGNAL.TXT со второго диска")
            self.get(n, "file-read", "Проверка связи. Маяк на связи.")
            n.ask("а" * 100, 16)
            self.get(n, "line-overflow", "Строка длиннее 96 символов.")
            n.type("помощб")
            n.press(0x503)
            n.type("ь")
            n.enter()
            n.wait(10)
            self.get(n, "line-edit", "Кто ты? Сколько памяти?")
            n.press(0x201, 0x280)
            n.ask("память")
            self.get(n, "emergency-console", "Аварийная консоль.")
            n.press(0x201, 0x280)
            n.wait(10)
            self.get(n, "emergency-exit", "Диалог восстановлен.")
            self.measure_stack(n, "dialog")

        actual = files(h, True)
        expected = files(f, False)
        assert actual["files"][self.name("MAYAK.DNA")]["payload"] == expected["files"][self.name("MAYAK.DNA")]["payload"]
        assert actual["generation"] == 3
        with Neon(folder, h, f) as n:
            self.boot(n)
            if self.rev2:
                self.operation(n, "cold-context", r"СЕАНС\s+OK")
            else:
                self.get(n, "cold-context", "Контекст восстановлен.")
            n.ask("Скопируй её на первый диск", 65)
            self.get(n, "context-object", "Скопировано и проверено: SIGNAL.TXT")
            n.ask("Переименуй SIGNAL.TXT на диск 1 как RADIO.TXT")
            self.get(n, "rename-prompt", "Переименовать SIGNAL.TXT в RADIO.TXT")
            n.ask("да", 45)
            self.get(n, "rename", "Файл переименован.")
            n.ask("Удали RADIO.TXT на первом диске")
            self.get(n, "delete-prompt", "Разрешить удаление RADIO.TXT")
            n.ask("да", 45)
            self.get(n, "delete", "Файл удалён.")
        after = files(h, True)
        assert "RADIO.TXT" not in after["files"] and self.name("SIGNAL.TXT") not in after["files"]
        assert after["generation"] == 6
        return actual["files"][self.name("MAYAK.DNA")]["size"]

    def scrollback(self):
        if self.cols != 48:
            return self.full_width_scrollback()
        folder, h, f = self.images("scrollback")
        with Neon(folder, h, f) as n:
            self.boot(n)
            for command in ("память", "Кто ты?", "Диски", "память", "Состояние", "Кто ты?", "память", "память"):
                n.ask(command, 19)
            live_left = self.screen(n)
            live_right = self.operations(n)
            n.press(0x610, 0x280)
            n.wait(18)
            older_left = self.screen(n)
            assert live_left != older_left, "Conversation did not scroll"
            assert live_right == self.operations(n), "Conversation scrolling moved operations"
            n.press(0x610, (0x280, 0x440))
            n.wait(18)
            older_right = self.operations(n)
            assert live_right != older_right, "Operations did not scroll"
            assert older_left == self.screen(n), "Operation scrolling moved conversation"
            n.ask("Время", 24)
            assert older_left == self.screen(n) and older_right == self.operations(n), "History lost its anchor"
            for _ in range(2):
                n.press(0x510, 0x280)
                n.press(0x510, (0x280, 0x440))
                n.wait(14)
            self.get(n, "conversation-scrollback", "> Время")
            self.operation(n, "operation-scrollback", r"ЧАСЫ\s+OK")
            n.shot("04-scrollback.ppm")

    def full_width_scrollback(self):
        folder, h, f = self.images("scrollback")
        with Neon(folder, h, f) as n:
            self.boot(n)
            for i in range(19):
                n.ask("Сколько памяти?" if i % 4 == 0 else "время", 34)
            live = self.screen(n)
            n.press(0x610, 0x280)
            n.wait(48)
            older = self.screen(n)
            assert live != older, "Conversation did not scroll"
            n.press(0x610, (0x280, 0x440))
            n.wait(48)
            assert n.peek(self.sym["_journal"], 1) == b"\1"
            assert "ЧАСЫ" in self.screen(n)
            n.press(0x080)
            n.wait(48)
            assert older == self.screen(n), "Journal changed the dialog scroll position"
            n.ask("Время", 48)
            assert older == self.screen(n), "History lost its anchor"
            for _ in range(2):
                n.press(0x510, 0x280)
                n.wait(40)
            self.get(n, "conversation-scrollback", "> Время")
            self.operation(n, "operation-scrollback", r"ЧАСЫ\s+OK")
            n.shot("04-scrollback.ppm")

    def failures(self):
        folder, h, f = self.images("no-media")
        with Neon(folder, h) as n:
            self.boot(n)
            n.ask("Покажи игры на втором диске")
            self.get(n, "absent-fd1", "Диск отсутствует.")

        folder, h, f = self.images("file-crc")
        media = bytearray(f.read_bytes())
        bad = files(f, False)["files"][self.name("SIGNAL.TXT")]
        media[(bad["start"] + 1) * SECTOR] ^= 1
        f.write_bytes(media)
        with Neon(folder, h, f) as n:
            self.boot(n)
            n.ask("Скопируй SIGNAL.TXT со второго диска на первый диск", 65)
            self.get(n, "file-crc", "Контрольная сумма не совпала.")
        assert self.name("SIGNAL.TXT") not in files(h, True)["files"]

        folder, h, f = self.images("read-error")
        fixture(h, {"LATE.TXT": (1, 0, b"late payload\n")}, True)
        extent = files(h, True)["files"]["LATE.TXT"]["start"]
        with Neon(folder, h, f) as n:
            self.boot(n)
            with h.open("r+b") as image:
                image.truncate((dnfs.IDE_BASE + extent) * SECTOR)
            n.ask("Прочитай LATE.TXT с первого диска", 40)
            self.get(n, "read-error", "Ошибка ввода-вывода.")

        folder, h, f = self.images("full")
        root = files(h, True)
        used = sum((x["size"] + 511) // 512 for x in root["files"].values())
        fill = {}
        free = dnfs.BLOCKS - dnfs.DATA_START - used
        for i in range((free + 31) // 32):
            amount = min(free - 32 * i, 32)
            fill[f"FILL{i}.BIN"] = (1, 0, bytes([i + 1]) * amount * 512)
        fixture(h, fill, True)
        before = digest(h)
        with Neon(folder, h, f) as n:
            self.boot(n)
            n.ask("Скопируй SIGNAL.TXT со второго диска на первый диск", 40)
            self.get(n, "full-disk", "На диске нет места")
        assert digest(h) == before

        folder, h, f = self.images("lex-format")
        payload = bytearray(files(h, True)["files"][self.name("LEX.DAT")]["payload"])
        first = struct.unpack_from("<H", payload, 8)[0]
        struct.pack_into("<H", payload, first, 0xffff)
        fixture(h, {"LEX.DAT": (3, 1, payload)}, True)
        with Neon(folder, h) as n:
            self.boot(n)
            self.operation(n, "lexicon-format-journal", r"ДАННЫЕ\s+E05\n\s+LEX\.DAT")
            self.operation(n, "lexicon-format-detail", r"СЛОВАРЬ\s+E05\n\s+Номер леммы")
            n.ask("помощь")
            self.get(n, "keyboard-in-safe-mode", "Кто ты? Сколько памяти?")

        if self.previous_image:
            folder, h, f = self.images("lex-v2")
            original = dnfs.inspect(self.previous_image[dnfs.IDE_BASE * SECTOR:], 1)["files"]
            fixture(h, {key: (original[key]["type"], original[key]["flags"], original[key]["payload"])
                        for key in ("SELF.TXT", "LEX.DAT", "LEMMA.DAT", "RULE.DAT")}, True)
            with Neon(folder, h, f) as n:
                self.boot(n)
                n.ask("Покажи игры на втором диске", 45)
                self.get(n, "lexicon-v2-still-loads", "2   ORBITA.DNA")

        folder, h, f = self.images("cancel-copy")
        fixture(f, {"LONG.TXT": (1, 0, b"cancel marker\n" * 1000)})
        with Neon(folder, h, f) as n:
            self.boot(n)
            n.ask("Скопируй LONG.TXT со второго диска на первый диск", 0)
            n.press(0x080)
            n.wait(40)
            self.get(n, "cancel-copy", "Отменено.")
        assert "LONG.TXT" not in files(h, True)["files"]

        folder, h, f = self.images("stale")
        with Neon(folder, h, f) as n:
            self.boot(n)
            n.ask("Покажи игры на втором диске", 26)
            self.get(n, "persisted-selection-list", "1   MAYAK.DNA")
        payload = files(f, False)["files"][self.name("MAYAK.DNA")]["payload"]
        fixture(f, {"MAYAK.DNA": (2, 0, payload.replace(b"DNAP", b"DNAX"))})
        with Neon(folder, h, f) as n:
            self.boot(n)
            n.ask("Запусти первую")
            self.get(n, "stale-object", "Объект изменился.")

        folder, h, f = self.images("state")
        with h.open("r+b") as image:
            image.seek((dnfs.IDE_BASE + 2) * SECTOR)
            image.write(b"?" * (2 * SECTOR))
        with Neon(folder, h, f) as n:
            self.boot(n)
            if self.rev2:
                assert n.peek(self.sym["_safe_mode"], 1) == b"\1"
                self.operation(n, "damaged-state", r"СЕАНС\s+E\d+")
            else:
                self.get(n, "damaged-state", "Повреждён сеанс. Безопасный режим.")
            n.ask("Сбрось сеанс")
            n.ask("да", 35)
            self.get(n, "state-recovery", "Сеанс сброшен.")
        with Neon(folder, h, f) as n:
            self.boot(n)
            assert "Безопасный режим" not in self.screen(n)

        folder, h, f = self.images("lex")
        off = (dnfs.IDE_BASE + files(h, True)["files"][self.name("LEX.DAT")]["start"]) * SECTOR
        data = bytearray(h.read_bytes())
        data[off + 10] ^= 1
        h.write_bytes(data)
        before = digest(h)
        with Neon(folder, h, f) as n:
            self.boot(n)
            if self.rev2:
                assert n.peek(self.sym["_safe_mode"], 1) == b"\1"
            else:
                self.get(n, "damaged-lexicon", "Базовый словарь.")
            self.operation(n, "lexicon-error-journal", r"ДАННЫЕ\s+E06\n\s+LEX\.DAT")
            n.ask("ресурсы", 40)
            self.get(n, "resources-without-lexicon", "2 CF только чтение")
            n.ask("Сколько памяти?")
            self.get(n, "safe-mode-shell", "2048 КиБ")
        assert digest(h) == before

        folder, h, f = self.images("kernel-checksum")
        with h.open("r+b") as image:
            image.seek(513 * SECTOR + 10)
            value = image.read(1)
            image.seek(-1, 1)
            image.write(bytes([value[0] ^ 1]))
        with Neon(folder, h) as n:
            n.wait(680)
            trace = n.trace()
            assert trace.startswith(f"U {self.boot_symbols['_boot_failed']:06o}:"), trace
            assert "R0=000003" in trace, trace
            assert n.word(self.sym["_boot_probe"]) != READY
            self.cases["corrupt-kernel"] = trace

        folder, h, f = self.images("boot-no-ide")
        with Neon(folder, h, f, extra=("-noide",)) as n:
            n.wait(680)
            trace = n.trace()
            assert trace.startswith(f"U {self.boot_symbols['_boot_failed']:06o}:"), trace
            assert "R0=000002" in trace, trace
            self.cases["boot-no-ide"] = trace
            n.shot("05-boot-ide.ppm")

    def knowledge(self):
        folder, h, f = self.images("knowledge")
        original = files(f, False)["files"][self.name("A2.DRV")]["payload"]
        conflict, bad_version = bytearray(original), bytearray(original)
        struct.pack_into("<HH", conflict, 6, 0o161120, 0o161137)
        struct.pack_into("<H", bad_version, 16, 0x400)
        fixture(f, {
            "BUSY.DRV": (5, 0, conflict), "VER.DRV": (5, 0, bad_version),
            "BAD.DRV": (5, 0, b"?" * len(original)),
        })
        with Neon(folder, h, f, extra=("-a2card",)) as n:
            self.boot(n)
            for command, prompt in (
                ("Установи NULL.DRV", "Драйвер не найден."),
                ("Установи BUSY.DRV", "Конфликт ресурсов платы."),
                ("Установи BAD.DRV", "Неизвестный или повреждённый формат."),
                ("Установи VER.DRV", "Диагностика платы не пройдена."),
            ):
                n.ask(command)
                self.get(n, command, prompt)
            for command, label in (
                ("Запомни синоним обзор для состояние", "alias"),
                ("Запомни факт оператор александр", "fact"),
                ("Запомни навык сводка память затем диски", "skill"),
                ("Запомни навык отчёт сводка затем факт оператор", "nested-skill"),
                ("Установи A2.DRV", "driver"),
            ):
                n.ask(command, 18)
                self.get(n, f"proposal-{label}", "Введите да или нет.")
                n.ask("да", 45)
                self.get(n, f"save-{label}", "Изменение знаний сохранено.")
            n.ask("пикостатус")
            self.get(n, "driver-dynamic-command", f"A2PICO отвечает. Версия {self.card_revision}")
            n.ask("отчёт", 75)
            self.get(n, "nested-skill-run", "Навык выполнен.")
            n.ask("Обзор", 40)
            banner = "ОС" if self.rev2 else "NEODIA"
            self.get(n, "alias-run", f"{banner} {self.version}. Диалог готов.")
            n.ask("экспорт", 45)
            self.get(n, "export-confirmation", "Записать на диск 1")
            n.ask("да", 45)
            self.get(n, "export", "Записан KNOW.DNK.")
            n.shot("03-knowledge.ppm")
            self.measure_stack(n, "knowledge")
        assert files(h, True)["files"][self.name("KNOW.DNK")]["payload"].startswith(b"DNKF")

        with Neon(folder, h, f, extra=("-a2card",)) as n:
            self.boot(n)
            n.ask("знания")
            self.get(n, "saved-skill-experience", "Исполнено навыков: 1")
            self.get(n, "saved-fact", "оператор = александр")
            n.ask("сводка", 45)
            self.get(n, "saved-skill-run", "Навык выполнен.")
            n.ask("пикостатус")
            self.get(n, "saved-driver", "A2PICO отвечает.")
            n.ask("отключи плату")
            n.ask("да", 45)
            n.ask("проверь плату")
            self.get(n, "driver-unloaded", "Драйвер платы не зарегистрирован.")
            n.ask("откати знания")
            n.ask("да", 45)
            n.ask("пикостатус")
            self.get(n, "rollback", "A2PICO отвечает.")
            n.ask("импорт KNOW.DNK")
            n.ask("да", 45)
            self.get(n, "import", "Изменение знаний сохранено.")

        with Neon(folder, h, f) as n:
            self.boot(n)
            n.ask("пикостатус")
            self.get(n, "driver-hardware-absent", "Плата отсутствует.")

    def run(self, rtc_harness=None, ata_harness=None):
        source_hashes = {name: digest(self.build / name) for name in (IDE, FD)}
        cold = self.cold()
        print("Cold boots:", cold, flush=True)
        self.resources(ata_harness)
        print("Resource overview and read-only diagnostics passed", flush=True)
        copied = self.flow()
        print("Dialogue and file flow passed", flush=True)
        self.scrollback()
        print("Independent scrollback and live operation log passed", flush=True)
        self.failures()
        print("Recovery and failure scenarios passed", flush=True)
        self.knowledge()
        self.stable_volume()
        if "_system_pages" in self.sym:
            self.removable_catalogs()
        if rtc_harness:
            self.clock_recovery(rtc_harness)
            print("Gated, disconnected and stopped RTC scenarios passed", flush=True)
        assert source_hashes == {name: digest(self.build / name) for name in (IDE, FD)}
        report = {
            "emulator": str(HARNESS),
            "emulator_sha256": digest(HARNESS),
            "rtc_model_sha256": digest(rtc_harness) if rtc_harness else None,
            "ata_model_sha256": digest(ata_harness) if ata_harness else None,
            "previous_image_sha256": sha256(self.previous_image).hexdigest() if self.previous_image else None,
            "rom_sha256": {p.name: digest(p) for p in (ROM, LEGACY)},
            "images_sha256": source_hashes,
            "cold_boots": cold,
            "query_upper_s": self.latency,
            "copy_byte_compare": copied,
            "stack_watermark_bytes": self.stacks,
            "scenarios": self.cases,
            "physical_machine": "pending",
        }
        (self.work / "verification.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
        print(f"{len(self.cases)} recorded checks. Report: {self.work / 'verification.json'}")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--release", type=Path, default=ROOT / "archive/release/neodia-0.6-alpha4")
    parser.add_argument("--work", type=Path, default=ROOT / "build/verification")
    parser.add_argument("--rtc-harness", type=Path)
    parser.add_argument("--ata-harness", type=Path)
    args = parser.parse_args()
    started = time.monotonic()
    Verify(args.release.resolve(), args.work.resolve()).run(
        args.rtc_harness.resolve() if args.rtc_harness else None,
        args.ata_harness.resolve() if args.ata_harness else None)
    print(f"Host duration: {time.monotonic() - started:.1f} s")
