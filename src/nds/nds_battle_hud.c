/* The battle HUD on the sub screen's sprites: each player's damage meter,
 * stock icons and emblem, the timers and the score particles, drawn from
 * the HUD atlas scripts/menus/generate_battle_hud.py bakes
 * (generated/battle_hud.generated.inc). The sixteen sub OBJ palettes are
 * budgeted per player, never per fighter kind. nds_platform.c's present
 * calls ndsBattleHudRender and ndsBattleHudClear. */

#include <nds/arm9/sprite.h>
#include <nds/arm9/video.h>
#include <nds/arm9/cache.h>
#include <nds/dma.h>
#include <string.h>
#include <stdio.h>

#include <ft/fighter.h>
#include <sc/scene.h>
#include <nds/nds_battle_hud.h>
#include <nds/nds_startup.h>
#include <nds/nds_renderer.h>
#include <nds/nds_reloc_assets.h>
#include <nds/nds_p4.h>

#include "generated/battle_hud.generated.inc"

#define NDS_BATTLE_HUD_PLAYERS 4u
#define NDS_BATTLE_HUD_DAMAGE_PALETTE_BASE 0u
#define NDS_BATTLE_HUD_WHITE_PALETTE 4u
#define NDS_BATTLE_HUD_EMBLEM_PALETTE_BASE 5u
/* The sixteen sub OBJ palettes are budgeted per PLAYER, never per fighter
 * kind (a per-kind band once overflowed into the stock palettes): damage 0..3,
 * white 4, emblems 5..8 (each player's emblem colour by intensity, rebuilt
 * when that player's emblem changes), stocks 9..12 (the fighter's baked stock
 * palette) and the score frames from 13. */
#define NDS_BATTLE_HUD_STOCK_PALETTE_BASE 9u
_Static_assert(NDS_BATTLE_HUD_STOCK_PALETTE_BASE >=
                   (NDS_BATTLE_HUD_EMBLEM_PALETTE_BASE +
                    NDS_BATTLE_HUD_PLAYERS),
               "HUD stock palettes overlap the emblem band");
_Static_assert((NDS_BATTLE_HUD_STOCK_PALETTE_BASE +
                NDS_BATTLE_HUD_PLAYERS) <= 16u,
               "HUD stock palettes run off the sub OBJ palette");
#define NDS_BATTLE_HUD_MAX_OAM 64u
#define NDS_BATTLE_HUD_DAMAGE_CELL_SIZE 32

/* Source -> DS is the same 4/5 frame scale used by the menu bake. */
#define NDS_BATTLE_HUD_SOURCE_SCALE(v) (((v) * 4 + 2) / 5)
#define NDS_BATTLE_HUD_STOCK_Y NDS_BATTLE_HUD_SOURCE_SCALE(185)
/* An emblem (at most 30x27 in the source frame, 24x22 here) in a 32x32 cell. */
#define NDS_BATTLE_HUD_EMBLEM_CELL 32u

static const s16 sNdsBattleHudTimerCenterX[5] = {
    NDS_BATTLE_HUD_SOURCE_SCALE(232),
    NDS_BATTLE_HUD_SOURCE_SCALE(247),
    NDS_BATTLE_HUD_SOURCE_SCALE(273),
    NDS_BATTLE_HUD_SOURCE_SCALE(288),
    NDS_BATTLE_HUD_SOURCE_SCALE(260)
};

static u16 *sNdsBattleHudDamageGfx[NDS_BATTLE_HUD_DAMAGE_GLYPHS];
static u16 *sNdsBattleHudTimerGfx[NDS_BATTLE_HUD_TIMER_GLYPHS];
/* Bonus Practice's timer marks, the blob's last cells. */
static u16 *sNdsBattleHudTimerMarkGfx[NDS_BATTLE_HUD_TIMER_MARKS];
static u16 *sNdsBattleHudStockDigitGfx[NDS_BATTLE_HUD_STOCK_DIGIT_GLYPHS];
static u16 *sNdsBattleHudEmblemGfx[NDS_BATTLE_HUD_PLAYERS];
static u16 *sNdsBattleHudStockGfx[NDS_BATTLE_HUD_STOCK_OWNERS];
/* Each compiled P4 content's stock icon, from its generated data. */
static u16 *sNdsBattleHudP4StockGfx[NDS_P4_CONTENT_LIMIT];
static u16 *sNdsBattleHudScoreGfx[NDS_BATTLE_HUD_SCORE_FRAMES];
/* The 1P team rows' own cells, after the score frames in battle_hud.bin: the
 * Polygon Team's stock icon and Yoshi's icon once per team-palette lane
 * (generate_battle_hud.py team_lanes). */
static u16 *sNdsBattleHudZakoStockGfx;
static u16 *sNdsBattleHudTeamLaneGfx[NDS_BATTLE_HUD_TEAM_LANES];
#define NDS_BATTLE_HUD_SCORE_MAX 16u
typedef struct { s16 x, y, scale; u16 frame; } NDSBattleHudScore;
static NDSBattleHudScore sNdsBattleHudScores[NDS_BATTLE_HUD_SCORE_MAX];
static u32 sNdsBattleHudScoreFrame = 0xffffffffu;
static u32 sNdsBattleHudScoreCount;
extern volatile u32 gNdsFrameCounter;
volatile u32 gNdsBattleHudScoreSubmitCount;
volatile u32 gNdsBattleHudScoreDrawCount;
volatile u32 gNdsBattleHudScoreFrameMask;
/* The emblem each player's cell and palette were baked from; invalid after
 * prepare/clear, so the first draw always bakes. */
static NDSBattleHudEmblemState sNdsBattleHudEmblemBaked[NDS_BATTLE_HUD_PLAYERS];
static u8 sNdsBattleHudEmblemValid[NDS_BATTLE_HUD_PLAYERS];
static u32 sNdsBattleHudPrepared;
#if NDS_1P_GAME
static u32 sNdsBattleHudTeamStockCount;
/* The bonus timer this render consumed (gNdsIFCommonHUDBonusTimer*). */
static u32 sNdsBattleHudBonusTimerMask;
static u8 sNdsBattleHudBonusTimerDigits[6];
/* sc1pbonusstage.c:244 dSC1PBonusStageTimerDigitPositions, then the marks'
 * own x at :968 and :972; digits sit at y 30, the marks at y 20. */
static const s16 sNdsBattleHudBonusTimerX[8] = {
    NDS_BATTLE_HUD_SOURCE_SCALE(207), NDS_BATTLE_HUD_SOURCE_SCALE(222),
    NDS_BATTLE_HUD_SOURCE_SCALE(240), NDS_BATTLE_HUD_SOURCE_SCALE(255),
    NDS_BATTLE_HUD_SOURCE_SCALE(273), NDS_BATTLE_HUD_SOURCE_SCALE(288),
    NDS_BATTLE_HUD_SOURCE_SCALE(231), NDS_BATTLE_HUD_SOURCE_SCALE(264)
};
#endif
/* The screen is drawn in parts: the timer, then of each player the stock row, the
 * digits and the emblem, in the order their sprites take, the source's. Each has the
 * key of what it shows. A part whose key has moved is drawn again over its own sprites,
 * as long as it needs as many of them; anything else (a player, the 1P team's row, a
 * score) draws all of them again, which every digit that moved used to: 24K ticks, in
 * the pictures that had a hit to show as well (2026-12-23). */
