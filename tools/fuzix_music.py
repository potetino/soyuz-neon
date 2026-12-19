"""Read the Argon demonstration songs from a PDP-11 FUZIX CF image."""

from mmap import ACCESS_READ, mmap
import struct
import re


BLOCK = 512
SUPERBLOCK = struct.Struct("<3H")
INODE = struct.Struct("<32H")
DIRECTORY_ENTRY = struct.Struct("<H30s")
INDIRECT = struct.Struct("<256H")
# DNFS uses uppercase 8.3 names. Only these two originals need shortening.
RENAMES = {
    "funkacider.xm": "FUNKACID.XM",
    "axel-f.mid": "AXELF.MID",
}


class Volume:
    def __init__(self, image, start, isize, sectors):
        self.image, self.start, self.isize, self.sectors = image, start, isize, sectors

    def block(self, sector):
        if not self.isize <= sector < self.sectors:
            raise ValueError("FUZIX block is outside the data area")
        offset = self.start + sector * BLOCK
        return self.image[offset:offset + BLOCK]

    def read(self, inode, expected_type):
        if not 0 < inode < (self.isize - 2) * 8:
            raise ValueError("FUZIX inode is outside the inode table")
        words = INODE.unpack_from(self.image, self.start + 2 * BLOCK + inode * INODE.size)
        size = (words[4] << 16) | words[5]  # PDP-11 stored the high word first.
        if words[0] & 0xf000 != expected_type or size > 8 * 1024 * 1024:
            raise ValueError("Invalid type or size of a FUZIX music entry")
        count = (size + BLOCK - 1) // BLOCK
        addresses = list(words[12:30])
        if count > 18:
            addresses.extend(INDIRECT.unpack(self.block(words[30])))
        if count > 18 + 256:
            for pointer in INDIRECT.unpack(self.block(words[31])):
                if len(addresses) >= count:
                    break
                addresses.extend(INDIRECT.unpack(self.block(pointer)))
        if len(addresses) < count:
            raise ValueError("Truncated FUZIX file extent")
        return b"".join(self.block(sector) if sector else bytes(BLOCK)
                        for sector in addresses[:count])[:size]

    def directory(self, inode):
        raw = self.read(inode, 0x4000)
        return {name.split(b"\0", 1)[0]: number
                for number, name in DIRECTORY_ENTRY.iter_unpack(raw) if number}

    def music(self):
        node = 1
        for part in (b"usr", b"share", b"music"):
            node = self.directory(node)[part]
        folder = self.directory(node)
        originals = {}
        for name, number in folder.items():
            if name in (b".", b".."):
                continue
            source = name.decode("ascii")
            target = RENAMES.get(source, source.upper())
            if target in originals or not re.fullmatch(r"[A-Z0-9_]{1,8}\.(MID|MOD|STM|S3M|XM|IT|PSG)", target):
                raise RuntimeError(f"Unmapped or duplicate FUZIX track: {source}")
            originals[target] = (source, self.read(number, 0x8000))
        if not originals:
            raise ValueError("Empty music folder")
        return originals


def catalog(path):
    with path.open("rb") as stream, mmap(stream.fileno(), 0, access=ACCESS_READ) as image:
        for offset in range(BLOCK, len(image) - 2 * BLOCK, BLOCK):
            magic, isize, sectors = SUPERBLOCK.unpack_from(image, offset)
            start = offset - BLOCK
            if magic == 12742 and 2 < isize < sectors and start + sectors * BLOCK <= len(image):
                try:
                    return Volume(image, start, isize, sectors).music()
                except (KeyError, ValueError, struct.error):
                    continue
    raise ValueError(f"Could not find music in /usr/share/music of {path}")


def extract(path):
    return {name: entry[1] for name, entry in catalog(path).items()}
