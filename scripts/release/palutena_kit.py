#!/usr/bin/env python3
"""Version B: the Super Smash Bros. for Nintendo 3DS half of Palutena's kit,
made from the user's decrypted cartridge image (docs/RELEASE/RELEASE_STATUS.md
step P1).

    palutena_kit.py --3ds IMAGE [--out KIT_ROOT] [--check-against KIT_ROOT]

Writes, under KIT_ROOT/"Super Smash Bros 3DS" (default
builds/release-inputs/kit; the P6 tools read it through $S64_KIT_ROOT), the
files the P6 tools were written against, in the layout of the kit they
were made with:

  Palutena/palutena_low_n_c00.dae, palutena_high_n_c00.dae and their PNGs
  Palutena/Alternates/c01..c07, h01..h07: each costume's textures
  Palutena/gate/gate.dae + PNGs, Palutena/godwing/godwing.dae + PNGs
  stock/palutena_c00..c07.png: her small stock icons (16x16, upright; the
    sprite sheet the owner used is their 14x14 inside, darkened to 15/17)

--check-against compares each written file with a kit folder: a DAE by the
values scripts/p6/dae_reader.py reads from it, a PNG by its texels.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(REPO / "scripts" / "p6"))

import smash3ds  # noqa: E402
import smash3ds_model as SM  # noqa: E402

GAME = "model/fighter/palutena"
# (game folder, kit DAE name or None, kit folder): textures go beside the DAE.
MODELS = [
    (f"{GAME}/body/c00", "palutena_low_n_c00.dae", "Palutena"),
    (f"{GAME}/body/h00", "palutena_high_n_c00.dae", "Palutena"),
    (f"{GAME}/gate/c00", "gate.dae", "Palutena/gate"),
    (f"{GAME}/godwing/c00", "godwing.dae", "Palutena/godwing"),
]
# Costume textures: what differs from costume 0 (the kit's Alternates).
COSTUME_TEXTURES = {"c": ["palutena_alpha_low", "palutena_alpha_spc_low", "palutena_body_low",
                          "palutena_body_spc_low"],
                    "h": ["palutena_alpha", "palutena_alpha_spc", "palutena_body", "palutena_body_spc"]}
STOCK = "ui/replace/chr/stock_00/stock_00_Palutena_{:02d}.tex"


class KitError(SystemExit):
    pass


def save_png(path: Path, rgba: np.ndarray) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(rgba, "RGBA").save(path)


def decode_tex(data: bytes) -> np.ndarray:
    """A .tex UI texture, upright: a 128-byte header (u32 width, u32 height,
    u32 format in the low byte, then the name) and the texels."""
    import struct

    import ctr_texture
    width, height, fmt = struct.unpack_from("<3I", data, 0)
    return ctr_texture.decode(data[128:], width, height, fmt & 0xFF, top_down=True)


def build(image: Path, out: Path) -> list[Path]:
    game = smash3ds.Smash3DS(image)
    kit = out / "Super Smash Bros 3DS"
    written = []
    for folder, dae_name, kit_folder in MODELS:
        bch = SM.read_bch(game.read(f"{folder}/normal.bch"))
        mbn = SM.read_mbn(game.read(f"{folder}/normal.mbn"))
        dest = kit / kit_folder
        dest.mkdir(parents=True, exist_ok=True)
        SM.write_dae(dest / dae_name, bch, mbn)
        written.append(dest / dae_name)
        for t in bch.textures:
            save_png(dest / f"{t.name}.png", t.rgba())
            written.append(dest / f"{t.name}.png")
    for kind in ("c", "h"):
        for k in range(1, 8):
            bch = SM.read_bch(game.read(f"{GAME}/body/{kind}{k:02d}/normal.bch"))
            by_name = {t.name: t for t in bch.textures}
            for name in COSTUME_TEXTURES[kind]:
                if name not in by_name:
                    raise KitError(f"costume {kind}{k:02d}: no texture {name}")
                path = kit / "Palutena" / "Alternates" / f"{kind}{k:02d}" / f"{name}.png"
                save_png(path, by_name[name].rgba())
                written.append(path)
    for k in range(8):
        icon = decode_tex(game.read(STOCK.format(k + 1)))
        path = kit / "stock" / f"palutena_c{k:02d}.png"
        save_png(path, icon)
        written.append(path)
    return written


def compare(paths: list[Path], out: Path, other: Path) -> int:
    import dae_reader as D
    bad = 0
    for path in paths:
        rel = path.relative_to(out)
        ref = other / rel
        if not ref.exists():
            print(f"  not in the reference kit: {rel.as_posix()}")
            continue
        if path.suffix == ".png":
            a = np.asarray(Image.open(path).convert("RGBA"))
            b = np.asarray(Image.open(ref).convert("RGBA"))
            same = a.shape == b.shape and np.array_equal(a, b)
        else:
            a, b = D.read(path), D.read(ref)
            same = ([(j.name, j.parent, j.local) for j in a.joints] == [(j.name, j.parent, j.local) for j in b.joints]
                    and [(m.name, m.material, m.image, m.triangles) for m in a.meshes]
                    == [(m.name, m.material, m.image, m.triangles) for m in b.meshes]
                    and all(ma.pool.same_as(mb.pool) for ma, mb in zip(a.meshes, b.meshes))
                    and all(sorted(ma.weights[v]) == sorted(mb.weights[v])
                            for ma, mb in zip(a.meshes, b.meshes) for v in mb.used_vertices())
                    and a._inverse_bind == b._inverse_bind)
        if not same:
            bad += 1
            print(f"  differs: {rel.as_posix()}")
    print(f"checked {len(paths)} files against {other}: {len(paths) - bad} same, {bad} different")
    return bad


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--3ds", dest="image", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=REPO / "builds" / "release-inputs" / "kit")
    ap.add_argument("--check-against", type=Path)
    args = ap.parse_args()
    written = build(args.image, args.out)
    print(f"kit: {len(written)} files -> {args.out}")
    if args.check_against:
        return 1 if compare(written, args.out, args.check_against) else 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
