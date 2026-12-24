#!/usr/bin/env python3
"""P2-1c. Bake the SSB64 menu UI assets into a DS-native pack at build time.

WHAT THIS CONVERTS AND WHY IT IS A BUILD STEP
---------------------------------------------
`PROJECT_GOAL.md` says compile-time asset conversion and aggressive baking are
the preferred shape, and `AGENTS.md` says loading time is cheap while gameplay
CPU is not.  The menu font, hand cursor and CSS portraits are immutable data:
every byte of the N64 sprite container -- the RELO header, the big-endian
payload, the internal pointer list, the 4-bit intensity nibbles, the N64
odd-row LoadBlock swizzle -- can be resolved once, here, and never again on
the ARM9.

INPUTS (read-only reference; never written)
  decomp/BattleShip-main/BattleShip_o2r/reloc_menus/MNCommonFonts     (file 33)
  decomp/BattleShip-main/BattleShip_o2r/reloc_menus/MNPlayersCommon   (file 17)
  decomp/BattleShip-main/BattleShip_o2r/reloc_menus/MNPlayersPortraits(file 19)
  include/reloc_data.h  -- the payload offset of every sprite, already in-tree.
                           Parsed rather than re-copied so the two cannot drift.

OUTPUTS (generated; gitignored exactly like every other asset here)
  assets/menus/mn_ui_kit.bin                    -- the pack, staged to NitroFS
  src/nds/generated/mn_ui_kit.generated.inc     -- the manifest the runtime
                                                   compiles in (offsets, sizes,
                                                   glyph metrics, FNV-1a check)

THE CONTAINER FORMAT (derived from src/port/reloc_backend_assets.c, which is
the runtime that already reads these files, not from a guess)
  bytes 0x00..0x4f  header, LITTLE-endian:
                      0x40 u32 file id
                      0x44 u16 reloc_intern_offset  (word index, 0xffff = none)
                      0x46 u16 reloc_extern_offset
                      0x4c u32 data_size
  bytes 0x50..       payload, BIG-endian (the runtime u32-byte-swaps it).
  Internal pointers are a linked list threaded through the payload itself:
  the word at `reloc_intern` holds (next_word_index << 16) | target_word_index,
  and is overwritten with the resolved address.  Offline we keep the offsets.

THE PIXEL FORMAT
  Glyphs are G_IM_FMT_I / G_IM_SIZ_4b: 4-bit intensity, `width_img` texels a
  row, and SP_TEXSHUF set -- the N64 LoadBlock swizzle, which stores every ODD
  row with its 32-bit halves exchanged.  Missing that swizzle is this repo's
  most-repeated asset bug (memory: "audit interleave FIRST"), so the decoder
  applies it and `--preview` prints the glyphs as ASCII for a human check.

  Intensity is preserved as 8-bit (nibble * 17) rather than resolved to a
  colour here: the source modulates each string by a primitive RGB
  (mnmaps.c:340 `sobj->sprite.red/green/blue`), so the tint belongs to the
  draw call and the shape belongs to the pack.

Run standalone with --preview to see what the pack contains without building.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import sys
import tempfile
from dataclasses import dataclass, field, replace
from pathlib import Path


# P4 (docs/P4/P4_STATUS.md): a build with Remix contents bakes the VS character
# select on Smash Remix's 30-cell grid. scripts/p4/p4_css.py writes the spec --
# and the donor's portrait, name and emblem containers -- into the build tree,
# and the Makefile names it in NDS_P4_CSS; without it every surface is the
# vanilla bake, byte for byte.
P4_CSS: dict | None = None
if os.environ.get("NDS_P4_CSS"):
    import json as _json
    P4_CSS = _json.loads(Path(os.environ["NDS_P4_CSS"]).read_text(encoding="utf-8"))
# Offsets of the donor sprites the P4 placements name, merged into the reloc
# offset table in main().
P4_OFFSETS: dict[str, int] = {}
# P5 (docs/P5/New_Stages.md T6): a build with the P5 stages bakes the VS stage
# select on the owner's 6x3 grid (2026-10-12) with Remix's icons for every
# cell. scripts/p5/p5_stages.py --sss writes the spec and the donor's icon and
# logo containers into the build tree and the Makefile names it in
# NDS_P5_SSS; without it the stage select is the vanilla bake, byte for byte.
P5_SSS: dict | None = None
if os.environ.get("NDS_P5_SSS"):
    import json as _json
    P5_SSS = _json.loads(Path(os.environ["NDS_P5_SSS"]).read_text(encoding="utf-8"))
# The P4 VS select's screen (scripts/p4/p4_css.py SCREEN): the mode label and
# BACK move to the top edge, and the four player cards scale to fill the width
# down to the bottom edge, in source units; identity in a vanilla bake.
CSS_HEADER_DY = P4_CSS["screen"]["header_dy"] if P4_CSS is not None else 0
CSS_CARD_K = tuple(P4_CSS["screen"]["card_k"]) if P4_CSS is not None else (1, 1)
# A card's artwork at its scale (DS pixels per texel), None at the frame's own.
CSS_CARD_SCALE = ((4 * CSS_CARD_K[0], 5 * CSS_CARD_K[1])
                  if P4_CSS is not None else None)


def css_card_pos(player: int, sx: int, sy: int) -> tuple[int, int]:
    """A source panel position (player * 69 + sx, sy) on player's card."""
    if P4_CSS is None:
        return (player * 69 + sx, sy)
    screen = P4_CSS["screen"]
    kn, kd = CSS_CARD_K
    return (screen["card_x"] + player * screen["card_pitch"] + ((sx - 22) * kn) // kd,
            screen["card_y"] + ((sy - 126) * kn) // kd)


def css_card_len(v: int) -> int:
    """A source length on a card."""
    return (v * CSS_CARD_K[0]) // CSS_CARD_K[1]


# The tokens shrink with the portraits on the P4 grid (CharacterSelect.asm
# adjust_created_token_: the token's scale is PORTRAIT_SCALE, 0.8125).
PUCK_SCALE = (13, 20) if P4_CSS is not None else (4, 5)


def p4_sprite(kind: str, offset: int) -> tuple[str, str]:
    """(o2r, symbol) of a sprite at `offset` in one of the spec's donor files."""
    symbol = f"p4:{kind}@{offset:#x}"
    P4_OFFSETS[symbol] = offset
    return "p4:" + P4_CSS["files"][kind], symbol


def p5_sprite(kind: str, offset: int) -> tuple[str, str]:
    """(o2r, symbol) of a sprite at `offset` in one of the P5 spec's donor
    files (the "p4:" prefix is the bake's own "a path, not a container
    name" marker)."""
    symbol = f"p5:{kind}@{offset:#x}"
    P4_OFFSETS[symbol] = offset
    return "p4:" + P5_SSS["files"][kind], symbol


def o2r_sprite(container: str, offset: int) -> tuple[str, str]:
    """(o2r, symbol) of a sprite at `offset` in a BattleShip container that
    reloc_data.h names no symbol for (the 1P arenas' wallpaper files)."""
    symbol = f"o2r:{container}@{offset:#x}"
    P4_OFFSETS[symbol] = offset
    return container, symbol


_STAGE_FLAG_NAMES = (
    "NDS_STAGE_YOSTER",
    "NDS_STAGE_CASTLE",
    "NDS_STAGE_JUNGLE",
    "NDS_STAGE_ZEBES",
    "NDS_STAGE_HYRULE",
    "NDS_STAGE_YAMABUKI",
    "NDS_STAGE_INISHIE",
    "NDS_STAGE_SECTOR",
)


def _prime_check_stage_flags(repo_root: Path) -> None:
    """Make a bare --check reproduce the shared kit's stamped build variant."""
    stamp = repo_root / "src" / "nds" / "generated" / "mn_ui_kit.flags.stamp"
    if not stamp.exists():
        return
    values = stamp.read_text(encoding="ascii").strip()
    if len(values) != len(_STAGE_FLAG_NAMES) or any(ch not in "01" for ch in values):
        return
    for name, value in zip(_STAGE_FLAG_NAMES, values):
        os.environ.setdefault(name, value)

# ---------------------------------------------------------------------------
# Container
# ---------------------------------------------------------------------------

RELO_HEADER_BYTES = 0x50
RELO_MAGIC = 0x52454C4F  # 'RELO'

G_IM_FMT_RGBA, G_IM_FMT_YUV, G_IM_FMT_CI, G_IM_FMT_IA, G_IM_FMT_I = range(5)
G_IM_SIZ_4b, G_IM_SIZ_8b, G_IM_SIZ_16b, G_IM_SIZ_32b = range(4)

SPRITE_BYTES = 68
BITMAP_BYTES = 16


class ConvertError(RuntimeError):
    """A deterministic conversion falsifier -- never a warning."""


@dataclass(frozen=True)
class Bitmap:
    width: int
    width_img: int
    s: int
    t: int
    buf: int  # payload offset, already resolved
    actual_height: int
    lut_offset: int


@dataclass(frozen=True)
class Sprite:
    x: int
    y: int
    width: int
    height: int
    attr: int
    red: int
    green: int
    blue: int
    alpha: int
    start_tlut: int
    n_tlut: int
    lut: int  # payload offset or 0
    nbitmaps: int
    bmheight: int
    bm_h_real: int
    bmfmt: int
    bmsiz: int
    bitmap: int  # payload offset


class RelocFile:
    """One o2r RELO container with its internal pointers resolved to offsets."""

    def __init__(self, path: Path) -> None:
        raw = path.read_bytes()
        if len(raw) < RELO_HEADER_BYTES:
            raise ConvertError(f"{path.name}: shorter than a RELO header")
        magic = struct.unpack_from("<I", raw, 4)[0]
        if magic != RELO_MAGIC:
            raise ConvertError(f"{path.name}: magic {magic:#x} is not 'RELO'")
        self.path = path
        self.file_id = struct.unpack_from("<I", raw, 0x40)[0]
        self.reloc_intern = struct.unpack_from("<H", raw, 0x44)[0]
        # The extern file ids (u16 each) sit between their count and the
        # payload size; every BattleShip menu container has none, a Remix
        # donor file can (P5: STAGE_ICONS, 0xA04, names one).
        extern_count = struct.unpack_from("<I", raw, 0x48)[0]
        size_at = RELO_HEADER_BYTES - 4 + (2 * extern_count)
        if size_at + 4 > len(raw):
            raise ConvertError(f"{path.name}: {extern_count} extern ids exceed file")
        self.data_size = struct.unpack_from("<I", raw, size_at)[0]
        start = size_at + 4
        if start + self.data_size > len(raw):
            raise ConvertError(
                f"{path.name}: declared payload {self.data_size} exceeds file")
        self.payload = bytearray(raw[start:start + self.data_size])
        self.pointer_targets: dict[int, int] = {}
        self._walk_internal_relocs()

    def _walk_internal_relocs(self) -> None:
        """Reproduce ndsRelocApplyInternalPointerFixups without writing."""
        cursor = self.reloc_intern
        guard = (len(self.payload) // 4) + 1
        while cursor != 0xFFFF:
            slot = cursor * 4
            if slot + 4 > len(self.payload):
                raise ConvertError(
                    f"{self.path.name}: reloc slot {slot:#x} out of range")
            if guard == 0:
                raise ConvertError(f"{self.path.name}: reloc list does not end")
            guard -= 1
            word = struct.unpack_from(">I", self.payload, slot)[0]
            nxt = (word >> 16) & 0xFFFF
            target = (word & 0xFFFF) * 4
            if target >= len(self.payload):
                raise ConvertError(
                    f"{self.path.name}: reloc target {target:#x} out of range")
            self.pointer_targets[slot] = target
            cursor = nxt

    # -- typed payload reads (payload is big-endian) ------------------------

    def u8(self, off: int) -> int:
        return self.payload[off]

    def u16(self, off: int) -> int:
        return struct.unpack_from(">H", self.payload, off)[0]

    def s16(self, off: int) -> int:
        return struct.unpack_from(">h", self.payload, off)[0]

    def pointer(self, off: int) -> int:
        """A pointer field: 0 when null, else the payload offset it resolves to."""
        if off in self.pointer_targets:
            return self.pointer_targets[off]
        raw = struct.unpack_from(">I", self.payload, off)[0]
        if raw == 0:
            return 0
        raise ConvertError(
            f"{self.path.name}: pointer at {off:#x} = {raw:#x} is not in the "
            "internal reloc list (an external dependency this bake cannot take)")

    def sprite(self, off: int) -> Sprite:
        if off + SPRITE_BYTES > len(self.payload):
            raise ConvertError(f"{self.path.name}: sprite {off:#x} out of range")
        return Sprite(
            x=self.s16(off + 0), y=self.s16(off + 2),
            width=self.s16(off + 4), height=self.s16(off + 6),
            attr=self.u16(off + 20),
            red=self.u8(off + 24), green=self.u8(off + 25),
            blue=self.u8(off + 26), alpha=self.u8(off + 27),
            start_tlut=self.s16(off + 28), n_tlut=self.s16(off + 30),
            lut=self.pointer(off + 32),
            nbitmaps=self.s16(off + 40),
            bmheight=self.s16(off + 44), bm_h_real=self.s16(off + 46),
            bmfmt=self.u8(off + 48), bmsiz=self.u8(off + 49),
            bitmap=self.pointer(off + 52))

    def bitmap(self, off: int) -> Bitmap:
        if off + BITMAP_BYTES > len(self.payload):
            raise ConvertError(f"{self.path.name}: bitmap {off:#x} out of range")
        return Bitmap(
            width=self.s16(off + 0), width_img=self.s16(off + 2),
            s=self.s16(off + 4), t=self.s16(off + 6),
            buf=self.pointer(off + 8),
            actual_height=self.s16(off + 12), lut_offset=self.s16(off + 14))


# ---------------------------------------------------------------------------
# Pixel decode
# ---------------------------------------------------------------------------

SP_TEXSHUF = 0x0200


def deswizzle_row(row: bytes, row_index: int, shuffled: bool,
                  granule: int) -> bytes:
    """Undo the N64 LoadBlock swizzle on odd rows.

    Each granule of an odd row is stored with its two halves exchanged.  The
    granule is the DRAM span one RDP TMEM word covers: 8 bytes for 4/8/16-bit
    textures, and 16 bytes for 32-bit ones, because a 32-bit texel is split
    across TMEM's low (RG) and high (BA) halves so two TMEM words are consumed
    per 8 DRAM bytes.

    MEASURED, not assumed: `--preview-dir` renders the bake as PNGs, and the
    45x43 RGBA32 portraits are legible only at granule 16 (8 gives the classic
    per-pixel comb).  Getting this wrong is the single most-repeated asset bug
    in this repository, so the granule is a parameter and never a constant.
    """
    if (not shuffled) or ((row_index & 1) == 0):
        return bytes(row)
    half = granule // 2
    padded = bytes(row) + b"\x00" * ((-len(row)) % granule)
    out = bytearray(len(padded))
    for base in range(0, len(padded), granule):
        out[base:base + half] = padded[base + half:base + granule]
        out[base + half:base + granule] = padded[base:base + half]
    return bytes(out[:len(row)])


def read_row(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
             y: int, stride: int, granule: int = 8) -> bytes:
    """One texture row, de-swizzled.

    The swizzle parity belongs to the row's position in the LOADED image, so
    it keys on `bitmap.t + y`, not on `y`.  Every sprite here has t == 0, but a
    multi-band portrait is exactly the shape where that would stop being true.
    """
    absolute = bitmap.t + y
    start = bitmap.buf + (absolute * stride)
    raw = fileobj.payload[start:start + stride]
    if len(raw) < stride:
        raise ConvertError(
            f"row {absolute} runs past the payload (need {stride} bytes)")
    return deswizzle_row(raw, absolute, (sprite.attr & SP_TEXSHUF) != 0,
                         granule)


def decode_i4(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
              width: int, height: int) -> list[list[int]]:
    """4-bit intensity -> rows of 8-bit intensity."""
    stride = max(1, bitmap.width_img // 2)
    rows: list[list[int]] = []
    for y in range(height):
        raw = read_row(fileobj, bitmap, sprite, y, stride)
        row = []
        for x in range(width):
            sx = bitmap.s + x
            nib = raw[sx >> 1]
            nib = (nib >> 4) if (sx & 1) == 0 else (nib & 0xF)
            row.append(nib * 17)
        rows.append(row)
    return rows


def decode_i8(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
              width: int, height: int) -> list[list[int]]:
    """8-bit intensity -> rows of 8-bit intensity (one byte a texel, the
    narrow LoadBlock granule as IA8). EXTRA's Snake series logo is I8."""
    stride = max(1, bitmap.width_img)
    rows: list[list[int]] = []
    for y in range(height):
        raw = read_row(fileobj, bitmap, sprite, y, stride)
        rows.append([raw[bitmap.s + x] for x in range(width)])
    return rows


def decode_ia4(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
               width: int, height: int) -> list[list[tuple[int, int]]]:
    """4-bit IA (3 intensity + 1 alpha in one nibble) -> rows of (i, a).

    P2-1j.  The option-tab MIDDLE is the only IA4 asset the shell reaches
    (`llMNCommonOptionTabMiddleSprite`, 8x29 fmt=IA siz=4b) and it is the strip
    the source TILES across a button's whole width, so nothing about the tab
    can be baked without it.  The nibble is the RDP's own IA4 layout: the top
    three bits are the intensity ramp over 0..7 and the bottom bit is a hard
    alpha, which is why the tab's interior is solid and only its rounded caps
    carry an edge.
    """
    stride = max(1, bitmap.width_img // 2)
    rows = []
    for y in range(height):
        raw = read_row(fileobj, bitmap, sprite, y, stride)
        row = []
        for x in range(width):
            sx = bitmap.s + x
            nib = raw[sx >> 1]
            nib = (nib >> 4) if (sx & 1) == 0 else (nib & 0xF)
            row.append((((nib >> 1) & 0x7) * 255 // 7, 255 if (nib & 1) else 0))
        rows.append(row)
    return rows


def decode_ia16(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
                width: int, height: int) -> list[list[tuple[int, int]]]:
    """16-bit IA (8 intensity + 8 alpha) -> rows of (intensity, alpha)."""
    stride = max(2, bitmap.width_img * 2)
    rows = []
    for y in range(height):
        raw = read_row(fileobj, bitmap, sprite, y, stride)
        row = []
        for x in range(width):
            base = (bitmap.s + x) * 2
            row.append((raw[base], raw[base + 1]))
        rows.append(row)
    return rows


def decode_ia8(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
               width: int, height: int) -> list[list[tuple[int, int]]]:
    """8-bit IA (4 intensity + 4 alpha in one byte) -> rows of (i, a).

    One byte a texel, so the LoadBlock granule is the narrow one (8) exactly as
    I4 and IA16 use -- only the 32-bit path needs 16 (see deswizzle_row).
    """
    stride = max(1, bitmap.width_img)
    rows = []
    for y in range(height):
        raw = read_row(fileobj, bitmap, sprite, y, stride)
        row = []
        for x in range(width):
            packed = raw[bitmap.s + x]
            row.append((((packed >> 4) & 0xF) * 17, (packed & 0xF) * 17))
        rows.append(row)
    return rows


def decode_rgba32(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
                  width: int, height: int) -> list[list[tuple[int, int, int, int]]]:
    """32-bit RGBA -> rows of (r, g, b, a)."""
    stride = max(4, bitmap.width_img * 4)
    rows = []
    for y in range(height):
        raw = read_row(fileobj, bitmap, sprite, y, stride, granule=16)
        row = []
        for x in range(width):
            base = (bitmap.s + x) * 4
            row.append((raw[base], raw[base + 1], raw[base + 2], raw[base + 3]))
        rows.append(row)
    return rows


def rgba16_to_rgba8(texel: int) -> tuple[int, int, int, int]:
    """One N64 RGBA5551 texel -> (r, g, b, a) at 8 bits.

    5-bit channels are expanded by `(v << 3) | (v >> 2)` rather than `v << 3`
    so full-scale stays full-scale: 31 must become 255, not 248, or every
    white pixel in the bake comes out three percent grey.
    """
    red = (texel >> 11) & 0x1F
    green = (texel >> 6) & 0x1F
    blue = (texel >> 1) & 0x1F
    return ((red << 3) | (red >> 2), (green << 3) | (green >> 2),
            (blue << 3) | (blue >> 2), 255 if (texel & 1) else 0)


def decode_rgba16(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
                  width: int, height: int) -> list[list[tuple[int, int, int, int]]]:
    """16-bit RGBA (RGBA5551, big-endian) -> rows of (r, g, b, a).

    Granule 8, not the 16 the RGBA32 path needs: a 16-bit texel occupies ONE
    TMEM word half like the 4/8-bit formats do, so the LoadBlock swizzle spans
    the narrow granule.  P2-1f's map icons are this format and the preview
    PNGs are what confirmed the granule (16 combs the icon into 8 px columns).
    """
    stride = max(2, bitmap.width_img * 2)
    rows = []
    for y in range(height):
        raw = read_row(fileobj, bitmap, sprite, y, stride)
        row = []
        for x in range(width):
            base = (bitmap.s + x) * 2
            row.append(rgba16_to_rgba8((raw[base] << 8) | raw[base + 1]))
        rows.append(row)
    return rows


def decode_ci4(fileobj: RelocFile, bitmap: Bitmap, sprite: Sprite,
               width: int, height: int) -> list[list[tuple[int, int, int, int]]]:
    """4-bit colour index through the sprite's own TLUT -> (r, g, b, a).

    The palette is the sprite's `LUT` pointer, `nTLUT` RGBA5551 entries, loaded
    whole by the original (`spDraw`: `gDPSetTextureLUT(G_TT_RGBA16)` then
    `gDPLoadTLUT(nTLUT, 256 + startTLUT, LUT)` -- libultra/sp/sprite.c:236).
    The nibble indexes it directly: `Bitmap.LUToffset` exists in the header
    (PR/sp.h:52) but sprite.c never reads it, so there is no palette-bank
    selection to reproduce and inventing one would be a guess.
    """
    if sprite.lut == 0:
        raise ConvertError("CI4 sprite has no TLUT pointer")
    stride = max(1, bitmap.width_img // 2)
    palette: list[tuple[int, int, int, int]] = []
    for index in range(16):
        base = sprite.lut + ((sprite.start_tlut + index) * 2)
        raw = fileobj.payload[base:base + 2]
        if len(raw) < 2:
            raise ConvertError("TLUT runs past the payload")
        palette.append(rgba16_to_rgba8((raw[0] << 8) | raw[1]))
    rows = []
    for y in range(height):
        raw = read_row(fileobj, bitmap, sprite, y, stride)
        row = []
        for x in range(width):
            sx = bitmap.s + x
            nib = raw[sx >> 1]
            nib = (nib >> 4) if (sx & 1) == 0 else (nib & 0xF)
            row.append(palette[nib])
        rows.append(row)
    return rows


def rgba8_to_ds(red: int, green: int, blue: int, alpha: int) -> int:
    """RGBA8888 -> DS BGR5551.  Bit 15 is the bitmap-OBJ opacity bit."""
    if alpha < 128:
        return 0
    return ((1 << 15) | ((blue >> 3) << 10) | ((green >> 3) << 5) |
            (red >> 3))


# ---------------------------------------------------------------------------
# reloc_data.h -- the offsets, parsed so they cannot drift from the runtime
# ---------------------------------------------------------------------------

def load_reloc_offsets(repo_root: Path) -> dict[str, int]:
    """Every sprite offset this bake can reach, from both headers that hold one.

    `include/reloc_data.h`'s X-macro rows are the port's own compile-time
    offsets and stay the authority.  They cannot cover the title, though: the
    port ALREADY has `llMNTitleCutoutSprite` and friends as runtime-resolved
    `uintptr_t` globals (`src/port/diagnostics.c`, filled by
    `reloc_backend_assets.c` with a RAM address), so the same names cannot also
    carry a file offset -- an X row for them is a duplicate definition, not a
    second opinion.  The offsets are therefore read straight out of the
    read-only decomp header that owns them, and every symbol the two headers
    SHARE is checked to agree, so this fallback can never quietly disagree with
    the port's table.
    """
    text = (repo_root / "include" / "reloc_data.h").read_text(errors="replace")
    out: dict[str, int] = {}
    for name, value in re.findall(r"X\((ll\w+),\s*(0x[0-9a-fA-F]+|\d+)\)", text):
        out[name] = int(value, 0)
    if not out:
        raise ConvertError("include/reloc_data.h yielded no X(name, offset) rows")

    decomp = (repo_root / "decomp" / "BattleShip-main" / "include" /
              "reloc_data.us.h")
    if decomp.exists():
        pattern = r"#define\s+(ll\w+)\s+\(\(intptr_t\)(0x[0-9a-fA-F]+|\d+)\)"
        for name, value in re.findall(pattern,
                                      decomp.read_text(errors="replace")):
            parsed = int(value, 0)
            if name in out:
                if out[name] != parsed:
                    raise ConvertError(
                        f"{name}: include/reloc_data.h says {out[name]:#x}, "
                        f"reloc_data.us.h says {parsed:#x}")
                continue
            out[name] = parsed
    return out


# P2-1k.  The o2r containers this bake reads live in two sibling directories,
# and the split is the source tree's own: the menu art is `reloc_menus`, while
# the series emblems `mnPlayersVSMakeNameAndEmblem` (mnplayersvs.c:613) and
# `mnMapsMakeEmblem` (mnmaps.c:806) draw come from `FTEmblemSprites`, a
# FIGHTER-common file -- `dMNPlayersVSFileIDs[2]` and `dMNMapsFileIDs[0]` are
# both `llFTEmblemSpritesFileID`.  Resolved by search rather than by a
# per-entry directory column so a table row stays one name.
# P2-1L (9) adds the third: the stage select's PREVIEW panel draws the selected
# ground's own background image -- `sMNMapsGroundInfo->wallpaper`
# (mnmaps.c:956), which for Dream Land is `llStageDreamLandSprite` in
# `reloc_stages/StageDreamLand`.  Note that `reloc_stages/GRPupupuMap` is a
# 290-byte header stub whose payload lives in that sibling container, which is
# why the symbol is reached by its own name rather than by walking the
# MPGroundData struct.
# reloc_movies joined the search for Peach's Castle: its wallpaper lives in
# MVOpeningRoomWallpaper, the opening movie's room, not under reloc_stages.
# reloc_interface joined for the Bonus Practice selects: their record numbers
# are mnPlayers1PBonusMakeNumber's (mnplayers1pbonus.c:181), which draws the
# HUD digit font out of IFCommonDigits (dMNPlayers1PBonusFileIDs[9], :28).
# Searched last, so no container an earlier folder already resolves can move.
O2R_DIRS = ("reloc_menus", "reloc_fighters_common", "reloc_stages",
            "reloc_movies", "reloc_interface")


def o2r_path(repo_root: Path, name: str) -> Path:
    if name.startswith("p4:"):
        return Path(name[3:])
    base = repo_root / "decomp" / "BattleShip-main" / "BattleShip_o2r"
    for folder in O2R_DIRS:
        candidate = base / folder / name
        if candidate.exists():
            return candidate
    raise ConvertError(
        f"o2r container '{name}' is in none of {list(O2R_DIRS)} under {base}")


# ---------------------------------------------------------------------------
# Font
# ---------------------------------------------------------------------------

# mnmaps.c:186 mnMapsGetCharacterID -- the source's own glyph order.
GLYPH_NAMES = [f"Letter{chr(ord('A') + i)}" for i in range(26)] + [
    "SymbolApostrophe", "SymbolPercent", "SymbolPeriod"]

GLYPH_CELL_W = 8
GLYPH_CELL_H = 8


@dataclass
class Glyph:
    name: str
    width: int
    height: int
    pixels: list[list[int]]


def convert_font(repo_root: Path, offsets: dict[str, int]) -> list[Glyph]:
    path = (repo_root / "decomp" / "BattleShip-main" / "BattleShip_o2r" /
            "reloc_menus" / "MNCommonFonts")
    fileobj = RelocFile(path)
    if fileobj.file_id != offsets["llMNCommonFontsFileID"]:
        raise ConvertError(
            f"MNCommonFonts file id {fileobj.file_id:#x} != reloc_data.h "
            f"{offsets['llMNCommonFontsFileID']:#x}")
    glyphs: list[Glyph] = []
    for name in GLYPH_NAMES:
        symbol = f"llMNCommonFonts{name}Sprite"
        if symbol not in offsets:
            raise ConvertError(f"{symbol} missing from include/reloc_data.h")
        sprite = fileobj.sprite(offsets[symbol])
        if sprite.bmfmt != G_IM_FMT_I or sprite.bmsiz != G_IM_SIZ_4b:
            raise ConvertError(
                f"{symbol}: expected I4, got fmt={sprite.bmfmt} "
                f"siz={sprite.bmsiz}")
        if sprite.nbitmaps != 1:
            raise ConvertError(f"{symbol}: {sprite.nbitmaps} bitmaps, expected 1")
        bitmap = fileobj.bitmap(sprite.bitmap)
        width, height = bitmap.width, bitmap.actual_height
        if not (1 <= width <= GLYPH_CELL_W) or not (1 <= height <= GLYPH_CELL_H):
            raise ConvertError(
                f"{symbol}: {width}x{height} does not fit the "
                f"{GLYPH_CELL_W}x{GLYPH_CELL_H} cell")
        glyphs.append(Glyph(name, width, height,
                            decode_i4(fileobj, bitmap, sprite, width, height)))
    return glyphs


# ---------------------------------------------------------------------------
# Images (cursor, portraits) -> DS bitmap-OBJ cells
# ---------------------------------------------------------------------------

# DS OBJ cell sizes that libnds' SpriteSize enum can express, largest first is
# not useful here: pick the smallest cell each image fits in.
OBJ_CELLS = [(8, 8), (16, 16), (32, 32), (64, 64),
             (16, 8), (32, 8), (32, 16), (64, 32),
             (8, 16), (8, 32), (16, 32), (32, 64)]


def choose_cell(width: int, height: int) -> tuple[int, int]:
    best = None
    for cw, ch in OBJ_CELLS:
        if cw >= width and ch >= height:
            area = cw * ch
            if best is None or area < best[0]:
                best = (area, cw, ch)
    if best is None:
        raise ConvertError(f"{width}x{height} exceeds a 64x64 OBJ cell")
    return best[1], best[2]


@dataclass
class Image:
    name: str
    token: str
    src_w: int
    src_h: int
    cell_w: int
    cell_h: int
    texels: list[int]  # cell_w * cell_h DS BGR5551 halfwords


@dataclass
class Surface:
    """A menu BACKDROP element: too large for an OBJ cell, drawn into BG2.

    P2-1h.  The menu collage is 300x220 and the title's drop-shadow cutout is
    208x90; a DS OBJ cell tops out at 64x64 and main OBJ VRAM has 8,448 bytes
    free, so neither can be a sprite.  They go to the main engine's BG2 bitmap
    -- the surface the menu shell already CLEARS on every screen entry -- which
    costs no new VRAM and no per-frame work, because a backdrop is composed
    once and then simply stays there.
    """
    name: str
    token: str
    width: int
    height: int
    dst_x: int   # DS top-left, signed: the title logo starts at y = -2
    dst_y: int
    opaque: bool  # no transparent texel, so the runtime may DMA whole rows
    texels: list[int]  # width * height DS BGR5551 halfwords, row-major
    # P2-1i. Where each placement LANDED, in absolute DS screen pixels, keyed
    # by its source symbol. A composited surface is otherwise opaque to the
    # runtime, and the main menu needs one number the surface already knows:
    # exactly where each dark entry icon sits, so the bright OBJ that lights
    # it up can be drawn over it rather than near it. Publishing the bake's
    # own answer is what stops the two from drifting apart -- the alternative
    # is a hand-computed constant that silently rots the next time a scale or
    # a centring rule changes.
    sites: dict[str, tuple[int, int, int, int]] = field(default_factory=dict)
    # P7 U9. The same landing rectangles in PART ORDER, relative to the
    # surface's own origin: an atlas places one symbol more than once (a digit
    # in two colours), which a by-symbol map cannot hold.
    rects: list[tuple[int, int, int, int]] = field(default_factory=list)


def box_scale(raster: list[list[tuple[int, int, int, int]]],
              dst_w: int, dst_h: int) -> list[list[tuple[int, int, int, int]]]:
    """Area-average downscale of an RGBA raster.

    Colour is averaged PREMULTIPLIED by alpha and alpha is averaged on its own,
    so a transparent texel contributes its transparency but not its (undefined)
    colour.  Averaging straight RGB instead pulls the container's black fringe
    into every edge -- the classic downscale halo -- and on a 45x43 portrait
    that reads as a dark outline the original does not have.
    """
    src_h = len(raster)
    src_w = len(raster[0]) if src_h else 0
    if (src_w == 0) or (src_h == 0):
        raise ConvertError("box_scale: empty raster")
    out = []
    for dy in range(dst_h):
        y0 = (dy * src_h) // dst_h
        y1 = max(y0 + 1, ((dy + 1) * src_h) // dst_h)
        row = []
        for dx in range(dst_w):
            x0 = (dx * src_w) // dst_w
            x1 = max(x0 + 1, ((dx + 1) * src_w) // dst_w)
            count = 0
            acc_r = acc_g = acc_b = acc_a = 0
            for sy in range(y0, y1):
                for sx in range(x0, x1):
                    r, g, b, a = raster[sy][sx]
                    acc_r += r * a
                    acc_g += g * a
                    acc_b += b * a
                    acc_a += a
                    count += 1
            if acc_a == 0:
                row.append((0, 0, 0, 0))
            else:
                row.append((acc_r // acc_a, acc_g // acc_a, acc_b // acc_a,
                            acc_a // count))
        out.append(row)
    return out


def decode_sprite_raster(fileobj: RelocFile, symbol: str, offset: int,
                         tint: tuple[int, int, int] | None = None,
                         alpha_ramp: bool = False,
                         width_override: int | None = None,
                         lut_override: int | None = None
                         ) -> tuple[Sprite, list[list[tuple[int, int, int, int]]]]:
    """Decode one sprite's bands into an RGBA raster at the sprite's own size.

    THE BAND POLICY IS spDraw's, TRANSCRIBED (libultra/sp/sprite.c:302-386),
    not "stack each band under the last".  The source advances the destination
    row by `s->bmheight` on every wrap and draws each band `b->actualHeight`
    tall, so consecutive bands OVERLAP when the two differ, and it stops when
    the next band would not fit inside `s->height`:

        y += s->bmheight;                     /* wrap to the next band row */
        bh = b->actualHeight ? : s->bmheight;
        if ((y + bh) > s->height) break;      /* can't wrap any more       */

    Both live assets differ: the 300x220 CI4 menu collage is 44 bands of 6 rows
    stepping 5 (44 * 5 = 220 exactly, with the last band 5 tall so the final
    row lands on 219), and the 45x43 CSS portraits are bands of 21/21/3 rows
    stepping 20.  Stepping by the band height instead put the portraits' lower
    two thirds one row low and clipped the last band from three rows to one --
    a real defect in the shipped P2-1e bake, fixed here because the collage
    forced the policy to be read rather than assumed.
    """
    sprite = fileobj.sprite(offset)
    if sprite.nbitmaps < 1:
        raise ConvertError(f"{symbol}: no bitmaps")
    width = sprite.width
    height = sprite.height
    if lut_override is not None:
        # P2-1j.  `mnPlayersVSSetGateLUT` (mnplayersvs.c:900) draws ONE card
        # sprite through one of eight palettes -- Man/Com x four player colours
        # -- by overwriting `sprite->LUT` in place.  The card sprite's own
        # `lut` field is `llMNPlayersCommonGateMan1PLUT` exactly, which is what
        # proves the header's LUT offsets and the resolved `sprite.lut` are the
        # same coordinate and this override is the source's own operation.
        sprite = replace(sprite, lut=lut_override)
    if width_override is not None:
        # A WRAPPED sprite draws more columns than `sprite.width`: the RDP
        # tiles at 2^masks texels and the SObj's own width is only the piece
        # spDraw hands the rectangle.  The two decal bars are exactly this --
        # `width` 8, `width_img` 16, `masks` 4 (mnmodeselect.c:530,
        # mnvsmode.c:290) -- so tiling the 8 columns the normal path decodes
        # would repeat at half the source's period.
        width = width_override
    if tint is not None:
        sprite = replace(sprite, red=tint[0], green=tint[1], blue=tint[2])
    raster = [[(0, 0, 0, 0)] * width for _ in range(height)]

    row = 0
    for index in range(sprite.nbitmaps):
        piece = fileobj.bitmap(sprite.bitmap + index * BITMAP_BYTES)
        if piece.width <= 0:
            break  # spDraw's own loop guard: `b->width > 0`
        band_h = piece.actual_height if piece.actual_height != 0 \
            else sprite.bmheight
        if index > 0:
            # Every band here is full sprite width, so spDraw's horizontal
            # `x += b->width` wrap fires on every one of them.  A narrower
            # band would mean a 2D band grid, which nothing in this pack has
            # and which is a falsifier rather than a silent half-decode.
            if piece.width != sprite.width:
                raise ConvertError(
                    f"{symbol}: band {index} is {piece.width} wide against a "
                    f"{sprite.width}-wide sprite (2D band grid unsupported)")
            row += sprite.bmheight
            if (row + band_h) > height:
                break
        piece_h = min(band_h, height - row)
        if piece_h <= 0:
            break
        piece_w = min(piece.width_img if width_override is not None
                      else piece.width, width)
        decode_band(fileobj, sprite, piece, symbol, raster, row,
                    piece_w, piece_h, alpha_ramp)
    return sprite, raster


def decode_band(fileobj: RelocFile, sprite: Sprite, piece: Bitmap, symbol: str,
                raster: list[list[tuple[int, int, int, int]]], row: int,
                piece_w: int, piece_h: int, alpha_ramp: bool = False) -> None:
    """One band into `raster` at `row`, in the sprite's own pixel format.

    `alpha_ramp` picks which I4 alpha rule applies.  The RDP's is the ramp --
    `G_CC_MODULATEIDECALA_PRIM` takes alpha straight from TEXEL0, and for an
    I4 texel that is the intensity.  A bitmap-OBJ cell has ONE alpha bit and
    is not composited offline, so the OBJ path keeps `any ink is ink`: at 4/5
    a menu digit is six pixels wide and thresholding its ramp at half would
    eat the strokes.  Surfaces composite here against a known field, so they
    take the ramp and the difference is antialiasing the OBJ cells cannot
    carry.
    """
    # P2-5.  fmt I with siz 4: thirty-one menu sprites carry it, including the
    # item switch's own decal button, and no G_IM_SIZ_ constant names it.  It
    # decodes as I4 all the same -- the decal's four bands walk the full 115
    # rows under spDraw's policy and the raster carries structured text-like
    # ink (2,945 of 13,800 texels) rather than stride noise, which is the same
    # legibility audit every granule choice in this file was made against.
    if sprite.bmfmt == G_IM_FMT_I and sprite.bmsiz in (G_IM_SIZ_4b, 4):
        for y, pixels in enumerate(
                decode_i4(fileobj, piece, sprite, piece_w, piece_h)):
            for x, i in enumerate(pixels):
                raster[row + y][x] = (
                    (sprite.red * i) // 255, (sprite.green * i) // 255,
                    (sprite.blue * i) // 255,
                    i if alpha_ramp else (255 if i else 0))
    elif sprite.bmfmt == G_IM_FMT_I and sprite.bmsiz == G_IM_SIZ_8b:
        for y, pixels in enumerate(
                decode_i8(fileobj, piece, sprite, piece_w, piece_h)):
            for x, i in enumerate(pixels):
                raster[row + y][x] = (
                    (sprite.red * i) // 255, (sprite.green * i) // 255,
                    (sprite.blue * i) // 255,
                    i if alpha_ramp else (255 if i else 0))
    elif sprite.bmfmt == G_IM_FMT_IA and sprite.bmsiz == G_IM_SIZ_8b:
        for y, pixels in enumerate(
                decode_ia8(fileobj, piece, sprite, piece_w, piece_h)):
            for x, (i, a) in enumerate(pixels):
                raster[row + y][x] = (
                    (sprite.red * i) // 255, (sprite.green * i) // 255,
                    (sprite.blue * i) // 255, a)
    elif sprite.bmfmt == G_IM_FMT_IA and sprite.bmsiz == G_IM_SIZ_4b:
        for y, pixels in enumerate(
                decode_ia4(fileobj, piece, sprite, piece_w, piece_h)):
            for x, (i, a) in enumerate(pixels):
                raster[row + y][x] = (
                    (sprite.red * i) // 255, (sprite.green * i) // 255,
                    (sprite.blue * i) // 255, a)
    elif sprite.bmfmt == G_IM_FMT_IA and sprite.bmsiz == G_IM_SIZ_16b:
        for y, pixels in enumerate(
                decode_ia16(fileobj, piece, sprite, piece_w, piece_h)):
            for x, (i, a) in enumerate(pixels):
                raster[row + y][x] = (
                    (sprite.red * i) // 255, (sprite.green * i) // 255,
                    (sprite.blue * i) // 255, a)
    elif sprite.bmfmt == G_IM_FMT_RGBA and sprite.bmsiz == G_IM_SIZ_32b:
        for y, pixels in enumerate(
                decode_rgba32(fileobj, piece, sprite, piece_w, piece_h)):
            for x, (r, g, b, a) in enumerate(pixels):
                raster[row + y][x] = (r, g, b, a)
    elif sprite.bmfmt == G_IM_FMT_RGBA and sprite.bmsiz == G_IM_SIZ_16b:
        for y, pixels in enumerate(
                decode_rgba16(fileobj, piece, sprite, piece_w, piece_h)):
            for x, (r, g, b, a) in enumerate(pixels):
                raster[row + y][x] = (r, g, b, a)
    elif sprite.bmfmt == G_IM_FMT_CI and sprite.bmsiz == G_IM_SIZ_4b:
        for y, pixels in enumerate(
                decode_ci4(fileobj, piece, sprite, piece_w, piece_h)):
            for x, (r, g, b, a) in enumerate(pixels):
                raster[row + y][x] = (r, g, b, a)
    else:
        raise ConvertError(
            f"{symbol}: unsupported fmt={sprite.bmfmt} siz={sprite.bmsiz}")


def convert_image(fileobj: RelocFile, symbol: str, token: str, offset: int,
                  scale: tuple[int, int] | None = None,
                  tint: tuple[int, int, int] | None = None,
                  crop_rows: tuple[int, int] | None = None,
                  env: tuple[int, int, int] | None = None,
                  slice_cols: tuple[int, int] | None = None) -> Image:
    """Decode one sprite to an RGBA raster, optionally rescale it, then pack it
    into the smallest DS OBJ cell that holds the result.

    THE SCALE IS THE FRAME RATIO, NOT A TASTE CALL.  The DS screen is 256x192
    and the N64 frame these menus are laid out in is 320x240 -- exactly 0.8 on
    both axes -- so `4/5` reproduces a source sprite at its own relative size on
    the smaller screen.  The CSS portraits take a further step down (32/45) for
    a hardware reason and not an aesthetic one: 45x43 lands in a 64x64 OBJ cell
    (8,192 B) and 32x31 lands in a 32x32 one (2,048 B), and twelve portrait
    cells at the larger size do not fit main OBJ VRAM beside the text budget.

    A `slice_cols` window is DEST-space, taken AFTER the scale: the whole
    sprite is decoded and resampled exactly once then windowed to columns
    [x0, x0+w), so abutting slices tile the full-width bake texel-for-texel
    and the split is invisible on screen.  Slicing the SOURCE columns first
    and resampling each piece alone does not tile: 183 source texels over 146
    dest texels is a 1.2534 period while 80 over 64 is 1.25, so 30+ dest
    texels would average a different source block on each side of the seam.
    """
    # THE PRIMITIVE COLOUR AN INTENSITY SPRITE IS MODULATED BY.  An I/IA sprite
    # carries SHAPE only and the drawing code sets `sobj->sprite.red/green/blue`
    # per SObj (mnmaps.c:340); the container's own values are whatever the
    # asset was authored with.  `tint` is that draw-site colour, quoted from the
    # source that sets it, and it is baked in because the kit's image path has
    # no per-slot tint -- unlike its text path, which takes the colour as an
    # argument exactly because a string IS re-tinted per use.
    if env is not None and tint is None:
        raise ConvertError(f"{symbol}: OBJ env colour requires a primitive tint")
    # Most OBJ images use the normal TEXEL * PRIM path.  The CSS hand's 1P
    # gradient tag is IA and the source explicitly supplies BOTH colours in
    # mnPlayersVSUpdateCursor, so bake its IA lerp exactly once here:
    #   colour = (PRIM - ENV) * TEXEL0 + ENV.
    # The DS bitmap-OBJ path has no per-object ENV register, and only player 1
    # has a cursor on this single-console screen, so AOT resolving that fixed
    # source combiner is the hardware-native equivalent rather than a runtime
    # approximation.
    sprite, raster = decode_sprite_raster(
        fileobj, symbol, offset,
        (255, 255, 255) if env is not None else tint)
    if env is not None:
        prim = tint
        raster = [[(
            env[0] + (((prim[0] - env[0]) * r) // 255),
            env[1] + (((prim[1] - env[1]) * r) // 255),
            env[2] + (((prim[2] - env[2]) * r) // 255),
            a)
            for (r, _g, _b, a) in row] for row in raster]
    width = sprite.width
    height = sprite.height

    if crop_rows is not None:
        # P2-1N (3): SOURCE-space row crop, before the scale, so two stacked
        # cells of one sprite split on the exact same source row.
        crop_y0, crop_h = crop_rows
        if (crop_y0 < 0) or (crop_h < 1) or (crop_y0 + crop_h > height):
            raise ConvertError(
                f"{symbol}: crop rows ({crop_y0},{crop_h}) escape the "
                f"sprite's {height} rows")
        raster = raster[crop_y0:crop_y0 + crop_h]
        height = crop_h

    if scale is not None:
        num, den = scale
        width = max(1, (width * num + den // 2) // den)
        height = max(1, (height * num + den // 2) // den)
        raster = box_scale(raster, width, height)

    if slice_cols is not None:
        # P2-5.  DEST-space column window, after the scale (see docstring).
        # The item switch cursor is 183x13 -- 146x10 at the frame's 4/5 --
        # and no DS OBJ cell is wider than 64, so it ships as three abutting
        # slices (64 + 64 + 18) the shell draws edge to edge.  Windowing the
        # resampled raster keeps every slice texel-identical to the same
        # column of the full-width bake.
        sx0, sw = slice_cols
        if (sx0 < 0) or (sw < 1) or (sx0 + sw > width):
            raise ConvertError(
                f"{symbol}: slice cols ({sx0},{sw}) escape the "
                f"scaled raster's {width} columns")
        raster = [row[sx0:sx0 + sw] for row in raster]
        width = sw

    cell_w, cell_h = choose_cell(width, height)
    texels = [0] * (cell_w * cell_h)
    for y in range(height):
        for x in range(width):
            texels[y * cell_w + x] = rgba8_to_ds(*raster[y][x])
    return Image(symbol, token, width, height, cell_w, cell_h, texels)


# ---------------------------------------------------------------------------
# Surfaces (menu backdrop art) -> DS BG2 bitmap rows
# ---------------------------------------------------------------------------

# The DS frame is 256x192 and the N64 frame these menus are laid out in is
# 320x240 -- exactly 4/5 on both axes -- so a surface is baked at 4/5 and
# placed at 4/5 of the source's own top-left.  Every position below is derived
# from the source, never nudged: the collage from `sobj->pos.x/y = 10.0F`
# (mnmodeselect.c:527, mnvsmode.c:974) and the title set from
# `mnTitleSetPosition`, which is `desc->pos - size * 0.5` over the CENTRES in
# `dMNTitleCommonSpriteDescs` (mntitle.c:64, :792).
FRAME_SCALE = (4, 5)
DS_SCREEN_W = 256
DS_SCREEN_H = 192


def frame_pos(value: int) -> int:
    """One N64 frame coordinate at the DS frame's 4/5, rounded half up."""
    num, den = FRAME_SCALE
    if value < 0:
        return -((-value * num + den // 2) // den)
    return (value * num + den // 2) // den


@dataclass(frozen=True)
class Placement:
    """One source sprite inside a surface, with its own draw-site state.

    THE COMBINER IS THE SOURCE'S, and it is not the OBJ path's.  spDraw sets
    `G_CC_MODULATEIDECALA_PRIM` for every sprite whose `alpha == 255`
    (libultra/sp/sprite.c:213-232, gbi.h:518), which is
    `colour = TEXEL0 * PRIMITIVE`, `alpha = TEXEL0`.  So an I4 sprite is a
    PRIMITIVE-coloured stencil whose alpha is its own intensity ramp -- not
    the hard-edged `alpha = 255 if intensity else 0` an OBJ cell has to settle
    for, because a bitmap-OBJ texel carries one alpha bit and a surface is
    composited here, offline, against a known field.

    `flat` and `alpha` exist for one sprite: the title emblem draws through
    `mnTitleLogoProcDisplay`'s OWN combiner (mntitle.c:1023), which is
    `colour = PRIMITIVE` flat and `alpha = TEXEL0 * PRIMITIVE_alpha`, with the
    primitive alpha being `sMNTitleLogoAlpha` -- a value the title fades from
    0xFF and clamps at 0x4C (mntitle.c:1042), so 0x4C is its RESTING value and
    the one a static substitute must use.
    """
    o2r: str
    symbol: str
    x: int          # in the source's own 320x240 frame
    y: int
    centred: bool   # title descs are centres; the collage's draw site is not
    tint: tuple[int, int, int] | None = None
    alpha: int = 255
    flat: bool = False
    # A WRAPPED draw: `(lrs, lrt)`, the rectangle the SObj covers in the
    # source's own frame, filled by repeating the texture at its RDP wrap
    # period.  `sobj->cms/cmt = G_TX_WRAP` with `masks`/`maskt` set is the
    # source saying exactly this -- the character/stage-select stone is one
    # 64x32 tile over 300x220 (mnplayersvs.c:1370, mnmaps.c:356) and the
    # mode-select decal bar one 16-wide strip over 96 (mnmodeselect.c:530).
    # `period` is (2^masks, 2^maskt), or None on an axis the source clamps.
    tile: tuple[int, int] | None = None
    period: tuple[int | None, int | None] | None = None
    # P2-1k, owner ruling (f): BACKGROUNDS SPAN THE WHOLE DS SCREEN.  A TILED
    # background needs no resampling to fill the screen -- only a bigger
    # rectangle -- but the tile's PHASE is part of the artwork, so growing the
    # rect must not slide the pattern.  `tile_anchor` is the source coordinate
    # at which texture texel (0,0) sits; it defaults to the placement's own
    # (x, y), which is what every pre-P2-1k tile relied on implicitly.  The
    # stone keeps `(10, 10)` -- the position mnPlayersVSMakeWallpaper
    # (:1370) and mnMapsMakeWallpaper (:367) actually draw it at -- while its
    # rect grows to the whole 320x240 frame, so every texel inside the source's
    # own 300x220 rectangle is bit-identical to the pre-P2-1k bake and the new
    # ones simply continue the same pattern outward.  EXACT, not resampled.
    tile_anchor: tuple[int, int] | None = None
    # P2-1k, same ruling, for a background that is ONE artwork rather than a
    # tile: an explicit destination size in DS pixels, replacing the frame's
    # 4/5.  The collage is a fixed 300x220 plate the source draws at (10,10)
    # and lets the frame's own 10 px margin show around (mnmodeselect.c:527,
    # mnvsmode.c:974); on the DS that margin is the 8 px backdrop border the
    # owner asked to remove, so the plate is resampled to the whole screen.
    # STATED rather than hidden: 300 -> 256 is 0.8533 and 220 -> 192 is 0.8727
    # where both were 0.8, a 2.3% aspect change on the artwork alone.
    dest: tuple[int, int] | None = None
    # P2-1k (f2), the SAME ruling on the OTHER axis: the panel edge this
    # placement's own edge sits flush against, `"top"` or `"bottom"`.
    #
    # (f) removed the viewport's 10 px LEFT/RIGHT margin from the two title
    # bands by widening them to the full 256; their TOP and BOTTOM margins
    # survived it, which is what the owner's screenshot caught.  The source
    # says both bands are frame furniture flush with the active area's own
    # horizontal edges, not artwork at a place inside it:
    # `dMNTitleCommonSpriteDescs` (mntitle.c:70/:87) centres the copyright at
    # y 208 over a 44-row sprite -- 186..230 -- and the upper border at y 15
    # over a 10-row one -- 10..20 -- against a viewport of exactly 10..230
    # (`syRdpSetViewport(..., 10, 10, 310, 230)`).  So each band's outer edge
    # IS the active area's edge, to the row.
    #
    # At the strict 4/5 those two edges land at DS y 8 and 184, leaving 8 rows
    # of not-art at the top of the panel and 8 at the bottom -- on an N64 that
    # is overscan the television eats, on a DS panel it is a strip of fire
    # above the border and a bright strip below the copyright, which is
    # exactly what the owner reported.  Anchoring restores the source's own
    # relationship (band edge == active-area edge) on hardware that has no
    # overscan to hide it; it is derived from the viewport, not nudged to
    # taste.  Deriving `dst_y` from the band's own baked HEIGHT rather than
    # writing 0 and 157 keeps it true if the artwork or the ratio ever change.
    edge: str | None = None
    # P2-1L (8), the SAME ruling on the two remaining edges: which of this
    # placement's own FAR edges sit flush against the active area's, `"right"`
    # and/or `"bottom"`.  Unlike `edge` it moves nothing -- the placement keeps
    # its 4/5 origin, so every discrete sprite composited on top of it stays
    # registered exactly where it was -- and only grows the destination to the
    # panel edge.
    #
    # The VS rules screen's yellow menu-name plaque is what forces it.  Its
    # three pieces are `gDPFillRectangle(225, 143, 310, 230)`
    # (mnvsmode.c:916) and two `llMNCommonDecalPaperSprite` at (225,56) and
    # (140,143) (:2963/:2971), each 85x87 -- so the assembly's right column is
    # 309/310 and its bottom row 229/230 against a viewport of exactly
    # 10..310 x 10..230 (`syRdpSetViewport`).  Both ARE the active area's own
    # edges, the same relationship (f2) found in the title's bands.  At the
    # strict 4/5 they land at DS x 248 and y 183, leaving a 7 px strip of
    # collage down the right of the plaque and an 8 px one under it -- measured
    # on the shipped bake, yellow bbox x 113..248 y 46..183 -- which is exactly
    # the owner's "stops short of the corner".
    #
    # Deriving the growth from DS_SCREEN_W/H rather than writing `dest=(76,78)`
    # keeps it true if the artwork or the ratio ever change, which is the same
    # reason (f2) derives its `dst_y` from the band's baked height.
    bleed: tuple[str, ...] = ()
    # `scale` overrides the frame's own 4/5 for this placement's ARTWORK, and
    # `centre_in` is the ratio whose footprint the smaller artwork is centred
    # inside, so the source's LAYOUT is untouched.  This is the P2-1f map-icon
    # split, reused: the four mode-select icons come down to 5/8 because the
    # bright twin of each has to fit one 32x32 OBJ cell, and a bright icon that
    # was a different size from the dark one it replaces would read as a jump.
    scale: tuple[int, int] | None = None
    centre_in: tuple[int, int] | None = None
    # P2-1j.  THE IA COMBINER IS A LERP, NOT A MODULATE, and the option tab is
    # the asset that forces the distinction.  `lbCommonPrepSObjAttr` gives an
    # IA sprite `colour = (PRIMITIVE - ENVIRONMENT) * TEXEL0 + ENVIRONMENT`
    # (lbcommon.c:2598), so a draw site that sets BOTH colours -- every VS-menu
    # button state (`mnVSModeUpdateButton`, mnvsmode.c:231) and the CSS locked
    # slot's question mark (mnplayersvs.c:2437) -- paints a two-colour RAMP
    # across the sprite's intensity.  `tint` alone is the PRIMITIVE; `env` is
    # the other end, and setting it switches this placement to the lerp.
    #
    # NOTE the source's own struct spells the pair the other way round: the
    # `SYColorRGBPair` field named `prim` is assigned to `sobj->envcolor` and
    # the one named `env` to `sobj->sprite.red/green/blue`, so the RDP ENV is
    # the pair's `prim` field.  The values below are in RDP terms.
    env: tuple[int, int, int] | None = None
    # A NOISE-dithered draw, as an expected value.  `mnPlayersVSPortraitProcDisplay`
    # (mnplayersvs.c:361) sets `colour = (NOISE - TEXEL0) * PRIMITIVE + TEXEL0`
    # with PRIMITIVE = 0x30 grey, which is the locked-fighter silhouette's
    # static-television look.  A DS bitmap has no per-frame noise source, so the
    # bake ships E[colour] over a uniform NOISE -- `TEXEL0 + (128 - TEXEL0) *
    # k / 255` -- which is the same mean brightness with the per-frame grain
    # removed.  `noise` is that k.
    noise: int | None = None
    # A flat rectangle rather than a sprite: `gDPFillRectangle` in the source's
    # own frame, with `symbol` left empty.  The VS menu's menu-name plate is
    # one (mnvsmode.c:916: prim A0/78/14 alpha E6 over 225,143..310,230).
    fill: tuple[int, int, int, int] | None = None
    size: tuple[int, int] | None = None
    # A CI sprite drawn through a DIFFERENT palette, by its reloc symbol.  The
    # player panel is one card sprite and eight palettes (see `lut_override`).
    lut_symbol: str | None = None
    # P3: a WORD set in the source's own menu font (MNCommonFonts, the stage
    # select's name font) rather than a sprite, with `symbol` left empty, for
    # the wireless labels the source never had.  `text_scale` is the integer
    # pixel replication applied to the 5-row glyphs before the frame's 4/5.
    text: str | None = None
    text_scale: int = 1
    # P4: drop the sprite's fully transparent right-hand columns before it is
    # placed. Lossless (those texels show what is under them either way); a
    # Remix name texture can carry such padding past the card it is drawn on
    # (EXTRA's Meta Knight: 72 wide, ink through column 62, on a 66-wide card).
    trim_clear: bool = False
    # P5: centre the placed artwork inside the source-frame span
    # [x, x + centre_width] instead of starting it at x (a composed name on the
    # stage select's plate, whose width is only known once the font is read).
    centre_width: int | None = None


# The menu font's glyphs by character, filled once convert_font has run.
TEXT_GLYPHS: dict[str, "Glyph"] = {}


def text_raster(part: Placement) -> list[list[tuple[int, int, int, int]]]:
    """A Placement.text word as RGBA: the I4 glyphs' intensity is the alpha
    and the tint the colour (an I sprite through spDraw's PRIMITIVE combiner),
    one blank column between glyphs and four for a space, replicated
    `text_scale` times on both axes."""
    if not TEXT_GLYPHS:
        raise ConvertError("text placement before the font was converted")
    tint = part.tint if part.tint is not None else (0, 0, 0)
    columns: list[list[int]] = []
    height = max(glyph.height for glyph in TEXT_GLYPHS.values())
    for index, char in enumerate(part.text):
        if char == " ":
            columns.extend([[0] * height for _ in range(4)])
            continue
        glyph = TEXT_GLYPHS.get(char)
        if glyph is None:
            raise ConvertError(f"{part.text!r}: no menu-font glyph for {char!r}")
        if index != 0:
            columns.append([0] * height)
        for x in range(glyph.width):
            columns.append([glyph.pixels[y][x] if y < glyph.height else 0
                            for y in range(height)])
    scale = max(1, part.text_scale)
    rows = []
    for y in range(height * scale):
        row = []
        for column in columns:
            value = column[y // scale]
            row.extend([(tint[0], tint[1], tint[2], value)] * scale)
        rows.append(row)
    return rows


# The surfaces place the same artwork many times over (a portrait in every
# state of every panel): each placement is decoded and scaled once. A
# placement names its file (o2r) and is frozen, the offsets are numbers, and
# the rasters that come back are only read (composite writes a canvas of its
# own), so a repeat gets the very raster a fresh decode would make.
_PLACED: dict = {}


def place_raster(fileobj: RelocFile | None, part: Placement, offset: int,
                 lut_offset: int | None = None
                 ) -> tuple[int, int, list[list[tuple[int, int, int, int]]]]:
    """place_raster_once, once per (placement, file, offsets)."""
    key = (part, None if fileobj is None else part.o2r, offset, lut_offset)
    placed = _PLACED.get(key)
    if placed is None:
        placed = _PLACED[key] = place_raster_once(fileobj, part, offset, lut_offset)
    return placed


def place_raster_once(fileobj: RelocFile | None, part: Placement, offset: int,
                      lut_offset: int | None = None
                      ) -> tuple[int, int, list[list[tuple[int, int, int, int]]]]:
    """One placement decoded, combined and scaled to the DS frame's 4/5.

    Decoded with a NEUTRAL primitive so what comes back is TEXEL0 itself; the
    real primitive is applied once here.  Feeding the tint into the decoder
    instead would modulate twice for any sprite whose container carries a
    non-white primitive of its own.
    """
    if part.fill is not None:
        if part.size is None:
            raise ConvertError("a fill placement needs its own size")
        red, green, blue, alpha = part.fill
        combined = [[(red, green, blue, alpha)] * part.size[0]
                    for _ in range(part.size[1])]
    elif part.text is not None:
        combined = text_raster(part)
    else:
        period_s = part.period[0] if part.period is not None else None
        sprite, raster = decode_sprite_raster(fileobj, part.symbol, offset,
                                              (255, 255, 255), alpha_ramp=True,
                                              width_override=period_s,
                                              lut_override=lut_offset)
        if part.trim_clear:
            width = len(raster[0])
            while width > 1 and not any(row[width - 1][3] for row in raster):
                width -= 1
            raster = [row[:width] for row in raster]
        prim = part.tint if part.tint is not None else (sprite.red,
                                                        sprite.green,
                                                        sprite.blue)
        combined = []
        for row in raster:
            out = []
            for (r, g, b, a) in row:
                if part.flat:
                    out.append((prim[0], prim[1], prim[2],
                                (a * part.alpha) // 255))
                elif part.noise is not None:
                    # E[(NOISE - TEXEL0) * k + TEXEL0] over a uniform NOISE.
                    k = part.noise
                    out.append((r + (((128 - r) * k) // 255),
                                g + (((128 - g) * k) // 255),
                                b + (((128 - b) * k) // 255),
                                (a * part.alpha) // 255))
                elif part.env is not None:
                    # colour = (PRIM - ENV) * TEXEL0 + ENV.  The neutral decode
                    # above leaves r == g == b == the texel's own intensity, so
                    # one channel is the lerp parameter for all three.
                    env = part.env
                    out.append((env[0] + (((prim[0] - env[0]) * r) // 255),
                                env[1] + (((prim[1] - env[1]) * r) // 255),
                                env[2] + (((prim[2] - env[2]) * r) // 255),
                                (a * part.alpha) // 255))
                else:
                    out.append(((r * prim[0]) // 255, (g * prim[1]) // 255,
                                (b * prim[2]) // 255, (a * part.alpha) // 255))
            combined.append(out)
    src_w = len(combined[0])
    src_h = len(combined)
    if part.tile is not None:
        # Repeat at the RDP's own wrap period on each axis the source wraps;
        # an axis the source clamps (maskt == 0 on both decal bars) keeps the
        # texture's own extent and simply stops.
        tile_w, tile_h = part.tile
        wrap_s = part.period[0] if part.period is not None else src_w
        wrap_t = part.period[1] if part.period is not None else src_h
        # Where texture texel (0,0) sits, in the source frame: the placement's
        # own origin unless the rect was widened past it (see `tile_anchor`).
        anchor_x, anchor_y = (part.tile_anchor if part.tile_anchor is not None
                              else (part.x, part.y))
        phase_x = part.x - anchor_x
        phase_y = part.y - anchor_y
        tiled = []
        for y in range(tile_h):
            sy = ((y + phase_y) % wrap_t) if wrap_t else (y + phase_y)
            if not (0 <= sy < src_h):
                tiled.append([(0, 0, 0, 0)] * tile_w)
                continue
            row = combined[sy]
            out_row = []
            for x in range(tile_w):
                sx = ((x + phase_x) % wrap_s) if wrap_s else (x + phase_x)
                out_row.append(row[sx] if (0 <= sx < src_w) else (0, 0, 0, 0))
            tiled.append(out_row)
        combined = tiled
        src_w, src_h = tile_w, tile_h
    if part.dest is not None:
        width, height = part.dest
    else:
        num, den = part.scale if part.scale is not None else FRAME_SCALE
        width = max(1, (src_w * num + den // 2) // den)
        height = max(1, (src_h * num + den // 2) // den)
    left = part.x - (src_w // 2) if part.centred else part.x
    top = part.y - (src_h // 2) if part.centred else part.y
    dst_x = frame_pos(left)
    dst_y = frame_pos(top)
    if part.centre_width is not None:
        dst_x += (frame_pos(left + part.centre_width) - dst_x - width) // 2
    if part.centre_in is not None:
        # Keep the source's own footprint on the screen and put the smaller
        # artwork in the middle of it, so only the drawing shrinks.
        cnum, cden = part.centre_in
        foot_w = max(1, (src_w * cnum + cden // 2) // cden)
        foot_h = max(1, (src_h * cnum + cden // 2) // cden)
        dst_x += (foot_w - width) // 2
        dst_y += (foot_h - height) // 2
    if part.edge is not None:
        # P2-1k (f2).  The panel edge replaces the source's own viewport inset
        # on this axis; see `Placement.edge`.
        if part.edge == "top":
            dst_y = 0
        elif part.edge == "bottom":
            dst_y = DS_SCREEN_H - height
        else:
            raise ConvertError(
                f"{part.symbol}: edge must be 'top' or 'bottom', "
                f"not {part.edge!r}")
    for side in part.bleed:
        # P2-1L (8).  The far edge reaches the panel; the origin does not move.
        if side == "right":
            width = max(width, DS_SCREEN_W - dst_x)
        elif side == "bottom":
            height = max(height, DS_SCREEN_H - dst_y)
        else:
            raise ConvertError(
                f"{part.symbol}: bleed must be 'right' or 'bottom', "
                f"not {side!r}")
    return (dst_x, dst_y, box_scale(combined, width, height))


@dataclass(frozen=True)
class SurfaceSpec:
    token: str
    parts: tuple[Placement, ...]
    # The field the surface is composited over, or None to keep alpha keyed.
    # An opaque field makes the result opaque, which lets the runtime DMA whole
    # rows instead of testing every texel.
    background: tuple[int, int, int] | None = None
    # A surface the runtime keeps in RAM so it can be toggled without a NitroFS
    # read. Exactly one element needs it -- PRESS START blinks -- and the
    # manifest sizes the runtime's single cache buffer from this flag, so a
    # second cacheable surface costs .bss rather than silently overflowing.
    cacheable: bool = False
    # P2-1j.  WHAT THIS SURFACE SITS ON, composited first and then cropped away
    # to the bounding box of `parts` alone.
    #
    # It exists so a surface the runtime RE-BLITS can be OPAQUE.  A VS-menu
    # button changes state under the cursor, and a keyed re-blit would leave
    # the previous state's antialiased edge behind -- the tab's rounded caps
    # carry an alpha ramp, and a 1-bit DS texel cannot erase what it does not
    # cover.  Baking the artwork that is underneath INTO the button makes every
    # texel opaque, so a state change is a whole-row DMA that overwrites the
    # old state exactly, with no runtime memory of what was there.
    under: tuple[Placement, ...] = ()
    # P2-1k.  AN EXPLICIT CANVAS in the source's own frame, `(x, y, w, h)`,
    # replacing the union-of-placements box.
    #
    # It exists because "overwrites the old state exactly" is only true when
    # every state of the same element has the SAME box, and deriving the box
    # from each variant's own contents silently breaks that.  The character
    # select already shipped that bug: `CSS_PANEL_*_NA` came out 53x74 (its
    # shutter doors are 92 source rows) while the MAN/COM variants came out
    # 53x73 (the card is 91), so re-occupying an empty slot left one stale row
    # of door art under the new panel.  A declared box makes the invariant a
    # bake-time fact -- and `convert_surface` REFUSES a placement that escapes
    # it, so the wrong form cannot be written rather than merely avoided.
    box: tuple[int, int, int, int] | None = None
    # 2026-10-12. WHAT A KEYED SURFACE'S EDGES BLEND INTO: composited beneath
    # `under` and `parts` for colour only, while the alpha key stays theirs.
    # The stage select's foreground copy of its labels and plaque sits on BG3
    # in front of the 3D preview, which passes between the source's
    # wallpapers and its labels; matted on the stone, its antialiased edges
    # match the BG2 copy wherever no model is behind them.
    matte: tuple[Placement, ...] = ()


def convert_surface(cache: dict[str, RelocFile], offsets: dict[str, int],
                    repo_root: Path, spec: SurfaceSpec) -> Surface:
    """Composite one surface: the union of its placements, resolved offline.

    The canvas is the union bounding box of the placements, clipped to the DS
    screen -- so nothing bakes a margin of flat backdrop that main BG palette
    entry 0 already paints for free, and the title's emblem keeps the same
    right-edge clip the source's own 320-wide frame gives it.

    Compositing HERE rather than at runtime is what makes the emblem's 0x4C
    primitive alpha and every antialiased sprite edge survive the trip: the DS
    bitmap the result lands in carries one alpha bit per texel, so a blend
    performed on the console would have nothing to blend with.
    """
    def place_all(parts: tuple[Placement, ...]) -> list:
        out = []
        for part in parts:
            if (part.fill is not None) or (part.text is not None):
                out.append(place_raster(None, part, 0))
                continue
            if part.symbol not in offsets:
                raise ConvertError(
                    f"{part.symbol} missing from include/reloc_data.h and "
                    "reloc_data.us.h")
            if part.o2r not in cache:
                cache[part.o2r] = RelocFile(o2r_path(repo_root, part.o2r))
            lut = None
            if part.lut_symbol is not None:
                if part.lut_symbol not in offsets:
                    raise ConvertError(
                        f"{part.lut_symbol} missing from reloc_data")
                lut = offsets[part.lut_symbol]
            out.append(place_raster(cache[part.o2r], part,
                                    offsets[part.symbol], lut))
        return out

    placed = place_all(spec.parts)
    beneath = place_all(spec.under)

    if placed:
        content_left = min(x for x, _, _ in placed)
        content_top = min(y for _, y, _ in placed)
        content_right = max(x + len(raster[0]) for x, _, raster in placed)
        content_bottom = max(y + len(raster) for _, y, raster in placed)
    elif spec.box is not None:
        # P2-1N: a state with NO placements is a legitimate base-only render
        # (CSS_READY_OFF -- the blink's dark phase re-blits the base inside
        # the declared box). Content bounds are the box itself, expressed in
        # the SAME frame-converted space placed bounds live in.
        content_left = frame_pos(spec.box[0])
        content_top = frame_pos(spec.box[1])
        content_right = content_left + max(
            1, (spec.box[2] * FRAME_SCALE[0] + FRAME_SCALE[1] // 2) //
            FRAME_SCALE[1])
        content_bottom = content_top + max(
            1, (spec.box[3] * FRAME_SCALE[0] + FRAME_SCALE[1] // 2) //
            FRAME_SCALE[1])
    else:
        raise ValueError(f"{spec.token}: empty parts need a declared box")
    if spec.box is not None:
        # A DECLARED canvas: every variant of the same element gets the same
        # rectangle, so a re-blit overwrites the previous state exactly.  The
        # declaration is checked against what actually landed, because a box
        # that silently CROPS a state is the same defect it exists to prevent.
        box_x, box_y, box_w, box_h = spec.box
        left = frame_pos(box_x)
        top = frame_pos(box_y)
        right = left + max(1, (box_w * FRAME_SCALE[0] + FRAME_SCALE[1] // 2) //
                           FRAME_SCALE[1])
        bottom = top + max(1, (box_h * FRAME_SCALE[0] + FRAME_SCALE[1] // 2) //
                           FRAME_SCALE[1])
        if ((content_left < left) or (content_top < top) or
                (content_right > right) or (content_bottom > bottom)):
            raise ConvertError(
                f"{spec.token}: a placement escapes the declared box -- "
                f"content ({content_left},{content_top}).."
                f"({content_right},{content_bottom}) against box "
                f"({left},{top})..({right},{bottom}). Widen `box`, or the "
                "surface would crop one of its own states.")
    else:
        left, top = content_left, content_top
        right, bottom = content_right, content_bottom
    left = max(left, 0)
    top = max(top, 0)
    right = min(right, DS_SCREEN_W)
    bottom = min(bottom, DS_SCREEN_H)
    width = right - left
    height = bottom - top
    if (width <= 0) or (height <= 0):
        raise ConvertError(f"{spec.token}: composites to an empty canvas")
    # A SURFACE ORIGIN IS NEVER NEGATIVE, and the runtime relies on it: its
    # erase path clamps a negative x to 0 without shortening the run, which
    # would spill the field colour past the surface's right edge.  The clamps
    # above already guarantee this; asserting it is what keeps a future change
    # to them from turning a bake into a drawing bug nobody looks for.
    if (left < 0) or (top < 0):
        raise ConvertError(
            f"{spec.token}: origin ({left},{top}) is off the top-left of the "
            "screen; the runtime's erase path assumes a non-negative origin")

    field = spec.background

    def composite(layers: list) -> list:
        canvas = [[(field[0], field[1], field[2], 255) if field is not None
                   else (0, 0, 0, 0) for _ in range(width)]
                  for _ in range(height)]
        for x0, y0, raster in layers:
            for sy, row in enumerate(raster):
                dy = y0 + sy - top
                if (dy < 0) or (dy >= height):
                    continue
                target = canvas[dy]
                for sx, (r, g, b, a) in enumerate(row):
                    if a == 0:
                        continue
                    dx = x0 + sx - left
                    if (dx < 0) or (dx >= width):
                        continue
                    if a == 255:
                        target[dx] = (r, g, b, 255)
                        continue
                    dr, dg, db, da = target[dx]
                    inv = 255 - a
                    out_a = a + ((da * inv) // 255)
                    if out_a == 0:
                        target[dx] = (0, 0, 0, 0)
                        continue
                    target[dx] = (
                        ((r * a) + ((dr * da * inv) // 255)) // out_a,
                        ((g * a) + ((dg * da * inv) // 255)) // out_a,
                        ((b * a) + ((db * da * inv) // 255)) // out_a,
                        out_a)
        return canvas

    canvas = composite(beneath + placed)
    if spec.matte:
        # The key is the surface's own coverage; the colour under it is the
        # surface composited over the matte.
        colour = composite(place_all(spec.matte) + beneath + placed)
        for y in range(height):
            for x in range(width):
                if canvas[y][x][3] >= 128:
                    r, g, b, _ = colour[y][x]
                    canvas[y][x] = (r, g, b, 255)
                else:
                    canvas[y][x] = (0, 0, 0, 0)

    texels = [0] * (width * height)
    opaque = True
    for y in range(height):
        for x in range(width):
            texel = rgba8_to_ds(*canvas[y][x])
            texels[y * width + x] = texel
            if texel == 0:
                opaque = False
    sites = {
        part.symbol: (x0, y0, len(raster[0]), len(raster))
        for part, (x0, y0, raster) in zip(spec.parts, placed)
    }
    rects = [(x0 - left, y0 - top, len(raster[0]), len(raster))
             for x0, y0, raster in placed]
    return Surface(spec.token, spec.token, width, height, left, top, opaque,
                   texels, sites, rects)


# ---------------------------------------------------------------------------
# Pack + manifest
# ---------------------------------------------------------------------------

PACK_VERSION = 1


def fnv1a32(data: bytes) -> int:
    h = 0x811C9DC5
    for byte in data:
        h ^= byte
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def build_pack(glyphs: list[Glyph], images: list[Image]
               ) -> tuple[bytes, list[tuple[str, int, int]]]:
    """Glyph cells first (byte per texel), then image cells (halfword each)."""
    blob = bytearray()
    for glyph in glyphs:
        cell = bytearray(GLYPH_CELL_W * GLYPH_CELL_H)
        for y, row in enumerate(glyph.pixels):
            for x, value in enumerate(row):
                cell[y * GLYPH_CELL_W + x] = value
        blob += cell
    # Halfword alignment for the image block; the runtime DMAs it as words.
    while len(blob) % 4:
        blob.append(0)
    image_table = []
    for image in images:
        offset = len(blob)
        for texel in image.texels:
            blob += struct.pack("<H", texel)
        image_table.append((image.name, offset, len(blob) - offset))
    return bytes(blob), image_table


def build_surface_pack(surfaces: list[Surface]
                       ) -> tuple[bytes, list[tuple[str, int, int, int]]]:
    """A SEPARATE blob from the OBJ pack, and that is the point.

    `ndsUiKitEnter` reads and hashes the whole OBJ pack on every screen entry,
    so a backdrop living in it would cost every screen the bytes of a screen it
    does not show.  Surfaces are streamed individually by index instead: the
    title reads its own set, the two collage screens read one surface, and the
    character/stage selects read none.  Each entry carries its own FNV-1a so a
    single blit is verifiable on its own rather than only in aggregate.
    """
    blob = bytearray()
    table: list[tuple[str, int, int, int]] = []
    for surface in surfaces:
        offset = len(blob)
        for texel in surface.texels:
            blob += struct.pack("<H", texel)
        payload = bytes(blob[offset:])
        table.append((surface.name, offset, len(payload), fnv1a32(payload)))
    return bytes(blob), table


def emit_manifest(path: Path, glyphs: list[Glyph], images: list[Image],
                  image_table: list[tuple[str, int, int]],
                  pack: bytes, surfaces: list[Surface],
                  surface_table: list[tuple[str, int, int, int]],
                  surface_pack: bytes,
                  net_images: list[Image] | None = None,
                  net_table: list[tuple[str, int, int]] | None = None,
                  net_pack: bytes = b"") -> None:
    lines = [
        "/* GENERATED by scripts/menus/generate_mn_ui_kit.py -- do not edit. */",
        "#ifndef NDS_MN_UI_KIT_GENERATED_INC",
        "#define NDS_MN_UI_KIT_GENERATED_INC",
        "",
        f"#define NDS_MN_UI_KIT_PACK_VERSION {PACK_VERSION}u",
        f"#define NDS_MN_UI_KIT_PACK_BYTES {len(pack)}u",
        f"#define NDS_MN_UI_KIT_PACK_FNV32 0x{fnv1a32(pack):08x}u",
        f"#define NDS_MN_UI_KIT_GLYPH_COUNT {len(glyphs)}u",
        f"#define NDS_MN_UI_KIT_GLYPH_CELL_W {GLYPH_CELL_W}u",
        f"#define NDS_MN_UI_KIT_GLYPH_CELL_H {GLYPH_CELL_H}u",
        (f"#define NDS_MN_UI_KIT_GLYPH_BLOCK_BYTES "
         f"{len(glyphs) * GLYPH_CELL_W * GLYPH_CELL_H}u"),
        f"#define NDS_MN_UI_KIT_IMAGE_COUNT {len(images)}u",
        "",
        "/* One row per glyph, in mnMapsGetCharacterID order (A..Z ' % .).",
        " * Marked unused because the demo translation unit includes this file",
        " * for the image indices alone. */",
        "static const NdsUiKitGlyphMetric kNdsUiKitGlyphMetrics"
        "[NDS_MN_UI_KIT_GLYPH_COUNT] __attribute__((unused)) = {",
    ]
    for glyph in glyphs:
        lines.append(f"    {{ {glyph.width}u, {glyph.height}u }}, "
                     f"/* {glyph.name} */")
    lines.append("};")
    lines.append("")
    lines.append("/* Image cells, already in DS BGR5551 with bit 15 = opaque. */")
    lines.append("static const NdsUiKitImageMetric kNdsUiKitImageMetrics"
                 "[NDS_MN_UI_KIT_IMAGE_COUNT] __attribute__((unused)) = {")
    for image, (name, offset, size) in zip(images, image_table):
        lines.append(
            f"    {{ {offset}u, {size}u, {image.cell_w}u, {image.cell_h}u, "
            f"{image.src_w}u, {image.src_h}u }}, /* {name} */")
    lines.append("};")
    lines.append("")
    for index, image in enumerate(images):
        lines.append(f"#define NDS_MN_UI_KIT_IMAGE_{image.token} {index}u")
    lines.append("")
    if net_images:
        lines.append("/* P3: the networked character select's 2P-4P player art, a pack")
        lines.append(" * of its own (menus/mn_ui_kit_net.bin) loaded over images that")
        lines.append(" * screen never draws (ndsUiKitLoadNetPlayerImages). Its ids")
        lines.append(" * continue after the resident images. */")
        lines.append(f"#define NDS_MN_UI_KIT_NET_PACK_BYTES {len(net_pack)}u")
        lines.append(f"#define NDS_MN_UI_KIT_NET_PACK_FNV32 "
                     f"0x{fnv1a32(net_pack):08x}u")
        lines.append(f"#define NDS_MN_UI_KIT_NET_IMAGE_COUNT {len(net_images)}u")
        lines.append("static const NdsUiKitImageMetric kNdsUiKitNetImageMetrics"
                     "[NDS_MN_UI_KIT_NET_IMAGE_COUNT] __attribute__((unused)) = {")
        for image, (name, offset, size) in zip(net_images, net_table):
            lines.append(
                f"    {{ {offset}u, {size}u, {image.cell_w}u, {image.cell_h}u, "
                f"{image.src_w}u, {image.src_h}u }}, /* {name} */")
        lines.append("};")
        lines.append("")
        for index, image in enumerate(net_images):
            lines.append(f"#define NDS_MN_UI_KIT_IMAGE_{image.token} "
                         f"{len(images) + index}u")
        lines.append("")
    lines.append(f"#define NDS_MN_UI_KIT_SURFACE_PACK_BYTES "
                 f"{len(surface_pack)}u")
    lines.append(f"#define NDS_MN_UI_KIT_SURFACE_COUNT {len(surfaces)}u")
    lines.append(f"#define NDS_MN_UI_KIT_SURFACE_MAX_ROW_BYTES "
                 f"{max((s.width * 2 for s in surfaces), default=0)}u")
    lines.append(f"#define NDS_MN_UI_KIT_SURFACE_MAX_BYTES "
                 f"{max((s.width * s.height * 2 for s in surfaces), default=0)}u")
    cacheable = [spec.token for spec in SURFACE_SOURCES if spec.cacheable]
    lines.append(f"#define NDS_MN_UI_KIT_SURFACE_CACHE_BYTES "
                 f"{max((s.width * s.height * 2 for s in surfaces
                        if s.token in cacheable), default=0)}u")
    # The character select's resident card copies (nds_menu_shell_css.c's
    # door underlay) hold its largest gate surface: the P4 select's cards
    # are scaled.
    lines.append(f"#define NDS_MN_UI_KIT_CSS_GATE_MAX_BYTES "
                 f"{max((s.width * s.height * 2 for s in surfaces
                        if s.token.startswith('CSS_GATE')), default=0)}u")
    # The buffer a card is read into while the menu runs on (sCssCard): the
    # largest of the VS, 1P and bonus selects.
    lines.append(f"#define NDS_MN_UI_KIT_CSS_CARD_MAX_BYTES "
                 f"{max((s.width * s.height * 2 for s in surfaces
                        if s.token.startswith(('CSS_GATE', 'ONEP_P4_GATE', 'BONUS_P4_GATE'))),
                        default=0)}u")
    lines.append("")
    lines.append("/* Backdrop surfaces, DS BGR5551, drawn into the main BG2 "
                 "bitmap. */")
    lines.append("static const NdsUiKitSurfaceMetric kNdsUiKitSurfaceMetrics"
                 "[NDS_MN_UI_KIT_SURFACE_COUNT] __attribute__((unused)) = {")
    for surface, (name, offset, size, hash32) in zip(surfaces, surface_table):
        lines.append(
            f"    {{ {offset}u, {size}u, {surface.width}u, {surface.height}u, "
            f"{surface.dst_x}, {surface.dst_y}, "
            f"{1 if surface.opaque else 0}u, 0x{hash32:08x}u }}, /* {name} */")
    lines.append("};")
    lines.append("")
    for index, surface in enumerate(surfaces):
        lines.append(
            f"#define NDS_MN_UI_KIT_SURFACE_{surface.token} {index}u")
    lines.append("")
    lines.append("/* P2-1k (d) -- the rows the title's pop animation owns, i.e.")
    lines.append(" * below the border band and above the copyright band. Both")
    lines.append(" * bands are (f2)-anchored static art the animation must")
    lines.append(" * never erase; see title_anim_band(). */")
    anim_top, anim_bottom = title_anim_band(surfaces)
    lines.append(f"#define NDS_MN_UI_KIT_TITLE_ANIM_TOP {anim_top}")
    lines.append(f"#define NDS_MN_UI_KIT_TITLE_ANIM_BOTTOM {anim_bottom}")
    lines.append("")
    lines.append("/* P2-1i -- mnTitleMakeFire's thirty states, tiled into the")
    lines.append(" * BG3 bitmap. A frame is selected by the affine reference")
    lines.append(" * point alone; PA/PD are the hardware upscale. */")
    lines.append(f"#define NDS_MN_UI_KIT_FIRE_FRAMES {FIRE_FRAMES}u")
    lines.append(f"#define NDS_MN_UI_KIT_FIRE_CELL_W {FIRE_CELL_W}u")
    lines.append(f"#define NDS_MN_UI_KIT_FIRE_CELL_H {FIRE_CELL_H}u")
    lines.append(f"#define NDS_MN_UI_KIT_FIRE_COLS {FIRE_COLS}u")
    lines.append(f"#define NDS_MN_UI_KIT_FIRE_PA {FIRE_PA}")
    lines.append(f"#define NDS_MN_UI_KIT_FIRE_PD {FIRE_PD}")
    lines.append("")
    # P2-1i -- the main menu's four entry sites, taken from where the DARK
    # twins actually landed inside MODE_SELECT. The runtime draws the bright
    # icon at exactly these pixels, so lighting an entry up is a recolour in
    # place; the order is mnModeSelectOption order, which is also the order
    # NDS_MN_UI_KIT_IMAGE_MODE_ICON_1P..DATA are packed in.
    mode_select = next((s for s in surfaces if s.token == "MODE_SELECT"), None)
    if mode_select is not None:
        icons = ("llMNMainControllerIconDarkSprite",
                 "llMNMainConsoleIconDarkSprite",
                 "llMNMainSettingsIconDarkSprite",
                 "llMNMainDataIconDarkSprite")
        missing = [s for s in icons if s not in mode_select.sites]
        if missing:
            raise ConvertError(
                f"MODE_SELECT is missing entry-icon sites: {missing}")
        lines.append("/* P2-1i -- {x, y} of each main-menu entry icon, in DS")
        lines.append(" * screen pixels, as the dark twin was composited. */")
        lines.append("#define NDS_MN_UI_KIT_MODE_ENTRY_COUNT "
                     f"{len(icons)}u")
        rows = ", ".join(
            "{ %d, %d }" % (mode_select.sites[s][0], mode_select.sites[s][1])
            for s in icons)
        lines.append("static const s16 kNdsUiKitModeEntrySite"
                     "[NDS_MN_UI_KIT_MODE_ENTRY_COUNT][2] "
                     "__attribute__((unused)) = {")
        lines.append(f"    {rows},")
        lines.append("};")
        lines.append("")
    atlas = next((s for s in surfaces if s.token == "VSREC_ATLAS"), None)
    if atlas is not None:
        # P7 U9 -- the VS Record atlas's rectangles, as they landed, and the
        # screen's unsorted fighter order (the select grid's).
        if len(atlas.rects) != len(VSREC_ATLAS_NAMES):
            raise ConvertError("VSREC_ATLAS: rects and names disagree")
        lines.append("/* P7 U9 -- {x, y, w, h} of each VS Record atlas part, "
                     "relative to")
        lines.append(" * NDS_MN_UI_KIT_SURFACE_VSREC_ATLAS's origin. */")
        lines.append(f"#define NDS_MN_UI_KIT_VSREC_RECT_COUNT "
                     f"{len(atlas.rects)}u")
        lines.append(f"#define NDS_MN_UI_KIT_VSREC_ICON {VSREC_ICON}u")
        lines.append(f"#define NDS_MN_UI_KIT_VSREC_SELS {VSREC_SELS}u")
        lines.append(f"#define NDS_MN_UI_KIT_VSREC_PORTRAIT_X "
                     f"{VSREC_PORTRAIT_XY[0]}")
        lines.append(f"#define NDS_MN_UI_KIT_VSREC_PORTRAIT_Y "
                     f"{VSREC_PORTRAIT_XY[1]}")
        for index, name in enumerate(VSREC_ATLAS_NAMES):
            lines.append(f"#define NDS_MN_UI_KIT_VSREC_RECT_{name} {index}u")
        lines.append("static const u8 kNdsUiKitVsrecRects"
                     "[NDS_MN_UI_KIT_VSREC_RECT_COUNT][4] "
                     "__attribute__((unused)) = {")
        for (x, y, w, h), name in zip(atlas.rects, VSREC_ATLAS_NAMES):
            lines.append(f"    {{ {x}u, {y}u, {w}u, {h}u }}, /* {name} */")
        lines.append("};")
        order = vsrec_order()
        lines.append(f"#define NDS_MN_UI_KIT_VSREC_ORDER_COUNT {len(order)}u")
        lines.append("static const u8 kNdsUiKitVsrecOrder"
                     "[NDS_MN_UI_KIT_VSREC_ORDER_COUNT] "
                     "__attribute__((unused)) = {")
        lines.append("    " + ", ".join(f"{sel}u" for sel in order) + ",")
        lines.append("};")
        lines.append("")
    lines.append("#endif /* NDS_MN_UI_KIT_GENERATED_INC */")
    write_if_changed(path, "\n".join(lines) + "\n")


def write_if_changed(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() and path.read_text(errors="replace") == text:
        return
    path.write_text(text)


def write_bytes_if_changed(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() and path.read_bytes() == data:
        return
    path.write_bytes(data)


# ---------------------------------------------------------------------------

IMAGE_SOURCES = [
    # (o2r file, reloc_data.h symbol, NDS_MN_UI_KIT_IMAGE_<token>[, scale
    #  [, tint[, crop_rows[, env[, slice_cols]]]]])
    # `scale` is an exact (numerator, denominator); absent means 1:1.
    # `tint` is the (r, g, b) the SOURCE modulates an intensity sprite by at its
    # draw site; absent keeps the container's own primitive colour.
    # `slice_cols` is a DEST-space (x0, w) window taken after the scale, so a
    # sprite wider than a 64-texel OBJ cell can ship as abutting slices; see
    # `convert_image`.  New entries go at the END: the runtime indexes images
    # by position, so anything but an append renumbers every entry after it.
    # P2-1i. THE 1:1 HAND CURSORS ARE GONE, and their removal is the finding
    # behind owner note (3) rather than a saving. `mnmodeselect.c` contains no
    # cursor of any kind -- the entry it is on is shown by swapping to the
    # BRIGHT icon (:161 vs :213) -- and `mnvsmode.c` shows it by recolouring an
    # option tab (`mnVSModeUpdateButton`, :321). Neither screen has a hand, so
    # nothing sets its size; drawn at 1:1 in a layout scaled to 4/5 it came out
    # a fifth too large for everything around it. Both screens now point the
    # same 4/5 hand the character select uses (CSS_CURSOR_POINT below), which
    # is the only hand the source draws anywhere in this shell
    # (mnplayersvs.c:1723). That frees the 6,144 bytes of main OBJ the four
    # mode-select icons below need.
    # P2-1L (5). THE TWO FIGHTER PORTRAITS ARE GONE FROM THE OBJ PACK. P2-1e
    # brought them down to 32/45 so a 45x43 sprite would land in a 32x32 cell
    # rather than a 64x64 one, and that is exactly what stopped them filling
    # the 4/5 box the backdrop draws behind them (see `CSS_PORTRAIT_SYMBOL`).
    # They are composited into `CSS_SCREEN` at the frame's own 4/5 now, where
    # the cell size is not a constraint, and the 4,096 bytes the two cells held
    # pay for the stage-select cursor's own 4/5 in finding (6).
    # P2-1d. The menu font has NO digits: mnMapsGetCharacterID maps A-Z ' % .
    # and nothing else, and '0'-'9' are the source's kerning ESCAPES, which
    # advance the cursor by their digit value and draw nothing (mnmaps.c:308).
    # So every number the VS rules screen shows -- the time limit, the stock
    # count -- has to come from the same place the original got it: MNCommon's
    # own digit sprites, which mnVSModeMakeNumber draws one SObj at a time
    # (mnvsmode.c:173).  They are 10x13, which does not fit the kit's 8-row
    # text cell, so they are baked as IMAGES and drawn as one OBJ per digit --
    # which is exactly the original's own structure.
    ("MNCommon", "llMNCommonDigit0Sprite", "DIGIT_0"),
    ("MNCommon", "llMNCommonDigit1Sprite", "DIGIT_1"),
    ("MNCommon", "llMNCommonDigit2Sprite", "DIGIT_2"),
    ("MNCommon", "llMNCommonDigit3Sprite", "DIGIT_3"),
    ("MNCommon", "llMNCommonDigit4Sprite", "DIGIT_4"),
    ("MNCommon", "llMNCommonDigit5Sprite", "DIGIT_5"),
    ("MNCommon", "llMNCommonDigit6Sprite", "DIGIT_6"),
    ("MNCommon", "llMNCommonDigit7Sprite", "DIGIT_7"),
    ("MNCommon", "llMNCommonDigit8Sprite", "DIGIT_8"),
    ("MNCommon", "llMNCommonDigit9Sprite", "DIGIT_9"),
    # SCBATTLE_TIMELIMIT_INFINITE draws this instead of a number
    # (mnvsmode.c:1206).
    ("MNCommon", "llMNCommonInfinitySprite", "INFINITY"),
    # ---- P2-1e, the character-select screen. -----------------------------
    # P2-1L (9) EVICTED `PORTRAIT_LOCKED` (2,048 B), the eviction candidate
    # `docs/archive/p2/P2-1c-vram-map.md` named at P2-1j.  Its last consumer was the
    # stage select's preview placeholder; the preview is the stage's own
    # background art now, and every remaining draw of
    # `llMNPlayersPortraitsPortraitQuestionMarkSprite` -- the CSS locked stack
    # and the stage select's locked cells -- is a SURFACE placement, which
    # needs no OBJ cell at all.
    # THE THREE CURSOR STATES.  mnPlayersVSUpdateCursor indexes exactly these
    # three sprites by cursor_status (mnplayersvs.c:1723): Pointer=0, Grab=1,
    # Hover=2.  They are baked at the 4/5 frame ratio because the CSS hand has
    # to read as a hand ON a 32 px portrait cell; the unscaled pair above stays
    # untouched because P2-1d's mode-select and VS screens draw it at 1:1 and
    # their cursor offsets are tuned to that cell.
    ("MNPlayersCommon", "llMNPlayersCommonCursorHandPointSprite",
     "CSS_CURSOR_POINT", (4, 5)),
    ("MNPlayersCommon", "llMNPlayersCommonCursorHandGrabSprite",
     "CSS_CURSOR_GRAB", (4, 5)),
    ("MNPlayersCommon", "llMNPlayersCommonCursorHandHoverSprite",
     "CSS_CURSOR_HOVER", (4, 5)),
    # mnPlayersVSUpdateCursor appends this tag to the hand on every cursor
    # state.  Single-console P2 has exactly the source player-0 cursor, so bake
    # its source PRIM/ENV pair into the IA artwork AOT; P3 wireless owns the
    # 2P/3P/4P variants.  Tuple field 6 is the RDP ENV colour (field 5 remains
    # the optional crop used by the shutter cells below).
    ("MNPlayersCommon", "llMNPlayersCommon1PTextGradientSprite",
     "CSS_CURSOR_1P", (4, 5), (0xE0, 0x15, 0x15), None,
     (0x5B, 0x00, 0x00)),
    # mnPlayersVSMakeReady's REGION_US lower prompt is two source sprites, not
    # menu-font text. They share the READY 40/30 blink and stay tiny OBJ cells,
    # avoiding another streamed surface on every blink edge.
    ("MNPlayersCommon", "llMNPlayersCommonPressTextSprite",
     "CSS_READY_PRESS", (4, 5), (0xD6, 0xDD, 0xC6)),
    ("MNPlayersCommon", "llMNPlayersCommonStartTextSprite",
     "CSS_READY_START", (4, 5), (0xFF, 0x56, 0x92)),
    # THE TOKENS.  mnPlayersVSUpdatePuck indexes 1P..4P then CP
    # (mnplayersvs.c:3434).  P2-2 is single-console VS -- one local human plus
    # up to three CPUs -- so 1P and CP are still the only reachable token art.
    # P3 wireless is what makes 2P/3P/4P reachable.
    ("MNPlayersCommon", "llMNPlayersCommon1PPuckSprite", "PUCK_1P", PUCK_SCALE),
    ("MNPlayersCommon", "llMNPlayersCommonCPPuckSprite", "PUCK_CP", PUCK_SCALE),
    # THE PLAYER-KIND BUTTON.  mnPlayersVSMakePlayerKindSelect indexes these
    # three by pkind (mnplayersvs.c:934), so the block order is
    # Man/Com/Not exactly as nFTPlayerKind* is ordered.
    #
    # THESE FOUR STAY 1:1 while everything around them takes the 4/5 frame
    # ratio, and that is a legibility call made against the preview PNGs, not
    # an oversight: they are 8-to-11-pixel-tall LETTERFORMS, already the
    # smallest text the original menus draw, and at 4/5 "CP LEVEL" loses its
    # first word and "HMN" closes up.  `PROJECT_GOAL.md` asks for a result that
    # stays READABLE, and a fixed-size label is exactly the element a uniform
    # layout scale should not carry.  The cells are the same size either way
    # for CP LEVEL, so the whole cost of the decision is 2,304 bytes.
    # P2-1N (5), owner re-ruling 2026-08-19: the title emblem SHIPS, as the
    # priced alternative the omission record below describes — a
    # semi-transparent bitmap OBJ. Baked at HALF the frame ratio (2/5) so the
    # 102x99 silhouette lands in one 64x64 cell (8,192 B against bank E's
    # 9,600 free) and rendered 2x through OBJ affine double-size; the ~30%
    # wash is the OBJ's own per-sprite alpha (5/16), which the BG bake's one
    # alpha bit provably cannot carry. Flat red per the source's primitive
    # (mnTitleMakeLogoNoOpening).
    ("MNTitle", "llMNTitleLogoAnimFullSprite", "TITLE_EMBLEM", (2, 5),
     (0xFF, 0x00, 0x00)),
    ("MNPlayersCommon", "llMNPlayersCommonHmnLabelSprite", "LABEL_HMN"),
    ("MNPlayersCommon", "llMNPlayersCommonCPLabelSprite", "LABEL_CP"),
    ("MNPlayersCommon", "llMNPlayersCommonNALabelSprite", "LABEL_NA"),
    # THE CPU-LEVEL LABEL, mnplayersvs.c:2723-2730. The handicap twin is
    # appended after every existing image below so no pre-existing id moves.
    ("MNPlayersCommon", "llMNPlayersCommonCPLevelTextSprite", "CP_LEVEL"),
    # ---- P2-1f, the stage select. ----------------------------------------
    # NO MAP ICON IS AN OBJ ANY MORE.  P2-1L (6) composited the grid into the
    # SSS_SCREEN surface at the frame's own 4/5 so each icon fills its cell the
    # way the source's 48x36 fills its 50x38 one (`sss_icon_parts`), and left
    # `MAP_DREAM_LAND`/`MAP_RANDOM` (2,048 B each) in the pack only because the
    # preview panel still drew the small icon as its placeholder.  P2-1L (9)
    # replaced that with the stage's own background art as a surface, so both
    # cells are evicted: 4,096 B back to bank E, and the 5/8 ratio those two
    # carried leaves the tree with them.
    # THE CURSOR IS THE ONE THING ON THIS GRID THAT MOVES, so it is the one
    # thing still in a cell -- and it takes the frame's own 4/5 now (50x40 in a
    # 64x64 cell, 8,192 B) because it has to FRAME a 4/5 icon: at P2-1f's 5/8
    # it is 39x31, which is smaller than the 38x29 icon it surrounds on one
    # axis and one pixel larger on the other.  mnMapsMakeCursor puts it 7 px up
    # and left of the icon (mnmaps.c:845/:851) over a 62x50 frame around a
    # 48x36 icon, and 4/5 is the only ratio that keeps that relationship.  The
    # 4,096 extra bytes are exactly the two portrait cells finding (5) freed.
    # It is I4 -- shape only -- and mnMapsMakeCursor modulates it by pure RED
    # (mnmaps.c:868).  Baked in, because the kit's image path draws a cell as
    # it is packed.
    ("MNMaps", "llMNMapsCursorSprite", "MAP_CURSOR", (4, 5), (0xFF, 0, 0)),
    # ---- P2-1i, the main menu's SELECTED entry. --------------------------
    # `mnModeSelectMake<Entry>` draws a DIFFERENT sprite for the entry the
    # cursor is on: the bright IA8 icon at white (mnmodeselect.c:161/:238/
    # :315/:392) instead of the dark I4 twin at grey 0x96 (:213/:290/:367/
    # :444). The dark four are composited into the MODE_SELECT surface; these
    # four are OBJ cells because exactly one of them moves per cursor move and
    # a bitmap surface cannot change without a re-blit.
    #
    # 5/8, and it is the same CELL FACT P2-1f's map icons are: 51x51 at the
    # frame's own 4/5 is 41x41 and lands in a 64x64 cell (8,192 B) -- four of
    # those is 32,768 and main OBJ has 8,448 free. At 5/8 the icon is 32x32 in
    # a 32x32 cell (2,048 B) and the four fit exactly the space the two 1:1
    # cursors above gave back. The surface's dark twins are baked at the SAME
    # 5/8 inside the source's own 4/5 footprint, so lighting an entry up is a
    # recolour in place and not a resize.
    ("MNMain", "llMNMainControllerIconSprite", "MODE_ICON_1P", (5, 8)),
    ("MNMain", "llMNMainConsoleIconSprite", "MODE_ICON_VS", (5, 8)),
    ("MNMain", "llMNMainSettingsIconSprite", "MODE_ICON_OPTION", (5, 8)),
    ("MNMain", "llMNMainDataIconSprite", "MODE_ICON_DATA", (5, 8)),
    # ---- P2-1j, owner findings (b) and (e): the two ARROW pairs. -----------
    # Both screens draw a blinking left/right pair beside the value the cursor
    # is on, and BOTH are OBJ rather than surface art for the same reason: they
    # blink on a fixed cycle (30 tics on the VS menu, `mnVSModeAnimateRule
    # Arrows`/`...TimeStockArrows` :466/:539; 10 tics on the character select,
    # `mnPlayersVSArrowThreadUpdate` :2626) and hiding an OBJ costs nothing
    # while re-blitting a surface costs a NitroFS read.  They are also the
    # smallest art in the pack: 128 and 256 bytes a cell.
    #
    # The VS pair is I4 modulated by the source's own amber (mnvsmode.c:2578:
    # red 0xFF, green 0xAE, blue 0x00), baked in as the map cursor's red is.
    ("MNCommon", "llMNCommonArrowLSprite", "VS_ARROW_L", (4, 5),
     (0xFF, 0xAE, 0x00)),
    ("MNCommon", "llMNCommonArrowRSprite", "VS_ARROW_R", (4, 5),
     (0xFF, 0xAE, 0x00)),
    # The character select's pair is CI4 and carries its own colour
    # (mnplayersvs.c:2655/:2673 set no primitive at all).
    ("MNPlayersCommon", "llMNPlayersCommonArrowLSprite", "CSS_ARROW_L",
     (4, 5)),
    ("MNPlayersCommon", "llMNPlayersCommonArrowRSprite", "CSS_ARROW_R",
     (4, 5)),
    # The colon between CP LEVEL and its value, white (mnplayersvs.c:2740).
    ("MNCommon", "llMNCommonColonSprite", "COLON", (4, 5)),
    # THE PANEL'S OWN PLAYER TAG, mnPlayersVSMakePlayerKind :2003.  A human
    # slot draws `llMNPlayersCommon<N>PTextSprite` and a CPU one the shared
    # `CPTextSprite`, both in BLACK on the card. Only 1P exists here because
    # P2-2 is still single-console: P3/P4 can now be live fighters, but they are
    # CPUs and therefore use CP. 2P/3P/4P human tags arrive only with additional
    # controller ownership, exactly as the puck block above.
    ("MNPlayersCommon", "llMNPlayersCommon1PTextSprite", "PANEL_1P", (4, 5),
     (0x00, 0x00, 0x00)),
    # 3/4 rather than the frame's 4/5, and it is a CELL fact exactly as P2-1f's
    # map icons were: the DS has no 64x16 OBJ cell, so the CP tag at 4/5 is 34
    # px wide, lands in a 64x32 cell and costs 4,096 B, while its 1P twin at 31
    # px fits a 32x16 one for 1,024. 3/4 is the largest exact ratio that lands
    # CP in the SAME cell as 1P (43 * 3/4 = 32), and it buys 3,072 B of a bank
    # with 3,456 left.
    ("MNPlayersCommon", "llMNPlayersCommonCPTextSprite", "PANEL_CP", (3, 4),
     (0x00, 0x00, 0x00)),
    # ---- P2-5, the item switch's row cursor. ------------------------------
    # `llMNVSItemSwitchCursorSprite` is 183x13 -- 146x10 at the frame's 4/5 --
    # and a DS OBJ cell tops out at 64 px wide, so the kit's single-cell image
    # path refuses it.  It ships as THREE abutting slices of one bake
    # (64 + 64 + 18 = 146, the scaled width exactly): the shell draws them
    # edge to edge and moves them together, so the split is invisible, and
    # three OBJ slots against 128 cost nothing.  A cell limit forcing a
    # realisation change, not an approximation: every slice texel is the
    # full-width bake's own texel (see `convert_image`).  The amber is the
    # draw site's own primitive (`mnVSItemSwitchMakeCursor`: red 0xFF, green
    # 0xDE, blue 0x00), baked in as the map cursor's red is.  Appended, so no
    # pre-existing image id moves.
    ("MNVSItemSwitch", "llMNVSItemSwitchCursorSprite", "ITEM_SWITCH_CURSOR_0",
     (4, 5), (0xFF, 0xDE, 0x00), None, None, (0, 64)),
    ("MNVSItemSwitch", "llMNVSItemSwitchCursorSprite", "ITEM_SWITCH_CURSOR_1",
     (4, 5), (0xFF, 0xDE, 0x00), None, None, (64, 64)),
    ("MNVSItemSwitch", "llMNVSItemSwitchCursorSprite", "ITEM_SWITCH_CURSOR_2",
     (4, 5), (0xFF, 0xDE, 0x00), None, None, (128, 18)),
]

# P2-1h.  THE ORIGINAL PRESENTATION ART (owner ruling, 2026-08-18: this is a
# port, so the first-party branding, logos and copyright line ship, converted
# from source like every other asset).
#
# P2-1i.  THE TITLE'S FIELD IS THE FIRE, so both title surfaces bake KEYED
# (background=None): the fire runs on the DS as the BG3 bitmap behind the BG2
# art (`ndsPlatformSetTitleFireEnabled` puts it there), and a keyed
# TITLE_SCREEN is what lets it show everywhere the art has no texel.  The fire
# is on from the first presented frame -- `mnTitleMakeFire` calls
# `mnTitleShowFire` during construction on our branch (mntitle.c:990-993) --
# and its atlas is opaque on every texel, so main BG palette entry 0 is never
# actually seen on this screen; the shell still paints it black as the floor.
TITLE_FIELD = None

# The decal blue every non-title menu sits on (mnmodeselect.c:517).  It is
# baked as a surface's FIELD, not as a margin: `rgba8_to_ds` sends it to
# exactly `RGB15(1, 6, 12)`, which is the texel `NDS_MENU_BACKDROP_BLUE`
# already paints through BG palette entry 0, so an opaque surface over it has
# no seam AND may move by whole-row DMA.
MENU_FIELD = (0x08, 0x33, 0x65)

# P2-1k, OWNER RULING (f): THE BACKGROUNDS SPAN THE WHOLE DS SCREEN.
#
# Every menu scene in this shell draws inside one rectangle, and it is the
# scene camera's own viewport -- `syRdpSetViewport(&cobj->viewport, 10.0F,
# 10.0F, 310.0F, 230.0F)` in every `mn*Make*Camera` (mnplayersvs.c:764/:789/
# :814/:839/:864, mnmaps.c:1145, mnvsmode.c).  The source's ACTIVE AREA is
# therefore 300x220 at (10,10), and the two screens that carry a real
# background say so twice: `mnPlayersVSMakeWallpaper` (:1370) and
# `mnMapsMakeWallpaper` (:364) both wrap the stone over `lrs`/`lrt` = 300x220
# at exactly that origin.
#
# At the strict 4/5 the whole 320x240 FRAME maps to the screen, so that
# viewport lands at (8,8)..(248,184) and the source's own 10 px border becomes
# 8 px of flat DS backdrop on all four sides -- 15,360 of the panel's 49,152
# pixels showing the field instead of art.  On an N64 that border is overscan
# the television eats; a DS panel has no overscan, so it is simply a frame
# around the picture, which is what the owner reported.
#
# THE CHOICE, PER SCREEN, AND IT IS THE SAME ONE EVERYWHERE: the BACKGROUND
# reaches the edges, and every element drawn OVER it keeps the source's own 4/5
# position.  The alternative -- remapping the whole layout so the viewport
# fills the screen -- was rejected because it moves every element on the mode
# select and the VS menu, and those two are owner-PASSED; a background that
# runs to the edge is what the ruling asks for and it is achievable without
# touching one foreground coordinate.
#
# The two mechanisms differ because the two background kinds differ:
#   a TILE needs no resampling, only a bigger rectangle (`tile_anchor` keeps
#     its phase), so the stone is EXACT -- every texel the source's own
#     rectangle covers is bit-identical to the pre-P2-1k bake;
#   a single PLATE has to be resampled, so the collage is stretched 300->256
#     and 220->192 (0.8533 / 0.8727 against 0.8 / 0.8), a 2.3% aspect change on
#     a montage nothing is registered to.
COLLAGE_FULL_BLEED = Placement("MNCommon", "llMNCommonSmashBrosCollageSprite",
                               0, 0, False, dest=(DS_SCREEN_W, DS_SCREEN_H))
STONE_FULL_BLEED = Placement("MNSelectCommon",
                             "llMNSelectCommonStoneBackgroundSprite",
                             0, 0, False, tile=(320, 240), period=(64, 32),
                             tile_anchor=(10, 10))

# THE TITLE, in the source's own draw order.  `mnTitleMakeLabels` builds kinds
# 0..4 into one GObj -- which is what puts the black drop-shadow cutout BEHIND
# the wordmark -- then 5..6; `mnTitleMakePressStart` adds 7 and
# `mnTitleMakeLogoNoOpening` adds 8, the branch this build takes because
# `scene_prev` cannot be the opening cinematic until P2-7 lands (mntitle.c
# :1051, :1179, :1203, :1221, :1255).  Colours are `mnTitleSetColors`
# (mntitle.c:800); positions are the CENTRES in `dMNTitleCommonSpriteDescs`
# (mntitle.c:64), which `mnTitleSetPosition` turns into a top-left.
#
# Kind 9 (TM2) is deliberately absent, and that is a finding rather than an
# omission: it has a desc entry AND a colour case, and nothing in the US build
# ever constructs it -- `mnTitleMakeSprites`, the only loop that would reach
# it, stops at PressStart and is marked unused in the source itself.
TITLE_PARTS = (
    Placement("MNTitle", "llMNTitleCutoutSprite", 157, 94, True,
              (0x00, 0x00, 0x00)),
    Placement("MNTitle", "llMNTitleSmashSprite", 161, 88, True,
              (0xFF, 0xFE, 0x2A)),
    Placement("MNTitle", "llMNTitleSuperSprite", 55, 96, True,
              (0xFF, 0xFE, 0x2A)),
    Placement("MNTitle", "llMNTitleBrosSprite", 268, 96, True,
              (0xFF, 0xFE, 0x2A)),
    Placement("MNTitle", "llMNTitleTMUnkSprite", 270, 132, True,
              (0x00, 0x00, 0x00)),
    # P2-1k (f), THE TITLE'S OWN ANSWER, stated because this screen is the one
    # where "the background" is not on BG2 at all.  The title's background is
    # the FIRE, and it has spanned the whole screen since P2-1i -- it is a BG3
    # extended-rotscale bitmap whose affine blows one 51x42 cell up to 256x192,
    # so there is no border behind it to remove.  What is on BG2 here is keyed
    # foreground, and it splits in two:
    #
    #   the WORDMARK pieces, the TM and the emblem are discrete artwork at a
    #     place, and they keep the frame's own 4/5 exactly as the VS menu's
    #     plaque and the character select's portrait boxes do;
    #   the UPPER BORDER and the COPYRIGHT BAND are the title's FRAME
    #     FURNITURE -- both are 300 px wide, i.e. the source's whole active
    #     width (10..310), and both are centred on x = 160.  At 4/5 they stop
    #     8 px short of each panel edge while the fire behind them runs to it,
    #     which is exactly the inset look the ruling removes.  So these two --
    #     and only these two -- are stretched across the full 256, keeping
    #     their own 4/5 height and y.
    #
    # They are re-expressed as top-left placements because `dest` sizes the
    # artwork and `centred` would still put the origin at frame_pos(10) = 8:
    # copyright top = 208 - 44/2 = 186, border top = 15 - 10/2 = 10.
    #
    # P2-1k (f2), owner screenshot: the SAME ruling on the vertical axis.  (f)
    # took the left/right margin off these two and left the top/bottom one on,
    # so the border band sat 8 rows below the panel's top edge with fire above
    # it and the copyright band stopped 8 rows above the bottom with a bright
    # strip below.  Both bands are flush with the source's own active area
    # (10..230) -- see `Placement.edge` for the citation -- so on a DS panel,
    # which has no overscan, each anchors to the panel edge its source edge
    # already touches.  `y` stays the source's own top-left because it is what
    # the derivation is checked against; `edge` is what the bake places by.
    Placement("MNTitle", "llMNTitleCopyrightSprite", 0, 186, False,
              (0xB7, 0xAE, 0x7C), dest=(DS_SCREEN_W, 35), edge="bottom"),
    Placement("MNTitle", "llMNTitleBorderUpperSprite", 0, 10, False,
              (0x14, 0x12, 0x06), dest=(DS_SCREEN_W, 8), edge="top"),
)

# P2-1L (1), OWNER BUG: "a transparent RED overlay artifact on the title
# screen, only on a small part of the right side".
#
# THE ELEMENT IS REAL AND THE PLACEMENT WAS RIGHT.  `mnTitleMakeLogoNoOpening`
# (mntitle.c:1051) is the branch this build takes, it sets the SObj's primitive
# to pure red with `SP_TRANSPARENT`, `mnTitleLogoProcDisplay` (:1011) draws it
# through `gDPSetCombineLERP(0,0,0,PRIMITIVE, TEXEL0,0,PRIMITIVE,0, ...)` -- a
# FLAT primitive colour whose only texture contribution is alpha -- and
# `mnTitleSetEndLogoPosition` (:374) leaves it at scale 1 and
# `sMNTitleLogoAlpha = 0x4C` from tic 170 on.  Its desc centre is (260, 60)
# (:91).  On an N64 that is a 30% red wash over its whole silhouette: over the
# fire, over the border band, over the wordmark, all of it.
#
# A DS 16-BIT BG BITMAP CARRIES ONE ALPHA BIT, so that wash cannot exist in the
# layer this art lives in.  Composited at bake time it survived only where an
# OPAQUE texel happened to lie beneath it -- measured, 2026-08-19: 1,243 texels
# of TITLE_SCREEN, of which 179 are rows 0..6 of the (f2) border band at x
# 202..236 (near-black RGB5 (2,1,0) turned to (11,1,0)) and the other 1,064 are
# scattered tint on the wordmark.  That 179-texel block IS the owner's report:
# a dark red rectangle sitting on the black band on the right.  It is not a
# rendition of the emblem; it is the emblem's shadow on whatever was behind it,
# and the (f2) edge anchoring slid the band under a different part of the
# silhouette than the source has it under, so it is not even the source's
# shadow.
#
# SO IT IS OMITTED, and this is a recorded fidelity delta rather than a
# deletion: source `llMNTitleLogoAnimFullSprite` at (260,60) alpha 0x4C; visible
# delta, no red wash on the title's right side; reason, the destination layer
# has no alpha to blend with, and the surviving fragment reads as corruption
# rather than as the element.  Reinstating it faithfully needs a second layer
# the DS can alpha-blend -- a semi-transparent OBJ (DS OBJ mode 1 with
# BLDALPHA) over the 102x99 silhouette, four 64x64 bitmap sprites -- which is a
# new mechanism on a screen that is already inside its cadence, and therefore
# an owner call, not a bake call.
TITLE_EMBLEM_OMITTED = Placement("MNTitle", "llMNTitleLogoAnimFullSprite",
                                 260, 60, True, (0xFF, 0x00, 0x00),
                                 alpha=0x4C, flat=True)

# P2-1k (d).  THE POP ANIMATION'S OWN PAYLOAD, and the source says which of
# the seven label pieces move.  `mnTitleMakeLabels` (mntitle.c:1180) builds
# TWO display GObjs off one animation DObj tree: kinds 0..4 go on the GObj that
# carries `mnTitleProcUpdate` -> `mnTitlePlayAnim`, and kinds 5..6 (the
# copyright FOOTER and the border HEADER) go on a second GObj whose process is
# `mnTitleUpdateLabelsPosition` (:772) -- which sets each of those two from
# `dMNTitleCommonSpriteDescs` every tic and NEVER reads its DObj.  Their anim
# streams exist and advance; nothing consumes them on this branch.
# `mnTitleSetEndLayout` (:397) confirms the split from the other side: it snaps
# the GObj with `id == 8`, and that GObj's SObj list is exactly five long.
#
# So FIVE pieces animate, not seven, and the two BANDS are static frame
# furniture from the first tic -- which is also why (f2)'s edge anchoring needs
# no pose offset at all: the animation cannot move what it does not drive.
TITLE_ANIM_PARTS = TITLE_PARTS[:5]

SURFACE_SOURCES = [
    SurfaceSpec("TITLE_SCREEN", TITLE_PARTS, TITLE_FIELD),
    # PRESS START blinks, so it is its own surface: the runtime caches these
    # bytes and redraws or erases them in place, while everything above is
    # composed once per entry and then never touched again.  Composited over
    # the same field, so erasing it is a fill with that field's texel.
    SurfaceSpec("TITLE_PRESS_START",
                (Placement("MNTitle", "llMNTitlePressStartSprite", 162, 177,
                           True, (0xFF, 0xFF, 0xFF)),),
                TITLE_FIELD, cacheable=True),
    # P2-1k (d).  One surface per animated piece, at the frame's own 4/5, so
    # the runtime has a raster it can re-blit at that frame's scale.  They are
    # NOT cacheable: the kit's single cache buffer is PRESS START's, and these
    # six live in a title-scene arena block instead (`ndsUiKitTitleAnimLoad`).
    SurfaceSpec("TITLE_ANIM_CUTOUT", (TITLE_ANIM_PARTS[0],), TITLE_FIELD),
    SurfaceSpec("TITLE_ANIM_SMASH", (TITLE_ANIM_PARTS[1],), TITLE_FIELD),
    SurfaceSpec("TITLE_ANIM_SUPER", (TITLE_ANIM_PARTS[2],), TITLE_FIELD),
    SurfaceSpec("TITLE_ANIM_BROS", (TITLE_ANIM_PARTS[3],), TITLE_FIELD),
    SurfaceSpec("TITLE_ANIM_TM", (TITLE_ANIM_PARTS[4],), TITLE_FIELD),
    # THE SETTLED FRAME, and it exists because a stack of independently
    # quantised pieces is NOT the composite the kit bakes.  A DS texel carries
    # one alpha bit, so where an antialiased `Smash` edge blends over an opaque
    # `Cutout` texel, TITLE_SCREEN holds the BLEND; five separate rasters, each
    # quantised alone, hold neither.
    #
    # P2-1L (1) took the emblem back out of both title surfaces -- see
    # TITLE_EMBLEM_OMITTED above for the source citation, the 1,243-texel
    # measurement and the delta record -- so this composite is now exactly the
    # five animated pieces, and its rectangle shrinks with them from 238x111 at
    # (18,0) to 219x72 at (18,39): 21,300 fewer resident bytes in the title
    # scene's arena block, and the settled rectangle no longer reaches rows the
    # (f2) border band owns.
    #
    # `mnTitleSetEndLayout` snaps at tic 220, so this is the frame the screen
    # then holds: the runtime blits THIS at pose 51 and the resting title is
    # bit-identical to the static title.  `check_title_anim_block` proves that
    # rather than asserting it.  No `box`: the union of these five IS the
    # rectangle wanted.
    SurfaceSpec("TITLE_WORDMARK", TITLE_ANIM_PARTS, TITLE_FIELD),
    # THE MENU COLLAGE.  300x220 CI4 with a 16-entry TLUT, 44 bands of 6 rows
    # stepping 5 -- the asset that forced decode_sprite_raster to transcribe
    # spDraw's band policy.  Both screens that show it place it identically at
    # (10, 10) (mnmodeselect.c:527, mnvsmode.c:974), top-left and untinted, and
    # the source leaves its own 10 px margin showing the decal blue, which the
    # DS backdrop paints at zero cost.
    #
    # P2-1j RETIRED the standalone surface: the mode select composes it into
    # MODE_SELECT and the VS menu into VS_MODE below, so nothing blits the bare
    # collage any more and baking it would ship 84,480 dead bytes.  It survives
    # as the first placement of both plates.
    # P2-1i, owner finding (1). THE CHARACTER AND STAGE SELECTS HAVE A REAL
    # BACKGROUND AND IT IS THE SAME ONE: `mnPlayersVSMakeWallpaper`
    # (mnplayersvs.c:1342) and `mnMapsMakeWallpaper` (mnmaps.c:348) are the
    # same eleven lines -- `llMNSelectCommonStoneBackgroundSprite`, a 64x32
    # CI4 stone tile, `cms`/`cmt = G_TX_WRAP`, `masks = 6` / `maskt = 5` (its
    # own 64x32 period), drawn over `lrs`/`lrt` = 300x220 at (10, 10).  That
    # rectangle is the CSS camera's own viewport (`syRdpSetViewport(..., 10,
    # 10, 310, 230)`), which is what proves lrs/lrt are the rect's SIZE and
    # not its lower-right corner.  One surface, blitted by both screens: the
    # two calls differ in nothing a bake can see.
    #
    # P2-1k RETIRES the standalone stone for the same reason P2-1j retired the
    # standalone collage: the character select already composes it into
    # CSS_SCREEN and the stage select now composes it into SSS_SCREEN, so the
    # bare tile has no consumer and baking it would ship dead bytes.  It
    # survives as `STONE_FULL_BLEED`, the first placement of both plates.
    # P2-1i, owner finding (2), the MAIN MENU.  Everything `mnModeSelectMake*`
    # composes that does not change with the cursor, in the source's own draw
    # order: the collage and both decal bars first (link 2 / display 0), then
    # the MODE SELECT plate and the SMASH emblem, then the four entry icons in
    # their UNSELECTED form and the four English labels (link 3 / display 1).
    # Positions and colours are quoted from mnmodeselect.c:161-579 and are the
    # source's own -- the icons at (169,27)/(128,64)/(87,101)/(46,138), the
    # labels at (224,52)/(183,89)/(142,126)/(102,163) in pure red, the decal
    # bar tinted the same decal blue the DS backdrop already paints.
    #
    # THE SELECTED ICON IS NOT HERE, and that is the one thing this surface
    # cannot carry: `mnModeSelectMake1PMode` swaps to a DIFFERENT sprite
    # (`...IconSprite`, IA8, white) for the highlighted entry and back to
    # `...IconDarkSprite` (I4, grey 0x96) for the rest, and a composited
    # bitmap cannot change on a cursor move without a re-blit.  The four
    # bright icons are OBJ images instead (IMAGE_SOURCES below), drawn over
    # the dark one at the same 5/8 artwork size so the swap is a light-up and
    # not a resize.
    SurfaceSpec("MODE_SELECT",
                (COLLAGE_FULL_BLEED,
                 Placement("MNMain", "llMNMainDecalBarMiddleSprite",
                           0, 37, False, (0x08, 0x33, 0x65),
                           tile=(96, 38), period=(16, None)),
                 Placement("MNMain", "llMNMainDecalBarEdgeSprite",
                           96, 37, False, (0x08, 0x33, 0x65)),
                 Placement("MNMain", "llMNMainModeSelectTextSprite",
                           28, 27, False, (0x3C, 0x73, 0xB4)),
                 Placement("MNMain", "llMNMainSmashLogoSprite",
                           226, 137, False, (0x08, 0x33, 0x65)),
                 Placement("MNMain", "llMNMainControllerIconDarkSprite",
                           169, 27, False, (0x96, 0x96, 0x96),
                           scale=(5, 8), centre_in=(4, 5)),
                 Placement("MNMain", "llMNMainConsoleIconDarkSprite",
                           128, 64, False, (0x96, 0x96, 0x96),
                           scale=(5, 8), centre_in=(4, 5)),
                 Placement("MNMain", "llMNMainSettingsIconDarkSprite",
                           87, 101, False, (0x96, 0x96, 0x96),
                           scale=(5, 8), centre_in=(4, 5)),
                 Placement("MNMain", "llMNMainDataIconDarkSprite",
                           46, 138, False, (0x96, 0x96, 0x96),
                           scale=(5, 8), centre_in=(4, 5)),
                 Placement("MNMain", "llMNMain1PModeTextSprite",
                           224, 52, False, (0xFF, 0x00, 0x00)),
                 Placement("MNMain", "llMNMainVsModeTextSprite",
                           183, 89, False, (0xFF, 0x00, 0x00)),
                 Placement("MNMain", "llMNMainOptionTextSprite",
                           142, 126, False, (0xFF, 0x00, 0x00)),
                 Placement("MNMain", "llMNMainDataTextSprite",
                           102, 163, False, (0xFF, 0x00, 0x00))),
                MENU_FIELD),
]


# ---------------------------------------------------------------------------
# P2-6 -- source 1P Mode menu, DS-native presentation.
# ---------------------------------------------------------------------------
#
# `mn1pmode.c` remains the ONLY behaviour owner.  This is the four-row menu
# reached from the main menu's 1P MODE entry: 1P GAME, TRAINING MODE,
# BONUS 1 PRACTICE and BONUS 2 PRACTICE.  The source menu already owns cursor
# movement/repeat, wrap, B-back, A/START selection, player assignment and every
# scene transition.  These surfaces reproduce only its RDP/SObj presentation.
#
# The backdrop is the same MNCommon collage/decal construction used by the VS
# rules screen, with the 1P-specific controller art and labels from MN1P.
# mn1PModeMakeDecals (:531) builds the collage, two amber paper decals and the
# dark controller at link 0; mn1PModeMakeLabels (:463) then draws the matching
# translucent corner fill, SMASH logo, 1P label and GAME MODE label at link 1.
# The two paper pieces and fill touch the source viewport's bottom/right edges,
# so they carry the same full-panel bleed rule already derived for VS_BACKGROUND.
ONEP_MODE_BACKGROUND = (
    COLLAGE_FULL_BLEED,
    Placement("MNCommon", "llMNCommonDecalPaperSprite", 140, 143, False,
              (0xA0, 0x78, 0x14), bleed=("bottom",)),
    Placement("MNCommon", "llMNCommonDecalPaperSprite", 225, 56, False,
              (0xA0, 0x78, 0x14), bleed=("right",)),
    Placement("MN1P", "llMN1PControllerIconDarkSprite", 10, 10, False,
              (0x99, 0x99, 0x99)),
    Placement("MNCommon", "", 225, 143, False,
              fill=(0xA0, 0x78, 0x14, 0xE6), size=(86, 88),
              bleed=("right", "bottom")),
    Placement("MNCommon", "llMNCommonSmashLogoSprite", 235, 158, False,
              (0x00, 0x00, 0x00)),
    Placement("MN1P", "llMN1P1PTextSprite", 161, 194, False,
              (0x00, 0x00, 0x00)),
    Placement("MNCommon", "llMNCommonGameModeTextSprite", 188, 88, False,
              (0x00, 0x00, 0x00)),
)

# mn1PModeSetOptionSpriteColors (:74) uses the exact same IA lerp convention as
# the VS menu.  Remember the source's SYColorRGBPair names are inverted at the
# RDP assignment site: pair.prim -> SObj envcolor, pair.env -> sprite RGB.
ONEP_MODE_TAB_NOT = ((0x00, 0x00, 0x00), (0x82, 0x82, 0xAA))
ONEP_MODE_TAB_HI = ((0x82, 0x00, 0x28), (0xFF, 0x00, 0x28))
ONEP_MODE_TAB_SELECTED = ((0x00, 0x00, 0x00), (0xFF, 0xFF, 0xFF))

# token, x, y, common-three-piece?, text symbol, text x/y, declared state box.
# Positions/sizes are mn1PModeMake{1PGame,TrainingMode,Bonus1,Bonus2} (:139-257).
ONEP_MODE_OPTIONS = (
    ("GAME", 124, 42, True, "llMN1P1PGameTextSprite", 161, 46,
     (124, 42, 160, 29)),
    ("TRAINING", 99, 84, True, "llMN1PTrainingModeTextSprite", 107, 87,
     (99, 84, 160, 29)),
    ("BONUS1", 78, 126, False, "llMN1PBonus1PracticeTextSprite", 97, 127,
     (78, 126, 160, 19)),
    ("BONUS2", 67, 148, False, "llMN1PBonus2PracticeTextSprite", 86, 149,
     (67, 148, 160, 19)),
)


def onep_mode_option_parts(option, state) -> tuple[Placement, ...]:
    _token, x, y, common_tab, text_symbol, text_x, text_y, _box = option
    env, prim = state
    parts: list[Placement] = []
    if common_tab:
        # mn1PModeMakeOptionTab passes lrs=16, so the middle's authored 16-px
        # RDP period repeats over 16*8 = 128 source pixels between 16-px caps.
        parts.extend((
            Placement("MNCommon", "llMNCommonOptionTabLeftSprite", x, y, False,
                      prim, env=env),
            Placement("MNCommon", "llMNCommonOptionTabMiddleSprite", x + 16, y,
                      False, prim, env=env,
                      tile=(16 * 8, 29), period=(16, None)),
            Placement("MNCommon", "llMNCommonOptionTabRightSprite",
                      x + 16 + (16 * 8), y, False, prim, env=env),
        ))
    else:
        # The two BONUS rows use one authored 160x19 IA8 tab instead of the
        # three-piece common tab (source comment at mn1pmode.c:107).
        parts.append(Placement("MN1P", "llMN1POptionTabSprite", x, y, False,
                               prim, env=env))
    parts.append(Placement("MN1P", text_symbol, text_x, text_y, False,
                           (0x00, 0x00, 0x00)))
    return tuple(parts)


# The resting plate has every row in source NOT colours; the runtime blits one
# bounded HI patch for the source's current option.  Repeating input therefore
# costs only two small state reads (old NOT + new HI), never a full-screen read.
ONEP_MODE_SCREEN_PARTS = ONEP_MODE_BACKGROUND + tuple(
    part
    for option in ONEP_MODE_OPTIONS
    for part in onep_mode_option_parts(option, ONEP_MODE_TAB_NOT)
)
SURFACE_SOURCES.append(SurfaceSpec(
    "ONEP_MODE_SCREEN", ONEP_MODE_SCREEN_PARTS, MENU_FIELD))

for _option in ONEP_MODE_OPTIONS:
    _token, _x, _y, _common, _text, _tx, _ty, _box = _option
    for _state_token, _state in (
            ("NOT", ONEP_MODE_TAB_NOT),
            ("HI", ONEP_MODE_TAB_HI),
            ("SELECTED", ONEP_MODE_TAB_SELECTED)):
        SURFACE_SOURCES.append(SurfaceSpec(
            f"ONEP_MODE_{_token}_{_state_token}",
            onep_mode_option_parts(_option, _state), MENU_FIELD,
            under=ONEP_MODE_SCREEN_PARTS, box=_box))


# ---------------------------------------------------------------------------
# P2-1j -- the VS rules screen, owner finding (b): the source's OWN buttons.
# ---------------------------------------------------------------------------
#
# WHAT THE SOURCE DRAWS, and it is not a cursor.  `mnvsmode.c` has no cursor
# sprite at all: `sMNVSModeCursorIndex` selects which of four BUTTONS is
# recoloured, through `mnVSModeUpdateButton` (:231).  Each button is three
# sprites -- `llMNCommonOptionTab{Left,Middle,Right}Sprite` with the middle
# TILED across `arg3 * 8` pixels at its own 16-texel wrap (`masks = 4`,
# `lrs = arg3 * 8`, :286-306) -- and all four use arg3 = 17, so every button on
# this screen is the same 168x29 plate at a different place.
#
# THE STATE IS A COLOUR PAIR, so the DS cost is two bakes and not two artworks:
#
#   nMNOptionTabStatusHighlight   ENV 82/00/28   PRIM FF/00/28
#   nMNOptionTabStatusNot         ENV 00/00/00   PRIM 82/82/AA
#
# through the IA combiner `colour = (PRIM - ENV) * TEXEL0 + ENV`.  (The third
# status, Selected, is never reached on this screen -- `mnVSModeUpdateButton`
# is only ever called with Highlight or Not, :2157/:2196/:2235/:2277.)
#
# WHY EACH BUTTON IS ITS OWN SURFACE RATHER THAN AN OBJ.  A plate is 134x23
# DS pixels; a bitmap OBJ cell tops out at 64x64, so one button is three cells
# (8,704 B) and the two states of four buttons is 34,816 B against 16,640 B of
# free main OBJ.  As BG2 surfaces they cost no VRAM at all, and each is baked
# WITH the artwork underneath it (`under=VS_BACKGROUND`) so it is fully opaque
# and a state change overwrites the previous state exactly -- no runtime memory
# of what was there, and no leftover from the tab's antialiased caps.
#
# THE RULE-DEPENDENT TEXT rides on the button it sits inside, which is why the
# rule button has TIME and STOCK variants: `mnVSModeMakeRuleValue` (:337) draws
# the value word at (183|187, 78), inside the rule plate's own 97..265 x 70..99
# rectangle, and `mnVSModeMakeTimeStockButton` (:679) swaps its own period text
# the same way.
VS_TAB_HI = ((0x82, 0x00, 0x28), (0xFF, 0x00, 0x28))
VS_TAB_NOT = ((0x00, 0x00, 0x00), (0x82, 0x82, 0xAA))
# selcolors (mnvsmode.c:235): the white a pressed button turns while its
# confirm cue plays -- VS START (:1323) and VS OPTIONS (:1334) only.
VS_TAB_SEL = ((0x00, 0x00, 0x00), (0xFF, 0xFF, 0xFF))

# mnVSModeMakeBackground (:965) then mnVSModeRenderMenuName (:909), in the
# source's own construction order -- background link 2 / display 0 first, then
# the menu-name GObj's fill rectangle and its three plaque sprites.
# P2-1L, owner finding (8): THE PLAQUE REACHES THE PANEL'S CORNER.  The three
# yellow pieces below are one assembly whose right column and bottom row are
# the source viewport's own edges, so each carries the `bleed` that puts that
# edge on the DS panel -- see `Placement.bleed` for the geometry and the
# measurement.  Nothing else on this screen moves: every piece keeps its 4/5
# origin, so the SMASH logo, the VS text and the GAME MODE text composited on
# top of them stay exactly where they were.
VS_BACKGROUND = (
    COLLAGE_FULL_BLEED,
    Placement("MNCommon", "llMNCommonDecalPaperSprite", 140, 143, False,
              (0xA0, 0x78, 0x14), bleed=("bottom",)),
    Placement("MNCommon", "llMNCommonDecalPaperSprite", 225, 56, False,
              (0xA0, 0x78, 0x14), bleed=("right",)),
    Placement("MNVSMode", "llMNVSModeConsoleIconDarkSprite", 10, 10, False,
              (0x99, 0x99, 0x99)),
    # gDPFillRectangle(225, 143, 310, 230) at PRIM A0/78/14 alpha E6, drawn
    # G_RM_AA_XLU_SURF -- a translucent plate, so it is composited here at its
    # own alpha rather than thresholded (mnvsmode.c:916).  It is the corner
    # itself, so it bleeds on both axes -- and being a flat fill, growing it is
    # exact rather than a resample.
    Placement("MNCommon", "", 225, 143, False,
              fill=(0xA0, 0x78, 0x14, 0xE6), size=(86, 88),
              bleed=("right", "bottom")),
    Placement("MNCommon", "llMNCommonSmashLogoSprite", 235, 158, False,
              (0x00, 0x00, 0x00)),
    Placement("MNVSMode", "llMNVSModeVSTextSprite", 158, 192, False,
              (0x00, 0x00, 0x00)),
    Placement("MNCommon", "llMNCommonGameModeTextSprite", 189, 87, False,
              (0x00, 0x00, 0x00)),
)

# mnVSModeMakeButton, :281.  arg3 = 17 on all four (:2159/:2600/:2851/:2937).
VS_BUTTON_SPAN = 17


def vs_button(token: str, x: int, y: int, state, texts) -> SurfaceSpec:
    env, prim = state
    parts = [
        Placement("MNCommon", "llMNCommonOptionTabLeftSprite", x, y, False,
                  prim, env=env),
        Placement("MNCommon", "llMNCommonOptionTabMiddleSprite", x + 16, y,
                  False, prim, env=env,
                  tile=(VS_BUTTON_SPAN * 8, 29), period=(16, None)),
        Placement("MNCommon", "llMNCommonOptionTabRightSprite",
                  x + 16 + (VS_BUTTON_SPAN * 8), y, False, prim, env=env),
    ]
    parts.extend(texts)
    return SurfaceSpec(token, tuple(parts), MENU_FIELD, under=VS_BACKGROUND)


def vs_text(o2r: str, symbol: str, x: int, y: int,
            rgb=(0x00, 0x00, 0x00)) -> Placement:
    return Placement(o2r, symbol, x, y, False, rgb)


# Every button's own geometry and text, quoted from its Make function.  The
# black text colour is the source's (`sprite.red/green/blue = 0x00` at each
# site); the rule VALUE is white (`color = { 0xFF, 0xFF, 0xFF }`, :2251).
VS_BUTTONS = (
    ("START", 120, 31,
     (vs_text("MNVSMode", "llMNVSModeVSStartTextSprite", 153, 36),)),
    ("RULE_TIME", 97, 70,
     (vs_text("MNVSMode", "llMNVSModeRulePeriodTextSprite", 108, 75),
      vs_text("MNVSMode", "llMNVSModeTimeTextSprite", 187, 78,
              (0xFF, 0xFF, 0xFF)))),
    ("RULE_STOCK", 97, 70,
     (vs_text("MNVSMode", "llMNVSModeRulePeriodTextSprite", 108, 75),
      vs_text("MNVSMode", "llMNVSModeStockTextSprite", 183, 78,
              (0xFF, 0xFF, 0xFF)))),
    # mnVSModeMakeRuleValue, mnvsmode.c:368-405.  Team rules are distinct
    # entries in the source's clamped four-value rule enum, not a CSS-only
    # presentation state: the TIME/STOCK word shifts left and TEAM follows it.
    ("RULE_TIME_TEAM", 97, 70,
     (vs_text("MNVSMode", "llMNVSModeRulePeriodTextSprite", 108, 75),
      vs_text("MNVSMode", "llMNVSModeTimeTextSprite", 168, 78,
              (0xFF, 0xFF, 0xFF)),
      vs_text("MNVSMode", "llMNVSModeTeamTextSprite", 212, 78,
              (0xFF, 0xFF, 0xFF)))),
    ("RULE_STOCK_TEAM", 97, 70,
     (vs_text("MNVSMode", "llMNVSModeRulePeriodTextSprite", 108, 75),
      vs_text("MNVSMode", "llMNVSModeStockTextSprite", 165, 78,
              (0xFF, 0xFF, 0xFF)),
      vs_text("MNVSMode", "llMNVSModeTeamTextSprite", 212, 78,
              (0xFF, 0xFF, 0xFF)))),
    ("TIME", 74, 109,
     (vs_text("MNVSMode", "llMNVSModeTimePeriodTextSprite", 97, 113),
      vs_text("MNVSMode", "llMNVSModeMinTextSprite", 197, 120))),
    ("STOCK", 74, 109,
     (vs_text("MNVSMode", "llMNVSModeStockPeriodTextSprite", 106, 114),)),
    ("OPTIONS", 51, 148,
     (vs_text("MNVSMode", "llMNVSModeVSOptionsTextSprite", 71, 151),)),
)

SURFACE_SOURCES.append(SurfaceSpec("VS_MODE", VS_BACKGROUND, MENU_FIELD))
for _name, _x, _y, _texts in VS_BUTTONS:
    SURFACE_SOURCES.append(
        vs_button(f"VS_BTN_{_name}_HI", _x, _y, VS_TAB_HI, _texts))
    SURFACE_SOURCES.append(
        vs_button(f"VS_BTN_{_name}_NOT", _x, _y, VS_TAB_NOT, _texts))


# ---------------------------------------------------------------------------
# P2-1j -- the character select, owner findings (c), (d) and (e).
# ---------------------------------------------------------------------------
#
# (d) THE FIGHTER BOX is `llMNPlayersPortraitsPortraitFireBgSprite`, a 45x43
# RGBA16 plate that `mnPlayersVSMakePortrait` puts behind EVERY portrait --
# locked or not, :2437 and :2503 -- on the source's own 45 px grid,
# `x = (portrait % 6) * 45 + 25`, `y = (portrait >= 6) * 43 + 36`.  Nothing in
# this shell drew it, so the twelve cells sat directly on the stone.
#
# (c) THE LOCKED SLOT is a THREE-layer stack, not the question mark alone
# (`mnPlayersVSMakePortraitShadow`, :2404): the box, then the fighter's own
# SHADOW sprite drawn through `mnPlayersVSPortraitProcDisplay`'s noise
# combiner, then the question mark at ENV 5B/41/33 / PRIM C4/B9/A9.  The
# shadow table is indexed by fkind and is populated for exactly the four
# fighters the retail cart locks -- Luigi, Captain Falcon, Purin, Ness -- and
# is 0x0 for the other eight, so a build whose locked set is wider draws box +
# question mark for those, which is what the source's own table says to do.
#
# The EXISTENCE-locked stack is baked into the backdrop because an unadmitted
# cell never changes for the life of the screen, and doing so also frees the
# OBJ slots the twelve portrait cells used to need.  The SAVE-locked stack is
# NOT baked: which of the four newcomers the save has earned changes per
# cartridge, so each ships once as its own CSS_LOCKED_* surface below and the
# shell blits a cell's own surface at entry when its fighter_mask bit is clear
# (mnplayersvs.c:296-314 over the init snapshot, :4694).
CSS_PORTRAIT_FKIND = (4, 0, 2, 5, 3, 7, 11, 6, 8, 1, 9, 10)
CSS_SHADOW = {
    4: "llMNPlayersPortraitsLuigiShadowSprite",
    7: "llMNPlayersPortraitsCaptainShadowSprite",
    10: "llMNPlayersPortraitsPurinShadowSprite",
    11: "llMNPlayersPortraitsNessShadowSprite",
}
# Which fighter portraits have reached P2 production. Same source fkind values
# the shell's NDS_CSS_FIGHTER_MASK carries when the corresponding fighter is
# enabled: all twelve. Until 2026-10-01 a fighter that was playable but not
# finished also got a scrim and the source's question-mark plate over its
# portrait (owner, 2026-08-23); owner 2026-10-01: every fighter works, so every
# cell bakes its plain portrait and that treatment is gone.
#
# ADDING A FKIND HERE RETIRES ITS PLATE-STACK SHADOW.  CSS_SHADOW is indexed
# by fkind for the four fighters the retail cart locks, and the built branch
# below never reaches it -- so no plate cell draws a shadow.  The shadows still
# ship: each is baked once into its own CSS_LOCKED_* surface below, which the
# shell blits over a save-locked newcomer's portrait at entry.  They therefore
# carry no allowlist entry; a future fighter leaving CSS_SHADOW needs its
# CSS_LOCKED_* surface deleted in the same edit.
CSS_BUILT_FKIND = (0, 1, 4, 2, 7, 3, 5, 9, 6, 11, 10, 8)
# The source's own portrait cell, mnPlayersVSMakePortrait (:2437).
CSS_PORTRAIT_W = 45
CSS_PORTRAIT_H = 43
# P2-1L, owner finding (5): THE PORTRAIT IS THE SAME 45x43 AS THE BOX BEHIND
# IT, and `mnPlayersVSMakePortrait` draws the two at the SAME (x, y)
# (mnplayersvs.c:2437/:2503) -- so in the source the artwork covers its frame
# edge to edge and no fire shows around it.  The shipped bake did not: the box
# is a surface at the frame's own 4/5 (36x34) while the portrait was an OBJ
# cell at P2-1e's 32/45 (32x31), which is the ratio that lands a 45x43 sprite
# in a 32x32 cell instead of a 64x64 one.  Four columns and three rows of box
# showed through on every built fighter.
#
# THE FIX IS THE ONE P2-1j ALREADY MADE FOR THE LOCKED CELLS: a portrait never
# changes for the life of the screen, so it belongs in the backdrop, where it
# is baked at the frame's own 4/5 like everything else and the OBJ cell size
# stops being a constraint at all.  It also GIVES BACK 4,096 bytes of main OBJ
# (the two 32x32 cells), which is what pays for the stage select's cursor
# growing to 4/5 in finding (6) -- see `docs/archive/p2/P2-1c-vram-map.md`.
CSS_PORTRAIT_SYMBOL = {
    0: "llMNPlayersPortraitsMarioSprite",
    1: "llMNPlayersPortraitsFoxSprite",
    4: "llMNPlayersPortraitsLuigiSprite",
    2: "llMNPlayersPortraitsDonkeySprite",
    7: "llMNPlayersPortraitsCaptainSprite",
    3: "llMNPlayersPortraitsSamusSprite",
    5: "llMNPlayersPortraitsLinkSprite",
    9: "llMNPlayersPortraitsPikachuSprite",
    6: "llMNPlayersPortraitsYoshiSprite",
    11: "llMNPlayersPortraitsNessSprite",
    10: "llMNPlayersPortraitsPurinSprite",
    8: "llMNPlayersPortraitsKirbySprite",
}
# mnPlayersVSPortraitProcDisplay's primitive, :361.
CSS_SHADOW_NOISE = 0x30


def css_portrait_pos(portrait: int) -> tuple[int, int]:
    return (((portrait % 6) * 45) + 25, ((1 if portrait >= 6 else 0) * 43) + 36)


def css_screen_parts(flash_portrait: int | None = None) -> tuple[Placement, ...]:
    """The VS character select's base: Remix's 30-cell grid in a P4 build
    (`flash_portrait` is then a cell index), else the vanilla twelve."""
    if P4_CSS is not None:
        return p4_css_screen_parts(flash_portrait)
    return css_screen_parts_vanilla(flash_portrait)


# P4: CharacterSelect.asm draw_portraits_ -- each cell's 32x32 portrait from
# CHARACTER_PORTRAITS at (39 + 24 * column, 44 + 24 * row) and scale 0.8125,
# in cell order, so a cell's right/bottom two pixels lie under its
# neighbour's; a flashing cell draws the white portrait that follows its own
# (portrait + 0x860). A selection this build does not compile draws the NONE
# plate (the question mark), exactly as Remix draws an unavailable slot.
def p4_cell_box(cell: dict) -> tuple[int, int, int, int]:
    grid = P4_CSS["grid"]
    full = (32 * grid["scale_num"]) // grid["scale_den"]
    width = full if cell["col"] == grid["columns"] - 1 else grid["pitch"]
    height = full if cell["row"] == grid["rows"] - 1 else grid["pitch"]
    return (cell["x"], cell["y"], width, height)


def p4_css_screen_parts(flash_cell: int | None = None,
                        locked_cell: int | None = None) -> tuple[Placement, ...]:
    grid = P4_CSS["grid"]
    parts = [STONE_FULL_BLEED]
    for cell in P4_CSS["cells"]:
        offset = cell["flash"] if cell["cell"] == flash_cell else cell["portrait"]
        if cell["cell"] == locked_cell:
            # P7 U7: the save locks it (the NONE plate, the question mark).
            offset = P4_CSS["none_portrait"]
        o2r, symbol = p4_sprite("portraits", offset)
        parts.append(Placement(o2r, symbol, cell["x"], cell["y"], False,
                               scale=(grid["scale_num"] * 4,
                                      grid["scale_den"] * 5)))
    return tuple(parts)


def css_screen_parts_vanilla(flash_portrait: int | None = None) -> tuple[Placement, ...]:
    parts = [
        # mnPlayersVSMakeWallpaper, :1370, full-bleed per the P2-1k ruling.
        STONE_FULL_BLEED,
    ]
    for portrait in range(12):
        x, y = css_portrait_pos(portrait)
        fkind = CSS_PORTRAIT_FKIND[portrait]
        parts.append(Placement("MNPlayersPortraits",
                               "llMNPlayersPortraitsPortraitFireBgSprite",
                               x, y, False))
        # mnPlayersVSMakePortraitFlash is camera priority 73: after the
        # portrait-wallpaper camera (75) but BEFORE the portrait camera (70).
        # The white plate therefore sits behind the fighter portrait, not on
        # top of it.  Insert it at that exact layer and exact +1,+1 source
        # offset; the ordinary CSS_SCREEN passes None and is byte-identical.
        if portrait == flash_portrait:
            parts.append(Placement(
                "MNPlayersPortraits", "llMNPlayersPortraitsWhiteSquareSprite",
                x + 1, y + 1, False))
        if fkind in CSS_BUILT_FKIND:
            # The fighter's own portrait, at the box's own position and the
            # box's own scale -- finding (5).
            parts.append(Placement("MNPlayersPortraits",
                                   CSS_PORTRAIT_SYMBOL[fkind], x, y, False))
            continue
        shadow = CSS_SHADOW.get(fkind)
        if shadow is not None:
            parts.append(Placement("MNPlayersPortraits", shadow, x, y, False,
                                   noise=CSS_SHADOW_NOISE))
        parts.append(Placement(
            "MNPlayersPortraits",
            "llMNPlayersPortraitsPortraitQuestionMarkSprite", x, y, False,
            (0xC4, 0xB9, 0xA9), env=(0x5B, 0x41, 0x33)))
    return tuple(parts)


SURFACE_SOURCES.append(
    SurfaceSpec("CSS_SCREEN", css_screen_parts(), MENU_FIELD))

# ---------------------------------------------------------------------------
# P2-6 -- source 1P character select, DS-native presentation.
# ---------------------------------------------------------------------------
#
# `mnplayers1pgame.c` owns the behaviour of this scene.  Its portrait grid is
# the same MNPlayersPortraits artwork as VS CSS, but its lower panel and right
# settings column are different source assets.  The imported scene still owns
# cursor hit tests, fighter selection, difficulty, stock, costume, START/B and
# campaign state; these surfaces are only its native DS presentation sink.
#
# Do NOT reuse css_screen_parts() here: that helper bakes the VS flash plate
# and its own locked stack.  1P's source scene shows the real portrait for
# every unlocked fighter and uses the four retail locked stacks separately.
#
# The stone and the twelve fire-box/portrait pairs are their own helper because
# the Bonus Practice selects draw the identical grid: the same wallpaper
# (mnplayers1pbonus.c:827-843) and the same cells, `col * 45 + 25` by
# `row * 43 + 36` (:539-552, where mnplayers1pgame.c:618-619 has them), that
# the portraits slide to (GetNextPortraitX :293-320). One function is what
# keeps the two bases equal texel for texel where the 1P select's READY band
# and save-lock cells restore them; check_bonus_css_shared_states proves it.
def onep_portrait_grid_parts() -> tuple[Placement, ...]:
    parts: list[Placement] = [STONE_FULL_BLEED]
    for portrait in range(12):
        x, y = css_portrait_pos(portrait)
        fkind = CSS_PORTRAIT_FKIND[portrait]
        parts.append(Placement(
            "MNPlayersPortraits", "llMNPlayersPortraitsPortraitFireBgSprite",
            x, y, False))
        parts.append(Placement(
            "MNPlayersPortraits", CSS_PORTRAIT_SYMBOL[fkind], x, y, False))
    return tuple(parts)


def onep_css_screen_parts() -> tuple[Placement, ...]:
    parts: list[Placement] = list(onep_portrait_grid_parts())

    # mnPlayers1PGameMakeGate (:880): the 1P-specific 82x91 red card at
    # (25,127), then the black 1P tag at (33,132).  The card's authored LUT is
    # byte-for-byte the GateMan1P LUT the source assigns at runtime, so no
    # cross-file palette override is required by this single-controller path.
    parts.extend((
        Placement("MNPlayers1PMode", "llMNPlayers1PModeRedCardSprite",
                  25, 127, False),
        Placement("MNPlayersCommon", "llMNPlayersCommon1PTextSprite",
                  33, 132, False, (0x00, 0x00, 0x00)),

        # mnPlayers1PGameLabelsProcDisplay (:1102): the separator fill comes
        # first, then lbCommonDrawSObjAttr draws the label sprites over it, so
        # the "Options" text sits on top of the bar.  gDPFillRectangle's
        # endpoint is the source viewport edge; clipping the 163x5 source
        # rectangle at the DS panel is exact.
        Placement("MNPlayers1PMode", "", 157, 136, False,
                  fill=(0x57, 0x60, 0x88, 0xFF), size=(163, 5)),

        # mnPlayers1PGameMakeLabels (:1350).  These are static for the life of
        # the scene; time, difficulty and stock themselves are separate states
        # below so changing one does not re-read this full-screen surface.
        Placement("MNPlayers1PMode", "llMNPlayers1PMode1PlayerGameTextSprite",
                  27, 24, False, (0xE3, 0xAC, 0x04)),
        Placement("MNPlayersCommon", "llMNPlayersCommonBackButtonSprite",
                  244, 23, False),
        Placement("MNPlayers1PMode", "llMNPlayers1PModeOptionTextSprite",
                  180, 129, False, (0xAF, 0xB1, 0xCC),
                  env=(0x00, 0x00, 0x00)),
        # The source draws this 192x32 I4 strip over a 184x64 rectangle with
        # maskt=5.  The DS bake repeats the 32-row authored period for the
        # second half; the source MIRROR bit affects only that border texture,
        # not any control or hit-test geometry.
        Placement("MNPlayers1PMode", "llMNPlayers1PModeOptionOutlineSprite",
                  128, 141, False, (0x57, 0x60, 0x88),
                  tile=(184, 64), period=(None, 32)),
        Placement("MNPlayers1PMode", "llMNPlayers1PModeLevelColonTextSprite",
                  145, 159, False, (0xC5, 0xB6, 0xA7)),
        Placement("MNPlayers1PMode", "llMNPlayers1PModeStockColonTextSprite",
                  144, 179, False, (0xC5, 0xB6, 0xA7)),
    ))
    return tuple(parts)


SURFACE_SOURCES.append(SurfaceSpec(
    "ONEP_CSS_SCREEN", onep_css_screen_parts(), MENU_FIELD))

# The source time selector has exactly two reachable values: 5 and INFINITE
# (`mnPlayers1PGameGet{Next,Prev}TimeValue`, :3300).  Bake the two complete
# states from its own dark digit/Infinity sprites so runtime switching is one
# small opaque restore rather than OBJ approximation.
ONEP_TIME_BOX = (140, 22, 90, 16)
for _token, _symbol, _x, _y in (
        ("5", "llMNPlayersCommon5DarkSprite", 196, 23),
        ("INF", "llMNPlayersCommonInfinityDarkSprite", 194, 24)):
    SURFACE_SOURCES.append(SurfaceSpec(
        f"ONEP_TIME_{_token}",
        (Placement("MNPlayersCommon", "llMNPlayersCommonTimeSelectorSprite",
                   140, 22, False),
         Placement("MNPlayersCommon", _symbol, _x, _y, False,
                   (0xFF, 0xFF, 0xFF), env=(0x32, 0x1C, 0x0E))),
        None, under=onep_css_screen_parts(), box=ONEP_TIME_BOX))

# mnPlayers1PGameMakeLevel (:1192): source spelling, position and colour for
# all five difficulty states.  Arrows remain live OBJ images in the presenter.
ONEP_LEVEL_BOX = (190, 155, 90, 20)
ONEP_LEVEL_STATES = (
    ("VERY_EASY", "llMNPlayersDifficultyVeryEasyTextSprite", 204,
     (0x41, 0x6F, 0xE4)),
    ("EASY", "llMNPlayersDifficultyEasyTextSprite", 219,
     (0x8D, 0xBB, 0x5A)),
    ("NORMAL", "llMNPlayersDifficultyNormalTextSprite", 209,
     (0xE4, 0xBE, 0x41)),
    ("HARD", "llMNPlayersDifficultyHardTextSprite", 219,
     (0xE4, 0x78, 0x41)),
    ("VERY_HARD", "llMNPlayersDifficultyVeryHardTextSprite", 205,
     (0xE4, 0x41, 0x41)),
)
for _token, _symbol, _x, _rgb in ONEP_LEVEL_STATES:
    SURFACE_SOURCES.append(SurfaceSpec(
        f"ONEP_LEVEL_{_token}",
        (Placement("MNPlayersDifficulty", _symbol, _x, 159, False, _rgb),),
        None, under=onep_css_screen_parts(), box=ONEP_LEVEL_BOX))

# The single source gate occupies a fixed lower-left box.  Its card and 1P tag
# live in ONEP_CSS_SCREEN; these state surfaces restore that base then add the
# source series emblem/name for the currently hovered/selected fighter.
ONEP_GATE_BOX = (25, 127, 90, 92)
ONEP_FIGHTER_TOKEN = (
    "MARIO", "FOX", "DONKEY", "SAMUS", "LUIGI", "LINK",
    "YOSHI", "CAPTAIN", "KIRBY", "PIKACHU", "PURIN", "NESS",
)
ONEP_EMBLEM_SYMBOL = (
    "llFTEmblemSpritesMarioSprite", "llFTEmblemSpritesFoxSprite",
    "llFTEmblemSpritesDonkeySprite", "llFTEmblemSpritesMetroidSprite",
    "llFTEmblemSpritesMarioSprite", "llFTEmblemSpritesZeldaSprite",
    "llFTEmblemSpritesYoshiSprite", "llFTEmblemSpritesFZeroSprite",
    "llFTEmblemSpritesKirbySprite", "llFTEmblemSpritesPMonstersSprite",
    "llFTEmblemSpritesPMonstersSprite", "llFTEmblemSpritesMotherSprite",
)
ONEP_NAME_SYMBOL = (
    "llMNPlayersCommonMarioTextSprite", "llMNPlayersCommonFoxTextSprite",
    "llMNPlayersCommonDKTextSprite", "llMNPlayersCommonSamusTextSprite",
    "llMNPlayersCommonLuigiTextSprite", "llMNPlayersCommonLinkTextSprite",
    "llMNPlayersCommonYoshiTextSprite",
    "llMNPlayersCommonCaptainFalconTextSprite",
    "llMNPlayersCommonKirbyTextSprite", "llMNPlayersCommonPikachuTextSprite",
    "llMNPlayersCommonJigglypuffTextSprite", "llMNPlayersCommonNessTextSprite",
)
SURFACE_SOURCES.append(SurfaceSpec(
    "ONEP_GATE_EMPTY", (), None, under=onep_css_screen_parts(),
    box=ONEP_GATE_BOX))
for _fkind, _token in enumerate(ONEP_FIGHTER_TOKEN):
    SURFACE_SOURCES.append(SurfaceSpec(
        f"ONEP_GATE_{_token}",
        (Placement("FTEmblemSprites", ONEP_EMBLEM_SYMBOL[_fkind],
                   35, 144, False, (0x00, 0x00, 0x00)),
         Placement("MNPlayersCommon", ONEP_NAME_SYMBOL[_fkind],
                   33, 202, False)),
        None, under=onep_css_screen_parts(), box=ONEP_GATE_BOX))

# The SAVE-locked cell, once per lockable fighter rather than once per plate
# copy.  mnPlayersVSCheckFighterLocked gates exactly Luigi, Ness, Captain and
# Purin on the save mask (:296-314) -- every other fkind takes the
# default-FALSE arm (:312-313) -- and mnMessageApplyUnlock earns them by
# setting that mask's bits (mnmessage.c:287-297), so these four cells are the
# only ones whose art the save can change.  Each surface repeats the source's
# own three-layer locked stack at its fighter's fixed cell
# (mnPlayersVSMakePortraitShadow, :374-426): the fire box every portrait sits
# on (:392-394, the same plate the CSS_SCREEN keeps), the fighter's own shadow
# through the noise combiner (:403-408, PRIM 0x30 over NOISE, :366-367), and
# the question mark at ENV 5B/41/33 / PRIM C4/B9/A9 (:414-422).  One surface
# cannot serve all four cells because the four shadow sprites are four
# distinct rasters, not one shared stencil.  They are surfaces and not OBJ
# images because one 45x43 cell is 36x34 at the frame's 4/5 and lands in a
# 64x64 cell (8,192 B): four of them do not fit the OBJ pack beside the text
# budget, while a BG2 re-blit at entry costs one NitroFS open on a load frame.
# The runtime blits a newcomer's surface over the plate's portrait exactly
# when ndsMenuShellCssSaveLocked says the save has not earned him, so a fresh
# save shows four locked cells and an earned unlock shows the portrait.
CSS_LOCKED_CELLS = (
    # (fkind, portrait, token suffix); portraits are CSS_PORTRAIT_FKIND read
    # backwards (mnplayersvs.c:2120 GetFighterKind order).
    (4, 0, "LUIGI"),
    (7, 5, "CAPTAIN"),
    (11, 6, "NESS"),
    (10, 11, "PURIN"),
)


def css_locked_surface(fkind: int, portrait: int, token: str) -> SurfaceSpec:
    x, y = css_portrait_pos(portrait)
    return SurfaceSpec(
        f"CSS_LOCKED_{token}",
        (Placement("MNPlayersPortraits",
                   "llMNPlayersPortraitsPortraitFireBgSprite",
                   x, y, False),
         Placement("MNPlayersPortraits", CSS_SHADOW[fkind], x, y, False,
                   noise=CSS_SHADOW_NOISE),
         Placement("MNPlayersPortraits",
                   "llMNPlayersPortraitsPortraitQuestionMarkSprite", x, y,
                   False, (0xC4, 0xB9, 0xA9),
                   env=(0x5B, 0x41, 0x33))),
        None, under=css_screen_parts_vanilla(), box=(x, y, CSS_PORTRAIT_W,
                                                     CSS_PORTRAIT_H))


for _fkind, _portrait, _token in CSS_LOCKED_CELLS:
    SURFACE_SOURCES.append(css_locked_surface(_fkind, _portrait, _token))

# (e) THE PLAYER PANEL.  `mnPlayersVSMakeGate` (:1010) builds one CI4 card per
# slot at `(player * 69 + 22, 126)` and picks its PALETTE by player colour and
# player kind -- `mnPlayersVSSetGateLUT`, :900, eight `llMNPlayersCommonGate
# {Man,Com}<N>PLUT` tables -- so the card is one artwork and eight colourways.
# An EMPTY slot additionally has its two shutter doors closed over it
# (`door_offset` 41: left at `p*69+22`, right at `p*69+47`, :640), which is
# exactly the card's own 66 px width.
#
# Three surfaces per slot, blitted on a kind change, is what a palette swap
# costs on a direct-colour DS bitmap; the alternative was twelve more OBJ cells
# of 53x73, which does not fit a 64x64 cell OR the free bank.
#
# ---------------------------------------------------------------------------
# P2-1k, owner findings (a) and (b): WHAT AN OCCUPIED GATE ACTUALLY DRAWS.
# ---------------------------------------------------------------------------
#
# The owner's report is "the preview boxes aren't rendering the fighter", and
# the source's answer is `mnPlayersVSMakeNameAndEmblem` (mnplayersvs.c:578),
# which `mnPlayersVSMakeGate` builds onto its own GObj (:1110-1113) and
# `mnPlayersVSUpdateNameAndEmblem` (:2397) re-makes every time the slot's
# fighter or kind changes.  It is two sprites and nothing else:
#
#   the SERIES EMBLEM `llFTEmblemSprites<Series>Sprite` at `(p*69+24, 143)`,
#     modulated 0x1E1E1E when the slot is `nFTPlayerKindMan` and 0x444444
#     otherwise (:619-630) -- so the tint is per PLAYER KIND, not per fighter;
#   the FIGHTER NAME `llMNPlayersCommon<Fighter>TextSprite` at `(p*69+22, 201)`,
#     with no primitive set at its draw site, so it keeps the sprite's own white.
#
# THE NAME AND THE CP LEVEL ROW ARE THE SAME ROW, and that is what makes three
# fighter states rather than two.  `mnPlayersVSUpdateHandicapLevel` opens with
# `mnPlayersVSHideFighterName` (:2788), which hides the name_emblem GObj's
# SECOND SObj -- the name (:2575-2585) -- and then puts CP LEVEL at y 201 and
# its colon at y 202, exactly where the name was.  That row is built only when
# handicap is on or the slot is a CPU (:1115), and
# `mnPlayersVSHandicapLevelProcUpdate` DESTROYS it the moment the slot stops
# being a settled fighter (:2689).  So a human slot shows its name; a settled
# CPU slot shows CP LEVEL instead; and a CPU slot whose token is in the
# cursor's hand shows the name again.
#
# WHY SURFACES AND NOT OBJ CELLS.  The emblem is 64x48 and a name up to 47x16,
# so one fighter's pair at the frame's own 4/5 is a 64x64 cell plus a 64x16 one
# = 10,240 B for ONE fighter, against the 3,456 B of free main OBJ P2-1j left
# (`docs/archive/p2/P2-1c-vram-map.md`).  As part of the gate SURFACE they cost bank E
# nothing, and folding them into the card rather than giving them their own
# surface keeps the runtime a single "which surface does this slot want" choice:
# every state of a slot is ONE blit that overwrites the last exactly.
#
# EVERY STATE SHARES ONE DECLARED BOX (`box=` below), which is P2-1k fixing a
# defect the pre-P2-1k bake shipped: the NA variant's shutter doors are 92
# source rows against the card's 91, so its canvas came out 53x74 while
# MAN/COM came out 53x73 and re-occupying an empty slot left a stale row of
# door art.  The box is the union -- the card's own x span (66) and the doors'
# own y span (92) -- and `convert_surface` refuses any placement that escapes
# it.
CSS_GATE_BOX = (22, 126, 66, 92)
CSS_EMBLEM_SYMBOL = ("llFTEmblemSpritesMarioSprite",
                     "llFTEmblemSpritesFoxSprite",
                     # mnPlayersVSMakeNameAndEmblem indexes Luigi (fkind 4)
                     # to the Mario-series emblem in the source table.
                     "llFTEmblemSpritesMarioSprite",
                     "llFTEmblemSpritesDonkeySprite",
                     "llFTEmblemSpritesFZeroSprite",
                     "llFTEmblemSpritesMetroidSprite",
                     "llFTEmblemSpritesZeldaSprite",
                     # mnPlayersVSMakeNameAndEmblem: Pikachu (fkind 9) draws
                     # the Pocket Monsters series emblem.
                     "llFTEmblemSpritesPMonstersSprite",
                     # Yoshi (fkind 6) draws his own series emblem.
                     "llFTEmblemSpritesYoshiSprite",
                     "llFTEmblemSpritesMotherSprite",
                     "llFTEmblemSpritesPMonstersSprite",
                     "llFTEmblemSpritesKirbySprite")
CSS_NAME_SYMBOL = ("llMNPlayersCommonMarioTextSprite",
                   "llMNPlayersCommonFoxTextSprite",
                   "llMNPlayersCommonLuigiTextSprite",
                   "llMNPlayersCommonDKTextSprite",
                   "llMNPlayersCommonCaptainFalconTextSprite",
                   "llMNPlayersCommonSamusTextSprite",
                   "llMNPlayersCommonLinkTextSprite",
                   "llMNPlayersCommonPikachuTextSprite",
                   "llMNPlayersCommonYoshiTextSprite",
                   "llMNPlayersCommonNessTextSprite",
                   "llMNPlayersCommonJigglypuffTextSprite",
                   "llMNPlayersCommonKirbyTextSprite")
CSS_FIGHTER_TOKEN = ("MARIO", "FOX", "LUIGI", "DONKEY", "CAPTAIN", "SAMUS", "LINK",
                     "PIKACHU", "YOSHI",
                     "NESS",
                     "PURIN",
                     "KIRBY")
# P4: each compiled Remix selection's series emblem and name, from the donor's
# extended FTEmblemSprites (0x14) and MNPlayersCommon (0x11), at the same draw
# sites (add_to_css: logo, name_texture). Entries are (o2r, symbol) pairs.
if P4_CSS is not None:
    for _p4 in P4_CSS["fighters"]:
        CSS_EMBLEM_SYMBOL += (p4_sprite("logos", _p4["logo_sprite"]),)
        CSS_NAME_SYMBOL += (p4_sprite("names", _p4["name_sprite"]),)
        CSS_FIGHTER_TOKEN += (_p4["token"],)
CSS_TINT_MAN = (0x1E, 0x1E, 0x1E)
CSS_TINT_COM = (0x44, 0x44, 0x44)
# (token suffix, gate LUT, doors shut, fighter index or None, emblem tint,
#  draws the name)
CSS_GATE_STATES = [
    ("NA", "GateCom%dPLUT", True, None, None, False),
    ("MAN", "GateMan%dPLUT", False, None, None, False),
    ("COM", "GateCom%dPLUT", False, None, None, False),
]
# Runtime state ids are state-major (`all MAN`, then `all COM`, then `all
# HOLD`). P2-2's Team-Battle path indexes the generated [team][player][state]
# block arithmetically, so generate in that same order. The old fighter-major
# ordering happened to be hidden by the explicit FFA lookup table and made
# Team panels select the wrong Mario/Fox state for several indices.
for _prefix, _lut, _tint, _with_name in (
        ("MAN", "GateMan%dPLUT", CSS_TINT_MAN, True),
        ("COM", "GateCom%dPLUT", CSS_TINT_COM, False),
        ("HOLD", "GateCom%dPLUT", CSS_TINT_COM, True)):
    for _f, _name in enumerate(CSS_FIGHTER_TOKEN):
        CSS_GATE_STATES.append(
            (f"{_prefix}_{_name}", _lut, False, _f, _tint, _with_name))


def css_gate(player: int, state: str, lut: str, shut: bool,
             fighter: int | None, tint, with_name: bool,
             gate_color: int | None = None,
             team_label: str | None = None,
             token_prefix: str = "CSS_GATE") -> SurfaceSpec:
    lut_player = (player + 1) if gate_color is None else (gate_color + 1)
    parts = [Placement("MNPlayersCommon", "llMNPlayersCommonRedCardSprite",
                       *css_card_pos(player, 22, 126), False,
                       lut_symbol="llMNPlayersCommon" + (lut % lut_player),
                       scale=CSS_CARD_SCALE)]
    if shut:
        parts.append(Placement("MNPlayersCommon",
                               "llMNPlayersCommonSmashLogoCardLeftSprite",
                               *css_card_pos(player, 22, 126), False,
                               scale=CSS_CARD_SCALE))
        parts.append(Placement("MNPlayersCommon",
                               "llMNPlayersCommonSmashLogoCardRightSprite",
                               *css_card_pos(player, 47, 126), False,
                               scale=CSS_CARD_SCALE))
    if fighter is not None:
        emblem = CSS_EMBLEM_SYMBOL[fighter]
        if not isinstance(emblem, tuple):
            emblem = ("FTEmblemSprites", emblem)
        parts.append(Placement(emblem[0], emblem[1],
                               *css_card_pos(player, 24, 143), False, tint,
                               scale=CSS_CARD_SCALE))
        if with_name:
            name = CSS_NAME_SYMBOL[fighter]
            if not isinstance(name, tuple):
                name = ("MNPlayersCommon", name)
            parts.append(Placement(name[0], name[1],
                                    *css_card_pos(player, 22, 201), False,
                                    trim_clear=name[0].startswith("p4:"),
                                    scale=CSS_CARD_SCALE))
    if team_label is not None:
        # mnPlayersVSMakeTeamSelect, mnplayersvs.c:487: RED/BLUE/GREEN is a
        # 24x10 source sprite at (player*69+34, 131), above the card.  It is
        # folded into the panel surface instead of consuming scarce main OBJ
        # VRAM; changing team already re-blits this same panel in the source.
        parts.append(Placement("MNPlayersCommon", team_label,
                               *css_card_pos(player, 34, 131), False,
                               scale=CSS_CARD_SCALE))
    box = (*css_card_pos(player, CSS_GATE_BOX[0], CSS_GATE_BOX[1]),
           css_card_len(CSS_GATE_BOX[2]), css_card_len(CSS_GATE_BOX[3]))
    return SurfaceSpec(f"{token_prefix}_{player}_{state}", tuple(parts), None,
                       under=css_screen_parts(), box=box)


for _player in range(4):
    for _state, _lut, _shut, _fighter, _tint, _name in CSS_GATE_STATES:
        SURFACE_SOURCES.append(
            css_gate(_player, _state, _lut, _shut, _fighter, _tint, _name))

# P2-2a. Team Battle uses the SAME card sprite with a TEAM color instead of the
# physical player color (`mnPlayersVSUpdateGateAll`, mnplayersvs.c:1847): red
# selects color id 0 / Gate*1P, blue id 1 / Gate*2P, green id 3 / Gate*4P.
# The team selector itself is the source's RED/BLUE/GREEN sprite at y=131.
# Direct-color BG2 has no runtime TLUT, so bake the three exact outcomes per
# panel state.  These cost ROM only; they consume no additional OBJ VRAM.
CSS_TEAM_GATE = (
    ("RED", 0, "llMNPlayersCommonRedLabelSprite"),
    ("BLUE", 1, "llMNPlayersCommonBlueLabelSprite"),
    ("GREEN", 3, "llMNPlayersCommonGreenLabelSprite"),
)
for _team_name, _gate_color, _team_label in CSS_TEAM_GATE:
    for _player in range(4):
        for _state, _lut, _shut, _fighter, _tint, _name in CSS_GATE_STATES:
            SURFACE_SOURCES.append(css_gate(
                _player, _state, _lut, _shut, _fighter, _tint, _name,
                gate_color=_gate_color,
                token_prefix=f"CSS_GATE_TEAM_{_team_name}"))

# The source's RED/BLUE/GREEN selector is a separate display object on DL link
# 34 (mnplayersvs.c:487-507), one layer in front of the fighter camera's link 33.
# Folding it into the BG2 gate made the 3D fighter cover it. Keep the palette
# variants above label-free and bake the twelve tiny selector rasters separately;
# runtime places them on foreground BG3, which costs ROM rather than OBJ VRAM.
# Keep this block contiguous in [team][player] order for cheap runtime indexing.
for _team_name, _gate_color, _team_label in CSS_TEAM_GATE:
    for _player in range(4):
        SURFACE_SOURCES.append(SurfaceSpec(
            f"CSS_TEAM_SELECT_{_team_name}_{_player}",
            (Placement("MNPlayersCommon", _team_label,
                       *css_card_pos(_player, 34, 131), False,
                       scale=CSS_CARD_SCALE),),
            None))

# P2-1N (owner round 7, 2026-08-19). Three formerly font-composed elements
# ship the source's own sprites, as toggleable surface states over the CSS
# base — the same state machinery as the gates above.
#
# (1) READY TO FIGHT: `mnPlayersVSMakeReady` draws the 320x17 banner band
# (`ReadyBannerSprite`, PRIM F4/56/7F over ENV black) at (0,71) and the
# `ReadyToFightTextSprite` (ENV FF/CA/13, PRIM FF/FF/9D) at (50,76); the
# blink is 40/30 (`mnPlayersVSReadyProcUpdate`), already transcribed in the
# shell. ON composites both over the base; OFF is the base alone, so the
# blink is a two-state swap exactly like a gate's.
CSS_READY_BOX = (0, 71, 320, 22)
CSS_READY_PARTS = (
    Placement("MNPlayersCommon", "llMNPlayersCommonReadyBannerSprite",
              0, 71, False, (0xF4, 0x56, 0x7F),
              tile=(320, 17), period=(8, None)),
    # Its texels are a ramp down the letters, dark at their edges: without the
    # second colour one row of seven showed.
    Placement("MNPlayersCommon", "llMNPlayersCommonReadyToFightTextSprite",
              50, 76, False, (0xFF, 0xFF, 0x9D), env=(0xFF, 0xCA, 0x13)),
)
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_READY_ON",
    # The band WRAPS: the source draws the banner with masks=3 (an 8-texel
    # horizontal period) and lrs=320, so the red gradient lines repeat across
    # the whole screen (owner finding, 2026-08-19 — placing the sprite once
    # left the lines off everywhere past its native width).
    CSS_READY_PARTS,
    None, under=css_screen_parts(), box=CSS_READY_BOX))
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_READY_OFF", (), None, under=css_screen_parts(), box=CSS_READY_BOX))

# 1P uses the same READY banner/text sprites and 40/30 visibility rule as the
# VS CSS (`mnPlayers1PGameMakeReady`, :3152).  Give it its own restore base so
# toggling the banner never paints VS-only portrait treatment into the 1P
# screen underneath.
SURFACE_SOURCES.append(SurfaceSpec(
    "ONEP_READY_ON", CSS_READY_PARTS, None,
    under=onep_css_screen_parts(), box=CSS_READY_BOX))
SURFACE_SOURCES.append(SurfaceSpec(
    "ONEP_READY_OFF", (), None,
    under=onep_css_screen_parts(), box=CSS_READY_BOX))

# P7 C1 (2026-10-19): with Remix contents compiled, the 1P select is the
# native screen's one-card mode (nds_menu_shell_css.c sCssOneP) on Remix's
# grid. Its base is the grid over the 1P select's own lower half (the red
# card, OPTION, LEVEL and STOCK), the title, BACK and the time selector lifted
# with the header (CSS_HEADER_DY) as the VS screen lifts its own. Its states:
# the time, the five levels, the card's emblem and name for every selection
# the VS screen has a gate for (CSS_FIGHTER_TOKEN order: ONEP_P4_GATE_F<n>),
# and the READY band.
if P4_CSS is not None:
    def onep_p4_css_screen_parts() -> tuple[Placement, ...]:
        dy = CSS_HEADER_DY
        return tuple(list(p4_css_screen_parts()) + [
            Placement("MNPlayers1PMode", "llMNPlayers1PModeRedCardSprite",
                      25, 127, False),
            Placement("MNPlayersCommon", "llMNPlayersCommon1PTextSprite",
                      33, 132, False, (0x00, 0x00, 0x00)),
            Placement("MNPlayers1PMode", "", 157, 136, False,
                      fill=(0x57, 0x60, 0x88, 0xFF), size=(163, 5)),
            Placement("MNPlayers1PMode", "llMNPlayers1PMode1PlayerGameTextSprite",
                      27, 24 + dy, False, (0xE3, 0xAC, 0x04)),
            Placement("MNPlayersCommon", "llMNPlayersCommonBackButtonSprite",
                      244, 23 + dy, False),
            Placement("MNPlayers1PMode", "llMNPlayers1PModeOptionTextSprite",
                      180, 129, False, (0xAF, 0xB1, 0xCC),
                      env=(0x00, 0x00, 0x00)),
            Placement("MNPlayers1PMode", "llMNPlayers1PModeOptionOutlineSprite",
                      128, 141, False, (0x57, 0x60, 0x88),
                      tile=(184, 64), period=(None, 32)),
            Placement("MNPlayers1PMode", "llMNPlayers1PModeLevelColonTextSprite",
                      145, 159, False, (0xC5, 0xB6, 0xA7)),
            Placement("MNPlayers1PMode", "llMNPlayers1PModeStockColonTextSprite",
                      144, 179, False, (0xC5, 0xB6, 0xA7)),
        ])

    _ONEP_P4 = onep_p4_css_screen_parts()
    SURFACE_SOURCES.append(SurfaceSpec("ONEP_P4_CSS_SCREEN", _ONEP_P4,
                                       MENU_FIELD))
    for _token, _symbol, _x, _y in (
            ("5", "llMNPlayersCommon5DarkSprite", 196, 23),
            ("INF", "llMNPlayersCommonInfinityDarkSprite", 194, 24)):
        SURFACE_SOURCES.append(SurfaceSpec(
            f"ONEP_P4_TIME_{_token}",
            (Placement("MNPlayersCommon", "llMNPlayersCommonTimeSelectorSprite",
                       140, 22 + CSS_HEADER_DY, False),
             Placement("MNPlayersCommon", _symbol, _x, _y + CSS_HEADER_DY,
                       False, (0xFF, 0xFF, 0xFF), env=(0x32, 0x1C, 0x0E))),
            None, under=_ONEP_P4, box=(140, 22 + CSS_HEADER_DY, 90, 16)))
    for _token, _symbol, _x, _rgb in ONEP_LEVEL_STATES:
        SURFACE_SOURCES.append(SurfaceSpec(
            f"ONEP_P4_LEVEL_{_token}",
            (Placement("MNPlayersDifficulty", _symbol, _x, 159, False, _rgb),),
            None, under=_ONEP_P4, box=ONEP_LEVEL_BOX))
    SURFACE_SOURCES.append(SurfaceSpec(
        "ONEP_P4_GATE_EMPTY", (), None, under=_ONEP_P4, box=ONEP_GATE_BOX))
    for _index in range(len(CSS_FIGHTER_TOKEN)):
        _emblem = CSS_EMBLEM_SYMBOL[_index]
        if not isinstance(_emblem, tuple):
            _emblem = ("FTEmblemSprites", _emblem)
        _name = CSS_NAME_SYMBOL[_index]
        if not isinstance(_name, tuple):
            _name = ("MNPlayersCommon", _name)
        SURFACE_SOURCES.append(SurfaceSpec(
            f"ONEP_P4_GATE_F{_index}",
            (Placement(_emblem[0], _emblem[1], 35, 144, False,
                       (0x00, 0x00, 0x00)),
             Placement(_name[0], _name[1], 33, 202, False,
                       trim_clear=_name[0].startswith("p4:"))),
            None, under=_ONEP_P4, box=ONEP_GATE_BOX))
    SURFACE_SOURCES.append(SurfaceSpec(
        "ONEP_P4_READY_ON", CSS_READY_PARTS, None,
        under=_ONEP_P4, box=CSS_READY_BOX))
    SURFACE_SOURCES.append(SurfaceSpec(
        "ONEP_P4_READY_OFF", (), None, under=_ONEP_P4, box=CSS_READY_BOX))

    # The puck fighter's record (mnPlayers1PGameMakeFighterRecord :1469-1561):
    # HIGH SCORE in the menu font, grey, set by mnPlayers1PGameMakeString's
    # own advance (:358-399: each letter's width plus GetCharacterSpacing's
    # pair rule, three for a space) from (142,201); the bonus count's
    # parentheses in blue at (258,199) and (286,199). The digits are keyed
    # glyphs the runtime places (BONUS_DIGIT_* grey, ONEP_P4_BLUE_DIGIT_*),
    # the best difficulty the 1P mode file's Smash logo in its colour at
    # (126,198) (ONEP_P4_RECORD_LOGO_*).
    def onep_record_string(text: str, x: float, y: int, rgb) -> list:
        widths = (5, 4, 4, 4, 4, 4, 4, 4, 3, 4, 4, 4, 5, 5, 4, 4, 5, 4, 4, 5,
                  4, 5, 5, 5, 5, 4)
        parts = []
        for index, char in enumerate(text):
            if char == " ":
                x += 3
                continue
            following = text[index + 1] if index + 1 < len(text) else ""
            if char == "A":
                spacing = 0 if following in "FPTVY" and following else 1
            elif char in "FPVY":
                spacing = 0 if following in "AT" and following else 1
            elif char in "QT":
                spacing = 1 if following in "'." and following else 0
            else:
                spacing = 0 if following == "T" else 1
            parts.append(Placement("MNCommonFonts",
                                   f"llMNCommonFontsLetter{char}Sprite",
                                   int(x), y, False, rgb))
            x += widths[ord(char) - ord("A")] + spacing
        return parts

    ONEP_RECORD_BOX = (120, 194, 180, 18)
    SURFACE_SOURCES.append(SurfaceSpec(
        "ONEP_P4_RECORD_ON",
        tuple(onep_record_string("HIGH SCORE", 142, 201, (0x7E, 0x7C, 0x77)) + [
            Placement("MNPlayers1PMode",
                      "llMNPlayers1PModeOpeningParenthesisSprite", 258, 199,
                      False, (0x40, 0x6F, 0xCD)),
            Placement("MNPlayers1PMode",
                      "llMNPlayers1PModeClosingParenthesisSprite", 286, 199,
                      False, (0x40, 0x6F, 0xCD))]),
        None, under=_ONEP_P4, box=ONEP_RECORD_BOX))
    SURFACE_SOURCES.append(SurfaceSpec(
        "ONEP_P4_RECORD_OFF", (), None, under=_ONEP_P4, box=ONEP_RECORD_BOX))
    for _level, _rgb in enumerate(((0x41, 0x6F, 0xE4), (0x8D, 0xBB, 0x5A),
                                   (0xE4, 0xBE, 0x41), (0xE4, 0x78, 0x41),
                                   (0xE4, 0x41, 0x41)), start=1):
        SURFACE_SOURCES.append(SurfaceSpec(
            f"ONEP_P4_RECORD_LOGO_{_level}",
            (Placement("MNPlayers1PMode", "llMNPlayers1PModeSmashLogoSprite",
                       0, 0, False, _rgb),),
            None, box=(0, 0, 16, 11)))
    for _digit in range(10):
        SURFACE_SOURCES.append(SurfaceSpec(
            f"ONEP_P4_BLUE_DIGIT_{_digit}",
            (Placement("IFCommonDigits", f"llIFCommonDigits{_digit}Sprite",
                       0, 0, False, (0x40, 0x6F, 0xCD),
                       env=(0x00, 0x00, 0x00)),),
            None, box=(0, 0, 8, 10)))

# The band GObj above is display link 38 through mnPlayersVSMakeReadyCamera
# (priority 10), whereas PRESS/START below it is display link 28 through the
# player-kind camera (priority 50). BG2 carries the state/restoration copy used
# by the portrait-flash patch family, but cannot sit in front of OBJ on DS.
# Ship a keyed foreground-only copy of the link-38 GObj as well; runtime clears
# this exact rectangle when the blink turns off. That preserves the source's
# split depth without promoting the link-28 PRESS/START sprites over the hand.
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_READY_FOREGROUND", CSS_READY_PARTS, None, box=CSS_READY_BOX))

# P2-1 closeout: source portrait-flash layering, including its overlap with the
# READY camera.  The flash camera priority is 73, portrait 70, READY 10; camera
# rendering runs back-to-front by that priority, so READY wins where its band
# crosses either Mario or Fox's flash.  A moving DS OBJ cannot be inserted
# between two pieces already composited in BG2, so bake the tiny 43x41 affected
# rectangles for both flash states and both READY states.  Multiple players can
# select the same mirror fighter; runtime ORs their visible flash GObjs per
# portrait and chooses one of these four exact outcomes.
for _token, _portrait in (() if P4_CSS is not None else
                          (("MARIO", 1), ("FOX", 9), ("LUIGI", 0), ("LINK", 3))):
    _x, _y = css_portrait_pos(_portrait)
    _box = (_x + 1, _y + 1, 43, 41)
    for _ready in (0, 1):
        _ready_parts = CSS_READY_PARTS if _ready else ()
        for _on in (0, 1):
            _under = css_screen_parts(_portrait if _on else None) + _ready_parts
            SURFACE_SOURCES.append(SurfaceSpec(
                f"CSS_FLASH_{_token}_{'ON' if _on else 'OFF'}_READY{_ready}",
                (), None, under=_under, box=_box))

# P4: the same four outcomes per grid cell, in cell order (the runtime indexes
# CSS_FLASH_CELL00_OFF_READY0 + cell * 4 + ready * 2 + on).
if P4_CSS is not None:
    for _cell in P4_CSS["cells"]:
        _box = p4_cell_box(_cell)
        for _ready in (0, 1):
            _ready_parts = CSS_READY_PARTS if _ready else ()
            for _on in (0, 1):
                _under = (css_screen_parts(_cell["cell"] if _on else None) +
                          _ready_parts)
                SURFACE_SOURCES.append(SurfaceSpec(
                    f"CSS_FLASH_CELL{_cell['cell']:02d}_"
                    f"{'ON' if _on else 'OFF'}_READY{_ready}",
                    (), None, under=_under, box=_box))

# P7 U7: a save-locked cell's plate, per cell and READY state (the runtime
# indexes CSS_LOCKED_CELL00_READY0 + cell * 2 + ready), restored over the cell
# whenever a state surface has drawn its unlocked portrait.
if P4_CSS is not None and "none_portrait" in P4_CSS:
    for _cell in P4_CSS["cells"]:
        _box = p4_cell_box(_cell)
        for _ready in (0, 1):
            _ready_parts = CSS_READY_PARTS if _ready else ()
            SURFACE_SOURCES.append(SurfaceSpec(
                f"CSS_LOCKED_CELL{_cell['cell']:02d}_READY{_ready}",
                (), None, under=(p4_css_screen_parts(None, _cell["cell"]) + _ready_parts),
                box=_box))

# The screen-coverage audit normally derives a surface's source ownership from
# `SurfaceSpec.parts`.  These flash surfaces are the one deliberate exception:
# WhiteSquare has to sit BETWEEN the portrait wallpaper and portrait cameras,
# so it lives inside the pre-composited `under` tree rather than `parts` (which
# are drawn last).  `under` also contains many clipped/restoration sprites that
# a token must NOT claim wholesale.  Name only the source symbol this token
# genuinely adds so the audit can prove the shipped flash without weakening its
# normal lexical falsifier.
# The P4 grid flashes every cell (CSS_FLASH_CELL<n>_*), the original grid
# four fighters. Every cell index a grid can have (p4_css.py's
# NDS_P4_CSS_CELLS, 33 now): the audit imports this module without the
# build's NDS_P4_CSS spec.
AUDIT_TOKEN_SYMBOLS = {
    f"SURFACE_CSS_FLASH_{fighter}_{state}_READY{ready}":
        {"llMNPlayersPortraitsWhiteSquareSprite"}
    for fighter in (("MARIO", "FOX", "LUIGI", "LINK") +
                    tuple(f"CELL{_cell:02d}" for _cell in range(64)))
    for state in ("OFF", "ON")
    for ready in (0, 1)
}

# (4) FREE FOR ALL / TEAM BATTLE: `mnPlayersVSMakeLabels` draws the mode
# label at (27,24); the toggle handler tints FFA E3/AC/04 and Team Battle
# 61/AD/49 and swaps the sprite. Two states, same box: 113 wide, the wider
# label's 112, so a toggle leaves the rule selector at x 140 alone.
CSS_MODE_BOX = (27, 24 + CSS_HEADER_DY, 113, 22)
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_MODE_FFA",
    (Placement("MNPlayersGameModes",
               "llMNPlayersGameModesFreeForAllTextSprite",
               27, 24 + CSS_HEADER_DY, False, (0xE3, 0xAC, 0x04)),),
    None, under=css_screen_parts(), box=CSS_MODE_BOX))
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_MODE_TEAM",
    (Placement("MNPlayersGameModes",
               "llMNPlayersGameModesTeamBattleTextSprite",
               27, 24 + CSS_HEADER_DY, False, (0x61, 0xAD, 0x49)),),
    None, under=css_screen_parts(), box=CSS_MODE_BOX))
# P7 C4 (owner, 2026-10-18: Training enabled): the training select is this
# screen with two slots. mnPlayers1PTrainingMakeLabels (:850-885) draws
# TRAINING MODE at (27,24) under the FFA tint and has no rule bar, so its one
# state covers the mode label and the rule selector both: the label, and the
# base where the selector would be.
CSS_MODE_TRAINING_BOX = (27, 22 + CSS_HEADER_DY, 203, 24)
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_MODE_TRAINING",
    (Placement("MNPlayersGameModes",
               "llMNPlayersGameModesTrainingModeTextSprite",
               27, 24 + CSS_HEADER_DY, False, (0xE3, 0xAC, 0x04)),),
    None, under=css_screen_parts(), box=CSS_MODE_TRAINING_BOX))

# (2) BACK: `llMNPlayersCommonBackButtonSprite` at (244,23) — static, so it
# joins the CSS base rather than being a state. The old font composition of
# "BACK" leaves the shell with this landing.
CSS_BACK_BOX = (244, 23 + CSS_HEADER_DY, 50, 24)
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_BACK",
    (Placement("MNPlayersCommon", "llMNPlayersCommonBackButtonSprite",
               244, 23 + CSS_HEADER_DY, False),),
    None, under=css_screen_parts(), box=CSS_BACK_BOX))

# (5) THE RULE BAR (owner, 2026-10-12: "Missing Timer/Stock settings bar").
# mnPlayersVSMakeTimeSelect / MakeStockSelect (:1252/:1305) draw the 90x13
# selector, its arrows part of the art, at (140,22); MakeTimeSetting /
# MakeStockSetting (:1221/:1289) the value in the dark digits under ENV
# 32/1C/0E and PRIM white, right-aligned digit by digit at each sprite's own
# width (MakeGameRuleNumber, :1177), or the Infinity sprite at (194,24). Two
# selector states over the base; the digits and Infinity are KEYED glyphs at a
# dummy origin that the presenter places per value (ndsUiKitBlitSurfacesAt),
# as the bonus select's record digits are. The runtime indexes
# CSS_RULE_DIGIT_0 + digit, so the ten stay contiguous in digit order.
CSS_RULE_BOX = (140, 22 + CSS_HEADER_DY, 90, 16)
for _token, _symbol in (("TIME", "llMNPlayersCommonTimeSelectorSprite"),
                        ("STOCK", "llMNPlayersCommonStockSelectorSprite")):
    SURFACE_SOURCES.append(SurfaceSpec(
        f"CSS_RULE_{_token}",
        (Placement("MNPlayersCommon", _symbol, 140, 22 + CSS_HEADER_DY,
                   False),),
        None, under=css_screen_parts(), box=CSS_RULE_BOX))
for _digit in range(10):
    SURFACE_SOURCES.append(SurfaceSpec(
        f"CSS_RULE_DIGIT_{_digit}",
        (Placement("MNPlayersCommon", f"llMNPlayersCommon{_digit}DarkSprite",
                   0, 0, False, (0xFF, 0xFF, 0xFF), env=(0x32, 0x1C, 0x0E)),),
        None, box=(0, 0, 11, 11)))
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_RULE_INFINITY",
    (Placement("MNPlayersCommon", "llMNPlayersCommonInfinityDarkSprite",
               0, 0, False, (0xFF, 0xFF, 0xFF), env=(0x32, 0x1C, 0x0E)),),
    None, box=(0, 0, 17, 9)))

# (3) The slot doors, for the shutter slide (`mnPlayersVSShutterProcUpdate`:
# 2/tic between 0 = open at the panel edges and 41 = shut meeting at +22/+47;
# the terminal states stay the baked gates). OBJ cells were measured and
# rejected — cell padding costs ~24 KiB against bank E's 9,600 free — so both
# halves bake side by side into ONE keyed, cacheable strip and the animator
# draws two sub-rectangles of the cached raster at the slid positions over
# the open-state underlay. BOTH source sprites are 41x92. They overlap by 16
# source pixels when shut (left x=22..62, right x=47..87); that overlap is the
# zigzag interlock. Keep each whole 41-pixel mask in the cache and let the
# runtime positions recreate the overlap -- slicing at the closed seam would
# throw away the left sprite's interlocking teeth and turn it into a straight
# vertical split.
SURFACE_SOURCES.append(SurfaceSpec(
    "CSS_DOORS",
    (Placement("MNPlayersCommon", "llMNPlayersCommonSmashLogoCardLeftSprite",
               0, 0, False, scale=CSS_CARD_SCALE),
     Placement("MNPlayersCommon", "llMNPlayersCommonSmashLogoCardRightSprite",
               css_card_len(41), 0, False, scale=CSS_CARD_SCALE)),
    None, cacheable=True))


# ---------------------------------------------------------------------------
# P2-1k, owner finding (c): THE STAGE SELECT'S PLAQUE, PLATE AND NAME ART.
# ---------------------------------------------------------------------------
#
# P2-1f shipped this screen's wallpaper, its ten icons and its cursor, and
# composed the two TEXT elements out of the menu font.  Everything else on the
# right-hand third -- the wooden circle the emblem sits in, the three-part name
# plate, the two decal fills, the tiled preview field -- was never converted,
# which is what "still needs lots of work" names.  `mnMapsFuncStart` builds the
# screen at :1654-1660 and the sites are:
#
#   mnMapsMakePreviewWallpaper (:919) llMNMapsTilesSprite every 16 px from 43
#                              to 139 at y 130 (7 copies, 16x82 each)
#   mnMapsMakePlaque   (:372)  llMNMapsWoodenCircleSprite at (189,124)
#   mnMapsLabelsProcDisplay (:389) gDPFillRectangle 160,128..320,134 at prim
#                              57/60/88 alpha FF, then 194,189..268,193 at black
#                              alpha 33 -- both G_RM_AA_XLU_SURF, so both are
#                              composited here at their own alpha
#   mnMapsMakeLabels   (:409)  llMNMapsStageSelectTextSprite at (172,122)
#                              through the IA lerp ENV 00/00/00 PRIM AF/B1/CC,
#                              then PlateLeft at (174,191), PlateMiddle every
#                              4 px from 186 to 258, PlateRight at (262,191)
#   mnMapsMakeEmblem   (:780)  llFTEmblemSprites<Series>Sprite at (189,124) +
#                              mnMapsSetLogoPosition's own per-gkind offset,
#                              tinted 5C/22/00; RANDOM instead draws
#                              llMNMapsQuestionMarkSprite at (223,144)
#   mnMapsMakeName     (:578)  llMNMaps<Ground>TextSprite at (183,196) in BLACK
#                              -- mnMapsSetNamePosition's REGION_US branch is a
#                              CONSTANT for every ground (:568), the per-ground
#                              table above it being the JP layout
#
# DRAW ORDER IS THE CAMERAS', AND IT RUNS THE OPPOSITE WAY TO INTUITION.  Each
# `mnMapsMake*Camera` passes its own `dl_link_priority` (objhelper.c:513) and a
# HIGHER value is drawn EARLIER, i.e. further back.  Two unambiguous cases in
# this same file prove the direction rather than assuming it: the WALLPAPER is
# 80 and must be the backmost thing on the screen, and the CURSOR is 50 against
# the ICONS' 60 and must draw over the icon it frames.  So the order is
# wallpaper 80, preview wallpaper 70, icons 60, cursor 50, PLAQUE 40, LABELS
# 30, name+emblem 20 -- which puts the STAGE SELECT text and the name plate IN
# FRONT of the wooden circle, not behind it.  They overlap: the circle spans
# (189,124)..(273,209) and the text (172,122)..(284,141).
SSS_EMBLEM_TINT = (0x5C, 0x22, 0x00)
# P5's grid has a third row: the lower block moves down by its growth
# (scripts/p5/p5_stages.py LOWER_DY), every y below the grid with it.
SSS_DY = P5_SSS["lower_dy"] if P5_SSS is not None else 0
# mnMapsSetLogoPosition, :752 -- indexed by gkind.  The tenth entry {34,20} is
# unreachable: gkind 0xDE takes the other branch and gets its own fixed site.
SSS_LOGO_POS = ((3, 19), (3, 19), (3, 20), (2, 20), (3, 17),
                (-1, 19), (1, 20), (1, 20), (3, 19))
# mnMapsMakeName's own offsets[], :581 -- gkind order.
SSS_NAME_SYMBOL = (
    "llMNMapsPeachsCastleTextSprite", "llMNMapsSectorZTextSprite",
    "llMNMapsCongoJungleTextSprite", "llMNMapsPlanetZebesTextSprite",
    "llMNMapsHyruleCastleTextSprite", "llMNMapsYoshisIslandTextSprite",
    "llMNMapsDreamLandTextSprite", "llMNMapsSaffronCityTextSprite",
    "llMNMapsMushroomKingdomTextSprite")
# mnMapsMakeEmblem's own offsets[], :784 -- gkind order, Mario twice.
SSS_EMBLEM_SYMBOL = (
    "llFTEmblemSpritesMarioSprite", "llFTEmblemSpritesFoxSprite",
    "llFTEmblemSpritesDonkeySprite", "llFTEmblemSpritesMetroidSprite",
    "llFTEmblemSpritesZeldaSprite", "llFTEmblemSpritesYoshiSprite",
    "llFTEmblemSpritesKirbySprite", "llFTEmblemSpritesPMonstersSprite",
    "llFTEmblemSpritesMarioSprite")
# mnMapsGetGroundKind, :455.  DERIVED, not copied from mnMapsGetSlot: that
# function is slot-of-gkind, and the numeric gkind values come from
# mnMapsMakeIcons indexing its icon table BY GKIND (:537) -- Castle->
# PeachsCastle=0, Jungle->CongoJungle=2, Hyrule->HyruleCastle=4,
# Zebes->PlanetZebes=3, Inishie->MushroomKingdom=8, Yoster->YoshisIsland=5,
# Pupupu->DreamLand=6, Sector->SectorZ=1, Yamabuki->SaffronCity=7.
SSS_SLOT_GKIND = (0, 2, 4, 3, 8, 5, 6, 1, 7, 0xDE)

# ---------------------------------------------------------------------------
# P2-1L, owner finding (6): THE STAGE ICONS FILL THEIR CELL.
# ---------------------------------------------------------------------------
#
# `mnMapsMakeIcons` (:528) draws a 48x36 icon on a 50 px column pitch and a
# 38 px row pitch -- `x = slot * 50 + 30`, `y = 30 | 68`, :540-:548 -- so the
# source's grid is a near-continuous mosaic with a 2 px gutter on both axes.
# P2-1f baked the icons at 5/8 instead (30x23) and centred them in the 4/5
# footprint, which is 8 columns and 6 rows of stone showing inside every cell
# and a grid that reads as small pictures floating far apart.  5/8 was a CELL
# fact, not a layout one: at the frame's own 4/5 the 62x50 cursor frame lands
# in a 64x64 OBJ cell (8,192 B) against a 64x32 one (4,096 B) at 5/8.
#
# The icons stop being OBJs, exactly as P2-1j's locked portrait cells did: the
# grid is fixed for the life of the screen (the lock set is a compile-time
# constant), so it belongs in the backdrop, where 4/5 costs no cell at all.
# Only the CURSOR still has to be an OBJ, and its own 4/5 is paid for by the
# 4,096 bytes finding (5) gave back.
#
# mnMapsMakeIcons' own offsets[], :513 -- gkind order, exactly the order
# SSS_NAME_SYMBOL and SSS_EMBLEM_SYMBOL are in.
SSS_ICON_SYMBOL = (
    "llMNMapsPeachsCastleSprite", "llMNMapsSectorZSprite",
    "llMNMapsCongoJungleSprite", "llMNMapsPlanetZebesSprite",
    "llMNMapsHyruleCastleSprite", "llMNMapsYoshisIslandSprite",
    "llMNMapsDreamLandSprite", "llMNMapsSaffronCitySprite",
    "llMNMapsMushroomKingdomSprite")
# Which grounds this build HAS. Same bound the shell's NDS_SSS_GROUND_MASK
# carries (`LBBACKUP_MASK_STAGE(nGRKindPupupu)`).
# P2-4: gkind 5 (Yoster) joins when the bake runs with NDS_STAGE_YOSTER=1,
# matching the shell mask in src/nds/nds_menu_shell_sss.c. Default bake is
# unchanged (Dream Land only) so flag-off ROMs keep their verified kit.
# P2-4: one contributing tuple per landed stage rather than a conditional
# that doubles per flag. Dream Land is 6, Yoshi's Island 5, Peach's Castle 0.
def _sss_built_gkind() -> tuple[int, ...]:
    return (
        (6,)
        + ((5,) if os.environ.get("NDS_STAGE_YOSTER") == "1" else ())
        + ((0,) if os.environ.get("NDS_STAGE_CASTLE") == "1" else ())
        + ((2,) if os.environ.get("NDS_STAGE_JUNGLE") == "1" else ())
        + ((3,) if os.environ.get("NDS_STAGE_ZEBES") == "1" else ())
        + ((4,) if os.environ.get("NDS_STAGE_HYRULE") == "1" else ())
        + ((7,) if os.environ.get("NDS_STAGE_YAMABUKI") == "1" else ())
        + ((8,) if os.environ.get("NDS_STAGE_INISHIE") == "1" else ())
        + ((1,) if os.environ.get("NDS_STAGE_SECTOR") == "1" else ())
    )


SSS_BUILT_GKIND = _sss_built_gkind()
# THE LOCKED CELL IS THE ONE THING HERE THE SOURCE DOES NOT DRAW.
# `mnMapsMakeIcons` simply SKIPS a locked ground (:534), which on a build with
# one ground would leave nine empty cells and an invisible grid, so P2-1f put
# the character select's own locked plate in them instead.  It is a substitute
# for an icon, not source art for this position, and it is therefore given the
# ICON's cell rather than its own 45x43 proportions -- a 4/5 bake would be
# 36x34 and overlap the next row (the DS row pitch is 30), and any aspect-
# preserving fit would leave the two kinds of cell on different rows.  The
# distortion is entirely inside our own addition; no source artwork is
# stretched by it.
SSS_LOCKED_SYMBOL = "llMNPlayersPortraitsPortraitQuestionMarkSprite"
SSS_ICON_DEST = (38, 29)


def sss_icon_pos(slot: int) -> tuple[int, int]:
    """mnMapsMakeIcons, :540/:546 -- `slot * 50 + 30` folded per row."""
    if P5_SSS is not None:
        cell = P5_SSS["cells"][slot]
        return (cell["x"], cell["y"])
    return (((slot % 5) * 50) + 30, 30 if slot < 5 else 68)


def sss_slot_count() -> int:
    return len(P5_SSS["cells"]) if P5_SSS is not None else 10


def sss_slot_gkind(slot: int) -> int:
    return P5_SSS["cells"][slot]["gkind"] if P5_SSS is not None else SSS_SLOT_GKIND[slot]


def p5_sss_icon_parts() -> tuple[Placement, ...]:
    """The owner's 6x3 grid (2026-10-12): Remix's 40x30 STAGE_ICONS for every
    cell and RANDOM, filling the source's 48x36 cell, as the P4 character
    select draws Remix's portraits for every cell. A vanilla stage this build
    does not have, a P5 stage not landed and the spare cell take the locked
    plate."""
    parts = []
    for cell in P5_SSS["cells"]:
        x, y = cell["x"], cell["y"]
        gkind = cell["gkind"]
        built = (gkind == 0xDE or
                 (gkind < 9 and gkind in SSS_BUILT_GKIND) or
                 (9 <= gkind < 0xDE and not cell["locked"]))
        if built:
            o2r, symbol = p5_sprite("icons", cell["icon"])
            parts.append(Placement(o2r, symbol, x, y, False, dest=SSS_ICON_DEST))
        else:
            parts.append(Placement("MNPlayersPortraits", SSS_LOCKED_SYMBOL,
                                   x, y, False, dest=SSS_ICON_DEST))
    return tuple(parts)


def sss_icon_parts() -> tuple[Placement, ...]:
    if P5_SSS is not None:
        return p5_sss_icon_parts()
    parts = []
    for slot in range(10):
        gkind = SSS_SLOT_GKIND[slot]
        x, y = sss_icon_pos(slot)
        if gkind == 0xDE:
            # mnMapsMakeIcons' own slot-9 branch (:542): RANDOM draws its own
            # icon.  The shell's cursor still cannot land on it.
            parts.append(Placement("MNMaps", "llMNMapsRandomSmallSprite",
                                   x, y, False))
        elif gkind in SSS_BUILT_GKIND:
            parts.append(Placement("MNMaps", SSS_ICON_SYMBOL[gkind],
                                   x, y, False))
        else:
            parts.append(Placement("MNPlayersPortraits", SSS_LOCKED_SYMBOL,
                                   x, y, False, dest=SSS_ICON_DEST))
    return tuple(parts)


def _sss_background() -> tuple[Placement, ...]:
    return _sss_back_parts() + _sss_front_parts()


# 2026-10-12, owner BUGS.md: "Stage Select, logo and stage name should draw in
# front of 3d preview". The preview camera's dl_link_priority is 65
# (mnMapsMakePreviewCamera, mnmaps.c:1342): the model draws in front of the
# two wallpapers (80, 70) and behind the icons (60), the cursor (50), the
# plaque (40), the labels (30) and the name and emblem (20). BG2 keeps the
# whole screen; the parts in front of 65 are baked again, keyed, for BG3.
def _sss_back_parts() -> tuple[Placement, ...]:
    return (
    # mnMapsMakeWallpaper, :364, full-bleed per the P2-1k ruling.
    STONE_FULL_BLEED,
    # mnMapsPreviewWallpaperProcDisplay's own fill, :899 -- the dark plate the
    # tiles sit on.  SHIPPED rather than dropped even though the seven opaque
    # tiles cover 43..155 x 130..212 and the fill only 43..152 x 130..211: a
    # fill the source draws is composited, and letting the tiles "probably"
    # cover it is exactly the reasoning that loses an element.
    Placement("MNMaps", "", 43, 130 + SSS_DY, False, fill=(0x00, 0x00, 0x00, 0x73),
              size=(109, 81)),
    *(Placement("MNMaps", "llMNMapsTilesSprite", x, 130 + SSS_DY, False)
      for x in range(43, 155, 16)),
    )


def _sss_front_parts() -> tuple[Placement, ...]:
    return (
    # ICONS, camera 60 -- in front of both wallpapers, behind the cursor.
    *sss_icon_parts(),
    # PLAQUE, camera 40 -- behind the labels.
    Placement("MNMaps", "llMNMapsWoodenCircleSprite", 189, 124 + SSS_DY, False),
    # LABELS, camera 30 -- both fills first (mnMapsLabelsProcDisplay draws them
    # before its own SObj list), then the text and the three-part plate.
    Placement("MNMaps", "", 160, 128 + SSS_DY, False, fill=(0x57, 0x60, 0x88, 0xFF),
              size=(160, 6)),
    Placement("MNMaps", "", 194, 189 + SSS_DY, False, fill=(0x00, 0x00, 0x00, 0x33),
              size=(74, 4)),
    Placement("MNMaps", "llMNMapsStageSelectTextSprite", 172, 122 + SSS_DY, False,
              (0xAF, 0xB1, 0xCC), env=(0x00, 0x00, 0x00)),
    Placement("MNMaps", "llMNMapsPlateLeftSprite", 174, 191 + SSS_DY, False),
    # P2-1L, owner finding (7): THE MIDDLE IS ONE TILED RUN, NOT NINETEEN
    # PLACEMENTS, and that is what closes the black breaks the owner reported.
    # `mnMapsMakeLabels` (:439) draws `llMNMapsPlateMiddleSprite` -- 4x20 --
    # at every x from 186 to 258 inclusive, so the middle spans source
    # 186..261 exactly: 174..185 left cap, 186..261 middle, 262..285 right cap,
    # contiguous to the pixel with no overlap.  Placing nineteen 4 px tiles
    # SEPARATELY at the frame's 4/5 rounds each one to 3 px while the step
    # between them is 3.2, so the art falls a pixel behind the layout every
    # five tiles: measured on the shipped bake, DS columns 161, 177, 193 and
    # 209 of rows 153..168 were byte-identical to the plateless backdrop --
    # four one-pixel holes straight through to the stone.  Resampling the
    # WHOLE 76 px run once lands it at 149..209, flush against the left cap's
    # 139..148 and the right cap's 210..228.  Same `tile`/`period` the VS
    # menu's option-tab middle already uses, and the same reason: an RDP wrap
    # is a continuous fill, not a row of stamps.
    Placement("MNMaps", "llMNMapsPlateMiddleSprite", 186, 191 + SSS_DY, False,
              tile=(76, 20), period=(4, None)),
    Placement("MNMaps", "llMNMapsPlateRightSprite", 262, 191 + SSS_DY, False),
    )


SSS_BACKGROUND = _sss_background()

# The name+emblem pair is camera 20 -- the frontmost thing on the screen -- and
# `mnMapsMakeNameAndEmblem` (:818) ejects and re-makes it on every cursor move,
# so it is its own surface per slot, composited over the furniture above and
# sharing ONE declared box so a move is a single overwriting blit.  The box is
# the union of every variant: x from the name's own 183 to 183+96 (all nine
# name sprites are 96 wide), y from the highest emblem top (124+17) to the
# name's bottom (196+10).  All nine names are baked, not just Dream Land's:
# the cursor shows a name over whichever cell it is on, and P2-1f's
# font-composed version did the same for all nine.
SSS_PLAQUE_BOX = (183, 141, 96, 66)
# P5: a composed name can run past the vanilla sprites' 96 units (FINAL
# DESTINATION is 87 DS pixels), so the box spans the whole plate, 174-286.
if P5_SSS is not None:
    SSS_PLAQUE_BOX = (174, 141 + SSS_DY, 112, 66)


def p5_sss_plaque_parts(cell: dict) -> tuple[Placement, ...]:
    """A P5 stage's emblem and name (owner decision 2, 2026-10-12): Remix's
    series logo, in the source's emblem tint, at Remix's own offset on the
    wooden circle (CharacterSelect.asm `position`, as mnMapsSetLogoPosition
    places the vanilla emblems), and the name composed from the source's own
    menu font in the source's black, centred where the vanilla names centre.
    The font's pixels go one per DS pixel: at the frame's 4/5 its five rows
    would be four, and at twice its size FINAL DESTINATION is 174 units on a
    96-unit plate. Five DS rows against the vanilla names' 6.4."""
    o2r, symbol = p5_sprite("logos", cell["logo_sprite"])
    return (
        Placement(o2r, symbol, 189 + cell["logo_dx"], 124 + cell["logo_dy"] + SSS_DY,
                  False, SSS_EMBLEM_TINT),
        Placement("MNCommonFonts", "", 183, 197 + SSS_DY, False, (0x00, 0x00, 0x00),
                  text=cell["name_text"], scale=(1, 1), centre_width=96),
    )


def sss_plaque(slot: int) -> SurfaceSpec:
    gkind = sss_slot_gkind(slot)
    if P5_SSS is not None and 9 <= gkind < 0xDE:
        return SurfaceSpec(f"SSS_PLAQUE_{slot}", p5_sss_plaque_parts(P5_SSS["cells"][slot]),
                           None, under=SSS_BACKGROUND, box=SSS_PLAQUE_BOX)
    if gkind == 0xFF:
        # P5's spare cell: no ground, so the plaque stays bare.
        return SurfaceSpec(f"SSS_PLAQUE_{slot}", (), None,
                           under=SSS_BACKGROUND, box=SSS_PLAQUE_BOX)
    if gkind == 0xDE:
        # mnMapsMakeEmblem's RANDOM arm (:793): the question mark at its own
        # fixed site (mnMapsSetLogoPosition, :767), and NO name -- :831 skips
        # mnMapsMakeName for slot 9.
        parts = (Placement("MNMaps", "llMNMapsQuestionMarkSprite",
                           223, 144 + SSS_DY, False, SSS_EMBLEM_TINT),)
    else:
        dx, dy = SSS_LOGO_POS[gkind]
        parts = (
            Placement("FTEmblemSprites", SSS_EMBLEM_SYMBOL[gkind],
                      189 + dx, 124 + dy + SSS_DY, False, SSS_EMBLEM_TINT),
            Placement("MNMaps", SSS_NAME_SYMBOL[gkind], 183, 196 + SSS_DY, False,
                      (0x00, 0x00, 0x00)),
        )
    return SurfaceSpec(f"SSS_PLAQUE_{slot}", parts, None,
                       under=SSS_BACKGROUND, box=SSS_PLAQUE_BOX)


def sss_plaque_front(slot: int) -> SurfaceSpec:
    """The plaque's BG3 copy, keyed: the name and emblem over the front parts
    its box holds (the wooden circle, the labels), so a cleared box re-blits
    whole; matted on the back parts for its edges."""
    plaque = sss_plaque(slot)
    return SurfaceSpec(f"SSS_PLAQUE_FRONT_{slot}", plaque.parts, None,
                       under=_sss_front_parts(), box=SSS_PLAQUE_BOX,
                       matte=_sss_back_parts())


# ---------------------------------------------------------------------------
# P2-1L, owner finding (9): THE PREVIEW PANEL HOLDS THE STAGE'S OWN BACKGROUND.
# ---------------------------------------------------------------------------
#
# `mnMapsMakePreviewWallpaper` (:909) builds the panel out of three things, and
# only the third is per-stage:
#
#   :899  gDPFillRectangle(43, 130, 152, 211) at black alpha 0x73 -- the plate
#   :919  llMNMapsTilesSprite (16x82) at every x from 43 to 139 -- the pattern
#   :956  sMNMapsGroundInfo->wallpaper at scale 0.37, at (40, 127)
#         -- or :931 llMNMapsRandomBigSprite (110x82) at (40, 127) for RANDOM,
#            unscaled, because that sprite is already the panel's own size
#
# The first two are the SAME for every stage and have been in SSS_BACKGROUND
# since P2-1k.  The third is what P2-1f substituted the 48x36 GRID ICON for at
# 5/8 -- a 30x23 picture in an 89x66 box -- which is the owner's "a placeholder
# not filling its box, distinct from the icon".
#
# THE ART IS THE STAGE'S OWN 300x220 BACKGROUND IMAGE.  `sMNMapsGroundInfo` is
# the MPGroundData at `llGRPupupuMapMapHeader`, whose `wallpaper` field
# (mptypes.h:182) is for Dream Land the RGBA16 `llStageDreamLandSprite` -- 44
# bands of 6 rows stepping 5, exactly the band geometry the menu collage taught
# `decode_sprite_raster` -- and the runtime already resolves that same symbol
# for the battle (`reloc_backend_assets.c:8268`).
#
# THE RATIO IS ONE EXACT FRACTION, not a scale followed by a rounding.  The
# source draws the wallpaper at 0.37 and this bake maps the source frame at
# 4/5, so the composite is 37/100 * 4/5 = 37/125 and the artwork is resampled
# ONCE: 300x220 -> 89x65.  Doing it in two steps would round twice.
#
# RANDOM takes the frame's plain 4/5, because `mnMapsMakePreviewWallpaper`'s
# RANDOM arm sets no scale at all -- it is the one branch that does not touch
# `sobj->sprite.scalex` -- so 110x82 -> 88x66.  It is also why the panel's
# `sobj->sprite.attr &= ~SP_FASTCOPY` (:958) sits on the OTHER branch only: a
# fast-copy blit cannot scale, and only the stage art is scaled.
#
# THE BOX IS THE UNION OF THE TWO STATES IN SOURCE UNITS -- 111 = 300 * 0.37,
# the stage art's own scaled width, and 82 = the RANDOM sprite's own height --
# so a move between Dream Land and RANDOM overwrites the previous state
# exactly, which is the invariant `SurfaceSpec.box` exists to hold.
SSS_PREVIEW_BOX = (40, 127 + SSS_DY, 111, 82)
SSS_PREVIEW_WALLPAPER_SCALE = (37, 125)

# One row per ground this build HAS, keyed by the token the shell names it by.
# A ground the shell cannot reach needs no preview: `mnMapsCheckLocked` refuses
# the cursor the cell (mnmaps.c:166) and `mnMapsMakePreview` is only ever
# called for the cell the cursor is on, so a locked stage's preview is
# unreachable rather than missing.  P2-4 adds a row here per stage it lands.
# P2-4 Yoster row: StageYoshi container carries llStageYoshiSprite at 0x26c88
# (same sprite offset as StageDreamLand), baked only when the shell mask admits
# slot 5 (NDS_STAGE_YOSTER=1 bake, same gate as SSS_BUILT_GKIND above).
def _sss_preview_wallpaper() -> tuple[tuple[str, int, str, str], ...]:
    return (
    # token suffix, gkind, o2r container, wallpaper symbol
    ("DREAM_LAND", 6, "StageDreamLand", "llStageDreamLandSprite"),
) + ((("YOSHIS_ISLAND", 5, "StageYoshi", "llStageYoshiSprite"),)
     if os.environ.get("NDS_STAGE_YOSTER") == "1" else ()
  # P2-4s2 Peach's Castle, and it is NOT the Stage<Name> pattern.
  #
  # This row used to read StageCastle/llStageCastleSprite, and the note here
  # disclosed the asymmetry -- that Castle's in-game wallpaper is really
  # dMVOpeningRoomWallpaper_sprite_0x26C88 -- then justified baking the other
  # one as "what the source's preview panel shows". That justification was
  # wrong. The source's preview reads sMNMapsGroundInfo->wallpaper
  # (mnmaps.c:956), which is the SAME map-header field the battle reads at
  # grwallpaper.c:147, so the preview shows the opening room here too.
  #
  # The two map headers say it plainly: 259_GRCastleMap.c:38 names
  # dMVOpeningRoomWallpaper_sprite_0x26C88 and 265_GRHyruleMap.c:36 names
  # dStageCastle_sprite_0x26C88 -- Hyrule is the stage that borrows Castle's
  # sprite file, not the other way round. So both rows were baking Hyrule's
  # art and the owner saw Peach's Castle showing Hyrule's background
  # (docs/BUGS.md, 2026-09-04).
  #
  # File 0x5a at the same 0x26c88 offset. It needs no manifest row and no
  # Makefile staging line: MVOpeningRoomWallpaper is already staged
  # unconditionally with the opening-room set and already mapped in
  # nds_reloc_assets.c. Only O2R_DIRS had to learn reloc_movies.
) + ((("PEACHS_CASTLE", 0, "MVOpeningRoomWallpaper",
       "llMVOpeningRoomWallpaperSprite"),)
     if os.environ.get("NDS_STAGE_CASTLE") == "1" else ()
  # P2-4s3 Congo Jungle, gkind 2, same Stage<Name> pattern.
) + ((("CONGO_JUNGLE", 2, "StageJungle", "llStageJungleSprite"),)
     if os.environ.get("NDS_STAGE_JUNGLE") == "1" else ()
) + ((("PLANET_ZEBES", 3, "StageZebes", "llStageZebesSprite"),)
     if os.environ.get("NDS_STAGE_ZEBES") == "1" else ()
  # P2-4s5 Hyrule Castle, gkind 4. It borrows StageCastle the way its map
  # does -- the two stages share that sprite container.
) + ((("HYRULE_CASTLE", 4, "StageCastle", "llStageCastleSprite"),)
     if os.environ.get("NDS_STAGE_HYRULE") == "1" else ()
) + ((("SAFFRON_CITY", 7, "StagePokemon", "llStagePokemonSprite"),)
     if os.environ.get("NDS_STAGE_YAMABUKI") == "1" else ()
  # P2-4s7 Mushroom Kingdom, gkind 8. Its map borrows the Hyrule wallpaper
  # container, which is what its own header points at.
) + ((("MUSHROOM_KINGDOM", 8, "StageHyruleWallpaper", "llStageInishieBackgroundSprite"),)
     if os.environ.get("NDS_STAGE_INISHIE") == "1" else ()
) + ((("SECTOR_Z", 1, "StageSector", "llStageSectorSprite"),)
     if os.environ.get("NDS_STAGE_SECTOR") == "1" else ())


# P5: the preview panels scripts/p5/p5_stages.py lists -- a landed 1P arena's
# own wallpaper, through the container that holds its file (the o2r names are
# mislabelled; p5_stages.py VENUE_WALLPAPER), at the Sprite offset every stage
# wallpaper file shares.
def _p5_preview_wallpaper() -> tuple[tuple[str, int, str, str], ...]:
    if P5_SSS is None:
        return ()
    rows = []
    for row in P5_SSS["previews"]:
        o2r, symbol = o2r_sprite(row["container"], row["offset"])
        rows.append((row["token"], row["gkind"], o2r, symbol))
    return tuple(rows)


SSS_PREVIEW_WALLPAPER = _sss_preview_wallpaper() + _p5_preview_wallpaper()


def sss_preview(token: str, part: Placement) -> SurfaceSpec:
    return SurfaceSpec(token, (part,), None,
                       under=SSS_BACKGROUND, box=SSS_PREVIEW_BOX)


def _sss_surface_sources() -> list[SurfaceSpec]:
    sources = [SurfaceSpec("SSS_SCREEN", SSS_BACKGROUND, MENU_FIELD)]
    if P5_SSS is not None:
        # P7 U7: each cell's locked plate (the runtime blits SSS_LOCKED_CELL00
        # + slot over a P5 stage the save has not opened), one per cell so
        # the slot indexes it.
        for _slot, _cell in enumerate(P5_SSS["cells"]):
            sources.append(SurfaceSpec(
                f"SSS_LOCKED_CELL{_slot:02d}",
                (Placement("MNPlayersPortraits", SSS_LOCKED_SYMBOL,
                           _cell["x"], _cell["y"], False, dest=SSS_ICON_DEST),),
                None, under=SSS_BACKGROUND))
    for name, _gkind, o2r, symbol in SSS_PREVIEW_WALLPAPER:
        sources.append(sss_preview(
            f"SSS_PREVIEW_{name}",
            Placement(o2r, symbol, 40, 127 + SSS_DY, False,
                      scale=SSS_PREVIEW_WALLPAPER_SCALE)))
    sources.append(sss_preview(
        "SSS_PREVIEW_RANDOM",
        Placement("MNMaps", "llMNMapsRandomBigSprite", 40, 127 + SSS_DY, False)))
    # The parts in front of the 3D preview (_sss_front_parts), keyed for BG3.
    sources.append(SurfaceSpec("SSS_FRONT", _sss_front_parts(), None,
                               matte=_sss_back_parts()))
    sources.extend(sss_plaque_front(slot) for slot in range(sss_slot_count()))
    return sources


_SSS_SURFACE_START = len(SURFACE_SOURCES)
SURFACE_SOURCES.extend(_sss_surface_sources())
_SSS_SURFACE_END = len(SURFACE_SOURCES)


def _refresh_stage_dependent_sources() -> None:
    """Rebuild stage-gated globals after main() primes the check environment."""
    global SSS_BUILT_GKIND, SSS_BACKGROUND, SSS_PREVIEW_WALLPAPER, _SSS_SURFACE_END
    SSS_BUILT_GKIND = _sss_built_gkind()
    SSS_BACKGROUND = _sss_background()
    SSS_PREVIEW_WALLPAPER = _sss_preview_wallpaper() + _p5_preview_wallpaper()
    refreshed = _sss_surface_sources()
    SURFACE_SOURCES[_SSS_SURFACE_START:_SSS_SURFACE_END] = refreshed
    _SSS_SURFACE_END = _SSS_SURFACE_START + len(refreshed)


# ---------------------------------------------------------------------------
# P2-5 -- the VS item switch screen (mn/mnvsmode/mnvsitemswitch.c).
# ---------------------------------------------------------------------------
#
# THE SHAPE IS THE VS RULES SCREEN'S, transcribed one section up: one baked
# BG2 plate, small state surfaces composited `under=` it so a re-blit
# overwrites the previous state exactly, and one declared `box=` per element
# so every state of that element shares its rectangle.  Positions, tints and
# the reasoning are the source's own, converted at the kit's 4/5 frame scale
# (`docs/archive/p2/P2-5-items.md`, "The Item Switch screen's art, sized").
#
#   the plate (`ITEM_SWITCH`): the collage, the decal button at (10,10) tinted
#     (0x48,0x2A,0x23) (:357), the grey fill rect (79,34)-(310,39) (:191), the
#     VS OPTIONS label at (84,24) tinted (0xF2,0xC7,0x0D) over black ENV (:209)
#     and the ITEM SWITCH label at (222,30) in white (:225), and the static
#     item list at (125,48) (:379).  The fill is placed before the labels
#     because `mnVSItemSwitchLabelsProcDisplay` draws it before its SObj list,
#     and the decal before both because its camera (priority 60) draws behind
#     the labels camera (40).  All static for the life of the screen.
#   six appearance-rate surfaces, one per rate, at y 49 and x 242/240/254/
#     244/252/238 (:434-442), tinted (0xFF,0,0) (:464).  They change on
#     LEFT/RIGHT only while the cursor is on row 0 (:755-816).
#   thirty row surfaces, fifteen rows x on/off.  `ToggleOn` at (244, i*10+54),
#     `ToggleOff` 26 px right of it and `ToggleSlash` 21 px right, the slash
#     always grey (0x32,0x32,0x32) (:152-181, loop :473-487).  ON tints the
#     first sprite (0xFF,0,0x28) and the second grey; OFF swaps them
#     (:124-149).  One row strip per blit because `mnVSItemSwitchUpdateOption`
#     (:662) remakes exactly one row per toggle.
#   the JP subtitle and table sprites (:260-345) are `#if REGION_JP` and build
#     nothing here.  Omitted.
#
# THE CURSOR IS AN OBJ, not a surface: `llMNVSItemSwitchCursorSprite` is
# 183x13 -- 146x10 at the frame's 4/5 -- wider than the 64 px a DS OBJ cell
# can express, so it ships as the three abutting IMAGE_SOURCES slices
# ITEM_SWITCH_CURSOR_0/1/2 (see above) that ndsMenuShellItemsPlaceCursor draws
# edge to edge. Tint is the draw site's own amber (0xFF,0xDE,0x00,
# mnVSItemSwitchMakeCursor).
ITEM_SWITCH_TINT_ON = (0xFF, 0x00, 0x28)
ITEM_SWITCH_TINT_DIM = (0x32, 0x32, 0x32)

ITEM_SWITCH_BACKGROUND = (
    COLLAGE_FULL_BLEED,
    Placement("MNVSItemSwitch", "llMNVSItemSwitchDecalButtonSprite",
              10, 10, False, (0x48, 0x2A, 0x23)),
    Placement("MNVSItemSwitch", "", 79, 34, False,
              fill=(0x80, 0x80, 0x80, 0xFF), size=(232, 6)),
    Placement("MNVSItemSwitch", "llMNVSItemSwitchLabelVSOptionsSprite",
              84, 24, False, (0xF2, 0xC7, 0x0D), env=(0x00, 0x00, 0x00)),
    Placement("MNVSItemSwitch", "llMNVSItemSwitchLabelItemSwitchSprite",
              222, 30, False, (0xFF, 0xFF, 0xFF)),
    Placement("MNVSItemSwitch", "llMNVSItemSwitchItemListSprite",
              125, 48, False, (0xFF, 0xFF, 0xFF)),
)

# mnVSItemSwitchMakeAppearance's own tables, :434/:446 -- rate order.
ITEM_SWITCH_RATES = (
    ("NONE", "llMNVSItemSwitchAppearanceNoneSprite", 242),
    ("VERY_LOW", "llMNVSItemSwitchAppearanceVeryLowSprite", 240),
    ("LOW", "llMNVSItemSwitchAppearanceLowSprite", 254),
    ("MIDDLE", "llMNVSItemSwitchAppearanceMiddleSprite", 244),
    ("HIGH", "llMNVSItemSwitchAppearanceHighSprite", 252),
    ("VERY_HIGH", "llMNVSItemSwitchAppearanceVeryHighSprite", 238),
)
# The union of the six rate variants in source units: x 238..295, y 49..59.
ITEM_SWITCH_RATE_BOX = (238, 49, 57, 11)


def item_switch_rate(name: str, symbol: str, x: int) -> SurfaceSpec:
    return SurfaceSpec(
        f"ITEM_SWITCH_RATE_{name}",
        (Placement("MNVSItemSwitch", symbol, x, 49, False,
                    (0xFF, 0x00, 0x00)),),
        MENU_FIELD, under=ITEM_SWITCH_BACKGROUND, box=ITEM_SWITCH_RATE_BOX)


def item_switch_row(row: int, on: bool) -> SurfaceSpec:
    """One toggle row in one state, rows 1..15 in source option order."""
    y = row * 10 + 54
    on_tint = ITEM_SWITCH_TINT_ON if on else ITEM_SWITCH_TINT_DIM
    off_tint = ITEM_SWITCH_TINT_DIM if on else ITEM_SWITCH_TINT_ON
    parts = (
        Placement("MNVSItemSwitch", "llMNVSItemSwitchToggleOnSprite",
                  244, y, False, on_tint),
        Placement("MNVSItemSwitch", "llMNVSItemSwitchToggleSlashSprite",
                  265, y, False, ITEM_SWITCH_TINT_DIM),
        Placement("MNVSItemSwitch", "llMNVSItemSwitchToggleOffSprite",
                  270, y, False, off_tint),
    )
    # The union of the ON and OFF variants in source units -- x 244..293 over
    # the row's own 8 source rows -- so a toggle is one overwriting blit.
    return SurfaceSpec(f"ITEM_SWITCH_ROW_{row:02d}_{'ON' if on else 'OFF'}",
                       parts, MENU_FIELD, under=ITEM_SWITCH_BACKGROUND,
                       box=(244, y, 49, 8))


# Kept OUT of SURFACE_SOURCES on purpose: the fire atlas is appended in main()
# after every SURFACE_SOURCES entry, so anything joined to that list lands
# BEFORE it and renumbers it.  These convert after the atlas instead (see
# main), which puts the new ids strictly after every pre-existing one.
ITEM_SWITCH_SURFACE_SPECS = (
    SurfaceSpec("ITEM_SWITCH", ITEM_SWITCH_BACKGROUND, MENU_FIELD),
    *(item_switch_rate(_name, _symbol, _x)
      for _name, _symbol, _x in ITEM_SWITCH_RATES),
    *(item_switch_row(_row, _on)
      for _row in range(1, 16) for _on in (True, False)),
)


# ---------------------------------------------------------------------------
# P2-5 -- the VS options screen (mn/mnvsmode/mnvsoptions.c).
# ---------------------------------------------------------------------------
#
# THE SHAPE IS THE ITEM SWITCH'S, one section up: one baked BG2 plate, small
# state surfaces composited `under=` it so a re-blit overwrites the previous
# state exactly, and one declared `box=` per element so every state of that
# element shares its rectangle. Positions, tints and the reasoning are the
# source's own, converted at the kit's 4/5 frame scale. The source has two US
# layouts: with Item Switch, handicap/team/stage/damage are y 61/90/119/148
# (digits y 151) and Item Switch is y 177; while locked they move to
# 65/97/129/161 (digits y 164) (mnvsoptions.c:646/:603/:563/:469/:450/:531).
#
#   the plate (`VS_OPTIONS`): the collage, the console-icon decal at (10,10)
#     tinted (0x4A,0x2A,0x23) (:1037-1042), the grey fill rect (79,34)-(310,39)
#     (:687) and the VS OPTIONS label at (84,24) tinted (0xF2,0xC7,0x0D) over
#     black ENV (:710-719). All static for the life of the screen.
#   handicap: three full-row states (ON/AUTO/OFF). Bubble at (114,61) baked in
#     the NOT tab colours (ENV 00/00/00, PRIM 82/82/AA, :254) with the Handicap
#     text at (121,63) black (:668-673); the five toggle sprites start at
#     (191,62) -- On, Slash at +25, Auto at +30, Slash at +60, Off at +66 --
#     with Auto one row lower (:387-433), tinted per SetHandicapSpriteColors
#     (:334-382). Box is the bubble's own (114,61,176,19).
#   team attack / stage select: two full-row states each (ON/OFF). Same bubble
#     NOT + black text, toggles per MakeOnOffToggle/SetToggleSpriteColors
#     (:302-331/:275-299): On at base, Slash at +25, Off at +32. Team base
#     (212,91) box (106,90,176,19); stage base (208,120) box (98,119,176,19).
#   damage: one static base (`VS_OPTIONS_DAMAGE_LABEL`, bubble + Damage text,
#     no digits, no percent) plus composed digits. The source builds the number
#     from the shared MNCommon digit table (:184-199) at 11 px pitch (:230,
#     :239) with the percent glyph at (226,151) black (:499-509), so no
#     per-value surface is baked here -- 151 of them was the discarded shape.
#   item switch: one gateway surface (bubble + Item Switch text, no value).
#
# NOT BAKED, stated: the JP subtitle sprites (MakeSubtitle, :738-864, all
# inside #if defined(REGION_JP)) and the fullscreen tint wash (MakeTint, prim
# 0x0D0000 alpha 0x99, :1003-1015) build nothing selectable here. The
# per-row SELECTION is baked: the bubble HIGHLIGHT pair
# (mnVSOptionsSetOptionSpriteColors, :251-272) plus the red underline
# (mnVSOptionsUnderlineProcDisplay, :883-994) as one HI surface per row state.
# The kit's composed-number mechanism is OBJ digits via ndsUiKitSetNumber over
# IMAGE_DIGIT_0..9 (white, pitch 11); those cells already exist, but the damage
# row draws pink (0xFF,0x00,0x28, :443-447), so ten pink digit images plus a
# black percent image are baked 1:1 below and the screen places them with the
# same contract: ones at right-11, each further place 11 left, percent fixed.
VS_OPTIONS_TINT_ON = (0xFF, 0x00, 0x28)
VS_OPTIONS_TINT_DIM = (0x32, 0x32, 0x32)
VS_OPTIONS_BUBBLE_PRIM = (0x82, 0x82, 0xAA)
VS_OPTIONS_BUBBLE_ENV = (0x00, 0x00, 0x00)
# mnVSOptionsSetOptionSpriteColors :251-272: hicolors prim FA/8C/00 env
# F4/C8/0A, in RDP terms tint = env field, env = prim field (see Placement).
VS_OPTIONS_BUBBLE_HI_PRIM = (0xF4, 0xC8, 0x0A)
VS_OPTIONS_BUBBLE_HI_ENV = (0xFA, 0x8C, 0x00)
VS_OPTIONS_UNDERLINE = (0xFF, 0x00, 0x28, 0xFF)

VS_OPTIONS_BACKGROUND = (
    COLLAGE_FULL_BLEED,
    Placement("MNVSOptions", "llMNVSOptionsConsoleIconDarkSprite",
              10, 10, False, (0x4A, 0x2A, 0x23)),
    Placement("MNVSOptions", "", 79, 34, False,
              fill=(0x80, 0x80, 0x80, 0xFF), size=(232, 6)),
    Placement("MNVSOptions", "llMNVSOptionsVSOptionsTextSprite",
              84, 24, False, (0xF2, 0xC7, 0x0D), env=(0x00, 0x00, 0x00)),
)

# The pink digit + black percent OBJ pieces the damage row is composed from.
# Appended, so no pre-existing image id moves. 1:1 like IMAGE_DIGIT_0..9, so
# the 11 px pitch in ndsUiKitSetNumber applies unchanged; the tint is the only
# difference from the white cells (damage digits FF/00/28, percent black).
IMAGE_SOURCES.extend(
    [("MNCommon", f"llMNCommonDigit{d}Sprite", f"VS_OPTIONS_DIGIT_{d}",
      None, VS_OPTIONS_TINT_ON) for d in range(10)]
    + [("MNCommon", "llMNCommonPercentageSprite", "VS_OPTIONS_PERCENT",
        None, (0x00, 0x00, 0x00))],
)
# mnplayersvs.c:2715-2730: exact source HANDICAP label for the CSS human row.
# Append after every established image family so existing numeric ids stay fixed.
IMAGE_SOURCES.append(
    ("MNPlayersCommon", "llMNPlayersCommonHandicapTextSprite", "HANDICAP")
)

# P3 wireless: the 2P/3P/4P art the networked character select draws for the
# remote humans -- their cursor tags (mnPlayersVSUpdateCursor's per-player
# PRIM/ENV pairs, mnplayersvs.c:1711-1716), tokens (:3434) and panel tags
# (:976).  Bank E has under a kilobyte left beside the resident pack, so these
# ship in their own small pack (menus/mn_ui_kit_net.bin) that the networked
# select loads over two images it never draws (ndsUiKitLoadNetPlayerImages).
# Same converter and tuple layout as IMAGE_SOURCES; their ids continue after
# the resident images.
NET_IMAGE_SOURCES = [
    ("MNPlayersCommon", "llMNPlayersCommon2PTextGradientSprite",
     "CSS_CURSOR_2P", (4, 5), (0x00, 0x00, 0xFB), None, (0x00, 0x00, 0x52)),
    ("MNPlayersCommon", "llMNPlayersCommon3PTextGradientSprite",
     "CSS_CURSOR_3P", (4, 5), (0xCA, 0x94, 0x08), None, (0x62, 0x3C, 0x00)),
    ("MNPlayersCommon", "llMNPlayersCommon4PTextGradientSprite",
     "CSS_CURSOR_4P", (4, 5), (0x00, 0x91, 0x00), None, (0x00, 0x4F, 0x00)),
    ("MNPlayersCommon", "llMNPlayersCommon2PPuckSprite", "PUCK_2P", PUCK_SCALE),
    ("MNPlayersCommon", "llMNPlayersCommon3PPuckSprite", "PUCK_3P", PUCK_SCALE),
    ("MNPlayersCommon", "llMNPlayersCommon4PPuckSprite", "PUCK_4P", PUCK_SCALE),
    # 3/4 like PANEL_CP, and for the same cell fact: these tags are 43 source
    # px wide, so 4/5 lands them in a 64x32 cell (4,096 B each) and the set
    # would not fit the 16 KiB it borrows; 3/4 is a 32x16 cell (1,024 B).
    ("MNPlayersCommon", "llMNPlayersCommon2PTextSprite", "PANEL_2P", (3, 4),
     (0x00, 0x00, 0x00)),
    ("MNPlayersCommon", "llMNPlayersCommon3PTextSprite", "PANEL_3P", (3, 4),
     (0x00, 0x00, 0x00)),
    ("MNPlayersCommon", "llMNPlayersCommon4PTextSprite", "PANEL_4P", (3, 4),
     (0x00, 0x00, 0x00)),
]


def vs_options_handicap(status: str, hi: bool = False,
                        locked: bool = False) -> SurfaceSpec:
    """One handicap row in one value state (ON, AUTO or OFF)."""
    row_y = 65 if locked else 61
    on_tint = VS_OPTIONS_TINT_ON if status == "ON" else VS_OPTIONS_TINT_DIM
    auto_tint = VS_OPTIONS_TINT_ON if status == "AUTO" else VS_OPTIONS_TINT_DIM
    off_tint = VS_OPTIONS_TINT_ON if status == "OFF" else VS_OPTIONS_TINT_DIM
    bubble_prim = VS_OPTIONS_BUBBLE_HI_PRIM if hi else VS_OPTIONS_BUBBLE_PRIM
    bubble_env = VS_OPTIONS_BUBBLE_HI_ENV if hi else VS_OPTIONS_BUBBLE_ENV
    parts: list[Placement] = [
        Placement("MNVSOptions", "llMNVSOptionsBubbleSprite",
                  114, row_y, False, bubble_prim, env=bubble_env),
        Placement("MNVSOptions", "llMNVSOptionsHandicapTextSprite",
                  121, row_y + 2, False, (0x00, 0x00, 0x00)),
        Placement("MNCommon", "llMNCommonOnTextSprite",
                  191, row_y + 1, False, on_tint),
        Placement("MNCommon", "llMNCommonSlashSprite",
                  216, row_y + 1, False, VS_OPTIONS_TINT_DIM),
        Placement("MNCommon", "llMNCommonAutoTextSprite",
                  221, row_y + 2, False, auto_tint),
        Placement("MNCommon", "llMNCommonSlashSprite",
                  251, row_y + 1, False, VS_OPTIONS_TINT_DIM),
        Placement("MNCommon", "llMNCommonOffTextSprite",
                  257, row_y + 1, False, off_tint),
    ]
    # mnVSOptionsUnderlineProcDisplay :887-952: red 1 px line under the
    # active handicap value (Off 255/77, On 190/77, Auto 219/77, US branch).
    if hi:
        underline_x, underline_w = {
            "ON": (190, 27), "AUTO": (219, 33), "OFF": (255, 29)}[status]
        parts.append(Placement("MNVSOptions", "", underline_x, row_y + 16, False,
                               fill=VS_OPTIONS_UNDERLINE,
                               size=(underline_w, 1)))
    token = f"VS_OPTIONS_HANDICAP_{status}" + ("_LOCKED" if locked else "") + \
        ("_HI" if hi else "")
    return SurfaceSpec(token, tuple(parts), MENU_FIELD,
                       under=VS_OPTIONS_BACKGROUND, box=(114, row_y, 176, 19))


def vs_options_onoff(token: str, bubble_x: int, bubble_y: int,
                     text_symbol: str, text_x: int, text_y: int,
                     tog_x: int, tog_y: int, on: bool,
                     hi: bool = False,
                     underline: tuple[int, int] | None = None) -> SurfaceSpec:
    """One team-attack / stage-select row in one value state."""
    on_tint = VS_OPTIONS_TINT_ON if on else VS_OPTIONS_TINT_DIM
    off_tint = VS_OPTIONS_TINT_DIM if on else VS_OPTIONS_TINT_ON
    bubble_prim = VS_OPTIONS_BUBBLE_HI_PRIM if hi else VS_OPTIONS_BUBBLE_PRIM
    bubble_env = VS_OPTIONS_BUBBLE_HI_ENV if hi else VS_OPTIONS_BUBBLE_ENV
    parts: list[Placement] = [
        Placement("MNVSOptions", "llMNVSOptionsBubbleSprite",
                  bubble_x, bubble_y, False, bubble_prim, env=bubble_env),
        Placement("MNVSOptions", text_symbol,
                  text_x, text_y, False, (0x00, 0x00, 0x00)),
        Placement("MNCommon", "llMNCommonOnTextSprite",
                  tog_x, tog_y, False, on_tint),
        Placement("MNCommon", "llMNCommonSlashSprite",
                  tog_x + 25, tog_y, False, VS_OPTIONS_TINT_DIM),
        Placement("MNCommon", "llMNCommonOffTextSprite",
                  tog_x + 32, tog_y, False, off_tint),
    ]
    if hi and underline is not None:
        underline_x, underline_w = underline
        parts.append(Placement("MNVSOptions", "", underline_x,
                               bubble_y + 16, False,
                               fill=VS_OPTIONS_UNDERLINE,
                               size=(underline_w, 1)))
    return SurfaceSpec(token, tuple(parts), MENU_FIELD,
                       under=VS_OPTIONS_BACKGROUND,
                       box=(bubble_x, bubble_y, 176, 19))


# Kept OUT of SURFACE_SOURCES like the item switch block above: converted
# after the fire atlas in main(), so every new id lands strictly after every
# pre-existing one and VS_MODE / the atlas / the ITEM_SWITCH ids never move.
def vs_options_label(token: str, bubble_x: int, bubble_y: int,
                     text_symbol: str, text_x: int, text_y: int,
                     hi: bool = False) -> SurfaceSpec:
    """One damage / item-switch row: bubble HI when selected, no underline.

    The source underline switch (:937-988) has no Damage or ItemSwitch arm,
    so the HI twin recolors the bubble only.
    """
    bubble_prim = VS_OPTIONS_BUBBLE_HI_PRIM if hi else VS_OPTIONS_BUBBLE_PRIM
    bubble_env = VS_OPTIONS_BUBBLE_HI_ENV if hi else VS_OPTIONS_BUBBLE_ENV
    return SurfaceSpec(
        token,
        (Placement("MNVSOptions", "llMNVSOptionsBubbleSprite",
                   bubble_x, bubble_y, False, bubble_prim, env=bubble_env),
         Placement("MNVSOptions", text_symbol,
                   text_x, text_y, False, (0x00, 0x00, 0x00)),),
        MENU_FIELD, under=VS_OPTIONS_BACKGROUND,
        box=(bubble_x, bubble_y, 176, 19))


VS_OPTIONS_SURFACE_SPECS = (
    SurfaceSpec("VS_OPTIONS", VS_OPTIONS_BACKGROUND, MENU_FIELD),
    vs_options_handicap("ON"),
    vs_options_handicap("AUTO"),
    vs_options_handicap("OFF"),
    vs_options_onoff("VS_OPTIONS_TEAM_ON", 106, 90,
                     "llMNVSOptionsTeamAttackTextSprite", 116, 92,
                     212, 91, True),
    vs_options_onoff("VS_OPTIONS_TEAM_OFF", 106, 90,
                     "llMNVSOptionsTeamAttackTextSprite", 116, 92,
                     212, 91, False),
    vs_options_onoff("VS_OPTIONS_STAGE_ON", 98, 119,
                     "llMNVSOptionsStageSelectTextSprite", 104, 120,
                     208, 120, True),
    vs_options_onoff("VS_OPTIONS_STAGE_OFF", 98, 119,
                     "llMNVSOptionsStageSelectTextSprite", 104, 120,
                     208, 120, False),
    vs_options_label("VS_OPTIONS_DAMAGE_LABEL", 90, 148,
                     "llMNVSOptionsDamageTextSprite", 116, 149),
    vs_options_label("VS_OPTIONS_ITEM_SWITCH", 82, 177,
                     "llMNVSOptionsItemSwitchTextSprite", 128, 179),
    # Selection twins, appended so no pre-existing id moves. Bubble in the
    # HIGHLIGHT pair (:251) with the red underline baked in (:883-994).
    # Team underline: On (213,106,27) / Off (245,106,28); stage underline:
    # On (208,135,27) / Off (241,135,29); all US-branch, item-switch present.
    vs_options_handicap("ON", hi=True),
    vs_options_handicap("AUTO", hi=True),
    vs_options_handicap("OFF", hi=True),
    vs_options_onoff("VS_OPTIONS_TEAM_ON_HI", 106, 90,
                     "llMNVSOptionsTeamAttackTextSprite", 116, 92,
                     212, 91, True, hi=True, underline=(213, 27)),
    vs_options_onoff("VS_OPTIONS_TEAM_OFF_HI", 106, 90,
                     "llMNVSOptionsTeamAttackTextSprite", 116, 92,
                     212, 91, False, hi=True, underline=(245, 28)),
    vs_options_onoff("VS_OPTIONS_STAGE_ON_HI", 98, 119,
                     "llMNVSOptionsStageSelectTextSprite", 104, 120,
                     208, 120, True, hi=True, underline=(208, 27)),
    vs_options_onoff("VS_OPTIONS_STAGE_OFF_HI", 98, 119,
                     "llMNVSOptionsStageSelectTextSprite", 104, 120,
                     208, 120, False, hi=True, underline=(241, 29)),
    vs_options_label("VS_OPTIONS_DAMAGE_LABEL_HI", 90, 148,
                     "llMNVSOptionsDamageTextSprite", 116, 149, hi=True),
    vs_options_label("VS_OPTIONS_ITEM_SWITCH_HI", 82, 177,
                     "llMNVSOptionsItemSwitchTextSprite", 128, 179, hi=True),
)

# Fresh-save / pre-100-battle layout. Keep this separate from the present-row
# family so runtime chooses a complete source layout from the unlock bit rather
# than drawing the present geometry with the fifth row merely hidden.
VS_OPTIONS_LOCKED_SURFACE_SPECS = (
    vs_options_handicap("ON", locked=True),
    vs_options_handicap("AUTO", locked=True),
    vs_options_handicap("OFF", locked=True),
    vs_options_onoff("VS_OPTIONS_TEAM_ON_LOCKED", 106, 97,
                     "llMNVSOptionsTeamAttackTextSprite", 116, 99,
                     212, 98, True),
    vs_options_onoff("VS_OPTIONS_TEAM_OFF_LOCKED", 106, 97,
                     "llMNVSOptionsTeamAttackTextSprite", 116, 99,
                     212, 98, False),
    vs_options_onoff("VS_OPTIONS_STAGE_ON_LOCKED", 98, 129,
                     "llMNVSOptionsStageSelectTextSprite", 104, 130,
                     208, 130, True),
    vs_options_onoff("VS_OPTIONS_STAGE_OFF_LOCKED", 98, 129,
                     "llMNVSOptionsStageSelectTextSprite", 104, 130,
                     208, 130, False),
    vs_options_label("VS_OPTIONS_DAMAGE_LABEL_LOCKED", 90, 161,
                     "llMNVSOptionsDamageTextSprite", 116, 162),
    vs_options_handicap("ON", hi=True, locked=True),
    vs_options_handicap("AUTO", hi=True, locked=True),
    vs_options_handicap("OFF", hi=True, locked=True),
    vs_options_onoff("VS_OPTIONS_TEAM_ON_LOCKED_HI", 106, 97,
                     "llMNVSOptionsTeamAttackTextSprite", 116, 99,
                     212, 98, True, hi=True, underline=(213, 27)),
    vs_options_onoff("VS_OPTIONS_TEAM_OFF_LOCKED_HI", 106, 97,
                     "llMNVSOptionsTeamAttackTextSprite", 116, 99,
                     212, 98, False, hi=True, underline=(245, 28)),
    vs_options_onoff("VS_OPTIONS_STAGE_ON_LOCKED_HI", 98, 129,
                     "llMNVSOptionsStageSelectTextSprite", 104, 130,
                     208, 130, True, hi=True, underline=(208, 27)),
    vs_options_onoff("VS_OPTIONS_STAGE_OFF_LOCKED_HI", 98, 129,
                     "llMNVSOptionsStageSelectTextSprite", 104, 130,
                     208, 130, False, hi=True, underline=(241, 29)),
    vs_options_label("VS_OPTIONS_DAMAGE_LABEL_LOCKED_HI", 90, 161,
                     "llMNVSOptionsDamageTextSprite", 116, 162, hi=True),
)


# ---------------------------------------------------------------------------
# Native Options screen (mn/mnoption/mnoption.c).
# ---------------------------------------------------------------------------
#
# THE SHAPE IS THE VS-MODE BUTTON'S, not the VS-options bubble's: each of
# the three rows is an option-tab plate (llMNCommonOptionTab Left/Middle/
# Right, middle tiled across 17*8 at its own 16-texel wrap, lrs 17) in the
# HIGHLIGHT pair when selected and NOT otherwise, through the IA combiner
# `colour = (PRIM - ENV) * TEXEL0 + ENV` (mnOptionSetOptionSpriteColors
# :139, same constants as the VS-mode buttons: HI ENV 82/00/28 PRIM
# FF/00/28, NOT ENV 00/00/00 PRIM 82/82/AA).
#
#   the plate (`OPTION`): the collage at (10,10), the two decal papers at
#     (140,143) and (225,56) tinted (0xA0,0x78,0x14), the settings icon
#     dark at (10,10) tinted grey 0x99 (mnOptionMakeDecals :512), plus the
#     smash logo at (235,158) and the OPTION label at (201,120), both
#     black (mnOptionMakeLabels :477). All static for the life of screen.
#   sound: tabs at (113,42) with the Sound text at (116,46) black, plus
#     the Stereo/Mono toggle at (179,48)/(236,48) with the slash at
#     (229,48) always dim 0x32. Stereo is white when stereo else dim,
#     Mono the reverse (mnOptionSetSoundToggleSpriteColors). Two values
#     by two selection states = four bakes. Box is the tab rect.
#   screen adjust / backup clear: tabs at (91,89) / (69,136) with their
#     texts at (103,92) / (86,140) black. HI/NOT twins only.
OPTION_TAB_HI = ((0x82, 0x00, 0x28), (0xFF, 0x00, 0x28))
OPTION_TAB_NOT = ((0x00, 0x00, 0x00), (0x82, 0x82, 0xAA))
OPTION_TOGGLE_ON = (0xFF, 0xFF, 0xFF)
OPTION_TOGGLE_DIM = (0x32, 0x32, 0x32)

OPTION_BACKGROUND = (
    COLLAGE_FULL_BLEED,
    Placement("MNCommon", "llMNCommonDecalPaperSprite", 140, 143, False,
              (0xA0, 0x78, 0x14)),
    Placement("MNCommon", "llMNCommonDecalPaperSprite", 225, 56, False,
              (0xA0, 0x78, 0x14)),
    Placement("MNOption", "llMNOptionSettingsIconDarkSprite",
              10, 10, False, (0x99, 0x99, 0x99)),
    Placement("MNCommon", "llMNCommonSmashLogoSprite", 235, 158, False,
              (0x00, 0x00, 0x00)),
    Placement("MNOption", "llMNOptionOptionTextSprite", 201, 120, False,
              (0x00, 0x00, 0x00)),
)


def option_tabs(x: int, y: int, state, lrs: int = 17,
                overlap: int = 0) -> list[Placement]:
    """One tab plate at (x, y) in a tab colour state; `lrs` middle cells.

    `overlap` extends the middle UNDER the right cap, which is drawn after
    it: the 320->256 resample can otherwise round a one-pixel gap between
    the two (Data's x=133 row), showing the backdrop through the tab."""
    env, prim = state
    return [
        Placement("MNCommon", "llMNCommonOptionTabLeftSprite", x, y, False,
                  prim, env=env),
        Placement("MNCommon", "llMNCommonOptionTabMiddleSprite", x + 16, y,
                  False, prim, env=env,
                  tile=(lrs * 8 + overlap, 29), period=(16, None)),
        Placement("MNCommon", "llMNCommonOptionTabRightSprite",
                  x + 16 + (lrs * 8), y, False, prim, env=env),
    ]


def option_sound_row(stereo: bool, hi: bool) -> SurfaceSpec:
    """One Sound row: tabs + Sound text + Stereo/Mono/Slash toggle."""
    state = OPTION_TAB_HI if hi else OPTION_TAB_NOT
    stereo_tint = OPTION_TOGGLE_ON if stereo else OPTION_TOGGLE_DIM
    mono_tint = OPTION_TOGGLE_DIM if stereo else OPTION_TOGGLE_ON
    parts: list[Placement] = option_tabs(113, 42, state)
    parts.extend((
        Placement("MNOption", "llMNOptionSoundTextSprite",
                  116, 46, False, (0x00, 0x00, 0x00)),
        Placement("MNOption", "llMNOptionStereoTextSprite",
                  179, 48, False, stereo_tint),
        Placement("MNOption", "llMNOptionMonoTextSprite",
                  236, 48, False, mono_tint),
        Placement("MNCommon", "llMNCommonSlashSprite",
                  229, 48, False, OPTION_TOGGLE_DIM),
    ))
    token = ("OPTION_SOUND_STEREO" if stereo else "OPTION_SOUND_MONO") + \
        ("_HI" if hi else "")
    return SurfaceSpec(token, tuple(parts), MENU_FIELD,
                       under=OPTION_BACKGROUND, box=(113, 42, 172, 29))


def option_simple_row(token: str, x: int, y: int, symbol: str,
                      text_x: int, text_y: int, hi: bool,
                      state=None) -> SurfaceSpec:
    """One ScreenAdjust/BackupClear row: tabs + label text."""
    if state is None:
        state = OPTION_TAB_HI if hi else OPTION_TAB_NOT
    parts: list[Placement] = option_tabs(x, y, state)
    parts.append(Placement("MNOption", symbol, text_x, text_y, False,
                           (0x00, 0x00, 0x00)))
    return SurfaceSpec(token, tuple(parts), MENU_FIELD,
                       under=OPTION_BACKGROUND, box=(x, y, 172, 29))


# Kept OUT of SURFACE_SOURCES like the item-switch/VS-options blocks:
# converted after the fire atlas in main(), so every new id lands strictly
# after every pre-existing one.
OPTION_SURFACE_SPECS = (
    SurfaceSpec("OPTION", OPTION_BACKGROUND, MENU_FIELD),
    option_sound_row(True, False),
    option_sound_row(False, False),
    option_simple_row("OPTION_SCREEN_ADJUST", 91, 89,
                      "llMNOptionScreenAdjustTextSprite", 103, 92, False),
    option_simple_row("OPTION_BACKUP_CLEAR", 69, 136,
                      "llMNOptionBackupClearTextSprite", 86, 140, False),
    option_sound_row(True, True),
    option_sound_row(False, True),
    option_simple_row("OPTION_SCREEN_ADJUST_HI", 91, 89,
                      "llMNOptionScreenAdjustTextSprite", 103, 92, True),
    option_simple_row("OPTION_BACKUP_CLEAR_HI", 69, 136,
                      "llMNOptionBackupClearTextSprite", 86, 140, True),
)


# ---------------------------------------------------------------------------
# Native Data screen (mn/mndata/mndata.c).
# ---------------------------------------------------------------------------
#
# Same construction as Option: the collage at (10,10), two decal papers
# tinted (0xA0,0x78,0x14) at (140,143)/(225,56), the Data icon dark at
# (10,10) tinted grey 0x99 (mnDataMakeDecals :435), the smash logo at
# (235,158) and the DATA label at (206,131), both black (mnDataMakeLabels
# :400). Tabs are mnDataMakeOptionTab with lrs 16 (16 + 128 + right cap),
# in the Option HI/NOT pairs (mnDataSetOptionSpriteColors :131), text black.
# The source has TWO row layouts, chosen by the Sound Test unlock bit
# (mnDataMakeCharacters :223, mnDataMakeVSRecord :263): with it, rows sit at
# (133,42)/(101,89)/(69,136); without it, two rows at (113,57)/(81,126).
DATA_BACKGROUND = (
    COLLAGE_FULL_BLEED,
    Placement("MNCommon", "llMNCommonDecalPaperSprite", 140, 143, False,
              (0xA0, 0x78, 0x14)),
    Placement("MNCommon", "llMNCommonDecalPaperSprite", 225, 56, False,
              (0xA0, 0x78, 0x14)),
    Placement("MNData", "llMNDataDataIconDarkSprite",
              10, 10, False, (0x99, 0x99, 0x99)),
    Placement("MNCommon", "llMNCommonSmashLogoSprite", 235, 158, False,
              (0x00, 0x00, 0x00)),
    Placement("MNData", "llMNDataDataTextSprite", 206, 131, False,
              (0x00, 0x00, 0x00)),
)


def data_row(token: str, x: int, y: int, symbol: str,
             text_x: int, text_y: int, hi: bool,
             state=None, suffix=None) -> SurfaceSpec:
    """One Data row: lrs-16 tabs + its label text."""
    if state is None:
        state = OPTION_TAB_HI if hi else OPTION_TAB_NOT
    if suffix is None:
        suffix = "_HI" if hi else ""
    parts: list[Placement] = option_tabs(x, y, state, 16, overlap=2)
    parts.append(Placement("MNData", symbol, text_x, text_y, False,
                           (0x00, 0x00, 0x00)))
    return SurfaceSpec(token + suffix, tuple(parts), MENU_FIELD,
                       under=DATA_BACKGROUND, box=(x, y, 164, 29))


DATA_ROWS = (
    ("DATA_CHARACTERS", 133, 42, "llMNDataCharactersTextSprite", 159, 46),
    ("DATA_VS_RECORD", 101, 89, "llMNDataVSRecordTextSprite", 128, 93),
    ("DATA_SOUND_TEST", 69, 136, "llMNDataSoundTestTextSprite", 95, 140),
    ("DATA_CHARACTERS_NOSOUND", 113, 57, "llMNDataCharactersTextSprite",
     139, 61),
    ("DATA_VS_RECORD_NOSOUND", 81, 126, "llMNDataVSRecordTextSprite",
     108, 130),
)

# Appended after every older family in main() so no existing id moves.
DATA_SURFACE_SPECS = (
    SurfaceSpec("DATA", DATA_BACKGROUND, MENU_FIELD),
    *(data_row(*row, hi) for hi in (False, True) for row in DATA_ROWS),
)

# Owner r69: "VS Start button has no visual feedback, it should turn white
# when SFX plays." The source's third tab state, nMNOptionTabStatusSelected:
# a pressed row turns white (selcolors, env 000000 / prim FFFFFF) on the
# frame its select cue plays, and the next scene's load holds that frame --
# VS START and VS OPTIONS (mnvsmode.c:1323/:1334), Backup Clear
# (mnoption.c:895) and the Data rows (mndata.c:675-695). Appended last so
# no existing id moves.
PRESSED_SURFACE_SPECS = (
    *(vs_button(f"VS_BTN_{_n}_SEL", _x, _y, VS_TAB_SEL, _t)
      for _n, _x, _y, _t in VS_BUTTONS if _n in ("START", "OPTIONS")),
    option_simple_row("OPTION_BACKUP_CLEAR_SEL", 69, 136,
                      "llMNOptionBackupClearTextSprite", 86, 140, False,
                      state=VS_TAB_SEL),
    *(data_row(*row, False, state=VS_TAB_SEL, suffix="_SEL")
      for row in DATA_ROWS),
)


# ---------------------------------------------------------------------------
# Native Backup Clear screen (mn/mnoption/mnbackupclear.c).
# ---------------------------------------------------------------------------
#
# THE BACKGROUND IS BLACK, not the collage: FuncStart makes the default
# camera with COBJ_FLAG_FILLCOLOR black and the header is the only static
# art (mnBackupClearMakeHeaderSObjs :219: HeaderOption at (24,17) tinted
# 0x5F/0x58/0x46, HeaderBackupClear at (133,22) tinted 0xF2/0xC7/0x0D over
# black ENV). The plate is a full-screen black fill carrying those two.
#
#   rows: the six option texts at x 95, y 54/81/108/135/162/189 (US
#     branch, :277-324), tinted HI (0xFF,0xA8,0x00) under the cursor and
#     NOT (0x7D,0x45,0x07) elsewhere
#     (mnBackupClearUpdateOptionTabColors :257). Six rows by two states.
#   confirm: the blue 1 px frame (58,64)-(262,172) plus Yes at (189,106),
#     No at (83,106), the amber circle (0xEF,0x9D,0x00) under the selected
#     answer at (193,110)/(87,110), and the prompt at (59,83): AreYouSure
#     for kind 1, IsOkay for kind 2 (mnBackupClearMakeOptionConfirm
#     :385-483). Yes/No are CI sprites drawn through the Highlight/Not
#     palettes, so each side ships both palettes via lut_symbol and each
#     confirm state picks the pair the source picks. Four bakes.
BACKUP_CLEAR_HI = (0xFF, 0xA8, 0x00)
BACKUP_CLEAR_NOT = (0x7D, 0x45, 0x07)
BACKUP_CLEAR_PROMPT = (0xEF, 0x9D, 0x00)
BACKUP_CLEAR_FRAME = (0x00, 0x00, 0xFF, 0xFF)

BACKUP_CLEAR_BACKGROUND = (
    Placement("MNBackupClear", "", 0, 0, False,
              fill=(0x00, 0x00, 0x00, 0xFF), size=(320, 240)),
    Placement("MNBackupClearHeaderOption",
              "llMNBackupClearHeaderOptionSprite",
              24, 17, False, (0x5F, 0x58, 0x46)),
    Placement("MNBackupClear", "llMNBackupClearHeaderBackupClearSprite",
              133, 22, False, (0xF2, 0xC7, 0x0D), env=(0x00, 0x00, 0x00)),
)

BACKUP_CLEAR_ROWS = (
    ("BACKUP_CLEAR_NEWCOMERS", "llMNBackupClearOptionNewcomersSprite", 54),
    ("BACKUP_CLEAR_1P", "llMNBackupClearOption1PHighScoreSprite", 81),
    ("BACKUP_CLEAR_BONUS", "llMNBackupClearOptionBonusStageTimeSprite", 108),
    ("BACKUP_CLEAR_VS", "llMNBackupClearOptionVSRecordSprite", 135),
    ("BACKUP_CLEAR_PRIZE", "llMNBackupClearOptionPrizeSprite", 162),
    ("BACKUP_CLEAR_ALL_DATA",
     "llMNBackupClearOptionAllDataClearSprite", 189),
)


def backup_clear_row(token: str, symbol: str, y: int, hi: bool) -> SurfaceSpec:
    """One of the six target rows in one selection state."""
    tint = BACKUP_CLEAR_HI if hi else BACKUP_CLEAR_NOT
    return SurfaceSpec(
        token,
        (Placement("MNBackupClear", symbol, 95, y, False, tint),),
        MENU_FIELD, under=BACKUP_CLEAR_BACKGROUND, box=(95, y, 200, 24))


def backup_clear_confirm(kind: int, yes: bool, flash: bool = False) -> SurfaceSpec:
    """One confirm dialog: frame + prompt + Yes/No pair + circle."""
    prompt = ("llMNBackupClearIsOkayTextSprite"
              if kind == 1 else "llMNBackupClearAreYouSureTextSprite")
    yes_lut = ("llMNBackupClearOptionYesHighlightPalette"
               if yes else "llMNBackupClearOptionYesNotPalette")
    if flash:
        yes_lut = "llMNBackupClearOptionConfirmPalette"
    no_lut = ("llMNBackupClearOptionNoNotPalette"
              if yes else "llMNBackupClearOptionNoHighlightPalette")
    circle_x = 193 if yes else 87
    token = f"BACKUP_CLEAR_CONFIRM{kind}_{'YES' if yes else 'NO'}"
    if flash:
        token += "_FLASH"
    parts: list[Placement] = [
        Placement("MNBackupClear", "", 58, 64, False,
                  fill=BACKUP_CLEAR_FRAME, size=(204, 1)),
        Placement("MNBackupClear", "", 58, 172, False,
                  fill=BACKUP_CLEAR_FRAME, size=(204, 1)),
        Placement("MNBackupClear", "", 58, 64, False,
                  fill=BACKUP_CLEAR_FRAME, size=(1, 108)),
        Placement("MNBackupClear", "", 262, 64, False,
                  fill=BACKUP_CLEAR_FRAME, size=(1, 108)),
        Placement("MNBackupClear", "llMNBackupClearOptionYesSprite",
                  189, 106, False, lut_symbol=yes_lut),
        Placement("MNBackupClear", "llMNBackupClearOptionNoSprite",
                  83, 106, False, lut_symbol=no_lut),
        Placement("MNBackupClear", "llMNBackupClearOptionCircleSprite",
                  circle_x, 110, False, BACKUP_CLEAR_PROMPT),
        Placement("MNBackupClear", prompt, 59, 83, False,
                  BACKUP_CLEAR_PROMPT),
    ]
    return SurfaceSpec(token, tuple(parts), MENU_FIELD,
                       under=BACKUP_CLEAR_BACKGROUND, box=(58, 64, 208, 112))


# Same post-atlas ordering as the item-switch/VS-options blocks.
BACKUP_CLEAR_SURFACE_SPECS = (
    SurfaceSpec("BACKUP_CLEAR", BACKUP_CLEAR_BACKGROUND, MENU_FIELD),
    *(backup_clear_row(_token, _symbol, _y, False)
      for _token, _symbol, _y in BACKUP_CLEAR_ROWS),
    *(backup_clear_row(f"{_token}_HI", _symbol, _y, True)
      for _token, _symbol, _y in BACKUP_CLEAR_ROWS),
    backup_clear_confirm(1, True),
    backup_clear_confirm(1, False),
    backup_clear_confirm(2, True),
    backup_clear_confirm(2, False),
    backup_clear_confirm(1, True, True),
    backup_clear_confirm(2, True, True),
)


# ---------------------------------------------------------------------------
# Native Character Data screen (mn/mndata/mncharacters.c).
# ---------------------------------------------------------------------------
#
# One full-screen bake per fighter. The source redraws the same static sprite
# groups whenever LEFT/RIGHT changes page: DATA header + CHARACTERS label and
# arrows, the fighter's name tag/name, story panel and game-history line. Its
# emblem is a 3D model; the DS screen keeps the live native fighter preview in
# BG0 and uses the source's 2D emblem sprite as a bounded presentation stand-in
# at the same left-side information column. The dynamic move-name pair is tied
# to the source showcase fighter's current random motion and therefore stays
# out of this static bake rather than being shown against the wrong motion.
CHARACTERS_KINDS = (
    # token, name, story, works, name x/y, tall tag, emblem
    ("MARIO", "Mario", "Mario", "Mario", 33, 50, False, "Mario"),
    ("FOX", "Fox", "Fox", "Fox", 46, 51, False, "Fox"),
    ("DONKEY", "Donkey", "Donkey", "Donkey", 24, 51, False, "Donkey"),
    ("SAMUS", "Samus", "Samus", "Samus", 24, 51, False, "Metroid"),
    ("LUIGI", "Luigi", "Luigi", "Luigi", 38, 50, False, "Mario"),
    ("LINK", "Link", "Link", "Link", 44, 49, False, "Zelda"),
    ("YOSHI", "Yoshi", "Yoshi", "Yoshi", 32, 49, False, "Yoshi"),
    ("CAPTAIN", "Captain", "Captain", "Captain", 24, 48, True, "FZero"),
    ("KIRBY", "Kirby", "Kirby", "Kirby", 34, 49, False, "Kirby"),
    ("PIKACHU", "Pikachu", "Pikachu", "Pikachu", 23, 50, False,
     "PMonsters"),
    ("PURIN", "Purin", "Purin", "Purin", 34, 49, True, "PMonsters"),
    ("NESS", "Ness", "Ness", "Ness", 42, 52, False, "Mother"),
)


def characters_surface(entry: tuple) -> SurfaceSpec:
    token, name, story, works, name_x, name_y, tall, emblem = entry
    tag = ("llMNCharactersNameTagTallSprite" if tall else
           "llMNCharactersNameTagDefaultSprite")
    tag_y = 44 if tall else 45
    parts = (
        Placement("MNCharacters", "", 0, 0, False,
                  fill=(0x00, 0x00, 0x00, 0xFF), size=(320, 240)),
        Placement("MNDataCommon", "llMNDataCommonDataHeaderSprite",
                  23, 17, False, (0x5F, 0x58, 0x46)),
        Placement("MNCharacters", "llMNCharactersLabelSprite",
                  157, 23, False, (0xF2, 0xC7, 0x0D),
                  env=(0x00, 0x00, 0x00)),
        Placement("MNDataCommon", "llMNDataCommonArrowLSprite",
                  257, 40, False, (0xE3, 0x7D, 0x0C)),
        Placement("MNDataCommon", "llMNDataCommonArrowRSprite",
                  275, 40, False, (0xE3, 0x7D, 0x0C)),
        Placement("MNCharacters", tag, 10, tag_y, False,
                  (0x7D, 0x45, 0x07)),
        Placement("MNCharacters", f"llMNCharacters{name}NameSprite",
                  name_x, name_y, False, (0x7D, 0x45, 0x07)),
        Placement("MNCharacters", "llMNCharactersStoryWallpaperSprite",
                  126, 54, False, (0x00, 0x00, 0x00)),
        Placement("MNCharacters", f"llMNCharacters{story}StorySprite",
                  126, 54, False, (0xFF, 0xFF, 0xFF)),
        Placement("MNCharacters", "llMNCharactersWorksWallpaperSprite",
                  116, 173, False, (0xCF, 0xCF, 0xAE)),
        Placement("MNCharacters", f"llMNCharacters{works}WorksSprite",
                  139, 180, False, (0xBC, 0xBF, 0xFF)),
        Placement("FTEmblemSprites", f"llFTEmblemSprites{emblem}Sprite",
                  35, 112, False, (0x44, 0x44, 0x44)),
    )
    return SurfaceSpec(f"CHARACTERS_{token}", parts, MENU_FIELD,
                       box=(0, 0, 320, 240))


# Converted after every pre-existing block so existing surface IDs remain
# stable. The tuple is in fighter-kind enum order, allowing the native screen
# to index `CHARACTERS_MARIO + fkind` directly.
CHARACTERS_SURFACE_SPECS = tuple(characters_surface(entry)
                                 for entry in CHARACTERS_KINDS)


# ---------------------------------------------------------------------------
# P2-6 -- source Bonus Practice character selects, DS-native presentation.
# ---------------------------------------------------------------------------
#
# `mnplayers1pbonus.c` owns the behaviour of BOTH bonus selects: it is one
# source TU behind nSCKind1PBonus1Players and nSCKind1PBonus2Players, and
# sMNPlayers1PBonusBonusKind (InitVars :2771-2775) is the only difference --
# 0 Break the Targets, 1 Board the Platforms -- which an A press on the title
# flips in place (CheckGameModeInRange :2056, UpdateGameMode :2081-2102).
# Cursor hit tests, puck and pick, costume, records, B/back and START stay
# the source's; these surfaces are only its presentation sink, exactly as the
# ONEP_* family above is for mnplayers1pgame.c (nds_menu_shell_onep.c draws
# both from their sources' state).
#
# The grid is the 1P select's own (onep_portrait_grid_parts), so the 1P
# select's READY band (ONEP_READY_*) and the four save-lock cells
# (CSS_LOCKED_*) restore this base unchanged -- check_bonus_css_shared_states
# proves it on the composited texels rather than assuming it.  What differs is
# the source's own layout: no time selector and no Option column (this source
# makes neither), the 1P card 33 px further right (MakeGate :743-796), the
# title tracking the bonus kind (MakeLabels :877-910), and the puck fighter's
# record under the fighter column (MakeHiScore :1171-1178) plus, once every
# fighter has cleared the bonus, the all-fighter total (MakeTotalTime
# :1187-1244).  Every family below sits on the stone alone except the gate, so
# a state change is one opaque restore of its own box.
#
# Appended after every older family in main(), so no pre-existing id moves.
def bonus_css_screen_parts() -> tuple[Placement, ...]:
    return onep_portrait_grid_parts() + (
        # mnPlayers1PBonusMakeGate (:755-791): the 1P-specific red card at
        # (58,127) and the black 1P tag at pos_x[0] + 58 = (66,132).  Like the
        # 1P select's card, its authored LUT is the GateMan1P LUT
        # mnPlayers1PBonusSetGateLUT assigns (:728-740), so no override.
        Placement("MNPlayers1PMode", "llMNPlayers1PModeRedCardSprite",
                  58, 127, False),
        Placement("MNPlayersCommon", "llMNPlayersCommon1PTextSprite",
                  66, 132, False, (0x00, 0x00, 0x00)),
        # mnPlayers1PBonusMakeLabels (:905-909): BACK at (244,23), no tint.
        # The title beside it changes with the bonus kind, so it is a state.
        Placement("MNPlayersCommon", "llMNPlayersCommonBackButtonSprite",
                  244, 23, False),
    )


# mnPlayers1PBonusMakeLabels (:885-897): the kind's own title at (27,24),
# PRIM E3/AC/04.  In sMNPlayers1PBonusBonusKind order.
BONUS_TITLE_BOX = (27, 24, 192, 11)
BONUS_TITLE_STATES = (
    ("TARGETS", "llMNPlayersGameModesBonus1BreakTheTargetsTextSprite"),
    ("PLATFORMS", "llMNPlayersGameModesBonus2BoardThePlatformsTextSprite"),
)

# mnPlayers1PBonusMakeNameAndEmblem (:575-625): the series emblem in black at
# (68,144) and the fighter's name at (66,202) -- the 1P select's pair, 33 px
# right; ONEP_EMBLEM_SYMBOL/ONEP_NAME_SYMBOL transcribe the identical tables
# (:587-604).  The box is the card's own 82-px span: the source's TOTAL BEST
# TIME starts at x 142, two pixels past it, and owns its own box below.
BONUS_GATE_BOX = (58, 127, 82, 92)

# THE RECORD ROW.  The puck process re-runs mnPlayers1PBonusMakeHiScore every
# frame (:2248): nothing off the grid (:1048/:1121), the best time when the
# puck fighter has cleared the bonus (CheckBonusComplete :1153-1168,
# MakeBestTime :1033-1094) and otherwise the best count with the kind's own
# word (MakeBestTaskCount :1107-1150, REGION_US positions).  Labels and time
# marks are box-wide states over the stone; the digits are BONUS_DIGIT_*
# glyphs placed per MakeNumber, so a value change is a restore plus glyphs.
# The box runs past the frame because the count words are 95/96 px rasters at
# x 235 (their ink ends at x 280); the canvas itself clips at the screen.
BONUS_RECORD_GREY = (0x7E, 0x7C, 0x77)
BONUS_RECORD_BOX = (177, 194, 155, 12)
BONUS_RECORD_STATES = (
    ("NONE", ()),
    ("TIME", (
        Placement("MNPlayers1PMode", "llMNPlayers1PModeBestTimeTextSprite",
                  177, 198, False, BONUS_RECORD_GREY),
        Placement("MNPlayers1PMode", "llMNPlayers1PModeSecSprite",
                  239, 195, False, BONUS_RECORD_GREY, env=(0x00, 0x00, 0x00)),
        Placement("MNPlayers1PMode", "llMNPlayers1PModeCSecSprite",
                  261, 195, False, BONUS_RECORD_GREY,
                  env=(0x00, 0x00, 0x00)))),
    ("TARGETS", (
        Placement("MNPlayers1PMode", "llMNPlayers1PModeTargetsTextSprite",
                  235, 195, False, BONUS_RECORD_GREY),)),
    ("PLATFORMS", (
        Placement("MNPlayers1PMode", "llMNPlayers1PModePlatformsTextSprite",
                  235, 195, False, BONUS_RECORD_GREY),)),
)

# THE TOTAL ROW.  mnPlayers1PBonusMakeTotalTime (:1198-1243) is made at entry
# (:2860-2863) and on the title toggle (:2093-2101), only when
# CheckBonusCompleteAll (:2799) says every fighter has cleared the bonus.
BONUS_TOTAL_BOX = (142, 206, 141, 11)
BONUS_TOTAL_STATES = (
    ("NONE", ()),
    ("TIME", (
        Placement("MNPlayers1PMode",
                  "llMNPlayers1PModeTotalBestTimeTextSprite",
                  142, 209, False, BONUS_RECORD_GREY),
        Placement("MNPlayers1PMode", "llMNPlayers1PModeCSecSprite",
                  261, 206, False, BONUS_RECORD_GREY, env=(0x00, 0x00, 0x00)),
        Placement("MNPlayers1PMode", "llMNPlayers1PModeSecSprite",
                  239, 206, False, BONUS_RECORD_GREY,
                  env=(0x00, 0x00, 0x00)))),
)

# mnPlayers1PBonusMakeNumber (:181-217) draws every record value one HUD
# digit at a time, llIFCommonDigits<N>Sprite under SetDigitColors (:150-160,
# ENV black / PRIM 7E/7C/77 from the callers' colors2).  KEYED glyphs at a
# dummy origin: the presenter places each at its own digit site through
# ndsUiKitBlitSurfacesAt, so fifteen digit sites cost ten manifest rows (a
# per-site bake would cost 150, and every row is overlay RAM).  The box is
# the 8x10 cell so the narrower 1 keeps the same canvas.
BONUS_DIGIT_BOX = (0, 0, 8, 10)


def bonus_css_state(token: str, parts: tuple[Placement, ...],
                    box: tuple[int, int, int, int]) -> SurfaceSpec:
    return SurfaceSpec(token, parts, None, under=bonus_css_screen_parts(),
                       box=box)


# The runtime indexes BONUS_GATE_MARIO + fkind and BONUS_DIGIT_0 + digit, so
# both blocks stay contiguous in that order (pinned by nds_menu_shell_onep.c's
# _Static_asserts and by test_bonus_css_native.py).
BONUS_CSS_SURFACE_SPECS = (
    SurfaceSpec("BONUS_CSS_SCREEN", bonus_css_screen_parts(), MENU_FIELD),
    *(bonus_css_state(
        f"BONUS_TITLE_{_token}",
        (Placement("MNPlayersGameModes", _symbol, 27, 24, False,
                   (0xE3, 0xAC, 0x04)),),
        BONUS_TITLE_BOX)
      for _token, _symbol in BONUS_TITLE_STATES),
    bonus_css_state("BONUS_GATE_EMPTY", (), BONUS_GATE_BOX),
    *(bonus_css_state(
        f"BONUS_GATE_{_token}",
        (Placement("FTEmblemSprites", ONEP_EMBLEM_SYMBOL[_fkind],
                   68, 144, False, (0x00, 0x00, 0x00)),
         Placement("MNPlayersCommon", ONEP_NAME_SYMBOL[_fkind],
                   66, 202, False)),
        BONUS_GATE_BOX)
      for _fkind, _token in enumerate(ONEP_FIGHTER_TOKEN)),
    *(bonus_css_state(f"BONUS_RECORD_{_token}", _parts, BONUS_RECORD_BOX)
      for _token, _parts in BONUS_RECORD_STATES),
    *(bonus_css_state(f"BONUS_TOTAL_{_token}", _parts, BONUS_TOTAL_BOX)
      for _token, _parts in BONUS_TOTAL_STATES),
    *(SurfaceSpec(f"BONUS_DIGIT_{_digit}",
                  (Placement("IFCommonDigits",
                             f"llIFCommonDigits{_digit}Sprite", 0, 0, False,
                             BONUS_RECORD_GREY, env=(0x00, 0x00, 0x00)),),
                  None, box=BONUS_DIGIT_BOX)
      for _digit in range(10)),
)


# P7 C2 (2026-10-19): with Remix contents compiled, the Bonus 1/2 Practice
# selects are the native screen's one-card mode too (nds_menu_shell_css.c
# sCssOneP 2) on Remix's grid, as the 1P select is (ONEP_P4_*). Their base is
# the grid with mnPlayers1PBonusMakeGate's red card and 1P tag and BACK lifted
# with the header; the bonus kind's title, the card's emblem and name for every
# selection the VS screen has a gate for (CSS_FIGHTER_TOKEN order:
# BONUS_P4_GATE_F<n>), the record row and the total row are states over it, as
# the vanilla family's are over its grid. The READY band is the 1P select's
# (ONEP_P4_READY_*) and the digits are BONUS_DIGIT_*: both bases are the bare
# grid inside the band and the save-lock cells (check_bonus_css_shared_states).
if P4_CSS is not None:
    def bonus_p4_css_screen_parts() -> tuple[Placement, ...]:
        return tuple(list(p4_css_screen_parts()) + [
            Placement("MNPlayers1PMode", "llMNPlayers1PModeRedCardSprite",
                      58, 127, False),
            Placement("MNPlayersCommon", "llMNPlayersCommon1PTextSprite",
                      66, 132, False, (0x00, 0x00, 0x00)),
            Placement("MNPlayersCommon", "llMNPlayersCommonBackButtonSprite",
                      244, 23 + CSS_HEADER_DY, False),
        ])

    _BONUS_P4 = bonus_p4_css_screen_parts()
    SURFACE_SOURCES.append(SurfaceSpec("BONUS_P4_CSS_SCREEN", _BONUS_P4,
                                       MENU_FIELD))
    for _token, _symbol in BONUS_TITLE_STATES:
        SURFACE_SOURCES.append(SurfaceSpec(
            f"BONUS_P4_TITLE_{_token}",
            (Placement("MNPlayersGameModes", _symbol, 27, 24 + CSS_HEADER_DY,
                       False, (0xE3, 0xAC, 0x04)),),
            None, under=_BONUS_P4,
            box=(BONUS_TITLE_BOX[0], BONUS_TITLE_BOX[1] + CSS_HEADER_DY,
                 BONUS_TITLE_BOX[2], BONUS_TITLE_BOX[3])))
    SURFACE_SOURCES.append(SurfaceSpec(
        "BONUS_P4_GATE_EMPTY", (), None, under=_BONUS_P4, box=BONUS_GATE_BOX))
    for _index in range(len(CSS_FIGHTER_TOKEN)):
        _emblem = CSS_EMBLEM_SYMBOL[_index]
        if not isinstance(_emblem, tuple):
            _emblem = ("FTEmblemSprites", _emblem)
        _name = CSS_NAME_SYMBOL[_index]
        if not isinstance(_name, tuple):
            _name = ("MNPlayersCommon", _name)
        SURFACE_SOURCES.append(SurfaceSpec(
            f"BONUS_P4_GATE_F{_index}",
            (Placement(_emblem[0], _emblem[1], 68, 144, False,
                       (0x00, 0x00, 0x00)),
             Placement(_name[0], _name[1], 66, 202, False,
                       trim_clear=_name[0].startswith("p4:"))),
            None, under=_BONUS_P4, box=BONUS_GATE_BOX))
    for _token, _parts in BONUS_RECORD_STATES:
        SURFACE_SOURCES.append(SurfaceSpec(
            f"BONUS_P4_RECORD_{_token}", _parts, None, under=_BONUS_P4,
            box=BONUS_RECORD_BOX))
    for _token, _parts in BONUS_TOTAL_STATES:
        SURFACE_SOURCES.append(SurfaceSpec(
            f"BONUS_P4_TOTAL_{_token}", _parts, None, under=_BONUS_P4,
            box=BONUS_TOTAL_BOX))


# P3: VS START carries the wireless choice as a value word inside its own tab,
# the way the rule button carries TIME/STOCK: OFF, HOST or JOIN, chosen with
# left/right and confirmed with A. The source has no art for the words, so they
# are set in its own menu font (MNCommonFonts) at twice its size, black like
# the button's label; the label moves left to leave them room inside the tab.
# Every state shares one box (the tab's own), so a re-blit overwrites exactly.
NET_START_WORDS = ("OFF", "HOST", "JOIN")
NET_START_LABEL_X = 124
NET_START_WORD_X = 238
NET_START_WORD_Y = 40
NET_START_BOX = (120, 31, 16 + (VS_BUTTON_SPAN * 8) + 17, 29)


def net_start_button(word: str, suffix: str, state) -> SurfaceSpec:
    spec = vs_button(f"VS_BTN_START_NET_{word}_{suffix}", 120, 31, state,
                     (vs_text("MNVSMode", "llMNVSModeVSStartTextSprite",
                              NET_START_LABEL_X, 36),
                      Placement("MNCommonFonts", "", NET_START_WORD_X,
                                NET_START_WORD_Y, False, (0x00, 0x00, 0x00),
                                text=word, text_scale=2)))
    return SurfaceSpec(spec.token, spec.parts, spec.background,
                       under=spec.under, box=NET_START_BOX)


NET_START_SURFACE_SPECS = tuple(
    net_start_button(_word, _suffix, _state)
    for _word in NET_START_WORDS
    for _suffix, _state in (("NOT", VS_TAB_NOT), ("HI", VS_TAB_HI),
                            ("SEL", VS_TAB_SEL)))


# P3 (owner, 2026-10-07): a caption under VS Options says what VS START's
# wireless value means. White in the same menu font and size as the value
# word, with a black drop shadow for the lighter parts of the collage, in two
# lines that continue the buttons' staircase (each tab starts 23 px left of the
# one above: 120, 97, 74, 51, so 28), which keeps the longest line off the
# gold paper. The three captions share one box over the baked backdrop, so a
# change re-blits exactly.
NET_HINT_LINES = {
    "OFF": ("WIRELESS", "MULTIPLAYER OFF"),
    "HOST": ("HOSTING WIRELESS", "MULTIPLAYER ROOM"),
    "JOIN": ("JOINING WIRELESS", "MULTIPLAYER ROOM"),
}
NET_HINT_X = 28
NET_HINT_Y = 184
NET_HINT_STEP = 12
NET_HINT_SHADOW = 2
NET_HINT_BOX = (26, 182, 172, 28)


# Why a search has not found its way into a room yet (nds_menu_shell_mode_vs.c,
# ndsMenuShellVsHintSurface): the caption's own place, font and length.
NET_WAIT_LINES = {
    "MATCH": ("MATCH IS RUNNING", "YOU JOIN NEXT"),
    "FULL": ("THE ROOM IS FULL", "PLEASE WAIT"),
    "OTHER": ("ROOM HAS ANOTHER", "GAME VERSION"),
}


def net_hint(word: str, lines: tuple[str, str]) -> SurfaceSpec:
    parts = []
    for row, text in enumerate(lines):
        y = NET_HINT_Y + (row * NET_HINT_STEP)
        parts.append(Placement("MNCommonFonts", "", NET_HINT_X + NET_HINT_SHADOW,
                               y + NET_HINT_SHADOW, False, (0x00, 0x00, 0x00),
                               text=text, text_scale=2))
        parts.append(Placement("MNCommonFonts", "", NET_HINT_X, y, False,
                               (0xFF, 0xFF, 0xFF), text=text, text_scale=2))
    return SurfaceSpec(f"VS_NET_HINT_{word}", tuple(parts), MENU_FIELD,
                       under=VS_BACKGROUND, box=NET_HINT_BOX)


NET_HINT_SURFACE_SPECS = tuple(net_hint(_word, NET_HINT_LINES[_word])
                               for _word in NET_START_WORDS)
NET_WAIT_SURFACE_SPECS = tuple(net_hint(_word, _lines)
                               for _word, _lines in NET_WAIT_LINES.items())


# ---------------------------------------------------------------------------
# P7 U9 (2026-10-19) -- the VS Record screen over every selectable fighter.
# ---------------------------------------------------------------------------
#
# mnVSRecordFuncStart (mn/mndata/mnvsrecord.c:2168) draws three views of the
# twelve fighters on a black field: the DATA header plate, the VS RECORD
# label and the view's subtitle (:524, :592), a one-pixel grid in
# 0x62/0x62/0x6A (:795), fighter icons, and every number in the source's own
# 4x7 digits, cream over black (mnVSRecordMakeDigits :255). Up to 33
# selection ids do not fit its tables, so the native screen
# (nds_menu_shell_vsrecord.c) pages them and draws from two kinds of surface:
# an opaque BASE per view -- the field, the header, the label, the subtitle
# and the view's fixed art -- blitted when the view changes, and one keyed
# ATLAS it loads once and copies sub-rectangles of for everything that moves.
#
# THE ATLAS. An icon per selection id: its Remix select portrait (the P4
# grid's cell; a vanilla bake uses the source's MNPlayersPortraits for the
# twelve and Mario's for Metal Mario), box-filtered 32 -> 16. The source's
# digits, point, colon and slash in the two colours it draws numbers in --
# cream table values (:1239) and grey portrait stats (:1082) -- at the
# source's own 4x7: at the frame's 4/5 they are 3x6 and do not read. The
# column labels at the frame's 4/5, grey as the source tints them (:1599).
# Every rectangle is published in part order (kNdsUiKitVsrecRects), so the
# runtime never hand-copies a bake coordinate.
VSREC_SELS = 33  # P7 selection ids: the twelve, Metal Mario, contents 1-20
VSREC_ICON = 16
VSREC_FIELD = (0x00, 0x00, 0x00)  # mnVSRecordFuncStart's camera fill
VSREC_CREAM = (0xE5, 0xD1, 0x99)
VSREC_GREY = (0x8A, 0x88, 0x92)
VSREC_ORANGE = (0xE3, 0x7D, 0x0C)
VSREC_DIGIT_PITCH = 5
VSREC_DIGIT_ROWS = (("CREAM", VSREC_CREAM, 48), ("GREY", VSREC_GREY, 56))
VSREC_SYMBOLS = (("POINT", "SymbolPoint", 50), ("COLON", "SymbolColon", 53),
                 ("SLASH", "SymbolSlash", 56))
VSREC_LABELS = ("WinPercent", "KOs", "TKO", "SDPercent", "Time", "UsePercent",
                "Avg", "KOd", "Total")
VSREC_LABEL_SLOT = 32
VSREC_LABELS_Y = 64
VSREC_ATLAS_H = 82
# mnVSRecordGetFighterKindByIndex (:120): the order a vanilla bake lists.
VSREC_VANILLA_ORDER = (0, 2, 5, 3, 6, 8, 1, 9, 4, 7, 11, 10, 12)
VSREC_VANILLA_PORTRAIT = ("Mario", "Fox", "Donkey", "Samus", "Luigi", "Link",
                          "Yoshi", "Captain", "Kirby", "Pikachu", "Purin",
                          "Ness")
# The Indiv view's portrait plate and the portrait centred on it, DS pixels.
VSREC_WALLPAPER_XY = (12, 38)
VSREC_PORTRAIT_XY = (19, 44)


def ds_src(value: int) -> int:
    """The source-frame coordinate whose 4/5 lands on DS pixel `value`."""
    src = (value * FRAME_SCALE[1]) // FRAME_SCALE[0]
    while frame_pos(src) < value:
        src += 1
    if frame_pos(src) != value:
        raise ConvertError(f"no source coordinate lands on DS {value}")
    return src


def vsrec_cell_sel(cell: dict) -> int | None:
    """A P4 grid cell's P7 selection id (nds_p7.h), None for the chooser."""
    if cell.get("random"):
        return None
    if cell["fkind"] is not None:
        return 12 if cell["fkind"] == 13 else cell["fkind"]
    return 12 + cell["content"]


def vsrec_order() -> tuple[int, ...]:
    """The screen's unsorted order: the select grid's, row by row."""
    if P4_CSS is None:
        return VSREC_VANILLA_ORDER
    return tuple(sel for sel in (vsrec_cell_sel(c) for c in P4_CSS["cells"])
                 if sel is not None)


def vsrec_portrait(sel: int) -> tuple[str, str]:
    """(o2r, symbol) of selection `sel`'s select portrait."""
    if P4_CSS is not None:
        for cell in P4_CSS["cells"]:
            if vsrec_cell_sel(cell) == sel:
                return p4_sprite("portraits", cell["portrait"])
        return p4_sprite("portraits", P4_CSS["none_portrait"])
    fkind = 0 if sel == 12 else sel
    if fkind < len(VSREC_VANILLA_PORTRAIT):
        return ("MNPlayersPortraits",
                f"llMNPlayersPortraits{VSREC_VANILLA_PORTRAIT[fkind]}Sprite")
    return ("MNPlayersPortraits",
            "llMNPlayersPortraitsPortraitQuestionMarkSprite")


def vsrec_atlas() -> tuple[tuple[str, ...], tuple[Placement, ...]]:
    names: list[str] = []
    parts: list[Placement] = []
    for sel in range(VSREC_SELS):
        o2r, symbol = vsrec_portrait(sel)
        names.append(f"ICON_{sel}")
        parts.append(Placement(o2r, symbol,
                               ds_src((sel % 16) * VSREC_ICON),
                               ds_src((sel // 16) * VSREC_ICON), False,
                               dest=(VSREC_ICON, VSREC_ICON)))
    for tone, tint, y in VSREC_DIGIT_ROWS:
        for digit in range(10):
            names.append(f"{tone}_{digit}")
            parts.append(Placement("MNVSRecordMain",
                                   f"llMNVSRecordMainDigit{digit}Sprite",
                                   ds_src(digit * VSREC_DIGIT_PITCH),
                                   ds_src(y), False, tint, env=VSREC_FIELD,
                                   scale=(1, 1)))
        for token, sprite, x in VSREC_SYMBOLS:
            names.append(f"{tone}_{token}")
            parts.append(Placement("MNVSRecordMain",
                                   f"llMNVSRecordMain{sprite}Sprite",
                                   ds_src(x), ds_src(y), False, tint,
                                   env=VSREC_FIELD, scale=(1, 1)))
    for index, label in enumerate(VSREC_LABELS):
        names.append(f"LABEL_{label.upper()}")
        parts.append(Placement("MNVSRecordMain",
                               f"llMNVSRecordMainLabel{label}Sprite",
                               ds_src((index % 8) * VSREC_LABEL_SLOT),
                               ds_src(VSREC_LABELS_Y + 10 * (index // 8)),
                               False, VSREC_GREY))
    return tuple(names), tuple(parts)


VSREC_ATLAS_NAMES, _VSREC_ATLAS_PARTS = vsrec_atlas()


def vsrec_header(subtitle: str) -> list[Placement]:
    """mnVSRecordMakeLabels (:524) and the view's subtitle (:592)."""
    return [
        Placement("MNDataCommon", "llMNDataCommonDataHeaderSprite", 24, 17,
                  False, (0x5F, 0x58, 0x46)),
        Placement("MNVSRecordMain", "llMNVSRecordMainLabelSprite", 99, 23,
                  False, (0xF2, 0xC7, 0x0D), env=VSREC_FIELD),
        Placement("MNVSRecordMain", subtitle, 222, 28, False,
                  (0x00, 0x00, 0x00)),
    ]


def vsrec_down_arrows() -> Placement:
    """mnVSRecordMakeResortArrows (:667), on Battle Score and Ranking."""
    return Placement("MNVSRecordMain", "llMNVSRecordMainDownArrowsSprite",
                     281, 39, False, VSREC_ORANGE)


def vsrec_wallpaper() -> Placement:
    return Placement("MNVSRecordMain", "llMNVSRecordMainPortraitWallpaperSprite",
                     ds_src(VSREC_WALLPAPER_XY[0]),
                     ds_src(VSREC_WALLPAPER_XY[1]), False)


def vsrec_base(token: str, parts: list[Placement]) -> SurfaceSpec:
    return SurfaceSpec(token, tuple(parts), VSREC_FIELD, box=(0, 0, 320, 240))


# The Indiv view's text, in the source's menu font at twice its size so it
# reads (the source's "ATTACK 3TOTAL" kerning escape becomes a plain space).
VSREC_INDIV_LINES = ("RANKING", "USED %", "ATTACK TOTAL", "DAMAGE TOTAL")
VSREC_INDIV_LINE_X = 70
VSREC_INDIV_LINE_Y = 40
VSREC_INDIV_LINE_STEP = 12
# The Indiv table's row labels (mnVSRecordMakeIndivPortraitAll :1719).
VSREC_INDIV_ROW_LABELS = ("WinPercent", "KOs", "KOd", "Avg")
VSREC_INDIV_ROW_Y = 113
VSREC_INDIV_ROW_STEP = 15

VSREC_SURFACE_SPECS = (
    SurfaceSpec("VSREC_ATLAS", _VSREC_ATLAS_PARTS, None,
                box=(0, 0, 320, ds_src(VSREC_ATLAS_H))),
    vsrec_base("VSREC_BASE_SCORE", vsrec_header(
        "llMNVSRecordMainBattleScoreSprite") + [
        vsrec_down_arrows(),
        Placement("MNVSRecordMain", "llMNVSRecordMainLabelTotalSprite",
                  ds_src(222), ds_src(38), False, VSREC_GREY)]),
    vsrec_base("VSREC_BASE_RANK", vsrec_header(
        "llMNVSRecordMainUnknown2Sprite") + [
        vsrec_down_arrows(),
        Placement("MNVSRecordMain", "llMNVSRecordMainSideArrowsSprite",
                  ds_src(1), ds_src(36), False, VSREC_ORANGE)]),
    vsrec_base("VSREC_BASE_INDIV", vsrec_header(
        "llMNVSRecordMainUnknown1Sprite") + [
        vsrec_wallpaper(),
        Placement("MNDataCommon", "llMNDataCommonArrowLSprite",
                  ds_src(2), ds_src(57), False, VSREC_ORANGE),
        Placement("MNDataCommon", "llMNDataCommonArrowRSprite",
                  ds_src(57), ds_src(57), False, VSREC_ORANGE),
        *(Placement("MNCommonFonts", "", ds_src(VSREC_INDIV_LINE_X),
                    ds_src(VSREC_INDIV_LINE_Y + _row * VSREC_INDIV_LINE_STEP),
                    False, VSREC_GREY, text=_text, text_scale=2)
          for _row, _text in enumerate(VSREC_INDIV_LINES)),
        *(Placement("MNVSRecordMain", f"llMNVSRecordMainLabel{_label}Sprite",
                    ds_src(2),
                    ds_src(VSREC_INDIV_ROW_Y + 3 +
                           _row * VSREC_INDIV_ROW_STEP),
                    False, VSREC_GREY)
          for _row, _label in enumerate(VSREC_INDIV_ROW_LABELS))]),
    # The Indiv portrait, one state per selection id over the plate, so a
    # change re-blits exactly (the portraits carry transparent texels).
    *(SurfaceSpec(f"VSREC_PORTRAIT_{_sel}",
                  (Placement(*vsrec_portrait(_sel),
                             ds_src(VSREC_PORTRAIT_XY[0]),
                             ds_src(VSREC_PORTRAIT_XY[1]), False,
                             dest=(32, 32)),),
                  VSREC_FIELD, under=(vsrec_wallpaper(),),
                  box=(ds_src(VSREC_PORTRAIT_XY[0]),
                       ds_src(VSREC_PORTRAIT_XY[1]), 40, 40))
      for _sel in range(VSREC_SELS)),
)



# ---------------------------------------------------------------------------
# P2-1i -- the title screen's own background: `mnTitleMakeFire`.
# ---------------------------------------------------------------------------
#
# THE TITLE SCREEN'S BACKGROUND IS THE FIRE, and the owner overruled P2-1h's
# decision to sacrifice it.  What the source draws (mntitle.c:934-996) is ONE
# GObj carrying TWO SObjs over a black fill camera:
#
#   sobj[0]  texture 12  pos (-32, -16)  scale (12.0, 8.5)
#   sobj[1]  texture  0  pos (  8,   8)  scale ( 9.5,  7.0)
#
# and `mnTitleFireProcUpdate` advances EACH sobj's own texture index by one a
# tic, wrapping at 30 (`mnTitleUpdateFireSprite`, :906).  The phase difference
# is therefore constant at 12, so the pair takes exactly THIRTY distinct
# states and the whole animation is a thirty-entry cycle -- which is what makes
# it bakeable at all.  The textures are `llMNTitleFireAnimFrame1..30Sprite`,
# 32x32 RGBA32 each, blown up 12x/8.5x, so the screen image is a very
# low-frequency field and survives being stored small.
#
# The draw combiner is `colour = TEXEL0, alpha = TEXEL0 * PRIMITIVE`
# (mntitle.c:872) with the primitive alpha `sMNTitleFireAlpha`, which
# `mnTitleShowFire` sets to 0xFF on the branch this build takes (scene_prev is
# never the opening cinematic until P2-7), so the resting composite is the two
# layers alpha-blended at their own texel alpha over black.
#
# THE CAMERA COLOUR IS THE FIELD THE FIRE BURNS OVER, and it is NOT a
# modulator of the artwork -- `mnTitleFireProcDisplay` (:864) sets the combiner
# to RGB = TEXEL0, A = TEXEL0.a * PRIM.a, so the sprites carry their own colour
# and the camera's `color` reaches the screen as a literal fill: the fire
# camera is made with COBJ_FLAG_FILLCOLOR (:1393), which `gcPrepCamera` turns
# into G_CYC_FILL + gDPFillRectangle over the whole viewport
# (sys/objdisplay.c:2750-2756).
#
# THAT FILL IS LOAD-BEARING, measured, not assumed: both fire layers are
# SP_TRANSPARENT and semi-transparent nearly everywhere, so over the thirty
# states the fill's mean transmittance through the pair is 125.4/255 -- 49% of
# the title's field is the fill colour, and only 0.012% of texels are fully
# uncovered.  A bake onto BLACK therefore ships a title about half as bright as
# the source's, which is owner finding 4.  It is baked onto the fill instead.
#
# WHICH fill: `mnTitleInitVars` (:358) seeds a RANDOM one of seven
# `dMNTitleFireColors{R,G,B}` on our branch and `mnTitleFireCameraProcUpdate`
# (:1329) re-rolls it every 260 tics with an 80-tic crossfade.  All seven are
# near-white (min channel 0x64).  A DS background layer has no per-channel
# modulator at 16bpp, so a 16bpp bake has to pin one of the seven; it pins
# entry 0, which is exactly (0xFF, 0xFF, 0xFF) -- the table's own first entry
# and the identity.  THE PINNING IS THE APPROXIMATION, the black field was a
# defect.
FIRE_FILL = (0xFF, 0xFF, 0xFF)   # dMNTitleFireColors{R,G,B}[0]
FIRE_FRAMES = 30
FIRE_PHASE = 12          # sobj[0] starts at texture 12, sobj[1] at 0
FIRE_CELL_W = 51         # 5 columns x 51 = 255 <= 256
FIRE_CELL_H = 42         # 6 rows    x 42 = 252 <= 256
FIRE_COLS = 5
FIRE_ROWS = 6
FIRE_TEX = 32            # every frame sprite is 32x32

# The DS affine steps, in 8.8: PA = cell_w * 256 / 256, PD = cell_h * 256 /
# 192.  BG3 is an extended-rotscale bitmap (`bgInit(3, BgType_Bmp16,
# BgSize_B16_256x256, ...)`) so the whole upscale is the 2D hardware's, the
# frame select is the reference point, and a frame costs FOUR register writes.
FIRE_PA = (FIRE_CELL_W * 256) // DS_SCREEN_W
FIRE_PD = (FIRE_CELL_H * 256) // DS_SCREEN_H

# P2-1L (2), OWNER BUG: "a title overlay not spanning the screen -- gaps on the
# left and even more on the right".  THE ELEMENT IS THE FIRE ITSELF, and the
# gap is this table's own mapping rather than anything drawn over it.  (Round 5
# first attributed this to the animation's torn poses; the owner re-checked on
# the repaired ROM and it was still there, which is what sent the search here.)
#
# THE SOURCE HAS NO GAP, and its own camera is why.  The fire SObjs are display
# link 0 (`gcAddGObjDisplay(fire_gobj, mnTitleFireProcDisplay, 0, ...)`,
# mntitle.c:945), and the camera that renders links 0 and 1 is the sprite
# camera in `mnTitleMakeCameras`, whose viewport is `syRdpSetViewport(
# &cobj->viewport, 10, 10, 310, 230)` (:1413).  So the fire is drawn through
# the SAME 300x220 active area at (10,10) that P2-1k (f) established for every
# other background in this shell -- and the nearer fire SObj's own texture
# rectangle, source x [8, 8 + 32*9.5) = [8, 312) and y [8, 8 + 32*7) = [8, 232),
# CONTAINS that viewport on all four sides.
#
# This atlas was mapping the whole 320x240 FRAME instead (step = 320/51), which
# drags the frame's out-of-viewport margin -- source x < 10 and x >= 310, which
# the source's camera never shows -- onto a DS panel that has no overscan to
# eat it.  Measured on the shipped ROM, three separate captures: the only two
# column steps that reproduce across all of them are x=5|6 and x=240|241.  The
# nearer layer was absent from screen columns 0..5 and 241..255, leaving those
# strips as the far layer alone over the white fill -- 25 to 56 luma brighter
# than the interior.  Left 6 px, right 15 px: the owner's "gaps on the left,
# even more on the right", to the column.
#
# Mapping the active area instead puts every atlas texel inside BOTH layers'
# rectangles, so the fire reaches all four panel edges with no invented
# content.  Same 255x252 atlas, same four affine registers, no runtime change:
# FIRE_PA/FIRE_PD still map the screen onto the whole cell, and only what each
# texel SAMPLES moves.  The fire is ~7% larger against the foreground art than
# it was, which is the same resampling P2-1k (f) accepted for the collage and
# for the same reason -- nothing is registered to a flame.
FIRE_VIEW_X, FIRE_VIEW_Y = 10.0, 10.0
FIRE_VIEW_W, FIRE_VIEW_H = 300.0, 220.0

# `sobj->pos`, `sprite.scalex/scaley` for the two layers, in the source's frame.
FIRE_LAYERS = ((-32.0, -16.0, 12.0, 8.5), (8.0, 8.0, 9.5, 7.0))


def _fire_sample(raster, u: float, v: float) -> tuple[int, int, int, int]:
    """Bilinear tap of one 32x32 fire texture.

    The atlas is an UPSAMPLE of the source on both axes (a 51-wide cell spans
    the source's 300 px active width, which is about 31.6 of the nearer layer's
    32 texels), so bilinear is the reconstruction that matches what an N64
    texture rectangle at G_TF_BILERP puts on the television -- and point
    sampling here would bake in blocks the hardware upscale would then magnify
    again.

    P2-1L (2).  THE COVERAGE TEST IS THE RECTANGLE'S, NOT THE LAST TEXEL
    CENTRE'S.  spDraw draws each fire SObj as a texture rectangle 32 texels
    wide, so the sprite covers `u` in [0, 32): the final texel is a whole texel
    of coverage, not a zero-width edge.  Rejecting `u > 31` dropped that last
    texel column and row of every layer, which on the nearer layer (scale
    9.5/7.0) is 9.5 source px of missing fire down the right edge and 7 px
    along the bottom -- it TRIPLED the right gap, 5 screen px to 15, while
    leaving the left one at 6, and that asymmetry is what the owner reported.
    Taps past the last centre clamp to it, which is the G_TX_CLAMP the source's
    own tile descriptor asks for and what `x1`/`y1` below already did.
    """
    if (u < 0.0) or (v < 0.0) or (u >= FIRE_TEX) or (v >= FIRE_TEX):
        return (0, 0, 0, 0)
    x0 = int(u)
    y0 = int(v)
    x1 = min(x0 + 1, FIRE_TEX - 1)
    y1 = min(y0 + 1, FIRE_TEX - 1)
    fx = u - x0
    fy = v - y0
    out = []
    for c in range(4):
        top = (raster[y0][x0][c] * (1.0 - fx)) + (raster[y0][x1][c] * fx)
        bot = (raster[y1][x0][c] * (1.0 - fx)) + (raster[y1][x1][c] * fx)
        out.append(int(round((top * (1.0 - fy)) + (bot * fy))))
    return (out[0], out[1], out[2], out[3])


def build_fire_atlas(cache: dict[str, RelocFile], offsets: dict[str, int],
                     repo_root: Path) -> Surface:
    """The thirty composited states, packed 5x6 into one 255x252 BG3 bitmap."""
    o2r = "MNTitleFireAnim"
    if o2r not in cache:
        cache[o2r] = RelocFile(o2r_path(repo_root, o2r))
    fileobj = cache[o2r]
    frames = []
    for i in range(FIRE_FRAMES):
        symbol = f"llMNTitleFireAnimFrame{i + 1}Sprite"
        if symbol not in offsets:
            raise ConvertError(f"{symbol} missing from the reloc headers")
        sprite, raster = decode_sprite_raster(fileobj, symbol, offsets[symbol],
                                              (255, 255, 255), alpha_ramp=True)
        if (sprite.width != FIRE_TEX) or (sprite.height != FIRE_TEX):
            raise ConvertError(
                f"{symbol}: {sprite.width}x{sprite.height}, expected "
                f"{FIRE_TEX}x{FIRE_TEX}")
        frames.append(raster)

    width = FIRE_COLS * FIRE_CELL_W
    height = FIRE_ROWS * FIRE_CELL_H
    texels = [0] * (width * height)
    # One atlas texel spans this many source pixels on each axis, across the
    # fire camera's own ACTIVE AREA (see FIRE_VIEW_*); the inverse of the
    # affine the hardware will run.
    step_x = FIRE_VIEW_W / FIRE_CELL_W
    step_y = FIRE_VIEW_H / FIRE_CELL_H
    for t in range(FIRE_FRAMES):
        col = t % FIRE_COLS
        row = t // FIRE_COLS
        layers = ((frames[(FIRE_PHASE + t) % FIRE_FRAMES], FIRE_LAYERS[0]),
                  (frames[t % FIRE_FRAMES], FIRE_LAYERS[1]))
        for ay in range(FIRE_CELL_H):
            fy = FIRE_VIEW_Y + ((ay + 0.5) * step_y)
            base = ((row * FIRE_CELL_H) + ay) * width + (col * FIRE_CELL_W)
            for ax in range(FIRE_CELL_W):
                fx = FIRE_VIEW_X + ((ax + 0.5) * step_x)
                # The fire camera's FILL is the starting colour, not black:
                # see FIRE_FILL.  Both layers then alpha-composite over it in
                # mnTitleFireProcDisplay's own draw order (base SObj, then
                # next), which is the order `layers` is built in.
                red, green, blue = FIRE_FILL
                for raster, (px, py, sx, sy) in layers:
                    r, g, b, a = _fire_sample(raster, (fx - px) / sx,
                                              (fy - py) / sy)
                    if a == 0:
                        continue
                    inv = 255 - a
                    red = ((r * a) + (red * inv)) // 255
                    green = ((g * a) + (green * inv)) // 255
                    blue = ((b * a) + (blue * inv)) // 255
                texels[base + ax] = rgba8_to_ds(red, green, blue, 255)
    return Surface("TITLE_FIRE_ATLAS", "TITLE_FIRE_ATLAS", width, height,
                   0, 0, True, texels)


# The digit block must stay contiguous and in ascending order: the runtime
# indexes it as NDS_MN_UI_KIT_IMAGE_DIGIT_0 + digit.  Asserted rather than
# assumed, because a reordered IMAGE_SOURCES would otherwise print 7 for 3.
DIGIT_TOKENS = [f"DIGIT_{d}" for d in range(10)]


def check_digit_block(images: list[Image]) -> None:
    tokens = [image.token for image in images]
    if not all(token in tokens for token in DIGIT_TOKENS):
        raise ConvertError("the digit images are missing from the pack")
    first = tokens.index("DIGIT_0")
    if tokens[first:first + 10] != DIGIT_TOKENS:
        raise ConvertError(
            "DIGIT_0..9 must be ten consecutive entries in ascending order; "
            f"got {tokens[first:first + 10]}")


# The player-kind labels must stay contiguous and in nFTPlayerKind order: the
# runtime indexes them as NDS_MN_UI_KIT_IMAGE_LABEL_HMN + pkind, exactly as
# mnPlayersVSMakePlayerKindSelect indexes its own offsets[] by pkind.
KIND_LABEL_TOKENS = ["LABEL_HMN", "LABEL_CP", "LABEL_NA"]


def check_kind_label_block(images: list[Image]) -> None:
    tokens = [image.token for image in images]
    if not all(token in tokens for token in KIND_LABEL_TOKENS):
        raise ConvertError("the player-kind labels are missing from the pack")
    first = tokens.index("LABEL_HMN")
    if tokens[first:first + 3] != KIND_LABEL_TOKENS:
        raise ConvertError(
            "LABEL_HMN/CP/NA must be three consecutive entries in "
            f"nFTPlayerKind order; got {tokens[first:first + 3]}")


# The four bright entry icons must stay contiguous and in mnModeSelectOption
# order: the main menu indexes them as NDS_MN_UI_KIT_IMAGE_MODE_ICON_1P +
# cursor, against kNdsUiKitModeEntrySite[cursor], so a reordered IMAGE_SOURCES
# would light the wrong entry -- and it would look deliberate, because every
# icon is a plausible thing to see lit.
MODE_ICON_TOKENS = ["MODE_ICON_1P", "MODE_ICON_VS", "MODE_ICON_OPTION",
                    "MODE_ICON_DATA"]


def check_mode_icon_block(images: list[Image]) -> None:
    tokens = [image.token for image in images]
    if not all(token in tokens for token in MODE_ICON_TOKENS):
        raise ConvertError("the main-menu entry icons are missing from the pack")
    first = tokens.index("MODE_ICON_1P")
    if tokens[first:first + 4] != MODE_ICON_TOKENS:
        raise ConvertError(
            "MODE_ICON_1P/VS/OPTION/DATA must be four consecutive entries in "
            f"mnModeSelectOption order; got {tokens[first:first + 4]}")


def title_anim_band(surfaces: list[Surface]) -> tuple[int, int]:
    """The rows the pop animation owns, read out of the bake's own placements.

    Below the border band and above the copyright band.  Those two are the only
    static art the animation's dirty rectangle could reach, and the reason it
    must not is (f2): both are anchored flush with the panel edges, and an
    erase that clipped either would undo that ruling one frame into the
    animation.  Taking the bound from `TITLE_SCREEN.sites` rather than writing
    8 and 157 is what keeps it true if the band artwork or the frame ratio
    move -- the numbers exist only in the bake.
    """
    title = next(s for s in surfaces if s.token == "TITLE_SCREEN")
    _bx, by, _bw, bh = title.sites["llMNTitleBorderUpperSprite"]
    _cx, cy, _cw, _ch = title.sites["llMNTitleCopyrightSprite"]
    top = by + bh
    bottom = cy
    if not (0 < top < bottom <= DS_SCREEN_H):
        raise ConvertError(
            f"title anim band ({top},{bottom}) is not a usable row range")
    return top, bottom


def check_title_anim_block(surfaces: list[Surface]) -> None:
    """Two oracles the pop animation's correctness rests on.

    1. TITLE_WORDMARK is TITLE_SCREEN, exactly, over its own rectangle from the
       band's top row down.  This is what makes the SETTLED frame the animation
       lands on bit-identical to the static title (f2) shipped -- the runtime
       blits this one surface at pose 51 and stops.
    2. Inside the animation's row band, TITLE_SCREEN carries NO art outside that
       rectangle.  The runtime erases its dirty rectangle to transparent every
       frame and only ever restores the wordmark rectangle, so a texel that
       failed this would be erased mid-animation and never come back.
    """
    title = next(s for s in surfaces if s.token == "TITLE_SCREEN")
    mark = next(s for s in surfaces if s.token == "TITLE_WORDMARK")
    top, bottom = title_anim_band(surfaces)

    mismatch = 0
    for y in range(mark.height):
        ty = mark.dst_y + y - title.dst_y
        if (mark.dst_y + y) < top:
            continue
        for x in range(mark.width):
            tx = mark.dst_x + x - title.dst_x
            if mark.texels[y * mark.width + x] != \
                    title.texels[ty * title.width + tx]:
                mismatch += 1
    if mismatch != 0:
        raise ConvertError(
            f"TITLE_WORDMARK differs from TITLE_SCREEN in {mismatch} texels; "
            "the settled animation frame would not be the static title")

    stray = 0
    for y in range(top, bottom):
        for x in range(title.width):
            if title.texels[y * title.width + x] == 0:
                continue
            if (mark.dst_x <= x < mark.dst_x + mark.width) and \
                    (mark.dst_y <= y < mark.dst_y + mark.height):
                continue
            stray += 1
    if stray != 0:
        raise ConvertError(
            f"{stray} TITLE_SCREEN texels sit inside the animation band "
            f"(rows {top}..{bottom}) but outside TITLE_WORDMARK; the "
            "animation's erase would destroy them permanently")

    # 3. PRESS START is the other thing on this screen's BG2, and it lands
    #    INSIDE the band -- (91,134)..(168,148) against rows 8..157 -- so the
    #    animation's erase reaches it on sixteen of the fifty-one poses.  The
    #    runtime's answer is the source's: the label is off the panel for the
    #    fifty-one animated tics and revealed at the snap (`mnTitleMakePressStart`
    #    leaves it hidden, mntitle.c:1261, and it is not shown until tic 280).
    #    Assert the containment that makes ONE erase enough: a label straddling
    #    the band's edge would leave the outside half on screen with the inside
    #    half erased, and no later frame would put either right.
    start = next(s for s in surfaces if s.token == "TITLE_PRESS_START")
    inside = ((start.dst_y >= top) and
              ((start.dst_y + start.height) <= bottom))
    outside = ((start.dst_y + start.height) <= top) or (start.dst_y >= bottom)
    if not (inside or outside):
        raise ConvertError(
            f"TITLE_PRESS_START rows {start.dst_y}.."
            f"{start.dst_y + start.height} straddle the animation band "
            f"({top}..{bottom}); it would be erased in part and restored in "
            "part on every animated frame")


def check_bonus_css_shared_states(surfaces: list[Surface]) -> None:
    """The Bonus Practice selects blit restore surfaces they did not bake.

    nds_menu_shell_onep.c draws the 1P select's READY band (ONEP_READY_ON/OFF,
    composited over ONEP_CSS_SCREEN) and the four save-lock cells
    (CSS_LOCKED_*, composited over CSS_SCREEN) on the bonus screen too.  That
    is exact only while BONUS_CSS_SCREEN equals the base each was composited
    over inside its own box -- the texels a blit overwrites.  Checked texel for
    texel, so an edit to any of the three bases that reaches a shared box fails
    the bake instead of shipping a seam.
    """
    by_token = {surface.token: surface for surface in surfaces}
    bonus = by_token["BONUS_CSS_SCREEN"]
    shared = [("ONEP_CSS_SCREEN", "ONEP_READY_ON"),
              ("ONEP_CSS_SCREEN", "ONEP_READY_OFF")]
    # A P4 build's CSS_SCREEN is the 30-cell grid; the locked-newcomer states
    # are still composited over the vanilla twelve (css_locked_surface), which
    # this same check proves equal to the bonus base in every vanilla build.
    if P4_CSS is None:
        shared += [("CSS_SCREEN", f"CSS_LOCKED_{token}")
                   for _fkind, _portrait, token in CSS_LOCKED_CELLS]

    def texel(surface: Surface, x: int, y: int) -> int:
        sx = x - surface.dst_x
        sy = y - surface.dst_y
        if not ((0 <= sx < surface.width) and (0 <= sy < surface.height)):
            raise ConvertError(
                f"{surface.token} does not cover ({x},{y}); the shared-state "
                "check needs full-screen bases")
        return surface.texels[sy * surface.width + sx]

    checks = [("BONUS_CSS_SCREEN", base_token, state_token)
              for base_token, state_token in shared]
    # P7 C2: a P4 build's bonus selects are the native screen's one-card mode
    # over BONUS_P4_CSS_SCREEN, blitting the 1P select's READY band and the
    # P4 grid's save-lock covers (ndsMenuShellCssShowReady,
    # ndsMenuShellCssLockedCellCovers).
    if P4_CSS is not None:
        checks += [("BONUS_P4_CSS_SCREEN", "ONEP_P4_CSS_SCREEN", token)
                   for token in ("ONEP_P4_READY_ON", "ONEP_P4_READY_OFF")]
        checks += [("BONUS_P4_CSS_SCREEN", "CSS_SCREEN", token)
                   for token in by_token
                   if token.startswith("CSS_LOCKED_CELL") and
                   token.endswith("_READY0")]

    for bonus_token, base_token, state_token in checks:
        bonus = by_token[bonus_token]
        base = by_token[base_token]
        state = by_token[state_token]
        mismatch = sum(
            1
            for y in range(state.dst_y, state.dst_y + state.height)
            for x in range(state.dst_x, state.dst_x + state.width)
            if texel(bonus, x, y) != texel(base, x, y))
        if mismatch != 0:
            raise ConvertError(
                f"{bonus_token} differs from {base_token} in {mismatch} "
                f"texels inside {state_token}'s box; the bonus select would "
                "restore that box with the other screen's art")


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    """Minimal RGB8 PNG so a human can look at the bake without a ROM."""
    import zlib

    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw += rgb[y * width * 3:(y + 1) * width * 3]

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(bytes(raw), 9)) +
           chunk(b"IEND", b""))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def ds_texel_to_rgb(texel: int, backdrop: tuple[int, int, int]) -> tuple[int, int, int]:
    if (texel & 0x8000) == 0:
        return backdrop
    r = (texel & 0x1F) << 3
    g = ((texel >> 5) & 0x1F) << 3
    b = ((texel >> 10) & 0x1F) << 3
    return (r, g, b)


def write_surface_previews(out_dir: Path, surfaces: list[Surface]) -> None:
    """One PNG per surface, plus the composed 256x192 title/menu screens.

    The composite is what actually catches a wrong position or a wrong draw
    order: a per-sprite PNG cannot show that the black cutout ended up ON TOP
    of the wordmark.  Composition here is the runtime's own rule -- in list
    order, skipping transparent texels, clipped to the DS screen.
    """
    backdrop = (255, 0, 255)
    for surface in surfaces:
        pixels = bytearray()
        for texel in surface.texels:
            pixels += bytes(ds_texel_to_rgb(texel, backdrop))
        write_png(out_dir / f"mn_ui_kit_{surface.token}.png", surface.width,
                  surface.height, bytes(pixels))

    by_token = {surface.token: surface for surface in surfaces}
    scenes = {
        # THE TITLE'S FIELD IS THE FIRE, from the first presented frame -- on
        # our branch `mnTitleMakeFire` calls `mnTitleShowFire` at construction
        # (mntitle.c:990), so there is no black-field phase to preview.  These
        # composites run the BG3 affine the hardware runs, so a wrong PA/PD or
        # a wrong cell origin shows up here rather than on the owner's screen.
        # Two cells, because one still picture cannot show an animation.
        "screen_title": ((0x00, 0x00, 0x00),
                         ["TITLE_SCREEN", "TITLE_PRESS_START"], 0),
        "screen_title_cell15": ((0x00, 0x00, 0x00),
                                ["TITLE_SCREEN", "TITLE_PRESS_START"], 15),
        # The menus' own decal blue, mnmodeselect.c:517 (0x083365).
        "screen_menu": ((0x08, 0x33, 0x65), ["MODE_SELECT"], None),
        # P2-1j.  The two screens whose art is now STATE-dependent, composed in
        # the runtime's own blit order at the state the screen opens in: the VS
        # menu with the cursor on VS START and the rule on TIME, and the
        # character select with slot 1 human, slot 2 CPU and slots 3-4 empty.
        # A per-surface PNG cannot show that a button plate lands on the wrong
        # row or that a panel card covers the portrait grid; this can.
        "screen_vs_mode": ((0x08, 0x33, 0x65),
                           ["VS_MODE", "VS_BTN_START_HI",
                            "VS_BTN_RULE_TIME_NOT", "VS_BTN_TIME_NOT",
                            "VS_BTN_OPTIONS_NOT"], None),
        "screen_vs_mode_rule": ((0x08, 0x33, 0x65),
                                ["VS_MODE", "VS_BTN_START_NOT",
                                 "VS_BTN_RULE_STOCK_HI", "VS_BTN_STOCK_NOT",
                                 "VS_BTN_OPTIONS_NOT"], None),
        "screen_css": ((0x08, 0x33, 0x65),
                       ["CSS_SCREEN", "CSS_PANEL_0_MAN", "CSS_PANEL_1_COM",
                        "CSS_PANEL_2_NA", "CSS_PANEL_3_NA"], None),
    }
    for name, (field, tokens, fire_cell) in scenes.items():
        if not all(token in by_token for token in tokens):
            continue
        frame = [[field] * 256 for _ in range(192)]
        if (fire_cell is not None) and ("TITLE_FIRE_ATLAS" in by_token):
            atlas = by_token["TITLE_FIRE_ATLAS"]
            org_x = (fire_cell % FIRE_COLS) * FIRE_CELL_W
            org_y = (fire_cell // FIRE_COLS) * FIRE_CELL_H
            for y in range(192):
                sy = org_y + ((y * FIRE_PD) >> 8)
                for x in range(256):
                    sx = org_x + ((x * FIRE_PA) >> 8)
                    frame[y][x] = ds_texel_to_rgb(
                        atlas.texels[sy * atlas.width + sx], field)
        for token in tokens:
            surface = by_token[token]
            for y in range(surface.height):
                dy = surface.dst_y + y
                if (dy < 0) or (dy >= 192):
                    continue
                for x in range(surface.width):
                    dx = surface.dst_x + x
                    if (dx < 0) or (dx >= 256):
                        continue
                    texel = surface.texels[y * surface.width + x]
                    if texel != 0:
                        frame[dy][dx] = ds_texel_to_rgb(texel, field)
        rgb = bytearray()
        for row in frame:
            for pixel in row:
                rgb += bytes(pixel)
        write_png(out_dir / f"mn_ui_kit_{name}.png", 256, 192, bytes(rgb))


def write_previews(out_dir: Path, glyphs: list[Glyph],
                   images: list[Image]) -> None:
    """A glyph strip and one image per sprite, on magenta so alpha is visible."""
    backdrop = (255, 0, 255)
    strip_w = sum(g.width + 1 for g in glyphs) + 1
    strip_h = GLYPH_CELL_H + 2
    rgb = bytearray(backdrop * (strip_w * strip_h))
    cursor = 1
    for glyph in glyphs:
        for y, row in enumerate(glyph.pixels):
            for x, value in enumerate(row):
                base = ((y + 1) * strip_w + cursor + x) * 3
                rgb[base:base + 3] = bytes((value, value, value))
        cursor += glyph.width + 1
    write_png(out_dir / "mn_ui_kit_font.png", strip_w, strip_h, bytes(rgb))

    for image in images:
        pixels = bytearray()
        for texel in image.texels:
            pixels += bytes(ds_texel_to_rgb(texel, backdrop))
        # By TOKEN, not by symbol: one sprite can be baked twice at different
        # scales (the CSS cursor set) and a symbol-named file would silently
        # overwrite the other bake instead of showing both.
        write_png(out_dir / f"mn_ui_kit_{image.token}.png", image.cell_w,
                  image.cell_h, bytes(pixels))


def preview_glyphs(glyphs: list[Glyph]) -> None:
    ramp = " .:-=+*#%@"
    for glyph in glyphs:
        print(f"-- {glyph.name} {glyph.width}x{glyph.height}")
        for row in glyph.pixels:
            print("   " + "".join(
                ramp[min(len(ramp) - 1, value * len(ramp) // 256)]
                for value in row))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", default=".", type=Path)
    parser.add_argument("--preview", action="store_true",
                        help="print the decoded glyphs and image metrics only")
    parser.add_argument("--preview-dir", type=Path, default=None,
                        help="also write PNGs of the bake into this directory")
    parser.add_argument("--list-images", action="store_true",
                        help="print every candidate sprite in an o2r file")
    parser.add_argument("--o2r-file", default="MNPlayersCommon")
    parser.add_argument("--check", action="store_true",
                        help="verify generated outputs are current without rewriting them")
    args = parser.parse_args(argv)

    repo_root = args.repo_root.resolve()
    if args.check:
        _prime_check_stage_flags(repo_root)
    _refresh_stage_dependent_sources()
    offsets = load_reloc_offsets(repo_root)
    offsets.update(P4_OFFSETS)

    if args.list_images:
        fileobj = RelocFile(o2r_path(repo_root, args.o2r_file))
        prefix = "ll" + args.o2r_file
        for name, offset in sorted(offsets.items(), key=lambda kv: kv[1]):
            if not name.startswith(prefix) or not name.endswith("Sprite"):
                continue
            try:
                sprite = fileobj.sprite(offset)
                bitmap = fileobj.bitmap(sprite.bitmap)
            except ConvertError as exc:
                print(f"{name:60s} SKIP {exc}")
                continue
            print(f"{name:60s} {sprite.width:3d}x{sprite.height:3d} "
                  f"fmt={sprite.bmfmt} siz={sprite.bmsiz} "
                  f"n={sprite.nbitmaps} bmh={sprite.bmheight} "
                  f"img_w={bitmap.width_img} tlut={sprite.n_tlut} "
                  f"attr={sprite.attr:#06x}")
        return 0

    glyphs = convert_font(repo_root, offsets)
    TEXT_GLYPHS.clear()
    for glyph in glyphs:
        if glyph.name.startswith("Letter"):
            TEXT_GLYPHS[glyph.name[len("Letter"):]] = glyph
    TEXT_GLYPHS["'"] = next(g for g in glyphs if g.name == "SymbolApostrophe")
    TEXT_GLYPHS["%"] = next(g for g in glyphs if g.name == "SymbolPercent")
    TEXT_GLYPHS["."] = next(g for g in glyphs if g.name == "SymbolPeriod")

    images: list[Image] = []
    cache: dict[str, RelocFile] = {}
    for entry in IMAGE_SOURCES + NET_IMAGE_SOURCES:
        o2r_name, symbol, token = entry[0], entry[1], entry[2]
        scale = entry[3] if len(entry) > 3 else None
        tint = entry[4] if len(entry) > 4 else None
        # P2-1N (3): optional SOURCE-space row crop (y0, h) so a sprite taller
        # than a 64-texel OBJ cell can ship as stacked cells (the slot doors
        # are 92 source rows). Cropping happens on the decoded raster before
        # the scale, so the split line is exact and shared.
        crop_rows = entry[5] if len(entry) > 5 else None
        env = entry[6] if len(entry) > 6 else None
        slice_cols = entry[7] if len(entry) > 7 else None
        if symbol not in offsets:
            raise ConvertError(f"{symbol} missing from include/reloc_data.h")
        if o2r_name not in cache:
            cache[o2r_name] = RelocFile(o2r_path(repo_root, o2r_name))
        images.append(convert_image(cache[o2r_name], symbol, token,
                                    offsets[symbol], scale, tint, crop_rows,
                                    env, slice_cols))
    # P3: the 2P-4P art converts the same way but ships in its own pack.
    net_images = images[len(IMAGE_SOURCES):]
    del images[len(IMAGE_SOURCES):]
    check_digit_block(images)
    check_kind_label_block(images)
    check_mode_icon_block(images)

    surfaces = [convert_surface(cache, offsets, repo_root, spec)
                for spec in SURFACE_SOURCES]
    # The fire atlas is not a SurfaceSpec because it is not one composite at
    # one screen position: it is thirty of them tiled into a 255x252 sheet the
    # BG3 affine reads a cell out of, so it has its own builder and its own
    # blit path.  It rides in the same payload because that is one NitroFS
    # open the title screen already pays for.
    surfaces.append(build_fire_atlas(cache, offsets, repo_root))
    # P2-5.  The item switch art converts AFTER the fire atlas so its ids land
    # strictly after every pre-existing one; see ITEM_SWITCH_SURFACE_SPECS.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in ITEM_SWITCH_SURFACE_SPECS)
    # P2-5.  The VS options art converts after the item switch for the same
    # reason; see VS_OPTIONS_SURFACE_SPECS.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in VS_OPTIONS_SURFACE_SPECS)
    # Native Options art converts after VS options for the same reason:
    # every new id lands strictly after every pre-existing one.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in OPTION_SURFACE_SPECS)
    # Native Backup Clear art converts last for the same reason.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in BACKUP_CLEAR_SURFACE_SPECS)
    # Native Character Data art is appended last so existing ids stay stable.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in CHARACTERS_SURFACE_SPECS)
    # Locked VS Options rows are newer than every family above; append them
    # here so no pre-existing surface id is renumbered.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in VS_OPTIONS_LOCKED_SURFACE_SPECS)
    # Native Data art is the newest family; appended last for the same reason.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in DATA_SURFACE_SPECS)
    # Pressed (white) tab states are newer still.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in PRESSED_SURFACE_SPECS)
    # The Bonus Practice selects' art is newer still, so it converts last.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in BONUS_CSS_SURFACE_SPECS)
    # The wireless VS START states are newer still.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in NET_START_SURFACE_SPECS)
    # Their captions are newer still.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in NET_HINT_SURFACE_SPECS)
    # The VS Record screen's art (P7 U9) is newer still.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in VSREC_SURFACE_SPECS)
    # The captions of a search that has to wait are newest of all.
    surfaces.extend(convert_surface(cache, offsets, repo_root, spec)
                    for spec in NET_WAIT_SURFACE_SPECS)
    check_title_anim_block(surfaces)
    check_bonus_css_shared_states(surfaces)

    pack, image_table = build_pack(glyphs, images)
    net_pack, net_table = build_pack([], net_images)
    surface_pack, surface_table = build_surface_pack(surfaces)

    if args.preview_dir is not None:
        write_previews(args.preview_dir.resolve(), glyphs, images)
        write_surface_previews(args.preview_dir.resolve(), surfaces)

    if args.preview:
        preview_glyphs(glyphs)
        for image, (name, offset, size) in zip(images, image_table):
            print(f"-- {name} src {image.src_w}x{image.src_h} "
                  f"cell {image.cell_w}x{image.cell_h} "
                  f"offset {offset} bytes {size}")
        for surface, (name, offset, size, hash32) in zip(surfaces,
                                                         surface_table):
            print(f"== {name} {surface.width}x{surface.height} at "
                  f"({surface.dst_x},{surface.dst_y}) "
                  f"{'opaque' if surface.opaque else 'keyed'} "
                  f"offset {offset} bytes {size} fnv32 0x{hash32:08x}")
        print(f"pack {len(pack)} bytes fnv32 0x{fnv1a32(pack):08x}")
        print(f"surfaces {len(surface_pack)} bytes")
        return 0

    if args.check:
        manifest = repo_root / "src" / "nds" / "generated" / "mn_ui_kit.generated.inc"
        binary = repo_root / "assets" / "menus" / "mn_ui_kit.bin"
        surfaces_binary = repo_root / "assets" / "menus" / "mn_surfaces.bin"
        net_binary = repo_root / "assets" / "menus" / "mn_ui_kit_net.bin"
        stale: list[Path] = []
        if (not net_binary.exists()) or net_binary.read_bytes() != net_pack:
            stale.append(net_binary)

        if (not binary.exists()) or binary.read_bytes() != pack:
            stale.append(binary)
        if (not surfaces_binary.exists()) or surfaces_binary.read_bytes() != surface_pack:
            stale.append(surfaces_binary)
        with tempfile.TemporaryDirectory(prefix="mn-ui-kit-check-") as temp:
            expected_manifest = Path(temp) / "mn_ui_kit.generated.inc"
            emit_manifest(expected_manifest, glyphs, images, image_table, pack,
                          surfaces, surface_table, surface_pack,
                          net_images, net_table, net_pack)
            if ((not manifest.exists()) or
                    manifest.read_text(encoding="utf-8") !=
                    expected_manifest.read_text(encoding="utf-8")):
                stale.append(manifest)

        if stale:
            for path in stale:
                print(f"STALE {path.relative_to(repo_root)}", file=sys.stderr)
            return 1
        print("mn_ui_kit: generated outputs are current")
        return 0

    write_bytes_if_changed(repo_root / "assets" / "menus" / "mn_ui_kit.bin",
                           pack)
    write_bytes_if_changed(repo_root / "assets" / "menus" / "mn_surfaces.bin",
                           surface_pack)
    write_bytes_if_changed(repo_root / "assets" / "menus" / "mn_ui_kit_net.bin",
                           net_pack)
    emit_manifest(repo_root / "src" / "nds" / "generated" /
                  "mn_ui_kit.generated.inc", glyphs, images, image_table, pack,
                  surfaces, surface_table, surface_pack,
                  net_images, net_table, net_pack)
    print(f"mn_ui_kit: {len(glyphs)} glyphs, {len(images)} images, "
          f"{len(pack)} bytes, fnv32 0x{fnv1a32(pack):08x}; "
          f"{len(surfaces)} surfaces, {len(surface_pack)} bytes")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except ConvertError as exc:
        print(f"generate_mn_ui_kit: {exc}", file=sys.stderr)
        sys.exit(1)
