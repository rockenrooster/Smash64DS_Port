#!/usr/bin/env python3
"""Version B: the Ultimate half of Palutena's kit from the user's data.arc
(docs/RELEASE/RELEASE_STATUS.md, P2).

    ultimate_kit.py skeleton --arc DATA.ARC [--out KIT_ROOT]       joints-only palutena.dae, godwing.dae
    ultimate_kit.py effects --arc DATA.ARC [--out KIT_ROOT]        her light's three effect textures
    ultimate_kit.py record --rip-dir DIR --arc DATA.ARC            (owner, once) the recipes from the rips

Her 134 clips and her smash wings' motions were converted (scripts/p6/
ultimate.py) on a downloaded DAE of her Ultimate model, a 2019 3ds Max
export (OpenCOLLADA): the game's skeleton with Max's float noise, seven
printed digits, and a few small rotations Max dropped (Head, the
shoulders: 0.035 degrees). On the game's own skeleton (model.nusktb, in the
user's data.arc) every clip would differ. So the joints are written as the
rip had them: each number the game's value plus a recorded difference
(art/p6/palutena/ultimate_skeleton.json: rip noise, no game value; P6 plan
D10), its text the rip's, which ultimate.load_skeleton reads to the same
matrices. The axis-angle the differences are taken from is computed in
decimal (no platform math library), so every machine gets the same text.
"""
from __future__ import annotations

import argparse
import json
import sys
import xml.etree.ElementTree as ET
from decimal import Decimal, getcontext
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
RECIPE = REPO / "art" / "p6" / "palutena" / "ultimate_skeleton.json"
EFFECT = "effect/fighter/palutena/ef_palutena.eff"
# The textures p6_light.py reads (Ultimate's backlight and flash), decoded
# from the .eff's BNTX bank (bntx.py: BC5 and BC7 here, texel for texel the
# rip's PNGs) into the kit folder where the rip had them.
EFFECT_TEXTURES = ("ef_palutena_flash01", "ef_palutena_backlight00", "ef_palutena_backlight01")
SKELETONS = {"palutena": "fighter/palutena/model/body/c00/model.nusktb",
             "godwing": "fighter/palutena/model/godwing/c00/model.nusktb"}
NS = "{http://www.collada.org/2005/11/COLLADASchema}"
getcontext().prec = 50
PI = Decimal("3.14159265358979323846264338327950288419716939937510")


class KitError(SystemExit):
    pass


# -- decimal arithmetic (the same on every machine) -----------------------------------
def _atan(z: Decimal) -> Decimal:
    """atan for |z| <= 1: halve the argument until small, then the series."""
    k = 0
    while abs(z) > Decimal("0.05"):
        z = z / (1 + (1 + z * z).sqrt())
        k += 1
    term, total, n = z, Decimal(0), 0
    z2 = z * z
    while True:
        add = term / (2 * n + 1)
        if abs(add) < Decimal("1e-45"):
            break
        total += add if n % 2 == 0 else -add
        term *= z2
        n += 1
    return total * (2 ** k)


def datan2(y: Decimal, x: Decimal) -> Decimal:
    if x == 0 and y == 0:
        return Decimal(0)
    if abs(y) <= abs(x):
        a = _atan(y / x)
        if x < 0:
            a += PI if y >= 0 else -PI
        return a
    a = PI / 2 - _atan(x / y)
    return a if y > 0 else a - PI