#define NDS_BATTLE_HUD_PLAYER_PARTS 3u
#define NDS_BATTLE_HUD_PARTS (1u + NDS_BATTLE_HUD_PLAYERS * NDS_BATTLE_HUD_PLAYER_PARTS)
typedef struct NDSBattleHudPart {
    u32 key;
    u8 first;                           /* its sprites */
    u8 count;
} NDSBattleHudPart;
static NDSBattleHudPart sNdsBattleHudParts[NDS_BATTLE_HUD_PARTS];
static u32 sNdsBattleHudRestKey;
static u32 sNdsBattleHudDrawn;          /* FALSE: nothing of the above counts */

volatile u32 gNdsBattleHudPrepareCount;
volatile u32 gNdsBattleHudRenderCount;
volatile u32 gNdsBattleHudChangeCount;
volatile u32 gNdsBattleHudOamCount;
volatile u32 gNdsBattleHudActiveMask;

static u32 ndsBattleHudMix(u32 hash, u32 value)
{
    hash ^= value;
    return hash * 16777619u;
}

static u32 ndsBattleHudStock(u32 player)
{
    switch (player)
    {
    case 0u: return gNdsIFCommonHUDP0LowerStock;
    case 1u: return gNdsIFCommonHUDP1LowerStock;
    case 2u: return gNdsIFCommonHUDP2LowerStock;
    default: return gNdsIFCommonHUDP3LowerStock;
    }
}

static u32 ndsBattleHudFkind(u32 player)
{
    switch (player)
    {
    case 0u: return gNdsIFCommonHUDP0FighterKind;
    case 1u: return gNdsIFCommonHUDP1FighterKind;
    case 2u: return gNdsIFCommonHUDP2FighterKind;
    default: return gNdsIFCommonHUDP3FighterKind;
    }
}

static u32 ndsBattleHudCostume(u32 player)
{
    switch (player)
    {
    case 0u: return gNdsIFCommonHUDP0Costume;
    case 1u: return gNdsIFCommonHUDP1Costume;
    case 2u: return gNdsIFCommonHUDP2Costume;
    default: return gNdsIFCommonHUDP3Costume;
    }
}

static u32 ndsBattleHudDisplaySeconds(void)
{
    u32 remain = gNdsIFCommonHUDTimeRemain;

    if (remain == 0u)
    {
        return 0u;
    }
    if ((remain != gNdsIFCommonHUDTimerLimit) &&
        (remain <= (0xffffffffu - 59u)))
    {
        /* ifCommonTimerProcDisplay:2391-2395. */
        remain += 59u;
    }
    return remain / 60u;
}

/* What goes to the sprites' memory by DMA, one part of it at a time. Not on the stack:
 * DMA does not see the ARM9's own memory, where some of the stacks are
 * (scripts/3d_vfx/test_dma_sources.py). */
static u32 sNdsBattleHudCopied[
    (NDS_BATTLE_HUD_EMBLEM_CELL * NDS_BATTLE_HUD_EMBLEM_CELL) / 8u]
    __attribute__((aligned(32)));

static u16 *ndsBattleHudAlloc(FILE *file, SpriteSize size, u32 bytes)
{
    u32 *const buffer = sNdsBattleHudCopied;
    u32 copied = 0u;
    u16 *gfx = oamAllocateGfx(&oamSub, size, SpriteColorFormat_16Color);
    if ((gfx == NULL) || ((bytes & 3u) != 0u)) return NULL;
    while (copied < bytes)
    {
        u32 chunk = bytes - copied;
        if (chunk > sizeof(sNdsBattleHudCopied)) chunk = sizeof(sNdsBattleHudCopied);
        if (fread(buffer, 1u, chunk, file) != chunk) return NULL;
        /* fread dirties CPU cache; DMA must see these bytes before reuse. */
        DC_FlushRange(buffer, chunk);
        dmaCopy(buffer, (u8 *)gfx + copied, chunk);
        copied += chunk;
    }
    return gfx;
}

