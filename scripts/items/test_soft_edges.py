"""An item's picture that mixes two colours, and fades out at its rim, is known for what it is.

(PRIM - ENV) * TEXEL0 + ENV cannot be drawn by a DS as such: the texture is made with the mix in it. Whether a list's
combiner is that mix, ndsRendererHardwarePrimEnvTexel0BlendMode says from its words. Until 25 December 2026 it read a
list of two cycles by its second one, and the spark on Link's bomb, whose second cycle only hands the first one on, was
no mix: flat orange, black at the rim. Here the function is held against the combiner's own arithmetic, for every pair
of words the native code has and in both cycle types."""
import random
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
for _folder in ('scripts', 'scripts/stages'):
    sys.path.insert(0, str(ROOT / _folder))
import _paths  # noqa: E402,F401
import generate_nds_native_link_bomb as bomb  # noqa: E402
from source_test_helpers import function, source  # noqa: E402

NONE, PRIM_ALPHA, SOURCE_ALPHA, PRIM_RGB = range(4)
# The words that any copy of the code has; what the generators wrote is added where it is there.
WORDS = {(0xfc30fe61, 0x55fef379), (0xfc309661, 0x552eff7f), (0xfc30ffff, 0x5ffef238), (0xfc309604, 0x5ffefff8), (0xfc127fff, 0xfffff238),
         (0xfcffffff, 0xfffe7c38), (0xfc127e24, 0xfffff3f9), (0xfc121824, 0xff33ffff), (0xfc121624, 0xff2fffff), (0xfc127eac, 0xf0fff238)}


def combine(words, two_cycles, t0, prim, shade, env):
    """The RDP's combiner: (A - B) * C + D, once or twice. Colours as (colour, alpha); None: a source these lists never use."""
    w0, w1 = words

    def step(last, a, b, c, d, aa, ab, ac, ad):
        rgb = {0: last[0], 1: t0[0], 3: prim[0], 4: shade[0], 5: env[0], 6: 1.0}
        alphas = {0: last[1], 1: t0[1], 3: prim[1], 4: shade[1], 5: env[1], 6: 1.0, 7: 0.0}
        third = {**{k: rgb[k] for k in (0, 1, 3, 4, 5)}, 7: last[1], 8: t0[1], 10: prim[1], 11: shade[1], 12: env[1]}
        zero = lambda table, k, first: 0.0 if k >= first else table.get(k)
        colour = zero(rgb, a, 7), zero(rgb, b, 7), zero(third, c, 16), zero(rgb, d, 7)
        alpha = alphas.get(aa), alphas.get(ab), 0.0 if ac == 7 else (None if ac == 0 else alphas.get(ac)), alphas.get(ad)
        mix = lambda v: None if None in v else (v[0] - v[1]) * v[2] + v[3]
        return mix(colour), mix(alpha)
    first = step((None, None), w0 >> 20 & 15, w1 >> 28 & 15, w0 >> 15 & 31, w1 >> 15 & 7, w0 >> 12 & 7, w1 >> 12 & 7, w0 >> 9 & 7, w1 >> 9 & 7)
    if not two_cycles:
        return first
    return step(first, w0 >> 5 & 15, w1 >> 24 & 15, w0 & 31, w1 >> 6 & 7, w1 >> 21 & 7, w1 >> 3 & 7, w1 >> 18 & 7, w1 & 7)


def meaning(words, two_cycles):
    """What the combiner makes of any texel and any colours."""
    rng = random.Random(5)
    left = {PRIM_ALPHA, SOURCE_ALPHA, PRIM_RGB}
    shaded = {True, False}
    for _ in range(40):
        t0, prim, shade, env = ((rng.random(), rng.random()) for _ in range(4))
        colour, alpha = combine(words, two_cycles, t0, prim, shade, env)
        if colour is None or alpha is None:
            return NONE
        near = lambda a, b: abs(a - b) < 1e-9
        mix = env[0] + (prim[0] - env[0]) * t0[0]
        shaded &= {s for s in (True, False) if near(colour, mix * (shade[0] if s else 1.0))}
        left &= {m for m, c, a in ((PRIM_ALPHA, bool(shaded), t0[1] * prim[1]), (SOURCE_ALPHA, bool(shaded), t0[1]),
                                   (PRIM_RGB, near(colour, prim[0]), t0[1])) if c and near(alpha, a)}
    return left.pop() if left else NONE


