#!/usr/bin/env python3
"""Bake the stage select's 3D previews: nitro:/menus/stage_previews.bin.

mnMapsMakePreview (mnmaps.c:1100) loads a ground's map file, builds its four
layers and draws them through a camera that only bobs. A preview is the size
of a stamp, and nothing of it moves but that camera, so all the rest is done
here: every part stands in one space, its materials are resolved
(stage_preview_material.py), its first animation frame has played
(stage_preview_model.py), and its textures have the size they are drawn at.
What is left for the DS is a constant list of geometry commands behind one
matrix, and textures at fixed places in video memory
(src/nds/nds_stage_preview.c, which mirrors the layout below).

  file      HEADER, a ROW a stage, the palettes (eight colours each), then
            each stage's span at a multiple of 32
  a span    its textures (`texture_bytes`), then its commands (`words`)

All stages' textures have their own place in the 256 KB of texture memory, so
once a stage's are up they stay for the visit.

Positions are 16-bit steps of `unit` world units. A run's polygon format,
colours and coordinates are the battle's, the source's draw order too, and all
of it is depth-tested (mnMapsModelPriProcDisplay sets G_ZBUFFER before every
layer).

TEXTURES. A stage texture is drawn at a third to a twentieth of its size here.
The DS samples the nearest texel, so at full size the preview would show every
eighth texel of a wall and flicker as the camera moves. Each image is averaged
down, each way by itself, to one to two texels a pixel for the triangles that
show it, and its coordinates with it.
"""
import argparse
import json
import math
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import compile_nds_stage_gx as gx  # noqa: E402
import generate_nds_native_stage as stage  # noqa: E402
import stage_preview_material as material  # noqa: E402
from stage_preview_model import SCALES, Model  # noqa: E402

MAGIC, VERSION = 0x31565053, 1      # SPV1
HEADER = struct.Struct('<4I4iI')    # magic, version, rows, palette bytes; the projection; all words' bytes
ROW = struct.Struct('<i5I7i')       # gkind, offset, texture bytes, texture place, words, unit (Q16); the camera
HEAD_MAX = 1024                     # header, rows and palettes: the runtime's one read (NDS_STAGE_PREVIEW_HEAD_BYTES)
ROWS_MAX = 16                       # NDS_STAGE_PREVIEW_ROWS
ALIGN = 32
BANK_BYTES = 128 * 1024
VRAM_BYTES = 2 * BANK_BYTES
# The camera (mnMapsSetPreviewCameraPosition, mnmaps.c:1288): the eye, and each
# ground's target; Remix gives every stage past the nine Peach's Castle's
# (Stages.asm random_fix_2_).
EYE = (-3000.0, 3000.0, 9000.0)
TARGETS = ((1700.0, 1800.0),) + ((1600.0, 1600.0),) * 3 + (
    (1600.0, 1500.0), (1600.0, 1600.0), (1600.0, 1500.0), (1600.0, 1600.0), (1200.0, 1600.0))
# The projection's words 0, 5, 10 and 14, 20.12, as the renderer's fixed-point
# syMatrixPerspFast makes them of fovy 32.58815, aspect 1.3037037, near 100
# and far 16384.
PROJECTION = (10771, 14039, -4146, -824231)
# mnMapsMakeModel's hidden parts (mnmaps.c:1070-1093), as (layer, DObj).
HIDDEN = {5: ((0, 14), (0, 16)), 7: ((3, 2),)}
FMT_A5I3, FMT_DIRECT = 6, 7


class Camera:
    """mnMapsMakePreviewCamera at a ground's target, its bob at rest. `lift`:
    eye and target rise together where the select's panel stands lower (P5's
    6x3 grid, p5_stages.py preview_lift)."""

    def __init__(self, gkind, lift):
        x, y = TARGETS[gkind if gkind < len(TARGETS) else 0]
        self.eye = (EYE[0], EYE[1] + lift, EYE[2])
        dx, self.drop, dz = EYE[0] - x, EYE[1] - y, EYE[2]
        self.reach = math.hypot(dx, dz)
        self.side = dx / self.reach, dz / self.reach
        length = math.hypot(self.reach, self.drop)
        tip, flat = self.drop / length, self.reach / length
        sx, sz = self.side
        self.axes = (sz, 0.0, -sx), (-sx * tip, flat, -sz * tip), (sx * flat, tip, sz * flat)

    def row(self):
        """The constants of ndsStagePreviewSendCamera (NDSStagePreviewRow)."""
        (x, y, z), (sx, sz) = self.eye, self.side
        q8 = [self.reach, self.drop, x * sx + z * sz, y, z * sx - x * sz]
        return [round(s * (1 << 28)) for s in self.side] + [round(v * 256) for v in q8]


