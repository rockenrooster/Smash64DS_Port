#!/usr/bin/env python3
"""P6 Palutena: her work mesh (the owner's approved Blender model) as kit anchors.

    work_mesh_anchors.py --dump assets/p6-art/palutena/3ds2ds_v2/work_dump.json --kit <kit root> \\
        --out art/p6/palutena/look/work_mesh.json

The dump (scripts/p6/blender/dump_look.py: kit space, 4 decimals) is the
input of her look chain (look_reduce.py, look_blend.py). Its vertex
positions are kit-derived (the mesh was cut from the kit and hand-tuned), so
each becomes an anchor (P6 plan D10): a kit triangle (its three pool
vertices) and the point's place against it, A + b1 (B - A) + b2 (C - A) +
t ((B - A) x (C - A)), solved exactly in float64 on the nearest triangle.
The rest of the dump is authored and kept as it is: faces, UVs, vertex
groups, materials. scripts/release/palutena_look.py rebuilds the dump from
the user's kit and checks it rounds to the same positions.
"""
from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import dae_reader as D  # noqa: E402


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def place(anchor, pos):
    """The anchor's point: plain float64 arithmetic in a fixed order."""
    (i, j, k), b1, b2, t = anchor
    A, B, C = pos[i], pos[j], pos[k]
    e1, e2 = sub(B, A), sub(C, A)
    n = cross(e1, e2)
    return tuple(A[c] + b1 * e1[c] + b2 * e2[c] + t * n[c] for c in range(3))


def solve(p, tri, pos):
    A, B, C = (pos[x] for x in tri)
    e1, e2 = sub(B, A), sub(C, A)
    n = cross(e1, e2)
    nn = dot(n, n)
    if nn < 1e-18:
        return None
    r = sub(p, A)
    # [e1 e2 n] [b1 b2 t] = r: n is orthogonal to e1, e2
    t = dot(r, n) / nn
    q = sub(r, (t * n[0], t * n[1], t * n[2]))
    d11, d12, d22 = dot(e1, e1), dot(e1, e2), dot(e2, e2)
    q1, q2 = dot(q, e1), dot(q, e2)
    den = d11 * d22 - d12 * d12
    if abs(den) < 1e-24:
        return None
    b1 = (q1 * d22 - q2 * d12) / den
    b2 = (q2 * d11 - q1 * d12) / den
    return b1, b2, t


def nearest(p, tris, pos):
    best = None
    for tri in tris:
        s = solve(p, tri, pos)
        if s is None:
            continue
        b1, b2, t = s
        b0 = 1 - b1 - b2
        A, B, C = (pos[x] for x in tri)
        n = cross(sub(B, A), sub(C, A))
        out = max(0.0, -b0, -b1, -b2)
        size = math.sqrt(dot(sub(B, A), sub(B, A))) + math.sqrt(dot(sub(C, A), sub(C, A)))
        score = abs(t) * math.sqrt(dot(n, n)) + out * size
        if best is None or score < best[0]:
            best = (score, tri, s)
    return best


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--dump", type=Path, required=True)
    ap.add_argument("--kit", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()
    dump = json.loads(args.dump.read_text(encoding="utf-8"))
    model = D.read(args.kit / "Super Smash Bros 3DS" / "Palutena" / "palutena_low_n_c00.dae")
    pos = [tuple(p) for p in model.meshes[0].pool.positions]
    tris = sorted({tuple(t) for m in model.meshes for t in m.triangles})
    out = {"comment": ("Palutena's work mesh (the owner's approved 3DS-to-DS model, the input of "
                       "look_reduce.py and look_blend.py) with each vertex an anchor on the 3DS kit: "
                       "[[i, j, k], b1, b2, t] = A + b1 (B - A) + b2 (C - A) + t ((B - A) x (C - A)) "
                       "on the kit's pool vertices i, j, k (scripts/p6/work_mesh_anchors.py; P6 plan D10). "
                       "Faces, UVs, vertex groups and materials as the owner authored them."),
           "frame": dump.get("frame"), "objects": []}
    worst = 0.0
    for o in dump["objects"]:
        verts = []
        for v in o["vertices"]:
            p = tuple(float(c) for c in v["kit"])
            score, tri, (b1, b2, t) = nearest(p, tris, pos)
            anchor = [list(tri), b1, b2, t]
            back = place(anchor, pos)
            if [round(c, 4) for c in back] != [round(c, 4) for c in p]:
                raise SystemExit(f"{o['name']}: anchor does not round back to {p}: {back}")
            worst = max(worst, max(abs(a - b) for a, b in zip(back, p)))
            verts.append({"anchor": anchor, "groups": v["groups"]})
        mats = [{k: (({"name": m["image"]["name"], "file": Path(m["image"]["file"].replace("\\", "/")).name,
                       "size": m["image"]["size"]} if m["image"] else None) if k == "image" else m[k])
                 for k in m} for m in o["materials"]]
        out["objects"].append({**{k: o[k] for k in o if k not in ("vertices", "materials")},
                               "vertices": verts, "materials": mats})
    args.out.write_text(json.dumps(out, indent=0) + "\n", encoding="utf-8", newline="\n")
    print(f"work mesh: {sum(len(o['vertices']) for o in out['objects'])} vertices anchored "
          f"(largest float error {worst:.1e}) -> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
