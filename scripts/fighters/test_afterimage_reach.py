"""A sword trail's corners: ndsAfterImageReach (src/port/renderer_adapter_fighter.c) must
give the whole number the source's binary32 gives, (s16)(at + way * reach), for every
place, way and reach a trail can have. Its C runs here against that expression."""

import re
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'src' / 'port' / 'renderer_adapter_fighter.c'

HEAD = r'''
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
typedef signed short s16; typedef int s32; typedef unsigned int u32; typedef float f32;
typedef long long s64; typedef unsigned long long u64;
_Static_assert(__FLT_EVAL_METHOD__ == 0, "binary32 as the source's");
static u32 slow;
'''

MAIN = r'''
static u32 seed = 1u;
static u32 next(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static f32 unit(void) { return ((s32)next()) * (1.0f / 2147483648.0f); }

int main(void)
{
    static const f32 reaches[] = { 50.0f, 250.0f, 80.0f, 580.0f, 33.3f, 416.6667f, -20.0f, 1.5f };
    u32 bad = 0u, i;
    const u32 count = 5000000u;

    for (i = 0u; i < count; i++)
    {
        const f32 reach = ((i & 7u) == 0u) ? unit() * 900.0f :
            reaches[next() % (sizeof(reaches) / sizeof(reaches[0]))];
        f32 way = unit();
        const s32 at = (s32)(next() % 60001u) - 30000;

        if ((i & 15u) == 1u) way = ldexpf(way, -(int)(next() % 40u));   /* nearly square to an axis */
        if ((i & 63u) == 2u) way = 0.0f;
        if ((i & 15u) == 3u) way = roundf(way * 32.0f) / 32.0f;         /* whole products */
        if (fabsf(at + way * reach) >= 32767.0f) continue;
        if (ndsAfterImageReach(at, way, reach) != (s16)(at + (way * reach)))
        {
            if (bad++ < 5u) printf("at %d way %a reach %a\n", at, way, reach);
        }
    }
    printf("different %u, by the float %u of %u\n", bad, slow, count);
    return bad != 0u;
}
'''


def test_reach_is_the_floats(tmp_path):
    gcc = shutil.which('gcc')
    if gcc is None:
        pytest.skip('no host gcc')
    text = SOURCE.read_text(encoding='utf-8')
    body = re.search(r'^static s16 __attribute__\(\(noinline, target\("arm"\)\)\)\nndsAfterImageReach\(.*?^\}\n', text, re.M | re.S).group()
    body = body.replace('__attribute__((noinline, target("arm")))', '')
    assert body.count('    return (s16)(at + (way * reach));') == 1
    body = body.replace('    return (s16)(at + (way * reach));', '    slow++;\n    return (s16)(at + (way * reach));')
    c = tmp_path / 'reach.c'
    c.write_text(HEAD + body + MAIN, encoding='utf-8')
    exe = tmp_path / 'reach.exe'
    subprocess.run([gcc, '-O2', '-fno-fast-math', '-ffp-contract=off', '-o', str(exe), str(c), '-lm'], check=True)
    out = subprocess.run([str(exe)], capture_output=True, text=True)
    assert out.returncode == 0, out.stdout
    by_float, count = map(int, re.search(r'by the float (\d+) of (\d+)', out.stdout).groups())
    assert by_float < count // 8, 'the short way is the usual one: ' + out.stdout
