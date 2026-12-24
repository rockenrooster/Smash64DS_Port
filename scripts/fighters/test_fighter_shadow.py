"""The fighters' shadows lie where the source lays them (2026-12-23).

The source's own display function (ft/ftshadow.c) runs beside the port's strip
(src/port/reloc_backend_fighter_shadow.c) over the same floors: flat and bent ones, drawn
from left to right and from right to left, on platforms that have moved, with the fighter
in the middle, at an end, past it, on the ground and in the air. He walks a few steps on
each, for the port keeps the corners of the floor he was over last; now and then he is on
another floor then, or what carries them sets out or comes to rest. The source's vertices
are caught where it hands them to the N64's drawing."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / 'decomp/BattleShip-main/decomp/src/ft/ftshadow.c').read_text(encoding='utf-8')
PORT = (ROOT / 'src/port/reloc_backend_fighter_shadow.c').read_text(encoding='utf-8')
HEADER = (ROOT / 'include/nds/nds_renderer.h').read_text(encoding='utf-8')
QUADS = (ROOT / 'src/nds/nds_renderer_world_quads.c').read_text(encoding='utf-8')

STUB = r'''
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32, sb32_; typedef int32_t s32, sb32; typedef float f32;
typedef struct { f32 x, y, z; } Vec3f;
#define TRUE 1
#define FALSE 0
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define NDS_COLD
#define GMCOMMON_PLAYERS_MAX 4
#define GOBJ_PRIORITY_DEFAULT 0
enum { nMPKineticsGround, nMPKineticsAir };
enum { nMPYakumonoStatusNone, nMPYakumonoStatusOn };
typedef struct DObj { struct { struct { Vec3f f; } vec; } translate; struct { void *event32; } anim_joint; struct { s32 s; void *p; } user_data; } DObj;
typedef struct GObj { struct { void *p; } user_data; void *obj; void *dl_link_prev, *dl_link_next; } GObj;
#define DObjGetStruct(gobj) ((DObj *)(gobj)->obj)
typedef struct { f32 shadow_size; } FTAttributes;
typedef struct { s32 player, ga; u8 is_invisible, is_shadow_hide, team; FTAttributes *attr; struct { s32 floor_line_id; } coll_data; } FTStruct;
#define ftGetStruct(gobj) ((FTStruct *)(gobj)->user_data.p)
typedef struct { struct { s16 ob[3]; u16 flag; s16 tc[2]; signed char n[3]; u8 a; } n; } Vtx;
typedef struct { s32 player; Vtx vtx1[8], vtx2[8]; } FTShadow;
typedef struct { struct { GObj *fighter_gobj; } players[4]; s32 is_team_battle, is_not_teamshadows; } Battle;
static Battle battle, *gSCManagerBattleState = &battle;

/* Two floors of whole corners, on a platform. */
static s32 corners_[2], cx_[2][16], cy_[2][16]; static DObj platform; static s32 under;      /* the floor the ray finds, -1 none */
static s32 mpCollisionGetVertexCountLineID(s32 line) { return corners_[line]; }
static void mpCollisionGetVertexPositionID(s32 line, s32 i, Vec3f *p)
{
    p->x = p->y = p->z = 0.0F; if (i >= corners_[line]) return;
    p->x = (f32)cx_[line][i] + platform.translate.vec.f.x; p->y = (f32)cy_[line][i] + platform.translate.vec.f.y;
}
static void mpCollisionGetFloorEdgeL(s32 line, Vec3f *p) { mpCollisionGetVertexPositionID(line, cx_[line][0] < cx_[line][corners_[line] - 1] ? 0 : corners_[line] - 1, p); }
static void mpCollisionGetFloorEdgeR(s32 line, Vec3f *p) { mpCollisionGetVertexPositionID(line, cx_[line][0] < cx_[line][corners_[line] - 1] ? corners_[line] - 1 : 0, p); }
static sb32 mpCollisionCheckProjectFloor(Vec3f *at, s32 *line, f32 *distance, u32 *flags, Vec3f *angle)
{
    Vec3f l, r; (void)flags; (void)angle; *distance = -500.0F; if (under < 0) return FALSE; mpCollisionGetFloorEdgeL(under, &l); mpCollisionGetFloorEdgeR(under, &r);
    if (at->x < l.x || at->x > r.x) return FALSE;
    *line = under; return TRUE;
}
#define mpCollisionCheckLWallLineCollisionSame(a, b, c, d, e, f) (*(c) = (Vec3f){0}, FALSE)
#define mpCollisionCheckRWallLineCollisionSame(a, b, c, d, e, f) (*(c) = (Vec3f){0}, FALSE)
'''

N64 = r'''
typedef int Gfx; static Gfx dl_[64], *gSYTaskmanDLHeads[1] = { dl_ }; static s32 gSYTaskmanTaskID; static void *gEFManagerFiles[3]; static int llEFCommonEffects2ShadowTextureImage;
static struct { u8 r, g, b, a; } dFTCommonDataShadowColorTeams[3], dFTCommonDataShadowColorDefault;
static Vtx seen[8]; static s32 seen_count;
#define gSPDisplayList(...) ((void)0)
#define gDPLoadTextureBlock_4b(...) ((void)0)
#define gDPPipeSync(...) ((void)0)
#define gDPSetPrimColor(...) ((void)0)
#define gSP2Triangles(...) ((void)0)
#define gSPVertex(head, v, n, at) (memcpy(seen, (v), sizeof(Vtx) * (n)), seen_count = (n))
'''

PORT_STUB = r'''
typedef struct { int none; } MPVertexArray, MPVertexPosContainer, MPVertexLinks;
typedef struct { MPVertexLinks *vertex_links; MPVertexArray *vertex_id; MPVertexPosContainer *vertex_data; } MPGeometryData;
static MPGeometryData geometry, *gMPCollisionGeometry = &geometry;
static sb32 ndsStageCollisionLoopGeometryReady(void) { return TRUE; }
static sb32 ndsMPGetLineYakumonoDObj(s32 line, DObj **dobj) { *dobj = &platform; return line >= 0; }
static s32 asked;    /* the map was read */
static u32 ndsMPVertexLinkCount(MPVertexLinks *l, u32 line) { (void)l; asked++; return (u32)corners_[line]; }
static u32 ndsMPVertexLinkFirst(MPVertexLinks *l, u32 line) { (void)l; return 100u + line * 16u; }
static u32 ndsMPVertexID(MPVertexArray *ids, u32 at) { (void)ids; return at - 100u; }
static s32 ndsMPVertexX(MPVertexPosContainer *v, u32 id) { (void)v; return cx_[id >> 4][id & 15u]; }
static s32 ndsMPVertexY(MPVertexPosContainer *v, u32 id) { (void)v; return cy_[id >> 4][id & 15u]; }
static s32 ndsF32ToFixed(f32 value, u32 bits) { return (s32)(value * (f32)(1 << bits)); }
'''

MAIN = r'''
static s32 near_(f32 a, f32 b, f32 most) { return fabsf(a - b) <= most; }
static s32 upto(s32 n) { return rand() % n; }
int main(void)
{
    static FTAttributes attr; static FTStruct fp = { .attr = &attr }; static DObj root; static GObj fighter = { { &fp }, &root }; static FTShadow fs; static GObj shadow = { { &fs } };
    s32 test, step, drawn = 0, bent = 0, cut = 0, none = 0, kept = 0, sloped = 0; battle.players[0].fighter_gobj = &fighter; srand(64);
    for (test = 0; test < 20000; test++)
    {
        s32 i, k, inner; NDSRendererShadow strip; sb32 is; f32 l, r, best;
        s32 line = 0;
        for (line = 0; line < 2; line++)
        {
            s32 *const cx = cx_[line], *const cy = cy_[line]; s32 corners;
            corners = corners_[line] = 2 + upto(6); cx[0] = -3000 + upto(4000); cy[0] = upto(2000) - 1000;
            for (i = 1; i < corners; i++) { cx[i] = cx[i - 1] + 40 + upto(900); cy[i] = upto(3) ? cy[i - 1] : cy[i - 1] + upto(500) - 250; }
            if (upto(2)) for (i = 0; i < corners / 2; i++) { k = cx[i]; cx[i] = cx[corners - 1 - i]; cx[corners - 1 - i] = k; k = cy[i]; cy[i] = cy[corners - 1 - i]; cy[corners - 1 - i] = k; }
        }
        line = 0;
        platform = (DObj){0}; if (upto(3) == 0) { platform.user_data.s = nMPYakumonoStatusOn; platform.translate.vec.f = (Vec3f){ (f32)(upto(4000) - 2000) / 2.0F, (f32)(upto(4000) - 2000) / 2.0F, 0.0F }; }
        attr.shadow_size = (f32)(120 + upto(300)); fp.ga = upto(2);
        sNdsShadowFloors[0].attr = NULL;            /* another stage: ftShadowMakeShadow */
      for (step = 0; step < 5; step++)
      {
        const f32 was = root.translate.vec.f.x; inner = 0; asked = 0;
        if (step && upto(10) == 0) line ^= 1;
        under = upto(8) ? line : -1;
        if (step && upto(8) == 0) platform = (DObj){0};
        else if (step && upto(12) == 0) { platform.user_data.s = nMPYakumonoStatusOn; platform.translate.vec.f = (Vec3f){ (f32)(upto(400) - 200) / 2.0F, (f32)(upto(400) - 200) / 2.0F, 0.0F }; }
        mpCollisionGetFloorEdgeL(line, &root.translate.vec.f); l = root.translate.vec.f.x; mpCollisionGetFloorEdgeR(line, &root.translate.vec.f); r = root.translate.vec.f.x;
        root.translate.vec.f.x = l + (r - l) * (f32)upto(1000) / 999.0F; if (step && upto(6)) { root.translate.vec.f.x = was + (f32)(upto(161) - 80) / 2.0F; if (root.translate.vec.f.x < l) root.translate.vec.f.x = l; if (root.translate.vec.f.x > r) root.translate.vec.f.x = r; }
        if (fp.ga != nMPKineticsGround && upto(5) == 0) root.translate.vec.f.x = l - 50.0F;
        fp.coll_data.floor_line_id = (fp.ga == nMPKineticsGround) ? line : (root.translate.vec.f.x < l || under < 0 ? -1 : line);
        if (fp.ga != nMPKineticsGround && upto(4) == 0)
        {
            /* Carried here, and his collision data name a floor he is over no more. */
            const s32 old = upto(2); Vec3f a, b; mpCollisionGetFloorEdgeL(old, &a); mpCollisionGetFloorEdgeR(old, &b);
            if (root.translate.vec.f.x < a.x || root.translate.vec.f.x > b.x) fp.coll_data.floor_line_id = old;
        }
        fp.is_shadow_hide = upto(20) == 0;
        for (i = 0; i < corners_[line]; i++) { Vec3f p; mpCollisionGetVertexPositionID(line, i, &p); if (p.x > root.translate.vec.f.x - attr.shadow_size && p.x < root.translate.vec.f.x + attr.shadow_size && p.x > l && p.x < r) inner++; }
        if (inner > 2) continue;                    /* the source loses its way there */
        seen_count = 0; ftShadowProcDisplay(&shadow); is = ndsFighterShadowStrip(&fp, &root, &strip);
        if (seen_count == 0) { none++; if (is) { printf("test %d: a shadow the source has not\n", test); return 1; } continue; }
        if (!is) { printf("test %d: no shadow\n", test); return 1; }
        if (asked == 0) { kept++; if (strip.y[0] != strip.y[1]) sloped++; }
        drawn++; if (inner) bent++; if (strip.t[0] != 0 || strip.t[strip.points - 1] != 496) cut++;
        for (i = 0; i < seen_count; i++)
        {
            if (seen[i].n.ob[2] != 200) continue;
            for (best = 1e9F, k = 0; k < strip.points; k++)
            {
                const f32 far_ = fabsf((f32)strip.x[k] / 2.0F - seen[i].n.ob[0]) + fabsf((f32)strip.y[k] / 2.0F - seen[i].n.ob[1]);
                /* s10.5 at half scale against sixteenths of a texel */
                if (far_ < best && near_((f32)strip.t[k], (f32)seen[i].n.tc[1] / 4.0F, 3.0F)) best = far_;
            }
            if (best > 3.0F) { printf("test %d: the source's corner %d,%d (%d) is nowhere: %f\n", test, seen[i].n.ob[0], seen[i].n.ob[1], seen[i].n.tc[1], best); return 1; }
        }
        for (k = 1; k < strip.points; k++) if (strip.x[k] < strip.x[k - 1] || strip.t[k] < strip.t[k - 1]) { printf("test %d: not from left to right\n", test); return 1; }
        if (strip.points > seen_count / 2 + 1) { printf("test %d: %d points, the source %d\n", test, strip.points, seen_count / 2); return 1; }
      }
    }
    printf("%d drawn, %d of them bent, %d cut off, %d with none; %d without the map, %d of those on a slope\n", drawn, bent, cut, none, kept, sloped);
    if (!(drawn > 25000 && bent > 5000 && cut > 5000 && none > 2500 && kept > 30000 && sloped > 5000)) return 1;
    {
        /* Nothing below him, which his collision data say too; then he is carried over a floor, and they say it still. */
        NDSRendererShadow strip; s32 i; Vec3f l, r;
        platform = (DObj){0}; sNdsShadowFloors[0].attr = NULL; fp.is_shadow_hide = 0; fp.ga = nMPKineticsAir; fp.coll_data.floor_line_id = -1; under = -1;
        mpCollisionGetFloorEdgeL(0, &l); mpCollisionGetFloorEdgeR(0, &r); root.translate.vec.f.x = (l.x + r.x) / 2.0F;
        if (ndsFighterShadowStrip(&fp, &root, &strip)) { printf("a shadow on nothing\n"); return 1; }
        under = 0; for (i = 0; i < 4 && !ndsFighterShadowStrip(&fp, &root, &strip); i++) { }
        if (i > 3) { printf("carried over a floor, no shadow\n"); return 1; }
    }
    return 0;
}
'''


class FighterShadowTests(unittest.TestCase):
    def test_against_the_source(self):
        source = SOURCE[SOURCE.index('// 0x8013AE10'):SOURCE.index('// 0x8013BB88')]
        source = 'static ' + source.replace('void ftShadowProcDisplay', 'static void ftShadowProcDisplay')[len('// 0x8013AE10\n'):]
        names = 'static Gfx dFTShadowNoPrevLinkDL[1], dFTShadowNoNextLinkDL[1];\n'
        strip = re.search(r'#define NDS_RENDERER_SHADOW_POINTS.*?\} NDSRendererShadow;', HEADER, re.S)[0]
        port = PORT[PORT.index('/* Half units:'):PORT.index('_Static_assert(GMCOMMON_PLAYERS_MAX')]
        with tempfile.TemporaryDirectory() as folder:
            path, exe = Path(folder) / 'shadow.c', Path(folder) / 'shadow.exe'
            path.write_text(STUB + N64 + names + source + PORT_STUB + strip + '\n' + port + MAIN, encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-O1', '-w', str(path), '-o', str(exe), '-lm'], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:3000])
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_one_object_draws_them_all_in_the_sources_place(self):
        make = PORT[PORT.index('GObj *ftShadowMakeShadow('):]
        self.assertIn('gcAddGObjDisplay(shadow_gobj, ndsFighterShadowProcDisplay, 7,', make)
        self.assertIn('gcAddGObjDisplay(shadow_gobj, ftShadowProcDisplay, 7,', SOURCE)
        self.assertIn('shadow_gobj->proc_display != ndsFighterShadowProcDisplay', make)     # link 13 holds others
        self.assertLess(make.index('sNdsShadowPlayers = 0u;'), make.index('sNdsShadowPlayers |= 1u <<'))
        self.assertIn('sNdsShadowFloors[ftGetStruct(fighter_gobj)->player].attr = NULL;', make)

    def test_no_packed_word_ends_with_a_command_without_parameters(self):
        """The geometry FIFO asks for it (GBATEK), an emulator takes either."""
        draw = QUADS[QUADS.index('ndsRendererSubmitShadows(const'):]
        draw = draw[:draw.index('#undef NDS_SHADOW_PUT')]
        packs = re.findall(r'FIFO_COMMAND_PACK\((.*?)\)\);', draw, re.S)
        self.assertEqual(len(packs), 4)
        for pack in packs:
            self.assertNotIn('NDS_GX_CMD_END', pack)
        self.assertRegex(draw, r'NDS_SHADOW_PUT\(NDS_GX_CMD_END\);\s*NDS_SHADOW_PUT\(0u\);')
        self.assertIn('#define NDS_SHADOW_WORDS(points) (6u + (7u * (points)))', QUADS)


    def test_the_image_is_not_uploaded_from_the_stack(self):
        """libnds copies texels by DMA, which does not see the ARM9's own memory."""
        make = QUADS[QUADS.index('ndsRendererHardwarePrepareShadowTexture(const'):]
        make = make[:make.index('glColorTableEXT(')]
        self.assertIn('texels = (u8 *)(void *)sNdsRendererHardwareTextureScratch;', make)
        self.assertNotRegex(make, r'u8 texels\[')
        wraps = (ROOT / 'src/nds/nds_platform_gl_wraps.c').read_text(encoding='utf-8')
        upload = wraps[wraps.index('int __wrap_glTexImage2D('):]
        upload = upload[:upload.index('int __wrap_glDeleteTextures(')]
        self.assertIn('ndsPlatformGlBesidesDma(texture)', upload)
        self.assertIn('((later | by_hand) != FALSE) ? NULL : texture', upload)


if __name__ == '__main__':
    unittest.main()
