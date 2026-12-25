"""How wide a billboard is: gGCScaleX, multiplied by every matrix with a scale on the way to it.

The N64 counts the parents' scales and those the object has in front of its billboard (gcPrepDObjMatrix), so an egg with
{ TraRotRpyRSca, 46 } at (0.6, 1.6) is 0.36 wide and 0.96 high. Until 25 December 2026 the port left the object's own matrix
out, and the parents for all billboards but kind 46. Here the port's function is compiled as it is and its rows are held
against that rule; which matrices multiply is read from the source."""
import random
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function, source  # noqa: E402

DECOMP = ROOT / 'decomp/BattleShip-main/decomp/src'
ADAPTER = source(ROOT / 'src/port/renderer_adapter_matrix.c')
FUNCTIONS = ('ndsRendererAdapterFloatPow2ToS32', 'ndsRendererAdapterEfGroundBillboardRows', 'ndsRendererAdapterEfGroundKind46Rows',
             'ndsRendererAdapterIsMvpRecalcKind', 'ndsMvpScaleQ12', 'ndsMvpScaleRows', 'ndsRendererAdapterApplyMvpRecalc')
PERSP = (2.125, 2.875, -1.0, -1.0)        # [0][0], [1][1], [2][2], [2][3]


def enum():
    """objdef.h's matrix kinds."""
    text = (DECOMP / 'sys/objdef.h').read_text(encoding='utf-8')
    kinds, value = {}, 0
    for name, number in re.findall(r'^\s*(nGCMatrixKind\w+)(?:\s*=\s*(\d+))?', text[text.index('nGCMatrixKindNull'):], re.M):
        value = int(number) if number else value
        kinds[name] = value
        value += 1
    return kinds


def multiplying():
    """The kinds whose case multiplies gGCScaleX by the DObj's scale."""
    text = (DECOMP / 'sys/objdisplay.c').read_text(encoding='utf-8')
    body = text[text.index('gcPrepDObjMatrix('):]
    kinds, found = enum(), set()
    for name, case in re.findall(r'^ {16}case (\w+):(.*?)(?=^ {16}(?:case|default)\b)', body, re.M | re.S):
        if 'gGCScaleX *= dobj->scale.vec.f.x' in case:
            found.add(kinds.get(name) or int(name))
    assert 'gGCScaleX *= *p' in function((DECOMP / 'lb/lbcommon.c').read_text(encoding='utf-8'), 'func_ovl0_800CAB48')
    return found | {0x48}


