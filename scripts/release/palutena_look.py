#!/usr/bin/env python3
"""Version B: Palutena's look from the user's 3DS dump (docs/RELEASE/RELEASE_STATUS.md, P3-P5).

    palutena_look.py textures --kit <kit root> --out <dir>      the twelve baked textures
    palutena_look.py corr --kit <kit root> --out <corr.npz>     the costume correspondence
    palutena_look.py work-dump --kit <kit root> --textures <dir> --out <work_dump.json>
    palutena_look.py reaim-scene --kit <kit root> --base <peach high scene> --scene <her high scene> --out <scene.json>

Her DS textures were baked by the owner's 2026-10-13 Blender session from the
3DS kit (each texel averages kit samples found by rays from her DS mesh),
then edited by scripts. scripts/p6/blender/capture_bake_anchors.py recorded,
from the owner's work file, where every sample fell on the kit: three kit
vertices and the bake's barycentric weights (art/p6/palutena/look/
bake_anchors.npz; P6 plan D10: no kit value in the repository). Here the
samples are taken again from the kit made from the user's cartridge
(palutena_kit.py) with the bake's own arithmetic, and the edits run as they
did, so every texel is the owner's.

Exactness: the kit's UVs as Blender's COLLADA importer read them (its own
decimal parser: the digits as a float32 integer times float32(10^-k)); the
images as Blender reads PNG bytes (b * float32(1/255)), bottom row first; the
samples in float32 in the bake's order of operations; Blender's float-to-byte
rounding (unit_float_to_uchar_clamp).
"""
from __future__ import annotations

import argparse
import colorsys
import math
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
ANCHORS = REPO / "art" / "p6" / "palutena" / "look" / "bake_anchors.npz"
WORK_MESH = REPO / "art" / "p6" / "palutena" / "look" / "work_mesh.json"
F32 = np.float32
INV255 = F32(1.0 / 255.0)
TEXTURES = ["hands", "staff", "staff_gem", "staff_wings", "shield", "hair_panels", "hair_cap", "chest", "arms",
            "legs", "face", "dress"]
CORR_OBJECTS = ["DS_face", "DS_hair_cap", "DS_hair_panels", "DS_chest", "DS_dress", "DS_arms", "DS_hands",
                "DS_legs", "DS_staff"]
CORR_TEXTURE = {"DS_face": "face.png", "DS_hair_cap": "hair_cap.png", "DS_hair_panels": "hair_panels.png",
                "DS_chest": "chest.png", "DS_dress": "dress.png", "DS_arms": "arms.png", "DS_hands": "hands.png",
                "DS_legs": "legs.png", "DS_staff": "staff.png"}


class LookError(SystemExit):
    pass


# -- the kit as Blender read it --------------------------------------------------------
def collada_float(tok: str) -> np.float32:
    """Blender's COLLADA importer's float: the mantissa digits accumulated as
    a float32 integer, times float32(10^-k) for k fraction digits (scientific
    tokens: the exponent folded into k)."""
    t = tok.strip()
    neg = t.startswith("-")
    t = t.lstrip("+-")
    exp = 0
    if "E" in t or "e" in t:
        t, _, e = t.replace("e", "E").partition("E")
        exp = int(e)
    ip, _, fp = t.partition(".")
    m = F32(0)
    for ch in ip + fp:
        m = F32(m * F32(10) + F32(int(ch)))
    k = len(fp) - exp
    v = F32(m * F32(10.0 ** -k)) if k > 0 else (F32(m * F32(10.0 ** -k)) if k < 0 else m)
    return F32(-v) if neg else v


def kit_uvs(kit_root: Path) -> np.ndarray:
    """The shared vertex pool's UVs (the low body DAE's first TexCoord array)."""
    dae = kit_root / "Super Smash Bros 3DS" / "Palutena" / "palutena_low_n_c00.dae"
    text = dae.read_text(encoding="utf-8")
    m = re.search(r'<source id="[^"]*_uv"><float_array[^>]*>([^<]*)</float_array>', text)
    if not m:
        raise LookError(f"{dae}: no UV array")
    vals = np.array([collada_float(t) for t in m.group(1).split()], dtype=np.float32)
    return vals.reshape(-1, 2)


def kit_images(kit_root: Path, names: list[str]) -> list[np.ndarray]:
    out = []
    for n in names:
        p = kit_root / "Super Smash Bros 3DS" / "Palutena" / n
        rgba = np.asarray(Image.open(p).convert("RGBA"))
        out.append(np.ascontiguousarray(rgba[::-1]).astype(np.float32) * INV255)
    return out