def quaternion(m) -> tuple:
    """(x, y, z, w) of a 3x3 rotation (rows), in Decimal."""
    r = [[Decimal(repr(float(m[i][j]))) for j in range(3)] for i in range(3)]
    t = r[0][0] + r[1][1] + r[2][2]
    if t > 0:
        s = (t + 1).sqrt() * 2
        return ((r[2][1] - r[1][2]) / s, (r[0][2] - r[2][0]) / s, (r[1][0] - r[0][1]) / s, s / 4)
    if r[0][0] > r[1][1] and r[0][0] > r[2][2]:
        s = (1 + r[0][0] - r[1][1] - r[2][2]).sqrt() * 2
        return (s / 4, (r[0][1] + r[1][0]) / s, (r[0][2] + r[2][0]) / s, (r[2][1] - r[1][2]) / s)
    if r[1][1] > r[2][2]:
        s = (1 + r[1][1] - r[0][0] - r[2][2]).sqrt() * 2
        return ((r[0][1] + r[1][0]) / s, s / 4, (r[1][2] + r[2][1]) / s, (r[0][2] - r[2][0]) / s)
    s = (1 + r[2][2] - r[0][0] - r[1][1]).sqrt() * 2
    return ((r[0][2] + r[2][0]) / s, (r[1][2] + r[2][1]) / s, s / 4, (r[1][0] - r[0][1]) / s)


def axis_angle(m, variant: int) -> list:
    """The rotation as (axis x, y, z, angle in degrees), one of four
    conventions (the quaternion's sign; the angle's sign): the rip's is
    the variant its recorded differences are taken from."""
    x, y, z, w = quaternion(m)
    if variant & 1:
        x, y, z, w = -x, -y, -z, -w
    s = (x * x + y * y + z * z).sqrt()
    ang = 2 * datan2(s, w) * 180 / PI
    ax = (x / s, y / s, z / s) if s > 0 else (Decimal(0), Decimal(0), Decimal(1))
    if variant & 2:
        return [ax[0], ax[1], ax[2], ang]
    return [-ax[0], -ax[1], -ax[2], -ang]


def _rot_rows(transform) -> list:
    """The bone's local rotation (rows), its columns normalized."""
    import math
    cols = [[float(transform[r][c]) for r in range(3)] for c in range(3)]
    norms = [math.sqrt(sum(v * v for v in col)) for col in cols]
    return [[cols[c][r] / norms[c] for c in range(3)] for r in range(3)]


def bones(nusktb: bytes) -> dict:
    import os
    import tempfile
    import ssbh_data_py
    with tempfile.TemporaryDirectory() as td:
        p = os.path.join(td, "model.nusktb")
        Path(p).write_bytes(nusktb)
        sk = ssbh_data_py.skel_data.read_skel(p)
    out = {}
    for b in sk.bones:
        t = [list(row) for row in b.transform]          # rows: the file's row-major (translation in row 3)
        m = [[t[c][r] for c in range(4)] for r in range(4)]   # transposed: columns are axes
        out[b.name] = {"t": [m[0][3], m[1][3], m[2][3]], "r": _rot_rows(m)}
    return out


def _dec(v: float) -> Decimal:
    return Decimal(repr(float(v)))


# -- the owner's side: record the rips as differences ----------------------------------
def record(rip: Path, game: dict) -> dict:
    root = ET.parse(rip).getroot()
    joints = []

    def walk(node, parent):
        name = parent
        if node.get("type") == "JOINT":
            name = node.get("name") or node.get("id")
            b = game.get(name)
            if b is None:
                raise KitError(f"{rip.name}: joint {name} is not in the game's skeleton")
            els = []
            for el in node:
                tag = el.tag.split("}")[1]
                if tag not in ("translate", "rotate", "scale", "matrix"):
                    continue
                vals = [Decimal(v) for v in (el.text or "").split()]
                if tag == "translate":
                    els.append(["translate", [str(v - _dec(g)) for v, g in zip(vals, b["t"])]])
                elif tag == "rotate":
                    best = None
                    for variant in range(4):
                        base = axis_angle(b["r"], variant)
                        based = [_dec(float(x)) for x in base]
                        worst = max(abs(v - g) for v, g in zip(vals, based))
                        if best is None or worst < best[0]:
                            best = (worst, variant, based)
                    els.append(["rotate", best[1], [str(v - g) for v, g in zip(vals, best[2])]])
                else:
                    raise KitError(f"{rip.name}: joint {name} has a <{tag}>; only translate and rotate are recorded")
            joints.append({"name": name, "parent": parent, "elements": els})
        for ch in node.findall(NS + "node"):
            walk(ch, name if node.get("type") == "JOINT" else parent)
    for vs in root.iter(NS + "visual_scene"):
        for n in vs.findall(NS + "node"):
            walk(n, None)
    return {"joints": joints}