HEAD = r'''
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef float f32; typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32; typedef int32_t sb32;
typedef int64_t s64; typedef uint64_t u64;
#define TRUE 1
#define FALSE 0
typedef f32 Mtx44f[4][4];
typedef struct { f32 f[4][4]; } Mtx;
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct { f32 x, y, z; } Vec3f;
typedef struct { struct { Vec3f f; } vec; } Track;
typedef struct { u8 kind; } XObj;
typedef struct DObj { struct DObj *parent; Track translate, rotate, scale; u8 xobjs_num; XObj *xobjs[5]; } DObj;
#define DOBJ_PARENT_NULL ((DObj *)1)
typedef struct { struct { struct { u16 norm; f32 fovy, aspect, near, far, scale; } persp; } projection; s32 xobjs_num; XObj *xobjs[2]; } CObj;
typedef struct { s32 l1_q30, l2_q30, zero; } NDSRendererAdapterMvpMod1Q;
typedef struct { u32 perspective_f_valid; Mtx44f perspective_f; const NDSRendererMatrix20p12 *perspective; u32 mod1_valid; NDSRendererAdapterMvpMod1Q mod1; } NDSRendererAdapterMvpCamera;
static u32 gNdsRendererAdapterCustom47LastKinds, gNdsRendererAdapterCustom47LastRotateXBits, gNdsRendererAdapterCustom47LastRotateYBits,
    gNdsRendererAdapterCustom47RejectCount, gNdsRendererAdapterCustom47TranslationMismatchCount, gNdsRendererAdapterCustom47LastTranslateX20p12,
    gNdsRendererAdapterCustom47LastTranslateY20p12, gNdsRendererAdapterCustom47LastTranslateZ20p12, gNdsRendererAdapterCustom47AppliedCount,
    gNdsRendererAdapterCustom4AWitness[8];
static f32 sNdsRendererAdapterMvpRecalcScaleX;
static DObj *sNdsRendererAdapterCustom4ARollDObj;
#define NDS_MVP_MEMO_46 1u
#define NDS_MVP_MEMO_48 1u
static u32 sNdsMvpMemo46Count, sNdsMvpMemo46Key[1][4], sNdsMvpMemo46AccAfter[1], sNdsMvpMemo48Count, sNdsMvpMemo48Key[1][2];
static NDSRendererMatrix20p12 sNdsMvpMemo46Rows[1], sNdsMvpMemo48Rows[1];
static const f32 kPersp[4][4] = { { %(p0)rf }, { 0, %(p1)rf }, { 0, 0, %(p2)rf, %(p3)rf }, { 0 } };
static u32 ndsFloatBits(f32 v) { u32 u; memcpy(&u, &v, 4); return u; }
static void fixed(const f32 (*in)[4], NDSRendererMatrix20p12 *out)
{ for (int i = 0; i < 16; i++) out->m[i / 4][i %% 4] = (s32)lround(in[i / 4][i %% 4] * 4096.0); }
static void syMatrixF2L(Mtx44f *in, Mtx *out) { memcpy(out->f, *in, sizeof(out->f)); }
static void ndsRendererAdapterMtxFromN64(const Mtx *in, NDSRendererMatrix20p12 *out) { fixed(in->f, out); }
static void ndsRendererAdapterCameraPerspFast(NDSRendererMatrix20p12 *out, u16 *n, f32 a, f32 b, f32 c, f32 d, f32 e) { fixed(kPersp, out); }
static void ndsRendererAdapterMvpPerspectiveF(CObj *c, Mtx44f out) { memcpy(out, kPersp, sizeof(kPersp)); }
static sb32 ndsRendererAdapterMvpMemoFor(const NDSRendererAdapterMvpCamera *c) { return FALSE; }
static void ndsRendererMtxMulRow3_20p12(const NDSRendererMatrix20p12 *a, const NDSRendererMatrix20p12 *b, NDSRendererMatrix20p12 *out) { *out = *a; }
static void DC_FlushRange(const void *p, u32 n) {}
/* Not for the kinds asked here. */
static sb32 ndsRendererAdapterMvpParentScaleX(DObj *d, f32 *out) { abort(); }
static void ndsRendererAdapterMvpMod1Q(CObj *c, NDSRendererAdapterMvpMod1Q *out) { abort(); }
static void ndsRendererAdapterMvpKind48RowsQ(const NDSRendererAdapterMvpMod1Q *m, const NDSRendererMatrix20p12 *p, f32 x, f32 y, NDSRendererMatrix20p12 *o) { abort(); }
static void syMatrixRotRpyRF(Mtx44f *m, f32 x, f32 y, f32 z) { abort(); }
static void syMatrixRotRpyR(Mtx *m, f32 x, f32 y, f32 z) { abort(); }
static void ndsRendererMtxMul20p12(const NDSRendererMatrix20p12 *a, const NDSRendererMatrix20p12 *b, NDSRendererMatrix20p12 *o) { abort(); }
'''
MAIN = r'''
int main(void)
{
    int kind, depth, i, k, n, one;
    f32 attach;
    /* One line: the billboard, the joint's own width, and the chain from the billboard up: x, y, its matrices. */
    while (scanf("%d %f %d", &kind, &attach, &depth) == 3) {
        static DObj chain[8]; static XObj xobjs[8][5];
        XObj lens = { NDS_RENDERER_ADAPTER_GM_CAMERA_MTX_KIND };
        CObj camera = { .xobjs_num = 1, .xobjs = { &lens } };
        NDSRendererMatrix20p12 projection = { 0 }, view = { 0 };
        const NDSRendererMatrix20p12 *p = &projection, *v = &view;
        memset(chain, 0, sizeof(chain));
        for (i = 0; i < depth; i++) {
            DObj *d = &chain[i];
            d->parent = (i + 1 < depth) ? &chain[i + 1] : DOBJ_PARENT_NULL;
            if (scanf("%f %f %d", &d->scale.vec.f.x, &d->scale.vec.f.y, &n) != 3) return 2;
            d->xobjs_num = (u8)n;
            for (k = 0; k < n; k++) { if (scanf("%d", &one) != 1) return 2; xobjs[i][k].kind = (u8)one; d->xobjs[k] = &xobjs[i][k]; }
        }
        sNdsRendererAdapterMvpRecalcScaleX = attach;
        ndsRendererAdapterApplyMvpRecalc(&chain[0], (u32)kind, &camera, &projection, &p, &view, &v, NULL);
        printf("%d %d %d\n", view.m[0][0], view.m[1][1], view.m[2][2]);
    }
    return 0;
}
'''


