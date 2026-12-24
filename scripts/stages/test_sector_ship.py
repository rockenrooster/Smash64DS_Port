"""What Sector Z's Arwing does without on the DS, because nobody can see or ask it.

- Its roll follows a path of its own that lies on a DObj without a matrix (map_dobjs[11]); the source follows the track
  itself when it draws. The place of that DObj is not worked out in the tick (ndsTraIGuideSet).
- The lights at its guns have a size only while it charges and fires. A billboard of no size is left out (ndsFxVanishes).
- Off the picture nothing of it is drawn: a ball around it is held against the camera's sides (ndsFxOutside, run here as the
  console compiles it)."""
import math
import pathlib
import random
import re
import struct
import sys

import pytest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/fighters'))
import test_slope_contour as slope
from test_slope_contour import quiet_faults         # noqa: F401
DECOMP = ROOT / 'decomp/BattleShip-main/decomp/src'
ADAPTER = ROOT / 'src/port/renderer_adapter_entry_parts.c'
CORNERS = ROOT / 'src/nds/nds_entry_effects.generated.inc'
pytestmark = pytest.mark.skipif(not DECOMP.exists(), reason='needs the source tree')
GUIDE, LIGHTS = 11, (2, 3, 4, 5)
# FoxSpecial3's lists in the file's order from 0x1FA0 on, by their commands; the nodes' DLLinks name them.
LISTS = (('0x1FA0_DisplayList', 0x1fa0), ('0x1FA0_post_post', 0x2868), ('0x2920_DisplayList', 0x2920), ('0x2920_post_post', 0x29d0),
         ('0x2920_post_post_post', 0x29f0), ('0x2920_post_post_post_post', 0x2a20), ('0x2920_post_post_post_post_post', 0x2a50),
         ('0x2920_post_post_post_post_post_post', 0x2b00))


def read(path):
    return path.read_text(encoding='utf-8', errors='replace')


def body(text, name):
    """A function's text."""
    return re.search(r'^[^\n;]*\b%s\([^;{]*\)\s*\{.*?^\}' % name, text, re.M | re.S).group(0)


def ship():
    """The model's nodes: how deep, its DLLink's name, place, scale."""
    model = re.search(r'DObjDesc dFoxSpecial3_EntryArwing\[\d+\] = \{(.*?)^\};', read(DECOMP / 'relocData/161_FoxSpecial3.c'), re.M | re.S).group(1)
    nodes = []
    for line in re.findall(r'^\s*\{(.*)\},', model, re.M):
        v = [float(x) for x in re.findall(r'(-?\d+\.\d*(?:e-?\d+)?)f', line)]
        nodes.append((int(re.match(r'\s*(0x\w+)', line).group(1), 16) & 0xf, (re.findall(r'\)(dFox\w+)', line) or [None])[0], v[:3], v[6:9]))
    return nodes[:12]


def scales(path, name):
    """The sizes a script of scales goes through (the words that are floats; a rate is one that is not a size)."""
    script = re.search(r'^u32 %s\[\d+\] = \{(.*?)^\};' % name, read(DECOMP / 'relocData' / path), re.M | re.S).group(1)
    return [struct.unpack('>f', bytes.fromhex(w))[0] for w in re.findall(r'\b0x([0-9A-F]{8})\b', script)]


def test_nobody_reads_the_guide_s_place():
    source = read(DECOMP / 'gr/grcommon/grsector.c')
    follow = body(source, 'func_ovl2_80106730')
    name = re.search(r'DObj \*(\w+) = gGRCommonStruct\.sector\.map_dobjs\[%d\];' % GUIDE, follow).group(1)
    assert set(re.findall(r'\b%s->(\w+)' % name, follow)) == {'anim_wait', 'aobj'}
    # Outside of it the node is only given its animation.
    rest = source.replace(follow, '')
    assert re.findall(r'(\w+)\([^;]*map_dobjs\[%d\]' % GUIDE, rest) == ['grSectorArwingAddAnim']
    assert rest.count(f'map_dobjs[{GUIDE}]') == 1

    basis = body(read(ROOT / 'src/port/renderer_adapter_matrix_math.c'), 'ndsRendererAdapterSectorArwingBasis')
    name = re.search(r'(\w+) = ndsGRSectorArwingMapDObj11\(\);', basis).group(1)
    assert set(re.findall(r'\b%s->(\w+)' % name, basis)) == {'anim_wait', 'aobj'}
    users = [p.name for d in ('src/port', 'src/import', 'src/nds') for p in (ROOT / d).glob('*.c') if 'ndsGRSectorArwingMapDObj11()' in read(p)]
    assert users == ['renderer_adapter_matrix_math.c']
    assert f'ndsTraIGuideSet(gGRCommonStruct.sector.map_dobjs[{GUIDE}]);' in read(ROOT / 'src/import/battleship_grsector_ground.c')


