/* A 3D engine that stops.
 *
 * The owner's DS has done it twice, both times in a match (2026-10-07: busy, 148 commands
 * queued, and none of them carried out any more; 2026-10-18: the picture stood and the
 * music played on), and a player's DSi may do it (2026-12). One reason was found and
 * mended then, a list cut off in the middle of a command. GBATEK knows another, a polygon
 * that lacks a corner; there may be more, and no emulator shows them.
 *
 * What a stop did to the game was worse than the stop. Every wait for the engine ran into
 * its limit, in each picture again: one to five of them a second. And the first word the
 * processor wrote to the engine's full queue halted it on the bus, and with it the
 * interrupts, the sound and the freeze report.
 *
 * - WHO WAITS IN VAIN SAYS SO HERE, and what may bring the engine back is tried at once,
 *   the cheap ways first. Each is checked: the engine has to calculate something.
 * - ONE THAT STAYS STOPPED IS SWITCHED OFF, the geometry half. Its ports take no writes
 *   then (GBATEK, POWCNT1), so that no word can halt the processor any more, whoever
 *   writes it: libnds does with every upload. The stream's words go nowhere
 *   (nds_gx_stream.c) and the frame queue passes the engine by (nds_platform.c): the match
 *   goes on, with its sound, its lower screen and a wireless partner, under a picture that
 *   stands still.
 * - EVERY SCENE TRIES AGAIN, with the rendering half off and on as well. Until the engine
 *   answers, its layer stays hidden: it holds a scene that is over.
 * - THE PLAYER IS TOLD, on the lower screen, and a photo of it tells us the rest.
 *
 * While the engine works none of this runs. */

#include <nds.h>

#include <calico/system/tick.h>

#include <nds/nds_cold.h>
#include <nds/nds_gx_engine.h>
#include <nds/nds_gx_stream.h>
#include <nds/nds_lower_screen.h>

#define NDS_GX_BUSY (1u << 27)
#define NDS_GX_EMPTY (1u << 26)
#define NDS_GX_CLEAR_QUEUE (1u << 29)
#define NDS_GX_STACK_ERROR (1u << 15)
#define NDS_GX_STACK_LEVEL(status) (((status) >> 8) & 31u)
#define NDS_GX_PROJECTION_PUSHED (1u << 13)
/* POWCNT1's bits by what they switch. (libnds has the two names the wrong way round: its
 * POWER_MATRIX is the rendering half.) */
#define NDS_GX_POWER_RENDERING (1u << 2)
#define NDS_GX_POWER_GEOMETRY (1u << 3)

/* A swap that it still has to carry out takes until the next retrace. */
#define NDS_GX_ANSWER_TICKS ticksFromUsec(20000u)
#define NDS_GX_OFF_TICKS ticksFromUsec(33000u)
/* What stops it may be in the next picture as well, and every try costs a match a quarter
 * of a second: so many in a row, and after ten seconds without a stop as many again. */
#define NDS_GX_TRIES 3u
#define NDS_GX_TRIES_TICKS ticksFromUsec(10000000u)

/* Under the card's line (nds_card_errors.c), in a row that nobody else has. It stands as
 * long as the engine is off; if it came back, long enough for somebody to fetch a phone. */
#define NDS_GX_LINE_ROW 15u
#define NDS_GX_LINE_COLUMNS 32u         /* the last one lies beyond the screen's edge */
#define NDS_GX_LINE_TICKS ticksFromUsec(20000000u)

volatile uint32_t gNdsGxEngineOff;
volatile uint32_t gNdsGxEngineLine;

/* The last stop, for the freeze report as well: how many so far, who waited, the engine's
 * registers then, and what brought it back ('-': nothing). */
volatile u32 gNdsGxStallCount;
volatile u32 gNdsGxStallSite;
volatile u32 gNdsGxStallGxstat;
volatile u32 gNdsGxStallDmaCnt;
volatile u32 gNdsGxStallPowcnt;
volatile u32 gNdsGxStallDisp3dcnt;
volatile u32 gNdsGxStallDispcnt;
volatile u32 gNdsGxStallVcount;
volatile u32 gNdsGxStallWay = '-';

static u32 sNdsGxTries = NDS_GX_TRIES;
static u32 sNdsGxSince;                 /* tickGetCount at the last stop or return */
static u32 sNdsGxTrying;
static char sNdsGxLine[NDS_GX_LINE_COLUMNS + 1u] = "3D CHIP STOPPED sNN 00000000 w  ";

static NDS_COLD void ndsGxEngineSpin(u32 ticks)
{
    const u32 start = (u32)tickGetCount();

    while (((u32)tickGetCount() - start) < ticks)
    {
    }
}

