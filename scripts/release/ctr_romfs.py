#!/usr/bin/env python3
"""Read files from a decrypted Nintendo 3DS cartridge image (.cci/.3ds).

    ctr_romfs.py IMAGE list [PREFIX]     RomFS paths (with sizes)
    ctr_romfs.py IMAGE get PATH OUT      one RomFS file

Version B's Palutena comes from the user's Super Smash Bros. for Nintendo 3DS
(docs/RELEASE/RELEASE_STATUS.md). The image must be decrypted (GodMode9 makes
such dumps; Azahar plays them): this reads the plain container formats and
never handles a key. Layout: an NCSD header (magic at 0x100, partition table
at 0x120 in 0x200-byte units); partition 0 is the game's NCCH (magic at
0x100, flags at 0x188, flag 7 bit 2 = no encryption, RomFS offset and size at
0x1B0); its RomFS is an IVFC tree whose level 3 holds the directory and file
metadata tables and the file data.
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

MEDIA = 0x200


class RomfsError(SystemExit):
    pass


class Romfs:
    def __init__(self, image: Path):
        self.f = open(image, "rb")
        head = self.f.read(0x200)
        if head[0x100:0x104] != b"NCSD":
            raise RomfsError(f"{image}: not a 3DS cartridge image (no NCSD header)")
        part0 = struct.unpack_from("<I", head, 0x120)[0] * MEDIA
        self.f.seek(part0)
        ncch = self.f.read(0x200)
        if ncch[0x100:0x104] != b"NCCH":
            raise RomfsError(f"{image}: partition 0 is not an NCCH")
        if not ncch[0x188 + 7] & 0x04:
            raise RomfsError(f"{image}: the game partition is encrypted; dump it decrypted (GodMode9) first")
        self.program_id = ncch[0x118:0x120][::-1].hex()
        romfs = part0 + struct.unpack_from("<I", ncch, 0x1B0)[0] * MEDIA
        self.f.seek(romfs)
        ivfc = self.f.read(0x60)
        if ivfc[:4] != b"IVFC":
            raise RomfsError(f"{image}: no IVFC header at the RomFS")
        master = struct.unpack_from("<I", ivfc, 0x08)[0]
        log2 = struct.unpack_from("<I", ivfc, 0x4C)[0]
        block = 1 << log2
        lv3 = romfs + ((0x60 + master + block - 1) // block) * block
        self.f.seek(lv3)
        h = struct.unpack("<10I", self.f.read(0x28))
        (_hlen, _dh, _dhs, dmeta, dmeta_size, _fh, _fhs, fmeta, fmeta_size, fdata) = h
        self.f.seek(lv3 + dmeta)
        self.dmeta = self.f.read(dmeta_size)
        self.f.seek(lv3 + fmeta)
        self.fmeta = self.f.read(fmeta_size)
        self.data = lv3 + fdata
        self.files: dict[str, tuple[int, int]] = {}
        self._walk(0, "")

    @staticmethod
    def _name(blob: bytes, at: int, length: int) -> str:
        return blob[at:at + length].decode("utf-16-le")

    def _walk(self, d: int, prefix: str) -> None:
        _parent, _sibling, child, file_ = struct.unpack_from("<4I", self.dmeta, d)
        while file_ != 0xFFFFFFFF:
            _fp, nxt, off, size, _hb, nlen = struct.unpack_from("<IIQQII", self.fmeta, file_)
            self.files[prefix + self._name(self.fmeta, file_ + 0x20, nlen)] = (off, size)
            file_ = nxt
        while child != 0xFFFFFFFF:
            _p, sib, _c, _f, _hb, nlen = struct.unpack_from("<6I", self.dmeta, child)
            self._walk(child, prefix + self._name(self.dmeta, child + 0x18, nlen) + "/")
            child = sib

    def read(self, path: str) -> bytes:
        if path not in self.files:
            raise RomfsError(f"{path}: not in the RomFS")
        off, size = self.files[path]
        self.f.seek(self.data + off)
        return self.f.read(size)


def main(argv: list[str]) -> int:
    if len(argv) < 2 or argv[1] not in ("list", "get"):
        print(__doc__, file=sys.stderr)
        return 2
    fs = Romfs(Path(argv[0]))
    if argv[1] == "list":
        prefix = argv[2] if len(argv) > 2 else ""
        for p, (_o, s) in sorted(fs.files.items()):
            if p.startswith(prefix):
                print(f"{s:10d}  {p}")
        return 0
    Path(argv[3]).write_bytes(fs.read(argv[2]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