def test_the_lights_are_there_when_they_have_a_size():
    word, = re.findall(r'const u32 least = 0x([0-9a-f]{8})u;', body(read(ADAPTER), 'ndsFxVanishes'))
    least, = struct.unpack('>f', bytes.fromhex(word))
    assert least == 0.5 / 4096
    nodes = ship()
    assert [i for i, n in enumerate(nodes) if max(map(abs, n[3])) < least] == list(LIGHTS)
    # Charging (0x1B84) and firing (0x1B34): either next to nothing or a size that shows.
    for script in ('0x1B84', '0x1B34'):
        sizes = [abs(v) for v in scales('153_StageSectorFile3.c', 'dStageSectorFile3_Sub_' + script)]
        assert max(sizes) == 2.5 and all(v < least / 4 or v > 0.1 for v in sizes)


@pytest.mark.skipif(not CORNERS.exists(), reason='needs the generated packet')
def test_the_ball_holds_the_whole_ship():
    text = read(CORNERS)
    table = lambda name: [[int(v) for v in re.findall(r'-?\b\d+', re.sub(r'0x\w+', lambda m: str(int(m.group(0).rstrip('u'), 16)), row))]
                          for row in re.findall(r'\{([^{}]*)\}', re.search(r'%s\[\w+\] = \{(.*?)^\};' % name, text, re.M | re.S).group(1))]
    position = [int(v) for v in re.findall(r'\b\d+', re.search(r'sNdsEntryEffectCornerPosition\[\w+\] = \{(.*?)^\};', text, re.M | re.S).group(1))]
    points, groups = table('sNdsEntryEffectPositions'), table('sNdsEntryEffectGroups')
    first, last = (int(re.search(r'NDS_ENTRY_EFFECT_%s_ROOT_FIRST (\d+)u' % n, text).group(1)) for n in ('FOX', 'DONKEY'))
    roots = {r[0]: r for r in table('sNdsEntryEffectRoots')[first:last]}
    links = dict(re.findall(r'^DObjDLLink (\w+)\[\d*\] = \{\s*\{ \d, dFoxSpecial3_Joint_(\w+) \}', read(DECOMP / 'relocData/161_FoxSpecial3.c'), re.M))
    lists = dict(LISTS)
    largest = {i: 2.5 for i in LIGHTS}
    for i, script in ((10, 'dFoxSpecial3__2E74__AnimJoint'), (8, 'dFoxSpecial3__2EB4__AnimJoint')):
        largest[i] = max(v for v in scales('161_FoxSpecial3.c', script) if v < 10)
    reach, drawn, above = {}, 0, []
    for i, (depth, link, place, _) in enumerate(ship()):
        above = above[:depth] + [place if depth > 1 else [0, 0, 0]]     # from the hull's middle, node 1's own place
        if link is None:
            continue
        _, group, count = roots[lists[links[link]]]
        at = [sum(p[k] for p in above) for k in range(3)]
        far = max(math.hypot(*points[position[c]]) for g in groups[group:group + count] for c in range(g[0], g[0] + 3 * g[1]))
        reach[i], drawn = math.hypot(*at) + far * largest.get(i, 1.0), drawn + 1
    ball, = re.findall(r'#define NDS_SECTOR_ARWING_REACH (\d+)', read(ROOT / 'src/port/reloc_backend_stage_draw_loop.c'))
    print({i: round(v) for i, v in reach.items()}, 'of', ball)
    assert drawn == 8 and max(reach.values()) + 20 < int(ball) < 1.2 * max(reach.values())


DRIVER = r'''
#include <ssb_types.h>
#include <sys/obj.h>
#include <nds/nds_hwmath_unit.h>
typedef struct { s32 m[4][4]; } Matrix;
typedef struct { Matrix projection; } NDSRendererAdapterCameraCacheEntry;
static NDSRendererAdapterCameraCacheEntry sCamera;
static const NDSRendererAdapterCameraCacheEntry *ndsFxCamera(CObj *cobj) { (void)cobj; return &sCamera; }
@TEXT@
/* A camera's matrix, then places and reaches. */
void balls(const s32 *in, u32 count, u8 *out)
{
    static GObj camera; static CObj cobj;
    u32 i;

    camera.obj = &cobj;
    for (i = 0; i < 16; i++) sCamera.projection.m[i / 4][i % 4] = in[i];
    for (in += 16, i = 0; i < count; i++, in += 4) {
        out[i] = ndsFxOutside(&camera, (const Vec3f *)in, in[3]);
    }
}
'''