def modes(pairs, folder):
    effects = source(ROOT / 'src/nds/nds_renderer_textures_effects.c')
    names = source(ROOT / 'src/nds/nds_renderer_preamble.c')
    defines = '\n'.join(re.findall(r'^#define NDS_RENDERER_(?:[AC]CMUX_\w+|PRIM_ENV_BLEND_\w+|MDSFT_CYCLETYPE|CYC\w+) .*$', names, re.M))
    parts = '\n'.join(function(effects, 'ndsRendererHardware' + name) for name in (
        'UseSecondCycle', 'SecondCycleIsShadePassThrough', 'SecondCycleIsPass', 'PrimEnvTexel0BlendMode'))
    (folder / 'mode.c').write_text(f"""#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint32_t u32; typedef int32_t s32; typedef int32_t sb32;
#define TRUE 1
#define FALSE 0
{defines}
typedef struct {{ u32 texture_combine_count, texture_combine_w0, texture_combine_w1, othermode_h; }} NDSRendererStats;
{parts}
int main(void)
{{
    NDSRendererStats stats = {{ 1u, 0u, 0u, 0u }}; unsigned w0, w1, two;
    while (scanf("%x %x %u", &w0, &w1, &two) == 3) {{
        stats.texture_combine_w0 = w0; stats.texture_combine_w1 = w1; stats.othermode_h = two << 20;
        printf("%u\\n", ndsRendererHardwarePrimEnvTexel0BlendMode(&stats));
    }}
    return 0;
}}
""", encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', folder / 'mode.c', '-o', folder / 'mode.exe'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]
    ran = subprocess.run([folder / 'mode.exe'], input='\n'.join('%08x %08x %d' % p for p in pairs), capture_output=True, text=True)
    return [int(v) for v in ran.stdout.split()]


def test_every_list_is_read_as_the_combiner_reads_it(tmp_path):
    words = set(WORDS)
    for path in [*(ROOT / 'src/nds').glob('*.inc'), *(ROOT / 'src/nds/generated').glob('*.inc')]:
        text = path.read_text(encoding='utf-8', errors='replace')
        words |= {(int(a, 16), int(b, 16)) for a, b in re.findall(r'0x(fc[0-9a-f]{6})u?,\s*0x([0-9a-f]{8})', text, re.I)}
    pairs = [(*w, two) for w in sorted(words) for two in (0, 1)]
    found = modes(pairs, tmp_path)
    assert len(found) == len(pairs)
    expected = [meaning(p[:2], p[2]) for p in pairs]
    # One cycle with SHADE is never read as a mix, on purpose: only a second cycle's SHADE is the DS's own modulate.
    wrong = [('%08x %08x' % p[:2], p[2], e, f) for p, e, f in zip(pairs, expected, found) if e != f]
    assert wrong == []


def test_the_spark_on_links_bomb():
    _, fuse, _, _ = bomb.decode(False)
    words = next(w for w in fuse if w[0] >> 24 == 0xfc)
    assert next(w for w in fuse if w[0] == 0xe3000a01)[1] == 1 << 20                # two cycles
    assert meaning(words, 1) == SOURCE_ALPHA
    prim, env, blend = (next(w for w in fuse if w[0] >> 24 == c)[1] for c in (0xfa, 0xfb, 0xf9))
    assert (prim >> 8, env >> 8, blend & 0xff) == (0xffffac, 0xfeb800, 8)           # light yellow over orange, no black
    image = bomb.sm.load_o2r(bomb.REPO, bomb.BOMB_FILE).payload[bomb.FUSE_IMAGE_OFFSET:][:bomb.FUSE_IMAGE_BYTES]
    alphas = [v & 15 for v in image]
    assert sum(0 < a < 15 for a in alphas) > 40 and alphas.count(15) > 40           # a rim that fades
