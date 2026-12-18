"""P6 Palutena: the look's baked textures as kit anchors (release step's input).

Run headless on the owner's 3DS-to-DS work file, once:

    blender -b <decomp/.../3DS_to_DS_Palutena.blend> --python scripts/p6/blender/capture_bake_anchors.py -- \\
        --kit <kit folder with palutena_*_low.png> --dump-oct15 <assets/p6-art/palutena/3ds2ds/work_dump.json> \\
        --anchors art/p6/palutena/look/bake_anchors.npz --check builds/pal_cmp/bake_check.npz

Her twelve DS textures (assets/p6-art/palutena/3ds2ds/*.png) were baked in
the live session of 2026-10-13/14 (and the legs on 10-15) by code the session
recorded: each texel averages kit samples found by rays from the DS mesh into
the untouched baseline (bake_tools.py's bake_alpha, an earlier one-sample
bake, sprite projections, a front projection for the face), then scripted
edits (the face's cheek lift, the dress's skin fill and V panel, the shield's
rod cleared, the slit fill of 2026-10-20). Replayed here on the saved work
file every texel comes out as the owner's but for two things the live session
had differently: Blender triangulated five degenerate baseline n-gons another
way (TRIANGULATIONS, found by search: each makes its textures exact), and the
face mesh was edited after the bake (the face of the 2026-10-15 dump, its
vertices snapped to today's, is the one baked).

What this records is where each sample fell on the kit, never a kit value
(P6 plan D10): per texel of each texture, its samples in order as (three kit
pool vertices, the three barycentric weights the bake used as float32, the
kit image). scripts/release/palutena_look.py rebuilds the textures from the
user's own kit with them, and the edits as code, byte for byte. The same for
costumes/corr.npz (costume_corr.py: one sample a texel; the legs then were
the skinny legs of 2026-10-14, kept as DS_legs_v4_skinny_bak).
"""
import argparse
import collections
import colorsys
import json
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.kdtree import KDTree

IMAGES = ["palutena_body_low.png", "palutena_face_low.png", "palutena_alpha_low.png"]
REF = "_node_ref"
# Baseline n-gons the live session triangulated otherwise (object, polygon of
# the evaluated mesh): corner triples of the polygon's loops, in order.
SIX = [(0, 1, 2), (0, 2, 3), (3, 4, 5), (0, 3, 5)]
TRIANGULATIONS = {
    "shield": {("weapon_mh_48_0" + REF, 5): [(0, 1, 2), (0, 2, 3), (0, 3, 4), (0, 4, 5), (0, 5, 6), (0, 6, 7)],
               ("weapon_mh_48_0" + REF, 10): SIX, ("weapon_mh_48_0" + REF, 14): SIX,
               ("weapon_mh_48_0" + REF, 19): SIX},
    "hair_cap": {("body_mh_0_1" + REF, 152): [(0, 1, 2), (2, 3, 4), (2, 4, 5), (0, 2, 5)]},
    "hair_panels": {("body_mh_0_1" + REF, 152): [(0, 1, 2), (2, 3, 4), (2, 4, 5), (0, 2, 5)]},
}


def args_after_dashes():
    argv = sys.argv
    ap = argparse.ArgumentParser()
    ap.add_argument("--kit", required=True)
    ap.add_argument("--ds-tex", required=True, help="the owner's 3ds2ds folder (only the textures' sizes are read)")
    ap.add_argument("--dump-oct15", required=True)
    ap.add_argument("--anchors", required=True)
    ap.add_argument("--check", required=True)
    return ap.parse_args(argv[argv.index("--") + 1:] if "--" in argv else [])


A = args_after_dashes()
for im in bpy.data.images:
    name = im.filepath.replace("\\", "/").rsplit("/", 1)[-1]
    if name in IMAGES:
        im.filepath = os.path.join(A.kit, name)
        im.reload()
    elif "/3ds2ds/" in im.filepath.replace("\\", "/"):
        im.filepath = os.path.join(A.ds_tex, name)
        im.reload()
rf = bpy.data.collections["Baseline_Reference"]
wk = bpy.data.collections["3DS_to_DS_Work"]
OFF = Vector((bpy.data.objects["Armature_ref"].location.x, 0, 0))
DG = bpy.context.evaluated_depsgraph_get()


# -- the baseline, as the bakes read it ------------------------------------------------
def mir(t):
    t = t % 2.0
    return 2.0 - t if t > 1.0 else t


