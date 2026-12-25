"""A weapon, an item or an effect that gave no triangle: is one missing in the picture?

The lab's counters (gNdsWeaponRendererRejectedDrawCount and its two siblings) once counted every such draw, a Fire Flower's
flames by the thousand, and PK Fire's lost bolt was one number among them. Now they count what the game wants to be seen and
what lies in the picture. The functions that decide it are compiled here as they are, with a camera that sees x and y from -10
to 10."""
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function  # noqa: E402

SUBMIT = (ROOT / 'src/port/renderer_adapter_stage_submit.c').read_text(encoding='utf-8')
STAGE = (ROOT / 'src/port/renderer_adapter_stage.c').read_text(encoding='utf-8')
HEAD = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32; typedef int32_t s32; typedef int32_t sb32; typedef uint8_t u8; typedef int64_t s64; typedef float f32;
#define TRUE 1
#define FALSE 0
#define DOBJ_FLAG_NONE 0
#define DOBJ_FLAG_NOTEXTURE 1
#define DOBJ_FLAG_HIDDEN 2
#define MOBJ_FLAG_PRIMCOLOR (1 << 9)
#define GC_COMMON_MAX_DLLINKS 65
#define NDS_RENDERER_STAGE_DL_HEADS 4u
enum { NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE = 1, NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS, NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLLINKS,
       NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD0, NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD1 };
typedef int Gfx;
typedef struct { s32 list_id; const Gfx *dl; } DObjDLLink;
typedef struct MObj { struct MObj *next; struct { u32 flags; struct { struct { u8 a; } s; } primcolor; } sub; } MObj;
typedef struct DObj { struct DObj *sib_next, *child, *parent; u32 flags; union { void *dv; const Gfx *dl; const DObjDLLink *dl_link; }; MObj *mobj; int at[2]; } DObj;
typedef struct { int none; } CObj;
typedef struct { CObj *obj; } GObj;
#define CObjGetStruct(gobj) ((gobj)->obj)
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct { u32 group_count; } NDSEntryPart;
static f32 sNdsRendererAdapterMvpRecalcScaleX = 1.0F;
static const Gfx loads[1], draws[1], other[1];
static const NDSEntryPart parts[2] = { { 0u }, { 1u } };

