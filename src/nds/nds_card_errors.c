/* An SD card that does not give its bytes.
 *
 * A worn card, or one the ROM was not copied to properly, answers most reads
 * and refuses a few, and its driver may try for a tenth of a second before it
 * says so. Such a card held a match at 1 to 3 pictures a second: a motion that
 * could not be read was asked for three times over at every use, by several
 * ways, and the read-ahead asked for it again at once, each time over motions
 * that were good (a player's report, 2026-12; a card made to fail in the
 * emulator shows the same). In a load the scene went on without its file, into
 * a data abort.
 *
 * - THE PLACE RESTS. Bytes that were refused are not asked for again before a
 *   pause is over: two seconds, or ten times what the refusal took, then twice
 *   as long each time they are refused again. A read of them fails at once
 *   meanwhile, and its caller does what it does without them: a fighter keeps
 *   his pose, a sound is not heard. A card that is well is asked twice for what
 *   it refuses, one that has refused something lately once.
 * - A SCENE THAT LOADS WAITS for its files. It asks again every second until
 *   the card gives them. What it can do without (motions, sounds, a stage's
 *   drawing program) is read with gNdsCardOptional set and fails as in a match.
 * - THE PLAYER IS TOLD, in the lower screen's plain text, while it happens and
 *   for five seconds after.
 *
 * On a card that is well none of this runs: gNdsCardPlaces stays 0. */

#include <nds.h>
#include <string.h>

#include <calico/system/tick.h>
#include <calico/system/thread.h>

#include <nds/nds_card_errors.h>
#include <nds/nds_cold.h>
#include <nds/nds_freeze_diagnostics.h>
#include <nds/nds_lower_screen.h>
#include <nds/nds_video.h>


/* A place is whole sectors. Twelve of them: a bad spot of a card is a few
 * clusters, and what a match asks of those is a few motions and sounds. */
#define NDS_CARD_PLACES 12u
#define NDS_CARD_PAUSE_FIRST ticksFromUsec(2000000u)
#define NDS_CARD_PAUSE_LAST ticksFromUsec(64000000u)
/* And no shorter than this many times what the refusal took: whatever a card's
 * driver needs, one place costs a match a tenth of its time at most. */
#define NDS_CARD_PAUSE_SHARE 10u

/* The lower screen's row: under the battle HUD's timer, over its damage. */
#define NDS_CARD_LINE_ROW 12u
#define NDS_CARD_LINE_COLUMNS 32u
#define NDS_CARD_LINE_TICKS ticksFromUsec(5000000u)
#define NDS_CARD_WAIT_USEC 1000000u

typedef struct NdsCardPlace {
    u32 begin;
    u32 end;                            /* 0: free */
    u32 since;                          /* tickGetCount at the last refusal */
    u32 pause;
    u32 waited;                         /* the game has stood still for it */
} NdsCardPlace;

static NdsCardPlace sNdsCardPlace[NDS_CARD_PLACES];
volatile u32 gNdsCardPlaces;
/* The boot is a load too: its files are asked for until they come. */
volatile u32 gNdsCardBusy = 1u;
static u32 sNdsCardLoading = 1u;
u32 gNdsCardOptional;

volatile u32 gNdsCardRefusals;
__attribute__((used)) volatile u32 gNdsCardRested;
__attribute__((used)) volatile u32 gNdsCardWaits;
__attribute__((used)) volatile u32 gNdsCardStops;

static const char kNdsCardLine[NDS_CARD_LINE_COLUMNS + 1u] =
    NDS_CARD_LINE " ";
#if !NDS_LOWER_PICTURE
static u16 sNdsCardUnder[NDS_CARD_LINE_COLUMNS];
#endif
static u32 sNdsCardLine;                /* 2: not in a picture yet, 1: shown */
static u32 sNdsCardLineSince;

static NDS_COLD NdsCardPlace *ndsCardPlaceFind(u32 offset, u32 bytes)
{
    u32 i;

    for (i = 0u; i < NDS_CARD_PLACES; i++)
    {
        NdsCardPlace *place = &sNdsCardPlace[i];

        if ((offset < place->end) && (place->begin < offset + bytes))
        {
            return place;
        }
    }
    return NULL;
}