def bary(p, a, b, c):
    v0, v1, v2 = b - a, c - a, p - a
    d00, d01, d11, d20, d21 = v0.dot(v0), v0.dot(v1), v1.dot(v1), v2.dot(v0), v2.dot(v1)
    den = d00 * d11 - d01 * d01
    if abs(den) < 1e-12:
        return None
    v = (d11 * d20 - d01 * d21) / den
    w = (d00 * d21 - d01 * d20) / den
    return 1 - v - w, v, w


def sample(img, u, v):
    px, w, h = img
    x = mir(u) * w - 0.5
    y = mir(v) * h - 0.5
    x0 = int(math.floor(x)); y0 = int(math.floor(y))
    fx = x - x0; fy = y - y0

    def g(xx, yy):
        return px[min(h - 1, max(0, yy)), min(w - 1, max(0, xx))]
    return (g(x0, y0) * (1 - fx) * (1 - fy) + g(x0 + 1, y0) * fx * (1 - fy)
            + g(x0, y0 + 1) * (1 - fx) * fy + g(x0 + 1, y0 + 1) * fx * fy)


POOL = {}      # object -> {(co, uv): pool vertex}
EVAL = {}      # object -> evaluated mesh data


def evaluated(name):
    if name in EVAL:
        return EVAL[name]
    o = rf.objects[name]
    m = o.evaluated_get(DG).to_mesh()
    m.calc_loop_triangles()
    uvd = m.uv_layers.active.data
    gname = {g.index: g.name for g in o.vertex_groups}
    # The pool vertex of an evaluated corner: within 1e-4 of it (the armature
    # moves the baseline by float noise at rest) with the same UV.
    base = o.data
    buv = base.uv_layers.active.data
    vuv = collections.defaultdict(set)
    for l in base.loops:
        vuv[l.vertex_index].add((buv[l.index].uv.x, buv[l.index].uv.y))
    kd = KDTree(len(base.vertices))
    for v in base.vertices:
        kd.insert(v.co, v.index)
    kd.balance()
    loops = {}
    for l in m.loops:
        co = m.vertices[l.vertex_index].co
        uv = (uvd[l.index].uv.x, uvd[l.index].uv.y)
        hits = sorted((d, i) for (_, i, d) in kd.find_range(co, 1e-4) if uv in vuv.get(i, ()))
        loops[l.index] = (l.vertex_index, uvd[l.index].uv.copy(), hits[0][1] if hits else None)
    polys = {}
    for p in m.polygons:
        mat = o.material_slots[p.material_index].material
        im = next(n.image for n in mat.node_tree.nodes if n.type == "TEX_IMAGE" and n.image)
        polys[p.index] = (list(p.loop_indices), im)
    groups = {v.index: [(gname[g.group], g.weight) for g in v.groups] for v in m.vertices}
    EVAL[name] = {"o": o, "V": [o.matrix_world @ v.co - OFF for v in m.vertices],
                  "tris": [(t.polygon_index, list(t.loops)) for t in m.loop_triangles],
                  "polys": polys, "loops": loops, "groups": groups}
    return EVAL[name]


PIX = {}


def pixels(im):
    if im.name not in PIX:
        w_, h_ = im.size
        PIX[im.name] = (np.array(im.pixels[:], dtype=np.float32).reshape(h_, w_, 4), w_, h_)
    return PIX[im.name]


def source(objs, keep_bone=None, tri_override=None):
    """bake_tools.ref_source's lists, with META: per triangle its corners as
    (object, evaluated loop)."""
    V, F, FUV, FIMG, META = [], [], [], [], []
    imgs = {}
    for name in objs:
        e = evaluated(name)
        base = len(V)
        V += e["V"]
        done = set()
        for pi, loops in e["tris"]:
            key = (name, pi)
            if tri_override and key in tri_override:
                if pi in done:
                    continue
                done.add(pi)
                pl = e["polys"][pi][0]
                tri_loops = [[pl[a], pl[b], pl[c]] for (a, b, c) in tri_override[key]]
            else:
                tri_loops = [loops]
            for ls in tri_loops:
                if keep_bone:
                    w = collections.Counter()
                    for l in ls:
                        for g, wt in e["groups"][e["loops"][l][0]]:
                            w[g] += wt
                    if not keep_bone(w.most_common(1)[0][0]):
                        continue
                im = e["polys"][pi][1]
                imgs[im.name] = pixels(im)
                F.append(tuple(base + e["loops"][l][0] for l in ls))
                FUV.append([e["loops"][l][1] for l in ls])
                FIMG.append(im.name)
                META.append((name, ls))
    return V, F, FUV, FIMG, imgs, META