# -- the bake's arithmetic -------------------------------------------------------------
def sample_uvs(pool_uv: np.ndarray, v: np.ndarray, b: np.ndarray) -> np.ndarray:
    """uu = FUV0 * b0 + FUV1 * b1 + FUV2 * b2, mathutils float32, left to right."""
    uv = pool_uv[v]                     # [N, 3, 2]
    return (uv[:, 0] * b[:, 0:1] + uv[:, 1] * b[:, 1:2]) + uv[:, 2] * b[:, 2:3]


def _mir(t: np.ndarray) -> np.ndarray:
    t = np.mod(t, 2.0)
    return np.where(t > 1.0, 2.0 - t, t)


def sample(img: np.ndarray, u: np.ndarray, v: np.ndarray) -> np.ndarray:
    """bake_tools.sample: bilinear, mirrored repeat; float64 positions, the
    texel weights rounded to float32 and the products and sums float32."""
    h, w = img.shape[:2]
    x = _mir(u.astype(np.float64)) * w - 0.5
    y = _mir(v.astype(np.float64)) * h - 0.5
    x0 = np.floor(x).astype(np.int64); y0 = np.floor(y).astype(np.int64)
    fx = x - x0; fy = y - y0
    g = lambda xx, yy: img[np.clip(yy, 0, h - 1), np.clip(xx, 0, w - 1)]
    a = F32  # noqa: E731
    w1x = (1 - fx).astype(np.float32)[:, None]; wx = fx.astype(np.float32)[:, None]
    w1y = (1 - fy).astype(np.float32)[:, None]; wy = fy.astype(np.float32)[:, None]
    t00 = (g(x0, y0) * w1x) * w1y
    t10 = (g(x0 + 1, y0) * wx) * w1y
    t01 = (g(x0, y0 + 1) * w1x) * wy
    t11 = (g(x0 + 1, y0 + 1) * wx) * wy
    del a
    return ((t00 + t10) + t01) + t11


def bake(z, name: str, pool_uv: np.ndarray, imgs: list[np.ndarray]) -> tuple[np.ndarray, np.ndarray]:
    """The buffer (rows bottom up, as Blender's) and the written mask: each
    written texel the float32 sum of its samples in order, over their count."""
    pre = "tex_" + name if ("tex_" + name + "__ptr") in z.files else name
    H, W = (int(x) for x in z[pre + "__shape"])
    ptr = z[pre + "__ptr"]; v = z[pre + "__v"].astype(np.int64); b = z[pre + "__b"]; im = z[pre + "__img"]
    if (v == 65535).any():
        raise LookError(f"{name}: samples without kit corners in the anchors")
    uv = sample_uvs(pool_uv, v, b)
    col = np.zeros((len(v), 4), dtype=np.float32)
    for k, img in enumerate(imgs):
        m = im == k
        if m.any():
            col[m] = sample(img, uv[m, 0], uv[m, 1])
    counts = np.diff(ptr)
    buf = np.zeros((H * W, 4), dtype=np.float32)
    acc = np.zeros((H * W, 4), dtype=np.float32)
    owner = np.repeat(np.arange(H * W), counts)
    first = ptr[:-1]
    for j in range(int(counts.max()) if len(counts) else 0):
        sel = counts > j
        acc[sel] += col[first[sel] + j]
    hit = counts > 0
    buf[hit] = acc[hit] / counts[hit].astype(np.float32)[:, None]
    del owner
    return buf.reshape(H, W, 4), hit.reshape(H, W)


def dilate(buf: np.ndarray, hit: np.ndarray) -> np.ndarray:
    for _ in range(4):
        nb = hit.copy(); a2 = buf.copy()
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            sh = np.roll(np.roll(hit, dy, 0), dx, 1); sb = np.roll(np.roll(buf, dy, 0), dx, 1)
            m = (~nb) & sh; a2[m] = sb[m]; nb |= m
        buf, hit = a2, nb
    buf[..., 3] = 1.0
    return buf


def to_bytes(buf: np.ndarray) -> np.ndarray:
    f = buf.astype(np.float32)
    return np.where(f <= 0, 0, np.where(f > F32(1) - F32(0.5) / F32(255), 255,
                                        np.floor(F32(255) * f + F32(0.5)))).astype(np.uint8)


