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
#include <nds/nds_arm_fixed.h>
#include <nds/nds_stage_gx.h>
#include <nds/nds_hwmath_unit.h>
#define NDS_STAGE_JUNGLE 1
#define NDS_STAGE_YOSTER 1
#define NDS_STAGE_INISHIE 1
#define NDS_RENDERER_ADAPTER_MVP_RECALC_Z_0X46_KIND 0x46u
#define NDS_STAGE_LIVE_HAS_ACTORS 1
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct { f32 x, y, z; } Vec3f;
typedef struct { struct { Vec3f eye, at, up; } vec; } CObj;
typedef struct { u8 kind, unk05; } XObj;
typedef struct DObj DObj; typedef struct GObj GObj;
struct DObj { f32 anim_wait; GObj *parent_gobj; struct { struct { Vec3f f; } vec; } translate, rotate, scale;
              u8 flags, xobjs_num; XObj *xobjs[5]; DObj *parent; struct { void *event32; } anim_joint; };
typedef struct NDSRelocLoadedFile NDSRelocLoadedFile;
#define NDS_RENDERER_ADAPTER_STAGE_DOBJ_COUNT 24
#define NDS_RENDERER_ADAPTER_STAGE_SEGMENT_COUNT 8
typedef u32 __attribute__((may_alias)) NDSStageLiveBits;
typedef struct { s32 l1_q30, l2_q30; u32 zero; } NDSRendererAdapterMvpMod1Q;
enum { nGCMatrixKindTra = 18, nGCMatrixKindRotRpyR = 26, nGCMatrixKindTraRotRpyR = 27, nGCMatrixKindTraRotRpyRSca = 28,
       nGCMatrixKindRecalcRotRpyRSca = 44, nGCMatrixKind46 = 46, nGCMatrixKind48 = 48 };
#define DOBJ_FLAG_HIDDEN 1
#define DOBJ_FLAG_NOTEXTURE 2
#define DOBJ_PARENT_NULL ((DObj *)1)
#define NDS_DIAG(x) ((void)(x))
static u16 gSYSinTable[0x800];
const u16 *ndsFtrLeanSinTable(void) { return gSYSinTable; }     /* its rising quarter comes first */
static f32 parent_scale_x = 1.0F;
NDSStageGxProgram gNdsStageGxProgram;
static s32 ndsF32ToFixed(f32 v, u32 bits) { return (s32)llround(ldexp((double)v, (int)bits)); }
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
#define NDS_STAGE_LIVE_EYE 3u
#define NDS_STAGE_LIVE_YAW 4u
#define NDS_STAGE_LIVE_SCREEN 5u
#define NDS_STAGE_LIVE_KIND_EYE 40u
#define NDS_STAGE_LIVE_ACTOR_GOBJS 3u
#define NDS_STAGE_LIVE_GROUPS 16u
@TYPES@
static NDSStageLive sNdsStageLive;
@CODE@

typedef double Mat[4][4];
static double real(double lo, double hi) { return lo + (hi - lo) * (rand() / (double)RAND_MAX); }
/* The source's sines are its table's, 4,096 steps a turn: a half period of
 * 2,048 entries whose last is 0 again (sys/sintable.c). Angles in the middle
 * of a step, and what the source reads for them. */
#define STEP (2.0 * M_PI / 4096.0)
static void sines(void) { for (u32 i = 0; i < 0x800; i++) gSYSinTable[i] = (u16)lround(sin(i * M_PI / 2047.0) * 32768.0); }
static f32 angle(void) { return (f32)(((rand() & 0xfff) + 0.5) * STEP); }
static double tabled(double a, u32 ahead)
{
    const u32 k = ((u32)(s32)floor(a / STEP) + ahead) & 0xfff;
    return (k & 0x800 ? -1 : 1) * (gSYSinTable[k & 0x7ff] / 32768.0);
}
#define SIN(a) tabled(a, 0)
#define COS(a) tabled(a, 0x400)
static void mul(const Mat a, const Mat b, Mat out)
{
    Mat r; int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { r[i][j] = 0; for (k = 0; k < 4; k++) r[i][j] += a[i][k] * b[k][j]; }
    memcpy(out, r, sizeof(r));
}
/* matrix.c's TraRotRpyRSca: rows X, Y, Z of Rx Ry Rz, each by its scale. */
static void source_local(const DObj *d, u32 kind, Mat m)
{
    const int turns = kind >= 1 && kind <= 3;
    double r = turns ? d->rotate.vec.f.x : 0, p = turns ? d->rotate.vec.f.y : 0, y = turns ? d->rotate.vec.f.z : 0;
    double s[3] = { 1, 1, 1 };
    if (kind == 2) { s[0] = d->scale.vec.f.x; s[1] = d->scale.vec.f.y; s[2] = d->scale.vec.f.z; }
    Mat out = { { COS(p) * COS(y) * s[0], COS(p) * SIN(y) * s[0], -SIN(p) * s[0], 0 },
                { (SIN(r) * SIN(p) * COS(y) - COS(r) * SIN(y)) * s[1], (SIN(r) * SIN(p) * SIN(y) + COS(r) * COS(y)) * s[1], SIN(r) * COS(p) * s[1], 0 },
                { (COS(r) * SIN(p) * COS(y) + SIN(r) * SIN(y)) * s[2], (COS(r) * SIN(p) * SIN(y) - SIN(r) * COS(y)) * s[2], COS(r) * COS(p) * s[2], 0 },
                { d->translate.vec.f.x, d->translate.vec.f.y, d->translate.vec.f.z, 1 } };
    memcpy(m, out, sizeof(out));
}
/* objdisplay.c case 40 (func_80010918): the DObj's own turn, then a facing
 * whose Z runs to the eye. */
