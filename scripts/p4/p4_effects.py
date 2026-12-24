#!/usr/bin/env python3
"""Remix's own effects that the contents ask for: particle scripts and images.

Remix makes a new effect (GFX.asm add_gfx, ids 0x5C on) of one of the source's:
the source's maker runs, and the first particle script it starts is a new one.
The contents reach four, by their motion scripts and by damage type 7
(Damage.asm create_shadow_gfx_ and the SHADOW colour scripts):

    0x65  Purple Explosion   Ganondorf's Wizard's Foot
    0x6C  Dark Cross         the hit itself
    0x6D  Dark Flame         what burns on the fighter it hit
    0x70  White Smoke        two of Sheik's moves

The scripts are read from the Remix image through its own tables and go behind
the common bank's (src/import/battleship_lbparticle.c), as Remix has them. Each
keeps one pair of colours all its life, (prim - env) * texel + env
(lb/lbparticle.c:2059): that is worked out here into the image's palette, and
the commands that set the pair are left out.

The images the common bank has not go into a file of their own, for a match
with a content that asks for them (src/nds/nds_renderer_p4_effects.c):
  the explosion  9 of 32x32, IA8       A5I3, 128x64 and 32x32
  the cross      9 of 32x32, RGBA8888  16 colours, 128x128 with
  the flame      6 of 32x32, RGBA5551  the flame's, each a palette
17,408 bytes of texture memory.

    p4_effects.py --staging <remix staging> --export-root <export root>
        --contents "falco wolf ..." --out <directory>
writes nds_p4_effects.generated.h and nds_p4_effects.bin.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import generate_nds_particle_banks as B  # noqa: E402
import p4_contents  # noqa: E402
import remix_rom as R  # noqa: E402

FIRST_EFFECT = 0x5C             # Remix's first own effect id
FIRST_SCRIPT = 0x77             # and particle script id
FIRST_TEXTURE = 0x2F            # and texture id
SHADOW = 7                      # its damage type

# Effect id -> the source's effect whose maker makes it (GFX.asm's add_gfx
# rows). The cross's has no user: a hit starts its script in the fire's maker.
EFFECTS = {
    0x65: ("nEFKindSparkleWhite", 0x1C),
    0x6C: ("nEFKindDustDashSmall", 0x13),
    0x6D: ("nEFKindFlameLR", 0x06),
    0x70: ("nEFKindDustExpandSmall", 0x12),
}
SHADOW_HIT = 0x6C
SHADOW_EFFECTS = (SHADOW_HIT, 0x6D)     # what a hit of that type makes
SOURCE_JUMP_TABLE = 0xAB764     # the source's effects by id, in the ROM

HEADER_BYTES = 0x30             # LBScript before its commands
ENVCOLOR = 0xAD                 # draw between env and prim
FMT_RGBA, FMT_IA = 0, 3
CELL = 32
COLUMNS = 4                     # of cells on a sheet

A5I3, PAL16 = B.DS_A5I3, B.DS_PAL16
FORMAT_NAMES = {A5I3: "GL_RGB8_A5", PAL16: "GL_RGB16"}


class EffectError(RuntimeError):
    pass


class Remix:
    """The image's own effect tables."""

    def __init__(self, staging: Path):
        self.rom = R.Rom(staging / "ssb64asm.z64")
        self.names, _ = R.load_symbols(staging / "logfile.log")

    def words(self, address: int, count: int) -> tuple[int, ...]:
        return struct.unpack(f">{count}I", self.rom.read_ram(address, count * 4))

    def table(self, name: str, slot: int) -> int:
        address = self.names.get(f"GFX.{name}")
        if address is None:
            raise EffectError(f"no GFX.{name} in the bass log")
        return self.words(address + slot * 4, 1)[0]

    def script(self, effect: int) -> bytes:
        """The particle script of a Remix effect: its header and commands."""
        base = EFFECTS[effect][1]
        if self.table("extended_gfx_command_jump_table",
                      effect - FIRST_EFFECT) != struct.unpack_from(
                          ">I", self.rom.data, SOURCE_JUMP_TABLE + base * 4)[0]:
            raise EffectError(f"effect {effect:#x} is not made as {base:#x}")
        script_id = self.table("gfx_id_to_gfx_instructions_id_map",
                               effect - FIRST_EFFECT)
        address = self.table("extended_gfx_instructions_map",
                             script_id - FIRST_SCRIPT)
        data = self.rom.read_ram(address, 0x200)
        commands = decode(data, effect)
        return data[:HEADER_BYTES + sum(len(raw) for _, raw in commands)]

    def texture(self, texture: int) -> list[list[tuple[int, int, int, int]]]:
        """The images of a Remix texture block, as RGBA8888."""
        address = self.table("extended_gfx_texture_block_map",
                             texture - FIRST_TEXTURE)
        count, fmt, size, width, height, _ = self.words(address, 6)
        if (width, height) != (CELL, CELL):
            raise EffectError(f"texture {texture:#x} is {width}x{height}")
        return [read_image(self.rom.read_ram(
                    image, (width * height * (4 << size)) // 8), fmt, size)
                for image in self.words(address + 24, count)]


def read_image(data: bytes, fmt: int, size: int):
    def ia8(at):
        return ((data[at] >> 4) * 17,) * 3 + ((data[at] & 15) * 17,)

    def rgba16(at):
        value = (data[at * 2] << 8) | data[at * 2 + 1]
        return tuple(B.expand_5bit((value >> shift) & 31)
                     for shift in (11, 6, 1)) + (255 * (value & 1),)

    def rgba32(at):
        return tuple(data[at * 4:at * 4 + 4])

    reader = {(FMT_IA, 1): ia8, (FMT_RGBA, 2): rgba16,
              (FMT_RGBA, 3): rgba32}.get((fmt, size))
    if reader is None:
        raise EffectError(f"no reader for format {fmt} of size {size}")
    return [reader(at) for at in range(CELL * CELL)]


def decode(data: bytes, effect: int) -> list[tuple[int, bytes]]:
    return B.decode_bytecode(data[HEADER_BYTES:], effect)


def constant_colours(commands, effect: int):
    """(prim RGB, env RGB or None, the commands without the two). Both are set
    at once and before the first image, or no palette could hold them."""
    prim, env = [255, 255, 255], [0, 0, 0]
    blends = waited = False
    kept = []
    for opcode, raw in commands:
        if opcode < 0x80:
            waited = waited or (raw[0] & 0x1F) != 0 or len(raw) > 1
        if opcode == ENVCOLOR:
            blends = True
        elif opcode in (B.OPCODE_PRIM_BLEND, B.OPCODE_ENV_BLEND):
            mask, to, values = raw[0] & 15, prim, raw[2:]
            if opcode == B.OPCODE_ENV_BLEND:
                to = env
            elif mask == 8:         # the fade of the whole particle
                kept.append((opcode, raw))
                continue
            if waited or raw[1] != 0:
                raise EffectError(f"effect {effect:#x} changes its colours")
            for channel in range(3):
                if mask & (1 << channel):
                    to[channel], values = values[0], values[1:]
            if values and (opcode == B.OPCODE_PRIM_BLEND or values[0] != 0):
                raise EffectError(f"effect {effect:#x} blends its alpha")
        else:
            kept.append((opcode, raw))
    return tuple(prim), tuple(env) if blends else (0, 0, 0), kept


def coloured(images, prim, env):
    """What the source's combiner makes of each texel."""
    return [[tuple(env[c] + ((prim[c] - env[c]) * texel[c] + 127) // 255
                   for c in range(3)) + (texel[3],) for texel in image]
            for image in images]


def palette_for(images, fmt: int):
    seen = {}
    for image in images:
        for texel in image:
            if texel[3]:
                key = tuple(B.quantise_channel_5bit(c) for c in texel[:3])
                seen[key] = seen.get(key, 0) + 1
    limit = B.DS_FORMAT_CAPS[fmt][0]
    if len(seen) <= limit:
        return sorted(seen)
    return B.build_palette(B.Counter(seen), limit)


def sheet(cells, fmt: int, columns: int, rows: int) -> bytes:
    """Cells of (image, palette) as one texture."""
    bits = B.DS_FORMAT_BITS[fmt]
    pitch = columns * CELL * bits // 8
    out = bytearray(pitch * rows * CELL)
    for at, (image, palette) in enumerate(cells):
        data = B.encode_frame(image, fmt, palette, CELL)
        line = CELL * bits // 8
        for y in range(CELL):
            to = ((at // columns) * CELL + y) * pitch + (at % columns) * line
            out[to:to + line] = data[y * line:(y + 1) * line]
    return bytes(out)


def palette_words(palette, fmt: int) -> bytes:
    """A palette as the hardware has it; colour 0 of 16 is the hole."""
    entries = ([0] if fmt == PAL16 else []) + [B.to_bgr555(c) for c in palette]
    size = 16 if fmt == PAL16 else 8
    return struct.pack(f"<{size}H", *entries, *([0] * (size - len(entries))))


def used(export_root: Path, contents: list[str]) -> dict[str, set[int]]:
    """Which of Remix's own effects each content asks for."""
    out = {}
    for name in contents:
        events = json.loads(
            (export_root / name / "events.json").read_text(encoding="utf-8"))
        ids = set()
        for block in events["blocks"].values():
            for command in block["commands"]:
                word = command["words"][0]
                if command["op"] in ("Effect", "EffectItemHold"):
                    if ((word >> 10) & 0x1FF) >= FIRST_EFFECT:
                        ids.add((word >> 10) & 0x1FF)
                elif command["op"] in ("MakeAttackColl", "MakeAttackCollScaled"):
                    if (word & 15) == SHADOW:
                        ids.update(SHADOW_EFFECTS)
        unknown = ids - set(EFFECTS)
        if unknown:
            raise EffectError(f"{name} asks for Remix's effect "
                              + ", ".join(f"{i:#x}" for i in sorted(unknown)))
        out[name] = ids
    return out


def build(staging: Path, export_root: Path, contents: list[str]):
    remix = Remix(staging)
    asked = used(export_root, contents)
    scripts, offsets, looks = b"", [], {}
    for effect in EFFECTS:
        raw = remix.script(effect)
        commands = decode(raw, effect)
        kind, texture = struct.unpack_from(">HH", raw)
        if texture >= FIRST_TEXTURE:
            prim, env, commands = constant_colours(commands, effect)
            looks[effect] = coloured(remix.texture(texture), prim, env)
            # Ours count on from the common bank's 47.
            texture = FIRST_TEXTURE + len(looks) - 1
        offsets.append(len(scripts))
        body = b"".join(part for _, part in commands)
        scripts += struct.pack(">HH", kind, texture) + raw[4:HEADER_BYTES] + body
        scripts += b"\0" * (-len(scripts) % 4)

    explosion, cross, flame = looks[0x65], looks[0x6C], looks[0x6D]
    if (len(explosion), len(cross), len(flame)) != (9, 9, 6):
        raise EffectError("the images are not 9, 9 and 6")
    glow = palette_for(explosion, A5I3)
    dark = [palette_for(images, PAL16) for images in (cross, flame)]
    texels = (
        (A5I3, 4, 2, [(image, glow) for image in explosion[:8]]),
        (A5I3, 1, 1, [(explosion[8], glow)]),
        (PAL16, 4, 4, [(image, dark[0]) for image in cross]
         + [(image, dark[1]) for image in flame]),
    )
    data, sheets, places = b"", [], []
    for fmt, columns, rows, cells in texels:
        packed = sheet(cells, fmt, columns, rows)
        places.append((len(data), len(packed), columns * CELL, rows * CELL, fmt))
        data += packed
    # (sheet, its texels' place, its palette); the flame's borrows the cross's.
    for place, palette in ((0, glow), (1, glow), (2, dark[0]), (3, dark[1])):
        if place < 3:
            at, size, width, height, fmt = places[place]
        else:
            at, size, width, height, fmt = 0, 0, *places[2][2:]
        words = palette_words(palette, fmt)
        sheets.append((at, size, width, height, fmt, len(data), len(words) // 2))
        data += words

    frames = [(0, f, 0 if f < 8 else 1, f if f < 8 else 0) for f in range(9)]
    frames += [(1, f, 2, f) for f in range(9)]
    frames += [(2, f, 3, 9 + f) for f in range(6)]
    registry = {row["name"]: row["id"] for row in p4_contents.load_registry()}
    holders = sorted(registry[name] for name, ids in asked.items()
                     if ids & set(looks))
    return {"scripts": scripts, "offsets": offsets, "looks": looks,
            "data": data, "sheets": sheets, "frames": frames,
            "holders": holders}


def header(pack) -> str:
    def rows(data: bytes) -> list[str]:
        return ["    " + " ".join(f"0x{b:02x}u," for b in data[i:i + 12]) + " \\"
                for i in range(0, len(data), 12)]

    out = [
        "/* Generated by scripts/p4/p4_effects.py: Remix's own effects that the",
        " * contents ask for. battleship_lbparticle.c has the scripts and the",
        " * images' places, nds_renderer_p4_effects.c the images. */",
        "#ifndef NDS_P4_EFFECTS_GENERATED_H",
        "#define NDS_P4_EFFECTS_GENERATED_H",
        "",
        "/* X(Remix's effect, the source's whose maker makes it), by script */",
        "#define NDS_P4_EFFECT_ROWS(X) \\",
        *[f"    X(0x{effect:02X}, {base}) \\" for effect, (base, _) in EFFECTS.items()],
        "",
        f"#define NDS_P4_EFFECT_SCRIPTS {len(pack['offsets'])}u",
        "/* The one of a hit of damage type 7. */",
        f"#define NDS_P4_EFFECT_SCRIPT_SHADOW {list(EFFECTS).index(SHADOW_HIT)}u",
        f"#define NDS_P4_EFFECT_SCRIPT_BYTES {len(pack['scripts'])}u",
        "#define NDS_P4_EFFECT_SCRIPT_OFFSETS { "
        + ", ".join(f"{at}u" for at in pack["offsets"]) + " }",
        "/* Big-endian, as the bank's. */",
        "#define NDS_P4_EFFECT_SCRIPT_DATA { \\",
        *rows(pack["scripts"]),
        "}",
        "",
        f"#define NDS_P4_EFFECT_TEXTURE {FIRST_TEXTURE}u",
        f"#define NDS_P4_EFFECT_TEXTURES {len(pack['looks'])}u",
        "/* The first row of each, and the end. */",
        "#define NDS_P4_EFFECT_TEXTURE_ROWS { "
        + ", ".join(f"{sum(1 for row in pack['frames'] if row[0] < t)}u"
                    for t in range(len(pack["looks"]) + 1)) + " }",
        "/* X(texture, image, sheet, x, y), each of 32x32 */",
        "#define NDS_P4_EFFECT_FRAMES(X) \\",
        *[f"    X({t}u, {f}u, {s}u, {cell % COLUMNS * CELL}u, "
          f"{cell // COLUMNS * CELL}u) \\" for t, f, s, cell in pack["frames"]],
        "",
        f"#define NDS_P4_EFFECT_SHEETS {len(pack['sheets'])}u",
        "/* X(texels, their bytes, width, height, format, palette, colours); one",
        " * without bytes has the texels of the one before it */",
        "#define NDS_P4_EFFECT_SHEET_ROWS(X) \\",
        *[f"    X({at}u, {size}u, {w}, {h}, {FORMAT_NAMES[fmt]}, {pal}u, {n}u) \\"
          for at, size, w, h, fmt, pal, n in pack["sheets"]],
        "",
        "/* The contents that ask for them. */",
        "#define NDS_P4_EFFECT_CONTENTS { "
        + (", ".join(f"{i}u" for i in pack["holders"]) or "0xffu") + " }",
        "",
        "#endif",
    ]
    return "\n".join(out) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--staging", type=Path, required=True)
    parser.add_argument("--export-root", type=Path, required=True)
    parser.add_argument("--contents", required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    pack = build(args.staging, args.export_root, args.contents.split())
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "nds_p4_effects.bin").write_bytes(pack["data"])
    (args.out / "nds_p4_effects.generated.h").write_text(
        header(pack), encoding="utf-8", newline="\n")
    print(f"p4 effects: {len(pack['offsets'])} scripts, "
          f"{len(pack['scripts'])} bytes; images {len(pack['data'])} bytes for "
          f"contents {pack['holders']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