class Rec:
    """Per texel (Blender's rows, bottom up) of one texture: the samples of
    its last write, in the order they were summed."""

    def __init__(self, size):
        self.size = size
        self.texels = {}

    def write(self, yy, xx, samples):
        self.texels[(yy, xx)] = samples


def take(src, fi, p, rec_list):
    V, F, FUV, FIMG, imgs, META = src
    a, bb, c = (V[k] for k in F[fi])
    bw = bary(p, a, bb, c)
    if bw is None:
        return None
    uu = FUV[fi][0] * bw[0] + FUV[fi][1] * bw[1] + FUV[fi][2] * bw[2]
    col = sample(imgs[FIMG[fi]], uu.x, uu.y)
    if rec_list is not None:
        rec_list.append((fi, bw, (uu.x, uu.y)))
    return col


def dilate(buf, hit):
    for _ in range(4):
        nb = hit.copy(); a2 = buf.copy()
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            sh = np.roll(np.roll(hit, dy, 0), dx, 1); sb = np.roll(np.roll(buf, dy, 0), dx, 1)
            m = (~nb) & sh; a2[m] = sb[m]; nb |= m
        buf, hit = a2, nb
    buf[..., 3] = 1.0
    return buf


def to_bytes(buf):
    """Blender's byte image: unit_float_to_uchar_clamp, rows bottom up."""
    f = buf.astype(np.float32)
    return np.where(f <= 0, 0, np.where(f > np.float32(1) - np.float32(0.5) / np.float32(255), 255,
                                        np.floor(np.float32(255) * f + np.float32(0.5)))).astype(np.uint8)


# -- the bakes -------------------------------------------------------------------------
def bake_one_sample(target, size, src, delta, reach, rec):
    """The first bake (01:52:44): one sample a texel."""
    V, F, FUV, FIMG, imgs, META = src
    bvh = BVHTree.FromPolygons(V, F)
    me = target.data; mw = target.matrix_world; uvd = me.uv_layers.active.data
    me.calc_loop_triangles()
    W_, H_ = size
    buf = np.zeros((H_, W_, 4), dtype=np.float32); hit = np.zeros((H_, W_), dtype=bool)
    for t in me.loop_triangles:
        P3 = [mw @ me.vertices[i].co for i in t.vertices]
        n = (mw.to_3x3() @ t.normal).normalized()
        U = [uvd[l].uv for l in t.loops]
        xs = [u.x * W_ for u in U]; ys = [u.y * H_ for u in U]
        for yy in range(max(0, int(min(ys)) - 1), min(H_, int(max(ys)) + 2)):
            for xx in range(max(0, int(min(xs)) - 1), min(W_, int(max(xs)) + 2)):
                q = Vector(((xx + 0.5) / W_, (yy + 0.5) / H_, 0))
                b = bary(q, U[0].to_3d(), U[1].to_3d(), U[2].to_3d())
                if b is None or min(b) < -0.02:
                    continue
                p = P3[0] * b[0] + P3[1] * b[1] + P3[2] * b[2]
                h = bvh.ray_cast(p + n * delta, -n, reach)
                if h[0] is None:
                    h = bvh.find_nearest(p, 1.0)
                    if h[0] is None:
                        continue
                got = []
                col = take(src, h[2], h[0], got)
                if col is None:
                    continue
                buf[yy, xx] = col; hit[yy, xx] = True
                rec.write(yy, xx, got)
    return dilate(buf, hit)


