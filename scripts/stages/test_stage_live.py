"""The live half of a stage's GX program (renderer_adapter_stage_live.c) on
the host: the matrix words it writes, multiplied as the geometry engine
multiplies them, against the source's own matrices in double precision."""
import functools
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function  # noqa: E402

LIVE = (ROOT / 'src/port/renderer_adapter_stage_live.c').read_text()
MATH = (ROOT / 'src/port/renderer_adapter_matrix_math.c').read_text()


def _host(source, name):
    text = function(source, name)
    return re.sub(r'__attribute__\(\((?:[^()]|\([^()]*\))*\)\)|NDS_COLD ', '', text)


def _type(name):
    return re.search(rf'typedef struct {name}\s*\{{.*?\}} {name};', LIVE, re.S).group()


CODE = r'''
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef float f32; typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
typedef int64_t s64; typedef uint64_t u64; typedef s32 sb32;
#define TRUE 1
#define FALSE 0
#include <nds/nds_stage_gx.h>
#include <nds/nds_fighter_matrix_index.h>
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct { f32 x, y, z; } Vec3f;
typedef struct { struct { Vec3f eye, at, up; } vec; } CObj;
typedef struct { u8 kind, unk05; } XObj;
typedef struct DObj DObj;
struct DObj { struct { struct { Vec3f f; } vec; } translate, rotate, scale;
              u8 flags, xobjs_num; XObj *xobjs[5]; DObj *parent; struct { void *event32; } anim_joint; };
typedef struct { s32 l1_q30, l2_q30; u32 zero; } NDSRendererAdapterMvpMod1Q;
enum { nGCMatrixKindTra = 18, nGCMatrixKindTraRotRpyR = 27, nGCMatrixKindTraRotRpyRSca = 28,
       nGCMatrixKind46 = 46, nGCMatrixKind48 = 48 };
#define DOBJ_FLAG_HIDDEN 1
#define DOBJ_FLAG_NOTEXTURE 2
#define DOBJ_PARENT_NULL ((DObj *)1)
#define NDS_DIAG(x) ((void)(x))
static u16 gSYSinTable[0x800];
static f32 parent_scale_x = 1.0F;
NDSStageGxProgram gNdsStageGxProgram;
static s32 ndsF32ToFixed(f32 v, u32 bits) { return (s32)llround(ldexp((double)v, (int)bits)); }
static sb32 ndsRendererAdapterFloatPow2ToS32(f32 v, u32 bits, s32 *out)
{ *out = (s32)trunc(ldexp((double)v, (int)bits)); return TRUE; }
static sb32 ndsRendererAdapterMvpParentScaleX(DObj *d, f32 *out) { (void)d; *out = parent_scale_x; return TRUE; }
static void ndsRendererAdapterMvpMod1Q(CObj *c, NDSRendererAdapterMvpMod1Q *out)
{
    double dx = c->vec.at.x - c->vec.eye.x, dz = c->vec.at.z - c->vec.eye.z, d = c->vec.eye.y - c->vec.at.y;
    double e = sqrt(dx * dx + dz * dz), m = sqrt(d * d + e * e);
    out->zero = 0; out->l1_q30 = (s32)llround(d / m * (1 << 30)); out->l2_q30 = (s32)llround(e / m * (1 << 30));
}
#define NDS_STAGE_LIVE_NONE 0xffu
#define NDS_STAGE_LIVE_UNIT_SHIFT 8u
#define NDS_STAGE_LIVE_TRA 0u
#define NDS_STAGE_LIVE_TRA_ROT 1u
#define NDS_STAGE_LIVE_TRA_ROT_SCA 2u
#define NDS_STAGE_LIVE_YAW 3u
#define NDS_STAGE_LIVE_SCREEN 4u
@TYPES@
static NDSStageLive sNdsStageLive;
@CODE@

typedef double Mat[4][4];
static double real(double lo, double hi) { return lo + (hi - lo) * (rand() / (double)RAND_MAX); }
/* The source's sine table has 4,096 steps a turn: angles in the middle of a
 * step, and the step they read. */
#define STEP (2.0 * M_PI / 4096.0)
static f32 angle(void) { return (f32)(((rand() & 0xfff) + 0.5) * STEP); }
static double read(f32 a) { return floor(a / STEP) * STEP; }
static void mul(const Mat a, const Mat b, Mat out)
{
    Mat r; int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { r[i][j] = 0; for (k = 0; k < 4; k++) r[i][j] += a[i][k] * b[k][j]; }
    memcpy(out, r, sizeof(r));
}
/* matrix.c's TraRotRpyRSca: rows X, Y, Z of Rx Ry Rz, each by its scale. */
static void source_local(const DObj *d, u32 kind, Mat m)
{
    double r = kind == 0 || kind > 2 ? 0 : read(d->rotate.vec.f.x), p = kind == 0 || kind > 2 ? 0 : read(d->rotate.vec.f.y),
           y = kind == 0 || kind > 2 ? 0 : read(d->rotate.vec.f.z);
    double s[3] = { 1, 1, 1 };
    if (kind == 2) { s[0] = d->scale.vec.f.x; s[1] = d->scale.vec.f.y; s[2] = d->scale.vec.f.z; }
    Mat out = { { cos(p) * cos(y) * s[0], cos(p) * sin(y) * s[0], -sin(p) * s[0], 0 },
                { (sin(r) * sin(p) * cos(y) - cos(r) * sin(y)) * s[1], (sin(r) * sin(p) * sin(y) + cos(r) * cos(y)) * s[1], sin(r) * cos(p) * s[1], 0 },
                { (cos(r) * sin(p) * cos(y) + sin(r) * sin(y)) * s[2], (cos(r) * sin(p) * sin(y) - sin(r) * cos(y)) * s[2], cos(r) * cos(p) * s[2], 0 },
                { d->translate.vec.f.x, d->translate.vec.f.y, d->translate.vec.f.z, 1 } };
    memcpy(m, out, sizeof(out));
}
static void look_at(const CObj *c, Mat v)
{
    double b[3] = { c->vec.eye.x - c->vec.at.x, c->vec.eye.y - c->vec.at.y, c->vec.eye.z - c->vec.at.z }, r[3], u[3], n;
    const double up[3] = { c->vec.up.x, c->vec.up.y, c->vec.up.z }, e[3] = { c->vec.eye.x, c->vec.eye.y, c->vec.eye.z };
    int i;
    n = sqrt(b[0]*b[0] + b[1]*b[1] + b[2]*b[2]); for (i = 0; i < 3; i++) b[i] /= n;
    r[0] = up[1]*b[2] - up[2]*b[1]; r[1] = up[2]*b[0] - up[0]*b[2]; r[2] = up[0]*b[1] - up[1]*b[0];
    n = sqrt(r[0]*r[0] + r[1]*r[1] + r[2]*r[2]); for (i = 0; i < 3; i++) r[i] /= n;
    u[0] = b[1]*r[2] - b[2]*r[1]; u[1] = b[2]*r[0] - b[0]*r[2]; u[2] = b[0]*r[1] - b[1]*r[0];
    for (i = 0; i < 3; i++) { v[i][0] = r[i]; v[i][1] = u[i]; v[i][2] = b[i]; v[i][3] = 0; }
    v[3][0] = -(e[0]*r[0]+e[1]*r[1]+e[2]*r[2]); v[3][1] = -(e[0]*u[0]+e[1]*u[1]+e[2]*u[2]);
    v[3][2] = -(e[0]*b[0]+e[1]*b[1]+e[2]*b[2]); v[3][3] = 1;
}
static void to_q12(const Mat m, NDSRendererMatrix20p12 *q)
{ int i, j; for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) q->m[i][j] = (s32)llround(m[i][j] * 4096.0); }

static u32 words[64];
/* The engine: MTX_MULT_4x3 onto the loaded camera, then a corner in 1/4096
 * units; every product sum truncated at 12 bits. */
static void engine(u32 camera, u32 world, const s32 corner[3], double clip[4])
{
    s64 m[4][4], v; int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) {
        v = i == 3 ? (s64)(s32)words[camera + 12 + j] << 12 : 0;
        for (k = 0; k < 3; k++) v += (s64)(s32)words[world + i * 3 + k] * (s32)words[camera + k * 4 + j];
        m[i][j] = v >> 12; assert(m[i][j] >= INT32_MIN && m[i][j] <= INT32_MAX);
    }
    for (j = 0; j < 4; j++) {
        v = m[3][j] << 12;
        for (k = 0; k < 3; k++) v += corner[k] * m[k][j];
        clip[j] = (double)(v >> 12) / 4096.0;
    }
}
static double worst_pixel, worst_depth, by_kind[5][2];
static void check(u32 camera, u32 world, u32 scale, const Mat model_view_projection, double reach)
{
    u32 i;
    for (i = 0; i < 8; i++) {
        s32 corner[3]; double clip[4], want[4], x, y; int j, k;
        for (j = 0; j < 3; j++) corner[j] = (s32)(real(-reach, reach) / scale);
        engine(camera, world, corner, clip);
        for (j = 0; j < 4; j++) {
            want[j] = model_view_projection[3][j];
            for (k = 0; k < 3; k++) want[j] += (double)corner[k] * scale * model_view_projection[k][j];
            want[j] /= 256.0;
        }
        /* On the screen, and no nearer than 512 units. */
        if ((want[3] < 2.0) || (fabs(want[0]) > want[3]) || (fabs(want[1]) > want[3])) continue;
        x = fabs(clip[0] / clip[3] - want[0] / want[3]) * 128.0;
        y = fabs(clip[1] / clip[3] - want[1] / want[3]) * 96.0;
        if (x > worst_pixel) worst_pixel = x;
        if (y > worst_pixel) worst_pixel = y;
        x = fabs(clip[2] / clip[3] - want[2] / want[3]) * 16384.0;
        if (x > worst_depth) worst_depth = x;
    }
}
int main(void)
{
    static const u32 scales[] = { 1, 2, 15, 408 };
    u32 trial, i;
    for (i = 0; i < 0x800; i++) gSYSinTable[i] = (u16)lround(sin(i * M_PI / 2048.0) * 32768.0);
    srand(6404);
    for (trial = 0; trial < 4000; trial++) {
        CObj cam; Mat view, persp = { { 0 } }, vp, local, world, mvp; NDSRendererMatrix20p12 look, camera;
        NDSStageGxSegment segment = { .first_word = 0, .word_count = 28, .camera_word = 0, .depth_word = NDS_STAGE_GX_NO_WORD };
        NDSStageGxBinding binding = { .world_word = 16, .scale = scales[trial & 3] };
        NDSStageLiveBoard boards[1]; NDSStageLiveWorld got;
        const u32 kind = trial % 5, roll = (trial / 5) % 4 == 3;
        XObj tra = { nGCMatrixKindTra, 1 }, second = { nGCMatrixKind48, 1 }, whole = { nGCMatrixKindTraRotRpyRSca, 1 };
        XObj own = { nGCMatrixKindTraRotRpyRSca, 1 };
        DObj root = { .xobjs_num = 1, .xobjs = { &tra }, .parent = DOBJ_PARENT_NULL }, d = root;
        const double cot = 1.0 / tan(real(30, 45) * M_PI / 360.0), near = 256, far = 39936;

        cam.vec.at = (Vec3f){ real(-2000, 2000), real(-500, 2000), real(-300, 300) };
        cam.vec.eye = (Vec3f){ cam.vec.at.x + real(-1500, 1500), cam.vec.at.y + real(-1500, 1500), real(2500, 9000) };
        cam.vec.up = roll ? (Vec3f){ real(-0.4, 0.4), 1, real(-0.2, 0.2) } : (Vec3f){ 0, 1, 0 };
        look_at(&cam, view);
        persp[0][0] = cot / (15.0 / 11.0); persp[1][1] = cot; persp[2][2] = (near + far) / (near - far);
        persp[2][3] = -1; persp[3][2] = 2 * near * far / (near - far);
        mul(view, persp, vp); to_q12(view, &look); to_q12(vp, &camera);
        root.translate.vec.f = (Vec3f){ real(-900, 900), real(-900, 900), real(-900, 900) };
        root.xobjs[0] = &whole;
        root.rotate.vec.f = (Vec3f){ 0, angle(), 0 };
        root.scale.vec.f = (Vec3f){ 1, 1, 1 };
        d.translate.vec.f = (Vec3f){ real(-3000, 3000), real(-1000, 3000), real(-3000, 500) };
        d.rotate.vec.f = (Vec3f){ angle(), angle(), angle() };
        d.scale.vec.f = (Vec3f){ real(1, 512) / 256, real(1, 512) / 256, real(1, 512) / 256 };
        for (i = 0; i < 3; i++) { f32 *s = &(&d.scale.vec.f.x)[i]; *s = floorf(*s * 256) / 256; } /* its own 8.8 */
        d.parent = &root;
        parent_scale_x = kind >= NDS_STAGE_LIVE_YAW ? (f32)real(0.5, 2) : 1.0F;
        if (kind >= NDS_STAGE_LIVE_YAW) {
            second.kind = kind == NDS_STAGE_LIVE_YAW ? nGCMatrixKind48 : nGCMatrixKind46;
            d.xobjs_num = 2; d.xobjs[1] = &second;
        } else {
            if (kind != NDS_STAGE_LIVE_TRA_ROT_SCA) own.kind = kind == NDS_STAGE_LIVE_TRA ? nGCMatrixKindTra : nGCMatrixKindTraRotRpyR;
            d.xobjs[0] = &own;
        }
        assert(ndsStageLiveKind(&d) == kind);

        memset(&sNdsStageLive, 0, sizeof(sNdsStageLive));
        sNdsStageLive.boards = boards; sNdsStageLive.segments = 1;
        gNdsStageGxProgram = (NDSStageGxProgram){ .words = words, .segments = &segment, .bindings = &binding };
        for (i = 0; i < 64; i++) words[i] = 0xdeadbeefu;
        ndsStageLiveWriteCamera(&camera);
        ndsStageLiveChainWorld(&d, &got);
        ndsStageLiveWriteWorld(0, &got);
        source_local(&d, kind, local); source_local(&root, 2, world); mul(local, world, world);
        if (kind >= NDS_STAGE_LIVE_YAW) {
            const double sx = parent_scale_x * d.scale.vec.f.x, sy = parent_scale_x * d.scale.vec.f.y, z = read(d.rotate.vec.f.z);
            const double dy = cam.vec.eye.y - cam.vec.at.y, e = hypot(cam.vec.eye.x - cam.vec.at.x, cam.vec.eye.z - cam.vec.at.z);
            const double m = hypot(dy, e), l1 = dy / m, l2 = e / m;
            /* The source's rows, in view space (objdisplay.c:876-1080). */
            Mat rows = { { sx, 0, 0, 0 }, { 0, l2 * sy, l1 * sy, 0 }, { 0, -l1 * sx, l2 * sx, 0 }, { 0, 0, 0, 1 } };
            Mat screen = { { sx * cos(z), sy * sin(z), 0, 0 }, { -sx * sin(z), sy * cos(z), 0, 0 }, { 0, 0, sx, 0 }, { 0, 0, 0, 1 } };
            if (kind == NDS_STAGE_LIVE_SCREEN) memcpy(rows, screen, sizeof(rows));
            ndsStageLiveBoardScale(&boards[0], &d, kind, 0);
            boards[0].words[1] = boards[0].words[3] = boards[0].words[5] = boards[0].words[7] = 0;
            boards[0].words[4] = (u32)boards[0].up_y;
            sNdsStageLive.board_count = 1;
            if (roll && (trial & 8)) { /* last frame's camera had the roll */
                sNdsStageLive.rolled = 1; ndsStageLiveFaceBoardsRolled(&cam, &look);
                cam.vec.up = (Vec3f){ 0, 1, 0 }; look_at(&cam, view); mul(view, persp, vp);
                to_q12(view, &look); to_q12(vp, &camera); ndsStageLiveWriteCamera(&camera);
                look.m[1][0] = 0;
            }
            ndsStageLiveFaceBoards(&look);
            if (roll) { sNdsStageLive.rolled = look.m[1][0] != 0; ndsStageLiveFaceBoardsRolled(&cam, &look); }
            mul(world, view, mvp);
            for (i = 0; i < 3; i++) memcpy(mvp[i], rows[i], sizeof(mvp[i]));
            mul(mvp, persp, mvp);
        } else mul(world, vp, mvp);
        worst_pixel = 0; check(0, 16, binding.scale, mvp, 1200.0);
        if (worst_pixel > by_kind[kind][roll]) by_kind[kind][roll] = worst_pixel;
        segment.depth_word = 9; ndsStageLiveWriteCamera(&camera);
        for (i = 0; i < 4; i++) assert(words[i * 4 + 2] == 0);
    }
    for (i = 0; i < 5; i++) printf("%f %f\n", by_kind[i][0], by_kind[i][1]);
    printf("%f\n", worst_depth);
    return 0;
}
'''


