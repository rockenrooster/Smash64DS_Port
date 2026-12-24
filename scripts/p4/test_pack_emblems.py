#!/usr/bin/env python3
"""Every added fighter's stock icon and emblem is in his battle pack, as far as it is read.

Smash Remix packs some emblem Sprites at the very end of a file without their last word: 64 of
68 bytes. ndsRelocNormalizeSpriteDesc asks a pack for what it reads, 64. Until 2026-12-24 it
asked for the whole struct, took the Sprite for one that the pack leaves out, and Wolf, Sonic,
Peach, Ganondorf, Crash, Snake, Mr. Game & Watch and Mad Piano had no emblem behind their damage.
"""
import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
READ = 64                   # offsetof(Sprite, frac_s)


def packs():
    """The newest build's packs and tables: (name, pack, table), or none."""
    builds = sorted(ROOT.glob('builds/*/p4/wolf/battle.fpc'), key=lambda p: p.stat().st_mtime)
    if not builds:
        return []
    found = []
    for pack in sorted(builds[-1].parents[1].glob('*/battle.fpc')):
        for source in pack.parent.glob('*'):
            if source.suffix in ('.c', '.h', '.inc') and 'Sprites[] = {' in source.read_text(encoding='utf-8', errors='replace'):
                found.append((pack.parent.name, pack, source))
                break
    return found


def kept(pack, asset, offset):
    """The bytes the pack keeps from `offset` of the file `asset` on."""
    head = struct.unpack_from('<16I', pack, 0)
    sections = [struct.unpack_from('<8I', pack, 64 + 32 * i) for i in range(head[4])]
    spans = 64 + 32 * head[4] + head[8] + 8 * head[5]       # header, sections, data, fixups, spans
    for section in sections:
        if section[0] == asset:
            for i in range(section[4], section[4] + section[5]):
                begin, _, size = struct.unpack_from('<3I', pack, spans + 12 * i)
                if begin <= offset < begin + size:
                    return begin + size - offset
    return 0


class PackEmblemTest(unittest.TestCase):
    def test_the_check_asks_for_what_is_read(self):
        text = (ROOT / 'src/port/reloc_backend_normalize.c').read_text(encoding='utf-8')
        body = text[text.index('static s32 ndsRelocNormalizeSpriteDesc('):]
        body = body[:body.index('\n}\n')]
        self.assertNotIn('sizeof(Sprite)', body)
        self.assertEqual(body.count('offsetof(Sprite, frac_s)'), 2)

    @unittest.skipUnless(packs(), 'needs a built ROM')
    def test_every_emblem_is_in_its_pack(self):
        cut = []
        for name, pack, source in packs():
            table = re.search(r'Sprites\[\] = \{(.*?)\n\};', source.read_text(encoding='utf-8', errors='replace'), re.S)[1]
            rows = re.findall(r'\{ (0x[0-9a-f]+), \d+, (0x[0-9a-f]+), (\d+), (\d+),', table)
            self.assertGreaterEqual(len(rows), 2, name)
            data = pack.read_bytes()
            for asset, offset, _, _ in rows[:2]:        # the stock icon, the emblem
                have = kept(data, int(asset, 16), int(offset, 16))
                self.assertGreaterEqual(have, READ, f'{name} {offset}')
                if have < 68:
                    cut.append(name)
        self.assertGreaterEqual(len(set(cut)), 6, 'the cut ones are what this test is about')


if __name__ == '__main__':
    unittest.main()