def bake_alpha(target, size, src, delta, reach, rec, wrap_u=True, alpha_cut=0.5, max_layers=6, ss=2):
    """bake_tools.py's bake_alpha."""
    V, F, FUV, FIMG, imgs, META = src
    bvh = BVHTree.FromPolygons(V, F)
    me = target.data; mw = target.matrix_world; uvd = me.uv_layers.active.data
    me.calc_loop_triangles()
    W_, H_ = size
    buf = np.zeros((H_, W_, 4), dtype=np.float32); hit = np.zeros((H_, W_), dtype=bool)
    for t in me.loop_triangles:
        P3 = [mw @ me.vertices[i].co for i in t.vertices]
        n = (mw.to_3x3() @ t.normal).normalized()
        U = [uvd[l].uv for l in t.loops]
        xs = [u.x * W_ for u in U]; ys = [u.y * H_ for u in U]
        for yy in range(max(0, int(math.floor(min(ys))) - 1), min(H_, int(max(ys)) + 2)):
            for xx in range(int(math.floor(min(xs))) - 1, int(max(xs)) + 2):
                if not wrap_u and not (0 <= xx < W_):
                    continue
                acc = np.zeros(4, dtype=np.float32); cnt = 0; got = []
                for sy in range(ss):
                    for sx in range(ss):
                        q = Vector(((xx + (sx + 0.5) / ss) / W_, (yy + (sy + 0.5) / ss) / H_, 0))
                        b = bary(q, U[0].to_3d(), U[1].to_3d(), U[2].to_3d())
                        if b is None or min(b) < -0.03:
                            continue
                        p = P3[0] * b[0] + P3[1] * b[1] + P3[2] * b[2]
                        o_ = p + n * delta; col = None
                        for _ in range(max_layers):
                            h = bvh.ray_cast(o_, -n, reach)
                            if h[0] is None:
                                break
                            trial = []
                            s_ = take(src, h[2], h[0], trial)
                            if s_[3] >= alpha_cut:
                                col = s_; got += trial; break
                            o_ = h[0] - n * 1e-3
                        if col is None:
                            h = bvh.find_nearest(p, 1.0)
                            if h[0] is None:
                                continue
                            col = take(src, h[2], h[0], got)
                        acc += col; cnt += 1
                if cnt:
                    X = xx % W_
                    buf[yy, X] = acc / cnt; hit[yy, X] = True
                    rec.write(yy, X, got)
    return dilate(buf, hit)


def bake_sprite(size, corners, ray_dir, src, rec, keep=None, origin_back=6.0, reach=12.0):
    """The staff's gem and wings (02:01:13): rays across a quad, alpha where hit."""
    V, F, FUV, FIMG, imgs, META = src
    bvh = BVHTree.FromPolygons(V, F)
    W_, H_ = size; buf = np.zeros((H_, W_, 4), dtype=np.float32)
    c0, c1, c3 = corners
    for yy in range(H_):
        for xx in range(W_):
            u = (xx + 0.5) / W_; v = (yy + 0.5) / H_
            p = c0 + (c1 - c0) * u + (c3 - c0) * v
            h = bvh.ray_cast(p - ray_dir * origin_back, ray_dir, reach)
            if h[0] is None:
                continue
            if keep and not keep(h[0]):
                continue
            got = []
            col = take(src, h[2], h[0], got)
            buf[yy, xx, :3] = col[:3]; buf[yy, xx, 3] = 1.0
            rec.write(yy, xx, got)
    return buf


CHECK = {}
OUT = {}


def finish(name, rec, src, buf_final, kind):
    OUT[name] = (rec, src, kind)
    CHECK[name + "__float"] = buf_final


# hands (01:59:04), staff, gem, wings (02:01:13)
src = source(["Lhand_1_VIS_O_OBJ_26_0" + REF, "Rhand_1_VIS_O_OBJ_29_0" + REF])
rec = Rec((64, 64)); finish("hands", rec, src, bake_one_sample(wk.objects["DS_hands"], (64, 64), src, 0.5, 1.2, rec), "dilate")
D = Vector((0.695, 0.0, 0.05))
V, F, FUV, FIMG, imgs, META = source(["weapon_mh_48_0" + REF], lambda b: b == "RStickN")
src = ([v + D for v in V], F, FUV, FIMG, imgs, META)
rec = Rec((16, 128)); finish("staff", rec, src, bake_one_sample(wk.objects["DS_staff"], (16, 128), src, 0.8, 1.6, rec), "dilate")
gc = Vector((-8.249, -6.823, 16.046)) + D; s = 0.95
rec = Rec((32, 32))
finish("staff_gem", rec, src, bake_sprite((32, 32), (gc + Vector((-s, 0, -s)), gc + Vector((s, 0, -s)), gc + Vector((-s, 0, s))),
                                          Vector((0, 1, 0)), src, rec, keep=lambda h: h.y < -5.6), "sprite")
wz = 16.109 + D.z; x0, x1 = -11.15 + D.x, -5.35 + D.x; y0, y1 = -5.0, -2.45
rec = Rec((64, 32))
finish("staff_wings", rec, src, bake_sprite((64, 32), (Vector((x0, y0, wz)), Vector((x1, y0, wz)), Vector((x0, y1, wz))),
                                            Vector((0, 0, -1)), src, rec, keep=lambda h: h.y > -5.1), "sprite")

