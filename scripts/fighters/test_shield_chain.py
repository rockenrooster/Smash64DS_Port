"""When a held shield's tick may take the joints as its last tick left them (NDSShieldChain, src/nds/nds_shield_pose.c)."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function  # noqa: E402

CODE = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32; typedef int32_t s32;
#define NDS_SHIELD_POSE_CODE
typedef struct { u32 player; s32 status_id; u32 status_total_tics; } FTStruct;
static u32 gNdsTaskmanHeapGeneration = 1, gNdsFtAttachCount[4], gNdsFtBindCount[4];
@CODE@
static u32 tick(FTStruct *fp, s32 status, u32 clock)
{
    u32 number;
    fp->status_id = status; fp->status_total_tics = clock;
    number = ndsShieldChainNumber(fp);
    ndsShieldChainNote(fp);
    return number;
}
enum { GUARD = 153, SET_OFF = 155 };
int main(void)
{
    FTStruct dk = { 3, 0, 0 }; u32 i, first, last;
    first = tick(&dk, SET_OFF, 1);
    for (i = 2; i <= 6; i++) last = tick(&dk, SET_OFF, i);
    printf("%d ", first == last);                           /* one hit's ticks */
    /* Let go, raised, and hit while it rises: the raise is the pose engine's, and the hit's pause ends as its clock
     * stands one past the old hit's. */
    gNdsFtBindCount[3]++;
    printf("%d ", tick(&dk, SET_OFF, 7) != last);
    last = tick(&dk, SET_OFF, 8);
    gNdsFtBindCount[2]++;                                   /* another player's motion is nothing to him */
    printf("%d ", tick(&dk, SET_OFF, 9) == last);
    gNdsFtAttachCount[3]++;
    printf("%d ", tick(&dk, SET_OFF, 10) != last);
    last = tick(&dk, SET_OFF, 11);
    first = tick(&dk, GUARD, 12);
    printf("%d ", first != last);
    printf("%d ", tick(&dk, GUARD, 14) != first);
    return 0;
}
'''


def test_a_second_hit_is_not_the_first_one_going_on(tmp_path):
    shield = (ROOT / 'src/nds/nds_shield_pose.c').read_text(encoding='utf-8')
    code = re.search(r'typedef struct NDSShieldChain\n\{.*?\} NDSShieldChain;\n.*?;\n', shield, re.S).group(0)
    code += function(shield, 'ndsShieldChainNumber') + '\n' + function(shield, 'ndsShieldChainNote')
    (tmp_path / 'chain.c').write_text(CODE.replace('@CODE@', code))
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-Wall', '-Werror', str(tmp_path / 'chain.c'),
                            '-o', str(tmp_path / 'chain.exe')], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    ran = subprocess.run([str(tmp_path / 'chain.exe')], capture_output=True, text=True)
    assert ran.stdout.split() == ['1'] * 6


def test_every_bound_motion_is_counted():
    calls = 0
    for folder in ('src/port', 'src/nds', 'src/import'):
        for path in (ROOT / folder).glob('*.c'):
            text = path.read_text(encoding='utf-8', errors='replace')
            for call in re.finditer(r'if \(ndsFtPoseBindTree\([^;{]*\) != FALSE\)\s*\{(.*?)return;', text, re.S):
                assert 'gNdsFtBindCount[(u32)fp->player & 3u]++;' in call.group(1), path
                calls += 1
            assert len(re.findall(r'\bndsFtPoseBindTree\(', text)) - calls <= (path.name == 'nds_ft_pose.c'), path
    assert calls == 1
