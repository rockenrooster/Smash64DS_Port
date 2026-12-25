"""An alpha made of constants alone, as the RDP makes it: (a - b) * 0 + d, 1 or 0.

The commonest of all is (0 - 0) * 0 + 1, plain opaque. ndsRendererHardwareAlpha saw the zeros and said 0 until 25 December
2026. It is asked only under a mode that reads the alpha, so few lists showed it: Fox's reflected shot, and PK Fire's bolt
as soon as weapons started in the camera's translucent mode. The function is compiled here as it is."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function  # noqa: E402

TEXT = (ROOT / 'src/nds/nds_renderer_textures_effects.c').read_text(encoding='utf-8')
FUNCTIONS = ('ndsRendererHardwareUseSecondCycle', 'ndsRendererHardwareSecondCycleIsShadePassThrough', 'ndsRendererHardwareSecondCycleIsPass',
             'ndsRendererCombineUsesAlpha', 'ndsRendererCombineSecondOutputUsesAlpha', 'ndsRendererHardwareOutputUsesAlpha',
             'ndsRendererHardwarePrimEnvTexel0BlendMode', 'ndsRendererHardwareBlendModeKeepsTexelCoverage', 'ndsRendererHardwareBlendAlphaUsesMemory',
             'ndsRendererHardwareAlpha')
MAIN = r'''
int main(int argc, char **argv)
{
    unsigned w0, w1, mode, two;
    (void)argc; (void)argv;
    while (scanf("%x %x %x %u", &w0, &w1, &mode, &two) == 4) {
        const NDSRendererStats stats = { .texture_combine_count = 1u, .texture_combine_w0 = w0, .texture_combine_w1 = w1, .othermode_l = mode,
                                         .othermode_h = two ? NDS_RENDERER_CYC_2CYCLE : 0u, .prim_color = 0x10101010u, .env_color = 0x20202020u };
        const NDSRendererInputVertex corner = { 0u };       /* a normal's fourth byte */
        printf("%u %u\n", ndsRendererHardwareAlpha(&stats, NULL), ndsRendererHardwareAlpha(&stats, &corner));
    }
    return 0;
}
'''
XLU, CUT = 0x005049d8, 0x00553078       # AA_ZB_XLU_SURF, AA_ZB_TEX_EDGE: both read the alpha
ONE, ZERO, COMBINED = 6, 7, 0


@pytest.fixture(scope='module')
def alpha(tmp_path_factory):
    folder = tmp_path_factory.mktemp('alpha')
    defines = '\n'.join(re.findall(r'^#define NDS_RENDERER_\w+ (?:0x)?[0-9a-fA-F]+u$|^#define NDS_RENDERER_CYC\w+ .*$', (ROOT / 'src/nds/nds_renderer_preamble.c').read_text(encoding='utf-8'), re.M))
    head = '''#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32; typedef int32_t s32; typedef int32_t sb32; typedef uint8_t u8;
#define TRUE 1
#define FALSE 0
typedef struct { u32 texture_combine_count, texture_combine_w0, texture_combine_w1, othermode_h, othermode_l, prim_color, env_color; } NDSRendererStats;
typedef struct { u8 a; } NDSRendererInputVertex;
'''
    (folder / 'alpha.c').write_text(head + defines + '\n' + '\n'.join(function(TEXT, n) for n in FUNCTIONS) + MAIN, encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', folder / 'alpha.c', '-o', folder / 'alpha.exe'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]

    def ask(rows):
        ran = subprocess.run([folder / 'alpha.exe'], input=''.join(f'{w0:x} {w1:x} {mode:x} {two}\n' for w0, w1, mode, two in rows), capture_output=True, text=True, check=True)
        return [tuple(map(int, l.split())) for l in ran.stdout.split('\n') if l]
    return ask


def words(first, second):
    """A combiner that shows SHADE, with the alphas (a, b, c, d) of its two steps."""
    (a, b, c, d), (a1, b1, c1, d1) = first, second
    return (0xfc000000 | 15 << 20 | 31 << 15 | a << 12 | c << 9 | 15 << 5 | 31,
            0xf0000000 | 15 << 24 | a1 << 21 | c1 << 18 | 4 << 15 | b << 12 | d << 9 | 4 << 6 | b1 << 3 | d1)


@pytest.mark.parametrize('mode', (XLU, CUT), ids=('translucent', 'cut out'))
def test_every_constant_alpha(alpha, mode):
    rows, want = [], []
    for d in (ONE, ZERO):
        for a in (ONE, ZERO):
            for b in (COMBINED, ZERO):
                one = (a, b, ZERO, d)
                rows.append((*words(one, one), mode, 0))
                want.append(31 if d == ONE else 0)
                for last in ((ZERO, ZERO, ZERO, ONE), (ZERO, ZERO, ZERO, ZERO), (ZERO, ZERO, ZERO, COMBINED)):
                    rows.append((*words(one, last), mode, 1))
                    want.append(31 if last[3] == ONE or (last[3] == COMBINED and d == ONE) else 0)
    found = alpha(rows)
    if mode == CUT:                         # it cuts by the picture's alpha, the polygon is opaque whatever it is
        want = [31] * len(want)
    assert found == [(w, w) for w in want]


def test_the_lists_that_were_gone(alpha):
    """PK Fire's bolt (relocData file 345, 0x0) and Fox's shot where no quad does: SHADE, alpha 1."""
    assert words((ZERO, ZERO, ZERO, ONE), (ZERO, ZERO, ZERO, ONE))[1] & 0xfff == 0xfffe7d3e & 0xfff
    assert alpha([(0xfcffffff, 0xfffe7d3e, XLU, 0)]) == [(31, 31)]


def test_other_alphas_are_read_as_before(alpha):
    rows = [(*words((ZERO, ZERO, ZERO, d), (ZERO, ZERO, ZERO, d)), XLU, 0) for d in (3, 5, 4)]
    assert alpha(rows) == [(0x10 >> 3, 0x10 >> 3), (0x20 >> 3, 0x20 >> 3), (31, 0)]     # PRIM, ENV, the corner's
    assert alpha([(0xfcffffff, 0xfffe7038, 0x00552078, 0)]) == [(31, 31)]              # an opaque mode reads none
