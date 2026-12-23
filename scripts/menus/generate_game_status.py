#!/usr/bin/env python3
"""menus/game_status.bin: IFCommonGameStatus (the countdown's lamps, GO, TIME UP,
GAME SET) as a battle keeps it.

A battle used to read the extracted file whole, 152 KB, bake GO and the letters
of both end messages out of it and drop the letters again. Here that is done: the
image that stays (sprite and bitmap records, the lamps', the rod's and the
frame's pixels), GO's OBJ bank and the two end banks, run-length coded as the
draw path unpacks them. Tables and tile plans are read from
src/nds/nds_ifcommon_oam.c, and every rule of the baking is the one there
(ndsIFCommonBakeGoRow, ndsIFCommonRleEncode, and ndsRelocIfBuildSpans of
src/port/reloc_backend_force_load.c).

    words   magic, sum of the words from the fourth to the last slot, sum of what
            follows the slots, image bytes, source bytes, spans, slots,
            halfwords of GO, of TIME UP, of GAME SET
    spans   source offset, image offset, bytes
    slots   a pointer's place in the image and what it points to there, both in
            words (u16); FFFF for NULL
    the three streams, each to a word, then the image

    generate_game_status.py SOURCE OUT
"""
from __future__ import annotations

import re
import struct
import sys
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from nds_word_sum import word_sum, words  # noqa: E402

MAGIC = 0x32534647  # "GFS2"
SPANS_MOST, SLOTS_MOST = 48, 96         # NDS_RELOC_IF_SPANS_MAX, NDS_RELOC_IF_SLOTS_MAX
GO_SLOTS = (0, 7168, 14336)
GO_BYTES, END_BYTES = 17408, 20736
LEAST = 112             # NDS_IFCOMMON_GO_ALPHA_THRESHOLD
SPRITE_WORDS, BITMAP_WORDS = 17, 4
HALVES = {0, 1, 4, 5, 7, 9, 10, 11, 16}     # a Sprite's words that are two s16
BYTES = {6, 12}                             # and four u8


def specs() -> tuple[list[tuple[int, list[tuple[int, ...]]]], dict[str, list[tuple[int, int]]]]:
    """Each asset's sprite and tiles, and the end messages' slots, from the C tables."""
    source = (ROOT / "src/nds/nds_ifcommon_oam.c").read_text(encoding="utf-8")
    table = source[source.index("static const NDSIFCommonAssetSpec sNdsIFCommonAssetSpecs["):]
    table = table[table.index("= {") + 3:table.index("\n};")]
    out = []
    for row in re.split(r"(?=\{ 0x)", table)[1:]:
        number = re.match(r"\{ (0x[0-9a-f]+)u,(?:[^,]*,){6} (\d+),", row)
        tiles = [tuple(map(int, t.split(","))) for t in re.findall(r"(?<!NO_)TILE\(([^)]*)\)", row)]
        assert len(tiles) == int(number[2]), row
        out.append((int(number[1], 16), tiles))
    names = re.findall(r"nNDSIFCommonAsset\w+", source[source.index("enum NDSIFCommonNativeAssetKind"):].split("};")[0])
    slots = {}
    for name in ("TimeUp", "GameSet"):
        body = source[source.index(f"sNdsIFCommon{name}Slots[6] = {{"):].split("};")[0]
        slots[name] = [(names.index(a), int(b)) for a, b in re.findall(r"\{ (\w+), (\d+)u \}", body)]
        assert len(slots[name]) == 6
    return out, slots


