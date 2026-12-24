"""A quad that faces the camera (a shield, a fireball) stands where the source's would.

ndsRendererAdapterDrawFacingQuad and ndsRendererSubmitFacingQuad are taken from the source and run as they
are; their command words go through a small geometry engine (Q12 matrix, corners of 6 fraction bits), and the
four corners are compared with what the same camera, which is in Q12 as the whole battle's, shows in doubles:
at most a thirtieth of a pixel apart, for shields moved towards the eye as for fireballs that are mirrored and turn. Then the order of the image's corners, the
distance a nearer quad has, and the FIFO's rule that a packed word ends with a command that has a parameter.
"""
import math
import random
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/effects'))
from test_particle_quads import function  # noqa: E402

STUB = r'''
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <math.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
typedef uint32_t u32; typedef int32_t s32; typedef int64_t s64; typedef uint64_t u64; typedef float f32;
#define TRUE 1
#define FALSE 0
#define FIFO_COMMAND_PACK(a, b, c, d) ((u32)(a) | ((u32)(b) << 8) | ((u32)(c) << 16) | ((u32)(d) << 24))
#define NDS_GX_CMD_MTX_MODE 0x10u
#define NDS_GX_CMD_MTX_IDENTITY 0x15u
#define NDS_GX_CMD_MTX_LOAD4X4 0x16u
#define NDS_GX_CMD_COLOR 0x20u
#define NDS_GX_CMD_TEXCOORD 0x22u
#define NDS_GX_CMD_VTX10 0x24u
#define NDS_GX_CMD_POLY_ATTR 0x29u
#define NDS_GX_CMD_TEXIMAGE 0x2au
#define NDS_GX_CMD_PLTT 0x2bu
#define NDS_GX_CMD_BEGIN 0x40u
enum { GL_PROJECTION = 0, GL_MODELVIEW = 2, GL_QUAD = 1, GL_TEXTURE_2D = 1 };
#define POLY_ALPHA(n) ((u32)(n) << 16)
#define POLY_CULL_NONE 0xc0u
#define POLY_ID(n) ((u32)(n) << 24)
#define NDS_RENDERER_GX_STATE_ALL 0xffu
#define NDS_RENDERER_HW_MATRIX_MODE_NONE 0u
#define NDS_FIGHTER_PACKET_DMA_WAIT() ((void)0)
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
static struct { volatile u32 *at; u32 step; volatile u32 *limit; } gNdsGxs;
static volatile u32 *ndsGxsNext(volatile u32 *p, u32 step) { return (volatile u32 *)((volatile uint8_t *)p + step); }
static void ndsGxsSpill(void) {}
static struct { u32 word_count; } sNdsRendererWhispyPacket;
static struct { int activeTexture, activePalette; } sGl, *glGlob = &sGl;
static u32 sNdsRendererParticleQuadOpen, sNdsRendererHardwareBoundTextureName, sNdsRendererHardwareMatrixLoaded, sNdsRendererHardwareMatrixMode;
static void *sNdsRendererHardwareActiveTextureEntry;
static void ndsRendererFlushWhispyNativePacket(void) {}
static void ndsRendererEndParticleQuads(void) {}
static void ndsRendererHardwareEndBatch(void) {}
static void ndsRendererHardwareInvalidateGXState(u32 mask) { (void)mask; }
static void glEnable(int what) { (void)what; }
static u32 ndsRendererNextPolyId(void) { return 9u; }
typedef struct { f32 x, y, z; } Vec3f;
typedef struct { struct { Vec3f eye; } vec; } CObj;
typedef struct { CObj c; } GObj;
static GObj sCamera, *gGCCurrentCamera = &sCamera;
#define CObjGetStruct(g) (&(g)->c)
typedef struct { NDSRendererMatrix20p12 projection, modelview; u32 projection_valid, modelview_valid; s32 billboard_right_q12[3], billboard_up_q12[3];
    u32 billboard_basis_valid; } NDSRendererAdapterCameraCacheEntry;
static NDSRendererAdapterCameraCacheEntry sEntry;
static NDSRendererAdapterCameraCacheEntry *ndsRendererAdapterFrameCameraEntry(CObj *c) { (void)c; return &sEntry; }
static s32 ndsCollisionF32ToFixed(f32 v, u32 q) { return (s32)ldexp((double)v, (int)q); }
static u32 ndsHwMathSqrt64Fast(u64 v) { u32 r = (u32)sqrt((double)v); while ((u64)r * r > v) r--; while ((u64)(r + 1u) * (r + 1u) <= v) r++; return r; }
static s64 ndsHwMathDivide6432Fast(s64 a, s32 b, s32 *rest) { (void)rest; return a / b; }
'''
MAIN = r'''
static s32 ndsRendererAdapterDrawFacingQuadApart(const NDSRendererAdapterCameraCacheEntry *e, const NDSRendererFacingQuad *q) { (void)e; (void)q; return FALSE; }
int main(void)
{
    static const NDSRendererImage image = { 77u, 0x1111u, 0x2222u, 5 };
    static u32 words[64];
    struct { s32 camera[16], right[3], up[3]; f32 eye[3]; s32 center[3], half, cosine, sine, mirrored, nearer; } in;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    while (fread(&in, sizeof(in), 1, stdin) == 1)
    {
        NDSRendererFacingQuad quad = { &image, { in.center[0], in.center[1], in.center[2] }, in.half, in.cosine, in.sine, (u32)in.mirrored, 24u, 32u };
        u32 count;
        for (int i = 0; i < 16; i++) sEntry.projection.m[i / 4][i % 4] = in.camera[i];
        for (int i = 0; i < 3; i++) { sEntry.billboard_right_q12[i] = in.right[i]; sEntry.billboard_up_q12[i] = in.up[i]; }
        sEntry.projection_valid = sEntry.billboard_basis_valid = TRUE;
        sCamera.c.vec.eye.x = in.eye[0]; sCamera.c.vec.eye.y = in.eye[1]; sCamera.c.vec.eye.z = in.eye[2];
        gNdsGxs.at = words; gNdsGxs.step = 4u; gNdsGxs.limit = words + 64;
        if (ndsRendererAdapterDrawFacingQuad(&quad, in.nearer) == FALSE) return 1;
        count = (u32)(gNdsGxs.at - words);
        fwrite(&count, 4, 1, stdout); fwrite(words, 4, count, stdout);
    }
    return 0;
}
'''
PARAMS = {0x10: 1, 0x15: 0, 0x16: 16, 0x20: 1, 0x22: 1, 0x24: 1, 0x29: 1, 0x2a: 1, 0x2b: 1, 0x40: 1}
CASES = 6000


