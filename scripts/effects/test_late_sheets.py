"""The particles' later sheets in a battle without the lamps' countdown (Training, the bonus boards, Race to the Finish, Master
Hand, Sudden Death): when they start, that the lamps' atlases go first, that a countdown keeps its own start, what room they ask
for, and that no way a battle of the 1P Game starts is left out."""
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts/effects')]
from test_particle_quads import function  # noqa: E402

HARNESS = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32; typedef int32_t s32; typedef s32 sb32;
#define TRUE 1
#define FALSE 0
#define NDS_RENDERER_COLD
#define nGCCommonLinkIDInterface 10
typedef struct GObj GObj;
typedef struct { union { void (*func)(GObj *); } exec; } GObjProcess;
struct GObj { GObj *link_next; GObjProcess *gobjproc_head; union { s32 s; } user_data; };
static GObj *gGCCommonLinks[16];
static u32 ticks, released, started, released_at, started_at, room;
static void gcEjectGObj(GObj *gobj)
{
    GObj **at = &gGCCommonLinks[nGCCommonLinkIDInterface];
    while (*at != gobj) at = &(*at)->link_next;
    *at = gobj->link_next;
}
static void ndsIFCommonNativeOamReleaseCloudTextures(void) { released++; released_at = ticks; if (started) started = 99; room += 57344u; }
static u32 ndsRendererTextureVramFree(void) { return room; }
static void ndsRendererParticleAnimationStart(void) { started++; started_at = ticks; }
static void ndsBaseSC1PTrainingModeFuncUpdate(void) { ticks++; }
static void ndsBaseSC1PGameWaitStageBossUpdate(void) { ticks += 600; }
@LAMPS@
@CODE@
static void ndsIFCommonCountdownProcUpdate(GObj *gobj) { (void)gobj; }
static void other(GObj *gobj) { (void)gobj; }
static void again(u32 free) { ticks = released = started = released_at = started_at = 0; room = free; }
int main(void)
{
    static GObjProcess go = { { ndsIFCommonAnnounceProcUpdate } }, lamps = { { ndsIFCommonCountdownProcUpdate } }, tag = { { other } };
    const u32 need = ((NDS_PARTICLE_QUAD_SOFT_FIRST - NDS_PARTICLE_QUAD_BASE_SHEETS) * NDS_PARTICLE_QUAD_SHEET_BYTES) + 40960u;
    u32 with, i;

    for (with = 0; with < 4; with++)                    /* GO's letters: alone, with the lamps before or behind them, among others */
    {
        static GObj b, c, d, e;
        b = (GObj){ NULL, &go, { 60 } }; c = (GObj){ NULL, &lamps, { 0 } }; d = (GObj){ NULL, NULL, { 0 } }; e = (GObj){ NULL, &tag, { 0 } };
        GObj **const link = &gGCCommonLinks[nGCCommonLinkIDInterface];
        again(300000u);
        *link = &d; d.link_next = &e;
        if (with == 1) { e.link_next = &c; c.link_next = &b; }
        else if (with == 2) { e.link_next = &b; b.link_next = &c; }
        else e.link_next = &b;
        for (i = 0; (i < 200) && ((d.link_next == &b) || (e.link_next == &b) || (c.link_next == &b)); i++)
        {
            ticks++;
            ndsIFCommonAnnounceProcUpdate(&b);
        }
        if (i != 61) return 1;                          /* 60 ticks asleep, gone at the next, as the source's thread */
        if ((with == 1) || (with == 2)) { if (released || started) return 2; }
        else if ((released != 1) || (started != 1) || (released_at != 61) || (started_at != 61)) return 3;
    }
    for (i = 0; i < 300000u; i += 512)                  /* the lamps' room counts, and there must be enough for all */
    {
        again(i);
        ndsIFCommonStartWithoutLampsEnd();
        if ((released != 1) || (started != ((i + 57344u) >= need))) return 4;
    }
    again(300000u);
    for (i = 0; i < 100; i++) sc1PTrainingModeFuncUpdate();
    if (released || started) return 5;                  /* nothing armed it */
    for (with = 0; with < 2; with++)                    /* Training, and Training once more after its Reset */
    {
        again(300000u);
        sNdsTrainingStartTicks = NDS_TRAINING_START_TICKS;
        for (i = 0; i < 500; i++) sc1PTrainingModeFuncUpdate();
        if ((released != 1) || (started != 1) || (started_at != 60)) return 6;
    }
    again(300000u);                                     /* Master Hand: behind his entrance, which sets GO without letters */
    ndsSC1PGameWaitStageBossUpdate();
    if ((released != 1) || (started != 1) || (started_at != 600)) return 7;
    return 0;
}
'''


def test_the_later_sheets_start_without_a_countdown(tmp_path):
    hud = (ROOT / 'src/import/battleship_ifcommon.c').read_text(encoding='utf-8')
    training = (ROOT / 'src/import/battleship_sc1ptrainingmode.c').read_text(encoding='utf-8')
    particles = (ROOT / 'src/nds/nds_renderer_particles.c').read_text(encoding='utf-8')
    # (the committed report: the header with these numbers is made by a build)
    pack = json.loads((ROOT / 'docs/optimization/archive/NDS_PARTICLE_BANKS.generated.json').read_text(encoding='utf-8'))['quads']
    lines = [f"#define NDS_PARTICLE_QUAD_SOFT_FIRST {pack['sheets'] - pack['soft_sheets']}u",
             f"#define NDS_PARTICLE_QUAD_BASE_SHEETS {pack['base_sheets']}u",
             f"#define NDS_PARTICLE_QUAD_SHEET_BYTES {pack['sheet_bytes']}u"]
    lines += [re.search(r'#define NDS_PARTICLE_SOFT_RESERVE\(sheet\) \\\n[^\n]*', particles)[0],
              re.search(r'#define NDS_TRAINING_START_TICKS \w+\nstatic u32 sNdsTrainingStartTicks;', training)[0],
              'static void ndsIFCommonCountdownProcUpdate(GObj *interface_gobj);']
    code = [function(particles, 'ndsRendererParticleAnimationStartWithRoom')]
    code += [function(hud, name) for name in ('ndsIFCommonStartWithoutLampsEnd', 'ndsIFCommonCountdownRuns', 'ndsIFCommonAnnounceProcUpdate')]
    code.append(function(training, 'sc1PTrainingModeFuncUpdate'))
    code.append(function((ROOT / 'src/import/battleship_sc1pgame_runtime.c').read_text(encoding='utf-8'), 'ndsSC1PGameWaitStageBossUpdate'))
    assert 'sNdsTrainingStartTicks = NDS_TRAINING_START_TICKS;' in function(training, 'ndsSC1PTrainingModeInitDisplayVars')
    source, program = tmp_path / 'late.c', tmp_path / 'late.exe'
    source.write_text(HARNESS.replace('@LAMPS@', '\n'.join(lines)).replace('@CODE@', '\n'.join(code)), encoding='utf-8')
    subprocess.run(['gcc', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', str(source), '-o', str(program)], check=True)
    assert subprocess.run([str(program)]).returncode == 0


def test_every_start_of_a_1p_battle_has_its_end():
    """Each wait of the 1P Game makes the countdown, or GO's letters, or is Master Hand's, whose one call the port takes."""
    game = (ROOT / 'decomp/BattleShip-main/decomp/src/sc/sc1pmode/sc1pgame.c').read_text(encoding='utf-8')
    called = re.findall(r'(sc1PGameWaitStage\w+Update)\(\);', function(game, 'sc1PGameWaitThreadUpdate'))
    kinds = {name: ('lamps' if 'ifCommonCountdownMakeInterface();' in body else
                    'letters' if 'ifCommonAnnounceGoMakeInterface();' in body else 'none')
             for name in called for body in [function(game, name)]}
    assert [name for name, kind in kinds.items() if kind == 'none'] == ['sc1PGameWaitStageBossUpdate']
    assert set(kinds.values()) == {'lamps', 'letters', 'none'} and game.count('sc1PGameWaitStageBossUpdate(') == 2
    assert 'gcSleepCurrentGObjThread(600);' in function(game, 'sc1PGameWaitStageBossUpdate')
