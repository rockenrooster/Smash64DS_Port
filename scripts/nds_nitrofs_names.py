#!/usr/bin/env python3
"""names.bin: every file of the ROM by its path's hash, so that the game finds
a name with one sector read (ndsAudioStorageFindFile, src/nds/nds_audio_storage.c).

NitroROM finds a file by walking the name table entry by entry, through every
directory on the way: loading one match looked up 202 names and read 707
sectors for them. In here a hash of the path up to the file name's fourth letter
says which sector has its row, so that files named alike lie together: 65 reads
for the same match. When that sector is full, the row is in the next one that
was not.

    sector 0        magic, files in the ROM, size and place of its name table,
                    pages (five words; the rest is FF)
    one per page    64 rows of the whole path's hash (FNV-1a), a check (16 bits
                    of a second hash) and the file id; free rows, FF, come last

The file has to be in the ROM before ndstool numbers the files, so the ROM
recipe (mk/rules_arm7.mk) runs this twice: --reserve writes it empty, as large
as the names in the NitroFS folder need, and after ndstool and
nds_nitrofs_order.py the rows are filled in from the finished ROM's own name
table. The game takes a table that does not fit its ROM for none and walks.

    nds_nitrofs_names.py --reserve NITROFS_DIR   write NITROFS_DIR/names.bin
    nds_nitrofs_names.py ROM                     fill it in place
    nds_nitrofs_names.py ROM --check             exit 1 when it is not right
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

NAME = "names.bin"
MAGIC = 0x314D414E  # "NAM1"
SECTOR = 512
ROW = struct.Struct("<IHH")
ROWS = SECTOR // ROW.size
NONE = 0xFFFF
LETTERS = 4


class NamesError(SystemExit):
    pass


def hashes(path: str) -> tuple[int, int]:
    """(hash, check) of a path from the root, without a leading slash."""
    h, c = 0x811C9DC5, 0
    for byte in path.encode("ascii"):
        h = ((h ^ byte) * 0x01000193) & 0xFFFFFFFF
        c = (c * 31 + byte) & 0xFFFFFFFF
    return h, (c ^ (c >> 16)) & 0xFFFF


def page_of(path: str, pages: int) -> int:
    """Where the search for a path begins."""
    folder, slash, name = path.rpartition("/")
    return (hashes(folder + slash + name[:LETTERS])[0] * pages) >> 32


def pages_for(names: int) -> int:
    """Pages that these names fill to a half at most, in steps of 16."""
    return max(16, -(-names // (16 * ROWS // 2)) * 16)


def fill_table(files: dict[str, int], pages: int) -> bytes:
    """The pages' rows. Two paths the game could not tell apart are an error."""
    rows: list[list[tuple[int, int, int]]] = [[] for _ in range(pages)]
    seen: dict[tuple[int, int], str] = {}
    if len(files) >= pages * ROWS:
        raise NamesError(f"{len(files)} names do not fit {pages} pages: reserve anew")
    for path, file_id in sorted(files.items()):
        h, c = hashes(path)
        if (h, c) in seen:
            raise NamesError(f"{path} and {seen[h, c]} have the same hashes")
        seen[h, c] = path
        page = page_of(path, pages)
        while len(rows[page]) == ROWS:
            page = (page + 1) % pages
        rows[page].append((h, c, file_id))
    out = bytearray(b"\xff" * (pages * SECTOR))
    for index, page in enumerate(rows):
        for row, values in enumerate(page):
            ROW.pack_into(out, index * SECTOR + row * ROW.size, *values)
    return bytes(out)


def rom_files(rom: bytes) -> tuple[dict[str, int], int, int, int]:
    """Every path of the ROM with its file id; the name table's place and
    size; the number of files the ROM can tell apart (its FAT)."""
    fnt, size, _fat, fat_size = struct.unpack_from("<IIII", rom, 0x40)
    files: dict[str, int] = {}

    def walk(index: int, prefix: str) -> None:
        sub, file_id = struct.unpack_from("<IH", rom, fnt + 8 * index)
        at = fnt + sub
        while rom[at]:
            kind = rom[at]
            name = rom[at + 1 : at + 1 + (kind & 0x7F)].decode("ascii")
            at += 1 + (kind & 0x7F)
            if kind & 0x80:
                walk(struct.unpack_from("<H", rom, at)[0] & 0xFFF, f"{prefix}{name}/")
                at += 2
            else:
                files[prefix + name] = file_id
                file_id += 1

    walk(0, "")
    return files, fnt, size, fat_size // 8


def head(files_in_rom: int, fnt: int, fnt_size: int, pages: int) -> bytes:
    return struct.pack("<5I", MAGIC, files_in_rom, fnt_size, fnt, pages).ljust(SECTOR, b"\xff")


def reserve(folder: Path) -> int:
    paths = {p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file()}
    pages = pages_for(len(paths | {NAME}))
    empty = b"\xff" * ((1 + pages) * SECTOR)
    target = folder / NAME
    if not target.is_file() or target.read_bytes() != empty:
        target.write_bytes(empty)
    print(f"NITROFS_NAMES: {len(paths | {NAME})} names, {pages} pages reserved")
    return 0


def table_of(rom: bytes) -> tuple[int, bytes, int]:
    """Where names.bin lies in the ROM, what it should hold, how many names."""
    files, fnt, fnt_size, count = rom_files(rom)
    if NAME not in files:
        raise NamesError(f"the ROM has no {NAME}: run --reserve before ndstool")
    fat = struct.unpack_from("<I", rom, 0x48)[0]
    start, end = struct.unpack_from("<II", rom, fat + 8 * files[NAME])
    pages = (end - start) // SECTOR - 1
    if pages < 1 or (end - start) % SECTOR or start % SECTOR:
        raise NamesError(f"{NAME} at {start:#x}..{end:#x} is not whole sectors")
    return start, head(count, fnt, fnt_size, pages) + fill_table(files, pages), len(files)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("rom", type=Path, nargs="?")
    ap.add_argument("--reserve", type=Path, metavar="NITROFS_DIR")
    ap.add_argument("--check", action="store_true", help="exit 1 when the ROM's table is not right")
    args = ap.parse_args()
    if (args.rom is None) == (args.reserve is None):
        ap.error("give a ROM or --reserve NITROFS_DIR")
    if args.reserve is not None:
        return reserve(args.reserve)
    rom = args.rom.read_bytes()
    start, table, names = table_of(rom)
    right = rom[start : start + len(table)] == table
    if args.check:
        print(f"NITROFS_NAMES: {names} names, {'right' if right else 'NOT right'}")
        return 0 if right else 1
    if not right:
        with args.rom.open("r+b") as f:
            f.seek(start)
            f.write(table)
    print(f"NITROFS_NAMES: {names} names in {len(table) // SECTOR - 1} pages")
    return 0


if __name__ == "__main__":
    sys.exit(main())