def engine(words):
    """-> the corners in clip coordinates with their image coordinates, and the polygon's attributes"""
    at, corners, state = 0, [], {}
    while at < len(words):
        pack = [c for c in struct.pack('<I', words[at])]
        while pack and pack[-1] == 0:
            pack.pop()
        assert pack and 0 not in pack and PARAMS[pack[-1]], f'{words[at]:08x} ends with a command without parameters'
        at += 1
        for c in pack:
            p = words[at:at + PARAMS[c]]
            at += PARAMS[c]
            if c == 0x24:
                x, y = (((p[0] >> s & 0x3ff) ^ 0x200) - 0x200 for s in (0, 10))
                m = [struct.unpack('<i', struct.pack('<I', v))[0] / 4096 for v in state[0x16]]
                corners.append(([x / 64 * m[k] + y / 64 * m[4 + k] + m[12 + k] for k in range(4)], state[0x22][0]))
            else:
                state[c] = p
    assert at == len(words)
    return corners, state


def test_it_stands_where_the_camera_sees_it(tmp_path):
    world = (ROOT / 'src/nds/nds_renderer_world_quads.c').read_text(encoding='utf-8')
    adapter = (ROOT / 'src/port/renderer_adapter_fighter.c').read_text(encoding='utf-8')
    header = (ROOT / 'include/nds/nds_renderer.h').read_text(encoding='utf-8')
    types = header[header.index('typedef struct NDSRendererImage'):header.index('/* `camera`: from the world to the screen; `right`')]
    clean = lambda text: re.sub(r'(static )?__attribute__\(\((?:[^()]|\([^()]*\))*\)\)\s*', '', text)
    c = tmp_path / 'facing.c'
    c.write_text('\n'.join((STUB, types, clean(function(world, 'ndsRendererSubmitFacingQuad')), MAIN.split('int main')[0],
                            clean(function(adapter, 'ndsRendererAdapterDrawFacingQuad')), 'int main' + MAIN.split('int main')[1])), encoding='utf-8')
    exe = tmp_path / 'facing.exe'
    subprocess.run(['gcc', '-O1', '-std=gnu11', '-w', str(c), '-o', str(exe), '-lm'], check=True)
    rng, data, want = random.Random(12), [], []
    for n in range(CASES):
        # the battle's camera: some way off, looking near the middle, 38 degrees, 4:3
        eye = [rng.uniform(-2500, 2500), rng.uniform(-300, 2500), rng.uniform(1500, 12000)]
        aim = [eye[0] + rng.uniform(-700, 700), eye[1] + rng.uniform(-900, 500), 0.0]
        back = [e - a for e, a in zip(eye, aim)]
        size = math.sqrt(sum(v * v for v in back)); back = [v / size for v in back]
        right = [back[2], 0.0, -back[0]]; size = math.hypot(right[0], right[2]); right = [v / size for v in right]
        up = [back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2], back[0] * right[1] - back[1] * right[0]]
        near, far, cot = 256.0, 39936.0, 1 / math.tan(math.radians(19))
        view = [[right[k], up[k], back[k], 0.0] for k in range(3)] + [[-sum(e * a[k] for k, e in enumerate(eye)) for a in (right, up, back)] + [1.0]]
        lens = [[cot / (4 / 3), 0, 0, 0], [0, cot, 0, 0], [0, 0, (near + far) / (near - far), -1], [0, 0, 2 * near * far / (near - far), 0]]
        both = [[sum(view[r][k] * lens[k][q] for k in range(4)) for q in range(4)] for r in range(4)]
        shield = n % 2 == 0
        center = [aim[0] + rng.uniform(-900, 900), aim[1] + rng.uniform(-700, 700), rng.uniform(-60, 60)]
        half = rng.uniform(90, 420) if shield else 150.0
        nearer = max(150.0, half * 1.25) if shield else 0.0
        turn = 0.0 if shield else rng.uniform(0, 2 * math.pi)
        mirrored = 0 if shield else rng.randrange(2)
        camera = [round(v * 4096) for row in both for v in row]
        fixed = [round(v * 256) for v in center]
        axes = [round(v * 4096) for v in right + up]
        data.append(struct.pack('<16i6i3f8i', *camera, *axes, *eye, *fixed, round(half * 256),
                                32768 if shield else round(32767 * math.cos(turn)), round(32767 * math.sin(turn)), mirrored, round(nearer * 256)))
        # as the source has it: at its place, facing the camera (the battle's own, in Q12)
        both = [[v / 4096 for v in camera[r * 4:r * 4 + 4]] for r in range(4)]
        right, up = [v / 4096 for v in axes[:3]], [v / 4096 for v in axes[3:]]
        sign = -1 if mirrored else 1
        legs = [[sign * math.cos(turn) * r + math.sin(turn) * u for r, u in zip(right, up)],
                [-sign * math.sin(turn) * r + math.cos(turn) * u for r, u in zip(right, up)]]
        corners = []
        for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            p = [center[k] + half * (x * legs[0][k] + y * legs[1][k]) for k in range(3)] + [1.0]
            corners.append([sum(p[k] * both[k][q] for k in range(4)) for q in range(4)])
        middle = [e - v for e, v in zip(eye, center)]
        away = math.sqrt(sum(v * v for v in middle))
        want.append((corners, 1 - nearer / away))
    out = subprocess.run([str(exe)], input=b''.join(data), check=True, capture_output=True).stdout
    at, worst, depth = 0, 0.0, 0.0
    for corners, share in want:
        count = struct.unpack_from('<I', out, at)[0]
        words = struct.unpack_from(f'<{count}I', out, at + 4)
        at += 4 + 4 * count
        got, state = engine(words)
        assert [st for _, st in got] == [32 << 20, 32 << 20 | 32 << 4, 32 << 4, 0]
        assert (state[0x29][0], state[0x2a][0], state[0x2b][0], state[0x20][0]) == (24 << 16 | 0xc0 | 9 << 24, 0x1111, 0x2222, 0x7fff)
        for (clip, _), true in zip(got, corners):
            for k, half_screen in ((0, 128), (1, 96)):
                worst = max(worst, abs(clip[k] / clip[3] - true[k] / true[3]) * half_screen)
            depth = max(depth, abs(clip[3] * 256 / (true[3] * share) - 1))
    assert at == len(out)
    assert worst < 1 / 30, worst
    assert depth < 0.002, depth
    print(f'{CASES} quads: at most {worst:.4f} pixels off, their distance {depth * 100:.3f}%')