static const NDSEntryPart *ndsRendererEntryPartFind(const void *dl, u32 *known) { *known = dl != other; return dl == loads ? &parts[0] : dl == draws ? &parts[1] : NULL; }
static sb32 ndsFxVanishes(DObj *dobj) { return dobj->at[0] == 5; }      /* a billboard of no size stands at 5 here */
static void ndsRendererMtxMul20p12(const NDSRendererMatrix20p12 *a, const NDSRendererMatrix20p12 *b, NDSRendererMatrix20p12 *to) { (void)a; *to = *b; }
static void ndsRendererAdapterGetFrameCameraMatrices(CObj *cobj, NDSRendererMatrix20p12 *projection, u32 *projection_valid, NDSRendererMatrix20p12 *modelview, u32 *modelview_valid, void *a, void *b, void *c)
{
    (void)cobj; (void)modelview; (void)a; (void)b; (void)c;
    memset(projection, 0, sizeof(*projection));
    projection->m[0][0] = projection->m[1][1] = 4096; projection->m[3][3] = 10 * 4096;
    *projection_valid = TRUE; *modelview_valid = FALSE;
}
static sb32 ndsRendererAdapterBuildDObjWorldMatrix(DObj *dobj, NDSRendererMatrix20p12 *world)
{
    sNdsRendererAdapterMvpRecalcScaleX = 7.0F;
    memset(world, 0, sizeof(*world));
    world->m[3][0] = dobj->at[0] * 4096; world->m[3][1] = dobj->at[1] * 4096;
    return TRUE;
}
'''
MAIN = r'''
#define TREE NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE
#define LINKS NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS
#define HEAD1 NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD1
static CObj cobj; static GObj camera = { &cobj };
static void say(const char *name, DObj *root, u32 kind) { printf("%s %d\n", name, (int)ndsRendererAdapterTreeIsMissed(root, kind, &camera)); }
int main(void)
{
    MObj faded = { NULL, { MOBJ_FLAG_PRIMCOLOR, { { 7 } } } }, seen = { NULL, { MOBJ_FLAG_PRIMCOLOR, { { 8 } } } }, plain = { NULL, { 0, { { 0 } } } };
    MObj two = { &faded, { 0, { { 0 } } } };
    DObjDLLink none[2] = { { 1, NULL }, { 4, NULL } }, some[3] = { { 0, NULL }, { 2, draws }, { 4, NULL } }, state[2] = { { 1, loads }, { 4, draws } };
    DObj a = { .dl = draws }, b = { .dl = other }, root = { 0 }, first = { 0 }, second = { 0 }, deep = { 0 };

    say("bolt", &a, TREE); say("bolt-by-itself", &a, HEAD1); say("unknown-list", &b, TREE);
    a.dl = NULL; say("no-model", &a, TREE);
    a.dl = loads; say("only-state", &a, TREE);
    a.dl = draws; a.flags = DOBJ_FLAG_HIDDEN; say("hidden", &a, TREE); a.flags = 0;
    a.at[0] = 11; say("right-of-it", &a, TREE); a.at[0] = -11; say("left-of-it", &a, TREE); a.at[0] = 0; a.at[1] = 11; say("above-it", &a, TREE); a.at[1] = -9; say("at-the-edge", &a, TREE);
    a.at[1] = 0; a.at[0] = 5; say("no-size", &a, TREE); a.at[0] = 0;
    a.mobj = &faded; say("faded", &a, TREE); a.mobj = &two; say("faded-second", &a, TREE); a.mobj = &seen; say("almost-faded", &a, TREE); a.mobj = &plain; say("no-colour", &a, TREE);
    a.mobj = NULL; a.dl_link = none; say("empty-links", &a, LINKS); a.dl_link = some; say("links", &a, LINKS); a.dl_link = state; say("links-end-there", &a, LINKS);
    /* root - (first - deep), second */
    root.child = &first; first.parent = second.parent = &root; first.sib_next = &second; first.child = &deep; deep.parent = &first;
    say("empty-tree", &root, TREE);
    deep.dl = draws; say("deep", &root, TREE); say("deep-not-a-tree", &root, HEAD1);
    first.flags = DOBJ_FLAG_HIDDEN; say("deep-under-hidden", &root, TREE);
    second.dl = draws; say("second", &root, TREE); second.at[1] = 40; say("second-outside", &root, TREE);
    root.sib_next = &a; a.dl = draws; a.flags = 0; say("beside-the-root", &root, TREE);
    printf("scale %d\n", (int)sNdsRendererAdapterMvpRecalcScaleX);
    return 0;
}
'''


@pytest.fixture(scope='module')
def said(tmp_path_factory):
    folder = tmp_path_factory.mktemp('missed')
    code = HEAD + function(STAGE, 'ndsRendererAdapterStageDObjDrawable') + ''.join(
        '\n' + function(SUBMIT, f'ndsRendererAdapter{n}') for n in ('NodeHasLook', 'NodeInPicture', 'TreeIsMissed')) + MAIN
    (folder / 'missed.c').write_text(code, encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', folder / 'missed.c', '-o', folder / 'missed.exe'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]
    ran = subprocess.run([folder / 'missed.exe'], capture_output=True, text=True, check=True).stdout
    return dict(line.split() for line in ran.splitlines())


def test_what_should_be_there_is_missed(said):
    missed = {n for n, v in said.items() if v == '1' and n != 'scale'}
    assert missed == {'bolt', 'bolt-by-itself', 'unknown-list', 'at-the-edge', 'almost-faded', 'no-colour', 'links', 'deep', 'second', 'beside-the-root'}


def test_the_question_leaves_the_draws_scale_alone(said):
    assert said['scale'] == '1'


def test_only_a_lab_build_asks():
    """The release neither walks a tree nor counts."""
    lab, rest = SUBMIT.split('#define NDS_COUNT_MISSED(count, root, kind, camera_gobj)                       \\', 1)
    assert lab.rstrip().endswith('#define NDS_COUNT_REFUSED(count) ((count)++)') and '#if defined(NDS_TICK_HUD) && NDS_TICK_HUD' in lab[-400:]
    assert '#else\n#define NDS_COUNT_REFUSED(count) ((void)0)\n#define NDS_COUNT_MISSED(count, root, kind, camera_gobj) ((void)0)\n#endif' in rest
    loop = (ROOT / 'src/port/reloc_backend_stage_draw_loop.c').read_text(encoding='utf-8')
    assert 'RejectedDrawCount++' not in loop and loop.count('NDS_COUNT_MISSED(') == 4 and loop.count('NDS_COUNT_REFUSED(') == 3
