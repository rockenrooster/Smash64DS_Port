"""The glass of a fighter out of the picture: the same numbers and corners as the source's long way.

renderer_fighter_magnify.c places the bubble and its arrow without 64-bit divisions, nds_renderer_magnify.c writes its
polygons as packed words. Both are compiled from the source; the words are taken apart as the engine reads them and held
against the formulas as they were first written, a division for each length and VTX_16 for each corner."""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLACE = ROOT / 'src/port/renderer_fighter_magnify.c'
WORDS = ROOT / 'src/nds/nds_renderer_magnify.c'
STREAM = ROOT / 'include/nds/nds_gx_stream.h'
HEAD = r'''
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int8_t s8; typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int16_t s16; typedef int16_t v16;
typedef int32_t s32; typedef int64_t s64; typedef uint64_t u64;
#define POLY_ALPHA(n) ((u32)(n) << 16)
#define POLY_ID(n) ((u32)(n) << 24)
#define POLY_CULL_NONE (3u << 6)
enum { GL_TRIANGLE, GL_QUAD, GL_TRIANGLE_STRIP, GL_QUAD_STRIP };
static struct { s32 viewport_width, viewport_height; } gGMCameraStruct;
static s64 ndsHwMathDivideFast(s64 a, s64 b) { return a / b; }
static u32 ndsHwMathSqrt64Fast(u64 v) { u64 r = (u64)sqrtl((long double)v); while (r * r > v) r--; while ((r + 1) * (r + 1) <= v) r++; return (u32)r; }
typedef struct { s32 x_q12, y_q12, radius_x_q12, radius_y_q12, rim_x_q12, rim_y_q12, arrow_q12[3][2]; u16 fill_rgb15, rim_rgb15, arrow_rgb15; } NDSRendererMagnifyFrame;
'''
MAIN = r'''
static u32 state = 20261223u;
static u32 rnd(u32 n) { state = state * 1664525u + 1013904223u; return (u32)(((u64)state * n) >> 32); }
static s32 X(s32 x) { return (128 << 12) + (s32)((s64)x * 256 / gGMCameraStruct.viewport_width); }
static s32 Y(s32 y) { return (96 << 12) - (s32)((s64)y * 192 / gGMCameraStruct.viewport_height); }
static s32 LX(s32 scale, s32 t) { return X((s32)(((s64)scale * t) / 10)) - (128 << 12); }
static s32 LY(s32 scale, s32 t) { return (96 << 12) - Y((s32)(((s64)scale * t) / 10)); }
static void reference(NDSRendererMagnifyFrame *f, s32 *box, s32 px, s32 py, s32 scale)
{
    static const s8 arrow[3][2] = { { 0, 40 }, { 6, 26 }, { -6, 26 } };
    s32 bx, by, ux, uy, k; s64 len;
    ndsFighterMagnifyPosition(px, py, scale, &bx, &by);
    f->x_q12 = X(bx); f->y_q12 = Y(by); box[0] = LX(scale, 74); box[1] = LY(scale, 74);
    f->radius_x_q12 = LX(scale, 94); f->radius_y_q12 = LY(scale, 94); f->rim_x_q12 = LX(scale, 106); f->rim_y_q12 = LY(scale, 106);
    len = ndsHwMathSqrt64Fast((u64)(((s64)px * px) + ((s64)py * py)));
    ux = (len > 0) ? (s32)((s64)px * 4096 / len) : 0; uy = (len > 0) ? (s32)((s64)py * 4096 / len) : 4096;
    for (k = 0; k < 3; k++) {
        s64 mx = arrow[k][0], my = arrow[k][1];
        f->arrow_q12[k][0] = X(bx + (s32)((((mx * uy) + (my * ux)) * scale) >> 13));
        f->arrow_q12[k][1] = Y(by + (s32)((((my * uy) - (mx * ux)) * scale) >> 13));
    }
}
typedef struct { u32 xy; u16 z; u32 fmt, color, type; } Corner;
static u32 corner(s32 x_q12, s32 y_q12)
{
    s32 x = (x_q12 >> 7) - 4096, y = 4096 - (y_q12 / 96);
    x = x < -32768 ? -32768 : x > 32767 ? 32767 : x; y = y < -32768 ? -32768 : y > 32767 ? 32767 : y;
    return (u32)(u16)x | ((u32)(u16)y << 16);
}
static u32 drawn(const NDSRendererMagnifyFrame *f, Corner *to)
{
    u32 fill[17], rim[17], centre = corner(f->x_q12, f->y_q12), n = 0u, k, i;
    const u32 plain = POLY_ALPHA(31u) | POLY_CULL_NONE | POLY_ID(61u), band = POLY_ALPHA(16u) | POLY_CULL_NONE | POLY_ID(62u);
    for (k = 0u; k < 17u; k++) {
        const s16 *c = sNdsRendererMagnifyCircle[k & 15u];
        fill[k] = corner(f->x_q12 + ((f->radius_x_q12 * c[0]) >> 12), f->y_q12 - ((f->radius_y_q12 * c[1]) >> 12));
        rim[k] = corner(f->x_q12 + ((f->rim_x_q12 * c[0]) >> 12), f->y_q12 - ((f->rim_y_q12 * c[1]) >> 12));
    }
    for (k = 0u; k < 16u; k += 2u) for (i = 0u; i < 4u; i++)
        to[n++] = (Corner){ i ? fill[k + i - 1u] : centre, (u16)-819, plain, f->fill_rgb15, GL_QUAD };
    for (k = 0u; k < 34u; k++) to[n++] = (Corner){ (k & 1u) ? rim[k / 2u] : fill[k / 2u], (u16)-819, band, f->rim_rgb15, GL_QUAD_STRIP };
    for (k = 0u; k < 3u; k++) to[n++] = (Corner){ corner(f->arrow_q12[k][0], f->arrow_q12[k][1]), (u16)-3891, plain, f->arrow_rgb15, GL_TRIANGLE };
    return n;
}
/* The engine: packed commands and their parameters; 0xffffffff where it would lose its place. */
static u32 engine(const u32 *w, u32 count, Corner *to)
{
    Corner now = { 0 }; u32 i = 0u, n = 0u, open = 0u;
    while (i < count) {
        u32 head = w[i++], last = 0u;
        for (; head != 0u; head >>= 8) {
            last = 1u;
            switch (head & 0xffu) {
            case 0x41: open = 0u; last = 0u; break;
            case 0x29: if (open) return ~0u; now.fmt = w[i++]; break;
            case 0x20: now.color = w[i++]; break;
            case 0x40: now.type = w[i++]; open = 1u; break;
            case 0x23: now.xy = w[i++]; now.z = (u16)w[i++]; if (!open) return ~0u; to[n++] = now; break;
            case 0x25: now.xy = w[i++]; if (!open) return ~0u; to[n++] = now; break;
            default: return ~0u;
            }
        }
        if (!last) return ~0u;      /* a last command without a parameter wants a word behind it */
    }
    return (i == count) ? n : ~0u;
}
int main(void)
{
    u32 round, wrong = 0u, places = 0u, most = 0u;
    for (round = 0u; round < 300000u; round++) {
        NDSRendererMagnifyFrame a, b; NDSFighterMagnifyLens lens; s32 box[2]; Corner x[80], y[80]; u32 words[NDS_RENDERER_MAGNIFY_WORDS + 8u], n, m;
        const u32 reach = 1u << (4u + rnd(24u));
        const s32 px = rnd(50u) ? (s32)rnd(2u * reach) - (s32)reach : 0, py = rnd(50u) ? (s32)rnd(2u * reach) - (s32)reach : 0;
        const s32 scale = 1 + (s32)rnd(3u << 12);
        gGMCameraStruct.viewport_width = rnd(8u) ? 300 : 140 + (s32)rnd(180u); gGMCameraStruct.viewport_height = rnd(8u) ? 220 : 130 + (s32)rnd(110u);
        memset(&a, 0, sizeof(a)); memset(&b, 0, sizeof(b));
        reference(&a, box, px, py, scale);
        ndsFighterMagnifyLensFill(&lens, scale); ndsFighterMagnifyPlace(&b, &lens, px, py);
        a.fill_rgb15 = b.fill_rgb15 = (u16)rnd(32768u); a.rim_rgb15 = b.rim_rgb15 = (u16)rnd(32768u); a.arrow_rgb15 = b.arrow_rgb15 = (u16)rnd(32768u);
        places += memcmp(&a, &b, sizeof(a)) || lens.box[0] != box[0] || lens.box[1] != box[1];
        n = ndsRendererMagnifyWords(&b, words); most = n > most ? n : most;
        m = engine(words, n, y); memset(words, 0, sizeof(words));
        if (m != drawn(&a, x) || m != 69u) { wrong++; continue; }
        for (n = 0u; n < m; n++) if (x[n].xy != y[n].xy || x[n].z != y[n].z || x[n].fmt != y[n].fmt || x[n].color != y[n].color || x[n].type != y[n].type) { wrong++; break; }
    }
    printf("%u %u %u %u\n", places, wrong, most, NDS_RENDERER_MAGNIFY_WORDS);
    return 0;
}
'''