static u32 ndsCardPlaceAge(const NdsCardPlace *place)
{
    return (u32)tickGetCount() - place->since;
}

NDS_COLD u32 ndsCardPlaceKnown(u32 offset, u32 bytes)
{
    return (ndsCardPlaceFind(offset, bytes) != NULL) ? 1u : 0u;
}

NDS_COLD u32 ndsCardPlaceRests(u32 offset, u32 bytes)
{
    const NdsCardPlace *place = ndsCardPlaceFind(offset, bytes);

    if ((place == NULL) || (ndsCardPlaceAge(place) >= place->pause))
    {
        return 0u;
    }
    gNdsCardRested++;
    return 1u;
}

NDS_COLD void ndsCardPlaceGave(u32 offset, u32 bytes)
{
    const u32 begin = offset & ~511u;
    const u32 end = (offset + bytes + 511u) & ~511u;
    u32 i;

    for (i = 0u; i < NDS_CARD_PLACES; i++)
    {
        NdsCardPlace *place = &sNdsCardPlace[i];

        if ((end <= place->begin) || (place->end <= begin))
        {
            continue;
        }
        /* All of it, or some of it after its pause. */
        if (((begin <= place->begin) && (place->end <= end)) ||
            (ndsCardPlaceAge(place) >= place->pause))
        {
            place->end = 0u;
            gNdsCardPlaces--;
        }
        /* Its first sectors, or its last ones. */
        else if (begin <= place->begin)
        {
            place->begin = end;
        }
        else if (place->end <= end)
        {
            place->end = begin;
        }
    }
}

u32 ndsCardTries(u32 offset, u32 bytes)
{
    const NdsCardPlace *place;

    if (gNdsCardPlaces == 0u)
    {
        return 2u;
    }
    place = ndsCardPlaceFind(offset, bytes);
    if ((sNdsCardLoading != 0u) && (gNdsCardOptional == 0u))
    {
        /* ndsCardWaitForFile makes the pauses. */
        return (place == NULL) ? 2u : 1u;
    }
    if ((place == NULL) || (ndsCardPlaceAge(place) >= place->pause) ||
        (place->waited == 0u))
    {
        /* Once, on a card that has refused something lately. */
        return 1u;
    }
    gNdsCardRested++;
    return 0u;
}

NDS_COLD void ndsCardRefused(u32 offset, u32 bytes, u32 took)
{
    NdsCardPlace *place = ndsCardPlaceFind(offset, bytes);
    const u32 begin = offset & ~511u;
    const u32 end = (offset + bytes + 511u) & ~511u;

    gNdsCardRefusals++;
    if (place == NULL)
    {
        u32 i;

        /* A free one, or the one that was refused longest ago. */
        place = &sNdsCardPlace[0];
        for (i = 0u; (i < NDS_CARD_PLACES) && (place->end != 0u); i++)
        {
            if ((sNdsCardPlace[i].end == 0u) ||
                (ndsCardPlaceAge(&sNdsCardPlace[i]) > ndsCardPlaceAge(place)))
            {
                place = &sNdsCardPlace[i];
            }
        }
        if (place->end == 0u)
        {
            gNdsCardPlaces++;
        }
        place->begin = begin;
        place->end = end;
        place->pause = NDS_CARD_PAUSE_FIRST;
        place->waited = 0u;
    }
    else
    {
        if (ndsCardPlaceAge(place) >= place->pause)
        {
            place->pause = (place->pause < NDS_CARD_PAUSE_LAST / 2u) ?
                place->pause * 2u : NDS_CARD_PAUSE_LAST;
        }
        if ((took != 0u) && (place->waited == 0u))
        {
            /* It lies in here: what was refused with it is free again. */
            place->begin = begin;
            place->end = end;
        }
        if (begin < place->begin) place->begin = begin;
        if (end > place->end) place->end = end;
    }
    if (took != 0u)
    {
        place->waited = 1u;
        if (took > NDS_CARD_PAUSE_LAST / NDS_CARD_PAUSE_SHARE)
        {
            place->pause = NDS_CARD_PAUSE_LAST;
        }
        else if (place->pause < took * NDS_CARD_PAUSE_SHARE)
        {
            place->pause = took * NDS_CARD_PAUSE_SHARE;
        }
    }
    place->since = (u32)tickGetCount();
    ndsCardNotice();
}

