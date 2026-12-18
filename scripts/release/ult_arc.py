#!/usr/bin/env python3
"""Read files by path from Super Smash Bros. Ultimate's 1.0.0 data.arc.

    ult_arc.py ARC get PATH OUT          one file (decompressed)
    ult_arc.py ARC extract LIST OUTDIR   every path in LIST (one a line; a
                                         "<sha256>  <path>" line is checked)

Version B (docs/RELEASE/RELEASE_STATUS.md) rebuilds Ike's and Palutena's
clips and sounds from the user's own dump. The stored clips were converted
from the 1.0.0 data.arc (every copy of the game has it: the cartridge's or
the eShop base title's RomFS), so this reads that version only; an updated
archive (its file table compressed) is refused.

1.0.0 layout (the "v1" layout: ArcCross by Ploaj): a 0x38-byte header of
u64 magic 0xABCDEF9876543210 and section offsets, then at fs_offset an
uncompressed file system table. Each of its 40-byte file records holds
CRC-32 + length pairs, so a file is found by hashing its known path: no
name dictionary is needed. A record's data is a sub-file (offset, sizes,
flags) inside its directory's data block, zstd-compressed when its flags
say so; a record can redirect to another, and region-specific records name
a region table entry (region 0 is used, as the game's default).
"""
from __future__ import annotations

import hashlib
import struct
import sys
import zlib
from pathlib import Path

MAGIC = 0xABCDEF9876543210
ZSTD_MAGIC = b"\x28\xb5\x2f\xfd"


class ArcError(SystemExit):
    pass


def crc(text: str) -> int:
    return zlib.crc32(text.lower().encode("utf-8")) & 0xFFFFFFFF