static u32 ndsBattleHudPrepare(void)
{
    u32 i;
    u32 header[2];
    FILE *file;

    if (sNdsBattleHudPrepared != FALSE)
    {
        return TRUE;
    }
    ndsFsLock();
    file = fopen("nitro:/menus/battle_hud.bin", "rb");
    if ((file == NULL) || (fread(header, sizeof(header), 1u, file) != 1u) ||
        (header[0] != 0x31444842u) || (header[1] != NDS_BATTLE_HUD_BLOB_BYTES))
        goto failed;

    /* Bank H remains the sub BG console.  Bank I is the battle HUD's one and
     * only sub-OBJ tenant.  Reinitializing here is intentional: menu scenes may
     * have owned Bank I earlier, and no pointer into that lifetime is reused. */
    vramSetBankI(VRAM_I_SUB_SPRITE);
    oamInit(&oamSub, SpriteMapping_1D_32, false);

    for (i = 0u; i < NDS_BATTLE_HUD_DAMAGE_GLYPHS; i++)
    {
        sNdsBattleHudDamageGfx[i] = ndsBattleHudAlloc(
            file, SpriteSize_32x32,
            NDS_BATTLE_HUD_DAMAGE_GFX_BYTES);
        if (sNdsBattleHudDamageGfx[i] == NULL) goto failed;
    }
    for (i = 0u; i < NDS_BATTLE_HUD_TIMER_GLYPHS; i++)
    {
        sNdsBattleHudTimerGfx[i] = ndsBattleHudAlloc(
            file, SpriteSize_16x16,
            NDS_BATTLE_HUD_TIMER_GFX_BYTES);
        if (sNdsBattleHudTimerGfx[i] == NULL) goto failed;
    }
    for (i = 0u; i < NDS_BATTLE_HUD_STOCK_DIGIT_GLYPHS; i++)
    {
        sNdsBattleHudStockDigitGfx[i] = ndsBattleHudAlloc(
            file, SpriteSize_16x16,
            NDS_BATTLE_HUD_STOCK_DIGIT_GFX_BYTES);
        if (sNdsBattleHudStockDigitGfx[i] == NULL) goto failed;
    }
    for (i = 0u; i < NDS_BATTLE_HUD_STOCK_OWNERS; i++)
    {
        sNdsBattleHudStockGfx[i] = ndsBattleHudAlloc(
            file, SpriteSize_8x8,
            NDS_BATTLE_HUD_STOCK_GFX_BYTES);
        if (sNdsBattleHudStockGfx[i] == NULL) goto failed;
    }
    for (i = 0u; i < NDS_BATTLE_HUD_SCORE_FRAMES; i++)
    {
        sNdsBattleHudScoreGfx[i] = ndsBattleHudAlloc(file, SpriteSize_64x32,
            NDS_BATTLE_HUD_SCORE_GFX_BYTES);
        if (sNdsBattleHudScoreGfx[i] == NULL) goto failed;
        dmaCopy(kNdsBattleHudScorePalette[i], &SPRITE_PALETTE_SUB[(13u + i) * 16u], 32u);
    }
    sNdsBattleHudZakoStockGfx = ndsBattleHudAlloc(
        file, SpriteSize_8x8, NDS_BATTLE_HUD_STOCK_GFX_BYTES);
    if (sNdsBattleHudZakoStockGfx == NULL) goto failed;
    for (i = 0u; i < NDS_BATTLE_HUD_TEAM_LANES; i++)
    {
        sNdsBattleHudTeamLaneGfx[i] = ndsBattleHudAlloc(
            file, SpriteSize_8x8, NDS_BATTLE_HUD_STOCK_GFX_BYTES);
        if (sNdsBattleHudTeamLaneGfx[i] == NULL) goto failed;
    }
    for (i = 0u; i < NDS_BATTLE_HUD_TIMER_MARKS; i++)
    {
        sNdsBattleHudTimerMarkGfx[i] = ndsBattleHudAlloc(
            file, SpriteSize_16x16, NDS_BATTLE_HUD_TIMER_GFX_BYTES);
        if (sNdsBattleHudTimerMarkGfx[i] == NULL) goto failed;
    }
    for (i = 1u; i < NDS_P4_CONTENT_LIMIT; i++)
    {
        const NDSP4Fighter *p4 = ndsP4Fighter(i);

        sNdsBattleHudP4StockGfx[i] = NULL;
        if (p4 == NULL)
        {
            continue;
        }
        sNdsBattleHudP4StockGfx[i] = oamAllocateGfx(
            &oamSub, SpriteSize_8x8, SpriteColorFormat_16Color);
        if (sNdsBattleHudP4StockGfx[i] == NULL) goto failed;
        DC_FlushRange(p4->stock_gfx, NDS_BATTLE_HUD_STOCK_GFX_BYTES);
        dmaCopy(p4->stock_gfx, sNdsBattleHudP4StockGfx[i],
                NDS_BATTLE_HUD_STOCK_GFX_BYTES);
    }
    /* Each player's emblem cell, baked at runtime (ndsBattleHudBakeEmblem). */
    for (i = 0u; i < NDS_BATTLE_HUD_PLAYERS; i++)
    {
        sNdsBattleHudEmblemGfx[i] = oamAllocateGfx(
            &oamSub, SpriteSize_32x32, SpriteColorFormat_16Color);
        if (sNdsBattleHudEmblemGfx[i] == NULL) goto failed;
    }
    if (fgetc(file) != EOF || ferror(file)) goto failed;
    fclose(file);
    ndsFsUnlock();

    /* DS palette RAM drops byte writes.  Keep this hardware-visible copy on
     * the same 16/32-bit-safe DMA path as OBJ graphics instead of relying on
     * whatever access width a generic memcpy happens to choose. */
    dmaCopy(kNdsBattleHudWhitePalette[0],
            &SPRITE_PALETTE_SUB[NDS_BATTLE_HUD_WHITE_PALETTE * 16u],
            16u * sizeof(u16));
    memset(sNdsBattleHudEmblemValid, 0, sizeof(sNdsBattleHudEmblemValid));
    oamClear(&oamSub, 0, 128);
    oamUpdate(&oamSub);
    sNdsBattleHudDrawn = FALSE;
    sNdsBattleHudPrepared = TRUE;
    gNdsBattleHudPrepareCount++;
    return TRUE;
failed:
    if (file != NULL) fclose(file);
    ndsFsUnlock();
    ndsRendererRecordNativeFailure(NDS_NATIVE_FAILURE_SPRITE, 0u,
        0x31444842u, 0u, 0u, 0u, NDS_NATIVE_FAILURE_BAD_ASSET);
    return FALSE;
}

static void ndsBattleHudDamagePalette(
    u32 player, const NDSBattleHudDamageState *state)
{
    u32 r = (state != NULL) ? state->color_r : 0xffu;
    u32 g = (state != NULL) ? state->color_g : 0xffu;
    u32 b = (state != NULL) ? state->color_b : 0xffu;
    u32 i;
    u16 *palette = &SPRITE_PALETTE_SUB[
        (NDS_BATTLE_HUD_DAMAGE_PALETTE_BASE + player) * 16u];

    /* The imported source bridge has already evaluated
     * ifCommonPlayerDamageProcDisplay's primitive-colour expression with the
     * source float/truncation rules.  This loop only maps that RGB result onto
     * the DS's 16-entry intensity palette. */
    palette[0] = 0u;
    for (i = 1u; i < 16u; i++)
    {
        /* x / 15 as multiply-shift, exact for x < 2^16 (no Thumb UMULL). */
        u32 ir = ((r * i + 7u) * 34953u) >> 19;
        u32 ig = ((g * i + 7u) * 34953u) >> 19;
        u32 ib = ((b * i + 7u) * 34953u) >> 19;

        palette[i] = RGB15(ir >> 3, ig >> 3, ib >> 3) | BIT(15);
    }
}

/* Loads `palette` (a player's stock slot, or a 1P team-row palette) with the
 * baked stock LUT of fkind's costume. */
static void ndsBattleHudStockPalette(u32 palette, u32 fkind, u32 costume)
{
    const u16 *source;

    if (fkind == (u32)nFTKindFox)
    {
        if (costume >= 4u) costume = 0u;
        source = kNdsBattleHudFoxStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindLuigi)
    {
        if (costume >= 4u) costume = 0u;
        source = kNdsBattleHudLuigiStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindDonkey)
    {
        /* BattleShip dFTParamCostumeIDs maps royal colours to 0..3 and team
         * green to costume 4.  DkIcon carries all five source LUTs. */
        if (costume >= 5u) costume = 0u;
        source = kNdsBattleHudDonkeyStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindCaptain)
    {
        /* dFTParamCostumeIDs[nFTKindCaptain] is { {0,4,1,3}, {1,5,2}, 5 } --
         * six distinct indices, and CaptainModel carries six stock LUTs. */
        if (costume >= 6u) costume = 0u;
        source = kNdsBattleHudCaptainStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindSamus)
    {
        /* 217_SamusMain.c exposes five source stock LUTs. */
        if (costume >= 5u) costume = 0u;
        source = kNdsBattleHudSamusStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindLink)
    {
        /* dLinkMain_stock_luts contains exactly four source stock LUTs. */
        if (costume >= 4u) costume = 0u;
        source = kNdsBattleHudLinkStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindPikachu)
    {
        /* 243_PikachuMain.c dPikachuMain_stock_luts names five source LUTs. */
        if (costume >= 5u) costume = 0u;
        source = kNdsBattleHudPikachuStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindYoshi)
    {
        /* 247_YoshiMain.c dYoshiMain_stock_luts names six source LUTs. */
        if (costume >= 6u) costume = 0u;
        source = kNdsBattleHudYoshiStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindNess)
    {
        /* NessMain.c stock_luts names 4 source LUTs. */
        if (costume >= 4u) costume = 0u;
        source = kNdsBattleHudNessStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindPurin)
    {
        /* PurinMain.c stock_luts names 5 source LUTs. */
        if (costume >= 5u) costume = 0u;
        source = kNdsBattleHudPurinStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindKirby)
    {
        /* KirbyMain.c stock_luts names 5 source LUTs. */
        if (costume >= 5u) costume = 0u;
        source = kNdsBattleHudKirbyStockPalette[costume];
    }
    else if (fkind == (u32)nFTKindMMario)
    {
        /* MMarioMain's stock_luts names one LUT; every costume id is 0. */
        source = kNdsBattleHudMMarioStockPalette[0];
    }
    else
    {
        if (costume >= 5u) costume = 0u;
        source = kNdsBattleHudMarioStockPalette[costume];
    }
    dmaCopy(source, &SPRITE_PALETTE_SUB[palette * 16u], 16u * sizeof(u16));
}

