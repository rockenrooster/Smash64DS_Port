"""The glass of a fighter out of the picture: the same numbers and corners as the source's long way.

renderer_fighter_magnify.c places the bubble and its arrow without 64-bit divisions, nds_renderer_magnify.c writes its
polygons as packed words. Both are compiled from the source; the words are taken apart as the engine reads them and held
against the formulas as they were first written, a division for each length and VTX_16 for each corner.

And the arrows at the picture's sides, which came with their camera's pass: their numbers are the game's file's, their
corners the source's matrices', and which of them show is what the source would have drawn. They lie over the scene, but
under a bubble that reaches over them."""
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLACE = ROOT / 'src/port/renderer_fighter_magnify.c'
WORDS = ROOT / 'src/nds/nds_renderer_magnify.c'
STREAM = ROOT / 'include/nds/nds_gx_stream.h'
RENDERER = ROOT / 'include/nds/nds_renderer.h'
CAMERA = ROOT / 'src/import/battleship_gmcamera_fixed.c'
SOURCE = ROOT / 'decomp/BattleShip-main'
HEAD = r'''
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int8_t s8; typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int16_t s16; typedef int16_t v16;
typedef int32_t s32; typedef int64_t s64; typedef uint64_t u64;
#define TRUE 1
#define FALSE 0
#define POLY_ALPHA(n) ((u32)(n) << 16)
#define POLY_ID(n) ((u32)(n) << 24)
#define POLY_CULL_NONE (3u << 6)
#define RGB15(r, g, b) ((u32)(r) | ((u32)(g) << 5) | ((u32)(b) << 10))
#define _Static_assert(a, b) extern int magnify_assert[(a) ? 1 : -1]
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


def run(tmp_path, main):
    place, words, stream, renderer = (p.read_text(encoding='utf-8') for p in (PLACE, WORDS, STREAM, RENDERER))
    parts = [HEAD] + re.findall(r'^#define NDS_GX_CMD_\w+ .*$', stream, re.M) + re.findall(r'^#define NDS_FIGHTER_MAGNIFY_\w+_X10 \d+', place, re.M)
    parts += re.findall(r'^#define NDS_RENDERER_MAGNIFY_ARROW_CORNERS .*$', renderer, re.M)
    parts.append(plain(place[place.index('static s32 ndsFighterMagnifyClamp('):place.index('/* gmCameraPlayerMagnifyFuncMatrix')]))
    parts.append(plain(place[place.index('/* ifCommonPlayerMagnifyGetPosition'):place.index('static u16 ndsFighterMagnifyRgb15(')]))
    parts.append(plain(place[place.index('#define NDS_FIGHTER_MAGNIFY_ARROWS_ROOT'):place.index('static unsigned int ndsFighterMagnifySubmitOnHotStack(')]))
    parts.append(plain(words[words.index('static const s16 sNdsRendererMagnifyCircle'):words.index('/* The magnified fighter\'s viewport')]))
    parts.append(plain(words[words.index('/* A corner of the frame'):words.index('void ndsRendererDrawMagnifyFrames(')]))
    c = tmp_path / 'glass.c'
    c.write_text('\n'.join(parts + [main]), encoding='utf-8')
    exe = tmp_path / 'glass.exe'
    subprocess.run(['gcc', '-O2', '-fno-strict-aliasing', '-w', str(c), '-o', str(exe), '-lm'], check=True)
    return list(map(int, subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split()))


def test_the_glass_is_drawn_as_before(tmp_path):
    places, wrong, most, room = run(tmp_path, MAIN)
    assert places == wrong == 0
    assert most == room


# The source's matrices over every set of joints: a root at one side, turned by 0 or 180 degrees, a joint moved along it,
# the triangle's corners, and the camera's orthographic look at the picture (ifcommon.c, gmcamera.c).
ARROWS = r"""
static u32 state = 20261223u;
static u32 rnd(u32 n) { state = state * 1664525u + 1013904223u; return (u32)(((u64)state * n) >> 32); }
static const double root_x[2] = { -134.0, 134.0 }, root_turn[2] = { 0.0, 180.0 }, joint_x[3] = { JOINTS }, corner_x[3] = { CORNERS_X }, corner_y[3] = { CORNERS_Y };
int main(void)
{
    static const s32 views[2][2] = { { 300, 220 }, { 300, 150 } };
    u32 seen, view, i, k, n, wrong = 0u, furthest = 0u, triangles = 0u, under = 0u, clear = 0u;
    for (view = 0u; view < 2u; view++) for (seen = 1u; seen < 64u; seen++) {
        s32 at[NDS_RENDERER_MAGNIFY_ARROW_CORNERS][2]; u32 words[NDS_RENDERER_MAGNIFY_WORDS]; Corner y[80]; u32 count, corners;
        gGMCameraStruct.viewport_width = views[view][0]; gGMCameraStruct.viewport_height = views[view][1];
        corners = ndsFighterMagnifyArrowCorners(seen, at);
        const v16 z = (seen & 1u) ? NDS_RENDERER_MAGNIFY_SIDE_Z : NDS_RENDERER_MAGNIFY_SIDE_UNDER_Z;
        count = ndsRendererMagnifySideWords((const s32 (*)[2])at, corners, z, words);
        if (count > NDS_RENDERER_MAGNIFY_WORDS || engine(words, count, y) != corners) { wrong++; continue; }
        for (i = 0u, n = 0u; i < 6u; i++) for (k = 0u; ((seen >> i) & 1u) != 0u && k < 3u; k++, n++) {
            const double turn = root_turn[i / 3u] * 3.14159265358979323846 / 180.0, x = joint_x[i % 3u] + corner_x[k];
            const double wx = root_x[i / 3u] + x * cos(turn) - corner_y[k] * sin(turn), wy = x * sin(turn) + corner_y[k] * cos(turn);
            const double nx = wx / (views[view][0] / 2) * 4096.0, ny = wy / (views[view][1] / 2) * 4096.0;
            const double dx = fabs((double)(s16)(y[n].xy & 0xffffu) - nx), dy = fabs((double)(s16)(y[n].xy >> 16) - ny);
            furthest = (u32)ceil(dx * 100.0) > furthest ? (u32)ceil(dx * 100.0) : furthest; furthest = (u32)ceil(dy * 100.0) > furthest ? (u32)ceil(dy * 100.0) : furthest;
            wrong += y[n].z != (u16)z || y[n].type != GL_TRIANGLE || y[n].color != 31u || y[n].fmt != (POLY_ALPHA(16u) | POLY_CULL_NONE | POLY_ID(59u));
            triangles += k == 2u;
        }
        wrong += n != corners;
        /* Where a bubble covers a point of a triangle, the arrows are known to lie under one. */
        for (i = 0u; i < 400u; i++) {
            NDSRendererMagnifyFrame f[2]; u32 bubbles = 1u + rnd(2u), covered = 0u, over, b, u, v;
            for (b = 0u; b < bubbles; b++) {
                const s32 radius = (6 << 12) + (s32)rnd(30u << 12);
                f[b].x_q12 = (s32)rnd(256u << 12); f[b].y_q12 = (s32)rnd(192u << 12); f[b].rim_x_q12 = radius; f[b].rim_y_q12 = radius + (s32)rnd(2u << 12);
                for (n = 0u; n < corners; n += 3u) for (u = 0u; u <= 8u; u++) for (v = 0u; u + v <= 8u; v++) {
                    const double px = (at[n][0] * (double)u + at[n + 1u][0] * (double)v + at[n + 2u][0] * (double)(8u - u - v)) / 8.0 - f[b].x_q12;
                    const double py = (at[n][1] * (double)u + at[n + 1u][1] * (double)v + at[n + 2u][1] * (double)(8u - u - v)) / 8.0 - f[b].y_q12;
                    covered |= (px / f[b].rim_x_q12) * (px / f[b].rim_x_q12) + (py / f[b].rim_y_q12) * (py / f[b].rim_y_q12) <= 1.0;
                }
            }
            over = ndsRendererMagnifyOverSides(f, bubbles, (const s32 (*)[2])at, corners);
            wrong += covered != 0u && over == 0u; under += covered; clear += over == 0u;
        }
    }
    wrong += NDS_RENDERER_MAGNIFY_SIDE_UNDER_Z <= NDS_RENDERER_MAGNIFY_FRAME_Z || NDS_RENDERER_MAGNIFY_SIDE_UNDER_Z - NDS_RENDERER_MAGNIFY_FRAME_Z > 1;
    /* Else in front of a stage's foreground, which is painted down to the band's end. */
    wrong += NDS_RENDERER_MAGNIFY_SIDE_Z >= FRONT_BAND - 0x1000 || NDS_RENDERER_MAGNIFY_SIDE_Z < -0x1000;
    printf("%u %u %u %u %u\n", wrong, furthest, triangles, under, clear);
    return 0;
}
"""


def arrow_file():
    sys.path.insert(0, str(ROOT / 'scripts/menus'))
    from generate_battle_hud import read_o2r_payload
    return read_o2r_payload(SOURCE / 'BattleShip_o2r/reloc_interface/IFCommonPlayer')


def test_the_arrows_are_the_files_under_the_sources_matrices(tmp_path):
    data = arrow_file()
    rows = [struct.unpack_from('>iI9f', data, 0x188 + 44 * i) for i in range(5)]
    assert [row[0] for row in rows] == [0, 1, 1, 1, 18]
    assert all(row[3:8] == (0.0,) * 5 and row[8:] == (1.0,) * 3 for row in rows[:4]) and rows[0][2] == 0.0
    joints = [round(row[2]) for row in rows[1:4]]
    corners = [struct.unpack_from('>3h', data, 0x80 + 16 * i) for i in range(3)]
    assert all(abs(row[2] - x) < 1e-5 for row, x in zip(rows[1:4], joints)) and all(z == 0 for _, _, z in corners)
    text = PLACE.read_text(encoding='utf-8')
    assert re.search(r'along\[3\] = \{ (.*?) \}', text)[1] == ', '.join(f'{x}u' for x in joints)
    assert re.search(r'corner\[3\]\[2\] = \{ (.*?) \};', text)[1] == ', '.join(f'{{ {x}, {y} }}' for x, y, _ in corners)
    interface = (SOURCE / 'decomp/src/if/ifcommon.c').read_text(encoding='utf-8')
    interface = interface[interface.index('void ifCommonPlayerArrowsInitInterface('):]
    assert re.findall(r'translate\.vec\.f\.x = (-?[\d.]+)F', interface)[:2] == ['-134.0', '134.0']
    assert re.search(r'rotate\.vec\.f\.z = F_CST_DTOR32\((.*?)F\)', interface)[1] == '180.0'
    # Each joint's flags, nine ticks round: two is hidden, and one after the other they are not.
    table = [struct.unpack_from('>I', data, 0x270 + 4 * i)[0] for i in range(4)]
    shown = []
    for entry in table[1:]:
        at, ticks = (entry & 0xffff) * 4, []
        while struct.unpack_from('>I', data, at)[0] >> 25 == 15:        # nGCAnimEvent32SetFlags
            word = struct.unpack_from('>I', data, at)[0]
            assert (word >> 15) & 0x3ff in (0, 2)
            ticks += [((word >> 15) & 0x3ff) == 0] * (word & 0x7fff)
            at += 4
        shown.append(ticks)
    assert table[0] == 0 and [len(ticks) for ticks in shown] == [9, 9, 9]
    assert [ticks.index(True) for ticks in shown] == [0, 2, 5] and all(any(t[i] for t in shown) for i in range(9))
    engine = MAIN[MAIN.index('typedef struct { u32 xy;'):MAIN.index('static u32 corner(')] + MAIN[MAIN.index('/* The engine: packed'):MAIN.index('int main(void)')]
    band = re.search(r'#define NDS_FTR_LEAN_FRONT_DEPTH_BAND (\d+)', (ROOT / 'include/nds/renderer_fighter_lean.h').read_text(encoding='utf-8'))[1]
    main = ARROWS.replace('FRONT_BAND', band).replace('CORNERS_X', ', '.join(str(x) for x, _, _ in corners)).replace('CORNERS_Y', ', '.join(str(y) for _, y, _ in corners)).replace('JOINTS', ', '.join(map(str, joints)))
    wrong, furthest, triangles, under, clear = run(tmp_path, engine + main)
    assert under > 3000 and clear > 10000
    assert wrong == 0 and triangles == 2 * 6 * 32
    assert furthest <= 150      # hundredths of the engine's unit, of which 32 are a pixel across


# The camera's pass against the source's: gcCaptureCameraGObj's test of an object, the display's own flag, and a tree of
# which a hidden joint is left out.
PASS = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint32_t u32; typedef int32_t s32; typedef uint64_t u64; typedef uint8_t u8;
typedef struct DObj { struct DObj *child, *sib_next; u8 flags; } DObj;
typedef struct GObj { struct GObj *dl_link_next; void (*proc_display)(struct GObj *); u32 flags, camera_tag; void *obj; } GObj;
#define GOBJ_FLAG_HIDDEN (1 << 0)
#define DOBJ_FLAG_HIDDEN (1 << 1)
#define IFCOMMON_PLAYERARROWS_MASK_LEFT (1 << 0)
#define IFCOMMON_PLAYERARROWS_MASK_RIGHT (1 << 1)
static struct { u8 arrows_flags; } gIFCommonPlayerInterface;
static GObj *gGCCommonDLLinks[65];
static u32 noted, calls;
void ndsFighterMagnifyArrows(u32 seen) { noted = seen; calls++; }
static u32 drawn;
static void tree(GObj *g, u32 first) { const DObj *root = g->obj, *d; u32 i = 0u; if (root == NULL || (root->flags & DOBJ_FLAG_HIDDEN)) return;
    for (d = root->child; d != NULL; d = d->sib_next, i++) if (!(d->flags & DOBJ_FLAG_HIDDEN)) drawn |= 1u << (first + i); }
void ifCommonPlayerArrowsLeftProcDisplay(GObj *g) { if (gIFCommonPlayerInterface.arrows_flags & 1) tree(g, 0u); }
void ifCommonPlayerArrowsRightProcDisplay(GObj *g) { if (gIFCommonPlayerInterface.arrows_flags & 2) tree(g, 3u); }
static void other(GObj *g) { (void)g; }
"""
PASS_MAIN = r"""
int main(void)
{
    u32 t, wrong = 0u, some = 0u, both = 0u;
    srand(1223);
    for (t = 0u; t < 200000u; t++) {
        GObj g[4] = { { 0 } }, camera = { 0 }; DObj root[2] = { { 0 } }, joint[2][3] = { { { 0 } } }; u32 i, k, order = (u32)rand() % 2u;
        g[0].proc_display = other; g[0].camera_tag = ~0u;           /* the colour's, without a model */
        for (i = 0u; i < 2u; i++) {
            GObj *const at = &g[1u + (i ^ order)];
            at->proc_display = i ? ifCommonPlayerArrowsRightProcDisplay : ifCommonPlayerArrowsLeftProcDisplay;
            at->camera_tag = (rand() % 9) ? ~0u : 2u; at->flags = (rand() % 9) ? 0u : (u32)GOBJ_FLAG_HIDDEN;
            at->obj = &root[i]; root[i].flags = (rand() % 9) ? 0u : (u8)DOBJ_FLAG_HIDDEN; root[i].child = &joint[i][0];
            for (k = 0u; k < 3u; k++) { joint[i][k].sib_next = (k < 2u) ? &joint[i][k + 1u] : NULL; joint[i][k].flags = (u8)((rand() % 2) ? DOBJ_FLAG_HIDDEN : 0) | (u8)(rand() % 2); }
        }
        for (i = 0u; i < 2u; i++) g[i].dl_link_next = &g[i + 1u];
        gGCCommonDLLinks[8] = &g[0]; camera.camera_tag = (rand() % 9) ? ~0u : 1u;
        gIFCommonPlayerInterface.arrows_flags = (u8)(rand() % 4);
        drawn = noted = calls = 0u;
        if (gIFCommonPlayerInterface.arrows_flags != 0) for (GObj *at = gGCCommonDLLinks[8]; at != NULL; at = at->dl_link_next)
            if (!(at->flags & GOBJ_FLAG_HIDDEN) && at->proc_display != NULL && (camera.camera_tag & at->camera_tag)) at->proc_display(at);
        gmCameraPlayerArrowsProcDisplay(&camera);
        wrong += noted != drawn || calls != (drawn != 0u); some += drawn != 0u; both += (drawn & 7u) && (drawn & 56u);
    }
    printf("%u %u %u\n", wrong, some, both);
    return 0;
}
"""


def test_the_camera_notes_what_the_source_would_draw(tmp_path):
    text = CAMERA.read_text(encoding='utf-8')
    at = text.index('void gmCameraPlayerArrowsProcDisplay(')
    c, exe = tmp_path / 'pass.c', tmp_path / 'pass.exe'
    c.write_text(PASS + text[at:text.index('\n}\n', at) + 3] + PASS_MAIN, encoding='utf-8')
    subprocess.run(['gcc', '-O1', '-w', str(c), '-o', str(exe)], check=True)
    wrong, some, both = map(int, subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split())
    assert wrong == 0 and some > 50000 and both > 10000