class Arc:
    def __init__(self, path: Path):
        import zstandard  # pinned in scripts/release/requirements-b.txt

        self.path = Path(path)
        self.f = open(self.path, "rb")
        magic, _stream, self.file_off, _shared, fs_off, _search, _ = struct.unpack("<7Q", self.f.read(0x38))
        if magic != MAGIC:
            raise ArcError(f"{path}: not a data.arc (magic {magic:#x})")
        self.f.seek(fs_off)
        size = struct.unpack("<I", self.f.read(4))[0]
        if size == 0x10:
            raise ArcError(f"{path}: this data.arc has a compressed file table, so it is an updated "
                           "archive; Version B needs the 1.0.0 one (the game's base title, no update)")
        self.f.seek(fs_off)
        t = self.t = self.f.read(size)
        (_fsize, folders, files1, _names, subs1, _last, hash_folders, infos, files2, subs2,
         _u1, _u2, _a, _u11, _u12, _movies, part1, part2, music) = struct.unpack_from("<10I2IBBH4I", t, 0)
        self.subs1, self.subs2 = subs1, subs2
        p = 0x68 + 8 * part1 + 12 * part1 + 4 * part2 + 16 * music + 0xC * 0xE
        self.o_dirlist = p
        p += 52 * folders
        self.o_diroffset = p
        p += 28 * (files1 + files2)
        p += 8 * hash_folders
        self.o_fileinfo = p
        p += 40 * infos
        self.o_subfiles = p
        self.zstd = zstandard.ZstdDecompressor()
        # Shared data blocks: the directory-offset rows past the first
        # files1, each owning [start, start + count) of the second sub-file
        # table (which follows the first subs1 entries).
        self.shared_rows = sorted(
            (struct.unpack_from("<QIIII", t, self.o_diroffset + k * 28)[3],
             struct.unpack_from("<QIIII", t, self.o_diroffset + k * 28)[4], k)
            for k in range(files1, files1 + files2))
        self.index: dict[tuple[int, int], int] = {}
        for i in range(infos):
            path_crc, dir_index = struct.unpack_from("<2I", t, self.o_fileinfo + i * 40)
            self.index.setdefault((path_crc, dir_index & 0xFF), i)

    def _record(self, i: int) -> tuple:
        return struct.unpack_from("<10I", self.t, self.o_fileinfo + i * 40)

    def _bytes(self, i: int, depth: int = 0, region: int = 0) -> bytes:
        (_path, dir_index, _ext, table_flag, _parent, _u5, _name, _u6, sub_index,
         flags) = self._record(i)
        sub_off, comp, decomp, sflags = struct.unpack_from("<4I", self.t, self.o_subfiles + sub_index * 16)
        folder = struct.unpack_from("<I", self.t, self.o_dirlist + (dir_index >> 8) * 52 + 4)[0] >> 8
        if flags & 0x00300000 == 0x00300000:  # redirect
            if depth > 8:
                raise ArcError(f"record {i}: redirect loop")
            return self._bytes(sflags & 0xFFFFFF, depth + 1, region)
        if table_flag >> 8:  # regional: the region's own sub-file and data block
            sub_off, comp, decomp, sflags = struct.unpack_from(
                "<4I", self.t, self.o_subfiles + ((table_flag >> 8) + region) * 16)
            folder += 1 + region
        shared = sflags & 0xFFFFFF
        if sflags & 0x08000000 and sub_off == 0 and shared < self.subs2:
            # A shared file (one copy for every costume folder, e.g. a
            # fighter's model.nusktb): the stub names entry `shared` of the
            # second sub-file table, whose data block is the shared row that
            # owns that entry.
            sub_off, comp, decomp, sflags = struct.unpack_from(
                "<4I", self.t, self.o_subfiles + (self.subs1 + shared) * 16)
            folder = next((k for start, count, k in self.shared_rows if start <= shared < start + count), None)
            if folder is None:
                raise ArcError(f"record {i}: shared entry {shared:#x} has no data block")
        base = struct.unpack_from("<Q", self.t, self.o_diroffset + folder * 28)[0]
        self.f.seek(self.file_off + base + (sub_off << 2))
        raw = self.f.read(comp)
        if decomp and decomp != comp and sflags & 3:
            raw = self.zstd.decompress(raw, max_output_size=decomp)
            if len(raw) != decomp:
                raise ArcError(f"record {i}: zstd gave {len(raw)} of {decomp} bytes")
        if raw[:4] == ZSTD_MAGIC:  # a file the game itself stores compressed
            raw = self.zstd.decompress(raw, max_output_size=1 << 30)
        return raw

    def read(self, path: str, region: int = 0) -> bytes:
        """A file's bytes; `region` picks a regional file's variant (the
        archive's 14 regions; 1 is US English)."""
        key = (crc(path), len(path.encode("utf-8")) & 0xFF)
        if key not in self.index:
            raise ArcError(f"{path}: not in {self.path.name}")
        return self._bytes(self.index[key], region=region)

    def is_regional(self, path: str) -> bool:
        key = (crc(path), len(path.encode("utf-8")) & 0xFF)
        return bool(self._record(self.index[key])[3] >> 8)


def extract(arc: Arc, listing: Path, out: Path) -> int:
    bad = 0
    count = 0
    for line in listing.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        want, _, rel = line.partition("  ") if "  " in line else ("", "", line)
        data = arc.read(rel)
        if want and hashlib.sha256(data).hexdigest() != want:
            print(f"differs from the recorded SHA-256: {rel}")
            bad += 1
            continue
        dst = out / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(data)
        count += 1
    print(f"extracted {count} file(s) to {out}" + (f"; {bad} did not match" if bad else ""))
    return 1 if bad else 0


def main(argv: list[str]) -> int:
    if len(argv) != 4 or argv[1] not in ("get", "extract"):
        print(__doc__, file=sys.stderr)
        return 2
    arc = Arc(Path(argv[0]))
    if argv[1] == "get":
        Path(argv[3]).write_bytes(arc.read(argv[2]))
        return 0
    return extract(arc, Path(argv[2]), Path(argv[3]))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
