#!/usr/bin/env python3
"""Convert the approved presentation rasters into a Neon VU1 resource pack.

The optional export tool needs Pillow. The regular system build consumes the pack.
"""
from argparse import ArgumentParser
from binascii import crc_hqx
from collections import defaultdict, deque
from pathlib import Path
from struct import pack

from PIL import Image

SECTOR = 512
WIDTH, HEIGHT = 416, 300
MAX_SECTORS = 65535  # DNFS v2 extent, no longer a fixed disk region
ART = (
    ('cover', (18, 66, 398, 254)),
    ('dialog', (18, 74, 266, 218)),
    ('files', (18, 74, 266, 218)),
    ('core', (18, 74, 266, 218)),
)
SLIDES = tuple((f'feature{i}', ART[i-1][1] if i<=4 else None) for i in range(1,22))
BACKGROUND = (13, 22, 36)


def vu_color(rgb):
    red, green, blue = rgb
    return ((red & 0xe0) << 5) | (red & 0x18) | ((green & 0xe0) << 8) | (
        (green & 0x1c) << 3) | ((blue & 0xc0) << 2) | ((blue >> 3) & 7)


def palette(colors):
    return [BACKGROUND, *sorted(set(colors) - {BACKGROUND})]


def nearest(color, colors):
    r, g, b = color
    return min(range(len(colors)), key=lambda i: (r - colors[i][0]) ** 2 +
               (g - colors[i][1]) ** 2 + (b - colors[i][2]) ** 2)


def raster(image, box):
    rgb = image.tobytes()
    pixels = list(zip(rgb[::3], rgb[1::3], rgb[2::3]))
    if box:
        left, top, right, bottom = box
    else:
        left, top, right, bottom = 0, 0, 0, 0
    text = palette(pixels[:top * WIDTH] + pixels[bottom * WIDTH:])
    art_ui = {pixels[y * WIDTH + x] for y in range(top, bottom)
              for x in range(WIDTH) if x < left or x >= right}
    art = palette(art_ui)
    if box:
        available = 16 - len(art)
        if available < 1:
            raise ValueError('Too many text colors alongside the illustration')
        picked = image.crop(box).quantize(available, dither=Image.Dither.NONE).convert('RGB')
        art.extend(sorted({c for _, c in picked.getcolors()} - set(art)))
    if max(len(text), len(art)) > 16:
        raise ValueError('A slide needs more than 16 VU1 colors')
    indexed = bytearray()
    for start, end, colors in [(0, top, text), (top, bottom, art), (bottom, HEIGHT, text)]:
        section = pixels[start * WIDTH:end * WIDTH]
        mapping = {c: nearest(c, colors) for c in set(section)}
        for i in range(0, len(section), 2):
            indexed.append(mapping[section[i]] | mapping[section[i + 1]] << 4)
    palettes = [text + [BACKGROUND] * (16 - len(text)), art + [BACKGROUND] * (16 - len(art))]
    raw = pack('<32H', *(vu_color(c) for colors in palettes for c in colors))
    return raw + compress(bytes(indexed)), top, bottom


def compress(data):
    """LZSS, 4 KiB history. A flag bit selects a two-byte match over a literal."""
    locations = defaultdict(lambda: deque(maxlen=64))
    pos = 0
    packed = bytearray()
    while pos < len(data):
        flag_pos = len(packed)
        packed.append(0)
        for bit in range(8):
            if pos == len(data):
                break
            prefix = data[pos:pos + 3]
            best, distance = 2, 0
            limit = min(18, len(data) - pos)
            if len(prefix) == 3:
                for start in reversed(locations[prefix]):
                    if pos - start > 4096:
                        break
                    length = 3
                    while length < limit and data[start + length] == data[pos + length]:
                        length += 1
                    if length > best:
                        best, distance = length, pos - start
                    if best == limit:
                        break
            if distance:
                packed[flag_pos] |= 1 << bit
                packed.extend(pack('<H', ((best - 3) << 12) | (distance - 1)))
                count = best
            else:
                packed.append(data[pos])
                count = 1
            for i in range(pos, min(pos + count, len(data) - 2)):
                locations[data[i:i + 3]].append(i)
            pos += count
    return packed


def main(source, output):
    header = bytearray(pack('<4sHH', b'NDS8', 1, len(SLIDES)))
    payload = bytearray()
    for name, box in SLIDES:
        with Image.open(source / (name + '.png')) as image:
            if image.size != (WIDTH, HEIGHT):
                raise ValueError(f'{name} is not {WIDTH}×{HEIGHT}')
            encoded, top, bottom = raster(image.convert('RGB'), box)
        first = 1 + len(payload) // SECTOR
        header.extend(pack('<5H', first, len(encoded), crc_hqx(encoded, 0xffff), top, bottom))
        payload.extend(encoded.ljust((len(encoded) + SECTOR - 1) // SECTOR * SECTOR, b'\0'))
        print(name, len(encoded))
    if 1 + len(payload) // SECTOR > MAX_SECTORS:
        raise ValueError('The presentation exceeds the reserved CF area')
    header = header.ljust(SECTOR - 2, b'\0')
    output.write_bytes(header + pack('<H', crc_hqx(header, 0xffff)) + payload)


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    main(args.source, args.output)