BALL_STUB = r'''
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <math.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef int64_t s64; typedef uint64_t u64; typedef float f32;
#define TRUE 1
#define FALSE 0
#define NDS_SMALL
#define nGCCommonKindFighter 1000
#include <nds/nds_collision_fixed.h>
typedef struct { f32 x, y, z; } Vec3f;
typedef struct FTParts { u8 transform_update_mode, unk_dobjtrans_0x5; f32 unk_dobjtrans_0x10[4][4], mtx_translate[4][4]; } FTParts;
typedef struct { int id; } GObj;
typedef struct DObj { struct DObj *parent; GObj *parent_gobj; struct { struct { Vec3f f; } vec; } translate, rotate, scale; FTParts *parts; } DObj;
#define DOBJ_PARENT_NULL ((DObj *)1)
static struct { int is_use_animlocks; } sFighter;
#define ftGetStruct(g) (&sFighter)
#define ftGetParts(d) ((d)->parts)
static void ndsFtPoseLookJoint(const DObj *d) { (void)d; }
static u32 rootOf(u64 v) { u32 r = (u32)sqrt((double)v); while ((u64)r * r > v) r--; while ((u64)(r + 1u) * (r + 1u) <= v) r++; return r; }
#define ndsHwMathSqrt64 rootOf
static f32 (*sWorld)[4];
static const NDSCfxMtx *ndsJointWorldOf(DObj *d, NDSCfxMtx *scratch) { (void)d; return ndsCfxLoadF32(scratch, sWorld) ? scratch : NULL; }
'''
BALL_MAIN = r'''
int main(void)
{
    struct { s32 mode, latched; f32 local[4][4], world[4][4], translate[3], scale[3]; } in;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    while (fread(&in, sizeof(in), 1, stdin) == 1)
    {
        GObj gobj = { nGCCommonKindFighter }; FTParts own = { 0 }, above = { 0 }; s32 out[5] = { 0 };
        DObj parent = { DOBJ_PARENT_NULL, &gobj }, joint = { &parent, &gobj };
        parent.parts = &above; joint.parts = &own; sWorld = in.world;
        own.transform_update_mode = (u8)in.mode; above.unk_dobjtrans_0x5 = (u8)in.latched;
        for (int i = 0; i < 16; i++) { own.unk_dobjtrans_0x10[i / 4][i % 4] = in.local[i / 4][i % 4]; above.mtx_translate[i / 4][i % 4] = in.latched ? in.world[i / 4][i % 4] : 1e30f; }
        joint.translate.vec.f = (Vec3f){ in.translate[0], in.translate[1], in.translate[2] }; joint.scale.vec.f = (Vec3f){ in.scale[0], in.scale[1], in.scale[2] };
        out[4] = ndsJointWorldBall(&joint, out, &out[3]);
        fwrite(out, sizeof(out), 1, stdout);
    }
    return 0;
}
'''


