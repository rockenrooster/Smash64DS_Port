/* What stands behind the lower screen's text and damage meters.
 *
 * The stage's own background in a match and the menus' own in a menu, made for
 * this screen by the build (scripts/menus/generate_lower_screen.py): 256x192 in
 * tiles of sixteen colours, dark where something is written on them. The sub
 * engine draws them, so a match costs with one what it costs without: it is read
 * and copied once, in the load, and the registers are written when it comes and
 * when a notice does.
 *
 * BANK H, 32 KB, is this screen's: the picture's 768 tiles from 0 on, the letters
 * behind them (24,576), the picture's map at 28,672 and the text's, the console's,
 * at 30,720. The two end messages that lay between the console's letters and its
 * map lie in bank E instead (nds_ifcommon_oam_status.c).
 *
 * THE LETTERS are the staff roll's, each in a cell of 8x8 and with a black edge as
 * the damage digits have one. They are read at the boot; until then, and where the
 * card does not give them, the text has the console's own and no picture.
 *
 * PALETTES. The text has the first six (white, and what else it is written in),
 * the picture the other ten. In the text's, 1 is the edge and 2 to 15 the letter.
 *
 * THE DARKENING is the blend unit's, of the picture alone and in sixteenths. Three
 * come with a picture: as a player has the screen, with a playtest ROM's rows on
 * it, and under a notice.
 *
 * A CARD'S ERROR AND A REPORT do not ask what stands there. Both have a black screen
 * and the letters the program brings along, as they had before there was a picture:
 * for the error's line these lie behind the game's, a tile for each of its columns,
 * and the picture is back when the line has gone. */

#include <nds/arm9/background.h>
#include <nds/arm9/console.h>
#include <nds/arm9/video.h>
#include <stdio.h>
#include <string.h>

#include <sc/scene.h>
#include <nds/nds_card_errors.h>
#include <nds/nds_cold.h>
#include <nds/nds_load_ahead.h>
#include <nds/nds_lower_screen.h>
#include <nds/nds_native_wallpaper.h>
#include <nds/nds_platform.h>
#include <nds/nds_reloc_assets.h>

#define NDS_LOWER_TILES 768u
#define NDS_LOWER_LETTERS 96u           /* from the blank on */
#define NDS_LOWER_PLAIN_TILES (NDS_LOWER_TILES + NDS_LOWER_LETTERS)
#define NDS_LOWER_TEXT_PALETTES 6u
#define NDS_LOWER_PALETTES 10u
#define NDS_LOWER_MAP_BLOCK 14u
#define NDS_LOWER_TEXT_BLOCK 15u
/* So far from the screen's edge is the text. */
#define NDS_LOWER_TEXT_X 4u
#define NDS_LOWER_TEXT_Y 2u

#define NDS_LOWER_VRAM ((uintptr_t)0x06200000u)
#define NDS_LOWER_MAP (NDS_LOWER_VRAM + NDS_LOWER_MAP_BLOCK * 2048u)
#define NDS_LOWER_TEXT (NDS_LOWER_VRAM + NDS_LOWER_TEXT_BLOCK * 2048u)

/* A picture's file: this head, its palettes, its map of 32x24 and its tiles. */
#define NDS_LOWER_MAGIC 0x31574f4cu     /* "LOW1" */
typedef struct NdsLowerHead
{
    u32 magic;
    u16 tiles;
    u8 dark[3];                         /* a player's, under rows, under a notice */
    u8 pad[23];
} NdsLowerHead;
_Static_assert(sizeof(NdsLowerHead) == 32u, "the head is a line of the cache");
#define NDS_LOWER_FILE_PALETTES 32u
#define NDS_LOWER_FILE_MAP (NDS_LOWER_FILE_PALETTES + NDS_LOWER_PALETTES * 32u)
#define NDS_LOWER_FILE_TILES (NDS_LOWER_FILE_MAP + 32u * 24u * 2u)
#define NDS_LOWER_FILE_MOST (NDS_LOWER_FILE_TILES + NDS_LOWER_TILES * 32u)
#define NDS_LOWER_DARK_NOTICE 2u

/* The letters' file: the text's palettes, then the tiles. */
#define NDS_LOWER_LETTERS_FILE \
    ((NDS_LOWER_TEXT_PALETTES + NDS_LOWER_LETTERS) * 32u)

/* The longest name a picture has. What holds a name or a path takes its size from it:
 * with 32 bytes for a path this one's and Hyrule Temple's, as long, were not found, and
 * their screens stayed black (2026-12-24). test_lower_screen.py asks for every name. */
#define NDS_LOWER_LONGEST "training_yellow"