# shield (02:01:35; its rod cleared 2026-10-15 17:53, an edit)
src = source(["weapon_mh_48_0" + REF, "weapon_mh_49_0" + REF], lambda b: b in ("ShieldN", "SWG_String0__swing"),
             TRIANGULATIONS["shield"])
V, F, FUV, FIMG, imgs, META = src
bvh = BVHTree.FromPolygons(V, F)
sx0, sx1, sy0, sy1, sz = 2.75, 13.55, -3.25, 3.25, 16.95
rec = Rec((128, 64)); buf = np.zeros((64, 128, 4), dtype=np.float32)
for yy in range(64):
    for xx in range(128):
        px_ = sx0 + (sx1 - sx0) * (xx + 0.5) / 128; py = sy0 + (sy1 - sy0) * (yy + 0.5) / 64
        h = bvh.ray_cast(Vector((px_, py, sz + 5)), Vector((0, 0, -1)), 10)
        if h[0] is None:
            continue
        got = []
        col = take(src, h[2], h[0], got)
        buf[yy, xx, :3] = col[:3]; buf[yy, xx, 3] = 1
        rec.write(yy, xx, got)
finish("shield", rec, src, buf, "sprite")

HAIR = lambda b: b == "HeadN" or "Hair" in b
src = source(["body_mh_0_1" + REF], HAIR, TRIANGULATIONS["hair_panels"])
rec = Rec((64, 128)); finish("hair_panels", rec, src, bake_alpha(wk.objects["DS_hair_panels"], (64, 128), src, 0.6, 1.6, rec, wrap_u=False), "dilate")
src = source(["body_mh_0_1" + REF], HAIR, TRIANGULATIONS["hair_cap"])
rec = Rec((128, 64)); finish("hair_cap", rec, src, bake_alpha(wk.objects["DS_hair_cap"], (128, 64), src, 0.5, 1.2, rec), "dilate")

torso = lambda b: b in ("BustN", "WaistN", "NeckN", "LShoulderN", "RShoulderN", "LShoulderJ", "RShoulderJ")
s0 = source(["body_mh_0_0" + REF], torso); s1 = source(["body_mh_0_1" + REF], torso)
off = len(s0[0])
src = (s0[0] + s1[0], s0[1] + [tuple(i + off for i in f) for f in s1[1]], s0[2] + s1[2], s0[3] + s1[3], {**s0[4], **s1[4]}, s0[5] + s1[5])
rec = Rec((64, 64)); finish("chest", rec, src, bake_alpha(wk.objects["DS_chest"], (64, 64), src, 0.4, 1.0, rec), "dilate")
armb = lambda b: ("Shoulder" in b) or ("Arm" in b) or b in ("LHandN", "RHandN", "BustN")
src = source(["body_mh_0_1" + REF, "Lhand_1_VIS_O_OBJ_26_0" + REF, "Rhand_1_VIS_O_OBJ_29_0" + REF], armb)
rec = Rec((128, 128)); finish("arms", rec, src, bake_alpha(wk.objects["DS_arms"], (128, 128), src, 0.5, 1.3, rec, wrap_u=False), "dilate")
legb = lambda b: any(k in b for k in ("Leg", "Knee", "Foot", "Toe"))
src = source(["body_mh_0_0" + REF], legb)
rec = Rec((128, 128)); finish("legs", rec, src, bake_alpha(wk.objects["DS_legs"], (128, 128), src, 0.45, 1.2, rec, wrap_u=False), "dilate")

# face: the 2026-10-15 dump's face, its vertices on today's where they still are
dump = json.load(open(A.dump_oct15))
fd = next(o for o in dump["objects"] if o["name"] == "DS_face")
cur = wk.objects["DS_face"]
curW = [cur.matrix_world @ v.co for v in cur.data.vertices]
pos = []
for v in fd["vertices"]:
    k = v["kit"]; w = Vector((k[0], -k[2], k[1]))
    best = min(range(len(curW)), key=lambda i: (curW[i] - w).length)
    pos.append(curW[best].copy() if (curW[best] - w).length < 2e-5 else w)
fme = bpy.data.meshes.new("face_oct15")
fme.from_pydata([tuple(p) for p in pos], [], [tuple(t["v"]) for t in fd["triangles"]]); fme.update()
uvl = fme.uv_layers.new(name="DS_UV")
for l in fme.loops:
    w = fme.vertices[l.vertex_index].co
    uvl.data[l.index].uv = ((w.x + 1.2) / 2.4, (w.z - 17.1) / 2.5)