def test_a_ball_outside_is_outside(tmp_path):
    if not pathlib.Path(slope.GCC + 'gcc.exe').exists():
        pytest.skip('needs devkitARM')
    text = re.search(r'^static sb32 [^;]*?\bndsFxOutside\(GObj.*?^\}', read(ADAPTER), re.M | re.S).group(0)
    assert text.count('\n}') == 1
    console = slope.Console(*slope.linked(tmp_path, 'balls', {'driver.c': DRIVER.replace('@TEXT@', text)}, (('driver.c', '-mthumb'),)))
    r, outside, inside = random.Random(5), 0, 0
    for _ in range(40):
        # As gmcamera.c has it: a field of 38 degrees, 4 to 3, some way in front of the stage and tilted.
        eye, at = [r.uniform(-3000, 3000), r.uniform(-500, 7000), r.uniform(3000, 12000)], [r.uniform(-4000, 3000), r.uniform(0, 4000), 0]
        ahead = [a - e for a, e in zip(at, eye)]
        n = math.hypot(*ahead)
        ahead = [v / n for v in ahead]
        n = math.hypot(ahead[0], ahead[2])
        right = [-ahead[2] / n, 0, ahead[0] / n]
        up = [right[1] * ahead[2] - right[2] * ahead[1], right[2] * ahead[0] - right[0] * ahead[2], right[0] * ahead[1] - right[1] * ahead[0]]
        high = 1 / math.tan(math.radians(r.choice((38, 38, 20, 60)) / 2))
        wide = high * 3 / 4
        m = [[right[k] * wide, up[k] * high, 0, ahead[k]] for k in range(3)]
        m.append([-sum(m[k][c] * eye[k] for k in range(3)) for c in range(4)])
        words = [round(v * 4096) for row in m for v in row]
        balls, told = [], []
        for _ in range(60):
            place, reach = [r.uniform(-17000, 17000), r.uniform(-3000, 9000), r.uniform(-12000, 9000)], r.choice((1300, 1300, 100, 4000))
            x, y, w = (sum(place[k] * m[k][c] for k in range(3)) + m[3][c] for c in (0, 1, 3))
            # How far past the sides of the picture, in units: what is in it is within none.
            past = max((abs(x) - w) / math.hypot(1, wide), (abs(y) - w) / math.hypot(1, high))
            balls.append(struct.pack('<3fi', *place, reach))
            told.append(past / reach)
        mu = console.mu
        mu.mem_write(slope.IN, struct.pack('<16i', *words) + b''.join(balls))
        for name, v in (('R0', slope.IN), ('R1', len(balls)), ('R2', slope.OUT), ('SP', slope.STACK), ('LR', slope.END)):
            mu.reg_write(getattr(slope.reg, 'UC_ARM_REG_' + name), v)
        mu.emu_start(console.names['balls'] | 1, slope.END)
        for said, past in zip(mu.mem_read(slope.OUT, len(balls)), told):
            assert past > 0.99 if said else past < 1.02
            outside, inside = outside + (said != 0), inside + (said == 0)
    print(outside, 'outside', inside, 'not')
    assert outside > 300 and inside > 300


PRODUCTS = r'''
#include <ssb_types.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#define NDS_RENDERER_ITCM_CODE
#define NDS_RENDERER_DS_MTX_FRAC_BITS 12u
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
@TEXT@
/* x, y and a projection each; the two products behind one another. */
void products(const s32 *in, u32 count, NDSRendererMatrix20p12 *out)
{
    for (; count != 0; count--, in += 18, out += 2) {
        NDSRendererMatrix20p12 scale = { { { in[0] }, { 0, in[1] }, { 0, 0, in[0] }, { 0, 0, 0, 4096 } } };
        ndsMvpScaleRows((const NDSRendererMatrix20p12 *)&in[2], in[0], in[1], &out[0]);
        ndsRendererMtxMul20p12(&scale, (const NDSRendererMatrix20p12 *)&in[2], &out[1]);
    }
}
'''


def test_a_light_s_projection_is_the_full_product(tmp_path):
    """The rows of a scaled billboard's projection are multiplied one by one (ndsMvpScaleRows)."""
    if not pathlib.Path(slope.GCC + 'gcc.exe').exists():
        pytest.skip('needs devkitARM')
    world, core = read(ROOT / 'src/port/renderer_adapter_matrix_world.c'), read(ROOT / 'src/nds/nds_renderer_dl_core.c')
    text = '\n'.join([body(core, n) for n in ('ndsRendererClampS64ToS32', 'ndsRendererRoundShiftS64')] +
                     ['void\n' + re.search(r'^ndsRendererMtxMul20p12\(const.*?^\}', core, re.M | re.S).group(0)] +
                     [body(world, n) for n in ('ndsMvpScaleQ12', 'ndsMvpScaleRows')])
    console = slope.Console(*slope.linked(tmp_path, 'products', {'driver.c': PRODUCTS.replace('@TEXT@', text)}, (('driver.c', '-mthumb'),)))
    r, count = random.Random(9), 400
    number = lambda: r.choice((0, 4096, -4096, r.randrange(-9000, 9000), r.randrange(-(1 << 31), 1 << 31), r.randrange(-(1 << 20), 1 << 20)))
    mu = console.mu
    mu.mem_write(slope.IN, b''.join(struct.pack('<18i', *(number() for _ in range(18))) for _ in range(count)))
    for name, v in (('R0', slope.IN), ('R1', count), ('R2', slope.IN + 0x20000), ('SP', slope.STACK), ('LR', slope.END)):
        mu.reg_write(getattr(slope.reg, 'UC_ARM_REG_' + name), v)
    mu.emu_start(console.names['products'] | 1, slope.END)
    for i in range(count):
        ours, full = (bytes(mu.mem_read(slope.IN + 0x20000 + 64 * (2 * i + k), 64)) for k in (0, 1))
        assert ours == full
