"""Standard NEODIA directories and built-in application descriptions."""

from pathlib import Path

DIRECTORIES = (
    "SYSTEM", "SYSTEM/LIB", "SYSTEM/DRIVERS", "SYSTEM/CONFIG", "SYSTEM/SERVICES",
    "APPS", "GAMES", "USER", "USER/DOCS", "USER/IMAGES", "USER/MUSIC",
    "USER/VIDEO", "USER/PRESENT", "AI", "AI/DICT", "AI/KNOW", "AI/SKILLS",
    "AI/MEMORY", "TEMP", "TEMP/CLIP", "DOWNLOAD", "BACKUP", "NET",
    "NET/CONFIG", "NET/TEMP", "NET/SHARE",
)

A2_FILES = (
    ("A2EROM.BIN", "build/A2EROM.BIN", 16640),
    ("A2ECHR.BIN", "build/A2ECHR.BIN", 2048),
    ("BOOT.DSK", "A2E/ProDOS_2_4_2.dsk", 143360),
    ("KARATEKA.DSK", "tests/karateka.dsk", 143360),
)

APPS = (
    ("NCC", "Компилятор Си", "Neon C", "SYS:NCC", "Сборка программ Си для Н1806ВМ2", "си,компилятор,компилятор си,neon c,ncc", "C,DNX"),
    ("A2PICO", "Эмулятор Apple IIe", "Apple IIe emulator", "SYS:A2PICO", "ПЗУ, диск и экран A2PICO", "эппл,apple", "BIN,DSK,NIB"),
    ("ARGON", "Карта Аргон", "Argon Card", "SYS:ARGON", "Музыка PLAY, YM2149 и TCP", "аргон,argon", "PSG,MID,MOD"),
    ("FILES", "Файловый менеджер", "File manager", "SYS:FILES", "Файлы и каталоги", "файлы,files", "TXT"),
    ("EDITOR", "Текстовый редактор", "Text editor", "SYS:EDITOR", "Правка текста", "блокнот,editor", "TXT"),
    ("TASKS", "Менеджер приложений", "Task manager", "SYS:TASKS", "Активные приложения", "диспетчер,tasks", "-"),
    ("SNAKE", "Змейка", "Snake", "SYS:SNAKE", "Игра", "змейку,snake", "-"),
    ("MAYAK", "Маяк", "Beacon", "FD0:MAYAK.DNA", "Диалоговая игра", "маяк,mayak", "DNA"),
    ("ORBITA", "Орбита", "Orbit", "FD0:ORBITA.DNA", "Диалоговая игра", "орбиту,orbita", "DNA"),
    ("COUNT", "Счётчик", "Counter", "FD0:COUNT.DNX", "Демонстрация задач", "счётчик,count", "DNX"),
    ("MEMORY", "Память", "Memory", "FD0:MEMORY.DNX", "Демонстрация памяти", "память,memory", "DNX"),
    ("TOUR", "Презентация", "Presentation", "CF:TOUR.DNX", "Презентация системы", "презентацию,tour", "DNX"),
    ("SETTINGS", "Настройки системы", "System settings", "SYS:SETTINGS", "Часы, ввод, экран, звук", "настройки,settings", "CFG"),
    ("MONITOR", "Системный монитор", "System monitor", "SYS:MONITOR", "Сведения о ПК и дисках", "монитор,monitor", "-"),
    ("DISK", "Дисковая утилита", "Disk utility", "SYS:DISK", "Проверка DNFS", "диск,disk", "DNFS"),
    ("INSTALL", "Менеджер установки", "Installer", "SYS:INSTALL", "Управление программами", "установщик,installer", "INF,DNA,DNX"),
    ("CALC", "Калькулятор", "Calculator", "SYS:CALC", "Арифметика и системы счисления", "калькулятор,calc", "-"),
    ("VIEWER", "Просмотр изображений", "Image viewer", "SYS:VIEWER", "Просмотр растровых изображений", "картинки,viewer", "BMP"),
    ("ARCHIVE", "Архиватор", "Archiver", "SYS:ARCHIVE", "Упаковка и распаковка", "архиватор,archive", "DAR"),
    ("BACKUP", "Резервное копирование", "Backup and restore", "SYS:BACKUP", "Копии настроек и документов", "копии,backup", "DAR"),
)