fob = bpy.data.objects.new("face_oct15", fme); bpy.context.scene.collection.objects.link(fob)
bpy.context.view_layer.update()
src = source(["face_mh_25_0" + REF, "Palutena_Eye_mh_19_0" + REF, "Palutena_Eye_mh_18_0" + REF,
              "Palutena_Mouth_mh_46_0" + REF, "Palutena_Eyebrow_mh_24_0" + REF])
V, F, FUV, FIMG, imgs, META = src
bvh = BVHTree.FromPolygons(V, F)
W_ = H_ = 128
buf = np.zeros((H_, W_, 4), dtype=np.float32); hit = np.zeros((H_, W_), dtype=bool)
me = fob.data; mw = fob.matrix_world; uvd = me.uv_layers.active.data; me.calc_loop_triangles()
DIR = Vector((0, 1, 0))
rec = Rec((128, 128))
for t in me.loop_triangles:
    P3 = [mw @ me.vertices[i].co for i in t.vertices]; U = [uvd[l].uv for l in t.loops]
    xs = [u.x * W_ for u in U]; ys = [u.y * H_ for u in U]
    for yy in range(max(0, int(min(ys)) - 1), min(H_, int(max(ys)) + 2)):
        for xx in range(max(0, int(min(xs)) - 1), min(W_, int(max(xs)) + 2)):
            acc = np.zeros(4, dtype=np.float32); cnt = 0; got = []
            for sy in range(2):
                for sx in range(2):
                    q = Vector(((xx + (sx + 0.5) / 2) / W_, (yy + (sy + 0.5) / 2) / H_, 0))
                    bw = bary(q, U[0].to_3d(), U[1].to_3d(), U[2].to_3d())
                    if bw is None or min(bw) < -0.03:
                        continue
                    p = P3[0] * bw[0] + P3[1] * bw[1] + P3[2] * bw[2]
                    o_ = Vector((p.x, -5.0, p.z)); c = None
                    for _ in range(6):
                        h = bvh.ray_cast(o_, DIR, 10)
                        if h[0] is None:
                            break
                        trial = []
                        s_ = take(src, h[2], h[0], trial)
                        if s_[3] >= 0.5:
                            c = s_; got += trial; break
                        o_ = h[0] + DIR * 1e-3
                    if c is None:
                        h = bvh.find_nearest(p, 1.5)
                        if h[0] is None:
                            continue
                        c = take(src, h[2], h[0], got)
                    acc += c; cnt += 1
            if cnt:
                buf[yy, xx] = acc / cnt; hit[yy, xx] = True
                rec.write(yy, xx, got)
finish("face", rec, src, dilate(buf, hit), "dilate")

# dress (02:55:08): skin on the skirt passed over, the nearest cloth when no ray finds any
ob = wk.objects["DS_dress"]; me = ob.data; mw = ob.matrix_world
ZSKIRT = 12.6
is_dress = lambda b: b in ("HipN", "WaistN", "BustN", "RLegJ") or "Skirt" in b
src = source(["body_mh_0_0" + REF], is_dress)
V, F, FUV, FIMG, imgs, META = src


def skin(c):
    h, s, v = colorsys.rgb_to_hsv(*c[:3]); return 5 <= h * 360 <= 35 and 0.15 <= s <= 0.5 and v > 0.55