/* A P4 player's stock LUT from its content's generated palettes. */
static sb32 ndsBattleHudP4StockPalette(u32 palette, u32 content, u32 costume)
{
    const NDSP4Fighter *p4 = ndsP4Fighter(content);

    if (p4 == NULL)
    {
        return FALSE;
    }
    if (costume >= *p4->stock_palette_count)
    {
        costume = 0u;
    }
    dmaCopy(p4->stock_palettes[costume], &SPRITE_PALETTE_SUB[palette * 16u],
            16u * sizeof(u16));
    return TRUE;
}

static void ndsBattleHudSetOam(u32 *next_id, s32 x, s32 y,
                               SpriteSize size, u16 *gfx, u32 palette)
{
    if ((*next_id >= NDS_BATTLE_HUD_MAX_OAM) || (gfx == NULL))
    {
        return;
    }
    oamSet(&oamSub, (int)*next_id, (int)x, (int)y, 0, (int)palette,
           size, SpriteColorFormat_16Color, gfx, -1, false, false, false, false,
           false);
    (*next_id)++;
}

static s32 ndsBattleHudSourceCoord(f32 source)
{
    f32 scaled = source * 0.8F;

    return (scaled >= 0.0F) ? (s32)(scaled + 0.5F) :
                              (s32)(scaled - 0.5F);
}

u32 ndsBattleHudSubmitScoreParticle(u32 frame, f32 source_x, f32 source_y, f32 size)
{
    NDSBattleHudScore *score;
    if (sNdsBattleHudScoreFrame != gNdsFrameCounter)
    {
        sNdsBattleHudScoreFrame = gNdsFrameCounter;
        sNdsBattleHudScoreCount = 0u;
    }
    if (frame >= NDS_BATTLE_HUD_SCORE_FRAMES || sNdsBattleHudScoreCount >= NDS_BATTLE_HUD_SCORE_MAX)
    {
        ndsRendererRecordNativeFailure(NDS_NATIVE_FAILURE_SPRITE, 0u, 32u,
            frame, sNdsBattleHudScoreCount, 0u, NDS_NATIVE_FAILURE_REJECTED_PROGRAM);
        return FALSE;
    }
    score = &sNdsBattleHudScores[sNdsBattleHudScoreCount++];
    score->frame = (u16)frame;
    score->x = (s16)ndsBattleHudSourceCoord(source_x);
    score->y = (s16)ndsBattleHudSourceCoord(source_y);
    score->scale = (s16)(size * 2.0F); /* Source header size 128 -> Q8 scale 256. */
    gNdsBattleHudScoreSubmitCount++;
    return TRUE;
}

static void ndsBattleHudDrawScores(u32 *next_id)
{
    u32 i;
    for (i = 0u; i < sNdsBattleHudScoreCount; i++)
    {
        const NDSBattleHudScore *score = &sNdsBattleHudScores[i];
        s32 inverse, magnitude = (score->scale < 0) ? -score->scale : score->scale;
        sb32 doubled = (magnitude > 256);
        if (magnitude < 2 || *next_id >= NDS_BATTLE_HUD_MAX_OAM) continue;
        inverse = 65536 / score->scale;
        oamRotateScale(&oamSub, (int)(4u + i), 0, inverse, inverse);
        oamSet(&oamSub, (int)*next_id, score->x - (doubled ? 64 : 32),
            score->y - (doubled ? 32 : 16), 0, 13 + score->frame,
            SpriteSize_64x32, SpriteColorFormat_16Color, sNdsBattleHudScoreGfx[score->frame],
            (int)(4u + i), doubled, false, false, false, false);
        (*next_id)++;
        gNdsBattleHudScoreDrawCount++;
        gNdsBattleHudScoreFrameMask |= 1u << score->frame;
    }
}

static u32 ndsBattleHudMakeDecimal(u32 value, u8 *digits, u32 max_digits)
{
    u32 divisor = 1u;
    u32 count = 0u;

    while ((value / divisor >= 10u) && (divisor <= 100000000u))
    {
        divisor *= 10u;
    }
    do
    {
        if (count >= max_digits) break;
        digits[count++] = (u8)(value / divisor);
        value %= divisor;
        divisor /= 10u;
    } while (divisor != 0u);
    return count;
}

static void ndsBattleHudDrawDamage(
    u32 player, const NDSBattleHudDamageState *state, u32 *next_id)
{
    s32 half_bounds = NDS_BATTLE_HUD_DAMAGE_CELL_SIZE / 2;
    sb32 size_double = FALSE;
    u32 scale_q8 = 0u;
    u32 i;

    if (state->visible == 0u)
    {
        return;
    }
    for (i = 0u; i < NDS_BATTLE_HUD_DAMAGE_CHARS; i++)
    {
        const NDSBattleHudDamageCharState *character = &state->chars[i];
        u32 glyph = character->image_id;

        if ((character->visible == 0u) ||
            (glyph >= NDS_BATTLE_HUD_DAMAGE_GLYPHS) ||
            (*next_id >= NDS_BATTLE_HUD_MAX_OAM) ||
            (sNdsBattleHudDamageGfx[glyph] == NULL))
        {
            continue;
        }
        if (scale_q8 == 0u)
        {
            const f32 scale = (state->scale <= 0.0F) ? 1.0F : state->scale;
            u32 inverse_q8;

            scale_q8 = (u32)(scale * 256.0F + 0.5F);
            if (scale_q8 == 0u)
            {
                scale_q8 = 1u;
            }
            inverse_q8 = (65536u + (scale_q8 / 2u)) / scale_q8;
            if (inverse_q8 > 0x7fffu)
            {
                inverse_q8 = 0x7fffu;
            }
            /* The AOT damage glyph is centred in a transparent 32x32 cell, so the
             * source IFDCharacter position is also the DS affine pivot.  Normal
             * Mario/Fox hit deltas keep the source bounce <=2x and therefore fit the
             * 32x32 nominal bounds.  Preserve the source's unbounded scale for larger
             * deltas by enabling the hardware double-size bounds only when needed. */
            if (scale_q8 > 512u)
            {
                size_double = TRUE;
                half_bounds = NDS_BATTLE_HUD_DAMAGE_CELL_SIZE;
            }
            oamRotateScale(&oamSub, (int)player, 0,
                           (int)inverse_q8, (int)inverse_q8);
        }
        oamSet(&oamSub, (int)*next_id,
               (int)(ndsBattleHudSourceCoord(character->pos_x) - half_bounds),
               (int)(ndsBattleHudSourceCoord(character->pos_y) - half_bounds),
               0, (int)(NDS_BATTLE_HUD_DAMAGE_PALETTE_BASE + player),
               SpriteSize_32x32, SpriteColorFormat_16Color,
               sNdsBattleHudDamageGfx[glyph], (int)player, size_double,
               false, false, false, false);
        (*next_id)++;
    }
}