@pytest.fixture(scope='module')
def rows(tmp_path_factory):
    folder = tmp_path_factory.mktemp('width')
    kinds = '\n'.join(f'#define {n} {v}' for n, v in enum().items())
    kinds += '\n' + '\n'.join(re.findall(r'^#define NDS_RENDERER_ADAPTER_\w+_KIND \w+$', ADAPTER, re.M))
    code = HEAD % dict(zip(('p0', 'p1', 'p2', 'p3'), PERSP)) + kinds + '\n' + '\n'.join(function(ADAPTER, n) for n in FUNCTIONS) + MAIN
    (folder / 'width.c').write_text(code, encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', '-O1', folder / 'width.c', '-o', folder / 'width.exe', '-lm'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]

    def ask(boards):
        """board: (kind, the joint's width, [(x, y, matrices) from the billboard up])"""
        lines = [f'{k} {a!r} {len(c)} ' + ' '.join(f'{x!r} {y!r} {len(m)} ' + ' '.join(map(str, m)) for x, y, m in c) for k, a, c in boards]
        ran = subprocess.run([folder / 'width.exe'], input='\n'.join(lines) + '\n', capture_output=True, text=True, check=True)
        return [tuple(int(v) for v in line.split()) for line in ran.stdout.splitlines()]
    return ask


def want(kind, attach, chain):
    """gcPrepDObjMatrix from the root down: X and Z by gGCScaleX * scale.x, Y by gGCScaleX * scale.y. Kind 42 is the
    camera's own rows, whatever scales there are."""
    if kind == 42:
        return tuple(p * 4096 for p in PERSP[:3])
    count, width = multiplying(), attach
    for depth, (x, _, matrices) in enumerate(reversed(chain)):
        own = depth == len(chain) - 1
        for matrix in matrices[:matrices.index(kind)] if own else matrices:
            width *= x if matrix in count else 1.0
    x, y, _ = chain[0]
    return width * x * PERSP[0] * 4096, width * y * PERSP[1] * 4096, width * x * PERSP[2] * 4096


def near(got, expected):
    """In 1/4096: kind 44 cuts its scale to twelve bits before it multiplies."""
    return all(abs(g - e) <= 4 for g, e in zip(got, expected))


TRA, TRA_ROT, TRA_ROT_SCA, SCA = 18, 27, 28, 32


def test_the_kinds_are_the_enums():
    kinds = enum()
    assert (kinds['nGCMatrixKindTra'], kinds['nGCMatrixKindTraRotRpyR'], kinds['nGCMatrixKindTraRotRpyRSca'], kinds['nGCMatrixKindSca']) == (TRA, TRA_ROT, TRA_ROT_SCA, SCA)
    assert {25, 28, 31, 32, 43, 44, 45, 46, 0x48} <= multiplying() and not {18, 24, 27, 30, 41, 42} & multiplying()


@pytest.mark.parametrize('board', [
    (46, 1.0, [(0.6, 1.6, [TRA_ROT_SCA, 46]), (1.0, 1.0, [TRA_ROT_SCA])]),             # Chansey's and the item egg (itegg.c)
    (0x48, 1.0, [(0.4, 1.6, [TRA_ROT_SCA, 0x48])]),                                    # Meowth (itnyars.c)
    (0x48, 1.0, [(1.0, 1.0, [TRA_ROT, 0x48]), (1.0, 1.0, [TRA_ROT]), (6.0, 6.0, [TRA_ROT_SCA])]),   # a ship far behind Sector Z (efground.c)
    (46, 1.0, [(0.57, 1.26, [TRA, 46]), (1.0, 1.0, [TRA_ROT_SCA]), (2.5, 2.5, [0x50, SCA])]),       # Yoshi's Egg Lay
    (46, 1.25, [(0.67, 0.67, [TRA_ROT_SCA, 46]), (1.0, 1.0, [TRA_ROT_SCA]), (1.0, 1.0, [0x4f])]),   # Thunder Shock on a joint
    (44, 1.25, [(0.4, 0.4, [TRA, 44]), (1.0, 1.0, [0x4f])]),                           # Fox's reflector
    (42, 1.25, [(0.7, 0.7, [TRA, 42]), (1.0, 1.0, [TRA, 26]), (1.5, 1.5, [0x4f])]),    # the notes of Sing
])
def test_objects_of_the_game(rows, board):
    got = rows([board])[0]
    assert near(got, want(*board)), (got, want(*board))


def test_any_chain(rows):
    rng = random.Random(64)
    plain = [18, 19, 20, 24, 25, 27, 28, 31, 32, 0x45, 0x50]
    boards = []
    for _ in range(3000):
        kind = rng.choice((42, 44, 46, 0x48))
        chain = [(rng.choice((0.5, 0.75, 1.0, 1.25, 1.5)), rng.choice((0.5, 1.0, 1.75)), [rng.choice(plain + ([44, 46, 0x48] if up else [])) for _ in range(rng.randint(1 if up else 0, 2))] + ([] if up else [kind]))
                 for up in range(rng.randint(1, 4))]
        boards.append((kind, rng.choice((1.0, 0.9)), chain))
    wrong = [(b, g, want(*b)) for b, g in zip(boards, rows(boards)) if not near(g, want(*b))]
    if wrong:
        pytest.fail(f'{len(wrong)} of {len(boards)}, first: {wrong[0]}', pytrace=False)


UNDER = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef float f32; typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef int32_t sb32;
#define TRUE 1
#define FALSE 0
#define NDS_LAB_PIM_MARK(x)
#define NDS_LAB_PIM_ADD(a, b)
#define MTXCOPY(to, from) (*(to) = *(from))
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct DObj { struct DObj *parent, *sib_prev; u8 xobjs_num; u32 kind; } DObj;
typedef struct { int none; } CObj;
typedef struct { int none; } NDSRendererAdapterMvpCamera;
#define DOBJ_PARENT_NULL ((DObj *)1)
static f32 sNdsRendererAdapterMvpRecalcScaleX;
static sb32 sNdsRendererAdapterEffectSubmitActive;
static u32 gNdsRendererAdapterEffectPrepMask;
static DObj *placed, *turned;
static u32 turned_as;
static u32 ndsRendererAdapterDirectMvpRecalcKind(DObj *d) { return (d != NULL) ? d->kind : 0u; }
static void ndsRendererAdapterGetFrameCameraMatrices(CObj *c, NDSRendererMatrix20p12 *p, u32 *pv, NDSRendererMatrix20p12 *m, u32 *mv, void *a, void *b, void *d) { *pv = TRUE; *mv = FALSE; }
static sb32 ndsRendererAdapterBuildDObjWorldMatrix(DObj *d, NDSRendererMatrix20p12 *out) { placed = d; memset(out, 0, sizeof(*out)); return TRUE; }
static void ndsRendererMtxMul20p12(const NDSRendererMatrix20p12 *a, const NDSRendererMatrix20p12 *b, NDSRendererMatrix20p12 *o) {}
static NDSRendererAdapterMvpCamera *ndsRendererAdapterSharedMvpCamera(CObj *c) { return NULL; }
static void ndsRendererAdapterApplyMvpRecalc(DObj *d, u32 kind, CObj *c, NDSRendererMatrix20p12 *p, const NDSRendererMatrix20p12 **pp,
    NDSRendererMatrix20p12 *m, const NDSRendererMatrix20p12 **mm, NDSRendererAdapterMvpCamera *cam) { turned = d; turned_as = kind; }
'''


def test_a_list_without_a_matrix_is_drawn_under_its_parents(tmp_path):
    """Goldeen: { TraRotRpyR, 0x48 } on the root, the picture on a child with nothing (ittosakinto.c)."""
    main = r'''
int main(void)
{
    enum { ROOT, CHILD, GRANDCHILD, OWN, LATER, COUNT };
    DObj d[COUNT] = { [ROOT] = { DOBJ_PARENT_NULL, NULL, 2, 0x48 }, [CHILD] = { &d[ROOT], NULL, 0, 0 }, [GRANDCHILD] = { &d[CHILD], NULL, 0, 0 },
                      [OWN] = { &d[ROOT], NULL, 1, 0 }, [LATER] = { &d[ROOT], &d[OWN], 0, 0 } };
    DObj bare = { DOBJ_PARENT_NULL, NULL, 0, 0 };
    DObj *const all[] = { &d[ROOT], &d[CHILD], &d[GRANDCHILD], &d[OWN], &d[LATER], &bare, NULL };
    NDSRendererMatrix20p12 p, m;
    const NDSRendererMatrix20p12 *pp, *mm;
    CObj camera;
    for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        placed = turned = NULL; turned_as = 0;
        ndsRendererAdapterPrepareInitialMatrices(all[i], &camera, &p, &pp, &m, &mm);
        printf("%d %d %u\n", placed == &bare ? 9 : placed ? (int)(placed - d) : -1, turned ? (int)(turned - d) : -1, turned_as);
    }
    return 0;
}
'''
    code = UNDER + ''.join(function(ADAPTER, n) + '\n' for n in ('ndsRendererAdapterMatrixDObj', 'ndsRendererAdapterPrepareInitialMatrices')) + main
    (tmp_path / 'under.c').write_text(code, encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', tmp_path / 'under.c', '-o', tmp_path / 'under.exe'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]
    got = [tuple(map(int, l.split())) for l in subprocess.run([tmp_path / 'under.exe'], capture_output=True, text=True, check=True).stdout.splitlines()]
    # placed by, turned by, as: the later one keeps its own place, an earlier sibling's pop has taken the billboard away.
    assert got == [(0, 0, 0x48), (0, 0, 0x48), (0, 0, 0x48), (3, -1, 0), (4, -1, 0), (9, -1, 0), (-1, -1, 0)]


def test_the_short_way_asks_the_same_dobj():
    tree = function(source(ROOT / 'src/port/renderer_adapter_entry_parts.c'), 'ndsRendererAdapterFxTreeOnHotStack')
    assert 'owner = ndsRendererAdapterMatrixDObj(dobj);' in tree
    assert 'recalc = ndsRendererAdapterDirectMvpRecalcKind(owner);' in tree
    assert re.search(r'ndsRendererAdapterApplyMvpRecalc\(\s*owner, recalc,', tree)
