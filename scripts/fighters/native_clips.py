#!/usr/bin/env python3
"""A fighter's event32 clips with their commands in the DS's bit order.

An event32 script is a stream of command words, each with its values behind it.
The N64 has a command's fields from the top bit down, the DS's compiler from the
bottom bit up, so every command word is repacked before a script is played
(src/import/battleship_sys_objanim.c, ndsAObjEvent32NormalizeScript): it walks
the script, checks it, and keeps a ledger of the words it changed. For an
entrance's clip that is 700 to 1,300 commands in the tick that starts it.

This does the same walk on the file: from the joint table at its start, through
every script, following jumps, and the header word of every curve a script names
(ndsRelocSYInterpDescHeaderNative). Everything else keeps its bytes: values,
pointers, the pointers' chain. The file's id gets its top bit, by which the
loader knows it (NDS_RELOC_ASSET_EVENT32_NATIVE).

A stream the walk does not understand is an error, never a file half done.
"""

from __future__ import annotations

import argparse
import pathlib
import struct

HEADER = 0x40                       # the O2R container's
DATA = HEADER + 16                  # file id, chain heads, extern count, size
NATIVE = 0x80000000
END, JUMP, WAIT, CMD12, INTERP, SET_ANIM, SET_FLAGS, CMD16, CMD17 = 0, 1, 2, 12, 13, 14, 15, 16, 17
VALUE = {3, 4, 7, 8, 9, 10, 11, CMD17}      # one value a flag
VALUE_RATE = {5, 6}                         # a value and a rate a flag


class ClipError(ValueError):
    pass


def native_word(word: int) -> int:
    return (word >> 25 & 0x7F) | (word >> 15 & 0x3FF) << 7 | (word & 0x7FFF) << 17


def interp_header(word: int) -> int:
    return word >> 24 | (word >> 16 & 0xFF) << 8 | (word & 0xFF) << 16 | (word >> 8 & 0xFF) << 24


class Clip:
    def __init__(self, blob: bytes):
        if blob[4:8] != b"OLER":
            raise ClipError("not an O2R resource")
        self.head = blob[:DATA]
        self.file_id, self.intern, self.extern, externs, size = struct.unpack_from("<IHHII", blob, HEADER)
        body = DATA + 2 * externs
        if externs or self.extern != 0xFFFF or body + size > len(blob) or size % 4:
            raise ClipError("a clip has no pointers into other files")
        self.tail = blob[body + size:]
        self.words = list(struct.unpack_from(f">{size // 4}I", blob, body))
        self.pointers: dict[int, int] = {}
        slot, seen = self.intern, set()
        while slot != 0xFFFF:
            if slot in seen or slot >= len(self.words):
                raise ClipError(f"pointer chain broken at {slot:#x}")
            seen.add(slot)
            self.pointers[slot] = self.words[slot] & 0xFFFF
            slot = self.words[slot] >> 16
        self.commands: set[int] = set()
        self.curves: set[int] = set()

    def target(self, slot: int) -> int:
        if slot not in self.pointers:
            raise ClipError(f"word {slot:#x} is no pointer")
        return self.pointers[slot]

    def table(self) -> list[int]:
        """The scripts of the joint table: it ends where the first of them begins."""
        end, slot, scripts = len(self.words), 0, []
        while slot < end:
            if slot in self.pointers:
                scripts.append(self.pointers[slot])
                end = min(end, self.pointers[slot])
            elif self.words[slot] != 0:
                raise ClipError(f"joint table entry {slot} is neither empty nor a pointer")
            slot += 1
        if not scripts:
            raise ClipError("no script")
        return scripts

    def walk(self, at: int) -> None:
        while at not in self.commands:
            if at >= len(self.words) or at in self.pointers:
                raise ClipError(f"no command at {at:#x}")
            word = self.words[at]
            op, flags = word >> 25 & 0x7F, bin(word >> 15 & 0x3FF).count("1")
            if op in VALUE:
                values = flags
            elif op in VALUE_RATE:
                values = 2 * flags
            elif op in (JUMP, SET_ANIM, INTERP):
                values = 1
            elif op in (END, WAIT, CMD12, SET_FLAGS, CMD16):
                values = 0
            else:
                raise ClipError(f"opcode {op} at {at:#x}")
            if at + values >= len(self.words):
                raise ClipError(f"command at {at:#x} runs out of the file")
            self.commands.add(at)
            if op == INTERP:
                self.curves.add(self.target(at + 1))
            if op == END:
                return
            at = self.target(at + 1) if op in (JUMP, SET_ANIM) else at + 1 + values

    def native(self) -> bytes:
        for script in self.table():
            self.walk(script)
        if self.commands & self.curves or self.curves & set(self.pointers):
            raise ClipError("a curve lies on a command or a pointer")
        out = list(self.words)
        for at in self.commands:
            out[at] = native_word(out[at])
        for at in self.curves:
            out[at] = interp_header(out[at])
        head = bytearray(self.head)
        struct.pack_into("<I", head, HEADER, self.file_id | NATIVE)
        return bytes(head) + struct.pack(f">{len(out)}I", *out) + self.tail


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("source", type=pathlib.Path)
    ap.add_argument("output", type=pathlib.Path)
    args = ap.parse_args()
    try:
        data = Clip(args.source.read_bytes()).native()
    except ClipError as error:
        raise SystemExit(f"{args.source}: {error}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