/* The baked stock icon of a fighter kind (battle_hud.bin order). */
static u32 ndsBattleHudStockOwner(u32 fkind)
{
    if (fkind == (u32)nFTKindMario) return 0u;
    if (fkind == (u32)nFTKindFox) return 1u;
    if (fkind == (u32)nFTKindLuigi) return 2u;
    if (fkind == (u32)nFTKindDonkey) return 3u;
    if (fkind == (u32)nFTKindCaptain) return 4u;
    if (fkind == (u32)nFTKindSamus) return 5u;
    if (fkind == (u32)nFTKindLink) return 6u;
    if (fkind == (u32)nFTKindPikachu) return 7u;
    if (fkind == (u32)nFTKindYoshi) return 8u;
    if (fkind == (u32)nFTKindNess) return 9u;
    if (fkind == (u32)nFTKindPurin) return 10u;
    if (fkind == (u32)nFTKindKirby) return 11u;
    if (fkind == (u32)nFTKindMMario) return 12u;
    return 0xffu;
}

static void ndsBattleHudDrawStock(u32 player, u32 fkind, u32 content,
                                  u32 *next_id)
{
    u32 stock = ndsBattleHudStock(player);
    u32 owner = ndsBattleHudStockOwner(fkind);
    u32 palette = NDS_BATTLE_HUD_STOCK_PALETTE_BASE + player;
    /* The meter's source x as the scene laid it out: VS's 55 + 70 a port, or
     * the 1P game's per-count layout (a 1v1 puts the player at 125), which
     * the damage digits and emblem already follow. */
    s32 base = ndsIFCommonGetBattleHudPlayerX(player);
    u16 *icon;
    u32 i;

    if (owner == 0xffu)
    {
        return;
    }
    icon = sNdsBattleHudStockGfx[owner];
    if ((content != 0u) && (content < NDS_P4_CONTENT_LIMIT) &&
        (sNdsBattleHudP4StockGfx[content] != NULL))
    {
        icon = sNdsBattleHudP4StockGfx[content];
    }

    if (stock == 0x7fu)
    {
        return;
    }
    if (stock <= 6u)
    {
        for (i = 0u; i < stock; i++)
        {
            s32 source_center = base - 24 + (s32)i * 10;
            s32 x = NDS_BATTLE_HUD_SOURCE_SCALE(source_center) -
                    ((s32)NDS_BATTLE_HUD_STOCK_CONTENT_W / 2);

            ndsBattleHudSetOam(next_id, x, NDS_BATTLE_HUD_STOCK_Y,
                               SpriteSize_8x8, icon,
                               palette);
        }
    }
    else
    {
        u8 digits[3];
        u32 count;
        s32 center = NDS_BATTLE_HUD_SOURCE_SCALE(base);
        s32 x;

        if (stock > 999u) stock = 999u;
        count = ndsBattleHudMakeDecimal(stock, digits, 3u);
        /* Source: icon at trunc_pos_x-22, cross at -10.5, then digits +8. */
        x = center + NDS_BATTLE_HUD_SOURCE_SCALE(4 - 22) -
            ((s32)NDS_BATTLE_HUD_STOCK_CONTENT_W / 2);
        ndsBattleHudSetOam(next_id, x, NDS_BATTLE_HUD_STOCK_Y,
                           SpriteSize_8x8, icon, palette);
        x = center + NDS_BATTLE_HUD_SOURCE_SCALE(4 - 10) -
            ((s32)kNdsBattleHudStockDigitMetric[10][0] / 2);
        ndsBattleHudSetOam(next_id, x,
                           NDS_BATTLE_HUD_SOURCE_SCALE(190) -
                               ((s32)kNdsBattleHudStockDigitMetric[10][1] / 2),
                           SpriteSize_16x16, sNdsBattleHudStockDigitGfx[10],
                           NDS_BATTLE_HUD_WHITE_PALETTE);
        for (i = 0u; i < count; i++)
        {
            u32 glyph = digits[i];
            x = center + NDS_BATTLE_HUD_SOURCE_SCALE(4 + (s32)i * 8) -
                ((s32)kNdsBattleHudStockDigitMetric[glyph][0] / 2);
            ndsBattleHudSetOam(next_id, x,
                               NDS_BATTLE_HUD_SOURCE_SCALE(190) -
                                   ((s32)kNdsBattleHudStockDigitMetric[glyph][1] /
                                    2),
                               SpriteSize_16x16,
                               sNdsBattleHudStockDigitGfx[glyph],
                               NDS_BATTLE_HUD_WHITE_PALETTE);
        }
    }
}

/* An I4 texel of the source emblem: TEXSHUF rows (an odd row swaps the
 * 32-bit halves of each 64-bit word, 8 texels) in the reloc loader's word byte
 * order, high nibble first -- the I8 tag reader's rules at four bits. */
static u32 ndsBattleHudEmblemTexel(const NDSBattleHudEmblemState *emblem,
                                   u32 x, u32 y)
{
    const u8 *pixels = (const u8 *)emblem->pixels;
    const u32 sx = x ^ (((y & 1u) != 0u) ? 8u : 0u);
    const u8 byte = pixels[(((y * (u32)emblem->stride) + sx) >> 1) ^ 3u];

    return ((sx & 1u) != 0u) ? (u32)(byte & 15u) : (u32)(byte >> 4);
}

/* The damage meter's emblem SObj (ifCommonPlayerDamageInitInterface,
 * ifcommon.c:929-951), presented: the sprite box-filtered to the screen's 4/5
 * into the player's cell, and a palette of its colour by intensity. The
 * source draws an I sprite with a flat primitive colour and the texel as alpha
 * (lbCommonPrepSObjAttr, lbcommon.c:2591-2594), so over the lower screen's
 * black a texel is that colour times its intensity: entry i is colour * i/15,
 * entry 0 transparent. Once per battle and player. */