# -- the release: the rip's joints from the game's skeleton ----------------------------
def _num(d: Decimal) -> str:
    s = format(d.normalize(), "f") if d == d.to_integral_value() or abs(d) >= Decimal("1e-4") else format(d.normalize(), "E")
    return "0" if s in ("-0", "0E+0") else s


def write_dae(recipe: dict, game: dict, out: Path) -> None:
    kids: dict = {}
    for j in recipe["joints"]:
        kids.setdefault(j["parent"], []).append(j)
    lines = ['<?xml version="1.0" encoding="utf-8"?>',
             '<COLLADA xmlns="http://www.collada.org/2005/11/COLLADASchema" version="1.4.1">',
             '  <library_visual_scenes><visual_scene id="scene">']

    def emit(j, depth):
        b = game[j["name"]]
        pad = "  " * depth
        lines.append(f'{pad}<node id="node-{j["name"]}" name="{j["name"]}" type="JOINT">')
        for el in j["elements"]:
            if el[0] == "translate":
                vals = [_dec(g) + Decimal(d) for g, d in zip(b["t"], el[1])]
            else:
                base = [_dec(float(x)) for x in axis_angle(b["r"], el[1])]
                vals = [g + Decimal(d) for g, d in zip(base, el[2])]
            lines.append(f'{pad}  <{el[0]}>{" ".join(_num(v) for v in vals)}</{el[0]}>')
        for ch in kids.get(j["name"], []):
            emit(ch, depth + 1)
        lines.append(f'{pad}</node>')
    for j in kids.get(None, []):
        emit(j, 3)
    lines += ['  </visual_scene></library_visual_scenes>', '</COLLADA>']
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("what", choices=("skeleton", "effects", "record"))
    ap.add_argument("--arc", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=REPO / "builds" / "release-inputs" / "kit")
    ap.add_argument("--rip-dir", type=Path, help="record: the rip's Fighters/Palutena folder")
    args = ap.parse_args()
    sys.path.insert(0, str(HERE))
    import ult_arc
    arc = ult_arc.Arc(args.arc)
    if args.what == "effects":
        import bntx
        from PIL import Image
        bank = bntx.read_bank(arc.read(EFFECT))
        fx = args.out / "Super Smash Bros Ultimate" / "Fighters" / "Palutenas Effects"
        fx.mkdir(parents=True, exist_ok=True)
        for name in EFFECT_TEXTURES:
            Image.fromarray(bntx.decode(bank[name]), "RGBA").save(fx / f"{name}.png")
        print(f"ultimate kit: {len(EFFECT_TEXTURES)} effect textures -> {fx}")
        return 0
    game = {k: bones(arc.read(p)) for k, p in SKELETONS.items()}
    if args.what == "record":
        recipe = {"comment": ("Palutena's Ultimate skeletons as the rip DAEs her clips were converted on had "
                              "them (scripts/release/ultimate_kit.py): per joint its elements, each number "
                              "the difference from the game's own (model.nusktb) value; rotate: which of "
                              "four axis-angle conventions it differs from. Rip noise, no game value."),
                  **{k: record(args.rip_dir / f"{k}.dae", game[k]) for k in SKELETONS}}
        RECIPE.write_text(json.dumps(recipe, indent=1) + "\n", encoding="utf-8", newline="\n")
        print(f"ultimate kit: recorded {', '.join(k + ' ' + str(len(recipe[k]['joints'])) for k in SKELETONS)} joints -> {RECIPE}")
        return 0
    recipe = json.loads(RECIPE.read_text(encoding="utf-8"))
    base = args.out / "Super Smash Bros Ultimate" / "Fighters" / "Palutena"
    for k in SKELETONS:
        write_dae(recipe[k], game[k], base / f"{k}.dae")
        print(f"ultimate kit: {k}.dae ({len(recipe[k]['joints'])} joints) -> {base}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
