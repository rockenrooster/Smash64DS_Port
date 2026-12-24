"""The hit effects that are one quad each: their images, sheets and corners against the source's files and matrices.

include/nds/nds_effect_quads.h names by offset where the orb, the sparks, the small shock and the fire spark lie in
EFCommonEffects1 and 2, makes three 16-colour sheets of them, and turns a quad as the source's DObj matrices do. The table
is held against the files' own display lists, sprite tables and corners; the C is compiled and its sheets and sides are
held against a decode of the source's texels and the source's float matrices."""
import hashlib
import math
import random
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts/stages'), str(ROOT / 'scripts')]
import generate_nds_native_stage as stage  # noqa: E402

HEADER = ROOT / 'include/nds/nds_effect_quads.h'
FILES = {83: 'EFCommonEffects1', 84: 'EFCommonEffects2'}
# Each kind's display list, corners and MObj table in its file, and the DObj it hangs from (efmanager.c's descriptors).
SOURCE = {'orb': (83, 0x7e80, None), 'spark': (83, 0x8fa0, 0x8ec0), 'shock': (84, 0x1500, 0x1428), 'fire': (84, 0x1f78, 0x1ea0)}
KINDS = list(SOURCE)
MAIN = r'''
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#define BINARY(f) _setmode(_fileno(f), _O_BINARY)
#else
#define BINARY(f) (void)(f)
#endif
#define FALSE 0
#define TRUE 1
#include <nds/nds_effect_quads.h>
static u8 files[2][65536], sheet[16384];
int main(int argc, char **argv)
{
    unsigned i, k;
    u16 palette[16];
    s32 in[13];     /* kind, image, two DObjs' sine, cosine, scale x, y; from the eye to the quad */
    BINARY(stdin); BINARY(stdout);
    for (i = 0; i < 2; i++) { FILE *f = fopen(argv[argc - 2 + i], "rb"); if ((f == NULL) || (fread(files[i], 1, sizeof(files[i]), f) == 0)) return 1; fclose(f); }
    for (i = 0; i < NDS_EFFECT_SHEETS; i++)
    {
        memset(sheet, 0, sizeof(sheet));
        ndsEffectSheetPalette(i, files[i == NDS_EFFECT_SHEET_FIRE], palette);
        for (k = 0; k < nNDSEffectQuadKindNum; k++)
            if (dNDSEffectQuads[k].sheet == i) ndsEffectSheetDraw(k, files[dNDSEffectQuads[k].file - NDS_EFFECT_FILE1], sheet);
        fwrite(palette, 2, 16, stdout);
        fwrite(sheet, 1, dNDSEffectSheets[i].width * dNDSEffectSheets[i].height / 2, stdout);
    }
    for (k = 0; k < nNDSEffectQuadKindNum; k++)
        fwrite(&dNDSEffectQuads[k], sizeof(dNDSEffectQuads[k]), 1, stdout);
    while (fread(in, 4, 13, stdin) == 13)
    {
        NDSEffectQuadAxes axes = { { 4096, 0 }, { 0, 4096 } };
        NDSEffectQuad quad;
        s32 basis[2][3] = { { 0 } };
        s32 out[13];
        s32 sight[3] = { in[10] >> 8, in[11] >> 8, in[12] >> 8 };
        memcpy(quad.center_q8, in + 10, 12);
        if (ndsEffectQuadFacing(sight, basis) == FALSE) return 2;
        ndsEffectQuadTurn(&axes, in[2], in[3], in[4], in[5]);
        ndsEffectQuadTurn(&axes, in[6], in[7], in[8], in[9]);
        ndsEffectQuadShape(&quad, in[0], in[1], &axes, (const s32 (*)[3])basis);
        memcpy(out, quad.right_q8, 12); memcpy(out + 3, quad.up_q8, 12); memcpy(out + 6, quad.center_q8, 12);
        out[9] = quad.x; out[10] = quad.y; out[11] = quad.width; out[12] = quad.height;
        fwrite(out, 4, 13, stdout);
    }
    return 0;
}
'''


def load(file):
    path = f'decomp/BattleShip-main/BattleShip_o2r/reloc_effects/{FILES[file]}'
    return stage.load_o2r(ROOT, stage.InputSpec(path, hashlib.sha256((ROOT / path).read_bytes()).hexdigest(), file))


MODEL = {file: load(file) for file in FILES}


def words(model, at, count):
    return struct.unpack_from(f'>{count}I', model.payload, at)