static void ndsBattleHudBakeEmblem(u32 player,
                                   const NDSBattleHudEmblemState *emblem)
{
    u32 *const cell = sNdsBattleHudCopied;
    u8 *bytes = (u8 *)cell;
    u16 *palette = &SPRITE_PALETTE_SUB[
        (NDS_BATTLE_HUD_EMBLEM_PALETTE_BASE + player) * 16u];
    u32 out_w = NDS_BATTLE_HUD_SOURCE_SCALE((u32)emblem->width);
    u32 out_h = NDS_BATTLE_HUD_SOURCE_SCALE((u32)emblem->height);
    u32 ox;
    u32 oy;
    u32 i;

    if (out_w > NDS_BATTLE_HUD_EMBLEM_CELL) out_w = NDS_BATTLE_HUD_EMBLEM_CELL;
    if (out_h > NDS_BATTLE_HUD_EMBLEM_CELL) out_h = NDS_BATTLE_HUD_EMBLEM_CELL;
    memset(cell, 0, sizeof(sNdsBattleHudCopied));
    for (oy = 0u; oy < out_h; oy++)
    {
        /* Output pixel o covers source [1.25 o, 1.25 (o + 1)): in quarter
         * pixels, [5 o, 5 o + 5) against texel s's [4 s, 4 s + 4). */
        const u32 y0 = oy * 5u;
        const u32 y1 = y0 + 5u;

        for (ox = 0u; ox < out_w; ox++)
        {
            const u32 x0 = ox * 5u;
            const u32 x1 = x0 + 5u;
            u32 sum = 0u;
            u32 value;
            u32 sy;

            for (sy = y0 >> 2; ((sy << 2) < y1) && (sy < emblem->height); sy++)
            {
                const u32 wy = ((((sy << 2) + 4u) < y1) ? ((sy << 2) + 4u) : y1) -
                               (((sy << 2) > y0) ? (sy << 2) : y0);
                u32 sx;

                for (sx = x0 >> 2; ((sx << 2) < x1) && (sx < emblem->width);
                     sx++)
                {
                    const u32 wx =
                        ((((sx << 2) + 4u) < x1) ? ((sx << 2) + 4u) : x1) -
                        (((sx << 2) > x0) ? (sx << 2) : x0);

                    sum += ndsBattleHudEmblemTexel(emblem, sx, sy) * wx * wy;
                }
            }
            value = (sum + 12u) / 25u;
            if (value != 0u)
            {
                const u32 tile = ((oy >> 3) * (NDS_BATTLE_HUD_EMBLEM_CELL >> 3)) +
                                 (ox >> 3);

                bytes[(tile * 32u) + ((oy & 7u) * 4u) + ((ox & 7u) >> 1)] |=
                    (u8)(((ox & 1u) != 0u) ? (value << 4) : value);
            }
        }
    }
    DC_FlushRange(cell, sizeof(sNdsBattleHudCopied));
    dmaCopy(cell, sNdsBattleHudEmblemGfx[player], sizeof(sNdsBattleHudCopied));
    palette[0] = 0u;
    for (i = 1u; i < 16u; i++)
    {
        /* x / 15 as multiply-shift, exact for x < 2^16 (no Thumb UMULL). */
        const u32 ir = (((u32)emblem->color_r * i + 7u) * 34953u) >> 19;
        const u32 ig = (((u32)emblem->color_g * i + 7u) * 34953u) >> 19;
        const u32 ib = (((u32)emblem->color_b * i + 7u) * 34953u) >> 19;

        palette[i] = RGB15(ir >> 3, ig >> 3, ib >> 3) | BIT(15);
    }
}

static u32 ndsBattleHudEmblemSame(const NDSBattleHudEmblemState *a,
                                  const NDSBattleHudEmblemState *b)
{
    return ((a->pixels == b->pixels) && (a->width == b->width) &&
            (a->height == b->height) && (a->stride == b->stride) &&
            (a->color_r == b->color_r) && (a->color_g == b->color_g) &&
            (a->color_b == b->color_b)) ? TRUE : FALSE;
}

/* After the player's digits, so the emblem sits behind them as the source
 * draws it first (ifcommon.c:787-788): later OAM entries draw underneath. */
static void ndsBattleHudDrawEmblem(u32 player,
                                   const NDSBattleHudEmblemState *emblem,
                                   u32 *next_id)
{
    if ((sNdsBattleHudEmblemValid[player] == 0u) ||
        (ndsBattleHudEmblemSame(&sNdsBattleHudEmblemBaked[player], emblem) ==
         FALSE))
    {
        ndsBattleHudBakeEmblem(player, emblem);
        sNdsBattleHudEmblemBaked[player] = *emblem;
        sNdsBattleHudEmblemValid[player] = 1u;
    }
    ndsBattleHudSetOam(next_id,
                       NDS_BATTLE_HUD_SOURCE_SCALE((s32)emblem->x),
                       NDS_BATTLE_HUD_SOURCE_SCALE((s32)emblem->y),
                       SpriteSize_32x32, sNdsBattleHudEmblemGfx[player],
                       NDS_BATTLE_HUD_EMBLEM_PALETTE_BASE + player);
}

#if NDS_1P_GAME
/* sc1PBonusStageTimerProcUpdate's six digits at their places (y 30) and the
 * two marks (y 20), each centred as the source centres its SObj. */
static void ndsBattleHudDrawBonusTimer(u32 *next_id)
{
    u32 i;

    for (i = 0u; i < 8u; i++)
    {
        const u8 *metric;
        u16 *gfx;
        s32 y;

        if ((sNdsBattleHudBonusTimerMask & (1u << i)) == 0u)
        {
            continue;
        }
        if (i < 6u)
        {
            u32 glyph = (sNdsBattleHudBonusTimerDigits[i] <= 9u) ?
                sNdsBattleHudBonusTimerDigits[i] : 9u;

            metric = kNdsBattleHudTimerMetric[glyph];
            gfx = sNdsBattleHudTimerGfx[glyph];
            y = NDS_BATTLE_HUD_SOURCE_SCALE(30);
        }
        else
        {
            metric = kNdsBattleHudTimerMarkMetric[i - 6u];
            gfx = sNdsBattleHudTimerMarkGfx[i - 6u];
            y = NDS_BATTLE_HUD_SOURCE_SCALE(20);
        }
        ndsBattleHudSetOam(next_id,
                           sNdsBattleHudBonusTimerX[i] - ((s32)metric[0] / 2),
                           y - ((s32)metric[1] / 2),
                           SpriteSize_16x16, gfx,
                           NDS_BATTLE_HUD_WHITE_PALETTE);
    }
}
#endif

static void ndsBattleHudDrawTimer(u32 *next_id)
{
    u32 seconds;
    u32 minutes;
    u8 digits[4];
    u32 i;

#if NDS_1P_GAME
    if (sNdsBattleHudBonusTimerMask != 0u)
    {
        ndsBattleHudDrawBonusTimer(next_id);
        return;
    }
#endif
    if (gNdsIFCommonHUDTimerVisible == 0u)
    {
        return;
    }
    seconds = ndsBattleHudDisplaySeconds();
    minutes = seconds / 60u;
    seconds %= 60u;
    if (minutes > 99u) minutes = 99u;
    digits[0] = (u8)(minutes / 10u);
    digits[1] = (u8)(minutes % 10u);
    digits[2] = (u8)(seconds / 10u);
    digits[3] = (u8)(seconds % 10u);
    for (i = 0u; i < 4u; i++)
    {
        u32 glyph = digits[i];
        s32 x = sNdsBattleHudTimerCenterX[i] -
                ((s32)kNdsBattleHudTimerMetric[glyph][0] / 2);
        s32 y = NDS_BATTLE_HUD_SOURCE_SCALE(30) -
                ((s32)kNdsBattleHudTimerMetric[glyph][1] / 2);

        ndsBattleHudSetOam(next_id, x, y, SpriteSize_16x16,
                           sNdsBattleHudTimerGfx[glyph],
                           NDS_BATTLE_HUD_WHITE_PALETTE);
    }
    ndsBattleHudSetOam(
        next_id,
        sNdsBattleHudTimerCenterX[4] -
            ((s32)kNdsBattleHudTimerMetric[10][0] / 2),
        NDS_BATTLE_HUD_SOURCE_SCALE(30) -
            ((s32)kNdsBattleHudTimerMetric[10][1] / 2),
        SpriteSize_16x16, sNdsBattleHudTimerGfx[10],
        NDS_BATTLE_HUD_WHITE_PALETTE);
}