def test_live_words_match_the_source_matrices(tmp_path):
    code = CODE.replace('@TYPES@', '\n'.join(_type(n) for n in (
        'NDSStageLiveWorld', 'NDSStageLiveNode', 'NDSStageLiveBoard', 'NDSStageLive')))
    code = code.replace('@CODE@', '\n'.join(
        [_host(MATH, n) for n in ('ndsRendererAdapterFighterSinFromIndex',
                                  'ndsRendererAdapterFighterCosFromIndex')] +
        [_host(LIVE, n) for n in ('ndsStageLiveKind', 'ndsStageLiveLocal', 'ndsStageLiveCompose',
                                  'ndsStageLiveChainWorld', 'ndsStageLiveWriteTranslation',
                                  'ndsStageLiveWriteWorld', 'ndsStageLiveBoardScale',
                                  'ndsStageLiveFaceBoards', 'ndsStageLiveFaceBoardsRolled',
                                  'ndsStageLiveWriteCamera')]))
    path = tmp_path / 'live.c'
    path.write_text(code)
    binary = tmp_path / 'live.exe'
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-O1', '-Wall', '-Wno-unused-function',
                            '-Wno-dangling-pointer', '-I', str(ROOT / 'include'), str(path), '-o', str(binary), '-lm'],
                           capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    run = subprocess.run([str(binary)], capture_output=True, text=True)
    assert run.returncode == 0, run.stderr
    *pixels, depth = map(float, run.stdout.split())
    print('worst pixels by kind (level, rolled camera)', pixels, 'depth steps', depth)
    assert max(pixels) < 0.5 and depth < 40