/* It has carried out all it was given. */
static NDS_COLD u32 ndsGxEngineIdle(void)
{
    const u32 start = (u32)tickGetCount();

    while ((GFX_STATUS & (NDS_GX_BUSY | NDS_GX_EMPTY)) != NDS_GX_EMPTY)
    {
        if (((u32)tickGetCount() - start) > NDS_GX_ANSWER_TICKS)
        {
            return 0u;
        }
    }
    return 1u;
}

static void ndsGxEngineTell(u32 command, u32 parameter)
{
    GFX_FIFO = command;
    GFX_FIFO = parameter;
}

/* It has to carry out commands, and rightly: one that lost the rest of a matrix with its
 * queue may take the next one's numbers for it, and all that follow are shifted. So it
 * scales a matrix, and that is read back. On the way everything goes that a cut list may
 * have left for the next frame: an open polygon, levels on the stacks, an error, and a
 * matrix or viewport that the game sets once and for all. */
static NDS_COLD u32 ndsGxEngineAnswers(void)
{
    static const u32 units[] = { 0u, 3u, 2u };
    u32 level;
    u32 i;

    if (ndsGxEngineIdle() == 0u)
    {
        return 0u;
    }
    ndsGxEngineTell(NDS_GX_CMD_END, 0u);
    level = NDS_GX_STACK_LEVEL(GFX_STATUS);
    if (level != 0u)
    {
        ndsGxEngineTell(NDS_GX_CMD_MTX_MODE, 2u);
        ndsGxEngineTell(NDS_GX_CMD_MTX_POP, level);
    }
    if ((GFX_STATUS & NDS_GX_PROJECTION_PUSHED) != 0u)
    {
        ndsGxEngineTell(NDS_GX_CMD_MTX_MODE, 0u);
        ndsGxEngineTell(NDS_GX_CMD_MTX_POP, 1u);
    }
    for (i = 0u; i < 3u; i++)
    {
        ndsGxEngineTell(NDS_GX_CMD_MTX_MODE, units[i]);
        ndsGxEngineTell(NDS_GX_CMD_MTX_IDENTITY, 0u);
    }
    ndsGxEngineTell(NDS_GX_CMD_MTX_SCALE, 3u << 12);
    ndsGxEngineTell(5u << 12, 7u << 12);
    if ((ndsGxEngineIdle() == 0u) || (MATRIX_READ_CLIP[0] != (3 << 12)) ||
        (MATRIX_READ_CLIP[5] != (5 << 12)) ||
        (MATRIX_READ_CLIP[10] != (7 << 12)))
    {
        return 0u;
    }
    ndsGxEngineTell(NDS_GX_CMD_MTX_IDENTITY, 0u);
    ndsGxEngineTell(NDS_GX_CMD_VIEWPORT, (255u << 16) | (191u << 24));
    ndsGxEngineTell(NDS_GX_CMD_SPE_EMI, 0u);
    GFX_STATUS |= NDS_GX_STACK_ERROR;
    return ndsGxEngineIdle();
}

/* z: empty words, e: the stack error is acknowledged, f: the queue is emptied, g: the
 * geometry half off and on, p: both halves. The empty words come with each: to a command
 * that was cut off they are the parameters it waits for, to the others nothing. */
static NDS_COLD u32 ndsGxEngineTry(char way)
{
    u32 half = 0u;
    u32 i;

    if (way == 'e')
    {
        GFX_STATUS |= NDS_GX_STACK_ERROR;
    }
    else if (way == 'f')
    {
        GFX_STATUS |= NDS_GX_CLEAR_QUEUE;
    }
    else if (way != 'z')
    {
        half = (way == 'g') ? NDS_GX_POWER_GEOMETRY :
            (NDS_GX_POWER_GEOMETRY | NDS_GX_POWER_RENDERING);
        REG_POWERCNT &= ~half;
        ndsGxEngineSpin(NDS_GX_OFF_TICKS);
        REG_POWERCNT |= half;
        GFX_STATUS |= NDS_GX_CLEAR_QUEUE | NDS_GX_STACK_ERROR;
    }
    for (i = 0u; (i < 128u) && (NDS_GX_QUEUED(GFX_STATUS) < 250u); i++)
    {
        GFX_FIFO = 0u;
    }
    if ((half != 0u) && (NDS_GX_QUEUED(GFX_STATUS) < 250u))
    {
        /* GBATEK wants one after either half was off. (Not into a queue that nothing
         * empties: every scene would add one, and the last of them halt the processor.) */
        ndsGxEngineTell(NDS_GX_CMD_SWAP, 0u);
    }
    if ((half & NDS_GX_POWER_RENDERING) != 0u)
    {
        GFX_CLEAR_COLOR = glCurClearColor;
        GFX_CLEAR_DEPTH = GL_MAX_DEPTH;
    }
    return ndsGxEngineAnswers();
}

