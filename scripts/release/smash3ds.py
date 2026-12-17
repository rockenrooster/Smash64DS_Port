#!/usr/bin/env python3
"""Read files by path from Super Smash Bros. for Nintendo 3DS (a decrypted
cartridge image), for Version B's Palutena (docs/RELEASE/RELEASE_STATUS.md).

    smash3ds.py IMAGE list [PREFIX]   paths with their sizes
    smash3ds.py IMAGE get PATH OUT    one file, decompressed

The game keeps its files in the RomFS's `dt` archive, indexed by `ls` and
described by a resource table (worked out 2026-12-17 from the owner's
Rev 7 USA cartridge):

- `ls`: u32 magic/version ("of", 1), u32 count, then (u32 key, u32 dt
  offset, u32 size) per chunk. A chunk's key is
  zlib.crc32("data/" + <folder path> + "packed", 0xFFFFFFFF).
- the resource table ("RF", one per language; the last `ls` chunks): a
  0x80-byte header (u32 at 0x28: entry count), then a zlib body: 24-byte
  entries (offset, name, compressed size, size, timestamp, flags), the
  name section at body offset 0x134884 and, at its end, the extension
  offsets. Flags: low byte = depth, 0x200 folder, 0x400 the folder starts a
  packed chunk (its files' offsets are inside that chunk), 0x800 inside a
  chunk. Name field: low 20 bits = offset in the name section, bit 23 = the
  name starts with a back-reference (2 bytes: length - 4 in the low 6 bits
  of the first, distance = (first >> 6) << 8 | second, copied from that
  many bytes earlier), top byte = extension index (1-based).
- A file's bytes are zlib-compressed when its compressed size differs from
  its size.

Section offsets inside the resource table are found from its own header,
not assumed; anything unexpected stops with an error instead of guessing.
"""
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import ctr_romfs  # noqa: E402


class Smash3DSError(SystemExit):
    pass


def chunk_key(folder: str) -> int:
    return zlib.crc32(("data/" + folder + "packed").encode("ascii"), 0xFFFFFFFF) & 0xFFFFFFFF


class Smash3DS:
    def __init__(self, image: Path):
        self.fs = ctr_romfs.Romfs(Path(image))
        if self.fs.program_id != "00040000000edf00":
            raise Smash3DSError(f"{image}: program {self.fs.program_id}, not Super Smash Bros. for Nintendo 3DS (USA)")
        ls = self.fs.read("ls")
        if ls[:2] != b"of":
            raise Smash3DSError("ls: unknown format")
        count = struct.unpack_from("<I", ls, 4)[0]
        self.chunks = {}
        for i in range(count):
            key, off, size = struct.unpack_from("<3I", ls, 8 + i * 12)
            self.chunks[key] = (off, size)
        self.dt = self.fs.data + self.fs.files["dt"][0]
        self.files: dict[str, tuple[int, int, int, int]] = {}
        self._load_resource([struct.unpack_from("<3I", ls, 8 + i * 12) for i in range(count)])

    def _raw(self, off: int, size: int) -> bytes:
        self.fs.f.seek(self.dt + off)
        return self.fs.f.read(size)

    def _load_resource(self, entries) -> None:
        # The first resource table (an "RF" chunk): every language's lists the
        # same fighter files; language-specific files are not used here.
        for _key, off, size in reversed(entries):
            head = self._raw(off, 0x80)
            if head[:2] == b"RF":
                raw = self._raw(off, size)
                break
        else:
            raise Smash3DSError("no resource table in dt")
        (_magic, hsize, _z, data_off, entries_size, _ts, _comp, total, names_off, names_size,
         count) = struct.unpack_from("<11I", raw, 0)
        body = zlib.decompress(raw[hsize:])
        if len(body) != total:
            raise Smash3DSError("resource table: unexpected size")
        # The name section (header offsets count from the table's start): a
        # u32, then the names the entries' offsets count from; its last words
        # are the extension list (offsets of ".ext" names), found backwards.
        start = names_off - hsize
        end = start + names_size
        names = body[start + 4:end]
        exts_rev = []
        at = len(names) - 4
        while at >= 0:
            v = struct.unpack_from("<I", names, at)[0]
            if v >= len(names) or names[v:v + 1] != b"." or 0 in names[v:v + 1]:
                break
            exts_rev.append(names[v:names.index(b"\0", v)].decode("ascii"))
            at -= 4
        exts = exts_rev[::-1]
        if len(exts) < 10 or exts[0] != ".bin":
            raise Smash3DSError("resource table: unexpected layout (no extension list)")

        def lit(p: int) -> bytes:
            return names[p:names.index(b"\0", p)]

        def name(nm: int) -> str:
            p = nm & 0xFFFFF
            if nm & 0x800000:
                b0, b1 = names[p], names[p + 1]
                src = p - (((b0 >> 6) << 8) | b1)
                return (names[src:src + (b0 & 0x3F) + 4] + lit(p + 2)).decode("latin-1")
            return lit(p).decode("latin-1")

        stack: list[str] = []
        chunk = None
        for i in range(count):
            off, nm, comp, size, _ts, flags = struct.unpack_from("<6I", body, i * 24)
            depth = flags & 0xFF
            n = name(nm)
            if n.endswith("/"):
                stack = stack[:max(depth - 1, 0)] + [n]
                if flags & 0x400:
                    chunk = self.chunks.get(chunk_key("".join(stack)), (None, 0))[0]
                continue
            ext = exts[(nm >> 24) - 1] if nm >> 24 else ""
            if chunk is not None:
                self.files["".join(stack[:depth - 1]) + n + ext] = (chunk, off, comp, size)

    def read(self, path: str) -> bytes:
        if path not in self.files:
            raise Smash3DSError(f"{path}: not in the game's files")
        chunk, off, comp, size = self.files[path]
        raw = self._raw(chunk + off, comp)
        data = zlib.decompress(raw) if comp != size else raw
        if len(data) != size:
            raise Smash3DSError(f"{path}: {len(data)} bytes, expected {size}")
        return data


def main(argv: list[str]) -> int:
    if len(argv) < 2 or argv[1] not in ("list", "get"):
        print(__doc__, file=sys.stderr)
        return 2
    game = Smash3DS(Path(argv[0]))
    if argv[1] == "list":
        prefix = argv[2] if len(argv) > 2 else ""
        for p, (_c, _o, _z, size) in sorted(game.files.items()):
            if p.startswith(prefix):
                print(f"{size:10d}  {p}")
        return 0
    Path(argv[3]).write_bytes(game.read(argv[2]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
