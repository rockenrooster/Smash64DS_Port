#!/usr/bin/env python3
"""The sums (nds_word_sum.py) of the ROM's files that no generator of ours writes,
so that the game knows a file the SD card did not give as it was built.

    reloc/**    the N64 game's files and the added fighters', as they were extracted:
                over the payload's big-endian words, at byte 60 of their 64-byte
                header, whose last 44 bytes nobody uses (ndsRelocTurnFile,
                src/port/reloc_backend_resolve.c)
    p4/*.tab    the added fighters' tables, straight from the compiler: over the
                words behind their header, in its last word (NDSP4TablesHeader)

The ROM recipe (mk/rules_arm7.mk) runs this on the finished ROM. A file that is not
what this expects is an error; a sum of 0 stands for none.

    nds_file_sums.py ROM            write them
    nds_file_sums.py ROM --check    exit 1 when one is not right
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

from nds_nitrofs_names import rom_files
from nds_word_sum import word_sum, words

O2R_HEADER = 64
O2R_MAGIC = b"OLER"             # at byte 4 (nds_reloc_assets.c NDS_O2R_MAGIC)
O2R_SUM = 60
TABLES = struct.Struct("<11I")  # nds_p4.h NDSP4TablesHeader
TABLES_MAGIC = 0x31543450       # "P4T1"
TABLES_VERSION = 2
TABLES_SUM = TABLES.size - 4


def o2r_sum(path: str, data: bytes) -> tuple[int, int]:
    """(place in the file, sum) of an extracted file."""
    if len(data) < O2R_HEADER + 16 or data[4:8] != O2R_MAGIC:
        raise SystemExit(f"nds_file_sums: {path} is not an extracted file")
    if any(data[20:O2R_SUM]):
        raise SystemExit(f"nds_file_sums: {path} uses its header's last bytes")
    at = O2R_HEADER + 12 + 2 * struct.unpack_from("<I", data, O2R_HEADER + 8)[0]
    size = struct.unpack_from("<I", data, at)[0]
    if at + 4 + size > len(data):
        raise SystemExit(f"nds_file_sums: {path} is shorter than its payload")
    return O2R_SUM, word_sum(words(data[at + 4 : at + 4 + size // 4 * 4], big=True))


def tables_sum(path: str, data: bytes) -> tuple[int, int]:
    """(place in the file, sum) of a fighter's tables."""
    head = TABLES.unpack_from(data)
    if head[:3] != (TABLES_MAGIC, TABLES_VERSION, len(data)) or len(data) % 4:
        raise SystemExit(f"nds_file_sums: {path} is not a fighter's tables")
    return TABLES_SUM, word_sum(words(data[TABLES.size :]))


def sums(rom: bytes) -> dict[str, tuple[int, int]]:
    """Every such file's (place in the ROM, sum)."""
    files = rom_files(rom)[0]
    fat = struct.unpack_from("<I", rom, 0x48)[0]
    out = {}
    for path, file_id in sorted(files.items()):
        if path.startswith("reloc/"):
            of = o2r_sum
        elif path.startswith("p4/") and path.endswith(".tab"):
            of = tables_sum
        else:
            continue
        start, end = struct.unpack_from("<II", rom, fat + 8 * file_id)
        at, value = of(path, rom[start:end])
        out[path] = (start + at, value)
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("rom", type=Path)
    ap.add_argument("--check", action="store_true", help="exit 1 when a sum in the ROM is not right")
    args = ap.parse_args()
    rom = args.rom.read_bytes()
    rows = sums(rom)
    wrong = {p: r for p, r in rows.items() if struct.unpack_from("<I", rom, r[0])[0] != r[1]}
    if args.check:
        print(f"FILE_SUMS: {len(rows)} files, {len(wrong)} wrong {' '.join(sorted(wrong)[:8])}")
        return 1 if wrong else 0
    with args.rom.open("r+b") as f:
        for at, value in wrong.values():
            f.seek(at)
            f.write(struct.pack("<I", value))
    print(f"FILE_SUMS: {len(rows)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
