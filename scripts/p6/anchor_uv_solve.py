#!/usr/bin/env python3
"""P6: anchors for bake samples whose baseline corners are not kit vertices.

    anchor_uv_solve.py --anchors art/p6/palutena/look/bake_anchors.npz --check builds/pal_cmp/bake_check.npz \\
        --kit <kit root> [--mesh-prefix Palutena_Eyebrow_mh_24_0]

The owner's baseline decimates her eyebrows by collapse (the rest of it by
planar dissolve, which keeps the kit's own vertices), so a sample that fell on
an eyebrow triangle has corners the kit does not have and
capture_bake_anchors.py leaves its corners unset (65535). Its UV is known
(the capture's check file, local): this finds, on the kit's own eyebrow
triangles, three vertices and float32 weights whose float32 evaluation (the
bake's: (uv0*b0 + uv1*b1) + uv2*b2) is that UV exactly, and writes them in.
Still an anchor (P6 plan D10): kit vertices and weights, no kit value.
"""
from __future__ import annotations

import argparse
import itertools
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1] / "scripts" / "release"))
import dae_reader as D  # noqa: E402
import palutena_look as PL  # noqa: E402

F32 = np.float32


def evaluate(uv3: np.ndarray, b: np.ndarray) -> np.ndarray:
    return (uv3[0] * b[0] + uv3[1] * b[1]) + uv3[2] * b[2]


def solve(target: np.ndarray, tris: list, uv: np.ndarray) -> tuple | None:
    t64 = target.astype(np.float64)
    ranked = []
    for tri in tris:
        a, b, c = (uv[i].astype(np.float64) for i in tri)
        m = np.array([[b[0] - a[0], c[0] - a[0]], [b[1] - a[1], c[1] - a[1]]])
        det = np.linalg.det(m)
        if abs(det) < 1e-12:
            continue
        w1, w2 = np.linalg.solve(m, t64 - a)
        w0 = 1.0 - w1 - w2
        out = max(0.0, -min(w0, w1, w2))
        ranked.append((out, tri, (w0, w1, w2)))
    ranked.sort(key=lambda r: r[0])
    steps = range(-6, 7)
    for _, tri, w in ranked[:12]:
        uv3 = uv[list(tri)]
        base = [F32(x) for x in w]
        for d0, d1, d2 in itertools.product(steps, steps, steps):
            vals = []
            for k, d in enumerate((d0, d1, d2)):
                x = base[k]
                for _ in range(abs(d)):
                    x = np.nextafter(x, F32(np.inf) if d > 0 else F32(-np.inf))
                vals.append(x)
            bb = np.array(vals, dtype=np.float32)
            if np.array_equal(evaluate(uv3, bb), target):
                return tri, bb
    return None


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--anchors", type=Path, required=True)
    ap.add_argument("--check", type=Path, required=True)
    ap.add_argument("--kit", type=Path, required=True)
    ap.add_argument("--mesh-prefix", default="Palutena_Eyebrow_mh_24_0")
    args = ap.parse_args()
    z = dict(np.load(args.anchors))
    c = np.load(args.check)
    uv = PL.kit_uvs(args.kit)
    model = D.read(args.kit / "Super Smash Bros 3DS" / "Palutena" / "palutena_low_n_c00.dae")
    tris = [tuple(t) for m in model.meshes if m.name.startswith(args.mesh_prefix) for t in m.triangles]
    if not tris:
        raise SystemExit(f"no kit mesh named {args.mesh_prefix}*")
    fixed = failed = 0
    for key in [k for k in z if k.endswith("__v")]:
        pre = key[:-3]
        v = z[key]
        bad = np.nonzero((v == 65535).any(axis=1))[0]
        if not len(bad):
            continue
        want = c[pre + "__uv"]
        b = z[pre + "__b"]
        for i in bad:
            got = solve(want[i].astype(np.float32), tris, uv)
            if got is None:
                failed += 1
                continue
            v[i] = got[0]; b[i] = got[1]; fixed += 1
        z[key] = v; z[pre + "__b"] = b
    np.savez_compressed(args.anchors, **z)
    print(f"anchor_uv_solve: {fixed} samples anchored on {len(tris)} kit triangles, {failed} unsolved")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
