#!/usr/bin/env python3
"""No local array is handed to a DMA copy or to a texture upload.

DMA does not see the ARM9's own data memory (DTCM), and two of the stacks our code runs on
lie there: the main thread's and the hot stack of src/port/coroutine.c. libnds uploads
texels by DMA too. What is copied from such an array is whatever main memory has at that
address: the fighters' shadows were black specks on the owner's DS (2026-12-24), and right
in the gate ROMs, whose uploads go another way.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
COPY = re.compile(r'\b(?:dmaCopy|dmaCopyWords|dmaCopyHalfWords|dmaStartCopy16|dmaStartCopy32|'
                  r'glTexImage2D|ndsRendererHardwareFencedGlTexImage2D|ndsTexturePlace)\s*\(|'
                  r'\bDMA_SRC\(\d\)\s*=')
ARRAY = re.compile(r'^[ \t]+(?!static\b|extern\b|return\b)(?:const |volatile )*[A-Za-z_]\w*[ \t]+'
                   r'(\w+)[ \t]*\[', re.M)
BODY = re.compile(r'^\{\n(.*?)^\}', re.S | re.M)


def local_arrays_copied(text):
    """(line, array, the call) of every copy that names an array of its own function."""
    text = text.replace('\r\n', '\n')
    text = re.sub(r'/\*.*?\*/', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text, flags=re.S)
    for body in BODY.finditer(text):
        code = body.group(1)
        arrays = set(ARRAY.findall(code))
        for copy in COPY.finditer(code) if arrays else ():
            call = code[copy.start():code.index(';', copy.start())]
            for name in sorted(arrays & set(re.findall(r'\w+', call))):
                yield text.count('\n', 0, body.start(1) + copy.start()) + 1, name, call


class DmaSourceTest(unittest.TestCase):
    def test_no_local_array_is_copied_by_dma(self):
        found = []
        for folder in ('src/nds', 'src/port', 'src/import'):
            for path in sorted((ROOT / folder).rglob('*')):
                if path.suffix not in ('.c', '.inc') or 'arm7' in path.parts or \
                        '.generated.' in path.name:
                    continue
                text = path.read_text(encoding='utf-8', errors='replace')
                if COPY.search(text):
                    found += [f'{path.relative_to(ROOT).as_posix()}:{line}: {name}'
                              for line, name, _ in local_arrays_copied(text)]
        self.assertEqual(found, [])

    def test_the_search_finds_one(self):
        """The shadows' image as it was, and what it must leave alone."""
        head = 's32 ndsMake(const u32 *image)\n{\n'
        upload = ('    if (ndsRendererHardwareFencedGlTexImage2D(\n            GL_TEXTURE_2D, 0, '
                  'GL_RGB8_A5, 1, 1, 0, 0,\n            texels) == 0)\n    {\n        return 0;\n    }\n}\n')
        for array, count in (('    u8 texels[16u * 16u] __attribute__((aligned(4)));\n', 1),
                             ('    static u8 texels[16u * 16u];\n', 0),
                             ('    u8 *const texels = sScratch;\n', 0),
                             ('    /* u8 texels[16]; */\n', 0)):
            self.assertEqual(len(list(local_arrays_copied(head + array + upload))), count, array)


if __name__ == '__main__':
    unittest.main()