def descriptor(app, version="0.6", requires="-"):
    fields = ("APP1", *app, version, requires)
    data = ("\n".join(fields) + "\n").encode("cp866")
    if len(data) > 512 or any(not field or "\n" in field or "\r" in field for field in fields):
        raise ValueError("Invalid APP.INF description")
    return data


def neon_psg():
    """A three-voice AY register log, 50 Hz."""
    song = bytearray(b"PSG\x1a" + bytes(12))
    song.extend((7, 0x38, 8, 13, 9, 10, 10, 8))
    for pitch in (418, 332, 279, 249, 279, 209, 249, 332) * 5:
        for channel, period in enumerate((pitch, pitch * 2, pitch * 3 // 2)):
            song.extend((2 * channel, period & 255, 2 * channel + 1, period >> 8))
        song.extend((0xfe, 4))
    song.append(0xfd)
    return bytes(song)


def contents(a2_assets=None, music=None):
    files = {}
    for folder in DIRECTORIES:
        files[folder] = None
        if folder == "SYSTEM/CONFIG":
            files["SYSTEM/CONFIG/SETUP.CFG"] = b"NS\2\0\1\0\1\2"
    files["SYSTEM/BOOT.TXT"] = (
        "NEODIA 0.6. Загрузчик, ядро и модули лежат в служебных секторах CF.\n"
        "Конфигурация новых утилит хранится в SYSTEM/CONFIG.\n"
    ).encode("cp866")
    files["USER/MUSIC/NEON.PSG"] = neon_psg()
    for name, payload in (music or {}).items():
        files["USER/MUSIC/" + name] = payload
    tracker = (Path(__file__).resolve().parents[1] / "data/NEON32.MOD").read_bytes()
    if tracker[1080:1084] != b"32CH":
        raise ValueError("NEON32.MOD must be a 32-channel tracker module")
    files["USER/MUSIC/NEON32.MOD"] = tracker
    for app in APPS:
        folder = "APPS/" + app[0]
        files[folder] = None
        files[folder + "/APP.INF"] = descriptor(app)
    for name, payload in (a2_assets or {}).items():
        files["APPS/A2PICO/" + name] = payload
    return files


def entries(a2_assets=None, music=None, core=None, lesson=None, replace_music=False, tour=None):
    files = {"SYSTEM": None, "SYSTEM/CORE": None}
    files.update({"SYSTEM/CORE/" + name: payload for name, payload in (core or {}).items()})
    files.update(contents(a2_assets, music))
    if replace_music:
        files = {k:v for k,v in files.items() if not k.startswith("USER/MUSIC/")}
        files.update(("USER/MUSIC/" + name, body) for name, body in music.items())
    files["USER/DOCS/README.TXT"] = "Данные хранятся на томе DNFS v2.\n".encode("cp866")
    if lesson:
        from wordbank import compile_words, reference, morphology
        files["AI/DICT/MORPH.DIC"]=morphology(Path(__file__).resolve().parents[1]/"data/morph.tsv")
        files["AI/DICT/NEON.REF"]=reference(Path(__file__).resolve().parents[1]/"data/neon-reference.txt")
        for layer in ("base","extra"):
            words = Path(__file__).resolve().parents[1]/"data"/(layer+"-words.txt")
            files["AI/DICT/"+layer.upper()+".DIC"]=compile_words(words.read_text().splitlines(),layer)
        files["LEARN.DNX"] = lesson
        if tour: files["TOUR.DNX"] = tour
        sdk = Path(__file__).resolve().parents[1] / "sdk"
        files["USER/SRC"] = None
        for src in [sdk/"examples"/(name+".C") for name in ("INFO", "GRAPH", "NOTES", "BITS", "DAWN", "PAD", "DIARY", "LOOPS", "PANEL", "SIGNAL", "WORKER", "DATA", "FLIP", "PAGES", "MENU", "RADIO", "SONG")] + [sdk/"examples"/"NUMBERS.H"] + [sdk/"GUIDE.TXT",sdk/"LIBRARY.TXT"]:
            content = src.read_text(encoding="utf8").encode("cp866")
            if len(content) > 4096:
                raise ValueError(f"{src} will not fit in the text editor")
            files["USER/SRC/" + src.name] = content
    parents = {"": 0}
    result = []
    for path, payload in files.items():
        parent, _, name = path.rpartition("/")
        result.append((parents[parent], name, payload))
        if payload is None:
            parents[path] = len(result)
    return result