/* The line over whatever the row holds, or what was there before. */
static NDS_COLD void ndsCardLineDraw(u32 show)
{
    PrintConsole *console = consoleSelect(NULL);
    u16 *row;
    u16 palette;
    u32 i;

    consoleSelect(console);
    if ((console == NULL) || (console->consoleInitialised == false) ||
        (console->fontBgMap == NULL))
    {
        return;
    }
    row = console->fontBgMap + NDS_CARD_LINE_ROW * NDS_CARD_LINE_COLUMNS;
    /* consoleInit stores the palette as map bits (nds_freeze_diagnostics.c). */
    palette = (console->fontCurPal < 16u) ? (u16)(console->fontCurPal << 12) :
                                            (u16)console->fontCurPal;
    for (i = 0u; i < NDS_CARD_LINE_COLUMNS; i++)
    {
        const u16 tile = (u16)(palette |
            (console->fontCharOffset +
             (u16)((u8)kNdsCardLine[i] - console->font.asciiOffset)));
#if NDS_LOWER_PICTURE
        /* The program's own letters, on black. Nothing else has this row: it is blank
         * again after it, but not where somebody has written since. */
        const u16 plain = (u16)ndsLowerScreenCardLetter(i, tile);

        if (show != 0u) row[i] = plain;
        else if (row[i] == plain)
        {
            row[i] = (u16)(palette | (console->fontCharOffset +
                           (u16)(' ' - console->font.asciiOffset)));
        }
#else
        if (show == 0u)
        {
            /* Not where somebody has written since. */
            if (row[i] == tile) row[i] = sNdsCardUnder[i];
        }
        else if (row[i] != tile)
        {
            sNdsCardUnder[i] = row[i];
            row[i] = tile;
        }
#endif
    }
}

NDS_COLD void ndsCardNotice(void)
{
    ndsCardLineDraw(1u);
    ndsLowerScreenNotice(NDS_LOWER_NOTICE_CARD, 1u);
    sNdsCardLine = 2u;
    gNdsCardBusy = 1u;
}

NDS_COLD void ndsCardPicture(void)
{
    sNdsCardLoading = 0u;
    if (sNdsCardLine == 2u)
    {
        /* A scene's start clears the text after its load. */
        ndsCardLineDraw(1u);
        sNdsCardLine = 1u;
        sNdsCardLineSince = (u32)tickGetCount();
    }
    else if ((sNdsCardLine != 0u) &&
             (((u32)tickGetCount() - sNdsCardLineSince) >= NDS_CARD_LINE_TICKS))
    {
        ndsCardLineDraw(0u);
        ndsLowerScreenNotice(NDS_LOWER_NOTICE_CARD, 0u);
        sNdsCardLine = 0u;
    }
    gNdsCardBusy = sNdsCardLine;
}

void ndsCardSceneLoads(void)
{
    sNdsCardLoading = 1u;
    gNdsCardBusy = 1u;
}

/* A second under the line, whatever cover lies on the lower screen. */
static NDS_COLD void ndsCardWait(void)
{
    ndsVideoLightLowerScreen();
    ndsCardNotice();
    /* It waits for the card, it does not hang. */
    NDS_FREEZE_DIAGNOSTICS_BEAT();
    threadSleep(NDS_CARD_WAIT_USEC);
}

NDS_COLD u32 ndsCardWaitForFile(void)
{
    if ((sNdsCardLoading == 0u) || (gNdsCardOptional != 0u))
    {
        return 0u;
    }
    gNdsCardWaits++;
    ndsCardWait();
    return 1u;
}

NDS_COLD void ndsCardWrong(void)
{
    if ((sNdsCardLoading != 0u) && (gNdsCardOptional == 0u))
    {
        ndsCardStop();
    }
    ndsCardNotice();
}

NDS_COLD void ndsCardStop(void)
{
    gNdsCardStops++;
    for (;;)
    {
        ndsCardWait();
    }
}
