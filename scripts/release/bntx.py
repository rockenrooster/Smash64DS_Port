#!/usr/bin/env python3
"""Nintendo Switch BNTX textures (the texture bank of an Ultimate .eff) as RGBA.

    bntx.py list FILE                       the bank's textures
    bntx.py png FILE --out DIR [NAME ...]   their first mip as PNG

FILE is any file holding a "BNTX" bank (the first one is read). Mip 0 only:
Tegra X1 block-linear layout (64-byte GOB rows, the stored block height),
then the format: BC1/BC3/BC4/BC5/BC7 (UNORM and SRGB alike: the stored
values, as a PNG export keeps them) and RGBA8, through the texture's
component selector (BC5 effect textures: R, R, R, G). Checked against a
rip of Palutena's effect bank: BC4, BC5 and BC7 texel for texel (78
textures); BC1 and BC3 sRGB within 1 (the rip's tool rounds otherwise).
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

import numpy as np

BC_BYTES = {0x1a: 8, 0x1b: 16, 0x1c: 16, 0x1d: 8, 0x1e: 16, 0x20: 16}


class BntxError(SystemExit):
    pass


class Texture:
    def __init__(self, name, fmt, width, height, block_height_log2, comp_sel, data):
        self.name, self.fmt, self.width, self.height = name, fmt, width, height
        self.block_height_log2, self.comp_sel, self.data = block_height_log2, comp_sel, data


def read_bank(blob: bytes) -> dict[str, Texture]:
    at = blob.find(b"BNTX")
    if at < 0:
        raise BntxError("no BNTX bank")
    b = blob[at:]
    if b[0x20:0x24] != b"NX  ":
        raise BntxError("BNTX: no NX section")
    count, info_ptrs = struct.unpack_from("<IQ", b, 0x24)

    def name_at(off):
        n = struct.unpack_from("<H", b, off)[0]
        return b[off + 2:off + 2 + n].decode("utf-8")
    out = {}
    for i in range(count):
        p = struct.unpack_from("<Q", b, info_ptrs + 8 * i)[0]
        if b[p:p + 4] != b"BRTI":
            raise BntxError(f"BNTX: texture {i} has no BRTI")
        fmt, _access, w, h, _depth, _arr, layout = struct.unpack_from("<IIiiiii", b, p + 0x1C)
        img_size = struct.unpack_from("<I", b, p + 0x50)[0]
        comp_sel = struct.unpack_from("<I", b, p + 0x58)[0]
        name_off, _parent, ptrs = struct.unpack_from("<QQQ", b, p + 0x60)
        mip0 = struct.unpack_from("<Q", b, ptrs)[0]
        out[name_at(name_off)] = Texture(name_at(name_off), fmt, w, h, layout & 7, comp_sel, b[mip0:mip0 + img_size])
    return out


def deswizzle(data: bytes, width_units: int, height_units: int, bpu: int, block_height_log2: int) -> bytes:
    """Tegra X1 block linear to linear rows (units: texels or 4x4 blocks)."""
    gob_h = 1 << block_height_log2
    width_gobs = -(-(width_units * bpu) // 64)
    out = bytearray(width_units * height_units * bpu)
    for y in range(height_units):
        for x in range(width_units):
            xb = x * bpu
            addr = ((y // (8 * gob_h)) * 512 * gob_h * width_gobs + (xb // 64) * 512 * gob_h
                    + ((y % (8 * gob_h)) // 8) * 512
                    + ((xb % 64) // 32) * 256 + ((y % 8) // 2) * 64 + ((xb % 32) // 16) * 32 + (y % 2) * 16 + (xb % 16))
            o = (y * width_units + x) * bpu
            out[o:o + bpu] = data[addr:addr + bpu]
    return bytes(out)


# -- BC decoders -----------------------------------------------------------------------
def _bc4_palette(a0: int, a1: int) -> list[int]:
    """Integer interpolation, rounded to nearest (as DirectXTex's u8 path)."""
    if a0 > a1:
        return [a0, a1] + [((7 - i) * a0 + i * a1 + 3) // 7 for i in range(1, 7)]
    return [a0, a1] + [((5 - i) * a0 + i * a1 + 2) // 5 for i in range(1, 5)] + [0, 255]


def bc4_block(blk: bytes) -> np.ndarray:
    a0, a1 = blk[0], blk[1]
    pal = _bc4_palette(a0, a1)
    bits = int.from_bytes(blk[2:8], "little")
    return np.array([pal[(bits >> (3 * i)) & 7] for i in range(16)], dtype=np.uint8).reshape(4, 4)


def _565(c: int) -> list[int]:
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)]


def bc1_block(blk: bytes, alpha: bool = True) -> np.ndarray:
    c0, c1 = struct.unpack_from("<HH", blk, 0)
    p0, p1 = _565(c0), _565(c1)
    if c0 > c1 or not alpha:
        pal = [p0 + [255], p1 + [255], [(2 * a + b + 1) // 3 for a, b in zip(p0, p1)] + [255],
               [(a + 2 * b + 1) // 3 for a, b in zip(p0, p1)] + [255]]
    else:
        pal = [p0 + [255], p1 + [255], [(a + b) // 2 for a, b in zip(p0, p1)] + [255], [0, 0, 0, 0]]
    bits = struct.unpack_from("<I", blk, 4)[0]
    return np.array([pal[(bits >> (2 * i)) & 3] for i in range(16)], dtype=np.uint8).reshape(4, 4, 4)


# BC7 (the specification's integer decode).
_W2 = [0, 21, 43, 64]
_W3 = [0, 9, 18, 27, 37, 46, 55, 64]
_W4 = [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64]
_P2 = [0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80, 0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8,
       0xff00, 0xfff0, 0xf000, 0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce, 0x088c, 0x3110,
       0x6666, 0x366c, 0x17e8, 0x0ff0, 0x718e, 0x399c, 0xaaaa, 0xf0f0, 0x5a5a, 0x33cc, 0x3c3c, 0x55aa, 0x9696,
       0xa55a, 0x73ce, 0x13c8, 0x324c, 0x3bdc, 0x6996, 0xc33c, 0x9966, 0x0660, 0x0272, 0x04e4, 0x4e40, 0x2720,
       0xc936, 0x936c, 0x39c6, 0x639c, 0x9336, 0x9cc6, 0x817e, 0xe718, 0xccf0, 0x0fcc, 0x7744, 0xee22]
_P3 = [0xaa685050, 0x6a5a5040, 0x5a5a4200, 0x5450a0a8, 0xa5a50000, 0xa0a05050, 0x5555a0a0, 0x5a5a5050, 0xaa550000,
       0xaa555500, 0xaaaa5500, 0x90909090, 0x94949494, 0xa4a4a4a4, 0xa9a59450, 0x2a0a4250, 0xa5945040, 0x0a425054,
       0xa5a5a500, 0x55a0a0a0, 0xa8a85454, 0x6a6a4040, 0xa4a45000, 0x1a1a0500, 0x0050a4a4, 0xaaa59090, 0x14696914,
       0x69691400, 0xa08585a0, 0xaa821414, 0x50a4a450, 0x6a5a0200, 0xa9a58000, 0x5090a0a8, 0xa8a09050, 0x24242424,
       0x00aa5500, 0x24924924, 0x24499224, 0x50a50a50, 0x500aa550, 0xaaaa4444, 0x66660000, 0xa5a0a5a0, 0x50a050a0,
       0x69286928, 0x44aaaa44, 0x66666600, 0xaa444444, 0x54a854a8, 0x95809580, 0x96969600, 0xa85454a8, 0x80959580,
       0xaa141414, 0x96960000, 0xaaaa1414, 0xa05050a0, 0xa0a5a5a0, 0x96000000, 0x40804080, 0xa9a8a9a8, 0xaaaaaa44,
       0x2a4a5254]
_A2 = [15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
       15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15]
_A3a = [3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15, 8, 15,
        3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3]
_A3b = [15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10,
        8, 15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3,
        15, 15, 8]
_MODES = {  # subsets, partition bits, rotation bits, index sel bits, color bits, alpha bits, endpoint pbits, shared pbits, index bits, index2 bits
    0: (3, 4, 0, 0, 4, 0, 1, 0, 3, 0), 1: (2, 6, 0, 0, 6, 0, 0, 1, 3, 0), 2: (3, 6, 0, 0, 5, 0, 0, 0, 2, 0),
    3: (2, 6, 0, 0, 7, 0, 1, 0, 2, 0), 4: (1, 0, 2, 1, 5, 6, 0, 0, 2, 3), 5: (1, 0, 2, 0, 7, 8, 0, 0, 2, 2),
    6: (1, 0, 0, 0, 7, 7, 1, 0, 4, 0), 7: (2, 6, 0, 0, 5, 5, 1, 0, 2, 0)}


class _Bits:
    def __init__(self, blk: bytes):
        self.v = int.from_bytes(blk, "little"); self.p = 0

    def get(self, n: int) -> int:
        r = (self.v >> self.p) & ((1 << n) - 1); self.p += n; return r


def _interp(a: int, b: int, w: int) -> int:
    return ((64 - w) * a + w * b + 32) >> 6


def bc7_block(blk: bytes) -> np.ndarray:
    bits = _Bits(blk)
    mode = 0
    while mode < 8 and bits.get(1) == 0:
        mode += 1
    if mode == 8:
        return np.zeros((4, 4, 4), dtype=np.uint8)
    ns, pb, rb, isb, cb, ab, epb, spb, ib, ib2 = _MODES[mode]
    part = bits.get(pb); rot = bits.get(rb); isel = bits.get(isb)
    ne = ns * 2
    ep = [[0, 0, 0, 255] for _ in range(ne)]
    for c in range(3):
        for e in range(ne):
            ep[e][c] = bits.get(cb)
    if ab:
        for e in range(ne):
            ep[e][3] = bits.get(ab)
    if epb:
        pbits = [bits.get(1) for _ in range(ne)]
    elif spb:
        sp = [bits.get(1) for _ in range(ns)]
        pbits = [sp[e // 2] for e in range(ne)]
    else:
        pbits = None
    for e in range(ne):
        for c in range(4):
            n = cb if c < 3 else ab
            if c == 3 and not ab:
                ep[e][3] = 255
                continue
            v = ep[e][c]
            if pbits is not None:
                v = (v << 1) | pbits[e]; n += 1
            ep[e][c] = (v << (8 - n)) | (v >> (2 * n - 8))
    subset = [0] * 16
    if ns == 2:
        m = _P2[part]
        subset = [(m >> i) & 1 for i in range(16)]
    elif ns == 3:
        m = _P3[part]
        subset = [(m >> (2 * i)) & 3 for i in range(16)]
    anchors = {0}
    if ns == 2:
        anchors.add(_A2[part])
    elif ns == 3:
        anchors |= {_A3a[part], _A3b[part]}
    idx = []
    for i in range(16):
        n = ib - (1 if i in anchors else 0)
        idx.append(bits.get(n))
    idx2 = []
    if ib2:
        for i in range(16):
            n = ib2 - (1 if i == 0 else 0)
            idx2.append(bits.get(n))
    w1 = {2: _W2, 3: _W3, 4: _W4}[ib]
    w2 = {2: _W2, 3: _W3, 4: _W4}[ib2] if ib2 else None
    out = np.zeros((16, 4), dtype=np.uint8)
    for i in range(16):
        s = subset[i]
        a, b = ep[2 * s], ep[2 * s + 1]
        if ib2:
            ci, ai = (idx2[i], idx[i]) if isel else (idx[i], idx2[i])
            cw, aw = (w2, w1) if isel else (w1, w2)
            px = [_interp(a[c], b[c], cw[ci]) for c in range(3)] + [_interp(a[3], b[3], aw[ai])]
        else:
            px = [_interp(a[c], b[c], w1[idx[i]]) for c in range(4)]
        if rot:
            px[rot - 1], px[3] = px[3], px[rot - 1]
        out[i] = px
    return out.reshape(4, 4, 4)


def decode(t: Texture) -> np.ndarray:
    kind = t.fmt >> 8
    if kind in BC_BYTES:
        bw, bh = -(-t.width // 4), -(-t.height // 4)
        lin = deswizzle(t.data, bw, bh, BC_BYTES[kind], t.block_height_log2)
        img = np.zeros((bh * 4, bw * 4, 4), dtype=np.uint8)
        n = BC_BYTES[kind]
        for by in range(bh):
            for bx in range(bw):
                blk = lin[(by * bw + bx) * n:(by * bw + bx + 1) * n]
                if kind == 0x1a:
                    px = bc1_block(blk)
                elif kind == 0x1c:
                    px = bc1_block(blk[8:], alpha=False); px[..., 3] = bc4_block(blk[:8])
                elif kind == 0x1d:
                    r = bc4_block(blk); px = np.stack([r, np.zeros_like(r), np.zeros_like(r), np.full_like(r, 255)], -1)
                elif kind == 0x1e:
                    r, g = bc4_block(blk[:8]), bc4_block(blk[8:])
                    px = np.stack([r, g, np.zeros_like(r), np.full_like(r, 255)], -1)
                elif kind == 0x20:
                    px = bc7_block(blk)
                else:
                    raise BntxError(f"{t.name}: format {t.fmt:#x} not decoded")
                img[by * 4:by * 4 + 4, bx * 4:bx * 4 + 4] = px
        rgba = img[:t.height, :t.width]
    elif kind == 0x0b:
        lin = deswizzle(t.data, t.width, t.height, 4, t.block_height_log2)
        rgba = np.frombuffer(lin, dtype=np.uint8).reshape(t.height, t.width, 4).copy()
    else:
        raise BntxError(f"{t.name}: format {t.fmt:#x} not decoded")
    src = [rgba[..., 0], rgba[..., 1], rgba[..., 2], rgba[..., 3]]
    zero, one = np.zeros_like(src[0]), np.full_like(src[0], 255)
    pick = {0: zero, 1: one, 2: src[0], 3: src[1], 4: src[2], 5: src[3]}
    sel = [(t.comp_sel >> (8 * k)) & 0xFF for k in range(4)]
    return np.stack([pick[s] for s in sel], -1)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("what", choices=("list", "png"))
    ap.add_argument("file", type=Path)
    ap.add_argument("names", nargs="*")
    ap.add_argument("--out", type=Path)
    args = ap.parse_args()
    bank = read_bank(args.file.read_bytes())
    if args.what == "list":
        for t in bank.values():
            print(f"{t.name:40s} {t.fmt:#06x} {t.width}x{t.height}")
        return 0
    from PIL import Image
    args.out.mkdir(parents=True, exist_ok=True)
    for name in args.names or list(bank):
        Image.fromarray(decode(bank[name]), "RGBA").save(args.out / f"{name}.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())
