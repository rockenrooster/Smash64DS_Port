#!/usr/bin/env python3
"""loads.bin: what a load reads, so that the ARM7 can read it ahead
(src/nds/nds_load_ahead.c), made from scripts/loads/load_lists.txt.

The text names files and places in them, never what they hold:

    turns 9 10                  the phases in which a load takes its fighters
                                in turns, a few KB of each
    [scene 22]                  what every load of a scene reads,
    [stage 4 hyrule]            what a stage adds,
    [kind 1 fox]                and a fighter: one of the game's own kinds
    [content 7 crash]           or a content,
    [pair 1 fox]                and what one of the first has loaded besides in a
                                match of at most two different fighters
    3 reloc/reloc_effects/EFCommonEffects1          phase and file, or a part of
    5 p4/entry_texels.bin 28672 2660                it: from, bytes

scripts/tools/record_loads.py writes it anew. A list may be out of date: a load
then takes a little longer and is as right as ever. So a row whose file the ROM
does not have (version A has neither Ike nor Palutena), or that lies behind a
file's end, is left out, and so is what is too much; the build says so once.

A file is opened by the page of names.bin that has its name. So before the files
that lie together come the pages with their names, which the text does not say.

The rows of loads.bin are places in the finished ROM, and the file has to be in
it before ndstool lays it out: the ROM recipe (mk/rules_arm7.mk) reserves it and
fills it in last, as it does names.bin.

    nds_load_lists.py --reserve NITROFS_DIR   write NITROFS_DIR/loads.bin, empty
    nds_load_lists.py ROM                     fill it in place
    nds_load_lists.py ROM --check             exit 1 when it is not right
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from nds_nitrofs_names import NAME as NAMES, page_of, rom_files  # noqa: E402

LISTS = HERE / "loads/load_lists.txt"
NAME = "loads.bin"
MAGIC = 0x3153444C  # "LDS1"
SECTOR = 512
HEAD = 5                # words: magic, own sector, files, turns, lists
KEYS = {"scene": 0x100, "stage": 0x200, "kind": 0x300, "content": 0x400, "pair": 0x500}
PHASES = 32
MOST = 255              # sectors in a row
ROWS_MOST = 767         # in a list (NDS_LOAD_AHEAD_ROWS)
SECTORS = 1 << 19
# A hole this small between two rows is read with them: that takes a card less
# time than to begin anew.
HOLE = 2
# Where the fighters take turns, so much of each at a time.
TURN = 8


class ListsError(SystemExit):
    pass


class Lists:
    def __init__(self, text: str) -> None:
        self.turns = 0
        self.rows: dict[int, list[tuple[int, str, int, int | None]]] = {}
        at: list | None = None
        for number, line in enumerate(text.splitlines(), 1):
            words = line.split("#")[0].split()
            if not words:
                continue
            try:
                if words[0] == "turns":
                    for phase in words[1:]:
                        self.turns |= 1 << self.phase(phase)
                elif words[0].startswith("["):
                    kind, index = words[0][1:], int(words[1].rstrip("]"))
                    key = KEYS[kind] + index
                    if not 0 <= index < 0x100 or key in self.rows:
                        raise ValueError
                    at = self.rows[key] = []
                else:
                    start, size = (int(words[2]), int(words[3])) if len(words) == 4 else (0, None)
                    if len(words) not in (2, 4) or start < 0 or (size is not None and size < 1) or at is None:
                        raise ValueError
                    at.append((self.phase(words[0]), words[1], start, size))
            except (KeyError, ValueError, IndexError):
                raise ListsError(f"{LISTS.name}:{number}: {line.strip()!r} is no row") from None

    @staticmethod
    def phase(word: str) -> int:
        phase = int(word)
        if not 0 <= phase < PHASES:
            raise ValueError
        return phase


def rows_of(rows, places: dict[str, tuple[int, int]], turns: int) -> tuple[list[int], int]:
    """One list's words, and how many of its rows this ROM does not have."""
    names = places.get(NAMES, (0, 0))
    pages = (names[1] - names[0]) // SECTOR - 1         # the first sector is its head
    parts: list[list] = []      # phase, first sector, sector behind the last, pages of names
    opened: set[str] = set()
    known: set[int] = set()
    gone = 0
    for phase, path, start, size in sorted(rows, key=lambda row: row[0]):
        place = places.get(path)
        if place is None or start >= place[1] - place[0]:
            gone += 1
            continue
        end = place[1] if size is None else min(place[1], place[0] + start + size)
        first, last = (place[0] + start) // SECTOR, -(-end // SECTOR)
        if parts and parts[-1][0] == phase and parts[-1][1] <= first <= parts[-1][2] + HOLE:
            parts[-1][2] = max(parts[-1][2], last)
        else:
            parts.append([phase, first, last, []])
        if pages > 0 and path not in opened:
            opened.add(path)
            page = names[0] // SECTOR + 1 + page_of(path, pages)
            if page not in known:
                known.add(page)
                parts[-1][3].append(page)
    words = []
    for phase, first, last, needed in parts:
        most = TURN if turns >> phase & 1 else MOST
        pieces = [(page, page + 1) for page in sorted(needed)] + [
            (at, min(at + most, last)) for at in range(first, last, most)]
        for at, end in pieces:
            # Behind what a row can name, or more than the game takes of a list.
            if end > SECTORS or len(words) == ROWS_MOST:
                gone += 1
                break
            words.append(at | (end - at) << 19 | phase << 27)
    return words, gone


