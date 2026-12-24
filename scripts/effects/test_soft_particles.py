"""The particle images at twice their size, made with the N64's filter (QUAD_SOFT_SHEETS).

The filter against its own definition, the sheet the generator writes against the filter, and the look-up
(ndsParticleQuadFrameFor, compiled from the source) over tables in which a frame has a soft row and a coarse one,
with any of the sheets missing: texture memory may refuse a soft sheet, and take it back in a long match."""
import random
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts'), str(ROOT / 'scripts/2d_vfx'), str(ROOT / 'scripts/effects')]
import generate_nds_particle_banks as gen  # noqa: E402
from test_particle_quads import function  # noqa: E402


def test_the_filter_is_the_rdps():
    rng = random.Random(1)
    w, h = 6, 5
    image = [tuple(rng.randrange(256) for _ in range(4)) for _ in range(w * h)]
    at = lambda x, y: image[min(max(y, 0), h - 1) * w + min(max(x, 0), w - 1)]
    near = lambda a, b: all(abs(p - q) < 1e-6 for p, q in zip(a, b))
    mix = lambda a, b, t: [p + (q - p) * t for p, q in zip(a, b)]
    for _ in range(4000):
        x, y, t, u = rng.randrange(-2, w + 1), rng.randrange(-2, h + 1), rng.random(), rng.random()
        take = lambda s, r: gen.three_point(image, w, h, s, r)
        assert near(take(x, y), at(x, y))                                   # a texel is itself,
        assert near(take(x + t, y), mix(at(x, y), at(x + 1, y), t))         # between two it is a line,
        assert near(take(x, y + t), mix(at(x, y), at(x, y + 1), t))
        assert near(take(x + t, y + 1 - t), mix(at(x, y + 1), at(x + 1, y), t))
        a, b, c = (at(x, y), at(x + 1, y), at(x, y + 1)) if t + u < 1 else (at(x + 1, y + 1), at(x, y + 1), at(x + 1, y))
        p, q = (t, u) if t + u < 1 else (1 - t, 1 - u)                      # and inside it is the plane of three
        assert near(take(x + t, y + u), [a[n] * (1 - p - q) + b[n] * p + c[n] * q for n in range(4)])


def soft():
    """(the atlas of every texture that has a soft cell with one blank sheet before it, the frames by texture)"""
    textures, images = {}, {}
    for stride, bank in ((0, gen.TEXTURE_BANK), (gen.ITEM_QUAD_TEXTURE_STRIDE, gen.ITMANAGER_TEXTURE_BANK)):
        for t in gen.parse_texture_bank(payload := gen.load_o2r_blob(ROOT, *bank)):
            textures[stride + t['id']] = t
            images[stride + t['id']] = [gen.decode_texture_frame(payload, t, f) for f in range(t['frames'])]
    keys = {key for sheet in gen.QUAD_SOFT_SHEETS for users in sheet for key, _ in users}
    size = gen.QUAD_SHEET_BUDGET_BYTES
    quads = {'admitted': [{'texture': k, 'width': 12, 'height': 12, 'source_width': textures[k]['width'],
                           'source_height': textures[k]['height']} for k in sorted(keys)],
             'frames': [{'texture': k, 'frame': f, 'sheet': 0, 'x': 0, 'y': 0, 'w': 12, 'h': 12}
                        for k in sorted(keys) for f in range(len(images[k]))],
             'payload': bytes(size + 64), 'atlas_bytes': size, 'sheets': 1, 'sheet_bytes': size,
             'palette_stride_bytes': 64, 'palette_sheet_entries': [1]}
    return gen.add_soft_sheets(quads, images), images, textures


