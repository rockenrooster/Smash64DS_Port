"""The lower screen's meters are drawn in parts (src/nds/nds_battle_hud.c): after any change its sprites and palettes are
those of drawing all of it again. The whole file runs here on a simulated sprite engine, fed by the source's own meters
through battleship_ifcommon.c's getters and keys."""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from test_menu_repair import function                           # noqa: E402

HEADERS = ('nds/arm9/sprite.h', 'nds/arm9/video.h', 'nds/arm9/cache.h', 'nds/dma.h', 'ft/fighter.h', 'sc/scene.h',
           'nds/nds_startup.h', 'nds/nds_renderer.h', 'nds/nds_reloc_assets.h', 'nds/nds_p4.h', 'PR/ultratypes.h')

STUBS = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
typedef uint8_t u8; typedef int8_t s8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32; typedef int32_t s32;
typedef float f32; typedef int sb32; typedef volatile u32 vu32;
#define FALSE 0
#define TRUE 1
#define BIT(n) (1 << (n))
#define RGB15(r, g, b) ((r) | ((g) << 5) | ((b) << 10))
#define NDS_1P_GAME 1
#define NDS_DIAG(x) do { x; } while (0)
#define S8_MAX 127
/* The sub engine. */
typedef union { u16 attribute[4]; u32 word[2]; } SpriteEntry;
typedef struct { SpriteEntry *oamMemory; } OamState;
typedef int SpriteSize;
enum { SpriteSize_8x8 = 1, SpriteSize_16x16 = 2, SpriteSize_32x32 = 3, SpriteSize_64x32 = 4 };
#define SpriteColorFormat_16Color 0
#define SpriteMapping_1D_32 0
#define VRAM_I_SUB_SPRITE 0
static SpriteEntry shadow[128], hardware[128];
static u16 palettes[256];
OamState oamSub = { shadow };
#define OAM_SUB ((u16 *)hardware)
#define SPRITE_PALETTE_SUB palettes
#define vramSetBankI(x) (void)(x)
#define DC_FlushRange(a, n) (void)(a)
static void dmaCopy(const void *from, void *to, u32 n) { memcpy(to, from, n); }
static void oamInit(OamState *o, int m, bool e) { (void)o; (void)m; (void)e; }
static u16 *oamAllocateGfx(OamState *o, SpriteSize s, int f) { (void)o; (void)s; (void)f; return NULL; }
static void oamUpdate(OamState *o) { memcpy(hardware, o->oamMemory, sizeof(hardware)); }
static void oamClear(OamState *o, int start, int count)
{ int i; for (i = start; i < start + count; i++) { o->oamMemory[i].attribute[0] = 0x200; o->oamMemory[i].attribute[1] = o->oamMemory[i].attribute[2] = 0; } }
static void oamRotateScale(OamState *o, int id, int angle, int sx, int sy)
{ (void)angle; o->oamMemory[id * 4].attribute[3] = (u16)sx; o->oamMemory[id * 4 + 1].attribute[3] = 0; o->oamMemory[id * 4 + 2].attribute[3] = 0; o->oamMemory[id * 4 + 3].attribute[3] = (u16)sy; }
static void oamSet(OamState *o, int id, int x, int y, int priority, int palette, SpriteSize size, int format, const void *gfx, int affine, bool twice, bool hide, bool h, bool v, bool mosaic)
{ SpriteEntry *e = &o->oamMemory[id]; (void)format; (void)hide; (void)h; (void)v; (void)mosaic;
  e->attribute[0] = (u16)((y & 255) | (affine >= 0 ? 0x100 : 0) | (twice ? 0x200 : 0) | (size << 14)); e->attribute[1] = (u16)((x & 511) | ((affine >= 0 ? affine : 0) << 9)); e->attribute[2] = (u16)(((uintptr_t)gfx & 1023) | (priority << 10) | (palette << 12)); }