# -- the edits (recorded, run as they ran) ---------------------------------------------
def face_lift(buf: np.ndarray) -> np.ndarray:
    """2026-10-14 02:43: the cheeks' tone carried over the darker jaw shading."""
    H_, W_ = buf.shape[:2]

    def xz(u, v): return u / W_ * 2.4 - 1.2, 17.1 + v / H_ * 2.5
    def uvpx(x, z): return int((x + 1.2) / 2.4 * W_), int((z - 17.1) / 2.5 * H_)

    def ss_(a, b, t):
        t = min(1.0, max(0.0, (t - a) / (b - a))); return t * t * (3 - 2 * t)
    samp = [buf[uvpx(x, z)[1], uvpx(x, z)[0], :3] for x in (-0.4, -0.33, -0.27, 0.27, 0.33, 0.4) for z in (17.9, 17.97, 18.04)]
    C = np.mean(samp, 0); lumC = 0.299 * C[0] + 0.587 * C[1] + 0.114 * C[2]

    def region(x, z):
        ax = abs(x); low = ss_(0.30, 0.58, ax); eye = ss_(0.76, 0.92, ax)
        t_eye = ss_(18.08, 18.20, z) * (1 - ss_(18.55, 18.67, z))
        r = low * (1 - t_eye) + eye * t_eye
        r *= 1 - ss_(18.55, 18.7, z) * (1 - t_eye); r *= ss_(17.12, 17.32, z)
        return r
    out = buf.copy()
    for v in range(H_):
        for u in range(W_):
            x, z = xz(u + 0.5, v + 0.5); R = region(x, z)
            if R <= 0.001:
                continue
            c = buf[v, u, :3]; h, s, val = colorsys.rgb_to_hsv(*c)
            if not (h * 360 <= 45 and 0.10 <= s <= 0.85 and val > 0.18):
                continue
            lum = 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]
            if lum >= lumC * 0.95:
                continue
            k = 0.8 * min(1.0, (lumC * 0.95 - lum) / (lumC * 0.45)) * R
            out[v, u, :3] = c + (C - c) * k
    return out


def dress_skin_fill(buf: np.ndarray) -> np.ndarray:
    """2026-10-14 02:55:08: skin-coloured texels left on the skirt filled from their neighbours."""
    H_, W_ = buf.shape[:2]
    ZSKIRT = 12.6

    def skin2(c):
        h, s, v = colorsys.rgb_to_hsv(*c[:3]); h *= 360
        return (h <= 38 or h >= 345) and 0.15 <= s <= 0.56 and v > 0.5
    zrow = lambda y: 2.3 + (y + 0.5) / H_ * 14.15  # noqa: E731
    mask = np.array([[skin2(buf[y, x]) and zrow(y) < ZSKIRT for x in range(W_)] for y in range(H_)])
    for _ in range(40):
        if not mask.any():
            break
        new = buf.copy(); nm = mask.copy()
        for y, x in zip(*np.nonzero(mask)):
            acc = [buf[yy, (x + dx) % W_, :3] for dy in (-1, 0, 1) for dx in (-1, 0, 1) for yy in [y + dy]
                   if 0 <= yy < H_ and not mask[yy, (x + dx) % W_]]
            if len(acc) >= 2:
                new[y, x, :3] = np.mean(acc, 0); nm[y, x] = False
        buf, mask = new, nm
    return buf


def _vec(x, y):
    return np.array([x, y], dtype=np.float32)


def _dot(a, b):
    return float(a[0]) * float(b[0]) + float(a[1]) * float(b[1])


def dress_v_panel(px: np.ndarray, uv_tri: np.ndarray) -> np.ndarray:
    """2026-10-14 02:55:18: the cream cloth inside the V panel's triangle made
    the faint lavender of the panel beside it."""
    H, W = px.shape[:2]
    ref = [colorsys.rgb_to_hsv(*px[int((z - 2.3) / 14.15 * H), int((th + 180) / 360 * W), :3])
           for th in range(93, 106, 3) for z in np.arange(5.0, 10.0, 0.5)]
    ref_v = float(np.median([r[2] for r in ref])); ref_s = float(np.median([r[1] for r in ref]))
    A, B, C = (_vec(F32(u[0]) * F32(W), F32(u[1]) * F32(H)) for u in uv_tri)

    def inside(q, pad=0.12):
        v0, v1, v2 = B - A, C - A, q - A
        d00, d01, d11, d20, d21 = _dot(v0, v0), _dot(v0, v1), _dot(v1, v1), _dot(v2, v0), _dot(v2, v1)
        den = d00 * d11 - d01 * d01; vv = (d11 * d20 - d01 * d21) / den; ww = (d00 * d21 - d01 * d20) / den
        return min(1 - vv - ww, vv, ww) > -pad
    ys = [float(A[1]), float(B[1]), float(C[1])]; xs = [float(A[0]), float(B[0]), float(C[0])]
    for y in range(max(0, int(min(ys)) - 2), min(H, int(max(ys)) + 3)):
        for x in range(max(0, int(min(xs)) - 2), min(W, int(max(xs)) + 3)):
            if not inside(_vec(x + 0.5, y + 0.5)):
                continue
            if 2.3 + (y + 0.5) / H * 14.15 < 4.6:
                continue
            h, s, v = colorsys.rgb_to_hsv(*px[y, x, :3])
            if not (25 <= h * 360 <= 75 and s < 0.42):
                continue
            px[y, x, :3] = colorsys.hsv_to_rgb(0.75, ref_s * 0.6, 0.5 * v + 0.5 * ref_v)
    return px


