"""The CI4 copy that a graded quad binds (ndsGradedQuadCi4Fill, src/nds/
nds_native_textured_quad.exec.inc): two passes over the texels, against its rule spelled
out texel by texel on random images, palettes and sizes in both byte orders."""
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO / 'scripts/menus'), str(REPO / 'scripts/stages')]
from source_test_helpers import braced, function                    # noqa: E402
from test_stage_previews import compiled                            # noqa: E402

SOURCE = (REPO / 'src/nds/nds_native_textured_quad.exec.inc').read_text(encoding='utf-8')
PROGRAM = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
/* SOURCE */
static u32 texel(const NDSGradedQuadFill *f, s32 x, s32 y)
{
    u32 at, index;

    if ((x < 0) || (y < 0) || (x >= (s32)f->width) || (y >= (s32)f->height)) return 17u;
    at = (u32)y * f->width + (u32)x;
    index = (f->image[(at >> 1) ^ f->lane] >> ((at & 1u) ? 0u : 4u)) & 15u;
    return (ndsGradedQuadTlutEntry(f, index) & 1u) ? index : 16u;
}
static u32 rule(const NDSGradedQuadFill *f, s32 x, s32 y)
{
    const u32 self = texel(f, x, y);
    const u32 around[4] = { texel(f, x - 1, y), texel(f, x + 1, y), texel(f, x, y - 1), texel(f, x, y + 1) };
    u32 k;

    for (k = 0u; k < 4u; k++)
    {
        if ((self < 16u) && (around[k] == 16u)) return (5u << 5) | self;
        if ((self == 16u) && (around[k] < 16u)) return (2u << 5) | around[k];
    }
    return (self < 16u) ? ((7u << 5) | self) : 0u;
}
static u32 seed = 12u;
static u32 dice(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
int main(void)
{
    static u8 image[4096], tlut[32], pixels[8192 + 8];
    static const u32 sizes[][2] = { { 64, 32 }, { 32, 32 }, { 16, 8 }, { 8, 64 }, { 4, 1 }, { 1, 4 }, { 64, 64 }, { 12, 5 }, { 2, 2 } };
    u32 turn, i, seen[4] = { 0 };

    for (turn = 0u; turn < 4000u; turn++)
    {
        const u32 *size = sizes[turn % 9u], sparse = dice(3u);
        NDSGradedQuadFill f = { image, tlut, size[0], size[1], (turn & 16u) ? 3u : 0u };
        const u32 count = f.width * f.height;

        for (i = 0u; i < sizeof(tlut); i++) tlut[i] = (u8)dice(256u);
        for (i = 0u; i < sizeof(image); i++) image[i] = (u8)(((sparse != 0u) && (dice(4u) != 0u)) ? ((i != 0u) ? image[i - 1u] : 0u) : dice(256u));
        memset(pixels, 0x77, sizeof(pixels));
        if (ndsGradedQuadCi4Fill(pixels, count, &f) != TRUE) return 1;
        for (i = 0u; i < count; i++)
        {
            const u32 want = rule(&f, (s32)(i % f.width), (s32)(i / f.width));

            seen[(want >> 5) == 7u ? 3 : (want >> 5) == 5u ? 2 : (want != 0u)]++;
            if (pixels[i] != want) { printf("turn %u texel %u of %ux%u: %02x, not %02x", turn, i, f.width, f.height, pixels[i], want); return 1; }
        }
        for (; i < count + 8u; i++) if (pixels[i] != 0x77u) { printf("wrote behind its end"); return 1; }
    }
    printf("%u %u %u %u", seen[0], seen[1], seen[2], seen[3]);
    return ((seen[0] > 100000u) && (seen[1] > 100000u) && (seen[2] > 100000u) && (seen[3] > 100000u)) ? 0 : 2;
}
'''


def test_the_two_passes_follow_the_rule(tmp_path):
    text = '\n'.join([braced(SOURCE, r'typedef struct NDSGradedQuadFill$', True), function(SOURCE, 'ndsGradedQuadTlutEntry'),
                      '#define NDS_GRADED_QUAD_CLEAR 16u',
                      '#define NDS_GRADED_QUAD_WAS_CLEAR(texel) ((texel) < (5u << 5))',
                      function(SOURCE, 'ndsGradedQuadCi4Fill').replace('__attribute__((target("arm")))', '')])
    ran = subprocess.run([str(compiled(tmp_path, 'fill', PROGRAM.replace('/* SOURCE */', text)))], capture_output=True, text=True)
    assert ran.returncode == 0, ran.stdout