#if NDS_1P_GAME
/* src/import/battleship_ifcommon.c: icons the source's team stock row shows
 * this frame (0 = none), each one's look in gNdsIFCommonHUDTeamStockLook.
 * Consumed by each render. */
extern volatile u32 gNdsIFCommonHUDTeamStockCount;

/* The team row's palettes: 15, which no other band uses, then 14 -- the
 * second score frame's, which no 1P battle shows (the 1P battle state clears
 * is_show_score, sc1pmanager.c:270, and score effects need it,
 * ftcommondead.c:55-68). Two hold every source team: the Polygon and Kirby
 * Teams show one LUT, the Yoshi Team's six pack into
 * NDS_BATTLE_HUD_YOSHI_TEAM_PALETTES. */
#define NDS_BATTLE_HUD_TEAM_PALETTES 2u
static const u8 sNdsBattleHudTeamPalette[NDS_BATTLE_HUD_TEAM_PALETTES] = {
    15u, 14u
};
_Static_assert(NDS_BATTLE_HUD_YOSHI_TEAM_PALETTES <=
                   NDS_BATTLE_HUD_TEAM_PALETTES,
               "the Yoshi Team row needs more palettes than it has");

/* The 1P team's remaining stocks (sc1PGameTeamStockDisplayProcDisplay): the
 * source rows of ten 10-pixel icons from (20,20), at the same pitch (scaled
 * 0.8) from the top-left of the bottom screen. Each icon shows what the
 * source gave its SObj (sc1pgame.c:1690-1705): the Polygon Team's own stock
 * sprite, or the team fighter's stock icon in that member's LUT -- for the
 * Yoshi Team, Yoshi's icon in that costume's lane of a packed palette. */
static void ndsBattleHudDrawTeamStock(u32 count, u32 *next_id)
{
    u32 keys[NDS_BATTLE_HUD_TEAM_PALETTES] = { 0u, 0u };
    u32 fkind = (u32)nFTKindNull;
    u32 owner;
    u32 player;
    u32 i;

    if ((count == 0u) || (gSCManagerBattleState == NULL))
    {
        return;
    }
    /* The team fighter: every member of the Yoshi and Kirby Teams is one. */
    for (player = 0u; player < NDS_BATTLE_HUD_PLAYERS; player++)
    {
        if ((gSCManagerBattleState->players[player].is_spgame_enemy != FALSE) &&
            ((gNdsIFCommonHUDActivePlayerMask & (1u << player)) != 0u))
        {
            fkind = ndsBattleHudFkind(player);
            break;
        }
    }
    owner = ndsBattleHudStockOwner(fkind);
    if (count > NDS_BATTLE_HUD_TEAM_STOCK_MAX)
    {
        count = NDS_BATTLE_HUD_TEAM_STOCK_MAX;
    }
    for (i = 0u; i < count; i++)
    {
        u32 look = gNdsIFCommonHUDTeamStockLook[i];
        u32 key;
        u32 slot;
        u16 *gfx;

        /* key: which LUT the icon's palette holds (never 0). */
        if (look == NDS_BATTLE_HUD_TEAM_LOOK_ZAKO)
        {
            key = 0x100u;
            gfx = sNdsBattleHudZakoStockGfx;
        }
        else if ((look < 6u) && (fkind == (u32)nFTKindYoshi))
        {
            key = 0x200u | kNdsBattleHudYoshiTeamLook[look][0];
            gfx = sNdsBattleHudTeamLaneGfx[kNdsBattleHudYoshiTeamLook[look][1]];
        }
        else if ((look < 6u) && (owner != 0xffu))
        {
            key = 0x10000u | (fkind << 8) | look;
            gfx = sNdsBattleHudStockGfx[owner];
        }
        else
        {
            ndsRendererRecordNativeFailure(NDS_NATIVE_FAILURE_SPRITE, 0u,
                0x7ea70000u | look, fkind, i, 0u,
                NDS_NATIVE_FAILURE_REJECTED_PROGRAM);
            continue;
        }
        for (slot = 0u; slot < NDS_BATTLE_HUD_TEAM_PALETTES; slot++)
        {
            if ((keys[slot] == 0u) || (keys[slot] == key))
            {
                break;
            }
        }
        if (slot >= NDS_BATTLE_HUD_TEAM_PALETTES)
        {
            ndsRendererRecordNativeFailure(NDS_NATIVE_FAILURE_SPRITE, 0u,
                0x7ea70000u | look, fkind, i, key,
                NDS_NATIVE_FAILURE_REJECTED_PROGRAM);
            continue;
        }
        if (keys[slot] == 0u)
        {
            u16 *palette = &SPRITE_PALETTE_SUB[
                (u32)sNdsBattleHudTeamPalette[slot] * 16u];

            keys[slot] = key;
            if (key == 0x100u)
            {
                dmaCopy(kNdsBattleHudZakoStockPalette[0], palette,
                        16u * sizeof(u16));
            }
            else if (key < 0x10000u)
            {
                dmaCopy(kNdsBattleHudYoshiTeamPalette[key & 0xffu], palette,
                        16u * sizeof(u16));
            }
            else
            {
                ndsBattleHudStockPalette(sNdsBattleHudTeamPalette[slot],
                                         fkind, look);
            }
        }
        ndsBattleHudSetOam(next_id,
                           NDS_BATTLE_HUD_SOURCE_SCALE(20 + (s32)(i % 10u) * 10),
                           NDS_BATTLE_HUD_SOURCE_SCALE(4 + (s32)(i / 10u) * 10),
                           SpriteSize_8x8, gfx, sNdsBattleHudTeamPalette[slot]);
    }
}
#endif

/* What each part shows, and in one number what belongs to none of them. Consumes the
 * team row and the bonus timer of this pass. */