static void source_eye(const DObj *d, const CObj *c, Mat m)
{
    const double t[3] = { d->translate.vec.f.x, d->translate.vec.f.y, d->translate.vec.f.z };
    double x = t[0] - c->vec.eye.x, y = t[1] - c->vec.eye.y, z = t[2] - c->vec.eye.z, n = sqrt(x*x + y*y + z*z), h;
    x /= n; y /= n; z /= n; h = sqrt(x*x + z*z);
    Mat own, face = { { -z / h, 0, x / h, 0 }, { -y * x / h, h, -y * z / h, 0 }, { -x, -y, -z, 0 }, { t[0], t[1], t[2], 1 } };
    source_local(d, 3, own); own[3][0] = own[3][1] = own[3][2] = 0;
    mul(own, face, m);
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
static double worst_pixel, worst_depth, by_kind[6][2];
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
    sines();
    srand(6404);
    for (trial = 0; trial < 4000; trial++) {
        CObj cam; Mat view, persp = { { 0 } }, vp, local, world, mvp; NDSRendererMatrix20p12 look, camera;
        NDSStageGxSegment segment = { .first_word = 0, .word_count = 28, .camera_word = 0, .depth_word = NDS_STAGE_GX_NO_WORD };
        NDSStageGxBinding binding = { .world_word = 16, .scale = scales[trial & 3] };
        NDSStageLiveBoard boards[1]; NDSStageLiveWorld got;
        const u32 kind = trial % 6, roll = (trial / 6) % 4 == 3;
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
            /* A screen billboard is 46, 0x46 (a plant's after a blow) or 44, which
             * never turns: the Great Fox's lights and thrusters, Saffron City's one. */
            static const u32 screens[] = { nGCMatrixKind46, 0x46, nGCMatrixKindRecalcRotRpyRSca };
            second.kind = kind == NDS_STAGE_LIVE_YAW ? nGCMatrixKind48 : screens[(trial / 6) % 3];
            if (second.kind == 0x46) d.scale.vec.f = (Vec3f){ 3, 5, 7 };    /* which it does not read */
            d.xobjs_num = 2; d.xobjs[1] = &second;
        } else if (kind == NDS_STAGE_LIVE_EYE) {
            own.kind = NDS_STAGE_LIVE_KIND_EYE; second.kind = nGCMatrixKindRotRpyR;
            d.xobjs_num = 2; d.xobjs[0] = &own; d.xobjs[1] = &second; d.parent = DOBJ_PARENT_NULL;
        } else {
            if (kind != NDS_STAGE_LIVE_TRA_ROT_SCA) own.kind = kind == NDS_STAGE_LIVE_TRA ? nGCMatrixKindTra : nGCMatrixKindTraRotRpyR;
            d.xobjs[0] = &own;
        }
        assert(ndsStageLiveKind(&d) == kind);

        memset(&sNdsStageLive, 0, sizeof(sNdsStageLive));
        sNdsStageLive.boards = boards; sNdsStageLive.segments = 1; sNdsStageLive.cobj = &cam; sNdsStageLive.sines = gSYSinTable;
        gNdsStageGxProgram = (NDSStageGxProgram){ .words = words, .segments = &segment, .bindings = &binding };
        for (i = 0; i < 64; i++) words[i] = 0xdeadbeefu;
        ndsStageLiveWriteCamera(&camera);
        ndsStageLiveChainWorld(&d, &got);
        ndsStageLiveWriteWorld(0, &got, 1);
        source_local(&d, kind, local); source_local(&root, 2, world); mul(local, world, world);
        if (kind == NDS_STAGE_LIVE_EYE) source_eye(&d, &cam, world);
        if (kind >= NDS_STAGE_LIVE_YAW) {
            const double sx = second.kind == 0x46 ? 1 : parent_scale_x * d.scale.vec.f.x,
                         sy = second.kind == 0x46 ? 1 : parent_scale_x * d.scale.vec.f.y,
                         z = second.kind == nGCMatrixKindRecalcRotRpyRSca ? 0 : d.rotate.vec.f.z;
            const double dy = cam.vec.eye.y - cam.vec.at.y, e = hypot(cam.vec.eye.x - cam.vec.at.x, cam.vec.eye.z - cam.vec.at.z);
            const double m = hypot(dy, e), l1 = dy / m, l2 = e / m;
            /* The source's rows, in view space (objdisplay.c:876-1080). */
            Mat rows = { { sx, 0, 0, 0 }, { 0, l2 * sy, l1 * sy, 0 }, { 0, -l1 * sx, l2 * sx, 0 }, { 0, 0, 0, 1 } };
            Mat screen = { { sx * COS(z), sy * SIN(z), 0, 0 }, { -sx * SIN(z), sy * COS(z), 0, 0 }, { 0, 0, sx, 0 }, { 0, 0, 0, 1 } };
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
    for (i = 0; i < 6; i++) printf("%f %f\n", by_kind[i][0], by_kind[i][1]);
    printf("%f\n", worst_depth);
    return 0;
}
'''


def test_live_words_match_the_source_matrices(tmp_path):
    code = CODE.replace('@TYPES@', '\n'.join(_type(n) for n in (
        'NDSStageLiveWorld', 'NDSStageLiveRow', 'NDSStageLiveGroup', 'NDSStageLiveChange', 'NDSStageLiveNode', 'NDSStageLiveBoard', 'NDSStageLiveActor',
        'NDSStageLive')))
    code = code.replace('@CODE@', '\n'.join(
        [_host(MATH, n) for n in ('ndsRendererAdapterFighterSinFromIndex',
                                  'ndsRendererAdapterFighterCosFromIndex')] +
        [_host(LIVE, n) for n in ('ndsStageLiveKind', 'ndsStageLiveSinCos', 'ndsStageLiveCompose',
                                  'ndsStageLiveFaceEye', 'ndsStageLiveQ12', 'ndsStageLiveLocal',
                                  'ndsStageLiveChainWorld', 'ndsStageLiveWriteWorld', 'ndsStageLiveBoardScale',
                                  'ndsStageLiveFaceBoards', 'ndsStageLiveFaceBoardsRolled',
                                  'ndsStageLivePut16', 'ndsStageLiveWriteCamera')]))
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
typedef struct { u16 texture_id_curr, texture_id_next; f32 lfrac, palette_id; } MObj;
typedef struct { u32 dobj_count, binding_count; DObj *dobjs[24]; NDSRendererNativeStageDObj live_dobjs[24];
                 DObj *binding_dobjs[48]; MObj *material_mobjs[4]; } NDSRendererAdapterNativeStageWorkspace;
static NDSRendererAdapterNativeStageWorkspace stage;
static u32 hidden[48]; static u8 storage[8192] __attribute__((aligned(32)));
static void ndsStageGxSetBindingHidden_(u32 b, sb32 on) { hidden[b] = on; }
#define ndsStageGxSetBindingHidden ndsStageGxSetBindingHidden_
static u32 room;
static u32 loaded(u32 bytes, void **extra) { assert(bytes <= sizeof(storage)); room = bytes; memset(storage, 0xEE, sizeof(storage)); *extra = storage; return 1; }
#define ndsStageGxLoad loaded
/* A picture and a palette that turn, five shown in all: the last of the storage. */
static u32 turning(u32 *shown) { *shown = 5; return 2; }
static u32 turns(NDSStageGxTurn *rows, NDSStageGxTurnWords *words)
{
    assert((u8 *)(void *)(words + 5) == storage + room);
    memset(rows, 0xAB, 2 * sizeof(*rows)); memset(words, 0xAB, 5 * sizeof(*words));
    rows[0].material = 3; rows[0].kind = NDS_STAGE_GX_TURN_PICTURE;
    rows[1].material = 1; rows[1].kind = NDS_STAGE_GX_TURN_PALETTE;
    return 2;
}
#define ndsStageGxTurnCount turning
#define ndsStageGxTurns turns
#define NDS_TICK_HUD 1
#define AOBJ_ANIM_NULL (-1.0F)
#define NDS_FCMP_EQ_C(x, c) ((x) == (c))
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
enum { nGRKindPupupu = 6 };
struct GObj { u32 id; };
static struct { u32 gkind; } battle, *gSCManagerBattleState = &battle;
static GObj made[4], *gGRCommonLayerGObjs[4];
static struct { DObj *dobjs[1]; } lines, *gMPCollisionYakumonoDObjs = &lines; static s32 gMPCollisionYakumonosNum = 1;
static volatile u32 gNdsAnimAttachCount, gNdsStageLiveStirred;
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
    sines();
    srand(6404);
    u32 moved = 0, still = 0, quiet = 0, asked = 0, found = 0;
    for (u32 trial = 0; trial < 300; trial++) {
        static DObj d[24]; static XObj x[24][2]; static NDSStageGxBinding rows[48]; static u32 script;
        const u32 count = 4 + rand() % 20, gobjs = 1 + rand() % 4; u32 own[24], can[24], b = 0;
        /* Who moves a GObj: scripts alone, or (1) the ground, which made it,
         * or (2) scripts, and the ground the one DObj of a collision line. */
        u32 driven[4]; battle.gkind = rand() % 9; lines.dobjs[0] = NULL;
        for (u32 g = 0; g < 4; g++) {
            driven[g] = rand() % 3 ? 0 : 1 + rand() % 2;
            if (driven[g] == 1 && battle.gkind == nGRKindPupupu) driven[g] = 0;     /* it makes none that it moves */
            if (driven[g] == 2 && g != 1) driven[g] = 0;
            gGRCommonLayerGObjs[g] = driven[g] == 1 ? NULL : &made[g];
        }
        NDSStageGxSegment segment = { .first_word = 0, .word_count = 24 * 48, .depth_word = NDS_STAGE_GX_NO_WORD };
        memset(d, 0, sizeof(d)); memset(&stage, 0, sizeof(stage)); memset(&sNdsStageLive, 0, sizeof(sNdsStageLive));
        for (u32 i = 0; i < count; i++) {
            u32 parent = i == 0 ? 0xffff : i - 1, kind = rand() % 5;   /* 3, 4: billboards */
            const u32 g = i * gobjs / count, root = i == 0 || (i - 1) * gobjs / count != g;
            while (i && rand() % 3 == 0 && stage.live_dobjs[parent].parent_index != 0xffff) parent = stage.live_dobjs[parent].parent_index;
            /* Nothing hangs under a billboard. */
            while (i && ndsStageLiveKind(&d[parent]) >= NDS_STAGE_LIVE_YAW) parent = stage.live_dobjs[parent].parent_index;
            if (root) { kind = 0; parent = 0xffff; }
            d[i].parent_gobj = &made[g]; d[i].anim_wait = rand() % 2 ? 5.0F : AOBJ_ANIM_NULL;
            d[i].xobjs[0] = &x[i][0]; d[i].xobjs[1] = &x[i][1]; d[i].xobjs_num = kind >= 3 ? 2 : 1;
            x[i][0].kind = kind == 1 ? nGCMatrixKindTraRotRpyR : kind == 2 ? nGCMatrixKindTraRotRpyRSca : nGCMatrixKindTra;
            x[i][1].kind = kind == 3 ? nGCMatrixKind48 : nGCMatrixKind46;
            /* The source's marks: built once, or every frame; a script. */
            own[i] = rand() % 3 == 0; x[i][0].unk05 = x[i][1].unk05 = !own[i];
            if (!own[i] && rand() % 6 == 0) { own[i] = 1; d[i].anim_joint.event32 = &script; }
            can[i] = own[i] || (!root && can[parent]);
            if (g == 1 && driven[1] == 2 && own[i] && lines.dobjs[0] == NULL) lines.dobjs[0] = &d[i];
            d[i].scale.vec.f = (Vec3f){ 1, 1, 1 }; pose(&d[i]); pose(&d[i]);
            d[i].parent = !root ? &d[parent] : DOBJ_PARENT_NULL;
            stage.dobjs[i] = &d[i]; stage.live_dobjs[i].parent_index = (u16)parent;
            for (u32 links = rand() % 3; links && b < 48; links--) {
                rows[b] = (NDSStageGxBinding){ .world_word = (u16)(b * 20), .scale = (u16)(1 + rand() % 40) };
                stage.binding_dobjs[b++] = &d[i];
            }
        }
        stage.dobj_count = count; stage.binding_count = b;
        gNdsStageGxProgram = (NDSStageGxProgram){ .words = live, .segments = &segment, .bindings = rows, .segment_mask = 1 };
        memset(live, 0x11, sizeof(live));
        static MObj mobjs[4];
        for (u32 i = 0; i < 4; i++) stage.material_mobjs[i] = &mobjs[i];
        ndsStageLiveArm(&stage);
        assert(sNdsStageLive.segments == 1);
        assert(sNdsStageLive.turn_count == 2 && sNdsStageLive.turns[0].watch == &mobjs[3].texture_id_curr &&
               sNdsStageLive.turns[1].watch == (const u16 *)(const void *)&mobjs[1].palette_id + 1);
        for (u32 frame = 0; frame < 60; frame++) {
            CObj cam = { .vec = { .eye = { 900, 700 + 40.f * frame, 4000 }, .at = { 30.f * frame, 300, 0 }, .up = { 0, 1, 0 } } };
            Mat view; NDSRendererMatrix20p12 look; const u32 before = gNdsStageLiveMoves;
            u32 touched = 0;
            for (u32 i = 0; i < count && frame; i++) if (own[i]) {
                /* A script runs, ends with a last step, and may be attached again. */
                if (driven[i * gobjs / count] != 1 && &d[i] != lines.dobjs[0]) {
                    if (d[i].anim_wait == AOBJ_ANIM_NULL) {
                        if (rand() % 90) continue;
                        d[i].anim_wait = 5.0F; gNdsAnimAttachCount++;
                    } else if (rand() % 12 == 0) { d[i].anim_wait = AOBJ_ANIM_NULL; }
                }
                if (rand() % 3) continue;
                touched = 1; pose(&d[i]);
                if (d[i].anim_joint.event32 && rand() % 3 == 0) d[i].flags ^= rand() % 2 ? DOBJ_FLAG_HIDDEN : DOBJ_FLAG_NOTEXTURE;
            }
            if (rand() % 20 == 0) gNdsAnimAttachCount++;        /* some fighter's */
            if (ndsStageLiveWatch() != 0) ndsStageLiveApplyHidden(&stage);
            for (u32 g = 0; g < sNdsStageLive.group_count; g++) { quiet += sNdsStageLive.groups[g].quiet; asked++; }
            look_at(&cam, view); to_q12(view, &look);
            ndsStageLiveFaceBoards(&look);
            if (touched) moved += gNdsStageLiveMoves != before; else { still++; assert(gNdsStageLiveMoves == before); }
            /* The same frame built from nothing. */
            NDSStageLive kept = sNdsStageLive; NDSStageLiveBoard boards[48]; u32 n = 0;
            gNdsStageGxProgram.words = fresh;
            for (u32 i = 0; i < b; i++) {
                NDSStageLiveWorld world; DObj *of = stage.binding_dobjs[i]; const u32 kind = ndsStageLiveKind(of);
                ndsStageLiveChainWorld(of, &world); ndsStageLiveWriteWorld(i, &world, 1);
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
        /* A hand no one told the watch about shows within a round, and the
         * GObj is read every frame from then on. */
        assert(gNdsStageLiveStirred == found);
        for (u32 g = 0, r = 0; g < sNdsStageLive.group_count; r += sNdsStageLive.groups[g].count, g++) {
            NDSStageLiveGroup *const group = &sNdsStageLive.groups[g]; DObj *const it = sNdsStageLive.rows[r].dobj;
            u32 frames = 0;
            if (!group->quiet) continue;
            it->translate.vec.f.x += 100;
            while (gNdsStageLiveStirred == found) { ndsStageLiveWatch(); assert(++frames <= 8 * sNdsStageLive.group_count + 1); }
            found++; assert(!group->quiet && group->driven);
            const u32 moves = gNdsStageLiveMoves; it->translate.vec.f.x += 100; ndsStageLiveWatch();
            assert(gNdsStageLiveMoves != moves && !group->quiet);
            break;
        }
    }
    assert(moved > 3000 && still > 200 && quiet * 4 > asked && found > 40);
    return 0;
}
'''


def test_watched_trees_follow_every_motion(tmp_path):
    """Arming on random DObj trees, then random motion of what the source
    leaves unmarked: every binding's words stay the ones the whole tree would
    give, and a frame in which nothing moved writes no world."""
    packet = (ROOT / 'src/port/renderer_adapter_stage_packet.c').read_text()
    live = [_host(LIVE, n) for n in re.findall(r'^(?:[A-Za-z_].*[ *])?(ndsStageLive(?:Kind|SinCos|Compose|FaceEye|Q12|Local|'
            r'ChainWorld|WriteWorld|BoardScale|ApplyHidden|Mark|TurnMark|MoveNode|WatchRows|ScriptsEnded|Watch|FaceBoards|Watched|'
            r'Driven|GroupFor|Upright|Bind|TakeTurns|Arm))\(',
            LIVE, re.M)]
    math = [_host(MATH, n) for n in ('ndsRendererAdapterFighterSinFromIndex', 'ndsRendererAdapterFighterCosFromIndex')]
    code = CODE[:CODE.index('static u32 words[64];')].replace('@TYPES@', '\n'.join(_type(n) for n in (
        'NDSStageLiveWorld', 'NDSStageLiveRow', 'NDSStageLiveGroup', 'NDSStageLiveChange', 'NDSStageLiveNode', 'NDSStageLiveBoard', 'NDSStageLiveActor',
        'NDSStageLive', 'NDSStageLiveSource')))
    code = code.replace('#define NDS_STAGE_LIVE_HAS_ACTORS 1', '#define NDS_STAGE_LIVE_HAS_ACTORS 0')
    code = code.replace('@CODE@', '#define NDS_STAGE_LIVE_ACTOR_DRAWS 9u\n#define NDS_STAGE_LIVE_NODES 45u\n'
                        'static volatile u32 gNdsStageLiveMoves, gNdsStageLiveArms;\n'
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


ACTORS = r'''
#define NDS_NDL_KIND_COUNT 9u
#define NDS_STAGE_LIVE_ACTOR_DRAWS 9u
#define NDS_STAGE_LIVE_ACTOR_DOBJS 21u
enum { nGRKindJungle = 2, nGRKindYoster = 5, nGRKindInishie = 8, nGCCommonKindItem = 1013 };
#define MOBJ_FLAG_ALPHA 1u
typedef struct MObj { struct { struct { struct { u8 r, g, b, a; } s; } primcolor; void **sprites; u32 flags; } sub;
                      struct MObj *next; u16 texture_id_curr; } MObj;
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
struct NDSRelocLoadedFile { u8 *data; u32 asset_id, data_size; };
struct GObj { u32 id; DObj *root; };
typedef struct { u32 words[2]; } Gfx;
#define DObjGetStruct(g) ((g)->root)
static u8 bank[0x1000]; static NDSRelocLoadedFile file = { bank, 154, sizeof(bank) };
static struct { u32 gkind; } battle, *gSCManagerBattleState = &battle;
static GObj gobj[3]; static u32 refused;
static void *ndsGRYosterCloudGObj(u32 i) { return &gobj[i]; }
static void *ndsGRJungleTaruCannGObj(void) { return &gobj[0]; }
static void *ndsGRInishiePakkunGObj(u32 i) { return &gobj[i]; }
static u32 ndsRendererAdapterMaterialFlags(const MObj *m) { return m->sub.flags; }
static const void *ndsRendererAdapterReadPointerEntry(void **table, s32 i) { return table[i]; }
static u8 bank107[0x4000]; static NDSRelocLoadedFile palettes = { bank107, 107, sizeof(bank107) };
static const NDSRelocLoadedFile *ndsRelocFindLoadedFileByAsset(u32 id) { return id == 107 ? &palettes : NULL; }
static u32 ndsStageGCDrawAllLoopNdlGroundKind(void *g) { (void)g; return refused ? NDS_NDL_KIND_COUNT : 1; }
static NDSRelocLoadedFile *ndsRelocFindLoadedFileContaining(const void *p, u32 n)
{ return (const u8 *)p >= bank && (const u8 *)p + n <= bank + sizeof(bank) ? &file : NULL; }
@ACTORS@
static DObj dobj[21]; static XObj kinds[21][2]; static MObj mobj[21];
static void node(u32 i, s32 parent, s32 sibling_of, u32 first, u32 second, u32 list)
{
    dobj[i] = (DObj){ .xobjs_num = second ? 2 : 1, .xobjs = { &kinds[i][0], &kinds[i][1] },
                      .parent = parent < 0 ? DOBJ_PARENT_NULL : &dobj[parent], .dv = list ? bank + list : NULL,
                      .mobj = list ? &mobj[i] : NULL };
    kinds[i][0].kind = first; kinds[i][1].kind = second;
    if (sibling_of >= 0) dobj[sibling_of].sib_next = &dobj[i]; else if (parent >= 0) dobj[parent].child = &dobj[i];
}
int main(void)
{
    NDSStageLiveSource sources[60]; DObj *draws[9]; u32 g, j, i, polygons[9];
    NDSStageLiveActor actors[9];
    /* gryoster.c: root, three mids, a puff added under each. */
    battle.gkind = nGRKindYoster;
    for (g = 0; g < 3; g++) {
        const u32 r = g * 7;
        node(r, -1, -1, nGCMatrixKindTra, 0, 0); gobj[g].root = &dobj[r];
        for (j = 0; j < 3; j++) node(r + 1 + j, (s32)r, j ? (s32)(r + j) : -1, nGCMatrixKindTra, 0, 0);
        for (j = 0; j < 3; j++) node(r + 4 + j, (s32)(r + 1 + j), -1, nGCMatrixKindTra, nGCMatrixKind48, 0x580);
    }
    assert(ndsStageLiveFindActors(sources, 30, draws) == 21);
    for (g = 0; g < 3; g++) {
        const u32 at = 30 + g * 7;
        assert(sources[at].dobj == &dobj[g * 7] && sources[at].parent == NDS_STAGE_LIVE_NONE && sNdsStageLive.actor_gobjs[g] == &gobj[g]);
        for (j = 0; j < 3; j++) {
            assert(sources[at + 1 + 2 * j].dobj == &dobj[g * 7 + 1 + j] && sources[at + 1 + 2 * j].parent == at && !sources[at + 1 + 2 * j].draws);
            assert(sources[at + 2 + 2 * j].dobj == &dobj[g * 7 + 4 + j] && sources[at + 2 + 2 * j].parent == at + 1 + 2 * j && sources[at + 2 + 2 * j].draws);
            assert(draws[g * 3 + j] == &dobj[g * 7 + 4 + j]);
        }
    }
    /* A puff's alpha is its material's; none is hidden, never alpha 0 (a wireframe). */
    sNdsStageLive.actors = actors; sNdsStageLive.actor_count = 9; sNdsStageLive.actor_opaque = 0x011f00c0u;
    for (i = 0; i < 9; i++) actors[i] = (NDSStageLiveActor){ .dobj = draws[i], .polygon = &polygons[i], .shown = ~0u };
    for (u32 a = 0; a < 256; a++) {
        for (i = 0; i < 21; i++) mobj[i].sub.primcolor.s.a = (u8)(a + i);
        ndsStageLiveShowActors();
        for (i = 0; i < 9; i++) {
            const u32 alpha = (u8)(a + (u32)(draws[i] - dobj)) >> 3;
            assert(polygons[i] == (alpha ? 0x010000c0u | alpha << 16 : 0x011f0000u));
        }
    }
    actors[4].hidden = 1; ndsStageLiveShowActors(); assert(polygons[4] == 0x011f0000u);
    /* Anything the program was not compiled for draws the old way. */
    refused = 1; assert(!ndsStageLiveFindActors(sources, 30, draws)); refused = 0;
    dobj[4].dv = bank + 0x588; assert(!ndsStageLiveFindActors(sources, 30, draws)); dobj[4].dv = bank + 0x580;
    dobj[20].dv = NULL; assert(!ndsStageLiveFindActors(sources, 30, draws)); dobj[20].dv = bank + 0x580;
    dobj[2].xobjs_num = 2; kinds[2][1].kind = 99; assert(!ndsStageLiveFindActors(sources, 30, draws)); dobj[2].xobjs_num = 1;
    node(3, 0, 2, nGCMatrixKindTra, 0, 0); assert(!ndsStageLiveFindActors(sources, 30, draws));
    /* grjungle.c: the eye-facing root and the cask under it. */
    battle.gkind = nGRKindJungle; file.asset_id = 158;
    node(0, -1, -1, NDS_STAGE_LIVE_KIND_EYE, nGCMatrixKindRotRpyR, 0); node(1, 0, -1, nGCMatrixKindTraRotRpyRSca, 0, 0xa08);
    assert(ndsStageLiveFindActors(sources, 34, draws) == 2 && sources[35].parent == 34 && draws[0] == &dobj[1]);
    battle.gkind = 6; assert(!ndsStageLiveFindActors(sources, 34, draws));
    /* itpakkun.c: two items of one billboard each. */
    battle.gkind = nGRKindInishie; file.asset_id = 155;
    for (g = 0; g < 2; g++) {
        node(g, -1, -1, nGCMatrixKindTra, nGCMatrixKind48, 0xb40); gobj[g] = (GObj){ nGCCommonKindItem, &dobj[g] };
        mobj[g] = (MObj){ .sub.flags = MOBJ_FLAG_ALPHA };
    }
    assert(ndsStageLiveFindActors(sources, 27, draws) == 2 && draws[0] == &dobj[0] && draws[1] == &dobj[1]);
    assert(sNdsStageLive.actor_asset.data == bank && sNdsStageLive.actor_asset.bytes == sizeof(bank));
    assert(sNdsStageLive.actor_asset.palette == bank107 + 0x3620);
    mobj[1].next = &mobj[0]; assert(!ndsStageLiveFindActors(sources, 27, draws)); mobj[1].next = NULL;
    gobj[1].id = 5; assert(!ndsStageLiveFindActors(sources, 27, draws)); gobj[1].id = nGCCommonKindItem;
    /* A blow has made one 0x46: the program was not compiled for less, it draws the old way. */
    kinds[0][1].kind = 0x46; assert(!ndsStageLiveFindActors(sources, 27, draws)); kinds[0][1].kind = nGCMatrixKind48;
    /* The mouth is the MObj's image, and a plant is opaque whatever its primitive colour says. */
    {
        void *sprites[4] = { bank + 0x968, bank + 0x860, bank + 0x758, NULL }; u32 words[2][3] = { { 0 } };
        assert(ndsStageLiveFindActors(sources, 27, draws) == 2);
        sNdsStageLive.actor_count = 2; sNdsStageLive.actor_images = 3;
        for (i = 0; i < 3; i++) sNdsStageLive.actor_faces[i] = (NDSStageGxActorFace){ sprites[i], 0x1000 + i, 0x2000 + i };
        for (g = 0; g < 2; g++) { actors[g] = (NDSStageLiveActor){ .dobj = draws[g], .polygon = words[g], .shown = ~0u, .image = -1 }; mobj[g].sub.sprites = sprites; }
        for (i = 0; i < 9; i++) {
            mobj[0].texture_id_curr = i % 3; mobj[1].texture_id_curr = i / 3; ndsStageLiveShowActors();
            assert(words[0][1] == 0x1000 + i % 3 && words[0][2] == 0x2000 + i % 3 && words[1][1] == 0x1000 + i / 3 && words[1][2] == 0x2000 + i / 3);
            assert(words[0][0] == 0x011f00c0u && words[1][0] == 0x011f00c0u);
        }
        actors[1].hidden = 1; ndsStageLiveShowActors(); assert(words[1][0] == 0x011f0000u && words[0][0] == 0x011f00c0u);
    }
    return 0;
}
'''


def test_ground_actors_are_found_and_shown(tmp_path):
    """Yoshi's Island's clouds, Congo Jungle's barrel and Mushroom Kingdom's
    plants: their trees in the program's order, a puff's alpha in its polygon
    word and a plant's mouth in its texture words."""
    packet = (ROOT / 'src/port/renderer_adapter_stage_packet.c').read_text()
    code = CODE[:CODE.index('static u32 words[64];')].replace('@TYPES@', '\n'.join(_type(n) for n in (
        'NDSStageLiveWorld', 'NDSStageLiveRow', 'NDSStageLiveGroup', 'NDSStageLiveChange', 'NDSStageLiveNode', 'NDSStageLiveBoard', 'NDSStageLiveActor',
        'NDSStageLive', 'NDSStageLiveSource'))).replace('@CODE@', '')
    code = code.replace('void *event32; } anim_joint; };', 'void *event32; } anim_joint;\n              DObj *child, *sib_next; void *dv; struct MObj *mobj; };')
    code += ACTORS.replace('@ACTORS@', '\n'.join(
        [_host(packet, 'ndsRendererAdapterNativeStageTransformFlags')] +
        [LIVE[LIVE.index('static const struct\n{\n    u8 gkind, gobjs'):LIVE.index('static GObj *ndsStageLiveActorGObj')]] +
        [_host(LIVE, n) for n in ('ndsStageLiveActorGObj', 'ndsStageLiveFindActors', 'ndsStageLiveShowPlant',
                                  'ndsStageLiveShowActors')]))
    path = tmp_path / 'actors.c'
    path.write_text(code)
    binary = tmp_path / 'actors.exe'
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-O1', '-fno-strict-aliasing', '-Wall', '-Wno-unused',
                            '-I', str(ROOT / 'include'), str(path), '-o', str(binary), '-lm'],
                           capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    run = subprocess.run([str(binary)], capture_output=True, text=True)
    assert run.returncode == 0, run.stderr


FLOW = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int32_t s32; typedef uint32_t u32; typedef uint16_t u16; typedef float f32;
#include <nds/nds_stage_gx.h>
typedef struct { f32 anim_frame; } MObj;
typedef struct { MObj *material_mobjs[8]; } NDSRendererAdapterNativeStageWorkspace;
NDSStageGxProgram gNdsStageGxProgram;
@CODE@
int main(int argc, char **argv)
{
    static uint8_t file[1 << 17]; static u32 words[16384], mark[16384];
    static MObj mobj[8]; static NDSRendererAdapterNativeStageWorkspace workspace;
    FILE *f = fopen(argv[1], "rb"); (void)argc;
    if (!f || !fread(file, 1, sizeof(file), f)) return 1;
    const NDSStageGxHeader *h = (const void *)file;
    const uint8_t *end = file + sizeof(*h) + h->table_bytes;
    const NDSStageGxFlowKey *keys = (const void *)(end - ((h->flow_key_count * sizeof(*keys) + 3u) & ~3u));
    NDSStageGxFlow *flows = (void *)((uintptr_t)keys - h->flow_count * sizeof(*flows));
    for (u32 i = 0; i < 8; i++) workspace.material_mobjs[i] = &mobj[i];
    for (u32 i = 0; i < h->flow_count; i++) flows[i].polygon = 0x02000080u + (i << 24);
    gNdsStageGxProgram = (NDSStageGxProgram){ .words = words, .flows = flows, .flow_keys = keys, .flow_count = h->flow_count };
    for (u32 frame = 0; frame < 230; frame++) {
        for (u32 i = 0; i < 8; i++) mobj[i].anim_frame = (f32)frame;
        for (u32 i = 0; i < 16384; i++) mark[i] = words[i] = 0xdeadbeefu;
        ndsStageLiveFlow(&workspace);
        for (u32 i = 0; i < h->flow_count; i++) {
            const NDSStageGxFlow *w = &flows[i]; const u32 at[] = { w->shift[0], w->shift[0] + 1u, w->shift[1], w->shift[1] + 1u, w->second };
            for (u32 k = 0; k < 5; k++) { printf("%d ", (s32)words[at[k]]); mark[at[k]] = words[at[k]]; }
        }
        printf("\n");
        if (memcmp(mark, words, sizeof(words))) return 2;    /* and nothing else was written */
    }
    /* A flow whose words stayed out of a short heap is left alone. */
    flows[0].second = NDS_STAGE_GX_NO_WORD; memset(words, 0, sizeof(words)); ndsStageLiveFlow(&workspace);
    return words[flows[0].shift[0]] || words[flows[0].shift[1] + 1u] || !words[flows[1].second] ? 3 : 0;
}
'''


def test_the_ponds_words_at_every_frame(tmp_path):
    """Dream Land's program as it is built: the shifts the frame writes are
    1/16 texels in 20.12, within a quarter of a texel of the source's tiles, and
    the opacity is the source's mix in the DS's (alpha + 1) / 32."""
    import compile_nds_stage_gx as gx
    packet = gx.stage.generate(ROOT, 'dreamland')
    (tmp_path / 'stage.gxp').write_bytes(gx.compile_packet(packet, 'dreamland'))
    (tmp_path / 'flow.c').write_text(FLOW.replace('@CODE@', _host(LIVE, 'ndsStageLiveFlow')))
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-O1', '-Wall', '-I', str(ROOT / 'include'),
                            str(tmp_path / 'flow.c'), '-o', str(tmp_path / 'flow.exe')], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    run = subprocess.run([str(tmp_path / 'flow.exe'), str(tmp_path / 'stage.gxp')], capture_output=True, text=True)
    assert run.returncode == 0, run.stderr
    rows = [list(map(int, line.split())) for line in run.stdout.splitlines()]
    specs = {k: gx.stage.InputSpec(**v) for k, v in gx.stage._resolve_stage('dreamland').o2r_inputs.items()}
    resources = {spec.file_id: gx.stage.load_o2r(ROOT, spec) for spec in specs.values()}
    scripts = gx.material_scripts(resources, specs['stage_map'].file_id)
    for i, (slot, polygon) in enumerate(((2, 0x02000080), (3, 0x03000080))):
        mobj = (packet.assets[packet.materials[slot].asset_index].asset_id, packet.materials[slot].mobj_offset)
        sub, ticks = gx.motion.loop(resources, mobj, scripts[mobj])
        rest = sub.origins(ticks[0])[0]
        for frame, row in enumerate(rows):
            values = ticks[frame if frame < 216 else 0]     # past the loop: its start, never past the keys
            (sa, ta), (sb, tb) = sub.origins(values)
            *shifts, words = row[5 * i:5 * i + 5]
            for have, want in zip(shifts, (rest[0] - sa, rest[1] - ta, rest[0] - sb, rest[1] - tb)):
                assert have % 512 == 0 and abs(have / 4096 - 4 * want) <= 5, (frame, shifts)
            assert words & ~(31 << 16) == polygon
            assert abs(((words >> 16 & 31) + 1) / 32 - values['lfrac']) < 0.028, (frame, words)


def test_the_generator_accepts_the_stage_sources(monkeypatch):
    """Its closure policies classify every field the stage owners read; a
    build stops on the first that does not, minutes in."""
    import generate_nds_native_stage as stage
    monkeypatch.setattr(stage, 'strip_c_non_code', functools.lru_cache(None)(stage.strip_c_non_code))
    cache = {}
    for policies in (stage.SOURCE_CLOSURE_POLICIES, stage.SEGMENT0_GENERATED_CLOSURE_POLICIES):
        assert len(stage.build_consumed_closure_rows(ROOT, policies, cache)) == len(policies)