cloth = [i for i in range(len(F)) if not skin(take(src, i, (V[F[i][0]] + V[F[i][1]] + V[F[i][2]]) / 3, None))]
bvh = BVHTree.FromPolygons(V, F); cb = BVHTree.FromPolygons(V, [F[i] for i in cloth])
W_ = H_ = 128; buf = np.zeros((H_, W_, 4), dtype=np.float32); hit = np.zeros((H_, W_), dtype=bool)
uvd = me.uv_layers.active.data; me.calc_loop_triangles()
rec = Rec((128, 128))
for t in me.loop_triangles:
    P3 = [mw @ me.vertices[i].co for i in t.vertices]; n = (mw.to_3x3() @ t.normal).normalized(); U = [uvd[l].uv for l in t.loops]
    xs = [u.x * W_ for u in U]; ys = [u.y * H_ for u in U]
    for yy in range(max(0, int(min(ys)) - 1), min(H_, int(max(ys)) + 2)):
        for xx in range(max(0, int(min(xs)) - 1), min(W_, int(max(xs)) + 2)):
            acc = np.zeros(4, dtype=np.float32); cnt = 0; got = []
            for sy in range(2):
                for sx in range(2):
                    q = Vector(((xx + (sx + 0.5) / 2) / W_, (yy + (sy + 0.5) / 2) / H_, 0))
                    bw = bary(q, U[0].to_3d(), U[1].to_3d(), U[2].to_3d())
                    if bw is None or min(bw) < -0.03:
                        continue
                    p = P3[0] * bw[0] + P3[1] * bw[1] + P3[2] * bw[2]
                    reject = p.z < ZSKIRT
                    o_ = p + n * 1.0; c = None
                    for _ in range(6):
                        h = bvh.ray_cast(o_, -n, 2.5)
                        if h[0] is None:
                            break
                        trial = []
                        s_ = take(src, h[2], h[0], trial)
                        if not (reject and skin(s_)):
                            c = s_; got += trial; break
                        o_ = h[0] - n * 1e-3
                    if c is None:
                        h = (cb if reject else bvh).find_nearest(p, 3.0)
                        if h[0] is None:
                            continue
                        c = take(src, cloth[h[2]] if reject else h[2], h[0], got)
                    acc += c; cnt += 1
            if cnt:
                buf[yy, xx] = acc / cnt; hit[yy, xx] = True
                rec.write(yy, xx, got)
finish("dress", rec, src, dilate(buf, hit), "dilate")
# the V panel's triangle (02:55:18), found by its corners: its UVs (authored)
CY = -0.36


def Pc(th, z, r): t = math.radians(th); return Vector((r * math.sin(t), CY - r * math.cos(t), z))


wantv = [Pc(57, 11.0, 1.77), Pc(90, 10.8, 1.90), Pc(80, 2.7, 4.25)]
vface = next(p for p in me.polygons if all(min(((mw @ me.vertices[i].co) - w).length for i in p.vertices) < 0.02 for w in wantv))
V_PANEL_UV = [[float(uvd[li].uv.x), float(uvd[li].uv.y)] for li in vface.loop_indices]


# -- costume correspondence (costume_corr.py) -------------------------------------------
def corr_reference():
    names = [o.name for o in rf.objects if o.type == "MESH"]
    return source(names)


def alpha_at(px, u, v):
    h, w = px.shape[:2]
    x = min(w - 1, max(0, int(mir(u) * w))); y = min(h - 1, max(0, int(mir(v) * h)))
    return px[y, x, 3]


csrc = corr_reference()
V, F, FUV, FIMG, imgs, META = csrc
cbvh = BVHTree.FromPolygons(V, F)
CORR = {}
CORR_TARGETS = {"DS_face": "DS_face", "DS_hair_cap": "DS_hair_cap", "DS_hair_panels": "DS_hair_panels", "DS_chest": "DS_chest",
                "DS_dress": "DS_dress", "DS_arms": "DS_arms", "DS_hands": "DS_hands", "DS_legs": "DS_legs_v4_skinny_bak",
                "DS_staff": "DS_staff"}
for key, oname in CORR_TARGETS.items():
    target = bpy.data.objects[oname]
    me = target.data; mw = target.matrix_world; uvd = me.uv_layers.active.data; me.calc_loop_triangles()
    img = next(n.image for s_ in wk.objects[key].material_slots if s_.material
               for n in s_.material.node_tree.nodes if n.type == "TEX_IMAGE" and n.image)
    W_, H_ = img.size
    rec = Rec((W_, H_))
    for t in me.loop_triangles:
        P3 = [mw @ me.vertices[i].co for i in t.vertices]
        n = (mw.to_3x3() @ t.normal).normalized()
        U = [uvd[l].uv for l in t.loops]
        xs = [u.x * W_ for u in U]; ys = [u.y * H_ for u in U]
        for yy in range(max(0, int(math.floor(min(ys))) - 1), min(H_, int(max(ys)) + 2)):
            for xx in range(int(math.floor(min(xs))) - 1, int(max(xs)) + 2):
                q = Vector(((xx + 0.5) / W_, (yy + 0.5) / H_, 0))
                b = bary(q, U[0].to_3d(), U[1].to_3d(), U[2].to_3d())
                if b is None or min(b) < -0.03:
                    continue
                p = P3[0] * b[0] + P3[1] * b[1] + P3[2] * b[2]
                o_ = p + n * 0.5; found = None
                for _ in range(6):
                    h = cbvh.ray_cast(o_, -n, 1.5)
                    if h[0] is None:
                        break
                    fi = h[2]; a, bb, c = (V[k] for k in F[fi]); bw = bary(h[0], a, bb, c)
                    uu = FUV[fi][0] * bw[0] + FUV[fi][1] * bw[1] + FUV[fi][2] * bw[2]
                    if alpha_at(imgs[FIMG[fi]][0], uu.x, uu.y) >= 0.5:
                        found = [(fi, bw, (uu.x, uu.y))]; break
                    o_ = h[0] - n * 1e-3
                if found is None:
                    h = cbvh.find_nearest(p, 1.0)
                    if h[0] is None:
                        continue
                    fi = h[2]; a, bb, c = (V[k] for k in F[fi]); bw = bary(h[0], a, bb, c)
                    if bw is None:
                        continue
                    uu = FUV[fi][0] * bw[0] + FUV[fi][1] * bw[1] + FUV[fi][2] * bw[2]
                    found = [(fi, bw, (uu.x, uu.y))]
                rec.write(yy, xx % W_, found)
    CORR[key] = rec


