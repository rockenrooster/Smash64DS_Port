"""Link's bomb, the Bob-omb and the hammer flash before their time is up, in the source's colours.

Their lists mix the colour of the item's animation in with the second cycle of the combiner, (ENV - COMBINED) * ENV_ALPHA
+ COMBINED (it/itdisplay.c:236-315; the colours: gm/gmcolscripts.c). Until 25 December 2026 our emitter was given that
colour and did nothing with it: no item ever warned. Now it draws the same triangles a second time, plain, translucent
and only where the depth is their own. The emitter is compiled here as it is, over stubs that write down what it sends.

Dedede's Waddle Doo blinks in the same way before its beam (colour animations 7 and 0x2A), and is drawn as an entry part
(nds_renderer_native_entry_parts.c), which had neither the colour nor the second pass."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
EMIT = ROOT / 'src/nds/nds_native_item_wave1_emit.exec.inc'
PARTS = ROOT / 'src/nds/nds_renderer_native_entry_parts.c'
ADAPTER = ROOT / 'src/port/renderer_adapter_entry_parts.c'
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function
DECOMP = ROOT / 'decomp/BattleShip-main/decomp/src'
STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef int16_t v16; typedef uint32_t u32; typedef int32_t s32; typedef int32_t sb32;
#define TRUE 1
#define FALSE 0
#define NDS_RENDERER_HW_TRIANGLES 1
#define NDS_FIGHTER_PACKET_DMA_WAIT() ((void)0)
#define NDS_RENDERER_CCMUX_COMBINED 0u
#define NDS_RENDERER_CCMUX_ENVIRONMENT 5u
#define NDS_RENDERER_CCMUX_ENV_ALPHA 12u
#define NDS_POLY_DEPTH_EQUAL (1u << 14)
#define POLY_ALPHA(n) ((u32)(n) << 16)
#define POLY_ID(n) ((u32)(n) << 24)
#define POLY_CULL_NONE (3u << 6)
#define RGB15(r, g, b) ((u32)(r) | ((u32)(g) << 5) | ((u32)(b) << 10))
#define TEXTURE_PACK(s, t) (((u32)(s) & 0xffffu) | ((u32)(t) << 16))
#define NDS_GX_CMD_COLOR 0x20
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct { const NDSRendererMatrix20p12 *initial_projection, *initial_modelview; } NDSRendererConfig;
typedef struct { u32 uls, ult; } NDSRendererTileState;
typedef struct { u32 texture_combine_count, texture_combine_w0, texture_combine_w1, env_color, prim_color, texture_image, two_cycles, alpha, textured;
                 NDSRendererTileState texture_tiles[1]; u32 texture_scale_s, texture_scale_t;
                 u32 hardware_triangle_count, hardware_vertex_count, hardware_zbuffer_triangle_count; } NDSRendererStats;
typedef struct { s16 x, y, z, s, t; u8 r, g, b, a; } NDSRendererInputVertex;
typedef struct { int none; } NDSRendererTraversalState;
typedef struct { u32 key; } NDSRendererOwnerTextureMemo;
static struct { u32 calls, faded, open; } sNdsListRecording;
static u32 sNdsRendererHardwareBoundTextureName = 3u, sNdsRendererHardwareMatrixMode, sNdsRendererHardwareSubmitted;
static u32 generations, number = 8u;
#define ndsRendererNextMatrixGeneration() (++generations)
static u32 ndsRendererNextPolyId(void) { return number++; }
#define ndsRendererOwnerTexMemoKeyMatches(way, id, stats) ((void)(way), (void)(id), 1)
#define ndsRendererHardwareUseTexture(stats) ((stats)->textured)
typedef struct { u32 texFormat; } gl_texture_data;
static gl_texture_data picture;
static void *pictures[4] = { &picture, &picture, &picture, &picture };
static struct { struct { void **data; } texturePtrs; } glGlobalData = { { pictures } };
#define NDS_FTR_CARVE_IS_NAME(name) 0
#define NDS_RENDERER_POLY_ID_MASK 63u
#define ndsRendererTextureIsSoft(format) ((format) != 0u)
static u32 sNdsRendererHardwareSoftEdges, asked;
#define ndsRendererHardwareBindTextureOwnerMemo(a, b, c, d, e) ((void)(a), (void)(b), asked = sNdsRendererHardwareSoftEdges, 1)
#define ndsRendererHardwareColorSource(stats) 0u
#define ndsRendererHardwareUseMaterialColor(stats) FALSE
#define ndsRendererHardwareUseVertexColor(stats) TRUE
#define ndsRendererHardwareUseSecondCycle(stats) ((stats)->two_cycles)
#define ndsRendererHardwareAlpha(stats, vertex) ((void)(vertex), (stats)->alpha)
#define ndsRendererActiveTextureTile(stats) 0u
#define ndsRendererHardwareTextureFilterOffset(stats) 0
#define ndsRendererHardwareVertexCoord(v, scale) ((v16)(v))
#define ndsRendererHardwarePackedVertexColor(stats, v, m, um, uv, c, cv, mod) RGB15((v)->r >> 3, (v)->g >> 3, (v)->b >> 3)
#define ndsRendererHardwareTexCoord(v, scale, origin, offset) (v)
#define ndsRendererHardwarePolyFmt(stats, alpha) (POLY_CULL_NONE | POLY_ALPHA(alpha) | POLY_ID((stats)->texture_combine_count & 63u))
#define ndsRendererHardwareEndBatch() ((void)0)
#define ndsRendererProfileRecordHardwareTriangle() ((void)0)
static u32 sent_generation;
#define ndsRendererLoadHardwareSplitMatrices(p, m, g) (sent_generation = (g))
#define ndsRendererHardwareBeginTriangleBatch(stats, textured, name, format, mode, g) \
    printf("batch %u %u %u %u %u %u", (u32)(textured), (format) >> 16 & 31u, (format) >> 24 & 63u, (format) >> 14 & 1u, (format) >> 6 & 3u, sent_generation)
static void ndsGxsCorner(u32 color, u32 tex, u32 xy, u32 z) { (void)tex; printf(" %u:%u:%u", color, xy, z); }
static void ndsGxsCornerOne(u32 command, u32 color, u32 xy, u32 z) { assert(command == NDS_GX_CMD_COLOR); printf(" %u:%u:%u", color, xy, z); }
#define ndsRendererListRecordEmit(i, corners, triangles, textured, format, colors, tex, xy, z, stats) printf(" kept %u", (u32)(format))
'''
MAIN = r'''
int main(int argc, char **argv)
{
    static const s16 verts[20] = { 10, 20, 1, 0, 0, -10, 20, 2, 32, 0, -10, -20, 3, 32, 32, 10, -20, 4, 0, 32 };
    static const u32 colors[4] = { 0xffffffffu, 0x808080ffu, 0x404040ffu, 0xc0c0c0ffu };
    static const u16 indices[6] = { 0, 1, 2, 0, 2, 3 };
    static NDSRendererMatrix20p12 m; const NDSRendererConfig config = { &m, &m };
    NDSRendererStats stats = { .texture_combine_count = 1u, .texture_scale_s = 1u };
    NDSRendererTraversalState state = { 0 };
    volatile u32 step = 0u, alpha = 0u;

    (void)argc;
    stats.texture_combine_w0 = strtoul(argv[1], NULL, 16); stats.texture_combine_w1 = strtoul(argv[2], NULL, 16);
    stats.env_color = strtoul(argv[3], NULL, 16); stats.two_cycles = atoi(argv[4]); stats.alpha = atoi(argv[5]); stats.textured = atoi(argv[6]);
    sNdsListRecording.open = atoi(argv[7]); picture.texFormat = atoi(argv[8]);
    assert(ndsNativeItemWave1Emit(verts, colors, indices, 4u, 2u, 6u, &config, &stats, &state, &step, &alpha) != FALSE);
    /* The item asks for its picture's soft edges, and nobody after it does. */
    assert(asked == stats.textured && sNdsRendererHardwareSoftEdges == 0u);
    printf("\n%u %u\n", stats.hardware_triangle_count, stats.hardware_zbuffer_triangle_count);
    return 0;
}
'''
# The combiners of the items' lists: file 86 at 0x3338 (the Bob-omb), 0x2620 and 0x2700 (the hammer's two parts),
# file 353 at 0x1720 (Link's bomb).
LISTS = {'Bob-omb': ('fc127eac', 'f0fff238', 1), 'hammer': ('fc127eac', 'f0fff238', 1), "the hammer's plain part": ('fcfffeac', 'f0fe7838', 0),
         "Link's bomb": ('fc127eac', 'f0fff238', 1)}


@pytest.fixture(scope='module')
def draw(tmp_path_factory):
    folder = tmp_path_factory.mktemp('flash')
    text = EMIT.read_text(encoding='utf-8')
    (folder / 'flash.c').write_text(STUB + text + MAIN, encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', folder / 'flash.c', '-o', folder / 'flash.exe'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]

    def run(w0, w1, env, two_cycles=1, alpha=31, textured=1, kept=0, soft=0):
        ran = subprocess.run([folder / 'flash.exe', w0, w1, f'{env:08x}', *map(str, (two_cycles, alpha, textured, kept, soft))], capture_output=True, text=True)
        assert ran.returncode == 0, ran.stderr
        out = []
        for part in ran.stdout.split('\n')[0].split('batch ')[1:]:
            kept_as = re.search(r' kept (\d+)', part)
            head = part.split(' kept')[0].split()
            out.append(dict(zip(('textured', 'alpha', 'number', 'equal', 'cull', 'generation'), map(int, head[:6])),
                            corners=[tuple(map(int, c.split(':'))) for c in head[6:]], kept=kept_as and int(kept_as[1])))
        return out, ran.stdout.split('\n')[1]
    return run


def source_colours():
    """Every colour the three scripts set, with its alpha."""
    text = (DECOMP / 'gm/gmcolscripts.c').read_text(encoding='utf-8')
    found = set()
    for name in ('BombHeiCritical', 'HammerEnd', 'LinkBombCritical'):
        script = re.search(r'dGMColScriptsItem' + name + r'\[.*?\n\};', text, re.S)[0]
        for values in re.findall(r'SetColor1\((.*?)\)', script):
            found.add(tuple(int(v, 0) for v in values.split(',')))
    assert found == {(0xff, 0xff, 0, 0x8c), (0x80, 0, 0, 0x8c)}
    return sorted(found)


@pytest.mark.parametrize('item', LISTS)
def test_the_flash_is_mixed_in(draw, item):
    w0, w1, textured = LISTS[item]
    for r, g, b, a in source_colours():
        plain, _ = draw(w0, w1, 0, textured=textured)
        batches, counted = draw(w0, w1, r << 24 | g << 16 | b << 8 | a, textured=textured)
        assert len(plain) == 1 and len(batches) == 2
        own, flash = batches
        assert own['corners'] == plain[0]['corners'] and own['alpha'] == 31 and own['equal'] == 0
        assert flash['textured'] == 0 and flash['equal'] == 1 and flash['cull'] == own['cull']
        assert flash['generation'] == own['generation'] and [c[1:] for c in flash['corners']] == [c[1:] for c in own['corners']]
        assert {c[0] for c in flash['corners']} == {r >> 3 | (g >> 3) << 5 | (b >> 3) << 10}
        assert counted == '4 4'
        # What the blender makes of any colour that is there, against the combiner.
        for there in range(256):
            for colour in (r, g, b):
                source = there + (colour - there) * (a + (a >> 7)) / 256
                ours = (colour * (flash['alpha'] + 1) + there * (31 - flash['alpha'])) / 32
                assert abs(source - ours) < 3


def test_a_number_of_its_own(draw):
    """The DS leaves a translucent pixel out over one of the same number: 0 to 7 and 59 to 63 are taken (nds_renderer_particles.c)."""
    batches, _ = draw(*LISTS["Link's bomb"][:2], 0xffff008c)
    assert batches[1]['number'] == 8


def test_a_picture_with_soft_edges_has_one_too(draw):
    fire = ('fc30fe61', '55fef379', 0xff4714ff)
    assert draw(*fire, two_cycles=0)[0][0]['number'] == 1               # the list's, as before
    soft = draw(*fire, two_cycles=0, soft=1, kept=1)[0][0]
    assert soft['number'] == 8 and soft['kept'] >> 24 & 63 == 8 and soft['alpha'] == 31


def test_a_kept_list_holds_it(draw):
    batches, _ = draw(*LISTS["Link's bomb"][:2], 0xffff008c, kept=1)
    assert [b['kept'] for b in batches] == [31 << 16 | 1 << 24 | 0xc0, 17 << 16 | 8 << 24 | 1 << 14 | 0xc0]


def test_nothing_else_flashes(draw):
    bomb = LISTS["Link's bomb"][:2]
    assert len(draw(*bomb, 0xffff008c, two_cycles=0)[0]) == 1           # an item without a colour animation
    assert len(draw(*bomb, 0xffff0000)[0]) == 1                         # one that is not flashing
    assert len(draw(*bomb, 0xffff008c, alpha=20)[0]) == 1               # a translucent one leaves no depth
    assert len(draw('fcffffff', 'fffe7e38', 0xffff008c)[0]) == 1        # another combiner


def test_no_alpha_is_a_wire_frame(draw):
    """The DS draws alpha 0 as lines and 31 as opaque."""
    seen = set()
    for a in range(256):
        batches, _ = draw(*LISTS["Link's bomb"][:2], 0xffff0000 | a)
        if len(batches) == 2:
            seen.add(batches[1]['alpha'])
            assert abs((batches[1]['alpha'] + 1) / 32 - (a + (a >> 7)) / 256) <= 1 / 32
        else:
            assert a < 12
    assert min(seen) == 1 and max(seen) == 30


# --- the entry parts
PART_STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int16_t s16; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define target(x) noinline
#define NDS_RENDERER_CCMUX_COMBINED 0u
#define NDS_RENDERER_CCMUX_ENVIRONMENT 5u
#define NDS_RENDERER_CCMUX_ENV_ALPHA 12u
#define NDS_RENDERER_HW_WORLD_UNIT_SHIFT 8u
#define NDS_RENDERER_HW_PROJECTED_DEPTH_STEP 1
#define NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK 0xffu
#define NDS_POLY_DEPTH_EQUAL (1u << 14)
#define POLY_ALPHA(n) ((u32)(n) << 16)
#define POLY_ID(n) ((u32)(n) << 24)
#define POLY_CULL_NONE (3u << 6)
#define GL_TRIANGLES 0
#define NDS_ENTRY_EFFECT_UV_INDEX_T u16
#define RGB15(r, g, b) ((u32)(r) | ((u32)(g) << 5) | ((u32)(b) << 10))
#define TEXTURE_PACK(s, t) (((u32)(s) & 0xffffu) | ((u32)(t) << 16))
enum { NDS_GX_CMD_NORMAL = 0x21, NDS_GX_CMD_TEXCOORD = 0x22 };
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct { s16 x, y, z; } NDSEntryEffectPosition;
typedef struct { u32 prim_color, env_color, light1, light2; } NDSEntryPartMaterial;
typedef struct { u8 root_index, group_count, flags, joint, ko_part; } NDSEntryPart;
typedef struct { const NDSEntryPartMaterial *materials; u32 prim_color, env_color, variant, flash; } NDSEntryPartDraw;
typedef struct { u32 texFormat, palette; } gl_texture_data;
static gl_texture_data one_image = { 0x10000u, 0x20u }; static u32 sNdsRendererEntryEffectTextureName[4] = { 1, 1, 1, 1 }, sNdsEntryEffectTextures[4];
static NDSEntryEffectPosition sNdsEntryEffectPositions[6] = { { 1, 2, 3 }, { -4, 5, 6 }, { 7, -8, 9 }, { 10, 11, -12 }, { 13, 14, 15 }, { 16, 17, 18 } };
static u16 sNdsEntryCornerPosition[6] = { 0, 1, 2, 3, 4, 5 }, sNdsEntryCornerColor[6], sNdsEntryCornerS[6], sNdsEntryCornerT[6];
static u32 sNdsEntryEffectNormalWords[1] = { 0x123u }, sNdsEntryEffectS[1], sNdsEntryEffectT[1], number = 7u;
static s32 sNdsRendererHardwareProjectedDepth;
/* Every register that is written, and every corner. */
static struct { char what; u32 value, z; } log[256]; static u32 logged;
static u32 *wrote(char what) { log[logged].what = what; return &log[logged++].value; }
#define GFX_TEX_FORMAT (*wrote('t'))
#define GFX_PAL_FORMAT (*wrote('p'))
#define GFX_POLY_FORMAT (*wrote('f'))
#define GFX_BEGIN (*wrote('b'))
#define GFX_COLOR (*wrote('c'))
#define GFX_DIFFUSE_AMBIENT (*wrote('d'))
static void corner(u32 xy, u32 z) { log[logged].z = z; *wrote('v') = xy; }
#define NDS_GX_VERTEX16(xy, z) corner(xy, z)
#define ndsGxsCornerOne(command, word, xy, z) (*wrote((command) == NDS_GX_CMD_NORMAL ? 'n' : 'u') = (word), corner(xy, z))
#define ndsGxsCornerTwo(command, word, uv, xy, z) (*wrote('n') = (word), *wrote('u') = (uv), corner(xy, z))
static u32 ndsRendererNextPolyId(void) { return ++number; }
#define ndsRendererEntryEffectCornersSelect(i) TRUE
#define ndsRendererEntryPartVariantSlot(i, v) 0u
#define ndsRendererEntryPartImage(name) ((void)(name), &one_image)
#define ndsRendererEntryPartPalette(i) ((i)->palette)
#define ndsRendererEntryKoPalette(k, p, e) 1u
#define ndsRendererEntryRampPalette(t, p, e) 1u
#define ndsRendererEntryEffectDiffuseAmbient(a, b) 0u
#define ndsRendererRoundShiftS32Signed(v, s) (v)
#define ndsRendererHardwareNextProjectedDepth() 0
#define ndsRendererHardwareEnterProjectedForeground() ((void)0)
#define ndsRendererHardwareFighterLoadMatrix4x4(m) ((void)(m))
#define ndsRendererEntryEffectEmitShadedCorners(first, count, color, m, t) ((void)0)
'''
PART_MAIN = r'''
static NDSEntryPartGroup sNdsEntryPartGroups[1];
int main(int argc, char **argv)
{
    /* env, the group's flags, polygon alpha, whether the combiner takes it, halved, joint */
    const NDSEntryPartDraw draw = { NULL, 0u, 0u, 0u, strtoul(argv[1], NULL, 16) };
    NDSEntryPart part = { 0u, 1u, 0u, (u8)atoi(argv[6]), 3u };
    NDSRendererMatrix20p12 painter; u32 i;

    (void)argc;
    sNdsEntryPartGroups[0] = (NDSEntryPartGroup){ .poly_fmt = 0xc0u | POLY_ALPHA(atoi(argv[3])), .color = 0x7fffu, .flags = (u16)strtoul(argv[2], NULL, 16),
        .corner_count = 6u, .material_slot = 0xffu, .halved = atoi(argv[5]), .flashes = atoi(argv[4]) };
    ndsRendererEntryPartGroupsDraw(&part, &draw, &painter);
    for (i = 0u; i < logged; i++) { printf("%c %u %u\n", log[i].what, log[i].value, log[i].z); }
    return 0;
}
'''


@pytest.fixture(scope='module')
def part(tmp_path_factory):
    folder = tmp_path_factory.mktemp('part')
    text, emit = PARTS.read_text(encoding='utf-8'), EMIT.read_text(encoding='utf-8')
    defines = '\n'.join(re.findall(r'^#define NDS_(?:PART_\w+|ENTRY_PART_(?:PRIM|ENV|JOINT_TAKES)) .*$',
                                   text + (ROOT / 'include/nds/nds_renderer.h').read_text(encoding='utf-8'), re.M))
    group = re.search(r'typedef struct NDSEntryPartGroup.*?NDSEntryPartGroup;', text, re.S)[0]
    joint = 'static void ndsRendererEntryPartJointCorners(const NDSEntryPart *p, const NDSEntryPartGroup *g, u32 c) { (void)p; (void)g; (void)c; }'
    own = 'static NDSEntryPartGroup sNdsEntryPartGroups[1];\n#define ndsRendererEntryPartGroups(part) sNdsEntryPartGroups'
    unit = [PART_STUB, defines, group, own, function(emit, 'ndsNativeFlashCombine'), function(emit, 'ndsNativeFlashAlpha'), joint] + [
        function(text, 'ndsRendererEntryPart' + name) for name in ('Corners', 'GroupCorners', 'Flash', 'GroupsDraw')] + [PART_MAIN]
    (folder / 'part.c').write_text('\n'.join(unit), encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', folder / 'part.c', '-o', folder / 'part.exe'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]

    def run(env, flags, alpha=31, flashes=1, halved=0, joint=0):
        ran = subprocess.run([folder / 'part.exe', f'{env:x}', f'{flags:x}', *map(str, (alpha, flashes, halved, joint))], capture_output=True, text=True)
        assert ran.returncode == 0, ran.stderr
        rows = [(r[0], *map(int, r[2:].split())) for r in ran.stdout.split('\n') if r]
        passes = []
        for r in rows:
            if r[0] == 't':
                passes.append([])
            passes[-1].append(r)
        return passes
    return run


@pytest.mark.parametrize('flags', (0x40, 0x240, 0), ids=('a picture', 'lit', 'plain'))
def test_an_entry_part_flashes_too(part, flags):
    corners = lambda p: [r[1:] for r in p if r[0] == 'v']
    value = lambda p, what: next(r[1] for r in p if r[0] == what)
    still, = part(0, flags)
    own, flash = part(0xffff008c, flags)
    assert own == still and len(corners(own)) == 6
    assert corners(flash) == corners(own)                               # the same places to the last bit
    assert {r[0] for r in flash} == set('tpfbcv')                       # no normal, which would light the colour away
    assert {r[0] for r in own} >= {0x40: set('u'), 0x240: set('nu'), 0: set()}[flags]
    assert value(flash, 't') == value(flash, 'p') == 0 and value(flash, 'c') == 31 | 31 << 5
    assert value(flash, 'f') == 0xc0 | 17 << 16 | 1 << 14 | 9 << 24     # its own number: the part has 8


def test_no_other_entry_part_does(part):
    assert len(part(0xffff0000, 0x40)) == 1                             # an item between two flashes
    assert len(part(0xffff008c, 0x40, flashes=0)) == 1                  # another combiner
    assert len(part(0xffff008c, 0x40, alpha=20)) == 1                   # a translucent one leaves no depth
    assert len(part(0xffff008c, 0x40, joint=1)) == 1                    # corners of two matrices ...
    assert len(part(0xffff008c, 0x240, halved=1)) == 1                  # ... and a root half as large: no item has them


def test_the_waddle_doo_has_the_combiner(tmp_path):
    """Its list is file 0x1001's; the words are the Bob-omb's. The emitter and the parts ask the same function."""
    assert 'ndsNativeFlashCombine(combine->a, combine->b)' in function(PARTS.read_text(encoding='utf-8'), 'ndsRendererEntryPartGroup')
    emit = EMIT.read_text(encoding='utf-8')
    (tmp_path / 'c.c').write_text(PART_STUB + function(emit, 'ndsNativeFlashCombine') + r'''
int main(void)
{
    assert(ndsNativeFlashCombine(0xfc127eacu, 0xf0fff238u) != FALSE && ndsNativeFlashCombine(0xfcfffeacu, 0xf0fe7838u) != FALSE);
    assert(ndsNativeFlashCombine(0xfcffffffu, 0xfffe7e38u) == FALSE && ndsNativeFlashCombine(0xfc30fe61u, 0x55fef379u) == FALSE);
    return 0;
}''', encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    subprocess.run([cc, '-std=gnu11', '-w', tmp_path / 'c.c', '-o', tmp_path / 'c.exe'], check=True)
    subprocess.run([tmp_path / 'c.exe'], check=True)


def test_an_items_colour_reaches_its_parts(tmp_path):
    """Only an item's, and only one whose display proc has set it (itDisplayColAnimOPA)."""
    text = ADAPTER.read_text(encoding='utf-8')
    assert re.findall(r'ndsFxSeeds\((.*?)\);', text) == ['&draw, tree->root->parent_gobj', '&draw, call->dobj->parent_gobj', '&draw, NULL']
    (tmp_path / 's.c').write_text(r'''
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
typedef uint32_t u32;
#define FALSE 0
enum { nGCCommonKindFighter = 1000, nGCCommonKindEffect = 1011, nGCCommonKindWeapon = 1012, nGCCommonKindItem = 1013 };
typedef struct { u32 id; } GObj;
typedef struct { u32 prim_color, env_color, flash; const signed char *light; } NDSEntryPartDraw;
static struct { struct { signed char dir[3]; } l; } sNdsFighterDisplayCurrentLight;
static u32 sNdsRendererAdapterEffectSubmitActive = 1u, sNdsRendererAdapterEffectColorMask = 3u;
static u32 sNdsRendererAdapterEffectPrimColor = 0x11111111u, sNdsRendererAdapterEffectEnvColor = 0x22222222u;
static u32 sNdsRendererAdapterItemColorMask[4], sNdsRendererAdapterItemEnvColor[4] = { 0x0000005au, 0x33333333u };
''' + function(text, 'ndsFxSeeds') + r'''
int main(void)
{
    const GObj item = { nGCCommonKindItem }, effect = { nGCCommonKindEffect }, weapon = { nGCCommonKindWeapon };
    const GObj *const others[4] = { NULL, &effect, &weapon, &item };
    NDSEntryPartDraw draw; u32 i;

    for (i = 0u; i < 4u; i++) {
        sNdsRendererAdapterItemColorMask[0] = (i < 3u) ? 2u : 1u;       /* the colour of the item drawn before */
        draw.flash = 7u; ndsFxSeeds(&draw, others[i]); assert(draw.flash == 0u && draw.env_color == 0x22222222u);
    }
    sNdsRendererAdapterItemColorMask[0] = 2u; ndsFxSeeds(&draw, &item); assert(draw.flash == 0x5au);
    return 0;
}''', encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    subprocess.run([cc, '-std=gnu11', '-w', tmp_path / 's.c', '-o', tmp_path / 's.exe'], check=True)
    subprocess.run([tmp_path / 's.exe'], check=True)
