#!/usr/bin/env python3
"""Whoever makes an entry of the motion cache sets every field of it.

An entry's slot is used again and has what the last match left there. The loader of the
entrances' clips did not set `image_units`: in a first match, and so in every gate ROM, it
was zero; in a later one the clip seemed to begin below the cache's block, was not dropped
when the heap took its bytes back, and the fighter played what somebody else had written
there. He stood on the stage at once, without his entrance (2026-12-24).
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

CACHE = Path(__file__).resolve().parents[2] / 'src/port/reloc_backend_motion_cache.c'
MADE = re.compile(r'\bentry = &sNdsAnimCache\[sNdsAnimCacheCount\+\+\];')


def unset_fields(text):
    """(fields, [the ones it leaves, for every place that makes an entry])."""
    text = re.sub(r'/\*.*?\*/', '', text.replace('\r\n', '\n'), flags=re.S)
    struct = re.search(r'typedef struct NDSAnimCacheEntry \{(.*?)\n\}', text, re.S).group(1)
    fields = re.findall(r'(\w+)(?: : \d+)?;', struct)
    left = []
    for made in MADE.finditer(text):
        rest = text[made.end():text.index('\n}\n', made.end())]
        left.append([name for name in fields if not re.search(
            rf'entry->{name} =|memset\(&entry->{name}\b', rest)])
    return fields, left


class ClipEntriesTest(unittest.TestCase):
    def test_every_field_is_set_wherever_an_entry_is_made(self):
        fields, left = unset_fields(CACHE.read_text(encoding='utf-8'))
        self.assertIn('image_units', fields)
        self.assertGreaterEqual(len(left), 3)
        self.assertEqual(left, [[]] * len(left))

    def test_the_search_finds_the_one_that_was(self):
        text = CACHE.read_text(encoding='utf-8')
        at = text.rindex('entry->image_units = 0u;')
        _, left = unset_fields(text[:at] + text[at + len('entry->image_units = 0u;'):])
        self.assertEqual(left[-1], ['image_units'])


if __name__ == '__main__':
    unittest.main()
