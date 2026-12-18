#!/usr/bin/env python3
"""Dream Land's simplified DS mesh as a recipe over the user's own stage mesh.

The experimental DS mesh (``NDS_DREAMLAND_DS_MESH``,
``src/nds/dreamland_ds_mesh.generated.inc``) is the simplifier's candidate
c120: the stage's static mesh, welded, then reduced to 120 triangles by edge
collapses. A collapse moves the surviving vertex to the midpoint of the two
and unions their attribute sets, so every candidate vertex is an exact dyadic
average of source vertices (weights 2^-depth) carrying their attributes. The
recipe ``<name>.recipe.json`` beside this file records, per candidate vertex,
those source vertices (indices into ``load_source_for_simplify``'s mesh) and
depths, and the candidate's triangles: no coordinate, texture coordinate or
colour. The build rebuilds the candidate from the stage mesh it extracts from
the user's ROM, so the repository tracks no ROM-derived geometry (release
plan R2/D2).

Local coordinates: the simplifier maps a vertex into its binding's space with
``np.linalg.pinv`` (LAPACK), whose last bits vary between numpy builds and
CPUs. The build inverts the binding matrices exactly (fractions) and applies
the recorded corrections where the stored candidate rounded otherwise (three
vertices of c120, by one unit), then checks the candidate's SHA-256.

  dreamland_candidate_recipe.py --record c120   owner: from the simplifier's
      run and the stored scripts/generated/candidates/c120.json
  dreamland_candidate_recipe.py --check c120    rebuild and check the digest
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from fractions import Fraction
from pathlib import Path
from typing import Any, Sequence

import sys as _sys
from pathlib import Path as _Path

_scripts_root = _Path(__file__).resolve().parent
while _scripts_root.name != "scripts":
    _scripts_root = _scripts_root.parent
if str(_scripts_root) not in _sys.path:
    _sys.path.insert(0, str(_scripts_root))
import _paths  # noqa: E402  -- puts every scripts/ area folder on sys.path

import numpy as np  # noqa: E402

import dreamland_simplifier as simplifier  # noqa: E402

RECIPE_DIR = Path(__file__).resolve().parent
STORED_DIR = _paths.SCRIPTS_ROOT / "generated" / "candidates"
S20P12_SCALE = 4096


def recipe_path(name: str) -> Path:
    return RECIPE_DIR / f"{name}.recipe.json"


def ir_text(ir: dict[str, Any]) -> str:
    """The candidate as the simplifier stores it."""
    return json.dumps(ir, indent=2, sort_keys=True) + "\n"


def _exact_inverse(values: Sequence[float]) -> list[list[Fraction]] | None:
    """Inverse of a row-major 4x4 matrix in fractions; None when singular."""
    a = [[Fraction(values[r * 4 + c]) for c in range(4)] +
         [Fraction(int(r == c)) for c in range(4)] for r in range(4)]
    for col in range(4):
        pivot = next((r for r in range(col, 4) if a[r][col] != 0), None)
        if pivot is None:
            return None
        a[col], a[pivot] = a[pivot], a[col]
        p = a[col][col]
        a[col] = [x / p for x in a[col]]
        for r in range(4):
            if r != col and a[r][col] != 0:
                f = a[r][col]
                a[r] = [x - f * y for x, y in zip(a[r], a[col])]
    return [row[4:] for row in a]


def _exact_locals(ir: dict[str, Any], packet: Any) -> list[list[int]]:
    """Each vertex's binding-local coordinates, rounded as round() does."""
    inverses: dict[int, list[list[Fraction]]] = {}
    out: list[list[int]] = []
    for vertex in ir["world_vertices"]:
        binding = vertex["binding_index"]
        if binding not in inverses:
            inverse = _exact_inverse(
                [float(x) for x in packet.baked_world_matrices[binding]])
            if inverse is None:
                raise ValueError(f"binding {binding}: singular world matrix")
            inverses[binding] = inverse
        inverse = inverses[binding]
        world = [Fraction(vertex[f"world_{axis}_f"]) * S20P12_SCALE for axis in "xyz"]
        world.append(Fraction(S20P12_SCALE))
        local = [sum((world[k] * inverse[k][c] for k in range(4)), Fraction(0))
                 for c in range(4)]
        if local[3] != 0:
            local = [x / local[3] for x in local]
        out.append([int(round(local[c])) for c in range(3)])
    return out