static char sNdsLowerName[sizeof(NDS_LOWER_LONGEST)];   /* the last one asked for, "": none */
static u8 sNdsLowerHere;                /* it stands there */
static u8 sNdsLowerDark[3];
static u8 sNdsLowerLetters;
static u8 sNdsLowerNotice;
static u8 sNdsLowerOff;                /* a playtest ROM's, by hand */
__attribute__((used)) volatile u32 gNdsLowerScreenReads;
__attribute__((used)) volatile u32 gNdsLowerScreenFailures;

/* Video memory takes no byte stores: word by word (volatile: not by memcpy). */
static void ndsLowerScreenPut(uintptr_t to, const u32 *from, u32 bytes)
{
    volatile u32 *out = (volatile u32 *)to;
    u32 i;

    for (i = 0u; i < bytes / 4u; i++) out[i] = from[i];
}

/* What lies at `at` in a file, to its place: of the letters', or of a picture's.
 * scripts/check_vram_stores.py knows it by its name. */
static void __attribute__((noinline)) ndsLowerScreenPlace(u32 letters, u32 at, const u32 *from, u32 bytes)
{
    while (bytes != 0u)
    {
        uintptr_t to;
        u32 end;
        u32 part;

        if (letters != 0u)
        {
            end = NDS_LOWER_TEXT_PALETTES * 32u;
            to = (uintptr_t)BG_PALETTE_SUB + at;
            if (at >= end)
            {
                to = NDS_LOWER_VRAM + NDS_LOWER_TILES * 32u + (at - end);
                end = NDS_LOWER_LETTERS_FILE;
            }
        }
        else if (at < NDS_LOWER_FILE_PALETTES)
        {
            to = 0u;
            end = NDS_LOWER_FILE_PALETTES;
        }
        else if (at < NDS_LOWER_FILE_MAP)
        {
            to = (uintptr_t)BG_PALETTE_SUB + NDS_LOWER_TEXT_PALETTES * 32u +
                 (at - NDS_LOWER_FILE_PALETTES);
            end = NDS_LOWER_FILE_MAP;
        }
        else if (at < NDS_LOWER_FILE_TILES)
        {
            to = NDS_LOWER_MAP + (at - NDS_LOWER_FILE_MAP);
            end = NDS_LOWER_FILE_TILES;
        }
        else
        {
            to = NDS_LOWER_VRAM + (at - NDS_LOWER_FILE_TILES);
            end = at + bytes;
        }
        part = (end - at < bytes) ? end - at : bytes;
        if (to != 0u) ndsLowerScreenPut(to, from, part);
        at += part;
        from += part / 4u;
        bytes -= part;
    }
}

/* TRUE when all of it was there and right. It is read at one go into free bytes of the
 * heap, and where there are not so many by the sector. */
static NDS_COLD s32 ndsLowerScreenRead(const char *name, u32 letters)
{
    u32 sector[512u / 4u] __attribute__((aligned(32)));
    NdsRelocAssetStream stream;
    char path[sizeof("nitro:/lower/" NDS_LOWER_LONGEST ".bin")];
    u32 *buffer = ndsTaskmanFreeBytes(NDS_LOWER_FILE_MOST);
    u32 room = NDS_LOWER_FILE_MOST;
    u32 size = 0u;
    u32 at = 0u;

    if (buffer == NULL)
    {
        buffer = sector;
        room = sizeof(sector);
    }
    sniprintf(path, sizeof(path), "nitro:/lower/%s.bin", name);
    /* A scene does without it, and no load waits for it. */
    gNdsCardOptional++;
    if (ndsRelocAssetStreamOpen(&stream, path) != FALSE)
    {
        size = ndsRelocAssetStreamSize(&stream);
        if ((letters != 0u) && (size != NDS_LOWER_LETTERS_FILE)) size = 0u;
    }
    while (at < size)
    {
        const u32 part = (size - at < room) ? size - at : room;
        const NdsLowerHead *const head = (const NdsLowerHead *)(void *)buffer;

        if (ndsRelocAssetStreamReadNext(&stream, buffer, part) == FALSE) break;
        if ((letters == 0u) && (at == 0u))
        {
            if ((head->magic != NDS_LOWER_MAGIC) || (head->tiles > NDS_LOWER_TILES) ||
                (size != NDS_LOWER_FILE_TILES + head->tiles * 32u))
                break;
            memcpy(sNdsLowerDark, head->dark, sizeof(sNdsLowerDark));
        }
        ndsLowerScreenPlace(letters, at, buffer, part);
        at += part;
    }
    ndsRelocAssetStreamClose(&stream);
    gNdsCardOptional--;
    if ((size == 0u) || (at < size))
    {
        gNdsLowerScreenFailures++;
        return FALSE;
    }
    gNdsLowerScreenReads++;
    return TRUE;
}

