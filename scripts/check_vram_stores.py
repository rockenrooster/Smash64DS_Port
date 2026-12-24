#!/usr/bin/env python3
"""Functions that write video memory halfword by halfword call no memset or memcpy.

Video memory, OAM and the palettes ignore byte stores. A plain loop over u16 is
turned into a call of memset or memcpy by the compiler, and those write an odd
halfword at either end byte by byte: it is not written at all, and what lay there
before stays. GO, TIME UP and GAME SET had such pixels in them (2026-12-23); no
comparison of pictures had seen it, because the memory happened to be empty
before. A destination that is volatile keeps the loop a loop.

Reads the linked program (its relocations are kept in it, --emit-relocs) and runs
with every build before the ROM is packed (mk/rules_link.mk). A function named here
has to be in the program under its name when the one that calls it is.

    python scripts/check_vram_stores.py smash64ds.elf
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_frontend_overlay import SHT_REL, SHT_RELA, SHT_SYMTAB, STT_FUNC, CheckerError, Elf32  # noqa: E402

# The function, and one that calls it: without that a program need not have it.
WRITERS = {
    "ndsIFCommonUnpack": "ndsIFCommonNativeOamTakeStream",
    "ndsIFCommonNativeOamTakeStream": None,
    "ndsLowerScreenPlace": "ndsLowerScreenEnterScene",
    "ndsLowerScreenPlain": "ndsLowerScreenEnterScene",
}
BYTEWISE = ("memset", "memcpy", "memmove", "bzero", "__aeabi_memset", "__aeabi_memclr", "__aeabi_memcpy",
            "__aeabi_memmove")


def faults(data: bytes) -> list[str]:
    elf = Elf32(data)
    table = next((s for s in elf.sections if s.kind == SHT_SYMTAB), None)
    if table is None:
        raise CheckerError("no symbol table")
    symbols = elf.symbols(table)
    functions = {s.name: s for s in symbols if s.kind == STT_FUNC and s.section_index in elf.section_by_index}
    found = []
    ranges = []
    for name, caller in WRITERS.items():
        # A clone of the compiler's has a suffix (.isra.0, .constprop.1).
        mine = [s for n, s in functions.items() if n == name or n.startswith(name + ".")]
        if not mine and caller in functions:
            found.append(f"{name} is not in the program: inlined, or renamed? This check needs it by its name")
        ranges += [(s.section_index, s.value & ~1, (s.value & ~1) + s.size, name) for s in mine]
    for section in elf.sections:
        if section.kind not in (SHT_REL, SHT_RELA):
            continue
        here = [r for r in ranges if r[0] == section.info]
        if not here:
            continue
        for relocation in elf.relocations(section):
            for _, start, end, name in here:
                if start <= relocation.offset < end:
                    target = symbols[relocation.symbol_index].name
                    if target.lstrip("_").startswith(tuple(b.lstrip("_") for b in BYTEWISE)):
                        found.append(f"{name} calls {target} at {relocation.offset:#x}: video memory ignores its byte "
                                     "stores (make the destination volatile)")
    return found


def main() -> int:
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    try:
        found = faults(Path(sys.argv[1]).read_bytes())
    except (CheckerError, OSError) as error:
        print(f"VRAM_STORES: {error}", file=sys.stderr)
        return 2
    for line in found:
        print(f"VRAM_STORES: {line}", file=sys.stderr)
    if not found:
        print(f"VRAM_STORES_PASS: {Path(sys.argv[1]).name}")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