def _mesh_from_recipe(recipe: dict[str, Any],
                      source: simplifier.SimplifyMesh) -> simplifier.SimplifyMesh:
    positions: list[list[float]] = []
    attributes: list[frozenset] = []
    binding: list[int] = []
    render_key: list[tuple[int, int, int, int]] = []
    for leaves in recipe["vertices"]:
        acc = [Fraction(0)] * 3
        attr: frozenset = frozenset()
        first = leaves[0][0]
        for index, depth in leaves:
            if (source.render_key[index] != source.render_key[first] or
                    source.binding[index] != source.binding[first]):
                raise ValueError(f"recipe vertex spans render keys: {leaves}")
            for c in range(3):
                acc[c] += Fraction(float(source.positions[index][c])) / (1 << depth)
            attr = attr | source.attributes[index]
        positions.append([float(x) for x in acc])
        attributes.append(attr)
        binding.append(source.binding[first])
        render_key.append(source.render_key[first])
    return simplifier.SimplifyMesh(
        np.array(positions, dtype=np.float64), attributes, binding, render_key,
        [True] * len(positions), [tuple(t) for t in recipe["triangles"]])


def build(name: str) -> dict[str, Any]:
    """The candidate IR, rebuilt from the user's stage mesh and the recipe."""
    path = recipe_path(name)
    if not path.is_file():
        raise FileNotFoundError(f"no recipe for candidate {name}: {path}")
    recipe = json.loads(path.read_text(encoding="utf-8"))
    source, _ = simplifier.load_source_for_simplify()
    mesh = _mesh_from_recipe(recipe, source)
    packet = simplifier.world_mesh.stage_gen.generate(simplifier.REPO_ROOT)
    ir = simplifier.mesh_to_ir(mesh, name, packet)
    corrections = recipe.get("local_corrections", {})
    for index, (vertex, local) in enumerate(zip(ir["world_vertices"],
                                                _exact_locals(ir, packet))):
        delta = corrections.get(str(index), [0, 0, 0])
        for c, axis in enumerate("xyz"):
            vertex[f"local_{axis}"] = local[c] + delta[c]
    digest = hashlib.sha256(ir_text(ir).encode("utf-8")).hexdigest()
    if digest != recipe["ir_sha256"]:
        raise ValueError(
            f"Dream Land candidate {name} rebuilt with SHA-256 {digest}, "
            f"recorded {recipe['ir_sha256']}: the stage mesh from this ROM "
            "differs from the one the recipe was recorded on")
    return ir


class _LoggedPositions(np.ndarray):
    """Positions that log the vertex rows the simplifier assigns."""

    log: list[int] = []

    def __setitem__(self, index, value):
        _LoggedPositions.log.append(int(index))
        super().__setitem__(index, value)


def _weld_representatives(source: simplifier.SimplifyMesh,
                          welded: simplifier.SimplifyMesh) -> list[int]:
    """For each welded vertex, the first source vertex it stands for."""
    representatives: list[int] = []
    seen: set[tuple] = set()
    for index, p in enumerate(source.positions):
        key = (round(p[0], 4), round(p[1], 4), round(p[2], 4),
               source.render_key[index], hash(source.attributes[index]))
        if key not in seen:
            seen.add(key)
            representatives.append(index)
    if len(representatives) != len(welded.positions):
        raise ValueError("weld representatives do not match the welded mesh")
    for w, index in enumerate(representatives):
        if not ((welded.positions[w] == source.positions[index]).all() and
                welded.attributes[w] == source.attributes[index] and
                welded.render_key[w] == source.render_key[index] and
                welded.binding[w] == source.binding[index]):
            raise ValueError(f"welded vertex {w} differs from source vertex {index}")
    return representatives


def _recipe_text(recipe: dict[str, Any]) -> str:
    """One vertex or triangle per line, so a change reads as a diff."""
    lines = ["{",
             f'  "candidate": {json.dumps(recipe["candidate"])},',
             f'  "target_triangles": {recipe["target_triangles"]},',
             f'  "ir_sha256": {json.dumps(recipe["ir_sha256"])},',
             '  "local_corrections": '
             f'{json.dumps(recipe["local_corrections"], sort_keys=True)},',
             '  "vertices": [']
    lines += [f"    {json.dumps(v)}," for v in recipe["vertices"]]
    lines[-1] = lines[-1].rstrip(",")
    lines.append("  ],")
    lines.append('  "triangles": [')
    lines += [f"    {json.dumps(t)}," for t in recipe["triangles"]]
    lines[-1] = lines[-1].rstrip(",")
    lines += ["  ]", "}"]
    return "\n".join(lines) + "\n"


