"""Raster artwork and the original color wave for the NEODIA startup title."""

from math import floor
from pathlib import Path

TITLE = "СОЮЗ НЕОН"
CELL = 46
STROKE = 8
LETTER_GAP = 4
WORD_GAP = 12
DISPLAY_WIDTH = 416
WAVE_WIDTH = 240  # in VM4 pixels, also 120 VM8 pixels
TITLE_TOP = 111
SLOGAN_TOP = 176
SCAN_START = 8
SCAN_WIDTH = 8  # VM4 pixels advanced per field
# Each four-entry group starts with black so the scan is confined to the ink.
SLOGAN_COLORS = (
    ((0, 0, 0), (38, 88, 140), (72, 196, 220), (205, 252, 245)),
    ((0, 0, 0), (78, 111, 170), (149, 222, 244), (230, 255, 251)),
    ((0, 0, 0), (183, 160, 213), (246, 229, 246), (255, 254, 239)),
    ((0, 0, 0), (20, 28, 58), (48, 60, 107), (100, 120, 177)),
)

O_RIGHT = 45
YU_BOWL_LEFT = 14
N_LEFT, N_RIGHT = 4, 41
E_LEFT, E_RIGHT = 2, 43

# An octagonal outer contour and a smaller bevel on its counter keep the
# diagonals close in weight to the horizontal and vertical strokes.
def octagon(x, y, left, top, right, bottom, bevel):
    if not (left <= x < right and top <= y < bottom):
        return False
    dx = min(x - left, right - x)
    dy = min(y - top, bottom - y)
    # Quantize distance from both horizontal edges in the same direction.
    # This mirrors the bevel exactly while keeping horizontal stems eight rows high.
    return dx + (int(dy) // 2 * 2 + 1) >= bevel


def ring(x, y, left, right, bevel):
    return octagon(x, y, left, 0, right, CELL, bevel) and not octagon(
        x, y, left + STROKE, STROKE, right - STROKE, CELL - STROKE, 4
    )


Z_OUTLINE = (
    (9, 0), (34, 0), (43, 9), (43, 16), (37, 22), (45, 29), (45, 37),
    (36, 46), (9, 46), (0, 37), (0, 32), (8, 32), (8, 34), (12, 38),
    (33, 38), (37, 34), (37, 31), (32, 27), (15, 27), (15, 19), (30, 19),
    (35, 15), (35, 12), (31, 8), (12, 8), (8, 12), (8, 14), (0, 14), (0, 9),
)


def in_polygon(x, y, outline):
    crossings = 0
    for (x0, y0), (x1, y1) in zip(outline, outline[1:] + outline[:1]):
        if (y0 > y) != (y1 > y) and x < x0 + (x1 - x0) * (y - y0) / (y1 - y0):
            crossings += 1
    return crossings % 2 != 0


def ink(letter, x, y):
    middle = (CELL - STROKE) / 2 <= y < (CELL + STROKE) / 2
    if letter == "О":
        return ring(x, y, 0, O_RIGHT, 11)
    if letter == "С":
        return ring(x, y, 0, O_RIGHT, 11) and (x < O_RIGHT / 2 or y < 14 or y >= CELL - 14)
    if letter == "Ю":
        return x < STROKE or (middle and x < YU_BOWL_LEFT) or ring(x, y, YU_BOWL_LEFT, O_RIGHT, 9)
    if letter == "З":
        return in_polygon(x, int(y) // 2 * 2 + 1, Z_OUTLINE)
    if letter == "Н":
        return N_LEFT <= x < N_RIGHT and (x < N_LEFT + STROKE or x >= N_RIGHT - STROKE or middle)
    if letter == "Е":
        return E_LEFT <= x < E_RIGHT and (
            x < E_LEFT + STROKE or y < STROKE or y >= CELL - STROKE or (middle and x < E_RIGHT - STROKE)
        )
    raise ValueError(letter)


def glyph_positions():
    words = TITLE.split(" ")
    width = CELL * sum(map(len, words)) + LETTER_GAP * sum(len(word) - 1 for word in words)
    width += WORD_GAP * (len(words) - 1)
    # Center the ink after allowing for the last Н's right bearing. Keep the
    # origins even so that the 1-on/1-off grid mirrors both edges of О in VM4.
    left = (DISPLAY_WIDTH - width + (CELL - N_RIGHT) + 2) // 4 * 2
    for word in words:
        for letter in word:
            yield letter, left
            left += CELL + LETTER_GAP
        left += WORD_GAP - LETTER_GAP


def raster(scale):
    width = DISPLAY_WIDTH // scale
    glyphs = list(glyph_positions())
    assert all(left % scale == 0 for _, left in glyphs) and CELL % scale == 0
    rows = []
    for scanline in range(CELL):
        row = bytearray(width // 8)
        for letter, left in glyphs:
            for column in range(CELL // scale):
                if ink(letter, (column + 0.5) * scale, scanline + 0.5):
                    x = left // scale + column
                    row[x // 8] |= 1 << (x % 8)
        rows.append(bytes(row))
    return rows


def rgb_vu1(r, g, b):
    return ((r & 0xe0) << 5) | (r & 0x18) | ((g & 0xe0) << 8) | (
        (g & 0x1c) << 3) | ((b & 0xc0) << 2) | ((b >> 3) & 7)


def neonbtl_rgb(color):
    """Expand a packed VU1 color as the NeonBTL renderer does."""
    red = ((color >> 8) & 0x1c) | ((color >> 3) & 3)
    green = ((color >> 10) & 0x38) | ((color >> 5) & 7)
    blue = ((color >> 5) & 0x18) | (color & 7)
    return (red << 3 | red >> 2, green << 2 | green >> 4, blue << 3 | (blue >> 2 & 6))


# Color stops are joined on a ring. The final interval leads back to cobalt.
COLOR_STOPS = (
    (0, (112, 126, 244)), (32, (82, 152, 250)), (68, (58, 207, 239)),
    (95, (159, 243, 232)), (117, (248, 246, 220)), (143, (252, 199, 142)),
    (171, (222, 133, 197)), (202, (155, 112, 237)),
    (WAVE_WIDTH, (112, 126, 244)),
)


def color_ring():
    colors = []
    for (start, a), (end, b) in zip(COLOR_STOPS, COLOR_STOPS[1:]):
        for index in range(start, end):
            fraction = (index - start) / (end - start)
            rgb = [floor(v + (w - v) * fraction + 0.5) for v, w in zip(a, b)]
            colors.append(rgb_vu1(*rgb))
    return colors


def c_initializer(values, width=16):
    return "{\n" + "".join(
        "    " + ", ".join(hex(value) for value in values[i:i + width]) + ",\n"
        for i in range(0, len(values), width)
    ) + "};\n"


def boot_palette():
    colors = color_ring()
    return [0, *colors[8:WAVE_WIDTH:16]]


def slogan_rows():
    source = Path(__file__).resolve().parents[1] / "data/splash-slogan.txt"
    lettering = [row for row in source.read_text().splitlines() if row and not row.startswith("#")]
    width = len(lettering[0])
    if width > DISPLAY_WIDTH or any(len(row) != width for row in lettering):
        raise ValueError("Invalid slogan raster width")
    return [bytes(int(dot, 16) if dot != "." else 0 for dot in row.center(DISPLAY_WIDTH, "."))
            for row in lettering]


def slogan_palette():
    return [rgb_vu1(*rgb) for group in SLOGAN_COLORS for rgb in group]


def write_boot_title(path):
    rows = [bytes(value & 0x55 for value in row) for row in raster(1)]
    blank = bytes(DISPLAY_WIDTH // 8)
    unique = list(dict.fromkeys([blank, *rows]))
    # Only even columns are painted. A band is 16 columns wide, so a
    # half-resolution lookup also works when the wave phase is odd.
    inks = [1 + (x % WAVE_WIDTH) // 16 for x in range(0, DISPLAY_WIDTH + WAVE_WIDTH, 2)]
    slogan = slogan_rows()
    if any(max(row) > 3 for row in slogan):
        raise ValueError("Lettering must use two-bit ink coverage")
    words = [row[x] | row[x+1] << 4 | row[x+2] << 8 | row[x+3] << 12
             for row in slogan for x in range(0, DISPLAY_WIDTH, 4)]
    path.write_text(
        "/* Generated by splash_art.py. */\n"
        f"#define TITLE_ROWS {CELL}\n#define TITLE_RASTERS {len(unique)}\n"
        f"#define TITLE_WAVE_WIDTH {WAVE_WIDTH}\n"
        f"#define TITLE_TOP {TITLE_TOP}\n#define SLOGAN_TOP {SLOGAN_TOP}\n"
        f"#define SLOGAN_ROWS {len(slogan)}\n#define SCAN_START {SCAN_START}\n"
        f"#define SCAN_WIDTH {SCAN_WIDTH}\n"
        "static const u8 title_rows[] = " + c_initializer([unique.index(row) for row in rows]) +
        "static const u8 title_mask[] = " + c_initializer(b"".join(unique)) +
        "static const u8 title_inks[] = " + c_initializer(inks) +
        "static const u16 title_palette[] = " + c_initializer(boot_palette()) +
        "static const u16 slogan_raster[] = " + c_initializer(words) +
        "static const u16 slogan_colors[] = " + c_initializer(slogan_palette())
    )