/* The layers and the darkening, by all that has a say in them. */
static void ndsLowerScreenSettle(void)
{
    const u32 card = sNdsLowerNotice & NDS_LOWER_NOTICE_CARD;

    REG_BLDY_SUB = sNdsLowerDark[(sNdsLowerNotice != 0u) ? NDS_LOWER_DARK_NOTICE :
                                                           (gNdsDebugText != 0u)];
    REG_BG0HOFS_SUB = (card != 0u) ? 0u : 512u - NDS_LOWER_TEXT_X;
    REG_BG0VOFS_SUB = (card != 0u) ? 0u : 512u - NDS_LOWER_TEXT_Y;
    if ((sNdsLowerHere != 0u) && (sNdsLowerOff == 0u) && (card == 0u))
    {
        REG_DISPCNT_SUB |= DISPLAY_BG3_ACTIVE;
    }
    else
    {
        REG_DISPCNT_SUB &= ~DISPLAY_BG3_ACTIVE;
    }
}

/* The picture of this name, NULL: none. One that stands there is not read again. */
static NDS_COLD void ndsLowerScreenShow(const char *name)
{
    if ((name != NULL) && (strcmp(name, sNdsLowerName) == 0)) return;
    if (sNdsLowerLetters == 0u) return;
    /* Nobody sees half of one. */
    sNdsLowerHere = 0u;
    sNdsLowerName[0] = '\0';
    ndsLowerScreenSettle();
    if (name == NULL) return;
    /* One that does not come is not asked for again either, by who asks every frame. */
    strncpy(sNdsLowerName, name, sizeof(sNdsLowerName) - 1u);
    if (ndsLowerScreenRead(name, 0u) == FALSE) return;
    sNdsLowerHere = 1u;
    REG_BG3CNT_SUB = BG_32x32 | BG_COLOR_16 | BG_MAP_BASE(NDS_LOWER_MAP_BLOCK) |
                     BG_TILE_BASE(0) | BG_PRIORITY(3);
    REG_BG3HOFS_SUB = 0u;
    REG_BG3VOFS_SUB = 0u;
    REG_BLDCNT_SUB = BLEND_FADE_BLACK | BLEND_SRC_BG3;
    ndsLowerScreenSettle();
}

NDS_COLD void ndsLowerScreenShowStage(void)
{
    const char *file = ndsSObjBattleBackdropFile();
    char name[sizeof(NDS_LOWER_LONGEST)];

    /* The race to the finish has no backdrop, only black: its card's stays. */
    if (file == NULL) return;
    /* native_wallpaper_NAME.bin */
    strncpy(name, file + 17u, sizeof(name) - 1u);
    name[sizeof(name) - 1u] = '\0';
    name[strcspn(name, ".")] = '\0';
    ndsLowerScreenShow(name);
}

NDS_COLD void ndsLowerScreenShowResults(u32 darkest)
{
    /* The winner's colours are known by their red: mnVSResultsMakeWallpaper. */
    static const u8 red[4] = { 0x5Cu >> 3, 0x39u >> 3, 0x69u >> 3, 0x2Bu >> 3 };
    char name[] = "results0";
    u32 i;

    for (i = 0u; i < 4u; i++)
    {
        if ((darkest & 31u) == red[i])
        {
            name[7] = (char)('0' + i);
            ndsLowerScreenShow(name);
            return;
        }
    }
}

/* The 1P Game's card shows the stage that it is about to go to: by the ladder
 * (nSC1PGameStage..., dSC1PGameStageDesc). */
static const char kNdsLowerLadder[nSC1PGameStageChallengerEnd + 1][9] = {
    "hyrule", "yoster", "sector", "bonus", "castle", "yamabuki", "jungle", "bonus",
    "pupupu", "zebes", "metal", "bonus", "zako", "last",
    "castle", "pupupu", "yamabuki", "zebes"
};

NDS_COLD void ndsLowerScreenEnterScene(u32 kind)
{
    const char *name = NULL;

    switch (kind)
    {
    case nSCKindVSBattle:
    case nSCKind1PGame:
    case nSCKind1PBonusStage:
    case nSCKind1PTrainingMode:
    case nSCKind1PStageClear:
    case nSCKindVSResults:
        /* What stands stays until they know better, and behind a stage for good. */
        return;
    case nSCKind1PIntro:
        if (gSCManagerSceneData.spgame_stage <= nSC1PGameStageChallengerEnd)
        {
            name = kNdsLowerLadder[gSCManagerSceneData.spgame_stage];
        }
        break;
    case nSCKindPlayersVS:
    case nSCKind1PGamePlayers:
    case nSCKindPlayers1PTraining:
    case nSCKind1PBonus1Players:
    case nSCKind1PBonus2Players:
    case nSCKindMaps:
        name = "select";
        break;
    case nSCKindTitle:
    case nSCKindModeSelect:
    case nSCKind1PMode:
    case nSCKindVSMode:
    case nSCKindVSOptions:
    case nSCKindVSItemSwitch:
    case nSCKindMessage:
    case nSCKindVSRecord:
    case nSCKindBackupClear:
    case nSCKindOption:
    case nSCKindData:
    case nSCKindSoundTest:
        name = "menu";
        break;
    default:
        break;
    }
    ndsLowerScreenShow(name);
}