def record(name: str) -> int:
    """Owner: the recipe from the simplifier's run and the stored candidate."""
    stored_path = STORED_DIR / f"{name}.json"
    stored = stored_path.read_bytes()
    target = int(name.lstrip("c"))
    source, _ = simplifier.load_source_for_simplify()
    welded = simplifier.weld_exact_duplicates(source)
    protected = simplifier._source_protected(source)
    representatives = _weld_representatives(source, welded)

    welded.positions = welded.positions.view(_LoggedPositions)
    _LoggedPositions.log = []
    candidate = simplifier.simplify_to_tri_budget(welded, target, protected)
    log = _LoggedPositions.log
    if len(log) % 2:
        raise ValueError("unpaired position writes in the simplifier's run")
    # A collapse writes the midpoint to the survivor a, then to b (dead).
    weights = [{w: Fraction(1)} for w in range(len(welded.positions))]
    alive = [True] * len(welded.positions)
    for a, b in zip(log[0::2], log[1::2]):
        merged: dict[int, Fraction] = {}
        for part in (weights[a], weights[b]):
            for k, v in part.items():
                merged[k] = merged.get(k, Fraction(0)) + v / 2
        weights[a] = merged
        alive[b] = False
    survivors = [w for w in range(len(welded.positions)) if alive[w]]
    if len(survivors) != len(candidate.positions):
        raise ValueError("collapse log does not match the candidate")
    vertices = []
    for w in survivors:
        leaves = []
        for k, v in sorted(weights[w].items()):
            depth = v.denominator.bit_length() - 1
            if v.numerator != 1 or v.denominator != 1 << depth:
                raise ValueError(f"vertex {w}: weight {v} is not a power of two")
            leaves.append([representatives[k], depth])
        vertices.append(leaves)
    recipe: dict[str, Any] = {
        "candidate": name,
        "target_triangles": target,
        "ir_sha256": hashlib.sha256(stored).hexdigest(),
        "local_corrections": {},
        "vertices": vertices,
        "triangles": [list(t) for t in candidate.tris],
    }
    mesh = _mesh_from_recipe(recipe, source)
    if not ((mesh.positions == np.asarray(candidate.positions)).all() and
            mesh.attributes == candidate.attributes and
            mesh.render_key == candidate.render_key and mesh.tris == candidate.tris):
        raise ValueError("the recipe does not rebuild the simplifier's mesh")

    packet = simplifier.world_mesh.stage_gen.generate(simplifier.REPO_ROOT)
    ir = simplifier.mesh_to_ir(mesh, name, packet)
    stored_ir = json.loads(stored.decode("utf-8"))
    for index, local in enumerate(_exact_locals(ir, packet)):
        want = [stored_ir["world_vertices"][index][f"local_{axis}"] for axis in "xyz"]
        if want != local:
            recipe["local_corrections"][str(index)] = [w - e for w, e in zip(want, local)]
    recipe_path(name).write_text(_recipe_text(recipe), encoding="utf-8", newline="\n")
    rebuilt = build(name)
    if ir_text(rebuilt).encode("utf-8") != stored:
        raise ValueError("the recipe does not rebuild the stored candidate")
    print(f"DREAMLAND-RECIPE: {name}: {len(vertices)} vertices, "
          f"{len(recipe['triangles'])} triangles, "
          f"{len(recipe['local_corrections'])} local corrections -> {recipe_path(name)}")
    return 0


def check(name: str) -> int:
    ir = build(name)
    stored_path = STORED_DIR / f"{name}.json"
    note = ""
    if stored_path.is_file():
        same = ir_text(ir).encode("utf-8") == stored_path.read_bytes()
        note = "; the stored candidate matches" if same else "; the stored candidate DIFFERS"
        if not same:
            print(f"DREAMLAND-RECIPE: {name}: FAIL{note}", file=sys.stderr)
            return 1
    print(f"DREAMLAND-RECIPE: {name}: OK ({len(ir['world_vertices'])} vertices{note})")
    return 0


def main(argv: Sequence[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    group = p.add_mutually_exclusive_group(required=True)
    group.add_argument("--record", metavar="NAME", help="write NAME.recipe.json")
    group.add_argument("--check", metavar="NAME", help="rebuild NAME and check its digest")
    args = p.parse_args(argv)
    return record(args.record) if args.record else check(args.check)


if __name__ == "__main__":
    sys.exit(main())