class Source:
    def __init__(self, data: bytes) -> None:
        extern = struct.unpack_from("<I", data, 72)[0]
        at = 76 + 2 * extern
        size = struct.unpack_from("<I", data, at)[0]
        self.big = data[at + 4:at + 4 + size]
        self.size = (size + 15) & ~15
        self.word = [w for w, in struct.iter_unpack(">I", self.big)]
        self.pointer: dict[int, int] = {}
        slot = struct.unpack_from("<H", data, 68)[0]
        while slot != 0xFFFF:
            word = self.word[slot]
            self.pointer[slot * 4] = (word & 0xFFFF) * 4
            slot = word >> 16

    def half(self, at: int) -> int:
        return struct.unpack_from(">H", self.big, at)[0]

    def bitmaps(self, sprite: int) -> list[tuple[int, int, int, int]]:
        """(width of a row in texels, rows, pixels, its own offset)"""
        out = []
        for i in range(self.half(sprite + 40)):
            at = self.pointer[sprite + 52] + 16 * i
            out.append((self.half(at + 2) or self.half(at), self.half(at + 12) or self.half(sprite + 44),
                        self.pointer[at + 8], at))
        return out


def pack(value: int) -> int:
    return 0x8000 | value >> 27 | (value >> 19 & 31) << 5 | (value >> 11 & 31) << 10