def slit_fill(rgb: np.ndarray) -> np.ndarray:
    """2026-10-20: the old slit's black texels in the skirt filled across (rows top down)."""
    a = rgb.astype(float)
    blk = (a < 40).all(axis=2)
    out = a.copy()
    for y in range(85, 128):
        xs = [x for x in range(70, 101) if blk[y, x]]
        if not xs:
            continue
        x0, x1 = min(xs), max(xs)
        L = x0 - 1
        while L >= 0 and blk[y, L]:
            L -= 1
        Rr = x1 + 1
        while Rr < 128 and blk[y, Rr]:
            Rr += 1
        cl, cr = a[y, L], a[y, Rr]
        for x in range(x0, x1 + 1):
            if blk[y, x]:
                t = (x - L) / (Rr - L)
                out[y, x] = cl + (cr - cl) * t
    return out.round().clip(0, 255).astype(np.uint8)


def shield_rod(px_bytes: np.ndarray) -> np.ndarray:
    """2026-10-15: the rod beside the shield cleared (texel columns 77 on) and
    its dark start at the rim's tip (rows 30 and 32 from the top, column 76)."""
    out = px_bytes.copy()
    H = out.shape[0]
    out[:, 77:, :] = 0
    for r_pil in (30, 32):
        r = H - 1 - r_pil
        f = out[r, 76].astype(np.float32) * INV255
        if f[3] > 0.5 and f[:3].max() < 0.35:
            out[r, 76] = 0
    return out


def textures(kit_root: Path, out: Path, anchors: Path = ANCHORS) -> dict[str, Path]:
    z = np.load(anchors)
    names = [str(n) for n in z["__images"]]
    pool_uv = kit_uvs(kit_root)
    imgs = kit_images(kit_root, names)
    out.mkdir(parents=True, exist_ok=True)
    written = {}
    for name in TEXTURES:
        buf, hit = bake(z, name, pool_uv, imgs)
        kind = str(z["tex_" + name + "__kind"])
        if kind == "dilate":
            buf = dilate(buf, hit)
        else:                               # a sprite: opaque where a ray found the kit
            buf[hit, 3] = 1.0
        if name == "face":
            buf = face_lift(buf)
        if name == "dress":
            buf = dress_skin_fill(buf)
            buf = dress_v_panel(buf, z["dress__v_panel_uv"])
        px = to_bytes(buf)
        if name == "shield":
            px = shield_rod(px)
        img = px[::-1]                      # rows top down
        if name == "dress":
            Image.fromarray(np.ascontiguousarray(img), "RGBA").save(out / "dress_pre_slit.png")
            Image.fromarray(slit_fill(img[..., :3]), "RGB").save(out / "dress.png")
            written[name] = out / "dress.png"
            continue
        mode = "RGBA"
        Image.fromarray(np.ascontiguousarray(img), mode).save(out / f"{name}.png")
        written[name] = out / f"{name}.png"
    return written


