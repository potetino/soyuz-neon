"""Pack the approved status-panel glyphs for 416-pixel VM2 scanlines."""
import json


def write_panel_art(source, target):
    icons = json.loads(source.read_text())
    ink = {".": 0, "g": 1, "w": 2}
    columns, offsets, states, rasters = [], [], [], []
    for name, item in icons.items():
        x = item["x"]
        columns.append(x // 4)
        offsets.append(len(rasters))
        for state, rows in item["states"].items():
            if len(rows) != 16 or any(len(row) != 16 for row in rows):
                raise ValueError(f"{name}/{state} must fit a 16 by 16 cell")
            states.append(f"    ART_{name.upper()}_{state.upper()} = {len(rasters) - offsets[-1]},")
            raster = []
            for row in rows:
                dots = row.rjust(16 + x % 4, ".").ljust(20, ".")
                raster.extend(sum(ink[c] << (2 * i) for i, c in enumerate(dots[j:j + 4]))
                              for j in range(0, 20, 4))
            rasters.append(raster)
    target.write_text(
        "/* Generated from data/panel-icons.json. */\n"
        + "enum PanelIcon { " + ", ".join(f"ICON_{name.upper()}" for name in icons) + ", ICON_COUNT };\n"
        + "enum PanelArt {\n" + "\n".join(states) + "\n};\n"
        + "static const u8 columns[] = {" + ", ".join(map(str, columns)) + "};\n"
        + "static const u8 offsets[] = {" + ", ".join(map(str, offsets)) + "};\n"
        + "static const u8 rasters[][80] = {\n"
        + "\n".join("    {" + ", ".join(map(str, row)) + "}," for row in rasters)
        + "\n};\n"
    )
