#!/usr/bin/env python3
"""No sum takes the address of a file name for its offset.

On the N64 the linker gives a name such as llNessMainMotionAttackS4ReflectorFTSpecialColl the
offset itself as its address, so the game writes `file + (intptr_t)&llName`. Here such a name is a
variable that holds the offset, and the same sum points outside the RAM, at a place that depends
on where the file lies. Ness's bat sent no shot back and Koffing's smog had no size that way
(2026-12-24). lbRelocGetFileData() looks the offset up; a sum needs the name as a macro
(battleship_ness.c, PSI Magnet).
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CAST = r'\(\s*(?:intptr_t|uintptr_t)\s*\)\s*'
SUM = re.compile(rf'[+-]\s*{CAST}&\s*(ll\w+)|{CAST}&\s*(ll\w+)\s*[+-]')
TABLE = re.compile(rf'[+-]\s*{CAST}\w+(?:->|\.)o_attributes')
INCLUDE = re.compile(r'^#include "((?:\.\./)+decomp/[^"]+\.c)"', re.M)
LATER = {'llFoxMainMotionLwReflectorFTSpecialColl'}    # ndsFoxReflectorPatchSpecialColl puts it right


def text(path):
    source = path.read_text(encoding='utf-8', errors='replace')
    return re.sub(r'/\*.*?\*/|//[^\n]*', lambda m: re.sub(r'[^\n]', ' ', m[0]), source, flags=re.S)


def variables(sources):
    names = set(re.findall(r'^\s*X\(\w+,\s*(ll\w+),', (ROOT / 'include/reloc_data.h').read_text(encoding='utf-8'), re.M))
    for source in sources.values():
        names |= set(re.findall(r'\buintptr_t\s+(ll\w+)\s*(?:=|;)', source))
    return names


def wrong_sums():
    sources = {path: text(path) for path in sorted((ROOT / 'src').rglob('*.c'))}
    names, wrong, seen = variables(sources), set(), 0
    for path, source in sources.items():
        parts = [(path.name, len(source), source)]
        for include in INCLUDE.finditer(source):
            taken = (path.parent / include[1]).resolve()
            parts.append((taken.name, include.start(), text(taken)))
        for name, place, part in parts:
            macros = {line[2] for line in re.finditer(r'^#\s*(define|undef)\s+(ll\w+)', source[:place], re.M)
                      if line[1] == 'define'} if part is not source else set()
            for ended in re.finditer(r'^#\s*undef\s+(ll\w+)', source[:place], re.M):
                if not re.search(rf'^#\s*define\s+{ended[1]}\b', source[ended.end():place], re.M):
                    macros.discard(ended[1])
            for found in SUM.finditer(part):
                offset = found[1] or found[2]
                if offset in names:
                    seen += 1
                    if offset not in macros | LATER:
                        wrong.add(f'{path.name}: {name}: {offset}')
            wrong |= {f'{path.name}: {name}: {found[0]}' for found in TABLE.finditer(part)}
    return wrong, seen


class FileOffsetTest(unittest.TestCase):
    def test_no_sum_takes_an_address_for_an_offset(self):
        wrong, seen = wrong_sums()
        self.assertEqual(wrong, set())
        self.assertGreaterEqual(seen, 5)        # the bat, the magnet, Fox, the stick, the spark


if __name__ == '__main__':
    unittest.main()
