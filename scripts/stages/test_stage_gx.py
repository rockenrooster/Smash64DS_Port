"""Run each compiled stage GX program on a small geometry engine and compare
every corner it submits to the native source tables."""
from dataclasses import replace
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import tempfile

import pytest

import compile_nds_stage_gx as gx

TRIANGLES = {'castle': 136, 'sector': 299, 'jungle': 182, 'zebes': 151,
             'hyrule': 206, 'yoster': 164, 'dreamland': 202,
             'yamabuki': 243, 'inishie': 176,
             'pupupusmall': 124, 'yostersmall': 160, 'metal': 153,
             'zako': 138, 'last': 198, 'bonus3': 325,
             'bonus1_mario': 166, 'bonus1_fox': 172, 'bonus1_donkey': 170,
             'bonus1_samus': 124, 'bonus1_luigi': 154, 'bonus1_link': 182,
             'bonus1_yoshi': 268, 'bonus1_captain': 130, 'bonus1_kirby': 166,
             'bonus1_pikachu': 222, 'bonus1_purin': 174, 'bonus1_ness': 246,
             'bonus2_mario': 291, 'bonus2_fox': 267, 'bonus2_donkey': 304,
             'bonus2_samus': 188, 'bonus2_luigi': 272, 'bonus2_link': 396,
             'bonus2_yoshi': 226, 'bonus2_captain': 365, 'bonus2_kirby': 267,
             'bonus2_pikachu': 305, 'bonus2_purin': 451, 'bonus2_ness': 288}


def s16(value):
    return struct.unpack('<h', struct.pack('<H', value & 0xFFFF))[0]


def run_program(segment, bindings, run_words, patches, words, flows=()):
    """The corners one segment submits: (run, binding, x, y, z, depth step,
    colour, texture coordinate, texture matrix), the position in the engine's
    1/4096 units and the attributes as ('baked', word) or ('patch', dense
    index). A flow's second layer is the run ('second', r); the texture matrix
    is None for the identity, else the word of its shift. A small model of the
    engine: matrix mode, the current matrices as symbols, the stack levels, and
    the position, colour and coordinate registers."""
    first, count, camera_word, depth_word = segment[:4]
    worlds = {row[0]: b for b, row in enumerate(bindings)}
    runs = {word: r for r, word in enumerate(run_words)}
    runs.update({flow[1]: ('second', flow[0]) for flow in flows if first <= flow[1] < first + count})
    patch_at = dict(patches)
    mode, projection, position, levels, texture = None, None, None, {}, None
    at, colour, coordinate, run, begun, corners = None, None, None, None, False, []
    for op, where, args in gx.commands(words[first:first + count]):
        where += first
        if op == 0x10:
            assert args[0] in (0, 1, 2, 3)
            mode = args[0]
        elif op == 0x15 and mode == 3:
            texture, coordinate = None, 'of an older matrix'
        elif op == 0x15:
            assert mode == 0
            projection = 0  # painter depths stepped since the segment's base
        elif op == 0x1C and mode == 3:
            assert texture is None and not any(args)
            texture, coordinate = where, 'of an older matrix'
        elif op == 0x1C:
            assert mode == 0 and args[:2] == (0, 0) and projection is not None
            if where + 2 == depth_word:
                assert args[2] == 0 and projection == 0 and not corners
            else:
                assert depth_word != gx.NO_WORD and args[2] == 0xFFFFFFFF
                projection += 1
        elif op == 0x16:
            assert mode == 1 and where == camera_word and position is None and not any(args)
            position = 'camera'
        elif op == 0x13:
            assert mode == 1 and position is not None and args[0] not in levels
            assert gx.LOWEST_LEVEL <= args[0] <= gx.CAMERA_LEVEL
            assert (args[0] == gx.CAMERA_LEVEL) == (position == 'camera')
            levels[args[0]] = position
        elif op == 0x14:
            assert mode == 1
            position = levels[args[0]]
        elif op == 0x19:
            assert mode == 1 and position == 'camera' and not any(args)
            position = worlds.pop(where)
        elif op == 0x29:
            assert words[where - 1] == 0x402B2A29 and args[0] == 0
            run, begun = runs.pop(where), False
        elif op in (0x2A, 0x2B):
            assert run is not None and args[0] == 0
        elif op == 0x40:
            assert args[0] == 0 and run is not None
            begun = True
        elif op in (0x20, 0x22):
            value = ('patch', patch_at.pop(where)) if where in patch_at else ('baked', args[0])
            if op == 0x20:
                colour = value
            else:
                coordinate = value
        elif op in gx.VERTEX_OPS:
            a, b = s16(args[0]), s16(args[0] >> 16)
            if op == 0x23:
                at = (a, b, s16(args[1]))
            elif op == 0x28:
                delta = [((args[0] >> (10 * i)) & 0x3FF) for i in range(3)]
                at = tuple(p + (d - 1024 if d & 512 else d) for p, d in zip(at, delta))
            else:
                x, y, z = at
                at = {0x25: (a, b, z), 0x26: (a, y, b), 0x27: (x, a, b)}[op]
            assert begun and isinstance(position, int) and projection is not None
            corners.append((run, position) + at + (projection, colour, coordinate, texture))
        else:
            assert op == 0
    assert mode == 2 and texture is None  # what every other owner expects
    return corners, set(worlds.values()), set(runs.values())