TREE = r'''
typedef struct { u16 parent_index; } NDSRendererNativeStageDObj;
#define NDS_RENDERER_ADAPTER_STAGE_DOBJ_COUNT 24
typedef struct { u32 dobj_count, binding_count; DObj *dobjs[24]; NDSRendererNativeStageDObj live_dobjs[24];
                 DObj *binding_dobjs[48]; } NDSRendererAdapterNativeStageWorkspace;
static NDSRendererAdapterNativeStageWorkspace stage;
static u32 hidden[48], shifts; static u8 storage[24 * sizeof(NDSStageLiveNode) + 48 * sizeof(NDSStageLiveBoard) + 4096];
static void ndsStageGxSetBindingHidden_(u32 b, sb32 on) { hidden[b] = on; }
#define ndsStageGxSetBindingHidden ndsStageGxSetBindingHidden_
static u32 loaded(u32 bytes, void **extra) { assert(bytes <= sizeof(storage)); memset(storage, 0xEE, sizeof(storage)); *extra = storage; return 1; }
#define ndsStageGxLoad loaded
@TREE@

static u32 live[24 * 48], fresh[24 * 48];
static double unit(void) { return rand() / (double)RAND_MAX; }
static void pose(DObj *d) /* what a script, a ground routine or a ride does */
{
    const u32 what = rand() % 8;
    if (what < 5) d->translate.vec.f = (Vec3f){ 4000 * unit() - 2000, 3000 * unit() - 800, 2000 * unit() - 1500 };
    if (what == 5 || what == 6) (&d->rotate.vec.f.x)[rand() % 3] = (f32)(7 * unit() - 3.5);
    if (what == 7) (&d->scale.vec.f.x)[rand() % 3] = (f32)(rand() % 500 + 12) / 256;
}
static void compare(const NDSStageGxBinding *rows)
{
    for (u32 b = 0; b < stage.binding_count; b++) for (u32 i = 0; i < 12; i++) {
        const s64 off = (s64)(s32)live[rows[b].world_word + i] - (s32)fresh[rows[b].world_word + i];
        /* A frame multiplies by the parent's world, the load up the chain. */
        assert(llabs(off) <= (i < 9 ? 6 * rows[b].scale : 3));
    }
}
int main(void)
{
    for (u32 i = 0; i < 0x800; i++) gSYSinTable[i] = (u16)lround(sin(i * M_PI / 2048.0) * 32768.0);
    srand(6404);
    u32 moved = 0, still = 0;
    for (u32 trial = 0; trial < 300; trial++) {
        static DObj d[24]; static XObj x[24][2]; static NDSStageGxBinding rows[48]; static u32 script;
        const u32 count = 4 + rand() % 20; u32 own[24], can[24], b = 0;
        NDSStageGxSegment segment = { .first_word = 0, .word_count = 24 * 48, .depth_word = NDS_STAGE_GX_NO_WORD };
        memset(d, 0, sizeof(d)); memset(&stage, 0, sizeof(stage)); memset(&sNdsStageLive, 0, sizeof(sNdsStageLive));
        for (u32 i = 0; i < count; i++) {
            u32 parent = i == 0 ? 0xffff : i - 1, kind = rand() % 5;
            while (i && rand() % 3 == 0 && stage.live_dobjs[parent].parent_index != 0xffff) parent = stage.live_dobjs[parent].parent_index;
            /* Nothing hangs under a billboard. */
            while (i && ndsStageLiveKind(&d[parent]) >= NDS_STAGE_LIVE_YAW) parent = stage.live_dobjs[parent].parent_index;
            if (i == 0) kind = 0;
            d[i].xobjs[0] = &x[i][0]; d[i].xobjs[1] = &x[i][1]; d[i].xobjs_num = kind >= 3 ? 2 : 1;
            x[i][0].kind = kind == 1 ? nGCMatrixKindTraRotRpyR : kind == 2 ? nGCMatrixKindTraRotRpyRSca : nGCMatrixKindTra;
            x[i][1].kind = kind == 3 ? nGCMatrixKind48 : nGCMatrixKind46;
            /* The source's marks: built once, or every frame; a script. */
            own[i] = rand() % 3 == 0; x[i][0].unk05 = x[i][1].unk05 = !own[i];
            if (!own[i] && rand() % 6 == 0) { own[i] = 1; d[i].anim_joint.event32 = &script; }
            can[i] = own[i] || (i && can[parent]);
            d[i].scale.vec.f = (Vec3f){ 1, 1, 1 }; pose(&d[i]); pose(&d[i]);
            d[i].parent = i ? &d[parent] : DOBJ_PARENT_NULL;
            stage.dobjs[i] = &d[i]; stage.live_dobjs[i].parent_index = (u16)parent;
            for (u32 links = rand() % 3; links && b < 48; links--) {
                rows[b] = (NDSStageGxBinding){ .world_word = (u16)(b * 20), .scale = (u16)(1 + rand() % 40) };
                stage.binding_dobjs[b++] = &d[i];
            }
        }
        stage.dobj_count = count; stage.binding_count = b;
        gNdsStageGxProgram = (NDSStageGxProgram){ .words = live, .segments = &segment, .bindings = rows, .segment_mask = 1 };
        memset(live, 0x11, sizeof(live));
        ndsStageLiveArm(&stage);
        assert(sNdsStageLive.segments == 1);
        for (u32 frame = 0; frame < 24; frame++) {
            CObj cam = { .vec = { .eye = { 900, 700 + 40.f * frame, 4000 }, .at = { 30.f * frame, 300, 0 }, .up = { 0, 1, 0 } } };
            Mat view; NDSRendererMatrix20p12 look; const u32 before = gNdsStageLiveMoves;
            u32 touched = 0;
            for (u32 i = 0; i < count && frame; i++) if (own[i] && rand() % 3 == 0) {
                touched = 1; pose(&d[i]);
                if (d[i].anim_joint.event32 && rand() % 3 == 0) d[i].flags ^= rand() % 2 ? DOBJ_FLAG_HIDDEN : DOBJ_FLAG_NOTEXTURE;
            }
            sNdsStageLive.frame++;
            if (ndsStageLiveWatch() != 0) ndsStageLiveApplyHidden(&stage);
            look_at(&cam, view); to_q12(view, &look);
            ndsStageLiveFaceBoards(&look);
            if (touched) moved += gNdsStageLiveMoves != before; else { still++; assert(gNdsStageLiveMoves == before); }
            /* The same frame built from nothing. */
            NDSStageLive kept = sNdsStageLive; NDSStageLiveBoard boards[48]; u32 n = 0;
            gNdsStageGxProgram.words = fresh;
            for (u32 i = 0; i < b; i++) {
                NDSStageLiveWorld world; DObj *of = stage.binding_dobjs[i]; const u32 kind = ndsStageLiveKind(of);
                ndsStageLiveChainWorld(of, &world); ndsStageLiveWriteWorld(i, &world);
                if (kind >= NDS_STAGE_LIVE_YAW) {
                    ndsStageLiveBoardScale(&boards[n], of, kind, i);
                    boards[n].words[1] = boards[n].words[3] = boards[n].words[5] = boards[n].words[7] = 0;
                    boards[n].words[4] = (u32)boards[n].up_y; n++;
                }
                u32 want = (of->flags & DOBJ_FLAG_NOTEXTURE) != 0;
                for (const DObj *up = of; up != DOBJ_PARENT_NULL; up = up->parent) want |= (up->flags & DOBJ_FLAG_HIDDEN) != 0;
                assert(hidden[i] == want);
            }
            sNdsStageLive.boards = boards; sNdsStageLive.board_count = n; ndsStageLiveFaceBoards(&look);
            sNdsStageLive = kept; gNdsStageGxProgram.words = live;
            compare(rows);
        }
        (void)can;
    }
    assert(moved > 3000 && still > 200);
    return 0;
}
'''