def test_the_sheet_holds_what_the_filter_shows():
    quads, images, textures = soft()
    assert quads['sheets'] == 1 + len(gen.QUAD_SOFT_SHEETS) and len(quads['payload']) == quads['sheets'] * (gen.QUAD_SHEET_BUDGET_BYTES + 64)
    seen, wanted = {}, sum(len(users) for sheet in gen.QUAD_SOFT_SHEETS for users in sheet)
    for i, row in enumerate(quads['frames']):
        if row['sheet'] == 0:
            continue
        behind = quads['frames'][i + 1]                 # the coarse cell of the same frame comes next
        assert (behind['texture'], behind['frame'], behind['sheet']) == (row['texture'], row['frame'], 0)
        t = textures[row['texture']]
        assert (row['w'], row['h']) == (2 * t['width'], 2 * t['height'])
        table = struct.unpack_from('<8H', quads['payload'], quads['atlas_bytes'] + row['sheet'] * 64)
        want = gen.soft_cell(images[row['texture']][row['frame']], t['width'], t['height'],
                             (row['texture'], row['frame']) in gen.QUAD_SOFT_MIRRORED)
        for n, (r, g, b, a) in enumerate(want):
            at = (row['sheet'] * gen.QUAD_SHEET_BUDGET_BYTES + (row['y'] + n // row['w']) * gen.QUAD_ATLAS_WIDTH + row['x'] + n % row['w'])
            byte = quads['payload'][at]
            assert abs((byte >> 3) / 31 - a / 255) <= 0.5 / 31 + 1e-9
            if a:
                colour = table[byte & 7]
                assert max(abs((colour >> s & 31) / 31 - v / 255) for s, v in ((0, r), (5, g), (10, b))) < 0.1
            assert seen.setdefault(at, (row['x'], row['y'])) == (row['x'], row['y'])    # no two cells on one place
        wanted -= 1
    assert wanted == 0


LOOKUP = r'''
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
typedef uint8_t u8; typedef uint32_t u32;
typedef struct { u8 texture_id, frame, sheet, x, y, width, height; } NDSParticleQuadFrame;
#define NDS_PARTICLE_QUAD_FRAME_COUNT 24u
#define NDS_PARTICLE_QUAD_FIRST_ROW_NONE 0xffu
static NDSParticleQuadFrame gNdsParticleQuadFrames[NDS_PARTICLE_QUAD_FRAME_COUNT];
static u8 gNdsParticleQuadFirstRow[256];
static volatile u32 gNdsParticleQuadResidentSheets;
static const NDSParticleQuadFrame *ndsParticleP4QuadFrame(u32 t, u32 f) { (void)t; (void)f; return NULL; }
%s
int main(void)
{
    u32 q[3]; int i;
    while (fread(gNdsParticleQuadFrames, 7, NDS_PARTICLE_QUAD_FRAME_COUNT, stdin) == NDS_PARTICLE_QUAD_FRAME_COUNT) {
        for (i = 0; i < 256; i++) gNdsParticleQuadFirstRow[i] = 0xff;
        for (i = NDS_PARTICLE_QUAD_FRAME_COUNT; i-- != 0; ) gNdsParticleQuadFirstRow[gNdsParticleQuadFrames[i].texture_id] = (u8)i;
        fread(q, 4, 3, stdin);
        gNdsParticleQuadResidentSheets = q[0];
        const NDSParticleQuadFrame *row = ndsParticleQuadFrameFor(q[1], q[2]);
        i = (row == NULL) ? -1 : (int)(row - gNdsParticleQuadFrames);
        fwrite(&i, 4, 1, stdout);
    }
    return 0;
}
'''


def test_the_lookup_takes_the_soft_row_and_the_coarse_one_without_it(tmp_path):
    source = (ROOT / 'src/import/battleship_lbparticle.c').read_text(encoding='utf-8')
    c, exe = tmp_path / 'lookup.c', tmp_path / 'lookup.exe'
    c.write_text(('#ifdef _WIN32\n#include <fcntl.h>\n#include <io.h>\n#endif\n' + LOOKUP % function(source, 'ndsParticleQuadFrameFor'))
                 .replace('u32 q[3]; int i;', 'u32 q[3]; int i;\n#ifdef _WIN32\n    _setmode(0, _O_BINARY); _setmode(1, _O_BINARY);\n#endif'), encoding='utf-8')
    subprocess.run(['gcc', '-O1', '-Wall', '-Werror', '-Wno-unused-result', '-std=gnu11', str(c), '-o', str(exe)], check=True)
    rng, blob, want, softs = random.Random(2), b'', [], 0
    for _ in range(20000):
        rows = []
        while len(rows) < 24:
            key = (rng.randrange(5), rng.randrange(8))
            if key in [r[:2] for r in rows]:
                continue
            if len(rows) < 23 and rng.random() < 0.4:
                rows.append((*key, rng.randrange(17, 20)))
            rows.append((*key, rng.randrange(17)))
        rows.sort(key=lambda r: r[:2])                  # (stable: the soft one stays before the other of its frame)
        there, texture, frame = rng.getrandbits(20) | rng.getrandbits(20), rng.randrange(6), rng.randrange(9)
        blob += b''.join(bytes((*r, 0, 0, 0, 0)) for r in rows) + struct.pack('<3I', there, texture, frame)
        mine = [i for i, r in enumerate(rows) if r[0] == texture and there >> r[2] & 1]
        same, before = [i for i in mine if rows[i][1] == frame], [i for i in mine if rows[i][1] < frame]
        want.append(same[0] if same else before[-1] if before else -1)
        softs += bool(same) and rows[same[0]][2] >= 17
    out = subprocess.run([str(exe)], input=blob, capture_output=True, check=True).stdout
    assert list(struct.unpack(f'<{len(want)}i', out)) == want and softs > 1000