def source_of(kind):
    """What the kind's own display list and MObj say: file, palette offset (none: IA16), image offsets, size, corners."""
    file, at, mobj = SOURCE[kind]
    model, targets, corners = MODEL[file], [], []
    pointer = lambda slot: model.pointer_at(slot).offset
    while True:
        w0, w1 = words(model, at, 2)
        if w0 >> 24 == 0xfd:
            targets.append(pointer(at + 4))
        if w0 >> 24 == 0x01:
            corners = [struct.unpack_from('>hhhHhhBBBB', model.payload, pointer(at + 4) + 16 * i) for i in range(4)]
        if w0 >> 24 == 0xfc:
            assert (w0, w1) == (0xfc121824, 0xff33ffff)     # the texel times the corner's colour, nothing else
        if w0 >> 24 == 0xdf:
            break
        at += 8
    if mobj is None:                                        # the orb's list names its palette and its one image
        palette, *images = targets
        size = (8, 8)
    else:                                                   # a tree's first entry is its bare root's
        sub = pointer(pointer(mobj if model.pointer_at(mobj) else mobj + 4))
        table = pointer(sub + 4)
        images = [pointer(slot) for slot in range(table, sub, 4)]
        size = struct.unpack_from('>HH', model.payload, sub + 0xc)
        palette = targets[0] if targets else None
    return dict(file=file, palette=palette, images=images, size=size, corners=corners)


def rgb5(model, at):
    v, = struct.unpack_from('>H', model.payload, at)
    return (v >> 11, v >> 6 & 31, v >> 1 & 31) if v & 1 else None


