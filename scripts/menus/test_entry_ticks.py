"""The fighters' entry before GO, tick for tick as the source's two threads play it.

The source sleeps 90 ticks, starts the countdown and picks one of three ways to bring the fighters in; ours plays both
threads as one function process (src/import/battleship_ifcommon.c). Until 25 December 2026 every sleep but the first took
a tick too long there. In the way that shows each of four fighters in turn the fourth then came 186 ticks after the
countdown began instead of 180, and its appearance of 120 ticks ran past GO (300), where the source's ends on GO's own
tick: that player stood still for the first six ticks of the match."""
import re
import shutil
import subprocess
from pathlib import Path

import pytest

from source_test_helpers import function

ROOT = Path(__file__).resolve().parents[2]
CODE = r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
typedef int32_t s32; typedef uint32_t u32; typedef uint16_t u16; typedef float f32;
typedef struct GObj { union { s32 s; } user_data; struct GObj *link_next; int number; } GObj;
typedef struct { f32 closeup_camera_zoom; } Attr;
typedef struct { Attr *attr; } FTStruct;
enum { FALSE, TRUE };
enum { nGCCommonKindInterface, nGCCommonLinkIDInterfaceActor, GOBJ_PRIORITY_DEFAULT, nGCProcessKindThread, nGCProcessKindFunc,
       nGCCommonLinkIDFighter, nSCBattleGameStatusWait };
static Attr attr; static FTStruct ft = { &attr };
static GObj fighters[4], actor, focus, *gGCCommonLinks[8];
static struct { s32 pl_count, cp_count, game_status; } state, *gSCManagerBattleState = &state;
static s32 now, way, ended;                     /* `now` counts from the update that first runs the entry */

static void say(const char *what, int n) { printf("%d %s %d\n", (int)now, what, n); }
static FTStruct *ftGetStruct(GObj *g) { (void)g; return &ft; }
static void ftCommonAppearSetStatus(GObj *g) { say("appears", g->number); }
static void gmCameraSetStatusPlayerZoom(GObj *g, f32 a, f32 b, f32 c, f32 d, f32 e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; say("is shown", g->number); }
static void gmCameraSetStatusDefault(void) { say("the camera goes back", 0); }
static void ifCommonCountdownMakeInterface(void) { say("the countdown begins", 0); }
static s32 syUtilsRandIntRange(s32 n) { (void)n; return way; }
static void gcEjectGObj(GObj *g) { (void)g; ended++; }
static void (*made)(GObj *);
static void *gcAddGObjProcess(GObj *g, void (*f)(GObj *), int kind, int priority)
{ (void)g; (void)kind; (void)priority; made = f; return g; }
static GObj *gcMakeGObjSPAfter(int kind, void *run, int link, int priority)
{ (void)kind; (void)run; (void)link; (void)priority; return actor.number++ == 0 ? &actor : &focus; }
static void gcSleepCurrentGObjThread(s32 ticks) { now += ticks; }
static s32 ndsIFCommonFastIterationIsEnabled(void) { return FALSE; }
static void ifCommonAnnounceGoSetStatus(void) { }

namespace_source
#define ifCommonEntryAllMakeInterface ours
namespace_ours
#undef ifCommonEntryAllMakeInterface

int main(int argc, char **argv)
{
    s32 i, players = atoi(argv[3]);

    (void)argc;
    way = atoi(argv[2]); state.pl_count = 1; state.cp_count = players - 1;
    for (i = 0; i < players; i++) { fighters[i].number = i + 1; fighters[i].link_next = i + 1 < players ? &fighters[i + 1] : NULL; }
    gGCCommonLinks[nGCCommonLinkIDFighter] = fighters;
    if (argv[1][0] == 's') {
        ifCommonEntryAllMakeInterface();
        made(&actor);                       /* a thread runs straight through: a sleep moves the clock */
        now--;                              /* its own last sleep follows its end */
        made(&focus);                       /* made by the first, and run in the same update behind it */
        now--;
    } else {
        ours();
        for (now = 0; ended == 0 && now < 2000; now++) made(&actor);
        now--;
    }
    say("the actor goes", 0);
    return 0;
}
'''


def body(text, start, end):
    at = text.index(start)
    return text[at:text.index(end, at) + len(end)]


@pytest.fixture(scope='module')
def play(tmp_path_factory):
    source = (ROOT / 'decomp/BattleShip-main/decomp/src/if/ifcommon.c').read_text(encoding='utf-8')
    ours = (ROOT / 'src/import/battleship_ifcommon.c').read_text(encoding='utf-8')
    theirs = '\n'.join([body(source, 'u16 dIFCommonEntryFocusSleepTics', '};')] + [function(source, n) for n in (
        'ifCommonEntryFocusThread', 'ifCommonEntryFocusMakeInterface', 'ifCommonEntryAllThread', 'ifCommonEntryAllMakeInterface')])
    state = ours[ours.rindex('enum\n', 0, ours.index('nNDSIFCommonEntryPhaseAllWait')):]
    state = state[:re.search(r'static NDSIFCommonEntryFocusState \w+;', state).end()]
    port = '\n'.join([state] + [function(ours, n) for n in ('ndsIFCommonEntryAllProcUpdate', 'ifCommonEntryAllMakeInterface')])
    folder = tmp_path_factory.mktemp('entry')
    (folder / 'entry.c').write_text(CODE.replace('namespace_source', theirs).replace('namespace_ours', port), encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    result = subprocess.run([cc, '-std=gnu11', '-w', folder / 'entry.c', '-o', folder / 'entry.exe'], capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    return lambda *a: subprocess.run([folder / 'entry.exe', *map(str, a)], capture_output=True, text=True, check=True).stdout.splitlines()


@pytest.mark.parametrize('players', (1, 2, 3, 4))
@pytest.mark.parametrize('way', (0, 1, 2))
def test_every_step_comes_in_the_sources_tick(play, way, players):
    assert play('ours', way, players) == play('source', way, players)


def test_the_fourth_fighter_is_ready_at_go(play):
    lines = play('ours', 2, 4)
    tick = {l.split(' ', 1)[1]: int(l.split()[0]) for l in lines}
    assert tick['the countdown begins 0'] == 90
    assert tick['appears 4'] - tick['the countdown begins 0'] == 300 - 120
