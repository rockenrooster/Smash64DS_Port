"""Where the cursor of the main menu and of the VS menu stands when the player comes back to them.

The source asks which scene he comes from (mnmodeselect.c:663, mnvsmode.c:1098). Until 25 December 2026 the native main menu
kept its cursor in a static, which every battle overwrites, so after a match it stood on 1P GAME instead of VS MODE; and the
VS menu began on VS START after VS OPTIONS. The shell's two entries run here in an emulated ARM beside the source's two
functions, for every scene there is and with the statics left at anything."""
import pathlib
import re
import struct
import sys

import pytest

pytest.importorskip('unicorn')

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts/stages'), str(ROOT / 'scripts/menus')]
import test_near_lines as near
from source_test_helpers import function

pytestmark = near.pytestmark
SHELL = {name: (ROOT / f'src/nds/nds_menu_shell_{name}.c').read_text(encoding='utf-8') for name in ('router', 'mode_vs')}
HEAD = r'''
#include <string.h>
#include <sc/scene.h>
#include <sys/obj.h>
#include <mn/mndef.h>
SCCommonData gSCManagerSceneData; SCBattleState gSCManagerTransferBattleState;
static s32 sMNModeSelectOption, sMNModeSelectOptionChangeWait, sMNModeSelectTotalTimeTics, sMNModeSelectReturnTic;
static s32 sMNVSModeCursorIndex, sMNVSModeChangeWait, sMNVSModeRule, sMNVSModeTime, sMNVSModeStock, sMNVSModeInputDirection,
    sMNVSModeTotalTimeTics, sMNVSModeExitInterrupt, sMNVSModeReturnTic, sMNVSModeTimeStockArrowBlinkTimer, sMNVSModeRuleArrowBlinkTimer;
static void *sMNVSModeTimeStockArrowsGObj, *sMNVSModeRuleArrowsGObj;
static u32 sMenuModeCursor, sMenuVsCursor, sMenuVsSelected, sMenuVsRule, sMenuVsArrowsShown, sMenuVsButtonSurface[8];
static s32 sMenuVsTime, sMenuVsStock;
static void ndsMenuShellModeSelectPlayBgm(void) { }
static void ndsMenuShellRun(u32 screen) { (void)screen; }
'''
DRIVER = r'''
/* Each screen's cursor, rule, time and stocks, ours and then the source's. */
void enter(u32 prev, u32 junk, u32 rules, s32 *out)
{
    memset(&gSCManagerTransferBattleState, 0, sizeof(gSCManagerTransferBattleState));
    gSCManagerSceneData.scene_prev = prev;
    gSCManagerTransferBattleState.is_team_battle = (rules & 1) ? TRUE : FALSE;
    gSCManagerTransferBattleState.game_rules = (rules & 2) ? SCBATTLE_GAMERULE_TIME : SCBATTLE_GAMERULE_STOCK;
    gSCManagerTransferBattleState.time_limit = 7; gSCManagerTransferBattleState.stocks = 4;
    sMenuModeCursor = sMenuVsCursor = sMenuVsRule = junk; sMenuVsTime = sMenuVsStock = junk;
    ndsMenuShellRunModeSelect(); ndsMenuShellVsLoadRules();
    mnModeSelectInitVars(); mnVSModeFuncStartVars();
    out[0] = sMenuModeCursor; out[1] = sMenuVsCursor; out[2] = sMenuVsRule; out[3] = sMenuVsTime; out[4] = sMenuVsStock;
    out[5] = sMNModeSelectOption; out[6] = sMNVSModeCursorIndex; out[7] = sMNVSModeRule; out[8] = sMNVSModeTime; out[9] = sMNVSModeStock;
}
'''


@pytest.fixture(autouse=True, scope='module')
def quiet_faults():
    import faulthandler
    on = faulthandler.is_enabled()
    faulthandler.disable()
    yield
    if on:
        faulthandler.enable()


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    folder = tmp_path_factory.mktemp('cursor')
    menus = near.DECOMP / 'mn'
    source = [function((menus / file).read_text(encoding='utf-8'), name) for file, name in (
        ('mncommon/mnmodeselect.c', 'mnModeSelectInitVars'), ('mnvsmode/mnvsmode.c', 'mnVSModeFuncStartVars'))]
    ours = [function(SHELL['router'], 'ndsMenuShellRunModeSelect'), function(SHELL['mode_vs'], 'ndsMenuShellVsLoadRules')]
    constants = '\n'.join(re.findall(r'^#define NDS_MENU_(?:MODE|VS|RULE|SHELL_SCREEN)_\w+ .*$', SHELL['mode_vs'], re.M))
    unit = '\n'.join([HEAD, constants, '#ifndef NDS_MENU_SHELL_SCREEN_MODE\n#define NDS_MENU_SHELL_SCREEN_MODE 1u\n#endif', *source, *ours, DRIVER])
    for name, text in {'cursor.c': unit, 'nds_build_config.h': near.CONFIG, 'layout.ld': near.LAYOUT}.items():
        (folder / name).write_text(text, encoding='utf-8')
    near.run(near.GCC + 'gcc', '-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-march=armv5te', '-w', '-mthumb', f'-I{folder}',
             '-D_LANGUAGE_C', '-DSSB64_TARGET_NDS', '-DREGION_US', '-DAVOID_UB', '-DARM9', '-D__NDS__', f'-I{ROOT}/include', f'-I{near.DECOMP}',
             f'-I{near.DECOMP}/sys', '-IC:/devkitPro/calico/include', '-IC:/devkitPro/libnds/include', '-include', folder / 'nds_build_config.h',
             '-c', folder / 'cursor.c', '-o', folder / 'cursor.o')
    elf = folder / 'cursor.elf'
    near.run(near.GCC + 'gcc', '-march=armv5te', '-mthumb', '-nostartfiles', '-T', folder / 'layout.ld', '-Wl,--gc-sections', '-Wl,-u,enter',
             '-Wl,--no-warn-rwx-segments', folder / 'cursor.o', '-o', elf, '-lc', '-lgcc', '--specs=nosys.specs')
    names = {l.split()[2]: int(l.split()[0], 16) for l in near.run(near.GCC + 'nm', elf).splitlines() if len(l.split()) == 3}
    return near.Console(elf.read_bytes(), names)


def test_the_cursor_starts_where_the_source_starts_it(console):
    seen = set()
    for scene in range(64):
        for junk in (0, 2, 9):
            for rules in range(4):
                console.call('enter', scene, junk, rules, near.OUT)
                out = struct.unpack('<10i', console.mu.mem_read(near.OUT, 40))
                assert out[:5] == out[5:], (scene, junk, rules)
                seen.add(out[:3])
    assert {mode for mode, _, _ in seen} == {0, 1, 2, 3} and {vs for _, vs, _ in seen} == {0, 3} and {rule for _, _, rule in seen} == {0, 1, 2, 3}