def plain(text):
    return re.sub(r'__attribute__\(\((?:[^()]|\([^()]*\))*\)\)', '', text)


def test_the_glass_is_drawn_as_before(tmp_path):
    place, words, stream = (p.read_text(encoding='utf-8') for p in (PLACE, WORDS, STREAM))
    parts = [HEAD] + re.findall(r'^#define NDS_GX_CMD_\w+ .*$', stream, re.M) + re.findall(r'^#define NDS_FIGHTER_MAGNIFY_\w+_X10 \d+', place, re.M)
    parts.append(plain(place[place.index('static s32 ndsFighterMagnifyClamp('):place.index('/* gmCameraPlayerMagnifyFuncMatrix')]))
    parts.append(plain(place[place.index('/* ifCommonPlayerMagnifyGetPosition'):place.index('static u16 ndsFighterMagnifyRgb15(')]))
    parts.append(plain(words[words.index('static const s16 sNdsRendererMagnifyCircle'):words.index('/* The magnified fighter\'s viewport')]))
    parts.append(plain(words[words.index('/* A corner of the frame'):words.index('void ndsRendererDrawMagnifyFrames(')]))
    c = tmp_path / 'glass.c'
    c.write_text('\n'.join(parts + [MAIN]), encoding='utf-8')
    exe = tmp_path / 'glass.exe'
    subprocess.run(['gcc', '-O2', '-fno-strict-aliasing', '-w', str(c), '-o', str(exe), '-lm'], check=True)
    out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout
    places, wrong, most, room = map(int, out.split())
    assert places == wrong == 0
    assert most == room