def test_watched_trees_follow_every_motion(tmp_path):
    """Arming on random DObj trees, then random motion of what the source
    leaves unmarked: every binding's words stay the ones the whole tree would
    give, and a frame in which nothing moved writes no world."""
    packet = (ROOT / 'src/port/renderer_adapter_stage_packet.c').read_text()
    live = [_host(LIVE, n) for n in re.findall(r'^(?:[A-Za-z_].*[ *])?(ndsStageLive(?:Kind|SinCos|Local|Compose\w*|ChainWorld|'
            r'WriteTranslation|WriteWorld|BoardScale|ApplyHidden|TakeKey|MoveNode|Watch|FaceBoards|FaceBoardsRolled|WriteCamera|'
            r'Watched|Arm|Upright|Bind))\(', LIVE, re.M)]
    math = [_host(MATH, n) for n in ('ndsRendererAdapterFighterSinFromIndex', 'ndsRendererAdapterFighterCosFromIndex')]
    code = CODE[:CODE.index('static u32 words[64];')].replace('@TYPES@', '\n'.join(_type(n) for n in (
        'NDSStageLiveWorld', 'NDSStageLiveNode', 'NDSStageLiveBoard', 'NDSStageLive')))
    code = code.replace('@CODE@', 'typedef u32 NDSStageLiveBits;\nstatic volatile u32 gNdsStageLiveMoves, gNdsStageLiveArms;\n'
                        '#define NDS_STAGE_LIVE_HIDE_FLAGS (DOBJ_FLAG_HIDDEN | DOBJ_FLAG_NOTEXTURE)\n' + '\n'.join(math))
    code += TREE.replace('@TREE@', '\n'.join([_host(packet, 'ndsRendererAdapterStageDObjHiddenInTree')] + live))
    path = tmp_path / 'tree.c'
    path.write_text(code)
    binary = tmp_path / 'tree.exe'
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-O1', '-fno-strict-aliasing', '-Wall', '-Wno-unused',
                            '-Wno-dangling-pointer', '-I', str(ROOT / 'include'), str(path), '-o', str(binary), '-lm'],
                           capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    run = subprocess.run([str(binary)], capture_output=True, text=True)
    assert run.returncode == 0, run.stderr


def test_the_generator_accepts_the_stage_sources(monkeypatch):
    """Its closure policies classify every field the stage owners read; a
    build stops on the first that does not, minutes in."""
    import generate_nds_native_stage as stage
    monkeypatch.setattr(stage, 'strip_c_non_code', functools.lru_cache(None)(stage.strip_c_non_code))
    cache = {}
    for policies in (stage.SOURCE_CLOSURE_POLICIES, stage.SEGMENT0_GENERATED_CLOSURE_POLICIES):
        assert len(stage.build_consumed_closure_rows(ROOT, policies, cache)) == len(policies)