static u32 ndsBattleHudKeys(u32 keys[NDS_BATTLE_HUD_PARTS])
{
    u32 rest = ndsBattleHudMix(2166136261u, gNdsIFCommonHUDActivePlayerMask);
    u32 *key = keys;
    u32 player;

    *key = ndsBattleHudMix(ndsBattleHudMix(2166136261u,
                                           gNdsIFCommonHUDTimerVisible),
                           ndsBattleHudDisplaySeconds());
#if NDS_1P_GAME
    {
        u32 team_count = gNdsIFCommonHUDTeamStockCount;
        u32 i;

        gNdsIFCommonHUDTeamStockCount = 0u;
        rest = ndsBattleHudMix(rest, team_count);
        for (i = 0u; (i < team_count) && (i < NDS_BATTLE_HUD_TEAM_STOCK_MAX);
             i++)
        {
            rest = ndsBattleHudMix(rest, gNdsIFCommonHUDTeamStockLook[i]);
        }
        sNdsBattleHudTeamStockCount = team_count;

        /* The bonus timer is consumed the same way: present only on a pass
         * whose route drew it. */
        sNdsBattleHudBonusTimerMask =
            (gNdsIFCommonHUDBonusTimerVisible != 0u) ?
                (gNdsIFCommonHUDBonusTimerMask & 0xffu) : 0u;
        gNdsIFCommonHUDBonusTimerVisible = 0u;
        *key = ndsBattleHudMix(*key, sNdsBattleHudBonusTimerMask);
        for (i = 0u; i < 6u; i++)
        {
            sNdsBattleHudBonusTimerDigits[i] =
                gNdsIFCommonHUDBonusTimerDigits[i];
            *key = ndsBattleHudMix(*key, sNdsBattleHudBonusTimerDigits[i]);
        }
    }
#endif
    key++;
    for (player = 0u; player < NDS_BATTLE_HUD_PLAYERS;
         player++, key += NDS_BATTLE_HUD_PLAYER_PARTS)
    {
        key[0] = key[1] = key[2] = 0u;
        if ((gNdsIFCommonHUDActivePlayerMask & (1u << player)) != 0u)
        {
            key[0] = ndsBattleHudMix(2166136261u, ndsBattleHudStock(player));
            key[0] = ndsBattleHudMix(key[0], ndsBattleHudFkind(player));
            key[0] = ndsBattleHudMix(key[0], ndsBattleHudCostume(player));
            key[0] = ndsBattleHudMix(key[0], ndsP4PlayerContent(player));
            key[0] = ndsBattleHudMix(
                key[0], (u32)ndsIFCommonGetBattleHudPlayerX(player));
            ndsIFCommonBattleHudMeterKeys(player, &key[1], &key[2]);
        }
    }
    if (sNdsBattleHudScoreFrame != gNdsFrameCounter)
    {
        sNdsBattleHudScoreCount = 0u;
    }
    rest = ndsBattleHudMix(rest, sNdsBattleHudScoreCount);
    for (player = 0u; player < sNdsBattleHudScoreCount; player++)
    {
        const NDSBattleHudScore *score = &sNdsBattleHudScores[player];

        rest = ndsBattleHudMix(rest, (u16)score->x | ((u32)(u16)score->y << 16));
        rest = ndsBattleHudMix(rest,
                               (u16)score->scale | ((u32)score->frame << 16));
    }
    return rest;
}

static void ndsBattleHudDrawPart(u32 part, u32 *next_id)
{
    const u32 player = (part - 1u) / NDS_BATTLE_HUD_PLAYER_PARTS;

    if (part == 0u)
    {
        ndsBattleHudDrawTimer(next_id);
        return;
    }
    if ((gNdsIFCommonHUDActivePlayerMask & (1u << player)) == 0u)
    {
        return;
    }
    switch (part - 1u - player * NDS_BATTLE_HUD_PLAYER_PARTS)
    {
    case 0u:
    {
        const u32 fkind = ndsBattleHudFkind(player);
        const u32 costume = ndsBattleHudCostume(player);
        const u32 content = ndsP4PlayerContent(player);

        if (ndsBattleHudP4StockPalette(
                NDS_BATTLE_HUD_STOCK_PALETTE_BASE + player, content,
                costume) == FALSE)
        {
            ndsBattleHudStockPalette(
                NDS_BATTLE_HUD_STOCK_PALETTE_BASE + player, fkind, costume);
        }
        ndsBattleHudDrawStock(player, fkind, content, next_id);
        break;
    }
    case 1u:
    {
        NDSBattleHudDamageState state;

        if (ndsIFCommonGetBattleHudDamageState(player, &state) != FALSE)
        {
            ndsBattleHudDamagePalette(player, &state);
            ndsBattleHudDrawDamage(player, &state, next_id);
        }
        break;
    }
    default:
    {
        NDSBattleHudEmblemState emblem;

        if (ndsIFCommonGetBattleHudEmblem(player, &emblem) != FALSE)
        {
            ndsBattleHudDrawEmblem(player, &emblem, next_id);
        }
        break;
    }
    }
}

/* The parts that moved. FALSE when one of them needs other sprites than its own. */
static u32 ndsBattleHudDrawMoved(const u32 keys[NDS_BATTLE_HUD_PARTS])
{
    const u32 *from = (const u32 *)oamSub.oamMemory;
    vu32 *to = (vu32 *)OAM_SUB;
    u32 moved = 0u;
    u32 words;
    u32 part;

    for (part = 0u; part < NDS_BATTLE_HUD_PARTS; part++)
    {
        NDSBattleHudPart *const at = &sNdsBattleHudParts[part];
        u32 next_id = at->first;

        if (keys[part] == at->key)
        {
            continue;
        }
        at->key = keys[part];
        moved = 1u;
        ndsBattleHudDrawPart(part, &next_id);
        if (next_id != (u32)at->first + at->count)
        {
            return FALSE;
        }
    }
    if (moved == 0u)
    {
        return TRUE;
    }
    gNdsBattleHudChangeCount++;
    /* The sprites in use, and the first sixteen, which hold the four players' scales. */
    words = 2u * ((gNdsBattleHudOamCount > 16u) ? gNdsBattleHudOamCount : 16u);
    for (; words != 0u; words--)
    {
        *to++ = *from++;
    }
    return TRUE;
}

void ndsBattleHudRender(void)
{
    u32 keys[NDS_BATTLE_HUD_PARTS];
    u32 next_id = 0u;
    u32 rest;
    u32 part;

    NDS_DIAG(gNdsBattleHudRenderCount++);
    if ((gNdsIFCommonHUDRecordCount == 0u) ||
        (gNdsIFCommonHUDActivePlayerMask == 0u))
    {
        ndsBattleHudClear();
        return;
    }
    if (ndsBattleHudPrepare() == FALSE)
    {
        return;
    }
    rest = ndsBattleHudKeys(keys);
    if ((sNdsBattleHudDrawn != FALSE) && (rest == sNdsBattleHudRestKey) &&
        (ndsBattleHudDrawMoved(keys) != FALSE))
    {
        return;
    }
    sNdsBattleHudDrawn = TRUE;
    sNdsBattleHudRestKey = rest;
    gNdsBattleHudChangeCount++;

    oamClear(&oamSub, 0, 128);
    for (part = 0u; part < NDS_BATTLE_HUD_PARTS; part++)
    {
        NDSBattleHudPart *const at = &sNdsBattleHudParts[part];

        at->key = keys[part];
        at->first = (u8)next_id;
        ndsBattleHudDrawPart(part, &next_id);
        at->count = (u8)(next_id - at->first);
    }
    ndsBattleHudDrawScores(&next_id);
#if NDS_1P_GAME
    ndsBattleHudDrawTeamStock(sNdsBattleHudTeamStockCount, &next_id);
#endif
    oamUpdate(&oamSub);
    gNdsBattleHudOamCount = next_id;
    gNdsBattleHudActiveMask = gNdsIFCommonHUDActivePlayerMask;
}

void ndsBattleHudClear(void)
{
    if (sNdsBattleHudPrepared != FALSE)
    {
        oamClear(&oamSub, 0, 128);
        oamUpdate(&oamSub);
    }
    /* Force a fresh Bank-I ownership/allocator lifetime on the next battle.
     * This is what makes a future sub-engine menu owner safe too. */
    sNdsBattleHudPrepared = FALSE;
    sNdsBattleHudScoreCount = 0u;
    sNdsBattleHudScoreFrame = 0xffffffffu;
    sNdsBattleHudDrawn = FALSE;
    memset(sNdsBattleHudEmblemValid, 0, sizeof(sNdsBattleHudEmblemValid));
    gNdsBattleHudOamCount = 0u;
    gNdsBattleHudActiveMask = 0u;
}
