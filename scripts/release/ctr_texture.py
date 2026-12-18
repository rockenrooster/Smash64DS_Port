#!/usr/bin/env python3
"""Decode Nintendo 3DS (PICA200) textures to RGBA (Version B's Palutena,
docs/RELEASE/RELEASE_STATUS.md).

Formats: 0 RGBA8, 1 RGB8, 2 RGBA5551, 3 RGB565, 4 RGBA4, 5 LA8, 7 L8, 8 A8,
9 LA4, 10 L4, 11 A4, 12 ETC1, 13 ETC1A4. The PICA stores textures in 8x8
tiles (texels Morton-ordered inside a tile; ETC1 as four 4x4 blocks, each
block's 64 bits little-endian). `decode` returns the rows in the order the
PICA stores them (the image's bottom row first), the orientation the kit
PNGs the P6 tools were written against use (they match texel for texel);
top_down=True flips them.
Integer arithmetic only, so every machine decodes the same texels.
"""
from __future__ import annotations

import numpy as np

ETC1_MODIFIERS = (
    (2, 8), (5, 17), (9, 29), (13, 42), (18, 60), (24, 80), (33, 106), (47, 183),
)
# Morton order of the 64 texels of an 8x8 tile: index -> (x, y).
MORTON = [(((i >> 0) & 1) | ((i >> 1) & 2) | ((i >> 2) & 4),
           ((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4)) for i in range(64)]


def _etc1_block(block: int) -> np.ndarray:
    """One 4x4 ETC1 block (the 64-bit word) -> 4x4x3 uint8, [y][x]."""
    hi = block >> 32
    lo = block & 0xFFFFFFFF
    diff = (hi >> 1) & 1
    flip = hi & 1
    t1 = (hi >> 5) & 7
    t2 = (hi >> 2) & 7
    if diff:
        def channel(shift: int) -> tuple[int, int]:
            base = (hi >> (shift + 3)) & 0x1F
            delta = (hi >> shift) & 7
            if delta >= 4:
                delta -= 8
            other = base + delta
            return (base << 3) | (base >> 2), (other << 3) | ((other >> 2) & 7)
        r1, r2 = channel(24)
        g1, g2 = channel(16)
        b1, b2 = channel(8)
    else:
        def channel4(shift: int) -> tuple[int, int]:
            a = (hi >> (shift + 4)) & 0xF
            b = (hi >> shift) & 0xF
            return a * 17, b * 17
        r1, r2 = channel4(24)
        g1, g2 = channel4(16)
        b1, b2 = channel4(8)
    out = np.zeros((4, 4, 3), dtype=np.uint8)
    for x in range(4):
        for y in range(4):
            i = x * 4 + y
            msb = (lo >> (i + 16)) & 1
            lsb = (lo >> i) & 1
            second = (y >= 2) if flip else (x >= 2)
            r, g, b = (r2, g2, b2) if second else (r1, g1, b1)
            mods = ETC1_MODIFIERS[t2 if second else t1]
            m = mods[lsb]
            if msb:
                m = -m
            out[y, x] = (min(255, max(0, r + m)), min(255, max(0, g + m)), min(255, max(0, b + m)))
    return out


def _tiles(width: int, height: int):
    for ty in range(0, height, 8):
        for tx in range(0, width, 8):
            yield tx, ty


def decode(data: bytes, width: int, height: int, fmt: int, top_down: bool = False) -> np.ndarray:
    """RGBA uint8 [height][width][4], in storage order unless top_down."""
    img = np.zeros((height, width, 4), dtype=np.uint8)
    if fmt in (12, 13):
        at = 0
        for tx, ty in _tiles(width, height):
            for by in (0, 4):
                for bx in (0, 4):
                    alpha = None
                    if fmt == 13:
                        alpha = int.from_bytes(data[at:at + 8], "little")
                        at += 8
                    block = int.from_bytes(data[at:at + 8], "little")
                    at += 8
                    rgb = _etc1_block(block)
                    y0, x0 = ty + by, tx + bx
                    img[y0:y0 + 4, x0:x0 + 4, :3] = rgb
                    if alpha is None:
                        img[y0:y0 + 4, x0:x0 + 4, 3] = 255
                    else:
                        for x in range(4):
                            for y in range(4):
                                a = (alpha >> ((x * 4 + y) * 4)) & 0xF
                                img[y0 + y, x0 + x, 3] = a * 17
        return img[::-1].copy() if top_down else img
    bpp = {0: 4, 1: 3, 2: 2, 3: 2, 4: 2, 5: 2, 7: 1, 8: 1, 9: 1, 10: 0.5, 11: 0.5}[fmt]
    at = 0.0
    for tx, ty in _tiles(width, height):
        for i in range(64):
            x, y = MORTON[i]
            px = tx + x
            py = ty + y
            o = int(at)
            if fmt == 0:
                a, b, g, r = data[o:o + 4]
            elif fmt == 1:
                b, g, r = data[o:o + 3]
                a = 255
            elif fmt in (2, 3, 4):
                v = data[o] | (data[o + 1] << 8)
                if fmt == 2:
                    r, g, b, a = ((v >> 11) & 31) * 255 // 31, ((v >> 6) & 31) * 255 // 31, ((v >> 1) & 31) * 255 // 31, 255 * (v & 1)
                elif fmt == 3:
                    r, g, b, a = ((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31, 255
                else:
                    r, g, b, a = ((v >> 12) & 15) * 17, ((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17
            elif fmt == 5:
                a, l = data[o], data[o + 1]
                r = g = b = l
            elif fmt == 7:
                r = g = b = data[o]
                a = 255
            elif fmt == 8:
                r = g = b = 255
                a = data[o]
            elif fmt == 9:
                v = data[o]
                r = g = b = (v >> 4) * 17
                a = (v & 15) * 17
            elif fmt == 10:
                v = (data[o] >> (4 if i & 1 else 0)) & 15
                r = g = b = v * 17
                a = 255
            else:
                v = (data[o] >> (4 if i & 1 else 0)) & 15
                r = g = b = 255
                a = v * 17
            img[py, px] = (r, g, b, a)
            at += bpp
    return img[::-1].copy() if top_down else img
