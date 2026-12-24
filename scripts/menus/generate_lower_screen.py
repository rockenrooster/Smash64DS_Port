#!/usr/bin/env python3
"""The lower screen's pictures and letters (src/nds/nds_lower_screen.c), lower/*.bin
on the ROM, made from the game's own files.

A PICTURE is a stage's background, as the N64 has it, or a menu's: 300x220, brought to
256x192 in its own proportions (three points are cut off at either side) and to what the
sub engine shows: 768 tiles, each in one of ten palettes of fifteen colours, equal tiles
once.

WHAT IS WRITTEN ON IT MUST BE READ. A stage's picture is shaded for that, in light and not
in shares of black: down to TEXT where the frame rate and the timer stand, down to LOW
under the damage meters, whose digits turn dark red, and to MID in the free middle, soft in
between and no darker than that picture needs: Sector Z hardly changes. Single points
brighter than their line allows are held down by themselves. What all lines of a picture
have in common of the shading is left to the blend unit, whose steps are finer than the
palette's: that is the first of the head's three numbers, and the others are how far it has
to go under a playtest ROM's rows and under a notice. The menus' pictures are dark as the
game drew them.

check() then looks at the finished picture as the screen shows it, and a letter that would
not have 4.5 : 1 against the brightest point near it ends the build.

THE LETTERS are the staff roll's, 12 points high, brought to 7 in a cell of 8x8: rows and
columns that are alike are gathered, so that a stem stays a stem, and a black edge goes
around them. What the staff roll has no letter for is drawn here.

ONE ROM FOR EVERYBODY: whole numbers only, and no chance in it. Two PCs whose numpy adds in
another order make the same bytes.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

import numpy as np

_p = Path(__file__).resolve().parent
while _p.name != "scripts":
    _p = _p.parent
sys.path.insert(0, str(_p))
import _paths  # noqa: F401,E402

from generate_mn_ui_kit import RelocFile, decode_sprite_raster, load_reloc_offsets  # noqa: E402
from generate_native_wallpapers import SOURCES  # noqa: E402

O2R = "decomp/BattleShip-main/BattleShip_o2r"
WIDTH, HEIGHT = 256, 192
PALETTES, COLOURS = 10, 15
FIRST_PALETTE = 6               # the text has the ones before
MAGIC = b"LOW1"

# How a stage's picture looks: "C", the owner's choice (2026-12-23) of the three that were
# drawn:
# "A"  6/16 of its light, everywhere the same;
# "B"  12/16, and 3/16 in two bands behind the text and the damage meters, a fine line
#      at the edge of each;
# "C"  shaded where something stands, light where nothing does, and only as dark as the
#      stage needs it.
LOOK = "C"

# How bright a point may be, in 65536ths of white's light.
TEXT, MID, LOW = 7864, 19660, 2228
SPOT = 36044                    # a single one in the middle
# The lines where something stands (0 to 35 the frame rate and the timer, from 146 on the
# damage meters), and those of the free middle.
TOP_END, MID_BEGIN, MID_END, LOW_BEGIN = 36, 76, 108, 146
# The last line of a playtest ROM's rows, and of a notice.
ROWS_END, NOTICE_END = 98, 142
CONTRAST = 4.5


class LowerScreenError(SystemExit):
    pass


# --- light ---------------------------------------------------------------------------


def _light(value: int) -> int:
    c = value / 255
    exact = (c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4) * 65536
    # No PC may round it another way.
    assert abs(exact - int(exact) - 0.5) > 1e-6, value
    return int(exact + 0.5)


LIGHT = np.array([_light(v) for v in range(256)], np.int64)


def light(rgb: np.ndarray) -> np.ndarray:
    """The light of points of 0 to 255, in 65536ths of white's."""
    return (LIGHT[rgb] @ np.array([13933, 46871, 4732], np.int64)) >> 16


def value_of(level: int) -> int:
    """The grey that has this much light."""
    return int(np.searchsorted(LIGHT, level, "right")) - 1