def on_screen(point, camera):
    """A world point in DS pixels, None behind the near plane."""
    rel = [p - e for p, e in zip(point, camera.eye)]
    x, y, z = (sum(a * r for a, r in zip(axis, rel)) for axis in camera.axes)
    if z > -100.0:
        return None
    return x * PROJECTION[0] / 4096 / -z * 128, y * PROJECTION[1] / 4096 / -z * 96


def texel_steps(corners):
    """(|dS|, |dT|, pixels) a pixel of a triangle of (screen point, texture
    coordinate) corners; None when it shows nothing."""
    (a, ua), (b, ub), (c, uc) = corners
    x1, y1, x2, y2 = b[0] - a[0], b[1] - a[1], c[0] - a[0], c[1] - a[1]
    area = x1 * y2 - x2 * y1
    if abs(area) < 0.05:
        return None
    out = []
    for k in range(2):
        d1, d2 = (ub[k] - ua[k]) / 16.0, (uc[k] - ua[k]) / 16.0
        out.append(math.hypot((d1 * y2 - d2 * y1) / area, (d2 * x1 - d1 * x2) / area))
    return out[0], out[1], abs(area) / 2


def median(samples):
    """The step half the pixels are above."""
    total, seen = sum(w for _, w in samples) / 2, 0.0
    for step, weight in sorted(samples):
        seen += weight
        if seen >= total:
            return step
    return 1.0


def halvings(step, extent):
    """How often an axis drawn at `step` texels a pixel is halved."""
    return min(int(math.log2(max(step, 1.0))), int(math.log2(extent)))