def corr(kit_root: Path, out: Path, anchors: Path = ANCHORS) -> Path:
    """costumes/corr.npz: per bake texel (rows top down) the kit image and UV it sampled."""
    z = np.load(anchors)
    names = [str(n) for n in z["__images"]]
    pool_uv = kit_uvs(kit_root)
    arrays = {}
    for key in CORR_OBJECTS:
        pre = "corr_" + key
        H, W = (int(x) for x in z[pre + "__shape"])
        ptr = z[pre + "__ptr"]; v = z[pre + "__v"].astype(np.int64); b = z[pre + "__b"]; im = z[pre + "__img"]
        if (v == 65535).any():
            raise LookError(f"{key}: correspondences without kit corners in the anchors")
        uv = sample_uvs(pool_uv, v, b)
        arr = np.full((H * W, 3), -1.0, dtype=np.float32)
        counts = np.diff(ptr)
        has = counts > 0
        arr[has, 0] = im[ptr[:-1][has]].astype(np.float32)
        arr[has, 1:] = uv[ptr[:-1][has]]
        arr = arr.reshape(H, W, 3)[::-1]
        arrays[key] = np.ascontiguousarray(arr)
        arrays[key + "__texture"] = np.array(CORR_TEXTURE[key])
    arrays["__images"] = np.array(names)
    out.parent.mkdir(parents=True, exist_ok=True)
    np.savez_compressed(out, **arrays)
    return out


def work_dump(kit_root: Path, tex_dir: Path, out: Path, recipe: Path = WORK_MESH) -> Path:
    """Her work mesh's dump (dump_look.py's form): each anchored vertex placed
    on the user's kit and rounded as the dump rounds (4 decimals); the images
    the textures rebuilt in tex_dir."""
    import json
    sys.path.insert(0, str(REPO / "scripts" / "p6"))
    import dae_reader as D
    import work_mesh_anchors as W
    model = D.read(kit_root / "Super Smash Bros 3DS" / "Palutena" / "palutena_low_n_c00.dae")
    pos = [tuple(p) for p in model.meshes[0].pool.positions]
    r = json.loads(recipe.read_text(encoding="utf-8"))
    objects = []
    for o in r["objects"]:
        verts = [{"kit": [round(c, 4) for c in W.place(v["anchor"], pos)], "groups": v["groups"]} for v in o["vertices"]]
        mats = []
        for m in o["materials"]:
            m = dict(m)
            if m.get("image"):
                m["image"] = {**m["image"], "file": str(tex_dir / m["image"]["file"])}
            mats.append(m)
        objects.append({**{k: o[k] for k in o if k not in ("vertices", "materials")}, "vertices": verts, "materials": mats})
    dump = {"source": "scripts/release/palutena_look.py", "frame": r.get("frame"), "objects": objects}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(dump), encoding="utf-8")
    return out


def reaim_scene(kit_root: Path, base_high: Path, scene: Path, out: Path) -> Path:
    """The scene her smash wings' torso clips convert on
    (art/p6/palutena/wings/torso_20261018): her high scene with the re-aimed
    look's skeleton (look_blend.skeleton(reaim=True): the rows and
    translate_scales her look had on 2026-10-18, when the wings' table was
    baked). Rows 0-24 and the scales are the re-aimed scene's exactly; the
    dress rows 25-27 do not reach the smashes' clips."""
    import json
    sys.path.insert(0, str(REPO / "scripts" / "p6"))
    import dae_reader as D
    import look_blend as LB
    kit = D.read(kit_root / "Super Smash Bros 3DS" / "Palutena" / "palutena_low_n_c00.dae")
    base = json.loads(base_high.read_text(encoding="utf-8"))
    _fit, worlds, scales, _unscaled = LB.skeleton(kit, base, reaim=True)
    s = json.loads(scene.read_text(encoding="utf-8"))
    s["joints"] = [dict(j) for j in s["joints"]]
    for r, w in enumerate(worlds):
        s["joints"][r]["world"] = [[float(c) for c in row] for row in np.asarray(w)]
    s["translate_scales"] = scales
    s["reaim"] = True
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(s), encoding="utf-8")
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("what", choices=("textures", "corr", "work-dump", "reaim-scene"))
    ap.add_argument("--base", type=Path, help="reaim-scene: Peach's high base scene")
    ap.add_argument("--scene", type=Path, help="reaim-scene: her high scene")
    ap.add_argument("--textures", type=Path, help="work-dump: the rebuilt textures' folder")
    ap.add_argument("--kit", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--anchors", type=Path, default=ANCHORS)
    args = ap.parse_args()
    if args.what == "textures":
        for name, p in textures(args.kit, args.out, args.anchors).items():
            print(f"palutena look: {name} -> {p}")
    elif args.what == "corr":
        print(f"palutena look: corr -> {corr(args.kit, args.out, args.anchors)}")
    elif args.what == "work-dump":
        print(f"palutena look: work dump -> {work_dump(args.kit, args.textures.resolve(), args.out)}")
    else:
        print(f"palutena look: re-aimed scene -> {reaim_scene(args.kit, args.base, args.scene, args.out)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