/* The scene, the added fighters, the diagnostics. */
enum { nFTKindMario, nFTKindFox, nFTKindDonkey, nFTKindSamus, nFTKindLuigi, nFTKindLink, nFTKindYoshi, nFTKindCaptain, nFTKindKirby, nFTKindPikachu, nFTKindPurin, nFTKindNess, nFTKindMMario, nFTKindNull = 28 };
enum { nFTPlayerKindMan, nFTPlayerKindCom, nFTPlayerKindNot };
#define GMCOMMON_PLAYERS_MAX 4
typedef struct { u8 pkind, fkind, costume, is_spgame_enemy; s8 stock_count; } PlayerData;
typedef struct { PlayerData players[4]; } BattleState;
static BattleState battle; BattleState *gSCManagerBattleState = &battle;
#define NDS_P4_CONTENT_LIMIT 24
typedef struct { const u32 *stock_palette_count; const u16 (*stock_palettes)[16]; const u8 *stock_gfx; } NDSP4Fighter;
static u32 contents[4]; static const u32 three = 3u; static u16 added_palettes[3][16]; static NDSP4Fighter added = { &three, (const u16 (*)[16])added_palettes };
static u32 ndsP4PlayerContent(u32 player) { return contents[player]; }
static const NDSP4Fighter *ndsP4Fighter(u32 content) { return (content != 0u) ? &added : NULL; }
enum { NDS_NATIVE_FAILURE_SPRITE, NDS_NATIVE_FAILURE_REJECTED_PROGRAM, NDS_NATIVE_FAILURE_BAD_ASSET };
static u32 failures;
#define ndsRendererRecordNativeFailure(...) (failures++)
#define ndsFsLock() (void)0
#define ndsFsUnlock() (void)0
#define X4(name) volatile u32 gNdsIFCommonHUDP0##name, gNdsIFCommonHUDP1##name, gNdsIFCommonHUDP2##name, gNdsIFCommonHUDP3##name;
X4(DamageCurrent) X4(LowerStock) X4(FighterKind) X4(Costume)
volatile u32 gNdsIFCommonHUDRecordCount, gNdsIFCommonHUDActivePlayerMask, gNdsIFCommonHUDShowDamageMask, gNdsIFCommonHUDDamageFlashMask, gNdsIFCommonHUDSingleStockMask;
volatile u32 gNdsIFCommonHUDTimeRemain, gNdsIFCommonHUDTimerLimit, gNdsIFCommonHUDTimerVisible, gNdsIFCommonHUDTeamStockCount, gNdsIFCommonHUDBonusTimerVisible, gNdsIFCommonHUDBonusTimerMask, gNdsFrameCounter;
volatile u8 gNdsIFCommonHUDTeamStockLook[30], gNdsIFCommonHUDBonusTimerDigits[6];
"""

# The source's meters (if/iftypes.h, PR/sp.h), of which battleship_ifcommon.c's getters read these.
METERS = r"""
typedef struct { f32 x, y; } Vec2f;
typedef struct { Vec2f pos, vel; u8 image_id, is_lock_movement; } IFDCharacter;
typedef struct { s16 width, width_img, s, t; void *buf; s16 actualHeight, LUToffset; } Bitmap;
typedef struct { s16 x, y, width, height; u16 attr; u8 red, green, blue, alpha; s16 nbitmaps; u8 bmfmt, bmsiz; Bitmap *bitmap; } Sprite;
typedef struct { Sprite sprite; Vec2f pos; } SObj;
typedef struct { SObj *obj; } GObj;
#define SObjGetStruct(gobj) ((gobj)->obj)
#define SP_HIDDEN 4
#define G_IM_FMT_I 4
#define G_IM_SIZ_4b 0
typedef struct { s32 damage, pos_adjust_wait, flash_reset_wait; f32 scale; IFDCharacter chars[4]; GObj *interface_gobj; u8 color_id, is_update_anim, char_display_count, break_anim_frame, dead_stopupdate_wait, is_show_interface; } IFPlayerDamage;
static IFPlayerDamage sIFCommonPlayerDamageInterface[4];
static u8 dIFCommonPlayerDamageDigitColorsR[5] = { 255, 100, 255, 90, 255 }, dIFCommonPlayerDamageDigitColorsG[5] = { 40, 120, 200, 220, 255 }, dIFCommonPlayerDamageDigitColorsB[5] = { 30, 255, 20, 60, 255 };
static struct { s32 *player_pos_x; } gIFCommonPlayerInterface;
static s32 dIFCommonPlayerDamagePositionOffsetsX[4] = { 55, 125, 195, 265 };
"""

MAIN = r"""
static u32 rnd(u32 n) { static u32 state = 20261223u; state = state * 1664525u + 1013904223u; return (u32)(((uint64_t)state * n) >> 32); }
static GObj meters[4]; static SObj emblems[4]; static Bitmap bitmap[2]; static u8 pixels[2][2048];
static s32 other_x[4] = { 125, 20, 195, 90 };
static void publish(void)
{
    u32 p; volatile u32 *const stock[4] = { &gNdsIFCommonHUDP0LowerStock, &gNdsIFCommonHUDP1LowerStock, &gNdsIFCommonHUDP2LowerStock, &gNdsIFCommonHUDP3LowerStock };
    volatile u32 *const kind[4] = { &gNdsIFCommonHUDP0FighterKind, &gNdsIFCommonHUDP1FighterKind, &gNdsIFCommonHUDP2FighterKind, &gNdsIFCommonHUDP3FighterKind };
    volatile u32 *const costume[4] = { &gNdsIFCommonHUDP0Costume, &gNdsIFCommonHUDP1Costume, &gNdsIFCommonHUDP2Costume, &gNdsIFCommonHUDP3Costume };
    volatile u32 *const damage[4] = { &gNdsIFCommonHUDP0DamageCurrent, &gNdsIFCommonHUDP1DamageCurrent, &gNdsIFCommonHUDP2DamageCurrent, &gNdsIFCommonHUDP3DamageCurrent };
    gNdsIFCommonHUDRecordCount++; gNdsIFCommonHUDActivePlayerMask = gNdsIFCommonHUDShowDamageMask = gNdsIFCommonHUDDamageFlashMask = 0u;
    for (p = 0u; p < 4u; p++) {
        if (battle.players[p].pkind != nFTPlayerKindNot) gNdsIFCommonHUDActivePlayerMask |= 1u << p;
        if (sIFCommonPlayerDamageInterface[p].is_show_interface) gNdsIFCommonHUDShowDamageMask |= 1u << p;
        if (sIFCommonPlayerDamageInterface[p].color_id == 4) gNdsIFCommonHUDDamageFlashMask |= 1u << p;
        *stock[p] = (battle.players[p].stock_count < 0) ? S8_MAX : (u32)battle.players[p].stock_count + 1u; *kind[p] = battle.players[p].fkind; *costume[p] = battle.players[p].costume; *damage[p] = (u32)sIFCommonPlayerDamageInterface[p].damage;
    }
}
static void digits(u32 p, s32 damage)
{
    IFPlayerDamage *const m = &sIFCommonPlayerDamageInterface[p]; u32 i, n = 0u; char text[8]; snprintf(text, sizeof(text), "%d", (int)damage);
    for (i = 0u; text[i] != 0; i++) m->chars[n++].image_id = (u8)(text[i] - '0');
    m->chars[n++].image_id = 10; m->damage = damage; m->char_display_count = (u8)n;
    for (i = 0u; i < n; i++) { m->chars[i].pos.x = (f32)(55 + 70 * (s32)p + 14 * (s32)i - 7 * (s32)n); m->chars[i].pos.y = 210.0F; }
}
static void start(void)
{
    u32 p, i, kinds[] = { nFTKindMario, nFTKindFox, nFTKindDonkey, nFTKindSamus, nFTKindLuigi, nFTKindLink, nFTKindYoshi, nFTKindCaptain, nFTKindKirby, nFTKindPikachu, nFTKindPurin, nFTKindNess, nFTKindMMario, nFTKindNull };
    memset(sIFCommonPlayerDamageInterface, 0, sizeof(sIFCommonPlayerDamageInterface)); gIFCommonPlayerInterface.player_pos_x = rnd(4u) ? NULL : other_x;
    for (p = 0u; p < 4u; p++) {
        IFPlayerDamage *const m = &sIFCommonPlayerDamageInterface[p]; SObj *const s = &emblems[p];
        battle.players[p] = (PlayerData){ (p < 2u || rnd(3u)) ? nFTPlayerKindCom : nFTPlayerKindNot, (u8)kinds[rnd(14u)], (u8)rnd(6u), (u8)(p != 0u && rnd(2u)), (s8)rnd(9u) }; contents[p] = rnd(2u) ? 1u + rnd(20u) : 0u;
        digits(p, 0); m->scale = 1.0F; m->color_id = (u8)p; m->is_show_interface = 1; meters[p].obj = s; m->interface_gobj = rnd(12u) ? &meters[p] : NULL;
        memset(s, 0, sizeof(*s)); s->sprite.width = 30; s->sprite.height = 27; s->sprite.nbitmaps = 1; s->sprite.bmfmt = rnd(12u) ? G_IM_FMT_I : 0; s->sprite.bmsiz = G_IM_SIZ_4b; s->sprite.bitmap = &bitmap[rnd(2u)];
        s->sprite.red = (u8)rnd(256u); s->sprite.green = (u8)rnd(256u); s->sprite.blue = (u8)rnd(256u); s->pos.x = (f32)(40 + 70 * p); s->pos.y = 190.0F;
    }
    for (i = 0u; i < 2u; i++) bitmap[i] = (Bitmap){ 32, 32, 0, 0, pixels[i], 27, 0 };
    gNdsIFCommonHUDTimerVisible = rnd(4u) != 0u; gNdsIFCommonHUDTimerLimit = 7200u; gNdsIFCommonHUDTimeRemain = 7200u - rnd(600u); memset(hardware, 0, sizeof(hardware));
}
/* A picture of a battle: hits that shake a meter for some pictures, seconds, stocks lost, players gone. */
static u32 shaking[4], team, bonus;
static void step(void)
{
    u32 p, i;
    gNdsFrameCounter++; if (gNdsIFCommonHUDTimeRemain != 0u) gNdsIFCommonHUDTimeRemain -= rnd(4u) ? 1u : 0u;
    for (p = 0u; p < 4u; p++) {
        IFPlayerDamage *const m = &sIFCommonPlayerDamageInterface[p];
        if (rnd(90u) == 0u) { digits(p, (m->damage + (s32)rnd(40u)) % 1000); shaking[p] = 14u; m->color_id = 4; m->is_update_anim ^= 1; }
        if (shaking[p] != 0u) { shaking[p]--; m->scale = 1.0F + (f32)shaking[p] * (rnd(9u) ? 0.0913F : 0.31F); for (i = 0u; i < m->char_display_count; i++) { m->chars[i].pos.x += (f32)rnd(1000u) * 0.0037F - 1.8F; m->chars[i].pos.y += (f32)rnd(1000u) * 0.0041F - 2.0F; } if (shaking[p] == 9u) m->color_id = (u8)p; if (shaking[p] == 0u) digits(p, m->damage); }
        if (rnd(700u) == 0u) { battle.players[p].stock_count--; if (battle.players[p].stock_count < 0) { battle.players[p].stock_count = -1; m->dead_stopupdate_wait = 20; } digits(p, 0); }
        if (m->dead_stopupdate_wait != 0) m->dead_stopupdate_wait--;
        if (rnd(900u) == 0u) m->is_show_interface ^= 1;
        if (rnd(1500u) == 0u) emblems[p].sprite.attr ^= SP_HIDDEN;
        if (rnd(1500u) == 0u) emblems[p].pos.x += 1.0F;
        if (rnd(1500u) == 0u) emblems[p].pos.y -= 1.0F;
        if (rnd(1500u) == 0u) emblems[p].sprite.red ^= 64;
        if (rnd(1500u) == 0u) emblems[p].sprite.bitmap = &bitmap[rnd(2u)];
        if (rnd(4000u) == 0u && p != 0u) battle.players[p].pkind = nFTPlayerKindNot;
        if (rnd(4000u) == 0u) battle.players[p].costume = (u8)rnd(6u);
        if (rnd(4000u) == 0u) m->chars[rnd(4u)].image_id = (u8)(NDS_BATTLE_HUD_DAMAGE_GLYPHS + rnd(3u));
        if (rnd(4000u) == 0u) m->scale = (f32)rnd(3u) * -0.5F;
    }
    if (rnd(600u) == 0u) gIFCommonPlayerInterface.player_pos_x = gIFCommonPlayerInterface.player_pos_x ? NULL : other_x;
    if (rnd(400u) == 0u) { team = team ? 0u : 1u + rnd(30u); for (i = 0u; i < 30u; i++) gNdsIFCommonHUDTeamStockLook[i] = (u8)(rnd(3u) ? rnd(6u) : 0xfeu); }
    if (rnd(400u) == 0u) bonus = bonus ? 0u : 0xffu;
    for (i = 0u; i < 6u && bonus != 0u; i++) gNdsIFCommonHUDBonusTimerDigits[i] = (u8)((gNdsFrameCounter / (1u << (2u * (5u - i)))) % 10u);
}
typedef struct { SpriteEntry sprites[128]; u16 palettes[256]; } Look;
static u32 now_scores;
static void look(Look *to, u32 whole)
{
    u32 i;
    gNdsIFCommonHUDTeamStockCount = team; gNdsIFCommonHUDBonusTimerVisible = bonus != 0u; gNdsIFCommonHUDBonusTimerMask = bonus;
    for (i = 0u; i < now_scores; i++) ndsBattleHudSubmitScoreParticle(i & 1u, 55.0F + (f32)i, 100.0F + (f32)(gNdsFrameCounter % 90u), 128.0F);
    if (whole != 0u) FORCE;
    ndsBattleHudRender(); memcpy(to->sprites, hardware, sizeof(hardware)); memset(to->palettes, 0, sizeof(to->palettes));
    /* A palette that no sprite shows is nobody's. */
    for (i = 0u; i < 128u; i++) if ((hardware[i].attribute[0] & 0x300) != 0x200) { const u32 at = (hardware[i].attribute[2] >> 12) * 16u; memcpy(&to->palettes[at], &palettes[at], 32u); }
}
int main(int argc, char **argv)
{
    /* argv[1]: 1 draws everything at every look. The looks go to stdout, one after the other. */
    const u32 whole = (u32)atoi(argv[1]), rounds = (u32)atoi(argv[2]); u32 r, i; static u16 cells[64][16]; static Look seen; (void)argc;
#ifdef _WIN32
    { extern int _setmode(int, int); _setmode(1, 0x8000); }
#endif
    for (i = 0u; i < sizeof(pixels); i++) ((u8 *)pixels)[i] = (u8)rnd(256u); for (i = 0u; i < 48u; i++) ((u16 *)added_palettes)[i] = (u16)rnd(32768u);
    for (r = 0u; r < rounds; r++) {
        u32 t; u16 **const all[] = { sNdsBattleHudDamageGfx, sNdsBattleHudTimerGfx, sNdsBattleHudTimerMarkGfx, sNdsBattleHudStockDigitGfx, sNdsBattleHudStockGfx, sNdsBattleHudScoreGfx, sNdsBattleHudTeamLaneGfx, sNdsBattleHudP4StockGfx };
        const u32 many[] = { NDS_BATTLE_HUD_DAMAGE_GLYPHS, NDS_BATTLE_HUD_TIMER_GLYPHS, NDS_BATTLE_HUD_TIMER_MARKS, NDS_BATTLE_HUD_STOCK_DIGIT_GLYPHS, NDS_BATTLE_HUD_STOCK_OWNERS, NDS_BATTLE_HUD_SCORE_FRAMES, NDS_BATTLE_HUD_TEAM_LANES, NDS_P4_CONTENT_LIMIT };
        u32 c = 0u, k; static u16 emblem[4][512];
        for (k = 0u; k < 8u; k++) for (i = 0u; i < many[k]; i++) all[k][i] = (u16 *)((uintptr_t)cells + 2u * c++);
        for (i = 0u; i < 4u; i++) sNdsBattleHudEmblemGfx[i] = emblem[i]; sNdsBattleHudZakoStockGfx = (u16 *)((uintptr_t)cells + 2u * c++);
        team = bonus = 0u; memset(shaking, 0, sizeof(shaking)); start(); ndsBattleHudClear(); sNdsBattleHudPrepared = TRUE; memset(palettes, 0, sizeof(palettes)); memset(shadow, 0, sizeof(shadow));
        for (t = 0u; t < 1500u; t++) {
            step(); now_scores = (rnd(200u) == 0u || (now_scores != 0u && rnd(40u))) ? 1u + (gNdsFrameCounter & 7u) : 0u; publish();
            if ((t & 1u) == 0u) { look(&seen, whole); fwrite(&seen, sizeof(seen), 1u, stdout); }
        }
    }
    fprintf(stderr, "%u %u %u\n", (u32)gNdsBattleHudRenderCount, (u32)gNdsBattleHudChangeCount, failures);
    return 0;
}
"""


def build(folder, hud, imported, force):
    """The file at `hud` on the simulated engine; `force` makes a look draw everything."""
    include = folder / 'include'
    for h in HEADERS:
        (include / h).parent.mkdir(parents=True, exist_ok=True)
        (include / h).write_text('', encoding='utf-8')
    (include / 'nds').mkdir(exist_ok=True)
    (include / 'nds/nds_battle_hud.h').write_text((ROOT / 'include/nds/nds_battle_hud.h').read_text(encoding='utf-8'), encoding='utf-8')
    names = ['ndsIFCommonGetBattleHudDamageState', 'ndsIFCommonGetBattleHudPlayerX', 'ndsIFCommonGetBattleHudEmblem',
             'ndsIFCommonHudKeyWord', 'ndsIFCommonHudKeyFloat', 'ndsIFCommonBattleHudMeterKeys']
    code = STUBS + '#line 1 "nds_battle_hud.c"\n' + hud + METERS + '\n'.join(function(imported, n) for n in names) + MAIN.replace('FORCE', force)
    source, exe = folder / 'hud.c', folder / 'hud.exe'
    source.write_text(code, encoding='utf-8')
    done = subprocess.run(['gcc', '-O1', '-w', '-I', str(include), '-I', str(ROOT / 'src/nds'), str(source), '-o', str(exe)], capture_output=True, text=True)
    assert done.returncode == 0, done.stderr[-3000:]
    return exe


def looks(exe, whole, rounds):
    p = subprocess.run([str(exe), str(whole), str(rounds)], capture_output=True, check=True)
    return p.stdout, [int(x) for x in p.stderr.split()]


def test_a_changed_part_leaves_what_a_whole_redraw_would(tmp_path):
    hud = (ROOT / 'src/nds/nds_battle_hud.c').read_text(encoding='utf-8')
    imported = (ROOT / 'src/import/battleship_ifcommon.c').read_text(encoding='utf-8')
    exe = build(tmp_path, hud, imported, 'sNdsBattleHudDrawn = FALSE')
    parts, (renders, changes, _) = looks(exe, 0, 40)
    whole, (renders_whole, _, _) = looks(exe, 1, 40)
    assert renders == renders_whole == 40 * 750 and renders // 3 < changes < renders
    size = 128 * 8 + 256 * 2
    assert len(parts) == len(whole) == 40 * 750 * size
    wrong = [i for i in range(0, len(parts), size) if parts[i:i + size] != whole[i:i + size]]
    assert not wrong, f'{len(wrong)} of {len(parts) // size} looks differ, the first at {wrong[0] // size}'