@pytest.mark.parametrize('name', gx.STAGES)
def test_program_draws_every_source_corner(name):
    packet = gx.stage.generate(gx.stage._paths.REPO_ROOT, name)
    blob = gx.compile_packet(packet, name)
    header, segments, bindings, runs, patches, words = gx.decode(blob)
    flows = gx.decode_flows(blob)
    assert header[2] == gx.stage.blob_gkind(name) and header[3] == gx.signature(packet)
    # The ground actors with packets of their own come last: a segment a
    # display GObj, a binding and a run a drawable.
    actor_link, drawables, *_ = gx.ACTORS.get(name, (0, (), None))
    counts = (len(packet.segments), len(packet.bindings), len(packet.runs))
    assert header[4:8] == tuple(c + more for c, more in zip(counts, (
        len(drawables), sum(drawables), sum(drawables)))) + (len(drawables),)
    assert header[10] + 4 * len(words) <= gx.body_max(name)
    attributes = gx.vertex_attributes(packet, name)
    # The segments' words follow one another in presentation (link) order, an
    # actor's behind its link's ground layer.
    order = sorted(range(len(segments)), key=lambda i: segments[i][0])
    links = [s.link for s in packet.segments] + [actor_link] * len(drawables)
    assert [(links[i], i) for i in order] == sorted((link, i) for i, link in enumerate(links))
    assert [segments[i][0] for i in order] == [0] + [sum(segments[i][1] for i in order[:n + 1])
                                                    for n in range(len(order) - 1)]
    assert sum(s[1] for s in segments) == len(words)

    submitted, unplaced, undrawn = {}, set(range(len(bindings))), set(range(len(runs)))
    placed_binding_rows = [row for row in bindings if row[0] != gx.NO_WORD]
    assert len({row[0] for row in placed_binding_rows}) == len(placed_binding_rows)
    actor_binding, actor_run = counts[1:]
    for segment_id, segment in enumerate(segments):
        in_segment = lambda word: segment[0] <= word < segment[0] + segment[1]
        corners, no_world, no_run = run_program(
            segment, [row if in_segment(row[0]) else (-1 - b, row[1]) for b, row in enumerate(bindings)],
            [word if in_segment(word) else -1 - r for r, word in enumerate(runs)],
            [p for p in patches if in_segment(p[0])], words, flows)
        unplaced -= set(range(len(bindings))) - no_world
        undrawn -= set(range(len(runs))) - no_run
        if segment_id >= counts[0]:
            count = drawables[segment_id - counts[0]]
            assert segment[3] == gx.NO_WORD and segment[4] * 3 == len(corners)
            assert [c[:2] + tuple(v * bindings[c[1]][1] for v in c[2:5]) + c[5:] for c in corners] == [
                (actor_run + k, actor_binding + k) + position + (0, ('baked', colour), ('baked', uv), None)
                for k in range(count) for position, colour, uv in gx.actor_corners(name)]
            actor_binding, actor_run = actor_binding + count, actor_run + count
            continue
        native = packet.segments[segment_id]
        painter = segment[3] != gx.NO_WORD
        ids = range(native.first_run, native.first_run + native.run_count)
        assert all((packet.runs[r].submit_class == gx.stage.SUBMIT_PROJECTED_NO_Z) == painter for r in ids)
        # A painter triangle's depth is one nearer than the one before it,
        # from the segment's first; its three corners share it.
        assert [c[5] for c in corners] == [(i // 3 + 1 if painter else 0) for i in range(len(corners))]
        assert segment[4] * 3 == len(corners) and segment[5] == 0
        # A flow's second layer comes right behind its first and is the same
        # triangles; each has a texture matrix of its own, and no other run one.
        drawn = list(dict.fromkeys(c[0] for c in corners))
        for run, _, shifts, *_ in flows:
            if run in ids:
                assert drawn.pop(drawn.index(run) + 1) == ('second', run)
                layers = [[c for c in corners if c[0] == r] for r in (run, ('second', run))]
                assert [{c[8] for c in layer} for layer in layers] == [{shifts[0]}, {shifts[1]}]
                assert [c[1:5] + c[6:8] for c in layers[0]] == [c[1:5] + c[6:8] for c in layers[1]]
        assert all(c[8] is None for c in corners if c[0] in ids and c[0] not in [flow[0] for flow in flows])
        heads = packet.binding_heads
        assert drawn == (sorted(ids, key=lambda r: ((0, 2, 1, 3).index(heads[packet.runs[r].binding_index]), r))
                         if heads else list(ids))
        for corner in corners:
            submitted.setdefault(corner[0], []).append(corner)
    assert not unplaced - {b for b, row in enumerate(bindings) if row[0] == gx.NO_WORD}
    assert not undrawn

    triangles = 0
    for index, run in enumerate(packet.runs):
        indices = packet.corners[run.first_corner:run.first_corner + run.triangle_count * 3]
        vertices = [packet.vertices[i] for i in indices]
        shifts = [gx.stage.stage_vertex_coordinate_shift(v) for v in vertices]
        assert len(submitted[index]) == len(vertices)
        for i, (corner, dense, v) in enumerate(zip(submitted[index], indices, vertices)):
            t = i - i % 3
            if run.submit_class == gx.stage.SUBMIT_RAW_CURRENT:
                shift = 0
            elif len({w.matrix_binding for w in vertices[t:t + 3]}) != 1:
                shift = shifts[i]
            elif run.submit_class == gx.stage.SUBMIT_PROJECTED_RANGE_OR_MATRIX:
                shift = max(shifts)
            else:
                shift = max(shifts[t:t + 3])
            # Independent nearest/away-from-zero arithmetic, not the
            # compiler's helper.
            rounded = tuple(((-1 if n < 0 else 1) * ((abs(n) + (1 << shift >> 1)) >> shift)) << shift
                            for n in (v.x, v.y, v.z))
            scale = bindings[v.matrix_binding][1]
            assert corner[1] == v.matrix_binding
            assert tuple(c * scale for c in corner[2:5]) == rounded
            for have, want, bit in ((corner[6], attributes[dense][0], gx.PATCH_COLOR),
                                    (corner[7], attributes[dense][1], 0)):
                assert have == (('patch', dense | bit) if want is None else ('baked', want))
        triangles += run.triangle_count
    assert triangles == TRIANGLES[name]

    damaged = bytearray(blob)
    damaged[gx.HEADER.size + header[10] + 4] ^= 1
    with pytest.raises(ValueError):
        gx.decode(bytes(damaged))
    bad = list(packet.runs)
    first = packet.segments[0].first_run
    for submit_class in (255, gx.stage.SUBMIT_RAW_CURRENT if bad[first].submit_class ==
                         gx.stage.SUBMIT_PROJECTED_NO_Z else gx.stage.SUBMIT_PROJECTED_NO_Z):
        # An unknown class, and (with a second run) a segment of both.
        if submit_class != 255 and packet.segments[0].run_count < 2:
            continue
        bad[first] = replace(bad[first], submit_class=submit_class)
        with pytest.raises(ValueError):
            gx.compile_packet(replace(packet, runs=tuple(bad)), name)


def test_a_word_that_ends_without_a_parameter_is_refused():
    """GBATEK, GXFIFO: "top-most packed command MUST have parameters"."""
    ops = [op for op, _, _ in gx.commands([0x10 | 0x15 << 8 | 0x10 << 16, 0, 1])]
    assert ops == [0x10, 0x15, 0x10, 0]
    for words in ([0x10 | 0x15 << 8, 0], [0x15], [0x10 | 0x10 << 8 | 0x10 << 16 | 0x15 << 24, 0, 1, 0]):
        with pytest.raises(ValueError, match='ends with a command without a parameter'):
            list(gx.commands(words))


def test_a_layer_that_draws_nothing_has_no_words():
    """The Remix stages have some; the others' words close up over it."""
    packet = gx.stage.generate(gx.stage._paths.REPO_ROOT, 'hyrule')
    whole = gx.decode(gx.compile_packet(packet, 'hyrule'))
    last = packet.segments[-1]
    empty = replace(last, first_run=last.first_run + last.run_count, run_count=0,
                    first_binding=last.first_binding + last.binding_count, binding_count=0)
    for at in (0, len(packet.segments)):
        segments = list(packet.segments)
        segments.insert(at, empty)
        header, rows, bindings, runs, patches, words = gx.decode(
            gx.compile_packet(replace(packet, segments=tuple(segments)), 'hyrule'))
        assert rows.pop(at)[1:6] == (0, gx.NO_WORD, gx.NO_WORD, 0, 0)
        assert (rows, bindings, runs, patches, words) == whole[1:]


def test_vertex_commands_reach_every_position():
    """Whatever form a corner takes, the engine lands on its coordinates."""
    rng = random.Random(6404)
    last = None
    for _ in range(20000):
        spread = rng.choice((3, 511, 700, 32767))
        base = last if last and rng.random() < 0.9 else (0, 0, 0)
        position = tuple(max(-32768, min(32767, b + rng.choice((0, rng.randint(-spread, spread)))))
                         for b in base)
        op, args = gx.vertex_command(position, last)
        a, b = s16(args[0]), s16(args[0] >> 16)
        if op == 0x23:
            got = (a, b, s16(args[1]))
        elif op == 0x28:
            delta = [((args[0] >> (10 * i)) & 0x3FF) for i in range(3)]
            got = tuple(p + (d - 1024 if d & 512 else d) for p, d in zip(last, delta))
        else:
            x, y, z = last
            got = {0x25: (a, b, z), 0x26: (a, y, b), 0x27: (x, a, b)}[op]
        assert got == position and len(args) == gx.PARAMS[op]
        last = position
    with pytest.raises(ValueError):
        gx.vertex_command((32768, 0, 0), None)


def host_run(code, name, data=None, args=()):
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / f'{name}.c'
        binary = path.with_suffix('.exe')
        path.write_text(code)
        built = subprocess.run([shutil.which('gcc'), '-std=c11', '-O2', '-I',
                                str(gx.stage._paths.REPO_ROOT / 'include'), str(path), '-o', str(binary), '-lm'],
                               capture_output=True, text=True)
        assert built.returncode == 0, built.stderr
        run = subprocess.run([str(binary), *args], input=data, capture_output=True, text=True)
        assert run.returncode == 0, run.stderr
        return run.stdout


def test_material_words_and_the_segment_queue():
    """A run's three material words; a segment's painter depth against the
    renderer's own counter; and the queue: neighbours leave as one list,
    a stranger or whatever writes commands next names what waits first."""
    sys.path.insert(0, str(gx.stage._paths.REPO_ROOT / 'scripts/menus'))
    from source_test_helpers import function
    source = (gx.stage._paths.REPO_ROOT / 'src/nds/nds_stage_gx.exec.inc').read_text()
    depth = (gx.stage._paths.REPO_ROOT / 'src/nds/nds_renderer_submit.c').read_text()
    code = r'''
#include <stdint.h>
#include <assert.h>
#include <stddef.h>
#include <string.h>
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8; typedef int32_t s32; typedef int sb32;
#include <nds/nds_stage_gx.h>
#define FALSE 0
#define TRUE 1
#define NDS_DIAG(x) ((void)(x))
#define NDS_TICK_HUD 0
#define NDS_RENDERER_COLD
#define NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK 0xc00f0000u
#define NDS_RENDERER_HW_SUBMIT_PROJECTED_NO_Z 3u
#define NDS_RENDERER_NATIVE_STAGE_STATIC_OWNER_COUNT 4u
#define NDS_NATIVE_STAGE_GKIND_PUPUPU 6u
#define NDS_RENDERER_HW_PROJECTED_DEPTH_BACKGROUND_START (0x1000 * 6)
#define NDS_RENDERER_HW_PROJECTED_DEPTH_FOREGROUND_START ((128 - 0x1000) * 6)
#define NDS_RENDERER_HW_PROJECTED_DEPTH_STEP 6
#define NDS_FTR_LEAN_FRONT_DEPTH_BAND 32
static struct { u32 gkind; } packet = {6}, *sNdsNativeStagePacketActive = &packet;
#define POLY_ALPHA(n) ((n) << 16)
#define POLY_CULL_NONE 0xc0u
#define POLY_CULL_BACK 0x80u
#define NDS_RENDERER_GX_STATE_ALL 7u
#define GL_TEXTURE_2D 1
#define GL_ALPHA_TEST 4
#define GL_FOG 0x80
typedef struct { void **data; u32 cur_size; } DynamicArray;
typedef struct { u32 texFormat; int palIndex; } gl_texture_data;
typedef struct { uint16_t addr; } gl_palette_data;
static struct { DynamicArray texturePtrs, palettePtrs; int activeTexture, activePalette; } glGlobalData;
typedef struct { u32 poly_fmt, textured, texture_name, texture_params, alpha_test, alpha_ref; } NDSNativeStagePreparedRun;
NDSStageGxProgram gNdsStageGxProgram;
u32 gNdsStageGxQueuedWords;
static u32 sNdsStageGxQueuedFirst;
static u32 sNdsFighterPacketDmaPending, gNdsStageProgDmas, gNdsStageProgDraws, gNdsStageProgWords;
static u32 sNdsRendererHardwareBoundTextureName, sNdsRendererHardwareMatrixLoaded, sNdsRendererHardwareSubmitted;
static void *sNdsRendererHardwareActiveTextureEntry, *sNdsGxLastProjection;
static s32 sNdsRendererHardwareProjectedDepth;
static u32 sNdsRendererHardwareProjectedBackground;
/* The stream (nds_gx_stream.c): the list named last, and the two registers. */
static const u32 *source_;
static u32 count_, calls, GFX_CONTROL = GL_ALPHA_TEST | GL_FOG | 0x40, GFX_ALPHA_TEST, ended;
static void ndsGxsCall(const u32 *list, u32 count) { source_ = list; count_ = count; calls++; }
static u32 ndsGxsControl(void) { return GFX_CONTROL; }
static void ndsGxsSetControl(u32 value) { GFX_CONTROL = value; }
static void ndsGxsSetAlphaRef(u32 value) { GFX_ALPHA_TEST = value; }
static void ndsRendererHardwareInvalidateGXState(u32 mask) { assert(mask==7); }
static void ndsRendererHardwareEndBatch(void) { ended++; }
u32 gNdsStageHookBits;
static u32 words[400];
static const struct { u32 submit_class; } sNdsNativeStageRuns[] = { {0}, {3} };
static NDSNativeStagePreparedRun second;
static NDSNativeStagePreparedRun *ndsRendererNativeStageSecondLayer(u32 run) { return run == 1 ? &second : NULL; }
''' + '\n'.join([function(depth, 'ndsRendererHardwareNextProjectedDepth'),
                  function(depth, 'ndsRendererHardwareEnterProjectedForeground')] +
                 [function(source, name) for name in ('ndsStageGxMaterial', 'ndsStageGxSecondLayer', 'ndsStageGxKick', 'ndsStageGxCommit')]) + r'''
static void counter(s32 depth, u32 background) {
    sNdsRendererHardwareProjectedDepth = depth; sNdsRendererHardwareProjectedBackground = background;
}
int main(void) {
    gl_texture_data texture = {0x12345678u,1}; gl_palette_data palette = {0x321};
    void *textures[] = {0,&texture,0}, *palettes[] = {0,&palette,0};
    glGlobalData.texturePtrs = (DynamicArray){textures,3};
    glGlobalData.palettePtrs = (DynamicArray){palettes,3};
    NDSNativeStagePreparedRun p = {0xc0,1,1,0xc00a0000u,1,3}; u32 w[3];
    assert(ndsStageGxMaterial(w,&p,3,0) && w[0]==0x80 && w[1]==0xd23a5678 && w[2]==0x321);
    assert(ndsStageGxMaterial(w,&p,3,4) && w[0]==0xc0); /* Actors stay two-sided. */
    packet.gkind=0;
    assert(ndsStageGxMaterial(w,&p,3,0) && w[0]==0xc0); /* Other stages keep source culling. */
    packet.gkind=6;
    assert(ndsStageGxMaterial(w,&p,0,0) && w[0]==0xc0); /* Source Z keeps its cull state. */
    texture.palIndex=2; assert(!ndsStageGxMaterial(w,&p,3,0));
    texture.palIndex=-1; assert(!ndsStageGxMaterial(w,&p,3,0));
    texture.palIndex=0; assert(ndsStageGxMaterial(w,&p,3,0) && w[2]==0);
    p.texture_name=3; assert(!ndsStageGxMaterial(w,&p,3,0));
    p.texture_name=2; assert(!ndsStageGxMaterial(w,&p,3,0));
    p.textured=0; assert(ndsStageGxMaterial(w,&p,3,0) && w[1]==0 && w[2]==0);

    /* A flow's second layer: its words, and its polygon for the frame's opacity;
     * hidden, it shows neither face. A run without one is refused. */
    NDSStageGxFlow flow = { .run=1, .second=350 };
    gNdsStageGxProgram.words = words;
    second = (NDSNativeStagePreparedRun){ 0x021f00c0, 1, 1, 0xc00a0000u, 1, 3 };
    assert(ndsStageGxSecondLayer(&flow,0,FALSE) && words[350]==0x021f0080 && words[351]==0xd23a5678 && words[352]==0);
    assert(flow.polygon==0x02000080);
    assert(ndsStageGxSecondLayer(&flow,0,TRUE) && words[350]==0x021f0000 && flow.polygon==0x02000000);
    flow.run=0; assert(!ndsStageGxSecondLayer(&flow,0,FALSE));

    static const NDSStageGxSegment segments[] = {
        { .first_word=0,   .word_count=100, .depth_word=5,   .triangles=40, .alpha=0x107 },
        { .first_word=100, .word_count=50,  .depth_word=NDS_STAGE_GX_NO_WORD, .triangles=9 },
        { .first_word=200, .word_count=30,  .depth_word=205, .triangles=20 },
        { .first_word=300, .word_count=30,  .depth_word=305, .triangles=0x1000 } };
    gNdsStageGxProgram = (NDSStageGxProgram){ .words=words, .segments=segments };
    glGlobalData.activeTexture = glGlobalData.activePalette = 5;
    counter(NDS_RENDERER_HW_PROJECTED_DEPTH_BACKGROUND_START, TRUE);
    ndsStageGxCommit(0);
    /* Queued, not named; whatever writes commands now has to name it first. */
    assert(gNdsStageGxQueuedWords==100 && gNdsStageProgDmas==0 && calls==0 && sNdsFighterPacketDmaPending==1);
    assert(gNdsStageHookBits==~0u);     /* whatever draws next sends it */
    assert(GFX_CONTROL==(GL_TEXTURE_2D|GL_ALPHA_TEST|0x40) && GFX_ALPHA_TEST==7 && ended==1);
    assert(glGlobalData.activeTexture==0 && glGlobalData.activePalette==0 && sNdsRendererHardwareSubmitted);
    ndsStageGxCommit(1);                /* the neighbour joins it */
    assert(gNdsStageGxQueuedWords==150 && gNdsStageProgDmas==0 && GFX_CONTROL==(GL_TEXTURE_2D|0x40));
    assert(ended==1);                   /* the trackers are dropped once a queue */
    ndsStageGxCommit(2);                /* a stranger sends it */
    assert(gNdsStageProgDmas==1 && calls==1 && count_==150 && source_==&words[0]);
    assert(gNdsStageGxQueuedWords==30);
    ndsStageGxKick();                   /* the end of the stage's frame */
    assert(gNdsStageProgDmas==2 && calls==2 && count_==30 && source_==&words[200]);
    ndsStageGxKick(); assert(gNdsStageProgDmas==2 && calls==2);
    glGlobalData.activeTexture = 5; ndsStageGxCommit(0);
    assert(ended==2 && glGlobalData.activeTexture==0); ndsStageGxKick();

    /* The painter depths are the renderer's counter's: background and
     * foreground, from wherever it stands. */
    for (u32 ground = 0; ground < 2; ground++) for (s32 used = 0; used < 40; used += 3) {
        s32 start = (ground ? NDS_RENDERER_HW_PROJECTED_DEPTH_BACKGROUND_START
                            : NDS_RENDERER_HW_PROJECTED_DEPTH_FOREGROUND_START) - used * 6;
        counter(start, ground); ndsStageGxCommit(2);
        s32 first = (s32)words[205], after = sNdsRendererHardwareProjectedDepth;
        counter(start, ground);
        for (s32 i = 0; i < 20; i++) assert(ndsRendererHardwareNextProjectedDepth() == first - 1 - i);
        assert(sNdsRendererHardwareProjectedDepth == after);
    }
    /* Source Z opens the foreground band; a segment past its end takes the
     * band's last depths, short of the fighters' own. */
    counter(NDS_RENDERER_HW_PROJECTED_DEPTH_BACKGROUND_START, TRUE); ndsStageGxCommit(1);
    assert(!sNdsRendererHardwareProjectedBackground &&
           sNdsRendererHardwareProjectedDepth == NDS_RENDERER_HW_PROJECTED_DEPTH_FOREGROUND_START);
    counter((60 - 0x1000) * 6, FALSE); ndsStageGxCommit(0);
    assert((s32)words[5] == 32 - 0x1000 + 40 && sNdsRendererHardwareProjectedDepth == (32 - 0x1000) * 6);
    return 0;
}
'''
    host_run(code, 'stage_queue')


def test_a_short_heap_loads_the_best_range():
    """The loader against real programs and every heap size: the segments it
    reports hold the file's words, they are the neighbours with the most
    triangles that fit, and a binding whose words stayed out has none."""
    sys.path.insert(0, str(gx.stage._paths.REPO_ROOT / 'scripts/menus'))
    from source_test_helpers import function
    source = (gx.stage._paths.REPO_ROOT / 'src/nds/nds_stage_gx.exec.inc').read_text()
    for name in ('dreamland', 'yamabuki', 'yoster'):
        packet = gx.stage.generate(gx.stage._paths.REPO_ROOT, name)
        blob = gx.compile_packet(packet, name)
        header, segments, bindings, _, _, words = gx.decode(blob)
        order = sorted(range(len(segments)), key=lambda i: segments[i][0])
        expected = []
        extra = 100
        for limit in range(0, header[10] + 4 * len(words) + 4096, 512):
            # Every range of neighbours that fits, by triangles; the first of equals.
            best = (0, 0)
            for a in range(len(order)):
                for b in range(a, len(order)):
                    lo, hi = segments[order[a]][0], segments[order[b]][0] + segments[order[b]][1]
                    size = (((hi - lo) * 4 + 31) & ~31) + ((extra + 7) & ~7) + header[10]
                    tris = sum(segments[i][4] for i in order[a:b + 1])
                    if size <= limit and tris > best[0]:
                        best = (tris, sum(1 << i for i in order[a:b + 1]))
            expected.append((limit, best[1]))

        def rows_of(key, size):
            data = gx.stage._pack_blob_table(packet, key)
            return ', '.join('{{%s}}' % ','.join(map(str, data[at:at + size])) for at in range(0, len(data), size))

        code = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
typedef uint64_t u64; typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8;
typedef int32_t s32; typedef int sb32;
#include <nds/nds_stage_gx.h>
#define TRUE 1
#define FALSE 0
#define ARRAY_COUNT(a) ((s32)(sizeof(a) / sizeof((a)[0])))
#define NDS_RENDERER_COLD
#define NDS_STAGE_GX_MAX_SEGMENTS 8u
#define NDS_STAGE_GX_MAX_WORDS 16384u
#define NDS_NATIVE_STAGE_SECOND_LAYER_MAX 2u
#define NDS_STAGE_GX_CACHE_LINE 32u
''' + f'''
#define NDS_NATIVE_STAGE_SEGMENT_COUNT {len(packet.segments)}u
#define NDS_NATIVE_STAGE_BINDING_COUNT {len(packet.bindings)}u
#define NDS_NATIVE_STAGE_RUN_COUNT {len(packet.runs)}u
#define NDS_NATIVE_STAGE_DENSE_VERTEX_COUNT {len(packet.vertices)}u
#define NDS_NATIVE_STAGE_CORNER_COUNT {len(packet.corners)}u
#define GKIND {header[2]}u
static const struct {{ u8 row[16]; }} __attribute__((aligned(4)))
    sNdsNativeStageVertices[] = {{ {rows_of('vertices', 16)} }};
static const u16 sNdsNativeStageCorners[] = {{ {', '.join(map(str, packet.corners))} }};
''' + r'''
typedef struct { void *file; } NdsRelocAssetStream;
static struct { u32 gkind; } packet = {GKIND}, *sNdsNativeStagePacketActive = &packet;
static u8 file[1 << 17]; static u32 file_bytes, limit, flushed;
static u32 gNdsTaskmanHeapGeneration, sNdsStageGxGeneration = 9;
static u32 gNdsStageProgLoads, gNdsStageProgBytes, gNdsStageProgSegments, gNdsStageProgDeclines, gNdsStageProgReason;
static u32 sNdsStageGxBodyBytes, sNdsStageGxExtraBytes, sNdsStageGxPatchCount, sNdsStageGxPatchAt;
static u32 sNdsStageGxPatchSum;
static u8 *sNdsStageGxBody; static void *sNdsStageGxExtra;
static u32 gNdsCardOptional;  /* a load that fails to read it goes on (nds_card_errors.c) */
NDSStageGxProgram gNdsStageGxProgram;
static const char *ndsStageGxPath(void) { return "x"; }
/* The card gives one byte wrong, `wrong_times` times; what is kept of a wrong
 * reading stays wrong until it is forgotten. */
static u32 wrong_at, wrong_times, notices, kept_wrong;
static void ndsAudioStorageForget(void) { kept_wrong = 0; }
static void ndsCardNotice(void) { notices++; }
static s32 ndsRelocAssetStreamOpen(NdsRelocAssetStream *s, const char *p) { (void)p; s->file = file; return TRUE; }
static s32 ndsRelocAssetStreamRead(NdsRelocAssetStream *s, u32 at, void *dst, u32 n) {
    assert(s->file && at + n <= file_bytes && gNdsCardOptional == 1); memcpy(dst, file + at, n);
    if ((kept_wrong || wrong_times) && wrong_at - at < n) {
        ((u8 *)dst)[wrong_at - at] ^= 4; if (!kept_wrong) { wrong_times--; kept_wrong = 1; } }
    return TRUE; }
static void ndsRelocAssetStreamClose(NdsRelocAssetStream *s) { s->file = NULL; assert(gNdsCardOptional == 1); }
static void DC_FlushRange(const void *p, u32 n) { assert(((uintptr_t)p & 31) == 0 && (n & 31) == 0); flushed += n; }
static u8 arena[1 << 17] __attribute__((aligned(32)));
static u8 *ndsStageGxAllocBody(u32 bytes) { if (bytes > limit) return NULL; memset(arena, 0xEE, sizeof(arena)); return arena; }
static s32 ndsStageGxWriteMaterials(NdsRelocAssetStream *s) { return s->file != NULL; }
''' + (gx.stage._paths.REPO_ROOT / 'src/nds/nds_word_sum.c').read_text() + '\n'.join(
            function(source, n) for n in ('ndsStageGxSourceSum', 'ndsStageGxBestRange', 'ndsStageGxFirst', 'ndsStageGxForgo', 'ndsStageGxReadBody', 'ndsStageGxLoad')) + r'''
int main(int argc, char **argv) {
    unsigned n, want;
    FILE *f = fopen(argv[1], "rb"); assert(argc == 2 && f);
    file_bytes = (u32)fread(file, 1, sizeof(file), f); fclose(f);
    const NDSStageGxHeader *h = (const void *)file;
    const u32 *words = (const void *)(file + sizeof(*h) + h->table_bytes);
    const NDSStageGxSegment *rows = (const void *)(h + 1);
    const NDSStageGxBinding *binds = (const void *)(rows + h->segment_count);
    u32 all = 0;
    for (u32 i = 0; i < h->segment_count; i++) if (rows[i].word_count) all |= 1u << i;
    while (scanf("%u %u", &n, &want) == 2) {
        void *extra = NULL;
        limit = n; gNdsTaskmanHeapGeneration++;     /* a new battle */
        u32 mask = ndsStageGxLoad(100, &extra);
        if (mask != want) { fprintf(stderr, "limit %u: %x want %x\n", n, mask, want); return 1; }
        assert(mask == gNdsStageGxProgram.segment_mask);
        void *again = NULL; assert(ndsStageGxLoad(100, &again) == mask && again == extra);
        if (!mask) { assert(gNdsStageProgReason == 3); continue; }
        /* Whole: every layer of the packet's, whatever became of the actors. */
        assert(gNdsStageGxProgram.whole == !((mask ^ all) & ((1u << NDS_NATIVE_STAGE_SEGMENT_COUNT) - 1u)) &&
               gNdsStageGxProgram.actor_segments == h->actor_segments && sNdsStageGxBodyBytes <= limit);
        assert(((uintptr_t)extra & 3) == 0 && (u8 *)extra + 100 <= (u8 *)gNdsStageGxProgram.segments);
        for (u32 i = 0; i < h->segment_count; i++) if (mask >> i & 1)
            assert(!memcmp(&gNdsStageGxProgram.words[rows[i].first_word], &words[rows[i].first_word],
                           rows[i].word_count * 4u) &&
                   (u8 *)&gNdsStageGxProgram.words[rows[i].first_word + rows[i].word_count] <= (u8 *)extra);
        for (u32 b = 0; b < h->binding_count; b++) {
            u32 in = 0, at = binds[b].world_word;
            for (u32 i = 0; i < h->segment_count; i++)
                if ((mask >> i & 1) && at - rows[i].first_word < rows[i].word_count) in = 1;
            assert(gNdsStageGxProgram.bindings[b].world_word == at ? in || at == NDS_STAGE_GX_NO_WORD
                                                                  : gNdsStageGxProgram.bindings[b].world_word == NDS_STAGE_GX_NO_WORD && !in);
            assert(gNdsStageGxProgram.bindings[b].scale == binds[b].scale);
        }
        /* The flows and their keys: the tables' last rows. A flow whose layer
         * stayed out has none. */
        const NDSStageGxFlowKey *keys = (const void *)((const u8 *)words - ((h->flow_key_count * sizeof(*keys) + 3u) & ~3u));
        const NDSStageGxFlow *flows = (const void *)((const u8 *)keys - h->flow_count * sizeof(*flows));
        assert(gNdsStageGxProgram.flow_count == h->flow_count &&
               !memcmp(gNdsStageGxProgram.flow_keys, keys, h->flow_key_count * sizeof(*keys)));
        for (u32 i = 0; i < h->flow_count; i++) {
            NDSStageGxFlow want_flow = flows[i];
            u32 in = 0;
            for (u32 s = 0; s < h->segment_count; s++)
                if ((mask >> s & 1) && (u32)flows[i].second - rows[s].first_word < rows[s].word_count) in = 1;
            if (!in) want_flow.second = NDS_STAGE_GX_NO_WORD;
            assert(!memcmp(&gNdsStageGxProgram.flows[i], &want_flow, sizeof(want_flow)));
        }
    }
    /* A wrong byte in the tables or in a layer's words: read once more. Wrong
     * again, the stage draws without a program, and the player is told. */
    const u32 places[2] = { sizeof(*h) + sizeof(rows[0]) * h->segment_count + 1u,
                            sizeof(*h) + h->table_bytes + 4u * rows[0].first_word };
    for (u32 i = 0; i < 4; i++) {
        void *extra = NULL;
        limit = sizeof(arena); gNdsTaskmanHeapGeneration++; notices = kept_wrong = 0;
        wrong_at = places[i & 1]; wrong_times = i < 2 ? 1u : 2u;
        assert(ndsStageGxLoad(100, &extra) == (i < 2 ? all : 0u));
        assert(!wrong_times && notices == (i < 2 ? 0u : 1u) && gNdsCardOptional == 0);
    }
    /* A battle that has forgone its program takes nothing later. */
    void *none = NULL;
    limit = sizeof(arena); gNdsTaskmanHeapGeneration++; ndsStageGxForgo();
    assert(ndsStageGxLoad(100, &none) == 0 && none == NULL && sNdsStageGxBody == NULL);
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'stage.gxp'
            path.write_bytes(blob)
            host_run(code, 'stage_load', '\n'.join(f'{a} {b}' for a, b in expected), (str(path),))


def test_attribute_decisions_match_renderer():
    sys.path.insert(0, str(gx.stage._paths.REPO_ROOT / 'scripts/menus'))
    from source_test_helpers import function, source as read_source
    source = read_source(gx.stage._paths.REPO_ROOT / 'src/nds/nds_renderer_textures_effects.c')
    names = ('ndsRendererCombineUsesColor', 'ndsRendererCombineOutputUsesColor',
             'ndsRendererCombineSecondOutputUsesColor', 'ndsRendererHardwareUseSecondCycle',
             'ndsRendererHardwareSecondCyclePassesCombined', 'ndsRendererHardwareOutputUsesColor',
             'ndsRendererHardwareUsesLitPrimitiveModulate', 'ndsRendererHardwareLitShadeCombine',
             'ndsRendererHardwareUseMaterialColor', 'ndsRendererHardwareUseVertexColor',
             'ndsRendererCombineUsesAlpha', 'ndsRendererCombineSecondOutputUsesAlpha',
             'ndsRendererHardwareOutputUsesAlpha')
    code = r'''
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32; typedef int s32;
typedef struct { u32 texture_combine_w0, texture_combine_w1, othermode_h,
    geometry_mode, env_color, texture_combine_count; } NDSRendererStats;
#define TRUE 1
#define FALSE 0
#define NDS_RENDERER_CYCLETYPE_MASK (3u << 20)
#define NDS_RENDERER_CYC_2CYCLE (1u << 20)
#define NDS_RENDERER_GEOM_LIGHTING 0x20000u
#define NDS_RENDERER_CCMUX_COMBINED 0u
#define NDS_RENDERER_CCMUX_PRIMITIVE 3u
#define NDS_RENDERER_CCMUX_SHADE 4u
#define NDS_RENDERER_CCMUX_ENVIRONMENT 5u
#define NDS_RENDERER_CCMUX_ZERO_AB 15u
#define NDS_RENDERER_CCMUX_ZERO_D 7u
#define NDS_RENDERER_ACMUX_COMBINED 0u
''' + '\n'.join(function(source, name) for name in names) + r'''
int main(void) {
    NDSRendererStats s;
    while (scanf("%u %u %u %u %u", &s.texture_combine_w0, &s.texture_combine_w1,
                 &s.othermode_h, &s.geometry_mode, &s.env_color) == 5) {
        s.texture_combine_count = (s.texture_combine_w0 || s.texture_combine_w1) ? 1 : 0;
        int color = ndsRendererHardwareUseMaterialColor(&s) ? -1 : ndsRendererHardwareUseVertexColor(&s);
        int texture = ndsRendererCombineUsesColor(s.texture_combine_w0, s.texture_combine_w1, 1) ||
                      ndsRendererHardwareOutputUsesAlpha(&s, 1);
        printf("%d %d\n", color, texture);
    }
}
'''
    packet = gx.stage.generate(gx.stage._paths.REPO_ROOT, 'dreamland')
    policies = list(packet.policies)
    rng = random.Random(6405)
    policies += [replace(policies[0], combine_w0=rng.getrandbits(32), combine_w1=rng.getrandbits(32),
                         othermode_h=rng.getrandbits(32), geometry_mode=rng.getrandbits(32)) for _ in range(256)]
    rows = [(p, env) for p in policies for env in (0, 0xFFFFFFFF)]
    inputs = '\n'.join(f'{p.combine_w0} {p.combine_w1} {p.othermode_h} {p.geometry_mode} {env}' for p, env in rows)
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / 'attributes.c'
        binary = path.with_suffix('.exe')
        path.write_text(code)
        built = subprocess.run([shutil.which('gcc'), '-std=c11', '-O2', str(path), '-o', str(binary)],
                               capture_output=True, text=True)
        assert built.returncode == 0, built.stderr
        run = subprocess.run([str(binary)], input=inputs, capture_output=True, text=True)
        assert run.returncode == 0, run.stderr
    actual = [tuple(map(int, line.split())) for line in run.stdout.splitlines()]
    assert len(actual) == len(rows)
    rgba = 0x4FA2CBFF
    packed = ((rgba >> 27) & 31) | (((rgba >> 19) & 31) << 5) | (((rgba >> 11) & 31) << 10)
    for (policy, _), (color_mode, texture) in zip(rows, actual):
        baked = gx.vertex_colour(policy, rgba)
        if baked is not None:
            assert color_mode != -1
            assert baked == (packed if color_mode else 0x7FFF)
        assert gx.texture_used(policy) == bool(texture)


def test_the_ponds_flow_as_on_the_n64():
    """Between two keys a layer is where the source's material script has its
    tile, and the second covers as much as the source mixes in."""
    packet = gx.stage.generate(gx.stage._paths.REPO_ROOT, 'dreamland')
    flows = gx.decode_flows(gx.compile_packet(packet, 'dreamland'))
    assert [flow[0] for flow in flows] == [
        i for i, run in enumerate(packet.runs) if packet.policies[run.state_policy].combine_w0 == 0xFC272C04]
    specs = {k: gx.stage.InputSpec(**v) for k, v in gx.stage._resolve_stage('dreamland').o2r_inputs.items()}
    resources = {spec.file_id: gx.stage.load_o2r(gx.stage._paths.REPO_ROOT, spec) for spec in specs.values()}
    scripts = gx.material_scripts(resources, specs['stage_map'].file_id)
    for run, _, _, period, slot, keys in flows:
        event = packet.materials[slot]
        assert packet.runs[run].binding_index == event.binding_index and period == 216
        mobj = (packet.assets[event.asset_index].asset_id, event.mobj_offset)
        sub, ticks = gx.motion.loop(resources, mobj, scripts[mobj])
        assert len(ticks) == period and len(keys) == -(-period // gx.FLOW_STEP) + 1
        rest = sub.origins(ticks[0])[0]
        for tick, values in enumerate(ticks):
            (sa, ta), (sb, tb) = sub.origins(values)
            a, b, part = *keys[tick // gx.FLOW_STEP:tick // gx.FLOW_STEP + 2], tick % gx.FLOW_STEP
            have = [x + (y - x) * part / gx.FLOW_STEP for x, y in zip(a, b)]
            for shift, origin, first in ((have[0], sa, rest[0]), (have[1], sb, rest[0]),
                                         (have[2], ta, rest[1]), (have[3], tb, rest[1])):
                # The source cuts to quarters of a texel, 4 of our 16ths.
                assert abs(shift - 4 * (first - origin)) <= 5, (run, tick)
            assert abs((have[4] / 256 + 1) / 32 - values['lfrac']) < 0.012, (run, tick)
        assert (keys[-1][3], keys[0][3]) == (-32 * 16, 0)  # a whole picture on: the loop has no seam


def _combiner_corner(policy, shade, prim, env):
    """The N64's colour combiner on one corner under a white texel, its first
    cycle (one-cycle runs only): (A - B) * C + D, 0-255. None where an input
    is not known from the list, or where the texel is more than a factor."""
    w0, w1 = policy.combine_w0, policy.combine_w1
    a, b, c, d = (w0 >> 20) & 15, (w1 >> 28) & 15, (w0 >> 15) & 31, (w1 >> 15) & 7
    names = {1: 'texel', 3: prim, 4: shade, 5: env}
    inputs = [names.get(a, 255 if a == 6 else 0 if a >= 8 else None),
              names.get(b, 0 if b >= 8 else None),
              names.get(c, 0 if c >= 16 else None),
              names.get(d, 255 if d == 6 else 0 if d == 7 else None)]
    if None in inputs or 'texel' in (inputs[1], inputs[3]):
        return None
    if 'texel' in inputs and (inputs[1] != 0 or inputs[3] != 0):
        return None
    channels = []
    for shift in (24, 16, 8):
        a, b, c, d = (255 if v == 'texel' else v >> shift & 255 if v > 255 else v for v in inputs)
        channels.append(min(255, max(0, (a - b) * c / 255 + d)))
    return channels


@pytest.mark.parametrize('name', gx.VS_STAGES)
def test_unlit_corners_have_the_combiners_colour(name):
    """The Great Fox's black and yellow parts, PRIM x SHADE without a light,
    stood there in the plain shade's grey until 2026-12-25."""
    stage = gx.stage
    packet = stage.generate(stage._paths.REPO_ROOT, name)
    attributes = gx.vertex_attributes(packet, name)
    checked, wrong = 0, []
    for segment in packet.segments:
        colours = {}

        def apply(span):
            for pos in range(span.first_state, span.first_state + span.state_count):
                delta = packet.state_deltas[packet.state_sequence[pos]]
                if delta.w0 >> 24 in (stage.OP_SETPRIMCOLOR, stage.OP_SETENVCOLOR):
                    # A marker bit keeps a black with alpha 0 apart from the constant 0.
                    colours[delta.w0 >> 24] = (delta.w1 | 1 << 32
                                               if delta.material_event == stage.INVALID_U8 else None)

        for index in range(segment.first_binding, segment.first_binding + segment.binding_count):
            binding = packet.bindings[index]
            for i in range(binding.first_run, binding.first_run + binding.run_count):
                run = packet.runs[i]
                apply(packet.state_spans[i])
                policy = packet.policies[run.state_policy]
                if policy.geometry_mode & 0x20000 or (policy.othermode_h >> 20) & 3:
                    continue
                for dense in packet.corners[run.first_corner:run.first_corner + 3 * run.triangle_count]:
                    want = _combiner_corner(policy, packet.vertices[dense].rgba | 1 << 32,
                                            colours.get(stage.OP_SETPRIMCOLOR),
                                            colours.get(stage.OP_SETENVCOLOR))
                    have = attributes[dense][0]
                    if want is None or have is None:
                        continue
                    checked += 1
                    have = [(have >> shift & 31) * 255 / 31 for shift in (0, 5, 10)]
                    if max(abs(x - y) for x, y in zip(have, want)) > 9:
                        wrong.append((i, dense, [round(x) for x in have], [round(x) for x in want]))
            apply(packet.state_spans[len(packet.runs) + index])
    assert checked
    if wrong:
        pytest.fail(f'{name}: {len(wrong)} of {checked} corners, run/corner/ours/N64: {wrong[:6]}', pytrace=False)


def test_cross_binding_preserves_source_depth_mode():
    sys.path.insert(0, str(gx.stage._paths.REPO_ROOT / 'scripts/menus'))
    from source_test_helpers import function, braced
    source = (gx.stage._paths.REPO_ROOT / 'src/nds/nds_renderer_native_owners.c').read_text()
    loop = braced(function(source, 'ndsRendererCommitNativeStageSegment'), r'^\s*for \(triangle_offset = 0u;')
    code = r'''
#include <stdint.h>
#include <assert.h>
typedef uint32_t u32; typedef int16_t s16;
typedef struct { u32 flags, submit_class, triangle_count, first_corner; } Run;
typedef struct { int dummy; } NDSNativeStageDenseVertex;
typedef struct { int dummy; } NDSNativeStagePreparedDense;
#define NDS_RENDERER_HW_SUBMIT_PROJECTED_NO_Z 3u
#define NDS_NATIVE_STAGE_RUN_FLAG_PROJECTED_CROSS_MATRIX 1u
static u32 sNdsNativeStageCorners[3] = {0,1,2};
static NDSNativeStageDenseVertex sNdsNativeStageVertices[3];
static NDSNativeStagePreparedDense sNdsNativeStagePreparedDense[3];
static int noz, cross, foreground, vertices, depths;
static s16 ndsRendererHardwareNextProjectedDepth(void) { depths++; return 123; }
static void ndsRendererHardwareEnterProjectedForeground(void) { foreground++; }
static int ndsRendererNativeStageEmitCrossMatrixTriangle(const Run *r, const void *p, u32 t) { cross++; return 1; }
static int ndsRendererNativeStageEmitNoZTriangle(const Run *r, const void *p, u32 t, s16 z) { assert(z==123); noz++; return 1; }
static void ndsRendererNativeStageEmitVertex(const void *d, const void *p, const void *r, u32 c) { vertices++; }
static void check(u32 flags, u32 submit, int want_noz, int want_cross, int want_foreground, int want_vertices) {
    Run value = {flags,submit,1,0}; const Run *run = &value;
    const void *prepared_run = 0; u32 triangle_offset, emitted_triangles = 0;
    noz = cross = foreground = vertices = depths = 0;
''' + loop + r'''
    assert(noz==want_noz && cross==want_cross && foreground==want_foreground && vertices==want_vertices);
    assert(depths==want_noz && emitted_triangles==1);
}
int main(void) {
    check(1,3,1,0,0,0); /* Dream Land: cross binding still has no source Z. */
    check(1,6,0,1,1,0); /* Inishie strings keep source-Z crossing. */
    check(1,0,0,1,1,0);
    check(0,3,1,0,0,0);
    check(0,0,0,0,1,3);
}
'''
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / 'cross_depth.c'
        binary = path.with_suffix('.exe')
        path.write_text(code)
        built = subprocess.run([shutil.which('gcc'), '-std=c11', '-O2', str(path), '-o', str(binary)], capture_output=True, text=True)
        assert built.returncode == 0, built.stderr
        run = subprocess.run([str(binary)], capture_output=True, text=True)
        assert run.returncode == 0, run.stderr


def test_actor_words_are_their_renderers():
    """The baked colours and coordinates of the clouds, the barrel and the
    plants against the renderer's own arithmetic
    (ndsRendererHardwarePackedVertexColor over a white material,
    ndsRendererHardwareTexCoord), whose generated packets stay the way they
    draw without a program."""
    import re
    root = gx.stage._paths.REPO_ROOT / 'src/nds'
    for name, path, symbol in (('yoster', 'generated/nds_native_actor_yoster_cloud', 'ActorYosterCloud'),
                               ('jungle', 'generated/nds_native_actor_tarucann', 'ActorTaruCann'),
                               ('inishie', 'nds_native_inishie_pakkun', 'InishiePakkun')):
        text = (root / f'{path}.generated.inc').read_text()
        rows = {key: [int(v.rstrip('u'), 0) for v in re.findall(r'-?(?:0x[0-9a-fA-F]+|\d+)u?', re.search(
            rf'sNdsNative{symbol}{key}\[\d+\] =\s*\{{(.*?)\}};', text, re.S).group(1))]
            for key in ('Verts', 'VertColors', 'TriIndices')}
        assert 'ndsRendererRecordTextureState(stats, 0xd7000002u, 0xffffffffu)' in text
        tile = int(re.search(r'ndsRendererRecordSetTileSize\(stats, 0xf2([0-9a-f]{6})u,', text).group(1), 16)
        want = []
        for i in rows['TriIndices']:
            x, y, z, s, t = rows['Verts'][i * 5:i * 5 + 5]
            rgba = rows['VertColors'][i]
            shaded = [((((rgba >> shift) & 255) * 255 + 127) // 255) >> 3 for shift in (24, 16, 8)]
            s, t = (((c * 0xFFFF) >> 17) - (origin << 2) + 16 for c, origin in ((s, tile >> 12), (t, tile & 0xFFF)))
            want.append(((x, y, z), shaded[0] | shaded[1] << 5 | shaded[2] << 10,
                         (s & 0xFFFF) | (t & 0xFFFF) << 16))
        assert gx.actor_corners(name) == want