def shown(rgb5: np.ndarray, dark: int) -> np.ndarray:
    """What the sub engine makes of RGB555 with the blend unit's number: six bits, as 0 to
    255."""
    six = rgb5.astype(np.int64) * 2
    return (six - ((six * dark) >> 4)) * 255 // 63


# --- shape ---------------------------------------------------------------------------


def _cover(out: int, count: int, step: int, unit: int, start: int) -> np.ndarray:
    """How much of each of `count` points, `unit` long, lies under each of `out` that are
    `step` long and begin at `start`."""
    at = start + np.arange(out + 1, dtype=np.int64) * step
    lo = np.arange(count, dtype=np.int64) * unit
    return np.maximum(0, np.minimum(at[1:, None], lo + unit) - np.maximum(at[:-1, None], lo))


def resize(rgb: np.ndarray, step: int, unit: int, left: int = 0) -> np.ndarray:
    """256x192 points, each the mean of what lies under step/unit points of the source."""
    rows = _cover(HEIGHT, rgb.shape[0], step, unit, 0)
    columns = _cover(WIDTH, rgb.shape[1], step, unit, left)
    whole = step * step
    out = np.stack([rows @ rgb[..., c].astype(np.int64) @ columns.T for c in range(3)], -1)
    return (out + whole // 2) // whole


def smooth(a: int, b: int, count: int) -> list[int]:
    t = [i * 4096 // (count - 1) for i in range(count)]
    return [a + (((b - a) * ((x * x * (3 * 4096 - 2 * x)) >> 24)) >> 12) for x in t]


def _factor(level: int, most: int) -> int:
    """What the points of this light have to be multiplied with to have `most`, in 4096ths."""
    return 4096 if level <= most else value_of(most) * 4096 // value_of(level)


def shade(rgb: np.ndarray) -> tuple[np.ndarray, int]:
    """The picture as it goes to the converter, and the blend unit's number for a player."""
    if LOOK == "A":
        return rgb, 10
    if LOOK == "B":
        out = rgb.copy()
        for begin, end, line, edge in ((0, 40, 39, 40), (144, HEIGHT, 144, 143)):
            out[begin:end] //= 4
            out[line], out[edge] = (117, 128, 181), 0
        return out, 4
    level = light(rgb)

    def needs(begin: int, end: int, most: int) -> int:
        lines = np.sort(level[begin:end], axis=None)
        return _factor(int(lines[len(lines) - 1 - len(lines) // 1000]), most)

    top, mid, low = needs(0, TOP_END, TEXT), needs(MID_BEGIN, MID_END, MID), needs(LOW_BEGIN, HEIGHT, LOW)
    curve = np.array([top] * TOP_END + smooth(top, mid, MID_BEGIN - TOP_END) + [mid] * (MID_END - MID_BEGIN) +
                     smooth(mid, low, LOW_BEGIN - MID_END) + [low] * (HEIGHT - LOW_BEGIN), np.int64)
    out = (rgb * curve[:, None, None]) >> 12
    most = np.full(HEIGHT, SPOT, np.int64)
    most[:TOP_END] = TEXT * 15 // 16
    most[LOW_BEGIN - 2:] = LOW * 15 // 16
    level = light(out)
    for y, x in zip(*np.nonzero(level > most[:, None])):
        out[y, x] = (out[y, x] * _factor(int(level[y, x]), int(most[y]))) >> 12
    dark = 16 - -(-int(curve.max()) * 16 // 4096)
    return np.minimum(255, out * 16 // (16 - dark)), dark


# --- tiles and palettes ---------------------------------------------------------------


def _means(points: np.ndarray, weight: np.ndarray, count: int, rounds: int) -> np.ndarray:
    """`count` colours for the points: the first the one most of them have, each next the
    one the points miss most, and then what their own points have in the middle."""
    chosen = [int(weight.argmax())]
    miss = ((points - points[chosen[0]]) ** 2).sum(1)
    for _ in range(count - 1):
        at = int((miss * weight).argmax())
        chosen.append(at)
        miss = np.minimum(miss, ((points - points[at]) ** 2).sum(1))
    middle = points[chosen].copy()
    for _ in range(rounds):
        nearest = ((points[:, None] - middle[None]) ** 2).sum(2).argmin(1)
        share = np.bincount(nearest, weight, count).astype(np.int64)
        total = np.stack([np.bincount(nearest, weight * points[:, c], count) for c in range(points.shape[1])], 1).astype(np.int64)
        used = share > 0
        middle[used] = (2 * total[used] + share[used, None]) // (2 * share[used, None])
    return middle


def convert(rgb: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """-> each tile's palette (768), each tile's 8x8 indices 1 to 15, the palettes in RGB555"""
    # Eighths of a step of RGB555.
    fine = rgb.astype(np.int64) * 248 // 255
    tiles = fine.reshape(24, 8, 32, 8, 3).swapaxes(1, 2).reshape(768, 64, 3)
    mean = tiles.sum(1) // 64
    spread = np.abs(tiles - mean[:, None]).sum(1) // 64
    signs = np.concatenate([mean, spread], 1)
    group = ((signs[:, None] - _means(signs, np.ones(768, np.int64), PALETTES, 12)[None]) ** 2).sum(2).argmin(1)
    palettes = np.zeros((PALETTES, COLOURS, 3), np.int64)
    miss = np.zeros(768, np.int64)
    for turn in range(12):
        for p in range(PALETTES):
            mine = np.nonzero(group == p)[0]
            if len(mine) == 0:
                # Nobody wants it: the tile that fares worst begins it anew.
                mine = np.array([int(miss.argmax())])
                miss[mine] = 0
            points, count = np.unique((tiles[mine].reshape(-1, 3) + 4) // 8, axis=0, return_counts=True)
            palettes[p] = np.minimum(31, (_means(points * 8, count, min(COLOURS, len(points)), 8) + 4) // 8)[
                np.minimum(np.arange(COLOURS), len(points) - 1)]
        # (32 bits hold it: 64 points of at most 3 x 248 squared.)
        far = np.stack([_far(tiles.astype(np.int32), palettes[p].astype(np.int32) * 8) for p in range(PALETTES)], 1)
        group, miss = far.argmin(1), far.min(1)
    return group, _spread(fine, group, palettes), palettes


def _far(tiles: np.ndarray, palette: np.ndarray) -> np.ndarray:
    """How much of each tile a palette misses."""
    least = None
    for colour in palette:
        d = tiles - colour
        d *= d
        d = d[..., 0] + d[..., 1] + d[..., 2]
        least = d if least is None else np.minimum(least, d, out=least)
    return least.sum(1, dtype=np.int64)


def _spread(fine: np.ndarray, group: np.ndarray, palettes: np.ndarray) -> np.ndarray:
    """Each point's index; what it misses goes on to its neighbours, three quarters of it."""
    lists = [[tuple(int(v) * 8 for v in colour) for colour in palette] for palette in palettes]
    group_of = group.reshape(24, 32).tolist()
    rows = fine.tolist()
    index = np.zeros((HEIGHT, WIDTH), np.uint8)
    here = [[0, 0, 0] for _ in range(WIDTH + 2)]
    for y in range(HEIGHT):
        below = [[0, 0, 0] for _ in range(WIDTH + 2)]
        step = 1 if y % 2 == 0 else -1
        line, groups = rows[y], group_of[y // 8]
        for x in range(WIDTH) if step == 1 else range(WIDTH - 1, -1, -1):
            r, g, b = line[x]
            e = here[x + 1]
            r, g, b = r + e[0] // 64, g + e[1] // 64, b + e[2] // 64
            best, least = 0, 1 << 60
            colours = lists[groups[x // 8]]
            for i, (cr, cg, cb) in enumerate(colours):
                d = (cr - r) * (cr - r) + (cg - g) * (cg - g) + (cb - b) * (cb - b)
                if d < least:
                    best, least = i, d
            index[y, x] = best + 1
            cr, cg, cb = colours[best]
            r, g, b = 3 * (r - cr), 3 * (g - cg), 3 * (b - cb)
            for to, share in ((here[x + 1 + step], 7), (below[x + 1], 5), (below[x + 1 - step], 3),
                              (below[x + 1 + step], 1)):
                to[0] += r * share
                to[1] += g * share
                to[2] += b * share
        here = below
    return index.reshape(24, 8, 32, 8).swapaxes(1, 2).reshape(768, 8, 8)


def picture_of(group: np.ndarray, index: np.ndarray, palettes: np.ndarray) -> np.ndarray:
    """The RGB555 points the tiles stand for."""
    tiles = palettes[group[:, None, None], index - 1]
    return tiles.reshape(24, 32, 8, 8, 3).swapaxes(1, 2).reshape(HEIGHT, WIDTH, 3)


# --- what the screen shows of it ------------------------------------------------------


def contrast_holds(ink: int, ground: int, times_ten: int = int(CONTRAST * 10)) -> bool:
    """Two amounts of light in 65536ths, by the usual rule: 5 % of stray light on both."""
    return (max(ink, ground) + 3277) * 10 >= times_ten * (min(ink, ground) + 3277)


def darker(rgb5: np.ndarray, dark: int, end: int) -> int:
    """The blend unit's number, from `dark` on, with which letters can stand down to line
    `end`."""
    while dark < 16 and int(light(shown(rgb5[:end], dark)).max()) > TEXT:
        dark += 1
    return dark


def check(name: str, rgb5: np.ndarray, darks: tuple[int, int, int], inks: list[tuple[int, int, int]]) -> None:
    for what, dark, end in (("the frame rate and the timer", darks[0], TOP_END),
                            ("a playtest ROM's rows", darks[1], ROWS_END),
                            ("a notice", darks[2], NOTICE_END)):
        ground = int(light(shown(rgb5[:end], dark)).max())
        for ink in inks:
            if not contrast_holds(int(light(np.array([[ink]]) * 2 * 255 // 63).max()), ground):
                raise LowerScreenError(f"generate_lower_screen: {name}: {what} in {ink} would have less than "
                                       f"{CONTRAST} : 1 against {ground / 65536:.3f} of white's light")


def picture_file(rgb: np.ndarray, shaded: bool, name: str, inks) -> bytes:
    dark = 0
    if shaded:
        rgb, dark = shade(rgb)
    group, index, palettes = convert(rgb)
    rgb5 = picture_of(group, index, palettes)
    darks = (dark, darker(rgb5, dark, ROWS_END), darker(rgb5, dark, NOTICE_END))
    check(name, rgb5, darks, inks)
    seen: dict[bytes, int] = {}
    tiles, cells = [], []
    for tile, palette in zip(index, group):
        for flips, turned in enumerate((tile, tile[:, ::-1], tile[::-1], tile[::-1, ::-1])):
            if turned.tobytes() in seen:
                cells.append(seen[turned.tobytes()] | flips << 10 | (FIRST_PALETTE + int(palette)) << 12)
                break
        else:
            seen[tile.tobytes()] = len(tiles)
            cells.append(len(tiles) | (FIRST_PALETTE + int(palette)) << 12)
            tiles.append(four_bits(tile))
    colours = np.zeros((PALETTES, 16), "<u2")
    colours[:, 1:] = palettes[..., 0] | palettes[..., 1] << 5 | palettes[..., 2] << 10
    return (struct.pack("<4sH3B23x", MAGIC, len(tiles), *darks) + colours.tobytes() +
            np.array(cells, "<u2").tobytes() + b"".join(tiles))


def four_bits(tile: np.ndarray) -> bytes:
    points = tile.reshape(-1).astype(np.uint8)
    return (points[0::2] | points[1::2] << 4).tobytes()


# --- letters --------------------------------------------------------------------------

# White, what stands back from it, and the players' colours, the third the headings' too.
INKS = [(31, 31, 31), (25, 26, 30), (31, 24, 23), (22, 26, 31), (31, 28, 9), (18, 30, 20)]
SIGNS = {":": "Colon", ",": "Comma", ".": "Period", "-": "Dash", '"': "Quote", "&": "Ampers", "/": "Slash",
         "'": "Apostrophe", "?": "Question", "(": "BracketOpen", ")": "BracketClose"}
# Where the staff roll sets a letter on its line, in points from the top (scstaffroll.c).
LOWERED = dict.fromkeys("bdfhijklt0123456789&?\"", 1) | {".": 9, ",": 10, "-": 5, "'": 1, "/": 1}
NARROW = {"I": 2, "i": 2, "l": 2, "1": 4, "j": 3, "(": 3, ")": 3, "/": 5, "f": 5, "r": 5, "t": 5}
DRAWN = {
    ".": "/////XX/XX", ",": "/////XX/XX/X", ":": "//XX/XX//XX/XX", ";": "//XX/XX//XX/XX/X", "-": "///XXXXX/XXXXX",
    "'": ".XX/..X", '"': "X..X/X..X", "+": "/..XX/..XX/XXXXXX/..XX/..XX", "=": "/XXXXXX///XXXXXX", "_": "//////XXXXXX",
    "<": "....XX/..XXX/.XXX/XX/.XXX/..XXX/....XX", ">": "XX/.XXX/..XXX/....XX/..XXX/.XXX/XX",
    "%": "XX..XX/XX..XX/...XX/..XX/.XX/XX..XX/XX..XX", "!": "..XX/..XX/..XX/..XX/..XX//..XX", "|": "..XX/..XX/..XX/..XX/..XX/..XX/..XX",
    "*": "/XX..XX/.XXXX/XXXXXX/.XXXX/XX..XX", "#": ".X..X/XXXXXX/.X..X/.X..X/XXXXXX/.X..X", "$": "..XX/.XXXXX/XX/.XXXX/....XX/XXXXX/..XX",
    "@": ".XXXX/X....X/X.XX.X/X.XX.X/X.XXXX/X/.XXXX", "[": ".XXXX/.XX/.XX/.XX/.XX/.XX/.XXXX", "]": ".XXXX/...XX/...XX/...XX/...XX/...XX/.XXXX",
    "\\": "XX/XX/.XX/..XX/...XX/....XX/....XX", "^": "..XX/.XXXX/XX..XX", "`": ".XX/..XX", "~": "///.XX..X/X..XX",
    "{": "...XXX/..XX/..XX/.XX/..XX/..XX/...XXX", "}": ".XXX/...XX/...XX/....XX/...XX/...XX/.XXX",
}


def staff_letter(roll: RelocFile, offset: int) -> list[list[int]]:
    """A letter of the staff roll's text box, two bits a point (lbCommonDecodeBitmapSiz4b):
    rows of 0 to 3."""
    sprite = roll.sprite(offset)
    out = [[0] * sprite.width for _ in range(sprite.height)]
    y = 0
    for n in range(sprite.nbitmaps):
        bitmap = roll.bitmap(sprite.bitmap + n * 16)
        for r in range(min(bitmap.actual_height or sprite.bmheight, sprite.height - y)):
            for x in range(min(bitmap.width, sprite.width)):
                i = r * bitmap.width_img + (x ^ 8 if (sprite.attr & 0x200) and (r & 1) else x)
                out[y + r][x] = roll.payload[bitmap.buf + i // 4] >> (6 - 2 * (i & 3)) & 3
        y += sprite.bmheight
    return out


def gather(rows: list[list[int]], count: int, most: int = 3) -> list[tuple[list[int], int]]:
    """The rows in `count` neighbouring groups that are as alike inside as can be, each as
    (sum, how many). Whole numbers: twelfths of the squares."""
    n, wide = len(rows), len(rows[0])
    if count >= n:
        return [(row, 1) for row in rows]
    scale = count * count * 20
    best = {(0, 0): (0, None)}
    for g in range(1, count + 1):
        for end in range(g, n + 1):
            for begin in range(max(g - 1, end - most), end):
                if (g - 1, begin) not in best:
                    continue
                size = end - begin
                total = [sum(rows[y][x] for y in range(begin, end)) for x in range(wide)]
                alike = sum(12 * sum(rows[y][x] ** 2 for y in range(begin, end)) - 12 // size * total[x] ** 2
                            for x in range(wide))
                # A little for groups of one size: 9 squares are a full point's.
                cost = best[g - 1, begin][0] + alike * scale + 9 * 12 * wide * (size * count - n) ** 2
                if (g, end) not in best or cost < best[g, end][0]:
                    best[g, end] = (cost, begin)
    out, end = [], n
    for g in range(count, 0, -1):
        begin = best[g, end][1]
        out.append(([sum(rows[y][x] for y in range(begin, end)) for x in range(wide)], end - begin))
        end = begin
    return out[::-1]


def cell_of(letter: str, rows: list[list[int]]) -> np.ndarray:
    """Shades 0 to 15 in a cell of 8x8, a capital's in the first seven rows."""
    left = min(x for row in rows for x, v in enumerate(row) if v)
    right = max(x for row in rows for x, v in enumerate(row) if v) + 1
    lines = [[0] * (right - left)] * LOWERED.get(letter, 0 if letter.isupper() or letter in "()" else 3)
    lines = (lines + [row[left:right] for row in rows] + [[0] * (right - left)] * 16)[:16]
    if letter in "gpqy":
        parts = [(2, gather(lines[4:14], 6))]
    elif letter in "bdfhklt":
        parts = [(0, [(row, 1) for row in lines[2:4]]), (2, gather(lines[4:13], 5))]
    elif letter == "i":
        parts = [(0, gather(lines[2:13], 7, 2))]
    elif letter == "j":
        parts = [(0, gather(lines[2:14], 8, 2))]
    elif letter.islower():
        parts = [(2, gather(lines[4:13], 5))]
    else:
        begin = 2 if letter.isdigit() or letter in "?&" else 1
        parts = [(0, gather(lines[begin:begin + 12], 7))]
    cell = np.zeros((8, 8), np.int64)
    width = min(NARROW.get(letter, 6), right - left)
    tall = [([0] * (right - left), 1)] * 8
    for at, part in parts:
        tall[at:at + len(part)] = part
    # The same for the columns, of the rows as they are now, all in twelfths of 3.
    grid = [[row[x] * 12 // size for row, size in tall] for x in range(right - left)]
    for x, (column, size) in enumerate(gather(grid, width, 4)):
        for y, value in enumerate(column):
            # (A tenth is dropped, and the rest a quarter stronger: what is nearly full is full.)
            cell[y, 1 + (6 - width) // 2 + x] = max(0, min(15, (value * 1000 // (36 * size) - 100) * 15 // 800))
    return cell


def edged(cell: np.ndarray) -> np.ndarray:
    """The palette's indices: the letter 2 to 15, 1 next to it."""
    ink = cell >= 3
    near = np.zeros((10, 10), bool)
    for y in range(3):
        for x in range(3):
            near[y:y + 8, x:x + 8] |= ink
    return np.where(ink, cell, np.where(near[1:9, 1:9], 1, 0)).astype(np.uint8)


def drawn(shape: str) -> np.ndarray:
    cell = np.zeros((8, 8), np.int64)
    rows = shape.split("/")
    wide = max(len(row) for row in rows)
    for y, row in enumerate(rows):
        for x, point in enumerate(row):
            cell[y, 1 + (6 - wide) // 2 + x] = 15 if point == "X" else 0
    return cell


def letters_file(repo: Path, offsets: dict[str, int]) -> bytes:
    roll = RelocFile(repo / O2R / "reloc_scene/SCStaffroll")
    names = {c: f"{c}Upper" for c in map(chr, range(65, 91))} | {c: f"{c.upper()}Lower" for c in map(chr, range(97, 123))}
    names |= {c: c for c in "0123456789"} | {c: n for c, n in SIGNS.items() if c not in DRAWN}
    palettes = np.zeros((len(INKS), 16), "<u2")
    for p, ink in enumerate(INKS):
        for shade_ in range(2, 16):
            r, g, b = (v * shade_ // 15 for v in ink)
            palettes[p, shade_] = r | g << 5 | b << 10
    tiles = []
    for code in range(32, 128):
        letter = chr(code)
        if letter in names:
            cell = cell_of(letter, staff_letter(roll, offsets[f"llSCStaffrollTextBox{names[letter]}Sprite"]))
        else:
            cell = drawn(DRAWN.get(letter, ""))
        tiles.append(four_bits(edged(cell)))
    return palettes.tobytes() + b"".join(tiles)


# --- all of them ----------------------------------------------------------------------


def raster(path: Path, name: str, offset: int) -> np.ndarray:
    _, rows = decode_sprite_raster(RelocFile(path), name, offset)
    return np.array(rows, np.uint8).reshape(len(rows), -1, 4)[..., :3]


def background(path: Path, name: str, offset: int) -> np.ndarray:
    points = raster(path, name, offset)
    if points.shape != (220, 300, 3):
        raise LowerScreenError(f"generate_lower_screen: {name}: {points.shape[1]}x{points.shape[0]}, not 300x220")
    return resize(points, 55, 48, (300 * 48 - WIDTH * 55) // 2)


def wall(path: Path, name: str, offset: int) -> np.ndarray:
    """The selects' stone, drawn from the point (10, 10) on: it goes on where the upper
    screen ends."""
    tile = raster(path, name, offset)
    rows, columns = (np.arange(240) + 240 - 10) % tile.shape[0], (np.arange(320) - 10) % tile.shape[1]
    return resize(tile[rows][:, columns], 5, 4)


# The Results' backdrop in the winner's colours (mnVSResultsMakeWallpaper): black and white
# of it, by player.
WINNERS = [((0x5C, 0x2B, 0x27), (0x98, 0x6F, 0x6C)), ((0x39, 0x39, 0x99), (0x86, 0x86, 0xD1)),
           ((0x69, 0x58, 0x2B), (0x9B, 0x8E, 0x6C)), ((0x2B, 0x44, 0x36), (0x71, 0x82, 0x78))]


def pictures(repo: Path, offsets: dict[str, int]):
    """Every picture of the game's own: name, points, whether it is shaded."""
    for source in SOURCES:
        points = background(repo / O2R / source.o2r, source.key, source.sprite_offset)
        if source.battle:
            yield source.key, points, True
            continue
        grey = points[..., :1]
        for player, (black, white) in enumerate(WINNERS):
            low, high = np.array(black, np.int64), np.array(white, np.int64)
            yield f"{source.key}{player}", (low * (255 - grey) + high * grey + 127) // 255, True
    yield "menu", background(repo / O2R / "reloc_menus/MNCommon", "menu",
                             offsets["llMNCommonSmashBrosCollageSprite"]), False
    yield "select", wall(repo / O2R / "reloc_menus/MNSelectCommon", "select",
                         offsets["llMNSelectCommonStoneBackgroundSprite"]), False


def remix_pictures(stages_root: Path):
    """The Remix stages' that have one of their own (scripts/p5/stage_generate.py has put its
    file for the upper screen next to stage.json)."""
    for path in sorted(stages_root.glob("*/native_wallpaper_p5_*.bin")):
        name = path.stem.removeprefix("native_wallpaper_")
        fid, offset = json.loads((path.parent / "stage.json").read_text(encoding="utf-8"))["wallpaper"]
        yield name, background(path.parent / "o2r" / f"{fid:04x}", name, offset), True


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--only", nargs="*", help="these alone")
    parser.add_argument("--stages-root", type=Path, help="instead: the exported Remix stages' in here")
    args = parser.parse_args(argv)
    repo = args.repo_root.resolve()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    if args.stages_root is not None:
        todo = remix_pictures(args.stages_root)
    else:
        offsets = load_reloc_offsets(repo)
        if not args.only or "letters" in args.only:
            (args.output_dir / "letters.bin").write_bytes(letters_file(repo, offsets))
        todo = pictures(repo, offsets)
    for name, points, shaded in todo:
        if args.only and name not in args.only:
            continue
        # In a match the text is white; the room's rows on the selects have the others too.
        data = picture_file(points, shaded, name, INKS[:1] if shaded else INKS)
        (args.output_dir / f"{name}.bin").write_bytes(data)
        tiles, *darks = struct.unpack_from("<H3B", data, 4)
        print(f"{name}: {tiles} tiles, {len(data)} bytes, dark {'/'.join(map(str, darks))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
