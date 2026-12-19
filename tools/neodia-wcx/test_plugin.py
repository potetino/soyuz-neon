"""Exercise the actual macOS WCX binary and compare its images with the guest's packer."""

import ctypes as C
import fcntl
import hashlib
from pathlib import Path
import shutil
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import dnfs
import dnfs2

RELEASE = ROOT / "release/neodia-0.6-dialog"
library = ROOT / "build/neodia-wcx/package/neodia.wcx"
if __name__ == "__main__" and len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
    library = Path(sys.argv.pop(1)).resolve()
if sys.platform != "darwin" or not library.is_file():
    if __name__ == "__main__":
        raise SystemExit("Run tools/neodia-wcx/build.sh on macOS first")
    raise unittest.SkipTest("Requires the built macOS WCX plugin")
LIB = C.CDLL(str(library))
P = C.c_void_p
I = C.c_int32
CALLBACK = C.CFUNCTYPE(I, P, I)


def signature(name, result, *args):
    fn = getattr(LIB, name)
    fn.restype, fn.argtypes = result, args
    return fn


class OpenInfo(C.Structure):
    _layout_ = "ms"
    _pack_ = 1
    _fields_ = [("name", P), ("mode", I), ("result", I), ("comment", P),
                ("capacity", I), ("length", I), ("state", I)]


class Header(C.Structure):
    _layout_ = "ms"
    _pack_ = 1
    _fields_ = [("archive", C.c_uint16 * 1024), ("name", C.c_uint16 * 1024),
                *[(f, I) for f in ("flags", "packed", "ph", "size", "sh", "host", "crc",
                                    "time", "ver", "method", "attr")], ("comment", P),
                ("capacity", I), ("length", I), ("state", I), ("reserved", C.c_byte * 1024),
                ("mtime", C.c_uint64)]


opener = signature("OpenArchiveW", P, C.POINTER(OpenInfo))
header = signature("ReadHeaderExW", I, P, C.POINTER(Header))
process = signature("ProcessFileW", I, P, I, P, P)
close = signature("CloseArchive", I, P)
detect = signature("CanYouHandleThisFileW", I, P)
pack = signature("PackFilesW", I, P, P, P, P, I)
delete = signature("DeleteFilesW", I, P, P)
callback = signature("SetProcessDataProcW", None, P, CALLBACK)


def wide(s):
    return (str(s) + "\0").encode("utf-16le")


def many(names):
    return wide("".join(str(n) + "\0" for n in names))


def listing(image, destination=None):
    name = wide(image)
    data = OpenInfo(C.cast(C.c_char_p(name), P).value, 1)
    r = opener(C.byref(data))
    assert r, data.result
    result = {}
    try:
        h = Header()
        while True:
            status = header(r, C.byref(h))
            if status == 10:
                break
            assert status == 0, status
            path = bytes(h.name).decode("utf-16le").split("\0", 1)[0]
            dest = destination / path if destination else None
            assert process(r, 2 if dest else 1, None, wide(dest) if dest else None) == 0, path
            result[path] = None if h.attr & 0o170000 == 0o040000 else h.size
    finally:
        assert close(r) == 0
    return result


def sha(path):
    with path.open("rb") as f:
        h = hashlib.sha256()
        while block := f.read(1 << 20):
            h.update(block)
        return h.digest()