def shrink(image, s, t):
    """The image averaged down 2^s by 2^t, and out again to the DS's smallest
    edge, eight texels. A colour is its block's opaque texels', and there when
    half of them are."""
    w, h, bw, bh = image.width >> s, image.height >> t, 1 << s, 1 << t
    out = []
    for y in range(h):
        for x in range(w):
            block = [image.texels[(y * bh + j) * image.width + x * bw + i] for j in range(bh) for i in range(bw)]
            if image.ramp:
                out.append((sum(block) + len(block) // 2) // len(block))
                continue
            solid = [v for v in block if v & 0x8000]
            if len(solid) * 2 < len(block):
                out.append(0)
                continue
            n = len(solid)
            out.append(0x8000 | sum((sum((v >> c) & 31 for v in solid) + n // 2) // n << c for c in (0, 5, 10)))
    rw, rh = max(1, 8 // w), max(1, 8 // h)
    texels = tuple(out[(y // rh) * w + x // rw] for y in range(h * rh) for x in range(w * rw))
    return material.Image(w * rw, h * rh, texels, image.ramp)


class Preview:
    """One stage: its triangles in drawing order as (polygon word, image,
    sampler bits, corners of (world point, colour, coordinate))."""

    def __init__(self, repo, gkind, packet, desc, resources, ground, scale, lift):
        self.gkind = gkind
        self.camera = Camera(gkind, lift)
        model = Model(repo, packet, desc, resources, ground, scale, HIDDEN.get(gkind, ()), self.camera.axes)
        layers = {o for o, layer in model.layer_of.items() if layer is not None}
        runs = material.prepare(packet, model.payloads, model.materials, layers, desc.name == 'dreamland')
        self.runs = []
        order = sorted((s.link, i, s) for i, s in enumerate(packet.segments) if s.owner in layers)
        for _, _, segment in order:
            for index in gx.run_order(packet, segment):
                run, prepared = packet.runs[index], runs[index]
                if model.worlds[run.binding_index] is None:
                    continue
                corners = []
                for (_, binding, (x, y, z)), (colour, uv) in zip(gx.run_corners(packet, run), prepared.corners):
                    w = model.worlds[binding]
                    corners.append((tuple((x * w[c] + y * w[3 + c] + z * w[6 + c] + w[9 + c]) / 4096 for c in range(3)),
                                    colour, uv))
                self.runs.append((prepared.poly, prepared.image, prepared.params, corners))
        self.fit_textures()

    def fit_textures(self):
        steps = {}
        for _, image, _, corners in self.runs:
            for i in range(0, len(corners) if image else 0, 3):
                points = [on_screen(c[0], self.camera) for c in corners[i:i + 3]]
                step = None if None in points else texel_steps([(p, c[2]) for p, c in zip(points, corners[i:i + 3])])
                if step:
                    steps.setdefault(id(image), []).append(step)
        small, kept = {}, {}
        for n, (poly, image, params, corners) in enumerate(self.runs):
            if image is None:
                continue
            if id(image) not in small:
                seen = steps.get(id(image), [(1e6, 1e6, 1.0)])
                shrunk = shrink(image, *(halvings(median([(s[k], s[2]) for s in seen]), extent)
                                         for k, extent in enumerate((image.width, image.height))))
                small[id(image)] = kept.setdefault((shrunk.width, shrunk.height, shrunk.texels, shrunk.ramp), shrunk)
            to = small[id(image)]
            self.runs[n] = (poly, to, params, [
                (p, colour, (uv[0] * to.width / image.width, uv[1] * to.height / image.height)) for p, colour, uv in corners])


class Memory:
    """The previews' texture memory and palettes, handed out once."""

    def __init__(self):
        self.texels, self.palettes = 0, []

    def place(self, preview):
        """(the stage's texture bytes, their place, {image: (its part of
        TEXIMAGE_PARAM, PLTT_BASE)}). A stage stays within one bank: the
        other is free for the picture of the last frame, which is held while
        the next scene loads (nds_platform.c, the transition snapshot)."""
        images = {id(i): i for _, i, _, _ in preview.runs if i is not None}.values()
        size = sum(len(i.texels) * (1 if i.ramp else 2) for i in images)
        if self.texels // BANK_BYTES != (self.texels + size - 1) // BANK_BYTES:
            self.texels += -self.texels % BANK_BYTES
        out, words, first = bytearray(), {}, self.texels
        for _, image, _, _ in preview.runs:
            if image is None or id(image) in words:
                continue
            word = (first + len(out)) >> 3
            word |= (int(math.log2(image.width)) - 3) << 20 | (int(math.log2(image.height)) - 3) << 23
            palette = 0
            if image.ramp:
                if image.ramp not in self.palettes:
                    self.palettes.append(image.ramp)
                palette = self.palettes.index(image.ramp)
                word |= FMT_A5I3 << 26
                out += bytes((v << 3) | (v >> 2) for v in image.texels)
            else:
                word |= FMT_DIRECT << 26
                out += struct.pack(f'<{len(image.texels)}H', *image.texels)
            words[id(image)] = word, palette
        out += bytes(-len(out) % ALIGN)
        self.texels += len(out)
        if self.texels > VRAM_BYTES or len(out) > BANK_BYTES:
            raise material.PreviewError('the previews do not fit the texture memory')
        return bytes(out), first, words


def commands(preview, words):
    """(the stage's GX words, the step of its positions in world units)."""
    reach = max(abs(c) for _, _, _, corners in preview.runs for p, _, _ in corners for c in p)
    unit = math.ceil(reach / 32767 * 65536) / 65536
    out, held, last, bound = gx._Stream(), {}, None, None
    for poly, image, params, corners in preview.runs:
        texture, palette = words[id(image)] if image else (0, 0)
        # The coordinates are final: the engine's texture matrix, whoever
        # loaded it last, stays out of them.
        texture |= params & ~material.TEX_TEXCOORD
        if bound != (poly, texture, palette):
            bound = poly, texture, palette
            for op, word in ((0x29, poly), (0x2A, texture), (0x2B, palette), (0x40, 0)):
                out.emit(op, word)
        for point, colour, uv in corners:
            values = [(0x20, colour)]
            if uv is not None:
                s, t = (max(-32768, min(32767, round(c))) for c in uv)
                values.append((0x22, (s & 0xFFFF) | ((t & 0xFFFF) << 16)))
            for op, value in values:
                if held.get(op) != value:
                    out.emit(op, value)
                    held[op] = value
            position = tuple(round(c / unit) for c in point)
            op, args = gx.vertex_command(position, last)
            out.emit(op, *args)
            last = position
    return out.words, unit


def bake(previews):
    """The file for a list of Preview."""
    memory = Memory()
    placed = [memory.place(p) for p in previews]
    ramps = b''.join(struct.pack('<8H', *r) for r in memory.palettes)
    at = HEADER.size + ROW.size * len(previews) + len(ramps)
    if at > HEAD_MAX or len(previews) > ROWS_MAX or previews[0].gkind != 0:
        raise material.PreviewError(f'{len(previews)} stages from ground {previews[0].gkind}, {at} bytes of head: '
                                    'not what the runtime takes')
    at += -at % ALIGN
    rows, spans, word_bytes = [], [], 0
    for p, (textures, place, words) in zip(previews, placed):
        stream, unit = commands(p, words)
        span = textures + struct.pack(f'<{len(stream)}I', *stream)
        span += bytes(-len(span) % ALIGN)
        rows.append(ROW.pack(p.gkind, at, len(textures), place, len(stream), round(unit * 65536), *p.camera.row()))
        spans.append(span)
        at += len(span)
        word_bytes += len(span) - len(textures)
    head = HEADER.pack(MAGIC, VERSION, len(previews), len(ramps), *PROJECTION, word_bytes)
    head += b''.join(rows) + ramps
    return head + bytes(-len(head) % ALIGN) + b''.join(spans)


def source_stage(repo, name):
    """A stage of the source: its descriptor, packet, files and map header."""
    desc = stage._resolve_stage(name)
    resources = {k: stage.load_o2r(repo, s) for k, s in stage._o2r_inputs_from_descriptor(desc).items()}
    text = (repo / 'include/reloc_data.h').read_text(encoding='utf-8')
    symbol = {'dreamland': 'pupupu'}.get(name, name)
    header = re.search(rf'X\(llGR{symbol}MapMapHeader, (0x[0-9a-fA-F]+)\)', text, re.I)
    return desc, stage.generate(repo, name), resources, (resources['stage_map'].file_id, int(header[1], 16))


def donor_stage(repo, row, root):
    """A Remix stage's, from its export (scripts/p5/stage_generate.py)."""
    import stage_generate as donor
    folder = root / row['name']
    info = json.loads((folder / 'stage.json').read_text(encoding='utf-8'))
    pins = json.loads((donor.PINS / f"{row['name']}.json").read_text(encoding='utf-8'))
    name, _ = donor.CNAMES[row['name']]
    header = info['header']['file'], info['header']['offset']
    donor._DONOR_HEADERS[name] = header
    if row.get('owner_scale', 1.0) != 1.0:
        geometry = folder / 'o2r' / f"{info['map_geometry'][0]:04x}"
        donor._SCALED_O2R[str(geometry.resolve())] = donor.owner_scaled(info, folder, float(row['owner_scale']))[0]
    desc = donor.build_descriptor(info, folder, pins)
    packet = donor.trim_dense_vertices(stage.generate(repo, desc))
    resources = {k: stage.load_o2r(repo, stage.InputSpec(e['path'], e['sha256'], e['file_id']))
                 for k, e in desc.o2r_inputs.items()}
    return desc, packet, resources, header


def previews(repo, sss, root):
    """Every offered stage's Preview: the source's nine, or the cells of P5's
    select (scripts/p5/p5_stages.py --sss) with their Remix zooms. Peach's
    Castle is the first: RANDOM has its camera."""
    if sss is None:
        return [Preview(repo, gkind, *arguments(source_stage(repo, name)), SCALES[gkind], 0.0)
                for gkind, name in enumerate(gx.VS_STAGES)]
    sys.path.insert(0, str(repo / 'scripts/p5'))
    import p5_stages
    rows = {r['gkind']: r for r in json.loads((repo / 'scripts/p5/stages.json').read_text(encoding='utf-8'))['stages']}
    out = []
    for cell in json.loads(sss.read_text(encoding='utf-8'))['cells']:
        gkind, row = cell['gkind'], rows.get(cell['gkind'])
        if cell['locked'] or cell['token'] == 'RANDOM':
            continue
        if row is None:
            made = source_stage(repo, gx.VS_STAGES[gkind])
        elif row['source'] == 'vanilla':
            made = source_stage(repo, row['descriptor'])
        else:
            made = donor_stage(repo, row, root)
        out.append(Preview(repo, gkind, *arguments(made), cell.get('zoom') or SCALES[gkind],
                           round(p5_stages.preview_lift(), 1)))
    return sorted(out, key=lambda p: p.gkind != 0)


def arguments(made):
    desc, packet, resources, header = made
    return packet, desc, resources, header


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--sss', type=Path, help="P5's select (sss.json)")
    parser.add_argument('--stages-root', type=Path, help="the Remix stages' export")
    args = parser.parse_args()
    baked = previews(stage._paths.REPO_ROOT, args.sss, args.stages_root)
    data = bake(baked)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    print(f'STAGE_PREVIEWS stages={len(baked)} bytes={len(data)} '
          f"triangles={sum(len(r[3]) for p in baked for r in p.runs) // 3}")


if __name__ == '__main__':
    main()
