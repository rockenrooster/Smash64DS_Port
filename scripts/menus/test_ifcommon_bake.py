"""The HUD's pictures as the battle's loading makes them (nds_ifcommon_oam.c),
against their definition: every texel looked up by itself.

The compiled functions are the game's own. The definition below is what they were
until 2026-12-23: a search for the bitmap, the shuffle and the word order at each
of a pixel's four texels, then the bilinear mean."""
import shutil
import subprocess
from pathlib import Path

import pytest

from source_test_helpers import braced, function, source as read_split

ROOT = Path(__file__).resolve().parents[2]

HEAD = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8; typedef int32_t s32; typedef int16_t s16;
#define TRUE 1
#define FALSE 0
#define G_IM_FMT_IA 3
#define G_IM_FMT_I 4
#define G_IM_SIZ_4b 0
#define G_IM_SIZ_8b 1
#define NDS_IFCOMMON_SOURCE_ROWS 96u
#define NDS_IFCOMMON_BAKE_CODE
#define NDS_IFCOMMON_GO_ALPHA_THRESHOLD 112u
#define NDS_IFCOMMON_CLOUD_ATLAS_HEIGHT 128u
#define NDS_IFCOMMON_MAX_TILES 9u
typedef struct { s16 width, width_img, s, t; void *buf; s16 actualHeight, LUToffset; } Bitmap;
typedef struct { s16 width, height, nbitmaps, bmheight; u8 bmfmt, bmsiz; Bitmap *bitmap; } Sprite;
'''

REFERENCE = r'''
static u32 texel(const Sprite *s, u32 bits, u32 x, u32 y, int *ok)
{
    u32 from = 0, i;
    for (i = 0; i < (u32)s->nbitmaps && from < (u32)s->height; i++)
    {
        const Bitmap *b = &s->bitmap[i];
        u32 w = b->width, img = b->width_img ? (u32)b->width_img : w;
        u32 h = b->actualHeight ? (u32)b->actualHeight : (u32)s->bmheight;
        u32 adv = s->bmheight ? (u32)s->bmheight : h, ly;
        const u8 *p = b->buf;
        if (y < from || y >= from + h || x >= w) { from += adv; continue; }
        ly = y - from; *ok = 1;
        if (bits == 32) { u32 v; memcpy(&v, p + 4 * (ly * img + (x ^ ((ly & 1) ? 2 : 0))), 4); return v; }
        if (bits == 8) return p[(ly * img + (x ^ ((ly & 1) ? 4 : 0))) ^ 3];
        x ^= (ly & 1) ? 8 : 0;
        w = p[(ly * ((img + 1) / 2) + (x >> 1)) ^ 3];
        return (x & 1) ? (w & 15) : (w >> 4);
    }
    *ok = 0; return 0;
}
static void blend(const u32 t[4], u32 fx, u32 fy, u8 out[4])
{
    u32 w[4] = { (256 - fx) * (256 - fy), fx * (256 - fy), (256 - fx) * fy, fx * fy }, a = 0, i, c;
    for (i = 0; i < 4; i++) a += (t[i] & 255) * w[i];
    out[3] = (u8)((a + 0x8000) >> 16); out[0] = out[1] = out[2] = 0;
    for (c = 0; a != 0 && c < 3; c++)
    {
        uint64_t v = 0;
        for (i = 0; i < 4; i++) v += (uint64_t)((t[i] >> (24 - 8 * c)) & 255) * (t[i] & 255) * w[i];
        out[c] = (u8)((v + a / 2) / a);
    }
}
static u32 shade(const NDSIFCommonAssetSpec *p, int ia8, u32 v)
{
    u32 i = v >> 4, k = i * 17, n = 255 - k;
    if (!ia8) return (u32)p->red << 24 | (u32)p->green << 16 | (u32)p->blue << 8 | v * 17;
    return ((p->red * k + p->env_red * n + 127) / 255) << 24 | ((p->green * k + p->env_green * n + 127) / 255) << 16 |
           ((p->blue * k + p->env_blue * n + 127) / 255) << 8 | (v & 15) * 17;
}
static int pixel08(const Sprite *s, u32 bits, const NDSIFCommonAssetSpec *p, u32 dx, u32 dy, u8 out[4])
{
    u32 xq = dx * 320 + 32, yq = dy * 320 + 32, x = xq >> 8, y = yq >> 8, t[4], i; int ok;
    u32 nx = x + 1 < (u32)s->width ? x + 1 : x, ny = y + 1 < (u32)s->height ? y + 1 : y;
    u32 at[4][2] = { { x, y }, { nx, y }, { x, ny }, { nx, ny } };
    if (x >= (u32)s->width || y >= (u32)s->height) return 0;     /* (a strip may go on below the picture) */
    for (i = 0; i < 4; i++)
    {
        t[i] = texel(s, bits, at[i][0], at[i][1], &ok);
        if (!ok) return 0;
        if (p) t[i] = shade(p, bits == 8, t[i]);
    }
    blend(t, xq & 255, yq & 255, out);
    return 1;
}
static u32 mean8(const Sprite *s, s32 xq, s32 yq)
{
    u32 x = 0, y = 0, fx = 0, fy = 0, nx, ny; int ok;
    if (xq > 0) { x = (u32)xq >> 8; fx = xq & 255; if (x + 1 >= (u32)s->width) { x = s->width - 1; fx = 0; } }
    if (yq > 0) { y = (u32)yq >> 8; fy = yq & 255; if (y + 1 >= (u32)s->height) { y = s->height - 1; fy = 0; } }
    nx = fx ? x + 1 : x; ny = fy ? y + 1 : y;
    return ((texel(s, 8, x, y, &ok) * (256 - fx) + texel(s, 8, nx, y, &ok) * fx) * (256 - fy) +
            (texel(s, 8, x, ny, &ok) * (256 - fx) + texel(s, 8, nx, ny, &ok) * fx) * fy + 0x8000) >> 16;
}
'''

MAIN = r'''
static u32 seed = 1;
static u32 rnd(u32 n) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % n; }
static u8 file[1 << 18];
static Bitmap maps[8];
/* A picture of strips, each a row or two longer than its step at times, its alphas mostly 0 or whole. */
static void picture(Sprite *s, u32 bits, u32 width, u32 height)
{
    u32 step = 8 + 2 * rnd(12), i, at = 0, unit = bits == 32 ? 4 : bits == 8 ? 8 : 16;
    u32 img = (width + unit - 1) / unit * unit;
    memset(s, 0, sizeof(*s)); s->width = width; s->height = height; s->bmheight = step; s->bitmap = maps;
    s->nbitmaps = (height + step - 1) / step;
    if (s->nbitmaps > 8) { step = (height + 7) / 8; step += step & 1; s->bmheight = step; s->nbitmaps = (height + step - 1) / step; }
    for (i = 0; i < (u32)s->nbitmaps; i++)
    {
        u32 left = height - i * step, h = left < step ? left : step, bytes;
        h += rnd(2);
        maps[i] = (Bitmap){ .width = width, .width_img = img, .buf = file + at, .actualHeight = h };
        bytes = (bits == 4 ? img / 2 : img * bits / 8) * h; at += (bytes + 7) & ~7u;
    }
    assert(at < sizeof(file));
    for (i = 0; i < at; i++) file[i] = (u8)rnd(256);
    if (bits == 32) for (i = 0; i < at; i += 4) if (rnd(4)) file[i] = rnd(3) ? 255 : 0;
}
int main(void)
{
    u32 round, x, y, checked = 0, drawn = 0;
    for (round = 0; round < 160; round++)
    {
        Sprite s; NDSIFCommonSource src; u8 out[4];
        const u32 width = 17 + rnd(56), height = 9 + rnd(66);
        if (round % 4 == 0)
        {   /* GO and the end letters */
            u32 dw = (width * 4 + 4) / 5, dh = (height * 4 + 4) / 5, sx = rnd(9);
            picture(&s, 32, width, height); assert(ndsIFCommonOpenSource(&src, &s, file, sizeof(file), 32));
            for (y = 0; y < dh + 1; y++)
            {
                u16 row[96]; memset(row, 0, sizeof(row)); ndsIFCommonBakeGoRow(&src, sx, y, dw + 1 - sx, row);
                for (x = sx; x < dw + 1; x++)
                {
                    u16 want = 0;
                    if (pixel08(&s, 32, NULL, x, y, out) && out[3] >= 112) want = ndsIFCommonPackRgb15(out[0], out[1], out[2]);
                    assert(row[x - sx] == want); checked++; drawn += want != 0;
                }
            }
        }
        else if (round % 4 == 1)
        {   /* a light, and a contour at twice the size */
            const u32 kind = rnd(2); static u8 atlas[256 * 128]; u8 texels[256]; u32 i, some = 0;
            NDSIFCommonCloudSpec c = { .kind = kind, .palette_index = 1 + rnd(4), .source_x = rnd(6), .source_y = rnd(3) };
            const u32 w = width < 54 ? width : 54, h = height < 56 ? height : 56;
            c.width = (kind == nNDSIFCommonCloudLight ? w * 4 / 5 : w * 2) - c.source_x; c.height = (kind == nNDSIFCommonCloudLight ? h * 4 / 5 : h * 2) - c.source_y;
            picture(&s, 8, w, h); assert(ndsIFCommonOpenSource(&src, &s, file, sizeof(file), 8));
            for (i = 0; i < 256; i++) texels[i] = i < 8 ? 0 : (u8)(((i * 31 + 127) / 255) << 3 | c.palette_index);
            memset(atlas, 0, sizeof(atlas)); i = ndsIFCommonBakeCloud(&src, &c, texels, atlas, 256);
            for (y = 0; y < c.height; y++) for (x = 0; x < c.width; x++)
            {
                const u32 v = kind == nNDSIFCommonCloudLight ?
                    mean8(&s, (c.source_x + x) * 320 + 32, (c.source_y + y) * 320 + 32) :
                    mean8(&s, (s32)((c.source_x + x) * 128) - 64, (s32)((c.source_y + y) * 128) - 64);
                const u8 want = v < 8 ? 0 : (u8)(((v * 31 + 127) / 255) << 3 | c.palette_index);
                assert(atlas[y * 256 + x] == want); some += want != 0; checked++;
            }
            assert(i == some); drawn += some;
        }
        else
        {   /* the lamps */
            const int ia8 = round & 1; NDSIFCommonTrafficSource t; NDSIFCommonAssetSpec p;
            memset(&p, 0, sizeof(p)); p.red = rnd(256); p.green = rnd(256); p.blue = rnd(256);
            p.env_red = rnd(256); p.env_green = rnd(256); p.env_blue = rnd(256);
            picture(&s, ia8 ? 8 : 4, width, height); s.bmfmt = ia8 ? G_IM_FMT_IA : G_IM_FMT_I; s.bmsiz = ia8 ? G_IM_SIZ_8b : G_IM_SIZ_4b;
            assert(ndsIFCommonOpenTrafficSource(&t, &s, &p, file, sizeof(file)));
            for (y = 0; y < height; y++) for (x = 0; x < width; x++)
            {
                u8 got[4]; int ok; const u32 v = texel(&s, ia8 ? 8 : 4, x, y, &ok);
                assert(ok && ndsIFCommonTrafficTexel(&t, x, y) == shade(&p, ia8, v));
                if (pixel08(&s, ia8 ? 8 : 4, &p, x, y, out))
                {
                    assert(ndsIFCommonSampleTraffic(&t, x, y, got) && memcmp(got, out, 4) == 0); drawn += out[3] != 0;
                }
                else assert(!ndsIFCommonSampleTraffic(&t, x, y, got));
                checked++;
            }
        }
        /* a picture that leaves the file is refused */
        if (round % 4 == 0) { maps[s.nbitmaps - 1].buf = file + sizeof(file) - 4; assert(!ndsIFCommonOpenSource(&src, &s, file, sizeof(file), 32)); }
    }
    printf("%u %u\n", checked, drawn);
    return 0;
}
'''


def test_the_pictures_are_the_definition_s(tmp_path):
    compiler = shutil.which('gcc') or shutil.which('clang')
    if compiler is None:
        pytest.skip('no host C compiler')
    text = read_split(ROOT / 'src/nds/nds_ifcommon_oam.c')
    types = [braced(text, p, True) for p in (
        r'typedef struct NDSIFCommonTileSpec\b', r'typedef struct NDSIFCommonCloudSpec\b', r'enum NDSIFCommonCloudKind\b',
        r'typedef struct NDSIFCommonAssetSpec\b', r'typedef struct NDSIFCommonSource\b',
        r'typedef struct NDSIFCommonTrafficSource\b')]
    functions = [function(text, n) for n in (
        'ndsIFCommonPackRgb15', 'ndsIFCommonRangeValid', 'ndsIFCommonOpenSource', 'ndsIFCommonBlendTexels',
        'ndsIFCommonBakeGoRow')]
    lamps = [function(text, n) for n in (
        'ndsIFCommonOpenTrafficSource', 'ndsIFCommonTrafficTexel', 'ndsIFCommonSampleTraffic', 'ndsIFCommonSampleAxis',
        'ndsIFCommonBakeCloud')]
    code = tmp_path / 'bake.c'
    code.write_text('\n'.join([HEAD, *types, *functions, *lamps, REFERENCE, MAIN]), encoding='utf-8')
    exe = tmp_path / 'bake.exe'
    built = subprocess.run([compiler, '-std=gnu11', '-O1', '-Wall', str(code), '-o', str(exe)], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[-3000:]
    ran = subprocess.run([str(exe)], capture_output=True, text=True)
    assert ran.returncode == 0, ran.stdout + ran.stderr
    checked, drawn = map(int, ran.stdout.split())
    assert checked > 300000 and drawn > checked // 4
