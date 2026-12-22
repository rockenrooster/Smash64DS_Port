"""The renderer's world of a DObj (src/port/renderer_adapter_matrix_world.c), run on the host.

The production chain walk is compiled over stand-in locals, exact integer
matrices that do not commute: a chain composes child before parent, a link of
no transform leaves its parent's world, a fighter-held link is built once a
frame and camera for all the lists under it, its billboard scale with it, and
the walk refuses a chain deeper than its own table."""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts'), str(ROOT / 'scripts/menus')]
from source_test_helpers import function  # noqa: E402

WORLD = ROOT / 'src/port/renderer_adapter_matrix_world.c'

STUB = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef int sb32; typedef float f32;
#define TRUE 1
#define FALSE 0
#define NDS_TICK_HUD 1
#define NDS_RENDERER_ADAPTER_DOBJ_PARENT_MAX 32u
#define NDS_DOBJ_LOCAL_TRA 1u
#define NDS_DOBJ_LOCAL_ROT 2u
#define NDS_DOBJ_LOCAL_SCA 4u
#define DOBJ_PARENT_NULL ((DObj *)1)
enum { nGCMatrixKindTra = 0x12, nGCMatrixKindRotRpyR, nGCMatrixKindTraRotRpyR, nGCMatrixKindTraRotRpyRSca, RECALC = 0x2e, HELD = 0x4f };
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct { u8 kind; } XObj;
typedef struct { int id; } GObj;
typedef struct { struct { struct { f32 x, y, z; } f; } vec; } Vec;
typedef struct DObj { struct DObj *parent; u32 xobjs_num; XObj *xobjs[5]; Vec translate, rotate, scale; } DObj;
static GObj *gGCCurrentCamera; static volatile u32 gNdsRendererProfileFrameCount;
static f32 sNdsRendererAdapterMvpRecalcScaleX; static u32 held_builds;
static void place(NDSRendererMatrix20p12 *o, f32 id)     /* a matrix of its own for every link */
{
    s32 n = (s32)id, r, c;
    for (r = 0; r < 4; r++) for (c = 0; c < 4; c++) o->m[r][c] = (r == c);
    o->m[n % 3][(n + 1) % 3] = n; o->m[3][n % 3] = n + 1;
}
static void ndsDObjLocalBuild(const f32 *t, const f32 *r, const f32 *s, u32 parts, s32 m[4][4])
{ NDSRendererMatrix20p12 o; (void)r; (void)s; (void)parts; place(&o, *t); memcpy(m, o.m, sizeof(o.m)); }
static sb32 ndsRendererAdapterBuildDObjLocalMatrix(DObj *d, NDSRendererMatrix20p12 *o)
{
    if (d->xobjs[0]->kind == HELD) { held_builds++; sNdsRendererAdapterMvpRecalcScaleX = 3.0F; }
    if (d->xobjs[0]->kind == RECALC) { place(o, 0.0F); memset(o->m, 0, sizeof(o->m)); o->m[0][0] = o->m[1][1] = o->m[2][2] = o->m[3][3] = 1; }
    else place(o, d->translate.vec.f.x);
    return TRUE;
}
static sb32 ndsRendererAdapterIsMvpRecalcKind(u32 kind) { return kind == RECALC; }
static sb32 ndsRendererAdapterRecalcXObjSuperseded(const DObj *d, u32 i) { (void)d; (void)i; return FALSE; }
static void ndsRendererMatrixCopy20p12(NDSRendererMatrix20p12 *o, const NDSRendererMatrix20p12 *i) { *o = *i; }
static void ndsRendererAdapterMtxIdentity20p12(NDSRendererMatrix20p12 *o) { memset(o, 0, sizeof(*o)); o->m[0][0] = o->m[1][1] = o->m[2][2] = o->m[3][3] = 1; }
static void ndsRendererMtxMulAffine20p12(const NDSRendererMatrix20p12 *a, const NDSRendererMatrix20p12 *b, NDSRendererMatrix20p12 *o)
{
    NDSRendererMatrix20p12 p; int r, c, k;
    for (r = 0; r < 4; r++) for (c = 0; c < 4; c++) { p.m[r][c] = 0; for (k = 0; k < 4; k++) p.m[r][c] += a->m[r][k] * b->m[k][c]; }
    *o = p;
}
'''
MAIN = r'''
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static XObj plain = { nGCMatrixKindTraRotRpyRSca }, recalc = { RECALC }, held = { HELD };
static DObj link(DObj *parent, XObj *x, f32 id) { DObj d; memset(&d, 0, sizeof(d)); d.parent = parent; d.xobjs_num = 1; d.xobjs[0] = x; d.translate.vec.f.x = id; return d; }
static sb32 same(DObj *const *chain, int n, const NDSRendererMatrix20p12 *got)   /* child first */
{
    NDSRendererMatrix20p12 w, l; ndsRendererAdapterMtxIdentity20p12(&w);
    while (n--) { place(&l, chain[n]->translate.vec.f.x); ndsRendererMtxMulAffine20p12(&l, &w, &w); }
    return memcmp(&w, got, sizeof(w)) == 0;
}
int main(void)
{
    NDSRendererMatrix20p12 w; GObj one, two; DObj deep[40]; int i;
    DObj root = link(DOBJ_PARENT_NULL, &plain, 5), mid = link(&root, &plain, 7), leaf = link(&mid, &plain, 11);
    DObj hold = link(NULL, &held, 4), a = link(&hold, &plain, 8), b = link(&hold, &plain, 13), turn = link(&hold, &recalc, 1);
    gGCCurrentCamera = &one; gNdsRendererProfileFrameCount = 1; gNdsDirectWorldVerify = 1;
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&leaf, &w) && same((DObj *[]){ &leaf, &mid, &root }, 3, &w));
    CHECK(held_builds == 0 && gNdsDirectWorldCount[1] == 0);
    gNdsDirectWorldVerify = 0;
    sNdsRendererAdapterMvpRecalcScaleX = 1.0F;
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&a, &w) && same((DObj *[]){ &a, &hold }, 2, &w));
    CHECK(held_builds == 1 && sNdsRendererAdapterMvpRecalcScaleX == 3.0F);
    sNdsRendererAdapterMvpRecalcScaleX = 1.0F;                              /* the next list of the tree */
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&b, &w) && same((DObj *[]){ &b, &hold }, 2, &w));
    CHECK(held_builds == 1 && sNdsRendererAdapterMvpRecalcScaleX == 3.0F);
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&turn, &w) && same((DObj *[]){ &hold }, 1, &w) && held_builds == 1);
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&hold, &w) && same((DObj *[]){ &hold }, 1, &w) && held_builds == 1);
    gGCCurrentCamera = &two;
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&b, &w) && held_builds == 2);
    gNdsRendererProfileFrameCount = 2; hold.translate.vec.f.x = 6;
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&b, &w) && same((DObj *[]){ &b, &hold }, 2, &w) && held_builds == 3);
    turn.parent = DOBJ_PARENT_NULL;                                         /* nothing but a turn: the origin */
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&turn, &w) && same(NULL, 0, &w));
    gNdsDirectWorldVerify = 1;
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&a, &w) && gNdsDirectWorldVerified[0] == 2 && gNdsDirectWorldVerified[1] == 0);
    for (i = 0; i < 40; i++) deep[i] = link(i ? &deep[i - 1] : NULL, &plain, 0);
    CHECK(ndsRendererAdapterBuildDObjWorldMatrix(&deep[31], &w) && !ndsRendererAdapterBuildDObjWorldMatrix(&deep[32], &w));
    puts("ok"); return 0;
}
'''


def test_chain_and_kept_link(tmp_path):
    text = WORLD.read_text(encoding='utf-8')
    kept = re.search(r'^static struct\n\{[^}]*\} sNdsRendererAdapterLinkWorld;', text, re.M).group(0)
    counts = re.search(r'^#define NDS_DIRECT_WORLD_NOT.*?^#endif', text, re.M | re.S).group(0)
    names = ('ndsRendererAdapterDirectParts', 'ndsRendererAdapterComposeDObjWorld', 'ndsRendererAdapterBuildDObjWorldMatrix')
    c = tmp_path / 'world.c'
    c.write_text('\n'.join([STUB, kept, counts, *(function(text, n) for n in names), MAIN]), encoding='utf-8')
    exe = tmp_path / 'world.exe'
    subprocess.run(['gcc', '-O1', '-w', str(c), '-o', str(exe)], check=True)
    run = subprocess.run([str(exe)], capture_output=True, text=True)
    assert run.returncode == 0 and run.stdout.strip() == 'ok', run.stdout