class Plugin(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.image = self.root / "тест.dsk"
        shutil.copyfile(RELEASE / "NEODIA-DATA.dsk", self.image)

    def add(self, names, dest=""):
        return pack(wide(self.image), wide(dest), wide(self.root), many(names), 2)

    def rm(self, *names):
        return delete(wide(self.image), many(names))

    def test_release_floppy_and_cf_roundtrip(self):
        for filename, base in [("NEODIA-DATA.dsk", 1), ("NEODIA.img", 1024)]:
            with self.subTest(filename=filename):
                original = RELEASE / filename
                self.image = self.root / filename
                shutil.copyfile(original, self.image)
                with self.image.open("rb") as f:
                    prefix = f.read(base * 512)
                _, expected = dnfs2.contents(original, base)
                self.assertEqual(detect(wide(self.image)), 1)
                dest = self.root / ("out" + str(base))
                self.assertEqual(listing(self.image, dest), {p: None if b is None else len(b)
                                                           for p, b in expected.items()})
                for p, content in expected.items():
                    if content is not None:
                        self.assertEqual((dest / p).read_bytes(), content, p)
                (self.root / "папка/ещё").mkdir(parents=True, exist_ok=True)
                local = self.root / "папка/тест.txt"
                local.write_bytes("Проверка".encode("cp866"))
                folder = "USER/DOCS/" if base == 1024 else ""
                self.assertEqual(self.add(["папка/", "папка/ещё/", "папка/тест.txt"], folder), 0)
                path = folder + "ПАПКА/ТЕСТ.TXT"
                self.assertEqual(dnfs2.contents(self.image, base)[1][path], local.read_bytes())
                replacement = self.root / "тест.txt"
                replacement.write_bytes(b"saved by WCX\n")
                self.assertEqual(self.add(["тест.txt"], folder+"ПАПКА"), 0)
                edits = expected | {folder+"ПАПКА": None, folder+"ПАПКА/ЕЩЁ": None,
                                    path: replacement.read_bytes()}
                self.assertEqual(dnfs2.contents(self.image, base)[1], edits)
                self.assertIn(path, listing(self.image))
                self.assertEqual(self.rm(folder + "ПАПКА/*.*"), 0)
                self.assertEqual(dnfs2.contents(self.image, base)[1], expected)
                with self.image.open("rb") as f:
                    self.assertEqual(f.read(len(prefix)), prefix)
                self.assertEqual(self.image.stat().st_size, original.stat().st_size)

    def test_rollback_full_bad_name_cancel_lock(self):
        (self.root / "OK.TXT").write_bytes(b"test")
        (self.root / "BIG.BIN").write_bytes(bytes(900000))
        original = sha(self.image)
        for batch in (["OK.TXT", "BIG.BIN"], ["OK.TXT", "../BAD"], ["OK.TXT", "TOO_LONG_NAME"]):
            self.assertNotEqual(self.add(batch), 0)
            self.assertEqual(sha(self.image), original)
        cb = CALLBACK(lambda path, count: 0)
        callback(P(-1), cb)
        try:
            self.assertEqual(self.add(["OK.TXT"]), 21)
        finally:
            callback(P(-1), CALLBACK())
        with self.image.open("rb") as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            self.assertNotEqual(self.add(["OK.TXT"]), 0)
        self.assertEqual(sha(self.image), original)
        self.assertFalse(list(self.root.glob(".neodia-wcx-*")))

    def test_mirrors_crc_and_rejection(self):
        with self.image.open("r+b") as f:
            f.seek(512)
            f.write(b"----")
            f.seek(3 * 512 + 36)
            f.write(b"xx")
        self.assertTrue(listing(self.image))
        _, data = dnfs2.contents(self.image, 1)
        record = next(e for e in dnfs2.inspect(self.image, 1)["entries"] if e["size"])
        with self.image.open("r+b") as f:
            f.seek((1 + record["start"]) * 512)
            b = f.read(1)
            f.seek(-1, 1)
            f.write(bytes([b[0] ^ 255]))
        dest = self.root / "out"
        dest.mkdir()
        (dest / record["name"]).write_bytes(b"keep")
        with self.assertRaises(AssertionError):
            listing(self.image, dest)
        self.assertEqual((dest / record["name"]).read_bytes(), b"keep")
        self.assertIn(record["name"], data)
        self.image.write_bytes(b"foreign" + bytes(819193))
        self.assertEqual(detect(wide(self.image)), 0)

    def test_protected_core_and_v1(self):
        self.image = self.root / "system.img"
        shutil.copyfile(RELEASE / "NEODIA.img", self.image)
        (self.root / "SELF.TXT").write_bytes(b"test")
        before = sha(self.image)
        self.assertNotEqual(self.add(["SELF.TXT"], "SYSTEM/CORE"), 0)
        self.assertNotEqual(self.rm("SYSTEM/*.*"), 0)
        self.assertEqual(sha(self.image), before)
        self.image.write_bytes(dnfs.pack([("ЁЖ.TXT", 1, 0, b"DOS")], 2, 19))
        before = sha(self.image)
        self.assertEqual(listing(self.image, self.root / "old"), {"ЁЖ.TXT": 3})
        self.assertEqual((self.root / "old/ЁЖ.TXT").read_bytes(), b"DOS")
        self.assertNotEqual(self.add(["SELF.TXT"]), 0)
        self.assertEqual(sha(self.image), before)

    def test_empty_volume_reused_slots_rollback_and_suffix(self):
        with self.image.open("wb") as f:
            dnfs2.initialize(f, 32, [], slots=3, base=0)
            f.seek(32 * 512)
            f.write(b"S" * 512)
        for n in ("А.TXT", "Б.TXT", "В.TXT", "Г.TXT"):
            (self.root / n).write_bytes(n.encode())
        self.assertEqual(self.add(["А.TXT", "Б.TXT"]), 0)
        self.assertEqual(self.rm("А.TXT"), 0)
        self.assertEqual(self.add(["В.TXT", "Г.TXT"]), 0)
        before = sha(self.image)
        self.assertNotEqual(self.add(["А.TXT"]), 0)
        self.assertEqual(sha(self.image), before)
        self.assertEqual(set(listing(self.image)), {"Б.TXT", "В.TXT", "Г.TXT"})
        self.assertEqual(dnfs2.contents(self.image, 0)[1],
                         {n: n.encode() for n in ("Б.TXT", "В.TXT", "Г.TXT")})
        self.assertEqual(self.image.read_bytes()[-512:], b"S" * 512)


if __name__ == "__main__":
    unittest.main(verbosity=2)