def table(lists: Lists, places: dict[str, tuple[int, int]], own: int, files: int) -> tuple[bytes, int]:
    """loads.bin whole, and how many rows were left out."""
    body: list[int] = []
    heads: list[int] = []
    gone = 0
    made: dict[int, list[int]] = {}
    for key, rows in sorted(lists.rows.items()):
        words, lost = rows_of(rows, places, lists.turns)
        gone += lost
        if words:
            made[key] = words
    at = HEAD + len(made)
    for key, words in made.items():
        # A short list lies in one sector: it is read at once.
        if len(words) + 1 <= SECTOR // 4 and at // 128 != (at + len(words)) // 128:
            pad = -at % 128
            body += [0] * pad
            at += pad
        if at > 0xFFFF:
            raise ListsError("the lists are larger than their directory can say")
        heads.append(key << 16 | at)
        body += [len(words), *words]
        at += len(words) + 1
    words = [MAGIC, own // SECTOR, files, lists.turns, len(made), *heads, *body]
    return struct.pack(f"<{len(words)}I", *words), gone


def reserve(folder: Path, lists: Lists) -> int:
    """As large as it can get: every file on its own, none next to another, a row
    more for each hole that is read along and one for each page of names, and
    before each list, to keep it in one sector, no more than its own size."""
    places, at = {}, 0
    for path in sorted(p for p in folder.rglob("*") if p.is_file()):
        size = path.stat().st_size
        places[path.relative_to(folder).as_posix()] = (at, at + size)
        at += (-(-size // SECTOR) + HOLE + 1) * SECTOR
    places.pop(NAMES, None)
    words = HEAD + sum(1 + 2 * (len(rows_of(rows, places, lists.turns)[0]) + 2 * len(rows) + 1)
                       for rows in lists.rows.values())
    empty = b"\xff" * (-(-4 * words // SECTOR) * SECTOR)
    target = folder / NAME
    if not target.is_file() or target.read_bytes() != empty:
        target.write_bytes(empty)
    print(f"LOAD_LISTS: {len(lists.rows)} lists, {len(empty)} bytes reserved")
    return 0


def filled(rom: bytes, lists: Lists) -> tuple[int, bytes, int]:
    """Where loads.bin lies in the ROM, what it should hold, the rows left out."""
    files, _, _, count = rom_files(rom)
    if NAME not in files:
        raise ListsError(f"the ROM has no {NAME}: run --reserve before ndstool")
    fat = struct.unpack_from("<I", rom, 0x48)[0]
    places = {path: struct.unpack_from("<II", rom, fat + 8 * i) for path, i in files.items()}
    start, end = places[NAME]
    data, gone = table(lists, places, start, count)
    if len(data) > end - start:
        raise ListsError(f"{NAME} has {end - start} bytes and needs {len(data)}: reserve anew")
    return start, data.ljust(end - start, b"\xff"), gone


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("rom", type=Path, nargs="?")
    ap.add_argument("--reserve", type=Path, metavar="NITROFS_DIR")
    ap.add_argument("--check", action="store_true", help="exit 1 when the ROM's lists are not right")
    ap.add_argument("--lists", type=Path, default=LISTS, help="another text")
    args = ap.parse_args()
    if (args.rom is None) == (args.reserve is None):
        ap.error("give a ROM or --reserve NITROFS_DIR")
    lists = Lists(args.lists.read_text(encoding="utf-8"))
    if args.reserve is not None:
        return reserve(args.reserve, lists)
    rom = args.rom.read_bytes()
    start, data, gone = filled(rom, lists)
    right = rom[start:start + len(data)] == data
    if not args.check and not right:
        with args.rom.open("r+b") as f:
            f.seek(start)
            f.write(data)
    rows = sum(len(rows) for rows in lists.rows.values())
    print(f"LOAD_LISTS: {len(lists.rows)} lists, {rows - gone} rows" +
          (f"; {gone} do not fit this ROM and were left out" if gone else "") +
          ("" if right or not args.check else ": NOT right"))
    return 0 if right or not args.check else 1


if __name__ == "__main__":
    sys.exit(main())