def letter(src: Source, sprite: int, tiles: list[tuple[int, ...]], bank: bytearray, at: int) -> None:
    """One RGBA32 sprite at 0.8, laid out in OBJ cells from `at` on."""
    width, height = src.half(sprite + 4), src.half(sprite + 6)
    rows: list = [None] * height
    first = 0
    for row_width, count, pixels, _ in src.bitmaps(sprite):
        for y in range(count):
            if first + y < height and rows[first + y] is None:
                rows[first + y] = (pixels // 4 + y * row_width, (y & 1) << 1)
        first += src.half(sprite + 44) or count

    @lru_cache(None)
    def pixel(x: int, y: int) -> int:
        xq, yq = x * 320 + 32, y * 320 + 32
        left, up = xq >> 8, yq >> 8
        if up >= height or left >= width:
            return 0
        right, down = min(left + 1, width - 1), min(up + 1, height - 1)
        fx, fy = xq & 255, yq & 255
        texels = [src.word[rows[b][0] + (a ^ rows[b][1])] for b in (up, down) for a in (left, right)]
        weights = [(256 - fx) * (256 - fy), fx * (256 - fy), (256 - fx) * fy, fx * fy]
        weight = sum((t & 255) * w for t, w in zip(texels, weights))
        if weight == 0 or (weight + 0x8000) >> 16 < LEAST:
            return 0
        solid = weight == 255 << 16
        value = 0
        for shift in (24, 16, 8):
            total = sum((t >> shift & 255) * (w if solid else w * (t & 255)) for t, w in zip(texels, weights))
            value |= ((total + 0x8000) >> 16 if solid else (total + weight // 2) // weight) << shift
        return pack(value)

    for sx, sy, w, h, cell_w, cell_h, pad_x, pad_y in tiles:
        for y in range(h):
            for x in range(w):
                struct.pack_into("<H", bank, at + 2 * ((pad_y + y) * cell_w + pad_x + x), pixel(sx + x, sy + y))
        at += cell_w * cell_h * 2


def encode(bank: bytes) -> list[int]:
    """Runs of zeros by their length, others with bit 15 and their halfwords."""
    data = [h for h, in struct.iter_unpack("<H", bank)]
    out, i, n = [], 0, len(data)
    while i < n:
        start = i
        if data[i] == 0:
            while i < n and data[i] == 0 and i - start < 0x7FFF:
                i += 1
            out.append(i - start)
        else:
            while i < n and i - start < 0x7FFF and not (data[i] == 0 and (i + 1 >= n or data[i + 1] == 0)):
                i += 1
            out += [0x8000 | i - start, *data[start:i]]
    return out


def image(src: Source, table: list) -> tuple[bytes, list[tuple[int, int, int]], list[tuple[int, int | None]]]:
    """What stays, its spans, and its pointers (place, target) as image offsets."""
    size = {0: lambda t: (t + 1) // 2, 1: lambda t: t, 2: lambda t: 2 * t, 3: lambda t: 4 * t}
    drops = set()
    native = bytearray(b"".join(struct.pack("<I", w) for w in src.word).ljust(src.size, b"\0"))
    done = set()

    def turn(at: int, halves: set, octets: set, count: int) -> None:
        for i in range(count):
            if at + 4 * i in done:
                continue
            done.add(at + 4 * i)
            word = src.big[at + 4 * i:at + 4 * i + 4]
            if i in halves:
                native[at + 4 * i:at + 4 * i + 4] = word[1::-1] + word[3:1:-1]
            elif i in octets:
                native[at + 4 * i:at + 4 * i + 4] = word
                if i == 12:         # format, size, and two bytes nobody reads as the loader left them
                    native[at + 4 * i + 2:at + 4 * i + 4] = word[1::-1]

    for sprite, tiles in table:
        turn(sprite, HALVES, BYTES, SPRITE_WORDS)
        for row_width, _, pixels, at in src.bitmaps(sprite):
            turn(at, {0, 1, 3}, set(), BITMAP_WORDS)
            if tiles:
                drops.add((pixels, size[src.big[sprite + 49]](row_width * src.half(at + 12))))
    spans, start, cursor = [], 0, 0
    for at, count in [*sorted(drops), (src.size, 0)]:
        if at > start:
            cursor += start - cursor & 7
            spans.append((start, cursor, at - start))
            cursor += at - start
        start = max(start, at + count)

    def place(offset: int) -> int | None:
        return next((d + offset - s for s, d, n in spans if s <= offset < s + n), None)

    out = bytearray(cursor)
    for s, d, n in spans:
        out[d:d + n] = native[s:s + n]
    slots = [(place(slot), place(target)) for slot, target in src.pointer.items()]
    for slot, _ in slots:
        out[slot:slot + 4] = bytes(4)
    return bytes(out), spans, slots


def build(data: bytes) -> bytes:
    src = Source(data)
    table, messages = specs()
    kept, spans, slots = image(src, table)
    go = bytearray(GO_BYTES)
    for index, at in enumerate(GO_SLOTS):
        letter(src, *table[index], go, at)
    streams = [encode(go)]
    for name in ("TimeUp", "GameSet"):
        bank = bytearray(END_BYTES)
        for index, at in messages[name]:
            letter(src, *table[index], bank, at)
        streams.append(encode(bank))
    return pack_file(kept, src.size, spans, slots, streams)


def pack_file(kept: bytes, source_bytes: int, spans: list, slots: list, streams: list[list[int]]) -> bytes:
    """The file. What the game takes on trust because the sums say so is held to it here."""
    ends = [place + size for _, place, size in spans]
    if not (len(kept) % 4 == 0 and len(spans) <= SPANS_MOST and len(slots) <= SLOTS_MOST and max(ends) <= len(kept)
            and all(a % 4 == 0 and 0 <= a < len(kept) for a, _ in slots)
            and all(b is None or b % 4 == 0 and 0 <= b < min(len(kept), 0xFFFF * 4) for _, b in slots)
            and all(2 * (len(stream) + 1) <= len(kept) for stream in streams)):
        raise SystemExit("GAME_STATUS: the image, its tables and the streams do not fit each other")
    tables = struct.pack("<7I", len(kept), source_bytes, len(spans), len(slots), *map(len, streams))
    tables += b"".join(struct.pack("<3I", *span) for span in spans)
    tables += b"".join(struct.pack("<2H", a // 4, 0xFFFF if b is None else b // 4) for a, b in slots)
    body = b"".join(struct.pack(f"<{len(stream)}H", *stream) + bytes(2 * (len(stream) & 1)) for stream in streams) + kept
    return struct.pack("<3I", MAGIC, word_sum(words(tables)), word_sum(words(body))) + tables + body


def main() -> int:
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    out = Path(sys.argv[2])
    data = build(Path(sys.argv[1]).read_bytes())
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    print(f"GAME_STATUS: {len(data)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
