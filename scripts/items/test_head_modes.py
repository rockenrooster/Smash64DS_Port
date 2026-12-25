"""The mode a list is drawn with when nobody has set one.

On the N64 the battle camera sets both display list heads before every layer, the first opaque, the second translucent
(gm/gmcamera.c:1055-1062); a display proc that changes one sets it back. Of the items' four display procs two set none,
of the effects' many do not, and every weapon's sets the second head translucent (wp/wpdisplay.c, wpDisplayDrawNormal).
Our lists start from cleared state, where 0 reads as opaque. Until 25 December 2026 that was the mode of a translucent
item without one of its own: the pillar of light of Ness's PK Fire was a solid rectangle. The adapter's own functions
are compiled here and asked."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
import _paths  # noqa: E402,F401
from source_test_helpers import function, source  # noqa: E402

DECOMP = ROOT / 'decomp/BattleShip-main/decomp/src'
STAGE = ROOT / 'src/port/renderer_adapter_stage.c'
STUB = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef int32_t sb32;
#define TRUE 1
#define FALSE 0
#define NDS_RENDERER_STAGE_DL_HEADS 4u
#define NDS_RENDERER_ADAPTER_DISPLAY_PROC_SCAN_MAX 32u
#define NDS_FIGHTER_DL_OP_SETPRIMCOLOR 0xfau
#define NDS_FIGHTER_DL_OP_SETENVCOLOR 0xfbu
#define NDS_FIGHTER_DL_OP_SETOTHERMODE_L 0xe2u
typedef struct { struct { u32 w0, w1; } words; } Gfx;
enum { nGCCommonKindWeapon = 1, nGCCommonKindItem, nGCCommonKindEffect, nGCCommonKindGroundDisplay };
typedef struct { u32 id; } GObj;
typedef struct { u32 othermode_l, othermode_h, prim_color, env_color; } NDSRendererStats;
static Gfx commands[4][8]; static Gfx *gSYTaskmanDLHeads[4]; static const Gfx *sNdsRendererAdapterDisplayProcHeadMark[4];
static u32 sNdsRendererAdapterItemColorMask[4], sNdsRendererAdapterItemPrimColor[4], sNdsRendererAdapterItemEnvColor[4], sNdsRendererAdapterItemOtherModeL[4],
           sNdsRendererAdapterItemOtherModeLValid[4], sNdsRendererAdapterItemOtherModeH[4], sNdsRendererAdapterItemOtherModeHValid[4];
static u32 sNdsRendererAdapterEffectColorMask, sNdsRendererAdapterEffectPrimColor, sNdsRendererAdapterEffectEnvColor, sNdsRendererAdapterEffectOtherModeL,
           sNdsRendererAdapterEffectOtherModeValid, sNdsRendererAdapterEffectOtherModeThisProc, sNdsRendererAdapterEffectSubmitHead;
static sb32 sNdsRendererAdapterItemSubmitActive;
#define ndsRendererAdapterMarkDisplayProcHeads() ((void)0)
#define ndsRendererAdapterDisplayProcSpanValid(cursor, end) ((cursor) < (end))
'''
MAIN = r'''
static void say(const NDSRendererStats *s) { printf("%08x %08x %08x\n", s->othermode_l, s->prim_color, s->env_color); }
static void items(void)
{
    u32 head;
    for (head = 0u; head < 4u; head++)
        printf("%u:%08x ", sNdsRendererAdapterItemOtherModeLValid[head], sNdsRendererAdapterItemOtherModeL[head]);
    printf("\n");
}
int main(int argc, char **argv)
{
    NDSRendererStats stats = { 0x11111111u, 0u, 0x22222222u, 0x33333333u };
    GObj owner = { 0 }; int i, j;
    for (i = 0; i < 4; i++) { sNdsRendererAdapterDisplayProcHeadMark[i] = commands[i]; gSYTaskmanDLHeads[i] = commands[i]; }
    if (!strcmp(argv[1], "proc")) {         /* what a proc wrote: head, word, word ... */
        for (i = 2; i + 2 < argc; i += 3) {
            j = atoi(argv[i]);
            *gSYTaskmanDLHeads[j]++ = (Gfx){ { strtoul(argv[i + 1], NULL, 16), strtoul(argv[i + 2], NULL, 16) } };
        }
        ndsRendererAdapterCaptureItemDisplayProcState(); items();
    } else if (!strcmp(argv[1], "skip")) {  /* without its proc: colour animation, translucent */
        ndsRendererAdapterSkipItemDisplayProc(atoi(argv[2]), atoi(argv[3]), 0u); items();
    } else if (!strcmp(argv[1], "owner")) {
        owner.id = atoi(argv[2]); printf("%08x\n", ndsRendererAdapterOwnerMode(owner.id ? &owner : NULL, atoi(argv[3])));
    } else if (!strcmp(argv[1], "weapon")) {
        owner.id = atoi(argv[2]); sNdsRendererAdapterEffectSubmitHead = atoi(argv[3]); sNdsRendererAdapterItemSubmitActive = atoi(argv[4]);
        ndsRendererAdapterSeedWeapon(&owner, &stats); say(&stats);
        ndsRendererAdapterSeedWeapon(NULL, &stats);
    } else {                                /* an effect: head, set by its proc, what the last one left, the colours it wrote */
        sNdsRendererAdapterEffectSubmitHead = atoi(argv[2]); sNdsRendererAdapterEffectOtherModeThisProc = atoi(argv[3]);
        sNdsRendererAdapterEffectOtherModeL = strtoul(argv[4], NULL, 16); sNdsRendererAdapterEffectOtherModeValid = sNdsRendererAdapterEffectOtherModeL != 0u;
        sNdsRendererAdapterEffectColorMask = atoi(argv[5]); sNdsRendererAdapterEffectPrimColor = 0xaau; sNdsRendererAdapterEffectEnvColor = 0xbbu;
        ndsRendererAdapterSeedEffect(&stats); say(&stats);
    }
    return 0;
}
'''


def mode(*names):
    """The word that gDPSetRenderMode writes for the names, from include/PR/gbi.h."""
    text = (ROOT / 'include/PR/gbi.h').read_text(encoding='utf-8')
    first, second = (int(re.search(rf'#define {n} (0x[0-9a-f]+|0)u', text)[1], 0) for n in names)
    return first | second


XLU, OPA = mode('G_RM_AA_ZB_XLU_SURF', 'G_RM_AA_ZB_XLU_SURF2'), mode('G_RM_AA_ZB_OPA_SURF', 'G_RM_AA_ZB_OPA_SURF2')


@pytest.fixture(scope='module')
def ask(tmp_path_factory):
    folder = tmp_path_factory.mktemp('modes')
    text = source(STAGE)
    defines = '\n'.join(re.findall(r'^#define G_(?:RM_\w+|CYC_\w+) .*$', (ROOT / 'include/PR/gbi.h').read_text(encoding='utf-8'), re.M))
    parts = '\n'.join(function(text, 'ndsRendererAdapter' + n) for n in (
        'HeadMode', 'SeedEffect', 'OwnerMode', 'SeedWeapon', 'FoldItemOtherMode', 'CaptureItemDisplayProcState', 'SkipItemDisplayProc'))
    (folder / 'modes.c').write_text(defines + STUB + parts + MAIN, encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', folder / 'modes.c', '-o', folder / 'modes.exe'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]
    return lambda *a: subprocess.run([folder / 'modes.exe', *map(str, a)], capture_output=True, text=True, check=True).stdout.split()


def test_the_camera_sets_both_heads_before_every_layer():
    camera = (DECOMP / 'gm/gmcamera.c').read_text(encoding='utf-8')
    layers = re.findall(r'gDPSetRenderMode\(gSYTaskmanDLHeads\[(\d)\]\+\+, (\w+), (\w+)\)', camera)
    assert {m for h, *m in map(tuple, layers) for m in [tuple(m)] if h == '1'} >= {('G_RM_AA_ZB_XLU_SURF', 'G_RM_AA_ZB_XLU_SURF2')}


def test_an_item_whose_proc_sets_no_mode(ask):
    plain = ['0:00000000', f'1:{XLU:08x}', '0:00000000', '0:00000000']
    assert ask('proc') == plain                                     # drawn by its proc, itDisplayXLUProcDisplay
    assert ask('skip', 0, 1) == plain == ask('skip', 0, 0)          # and past it


def test_an_item_whose_proc_sets_one(ask):
    """itDisplayColAnimXLU: both heads, PASS and the mode; read from what it wrote and made up without it."""
    opaque, clear = mode('G_RM_PASS', 'G_RM_AA_ZB_OPA_SURF2'), mode('G_RM_PASS', 'G_RM_AA_ZB_XLU_SURF2')
    wrote = ask('proc', 0, 'e200001c', f'{opaque:08x}', 1, 'e200001c', f'{clear:08x}')
    assert wrote[:2] == [f'1:{opaque:08x}', f'1:{clear:08x}'] == ask('skip', 1, 1)[:2]
    assert ask('skip', 1, 0)[:2] == [f'1:{opaque:08x}', f'1:{XLU:08x}']


def test_a_weapon(ask):
    display = (DECOMP / 'wp/wpdisplay.c').read_text(encoding='utf-8')
    normal = re.search(r'void wpDisplayDrawNormal\(void\)\n\{(.*?)\n\}', display, re.S)[1]
    names = re.search(r'gDPSetRenderMode\(gSYTaskmanDLHeads\[1\]\+\+, (\w+), (\w+)\)', normal)
    assert ask('weapon', 1, 1, 0)[0] == f'{mode(names[1], names[2]):08x}'
    # The short way asks by the owner: a weapon, an item, an effect whose proc is not known, a ground, none.
    assert [ask('owner', o, 1)[0] for o in (1, 2, 3, 4, 0)] == [f'{mode(names[1], names[2]):08x}', f'{XLU:08x}'] + ['00000000'] * 3
    assert {ask('owner', o, 0)[0] for o in (1, 2, 3, 4, 0)} == {'00000000'}
    # Not on the first head, not for a ground's list, not while an item is drawn.
    assert [ask('weapon', *a)[0] for a in ((1, 0, 0), (4, 1, 0), (1, 1, 1))] == ['11111111'] * 3


def test_an_effect(ask):
    other = f'{OPA:08x}'
    assert ask('effect', 1, 0, other, 0) == [f'{XLU:08x}', '22222222', '33333333']      # none: the camera's, not the last effect's
    assert ask('effect', 1, 1, other, 3) == [other, '000000aa', '000000bb']             # its own
    assert ask('effect', 0, 0, other, 1) == [other, '000000aa', '33333333']             # the first head: what the brackets left
    assert ask('effect', 0, 0, '0', 2) == ['11111111', '22222222', '000000bb']