# -- anchors -----------------------------------------------------------------------------
def pool_corners(src, fi):
    V, F, FUV, FIMG, imgs, META = src
    name, loops = META[fi]
    e = EVAL[name]
    return [e["loops"][l][2] for l in loops], [tuple(e["loops"][l][1]) for l in loops]


def image_index(src, fi):
    name = src[3][fi]
    return IMAGES.index(bpy.data.images[name].filepath.replace("\\", "/").rsplit("/", 1)[-1])


arrays = {"__images": np.array(IMAGES)}
missing = collections.Counter()
UVCHECK = []


def pack(prefix, rec, src):
    W_, H_ = rec.size
    ptr = np.zeros(H_ * W_ + 1, dtype=np.int32)
    vs, bs, ims, uvs = [], [], [], []
    counts = np.zeros(H_ * W_, dtype=np.int32)
    for (yy, xx), samples in rec.texels.items():
        counts[yy * W_ + xx] = len(samples)
    ptr[1:] = np.cumsum(counts)
    order = {}
    for (yy, xx), samples in rec.texels.items():
        order[yy * W_ + xx] = samples
    for t in range(H_ * W_):
        for fi, bw, uv in order.get(t, ()):
            corners, cuv = pool_corners(src, fi)
            if any(c is None for c in corners):
                missing[prefix] += 1
                corners = [c if c is not None else 65535 for c in corners]
            vs.append(corners); bs.append([np.float32(x) for x in bw]); ims.append(image_index(src, fi))
            uvs.append(uv)
            UVCHECK.append((corners, cuv))
    arrays[prefix + "__shape"] = np.array([H_, W_], dtype=np.int32)
    arrays[prefix + "__ptr"] = ptr
    arrays[prefix + "__v"] = np.array(vs, dtype=np.uint16).reshape(-1, 3)
    arrays[prefix + "__b"] = np.array(bs, dtype=np.float32).reshape(-1, 3)
    arrays[prefix + "__img"] = np.array(ims, dtype=np.uint8)
    CHECK[prefix + "__uv"] = np.array(uvs, dtype=np.float32).reshape(-1, 2)


for name, (rec, src, kind) in OUT.items():
    pack("tex_" + name, rec, src)
    arrays["tex_" + name + "__kind"] = np.array(kind)
for key, rec in CORR.items():
    pack("corr_" + key, rec, csrc)
arrays["dress__v_panel_uv"] = np.array(V_PANEL_UV, dtype=np.float32)
# the pool's UVs as Blender read them (the check: the rebuild's DAE must give the same floats)
pool_uv = {}
for corners, cuv in UVCHECK:
    for c, uv in zip(corners, cuv):
        if c != 65535:
            pool_uv.setdefault(c, uv)
CHECK["pool_uv_idx"] = np.array(sorted(pool_uv), dtype=np.int32)
CHECK["pool_uv"] = np.array([pool_uv[k] for k in sorted(pool_uv)], dtype=np.float32)
os.makedirs(os.path.dirname(os.path.abspath(A.anchors)), exist_ok=True)
np.savez_compressed(A.anchors, **arrays)
os.makedirs(os.path.dirname(os.path.abspath(A.check)), exist_ok=True)
np.savez_compressed(A.check, **CHECK)
print("capture: textures", sorted(OUT), "corr", sorted(CORR), "samples without pool corners", dict(missing))
print("capture ->", A.anchors, os.path.getsize(A.anchors), "bytes")