def texel(kind, got, image, x, y):
    """The source's texel, (r, g, b) of five bits each or None where it is clear."""
    model = MODEL[got['file']]
    if kind == 'shock':
        grey, alpha = model.payload[image + (y * got['size'][0] + x) * 2:][:2]
        assert alpha in (0, 255)
        return (grey / 255 * 31,) * 3 if alpha else None
    line = 8 if kind == 'orb' else got['size'][0] // 2
    pair = model.payload[image + y * line + x // 2]
    return rgb5(model, got['palette'] + 2 * (pair >> 4 if x % 2 == 0 else pair & 15))


def run(tmp_path, blob=b''):
    c, exe = tmp_path / 'quads.c', tmp_path / 'quads.exe'
    c.write_text(MAIN)
    subprocess.run(['gcc', '-O1', '-Wall', '-Wextra', '-Werror', '-std=gnu11', '-I', str(ROOT / 'include'), str(c), '-o', str(exe)], check=True)
    files = []
    for file, model in MODEL.items():                       # as the port keeps a file: every word's bytes turned round
        raw = bytes(model.payload) + bytes(-len(model.payload) % 4)
        files.append(tmp_path / f'{file}.bin')
        files[-1].write_bytes(b''.join(raw[i:i + 4][::-1] for i in range(0, len(raw), 4)))
    out = subprocess.run([str(exe), *map(str, files)], input=blob, capture_output=True, check=True).stdout
    sheets, at = [], 0
    for width, height in SIZES:
        colors = struct.unpack_from('<16H', out, at)
        body = out[at + 32:at + 32 + width * height // 2]
        at += 32 + width * height // 2
        sheets.append((width, height, colors, lambda x, y, b=body, w=width: b[(y * w + x) // 2] >> (4 * (x % 2)) & 15))
    descs = [dict(zip(('sheet', 'file', 'images', 'line', 'x', 'y', 'width', 'height', 'shift', 'hw', 'hh', 'middle'),
                      struct.unpack_from('<12B', out, at + 26 * i)), image=struct.unpack_from('<7H', out, at + 26 * i + 12)) for i in range(4)]
    return sheets, descs, out[at + 26 * 4:]


SIZES = [tuple(int(v) for v in m) for m in re.findall(r'\{ (\d+)u, (\d+)u, 0x\w+u \}', HEADER.read_text())]


def test_the_table_is_the_files(tmp_path):
    sheets, descs, _ = run(tmp_path)
    palettes = [int(v, 16) for v in re.findall(r'\{ \d+u, \d+u, (0x\w+)u \}', HEADER.read_text())]
    reach = {83: 0, 84: 0}
    for kind, desc in zip(KINDS, descs):
        got = source_of(kind)
        assert desc['file'] == got['file'] and (desc['width'], desc['height']) == got['size']
        assert list(desc['image'][:desc['images']]) == got['images'] and not any(desc['image'][desc['images']:])
        assert got['palette'] == (None if kind == 'shock' else palettes[desc['sheet']])
        xs, ys = sorted({c[0] for c in got['corners']}), sorted({c[1] for c in got['corners']})
        assert xs == [-desc['hw'], desc['hw']] and ys == [desc['middle'] - desc['hh'], desc['middle'] + desc['hh']]
        for x, y, z, _, s, t, *color in got['corners']:     # the first column at -x, the first row at the lowest y, no tint
            assert z == 0 and min(color) >= 254
            assert (s / 32, t / 32) == (0 if x < 0 else got['size'][0], 0 if y == ys[0] else got['size'][1])
        reach[desc['file']] = max(reach[desc['file']], max(got['images']) + desc['line'] * desc['height'])
    limits = [int(v, 16) for v in re.findall(r'#define NDS_EFFECT_FILE\d_BYTES (0x\w+)u', HEADER.read_text())]
    assert limits == [reach[83], reach[84]]


def test_the_sheets_show_the_sources_texels(tmp_path):
    sheets, descs, _ = run(tmp_path)
    taken = set()
    for kind, desc in zip(KINDS, descs):
        got, (width, height, colors, at) = source_of(kind), sheets[desc['sheet']]
        for i, image in enumerate(got['images']):
            x0 = desc['x'] + (i & ((1 << desc['shift']) - 1)) * desc['width']
            y0 = desc['y'] + (i >> desc['shift']) * desc['height']
            for y in range(desc['height']):
                for x in range(desc['width']):
                    cell = (desc['sheet'], x0 + x, y0 + y)
                    assert x0 + x < width and y0 + y < height and cell not in taken
                    taken.add(cell)
                    index, want = at(x0 + x, y0 + y), texel(kind, got, image, x, y)
                    assert (index == 0) == (want is None), (kind, i, x, y)     # colour 0 is the clear one
                    if want is not None:
                        have = (colors[index] & 31, colors[index] >> 5 & 31, colors[index] >> 10 & 31)
                        assert max(abs(a - b) for a, b in zip(have, want)) <= (2.5 if kind == 'shock' else 0), (kind, i, x, y, have, want)
    for number, (width, height, _, at) in enumerate(sheets):
        assert not any(at(x, y) for y in range(height) for x in range(width) if (number, x, y) not in taken)


def test_a_quad_stands_as_the_sources_matrices_put_it(tmp_path):
    """v * child * root * plane: each DObj's rows are scale x (cos, sin) and scale y (-sin, cos) (lbCommonMatrixRotSca), the
    plane's are matrix kind 0x28's (sys/objdisplay.c), which face the eye. In the numbers of a battle: up to 9,000 units from
    the eye, scales up to an orb's 5."""
    rng = random.Random(5)
    cases, blob = [], b''
    for _ in range(4000):
        kind = rng.randrange(4)
        dobjs = [(rng.uniform(-7, 7), rng.uniform(0.01, 5), rng.uniform(0.01, 5)) for _ in range(2)]
        sight = [rng.uniform(-4000, 4000), rng.uniform(-4000, 4000), rng.uniform(-9000, -1000)]
        image = rng.randrange(9)
        cases.append((kind, image, dobjs, sight))
        ints = [kind, image]
        for turn, sx, sy in dobjs:
            ints += [round(math.sin(turn) * 32768), round(math.cos(turn) * 32768), round(sx * 4096), round(sy * 4096)]
        blob += struct.pack('<13i', *ints, *(round(v * 256) for v in sight))
    _, descs, out = run(tmp_path, blob)
    assert len(out) == 52 * len(cases)
    for n, (kind, image, dobjs, sight) in enumerate(cases):
        have = struct.unpack_from('<13i', out, 52 * n)
        desc, length = descs[kind], math.hypot(*sight)
        x, y, z = (v / length for v in sight)
        flat = math.hypot(x, z)
        plane = ((-z / flat, 0, x / flat), (-y * x / flat, flat, -y * z / flat))
        def place(corner):
            v = corner
            for turn, sx, sy in reversed(dobjs):            # the child first
                v = (v[0] * sx * math.cos(turn) - v[1] * sy * math.sin(turn), v[0] * sx * math.sin(turn) + v[1] * sy * math.cos(turn))
            return [v[0] * plane[0][i] + v[1] * plane[1][i] for i in range(3)]
        for at, corner, base in ((0, (desc['hw'], 0), (0, 0, 0)), (3, (0, desc['hh']), (0, 0, 0)), (6, (0, desc['middle']), sight)):
            want = [v + b for v, b in zip(place(corner), base)]
            size = max(1.0, math.hypot(*place(corner)))
            assert max(abs(have[at + i] / 256 - want[i]) for i in range(3)) < 0.004 * size + 0.2, (kind, dobjs, sight)
        at = min(image, desc['images'] - 1)
        assert have[9:] == (desc['x'] + (at & ((1 << desc['shift']) - 1)) * desc['width'], desc['y'] + (at >> desc['shift']) * desc['height'], desc['width'], desc['height'])


def test_a_pass_that_compares_no_depth_draws_in_front():
    """efdisplay.c's CLD and plain XLU displays compare no Z, and with them the quads. lbParticleDrawTextures says so to the
    renderer, and the batch's opening has to ask: for eleven weeks nothing did, and sparks stayed hidden in the bodies."""
    text = {name: (ROOT / name).read_text(encoding='utf-8') for name in
            ('src/import/battleship_lbparticle.c', 'src/nds/nds_renderer_world_quads.c', 'src/nds/nds_renderer_particles.c')}
    draw = text['src/import/battleship_lbparticle.c']
    draw = draw[draw.index('static void ndsLbParticleDrawTexturesBody('):]
    assert draw.index('ndsRendererSetParticleNoDepth(\n') < draw.index('ndsEffectQuadsSubmit();') < draw.index('ndsParticleDrawLink(&pass')
    opener = text['src/nds/nds_renderer_world_quads.c']
    opener = opener[opener.index('\nndsRendererPrepareWhispyQuadState('):]
    opener = opener[:opener.index('\n}\n')]
    asked = opener.index('if (sNdsRendererParticleNoDepth != FALSE)')
    assert asked < opener.index('ndsRendererParticlePainterProjection(&painter);') < opener.index('glLoadMatrix4x4(&projection_hw);')