/* The line over whatever the row holds, or the row blank where it still has the line. */
static NDS_COLD void ndsGxEngineLineDraw(u32 show)
{
    PrintConsole *console = consoleSelect(NULL);
    u16 *row;
    u16 palette;
    u16 first;
    u32 i;

    consoleSelect(console);
    if ((console == NULL) || (console->consoleInitialised == false) ||
        (console->fontBgMap == NULL))
    {
        return;
    }
    row = console->fontBgMap + NDS_GX_LINE_ROW * NDS_GX_LINE_COLUMNS;
    /* consoleInit stores the palette as map bits (nds_freeze_diagnostics.c). */
    palette = (console->fontCurPal < 16u) ? (u16)(console->fontCurPal << 12) :
                                            (u16)console->fontCurPal;
    first = (u16)(console->fontCharOffset - console->font.asciiOffset);
    for (i = 0u; i < NDS_GX_LINE_COLUMNS; i++)
    {
        const u16 tile = (u16)(palette | (u16)(first + (u8)sNdsGxLine[i]));

        if (show != 0u)
        {
            row[i] = tile;
        }
        else if (row[i] == tile)
        {
            row[i] = (u16)(palette | (u16)(first + ' '));
        }
    }
}

/* (No printf: this may run on the present thread's small stack.) */
static NDS_COLD void ndsGxEngineHex(u32 column, u32 value, u32 digits)
{
    while (digits-- != 0u)
    {
        sNdsGxLine[column + digits] = "0123456789ABCDEF"[value & 15u];
        value >>= 4;
    }
}

static NDS_COLD void ndsGxEngineReport(char way)
{
    const u32 count = (gNdsGxStallCount < 99u) ? gNdsGxStallCount : 99u;

    gNdsGxStallWay = (u32)way;
    ndsGxEngineHex(16u, gNdsGxStallSite, 1u);
    ndsGxEngineHex(17u, ((count / 10u) << 4) | (count % 10u), 2u);
    ndsGxEngineHex(20u, gNdsGxStallGxstat, 8u);
    sNdsGxLine[29] = way;
    sNdsGxSince = (u32)tickGetCount();
    ndsGxEngineLineDraw(1u);
    gNdsGxEngineLine = 1u;
}

/* The main thread, in each picture while the line stands: a scene's start clears the
 * text, and others may write there. */
NDS_COLD void ndsGxEnginePicture(void)
{
    const u32 stands = ((gNdsGxEngineOff != 0u) ||
        (((u32)tickGetCount() - sNdsGxSince) < NDS_GX_LINE_TICKS)) ? 1u : 0u;

    ndsGxEngineLineDraw(stands);
    ndsLowerScreenNotice(NDS_LOWER_NOTICE_ENGINE, stands);
    gNdsGxEngineLine = stands;
}

NDS_COLD void ndsGxEngineStopped(u32 site)
{
    static const char ways[] = "zefg";
    const u32 transfer = DMA_CR(0);
    char way = '-';
    u32 i;

    DMA_CR(0) = 0u;
    if ((sNdsGxTrying != 0u) || (gNdsGxEngineOff != 0u))
    {
        return;
    }
    sNdsGxTrying = 1u;
    gNdsGxStallGxstat = GFX_STATUS;
    gNdsGxStallDmaCnt = transfer;
    gNdsGxStallPowcnt = REG_POWERCNT;
    gNdsGxStallDisp3dcnt = GFX_CONTROL;
    gNdsGxStallDispcnt = REG_DISPCNT;
    gNdsGxStallVcount = REG_VCOUNT;
    gNdsGxStallSite = site;
    gNdsGxStallCount++;
    if (((u32)tickGetCount() - sNdsGxSince) >= NDS_GX_TRIES_TICKS)
    {
        sNdsGxTries = NDS_GX_TRIES;
    }
    if (sNdsGxTries != 0u)
    {
        sNdsGxTries--;
        for (i = 0u; (ways[i] != '\0') && (way == '-'); i++)
        {
            way = (ndsGxEngineTry(ways[i]) != 0u) ? ways[i] : '-';
        }
    }
    if (way == '-')
    {
        gNdsGxEngineOff = 1u;
        REG_POWERCNT &= ~NDS_GX_POWER_GEOMETRY;
    }
    ndsGxsLoseFrame();
    ndsGxEngineReport(way);
    sNdsGxTrying = 0u;
}

NDS_COLD void ndsGxEngineSceneBegins(void)
{
    sNdsGxTries = NDS_GX_TRIES;
    if (gNdsGxEngineOff == 0u)
    {
        return;
    }
    if (ndsGxEngineTry('p') != 0u)
    {
        gNdsGxEngineOff = 0u;
        ndsGxsDirect();
        ndsGxEngineReport('p');
    }
    else
    {
        REG_POWERCNT &= ~NDS_GX_POWER_GEOMETRY;
    }
}