/* The debug text has come or gone (gNdsDebugText): the picture is darker under it. */
NDS_COLD void ndsLowerScreenDebugText(void)
{
    if (sNdsLowerLetters != 0u) ndsLowerScreenSettle();
}

#if NDS_PLAYTEST_LINES
u32 ndsLowerScreenPlaytestTurn(u32 turn)
{
    if (turn != 0u)
    {
        sNdsLowerOff ^= 1u;
        if (sNdsLowerLetters != 0u) ndsLowerScreenSettle();
    }
    return sNdsLowerOff;
}
#endif

/* A room's rows on the selects. */
void ndsLowerScreenInk(u32 row, u32 column, u32 count, u32 ink)
{
    volatile u16 *cell = (volatile u16 *)NDS_LOWER_TEXT + row * 32u + column;

    if (sNdsLowerLetters == 0u) return;
    while (count-- != 0u)
    {
        *cell = (u16)((*cell & 0x0fffu) | (ink << 12));
        cell++;
    }
}

void ndsLowerScreenNotice(uint32_t who, uint32_t stands)
{
    const u8 notice = (u8)((sNdsLowerNotice & ~who) | ((stands != 0u) ? who : 0u));

    if (notice != sNdsLowerNotice)
    {
        sNdsLowerNotice = notice;
        if (sNdsLowerLetters != 0u) ndsLowerScreenSettle();
    }
}

u32 ndsLowerScreenCardLetter(u32 column, u32 tile)
{
    return ((sNdsLowerLetters != 0u) && (column < sizeof(NDS_CARD_LINE) - 1u)) ?
        NDS_LOWER_PLAIN_TILES + column : tile;
}

/* A letter the program brings along (libnds's, a bit a point), as consoleInit lays it
 * out: 15 where it is. */
static void ndsLowerScreenPlainLetter(u32 tile, u32 code)
{
    extern const u8 default_font_bin[];
    volatile u32 *out = (volatile u32 *)(NDS_LOWER_VRAM + tile * 32u);
    u32 y;

    for (y = 0u; y < 8u; y++)
    {
        const u32 row = default_font_bin[code * 8u + y];
        u32 word = 0u;
        u32 x;

        for (x = 0u; x < 8u; x++) word |= ((row >> x) & 1u) * (15u << (x * 4u));
        out[y] = word;
    }
}

NDS_COLD void ndsLowerScreenInit(void)
{
    PrintConsole *console = consoleSelect(NULL);
    volatile u16 *text = (volatile u16 *)NDS_LOWER_TEXT;
    u32 i;

    consoleSelect(console);
    if ((console == NULL) || (console->fontBgMap != (u16 *)NDS_LOWER_TEXT) ||
        (ndsLowerScreenRead("letters", 1u) == FALSE))
        return;
    /* What is written there already goes over to them, and so does the console:
     * a letter's tile is its code and this. */
    for (i = 0u; i < 32u * 32u; i++)
    {
        const u32 letter = (text[i] & 0x3ffu) - ' ';

        text[i] = (u16)(NDS_LOWER_TILES + ((letter < NDS_LOWER_LETTERS) ? letter : 0u));
    }
    for (i = 0u; i < sizeof(NDS_CARD_LINE) - 1u; i++)
    {
        ndsLowerScreenPlainLetter(NDS_LOWER_PLAIN_TILES + i, (u8)NDS_CARD_LINE[i]);
    }
    console->fontCharOffset = (u16)(NDS_LOWER_TILES - ' ');
    console->fontCurPal = 0u;
    sNdsLowerLetters = 1u;
    ndsLowerScreenShow(NULL);
}

/* From a report, which may stand in an exception: nothing here waits, reads or
 * asks what was there. The report's letters are the console's at the tiles 0 to
 * 255 in palette 15, as consoleInit laid them out before the picture did. */
NDS_COLD void ndsLowerScreenPlain(void)
{
    u32 i;

    if (sNdsLowerLetters == 0u) return;
    REG_DISPCNT_SUB &= ~DISPLAY_BG3_ACTIVE;
    sNdsLowerHere = 0u;
    sNdsLowerName[0] = '\0';
    for (i = 0u; i < 256u; i++) ndsLowerScreenPlainLetter(i, i);
    BG_PALETTE_SUB[0] = 0u;
    BG_PALETTE_SUB[15u * 16u + 15u] = RGB15(31, 31, 31);
    REG_BG0HOFS_SUB = 0u;
    REG_BG0VOFS_SUB = 0u;
}