def turned(rng):
    a, b, c = (rng.uniform(0, 2 * math.pi) for _ in range(3))
    x = [[1, 0, 0], [0, math.cos(a), math.sin(a)], [0, -math.sin(a), math.cos(a)]]
    y = [[math.cos(b), 0, -math.sin(b)], [0, 1, 0], [math.sin(b), 0, math.cos(b)]]
    z = [[math.cos(c), math.sin(c), 0], [-math.sin(c), math.cos(c), 0], [0, 0, 1]]
    product = lambda p, q: [[sum(p[i][k] * q[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
    return product(product(x, y), z)


def test_the_ball_is_where_the_walk_has_it(tmp_path):
    """ndsJointWorldBall against func_ovl2_800EDBA4's product: the joint's local matrix (its vectors' or its own) times its parent's world."""
    text = (ROOT / 'src/port/nds_hurtbox_reject.c').read_text(encoding='utf-8')
    c = tmp_path / 'ball.c'
    c.write_text('\n'.join((BALL_STUB, function(text, 'ndsJointWorldBall'), BALL_MAIN)), encoding='utf-8')
    exe = tmp_path / 'ball.exe'
    subprocess.run(['gcc', '-O1', '-std=gnu11', '-w', '-I', str(ROOT / 'include'), str(c), '-o', str(exe), '-lm'], check=True)
    rng, data, want = random.Random(5), [], []
    for n in range(4000):
        size = rng.uniform(0.6, 1.6)
        uneven = n % 10 == 9
        rows = turned(rng)
        world = [[v * size * (1.1 if uneven and k == 1 else 1) for v in row] + [0.0] for k, row in enumerate(rows)]
        world += [[rng.uniform(-4000, 4000), rng.uniform(-3000, 5000), rng.uniform(-200, 200), 1.0]]
        scale, place = [rng.uniform(2, 14)] * 3, [rng.uniform(-300, 300) for _ in range(3)]
        local = [[v * scale[0] for v in row] + [0.0] for row in turned(rng)] + [place + [1.0]]
        mode, latched = rng.randrange(2), rng.randrange(2)
        junk = [[1e9] * 4] * 4
        data.append(struct.pack('<2i38f', mode, latched, *(v for row in (local if mode else junk) for v in row), *(v for row in world for v in row),
                                *([1e9] * 3 if mode else place), *([1e9] * 3 if mode else scale)))
        at = [sum(place[k] * world[k][q] for k in range(3)) + world[3][q] for q in range(3)]
        want.append((uneven, at, scale[0] * size))
    out = subprocess.run([str(exe)], input=b''.join(data), check=True, capture_output=True).stdout
    far = wide = 0.0
    for (uneven, at, row0), got in zip(want, struct.iter_unpack('<5i', out)):
        assert got[4] == (0 if uneven else 1)
        if not uneven:
            far = max(far, *(abs(g / 4096 - a) for g, a in zip(got, at)))
            wide = max(wide, abs(got[3] / 4096 / row0 - 1))
    assert far < 0.01 and wide < 0.0005, (far, wide)
    print(f'the ball: at most {far:.4f} units off, its size {wide * 100:.4f}%')
