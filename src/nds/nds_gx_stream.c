/* The 3D engine's command words: straight to the FIFO, or into a frame's buffer
 * and out by a chain of DMA transfers (include/nds/nds_gx_stream.h). */

#include <string.h>

#include <nds.h>
#include <nds/nds_gx_dma.h>
#include <nds/nds_gx_engine.h>
#include <nds/nds_gx_stream.h>
#include <nds/nds_platform.h>

#if defined(ARM9)

#define NDS_GXS_FIFO ((volatile uint32_t *)0x04000400u)
/* Transfers a frame may take: four fighters, a dozen stage layers and effect
 * lists, and the runs of loose words between them. */
#define NDS_GXS_SEGMENTS 128u
/* Words a caller may write between two looks at the room (ndsGxsRoom): a matrix,
 * a texture and polygon state, a few corners. */
#define NDS_GXS_SLACK 256u

/* Outside a recorded frame every address is past the limit: the look that a corner takes
 * at the buffer's room is then one at the engine's queue (ndsGxsSpill), and a recorded
 * frame has nothing to pay for it. */
#define NDS_GXS_DIRECT_LIMIT ((volatile uint32_t *)0u)

/* So much of the engine's queue may be taken for the processor's own words. */
#define NDS_GXS_HALF 128u

NDSGxStream gNdsGxs __attribute__((section(".dtcm"))) = {
    NDS_GXS_FIFO, 0u, NDS_GXS_DIRECT_LIMIT
};
volatile uint32_t gNdsGxsCount[8];
volatile uint32_t gNdsGxsRests __attribute__((used));   /* chains that stood still */
#if NDS_TICK_HUD
uint32_t gNdsGxsFrameWords;     /* of the last frame recorded; segments << 16 */
#endif

static struct
{
    uint32_t *base;             /* the frame's buffer */
    uint32_t words;
    volatile uint32_t *open;    /* where the run of loose words began */
    uint32_t count;             /* segments of the frame */
    uint32_t control;           /* DISP3DCNT and the alpha reference as the */
    uint32_t alpha_ref;         /* recorded frame leaves them */
    volatile uint32_t next;     /* the segment on its way */
    volatile uint32_t sending;
    uint32_t seen;              /* `next` at the last retrace, and for how many */
    uint32_t stuck;
    uint32_t looked;            /* that retrace */
    uint32_t started;
    volatile uint32_t ticks;
    uint32_t swap_after;        /* the chain to come ends a frame, */
    volatile uint32_t swap;     /* and its SWAP_BUFFERS is still to go out */
    uint32_t serial;
    uint32_t irq_ready;
    struct
    {
        const uint32_t *words;
        uint32_t count;
    } segment[NDS_GXS_SEGMENTS];
} sGxs;

/* ndsGxsHold's depth, and whether a chain was to start meanwhile. */
static volatile uint32_t sGxsHeld;
static volatile uint32_t sGxsDue;

static void ndsGxsWaitSwap(void);

/* ndsGxsKeepAlphaTest: its reference (0: nobody wants one), and what the draws
 * have set for themselves meanwhile. */
static uint32_t sGxsAlphaKept;
static uint32_t sGxsOwnControl;
static uint32_t sGxsOwnAlphaRef;

/* Where a command goes between two recorded frames. */
#define NDS_GXS_NO_STRAY 0xffffffffu
static uint32_t sGxsStray = NDS_GXS_NO_STRAY;

static inline void ndsGxsTransfer(uint32_t i)
{
    DMA_SRC(0) = (uint32_t)(uintptr_t)sGxs.segment[i].words;
    DMA_DEST(0) = (uint32_t)(uintptr_t)NDS_GXS_FIFO;
    DMA_CR(0) = DMA_FIFO | DMA_IRQ_REQ | sGxs.segment[i].count;
}

#define NDS_GXS_LINES 263u
#define NDS_GXS_BLANK_LINE 192u
/* A line in the system's ticks of 64 cycles (33.3). */
#define NDS_GXS_LINE_TICKS 34u

/* THE SWAP WAITS FOR THE SCREEN. The last command of a frame, SWAP_BUFFERS, has the
 * engine change over at the next retrace: so GBATEK says, and so does every emulator. A
 * chain starts right behind a retrace, and a short one, as in a match's first hundred
 * pictures, ends in the same blank, where the engine has just changed over; the next ones
 * end on line 214, where it begins to draw. The owner's DS showed black lines in a match's
 * first seconds until it no longer got the command there (2026-12-23; no emulator shows
 * them): the command is no part of the chain, but goes out when the screen's first line is
 * drawn, or behind a chain that ends later. Nothing waits for it but the next retrace: the
 * buffer and the lists are free when the chain has ended. */
volatile uint32_t gNdsGxsSwapLate __attribute__((used, section(".data"))) = 1u;
/* Two that take turns: the system clears a task after its call, and one that had started
 * itself again in there would be called at address 0 (calico's _tickTaskIsr). */
static TickTask sGxsSwapTask[2];
static uint32_t sGxsSwapTurn;
static uint32_t sGxsSwapTimed;

static void ndsGxsSwapTimer(TickTask *task);

/* In an interrupt, or with them held. */
static void ndsGxsSwap(void)
{
    const uint32_t line = REG_VCOUNT;

    if ((sGxs.swap == 0u) || (sGxs.sending != 0u) || (sGxsHeld != 0u))
    {
        /* (Held: somebody is at the engine's ports, and ndsGxsRelease comes here.) */
        return;
    }
    if ((line >= NDS_GXS_BLANK_LINE) && (line < NDS_GXS_LINES) &&
        (gNdsGxsSwapLate != 0u))
    {
        if (sGxsSwapTimed == 0u)
        {
            sGxsSwapTimed = 1u;
            sGxsSwapTurn ^= 1u;
            tickTaskStart(&sGxsSwapTask[sGxsSwapTurn], ndsGxsSwapTimer,
                          (NDS_GXS_LINES - line) * NDS_GXS_LINE_TICKS, 0u);
        }
        return;
    }
    if (NDS_GX_QUEUED(GFX_STATUS) > 250u)
    {
        /* Far behind, or stopped: the next retrace asks again (ndsGxsOverdue). */
        return;
    }
    *NDS_GXS_FIFO = NDS_GX_CMD_SWAP;
    *NDS_GXS_FIFO = GL_TRANS_MANUALSORT;
    /* (See ndsPlatformEndFrame's flush.) */
    *NDS_GXS_FIFO = NDS_GX_CMD_SPE_EMI;
    *NDS_GXS_FIFO = 0u;
    sGxs.swap = 0u;
}

static void ndsGxsSwapTimer(TickTask *task)
{
    (void)task;
    sGxsSwapTimed = 0u;
    ndsGxsSwap();
}

void ndsGxsAwaitScreen(void)
{
    if (gNdsGxsSwapLate != 0u)
    {
        while (REG_VCOUNT >= NDS_GXS_BLANK_LINE)
        {
        }
    }
}

void ndsGxsRecordSwap(void)
{
    sGxs.swap_after = 1u;
}

/* Lab, and the playtest ROM's switch: 1 keeps the chains apart from the time in which the
 * engine draws ahead, from line 214 until the screen reads its first line. No transfer
 * begins then, and a chain that has not ended goes on behind it. */
#define NDS_GXS_REST_LINE 213u
volatile uint32_t gNdsGxsRest __attribute__((used));
static TickTask sGxsRestTask;

static void ndsGxsRestOver(TickTask *task)
{
    (void)task;
    if ((sGxs.sending != 0u) && (sGxs.next < sGxs.count))
    {
        ndsGxsTransfer(sGxs.next);
    }
}

static void ndsGxsStart(uint32_t i)
{
    const uint32_t line = REG_VCOUNT;

    if ((line >= NDS_GXS_REST_LINE) && (line < NDS_GXS_LINES) &&
        (gNdsGxsRest != 0u))
    {
        gNdsGxsRests++;
        tickTaskStart(&sGxsRestTask, ndsGxsRestOver,
                      (NDS_GXS_LINES - line) * NDS_GXS_LINE_TICKS, 0u);
        return;
    }
    ndsGxsTransfer(i);
}

/* A transfer has ended: the next one. */
static void ndsGxsInterrupt(void)
{
    if (sGxs.sending != 0u)
    {
        const uint32_t i = sGxs.next + 1u;

        sGxs.next = i;
        if (i < sGxs.count)
        {
            ndsGxsStart(i);
        }
        else
        {
            sGxs.ticks = cpuGetTiming() - sGxs.started;
            sGxs.sending = 0u;
            ndsGxsSwap();
        }
    }
}

void ndsGxsSetBuffer(uint32_t *words, uint32_t count)
{
    ndsGxsWaitSent();
    sGxs.base = NULL;
    sGxs.words = 0u;
    if ((words == NULL) || (count < (4u * NDS_GXS_SLACK)))
    {
        return;
    }
    /* Only ever written: a store that misses the cache goes to memory, and none
     * of its lines comes in again. */
    DC_FlushRange(words, count * sizeof(uint32_t));
    sGxs.base = words;
    sGxs.words = count;
    if (sGxs.irq_ready == 0u)
    {
        irqSet(IRQ_DMA0, ndsGxsInterrupt);
        sGxs.irq_ready = 1u;
    }
    irqEnable(IRQ_DMA0);
}

void ndsGxsShrinkBuffer(uint32_t count)
{
    if (count < sGxs.words)
    {
        sGxs.words = count;
        if (gNdsGxs.step != 0u)
        {
            gNdsGxs.limit = sGxs.base + count - NDS_GXS_SLACK;
        }
    }
}

uint32_t ndsGxsHasBuffer(void)
{
    return (sGxs.base != NULL) ? 1u : 0u;
}

uint32_t ndsGxsRecording(void)
{
    return (gNdsGxs.step != 0u) ? 1u : 0u;
}

uint32_t ndsGxsIsDirect(void)
{
    return (gNdsGxs.at == NDS_GXS_FIFO) ? 1u : 0u;
}

static void ndsGxsReset(void)
{
    sGxs.swap_after = 0u;
    sGxs.count = 0u;
    sGxs.open = sGxs.base;
    gNdsGxs.at = sGxs.base;
}

void ndsGxsRecordBegin(uint32_t behind)
{
    if ((sGxs.base == NULL) || (gNdsGxs.step != 0u))
    {
        return;
    }
    ndsGxsWaitSent();
    /* Something outside a queued frame may have a transfer of its own under
     * way: it ends before the first segment starts. */
    NDS_GX_DMA0_WAIT(9u);
    if (behind == 0u)
    {
        sGxs.control = ndsGxsControl();
        sGxs.alpha_ref = (sGxsAlphaKept != 0u) ? sGxsOwnAlphaRef :
            GFX_ALPHA_TEST;
    }
    if (sGxsStray != NDS_GXS_NO_STRAY)
    {
        sGxsStray = NDS_GXS_NO_STRAY;
        gNdsGxsCount[7]++;
    }
    ndsGxsReset();
    gNdsGxs.limit = sGxs.base + sGxs.words - NDS_GXS_SLACK;
    gNdsGxs.step = sizeof(uint32_t);
    sGxs.serial++;
    gNdsGxsCount[0]++;
}

uint32_t ndsGxsSerial(void)
{
    return sGxs.serial;
}

/* The loose words since the last named list become a segment. */
static void ndsGxsCloseRun(void)
{
    const uint32_t count = (uint32_t)(gNdsGxs.at - sGxs.open);

    if (count != 0u)
    {
        sGxs.segment[sGxs.count].words = (const uint32_t *)sGxs.open;
        sGxs.segment[sGxs.count].count = count;
        sGxs.count++;
        sGxs.open = gNdsGxs.at;
    }
}

void ndsGxsRecordEnd(void)
{
    if (gNdsGxs.step == 0u)
    {
        return;
    }
    ndsGxsCloseRun();
#if NDS_TICK_HUD
    {
        const uint32_t words = (uint32_t)(gNdsGxs.at - sGxs.base);

        gNdsGxsFrameWords = words | (sGxs.count << 16);

        gNdsGxsCount[1] += words;
        gNdsGxsCount[2] = (words > gNdsGxsCount[2]) ? words : gNdsGxsCount[2];
        gNdsGxsCount[3] += sGxs.count;
        gNdsGxsCount[4] = (sGxs.count > gNdsGxsCount[4]) ? sGxs.count :
            gNdsGxsCount[4];
    }
#endif
    gNdsGxs.step = 0u;
    gNdsGxs.at = &sGxsStray;
    gNdsGxs.limit = NDS_GXS_DIRECT_LIMIT;
}

void ndsGxsDirect(void)
{
    if (gNdsGxs.step == 0u)
    {
        ndsGxsWaitSwap();
        /* One look a picture whatever it draws: without a list, a texture or a corner
         * nobody else takes one, and what such pictures write adds up (the credits begin
         * with a hundred and forty). */
        gNdsGxs.at = (ndsGxsLook(NDS_GXS_HALF) != 0u) ? NDS_GXS_FIFO : &sGxsStray;
    }
}

void ndsGxsLoseFrame(void)
{
    if (gNdsGxs.at == NDS_GXS_FIFO)
    {
        gNdsGxs.at = &sGxsStray;
    }
}

uint32_t ndsGxsLook(uint32_t most)
{
    uint32_t start;

    if (gNdsGxEngineOff != 0u)
    {
        return 0u;
    }
    if (NDS_GX_QUEUED(GFX_STATUS) <= most)
    {
        return 1u;
    }
    start = (uint32_t)tickGetCount();
    while (NDS_GX_QUEUED(GFX_STATUS) > most)
    {
        if (((uint32_t)tickGetCount() - start) >= NDS_GX_ENGINE_PATIENCE)
        {
            ndsGxEngineStopped(NDS_GX_SITE_LOOK);
            break;
        }
    }
    return gNdsGxEngineOff ^ 1u;
}

void ndsGxsSend(void)
{
    if (sGxs.count == 0u)
    {
        return;
    }
    if (sGxsHeld != 0u)
    {
        sGxsDue = 1u;
        return;
    }
    if (gNdsGxEngineOff != 0u)
    {
        /* Nobody takes it: the frame has been sent, and its swap carried out. */
        sGxs.swap_after = 0u;
        return;
    }
    /* The buffer's last words may still be in the write buffer. */
    armDrainWriteBuffer();
    sGxs.next = 0u;
    sGxs.seen = 0u;
    sGxs.stuck = 0u;
    sGxs.started = cpuGetTiming();
    sGxs.swap = sGxs.swap_after;
    sGxs.swap_after = 0u;
    sGxs.sending = 1u;
    ndsGxsStart(0u);
}

uint32_t ndsGxsSendTicks(void)
{
    return sGxs.ticks;
}

void ndsGxsOverdue(void)
{
    const uint32_t next = sGxs.next;
    const uint32_t vblank = ndsPlatformVBlankCount();

    /* (The present thread asks, and so does a thread that waits: a retrace
     * counts once.) */
    if (vblank == sGxs.looked)
    {
        return;
    }
    sGxs.looked = vblank;
    if (next != sGxs.seen)
    {
        sGxs.seen = next;
        sGxs.stuck = 0u;
    }
    else if (++sGxs.stuck > 10u)
    {
        tickTaskStop(&sGxsRestTask);
        tickTaskStop(&sGxsSwapTask[0]);
        tickTaskStop(&sGxsSwapTask[1]);
        sGxsSwapTimed = 0u;
        sGxs.sending = 0u;
        sGxs.swap = 0u;
        ndsGxEngineStopped(NDS_GX_SITE_CHAIN);
    }
    else if (sGxs.sending == 0u)
    {
        /* Its swap found no room. */
        const IrqState st = irqLock();

        ndsGxsSwap();
        irqUnlock(st);
    }
}

uint32_t ndsGxsSending(void)
{
    return sGxs.sending | sGxsDue;
}

uint32_t ndsGxsUnswapped(void)
{
    return sGxs.sending | sGxs.swap | sGxsDue;
}

void ndsGxsWaitSent(void)
{
    uint32_t vblank = ndsPlatformVBlankCount();

    while (sGxs.sending != 0u)
    {
        /* (A transfer waits while the engine waits for the swap: up to a
         * frame. The interrupts run meanwhile.) */
        threadIrqWait(false, IRQ_DMA0 | IRQ_VBLANK);
        if (vblank != ndsPlatformVBlankCount())
        {
            vblank = ndsPlatformVBlankCount();
            ndsGxsOverdue();
        }
    }
}

/* ... and for its swap: what comes next goes to the engine behind it. */
static void ndsGxsWaitSwap(void)
{
    const uint32_t vblank = ndsPlatformVBlankCount();

    ndsGxsWaitSent();
    while ((sGxs.swap != 0u) && ((ndsPlatformVBlankCount() - vblank) < 4u))
    {
    }
}

void ndsGxsHold(void)
{
    /* First, or the next chain could start between the wait and this. */
    sGxsHeld++;
    ndsGxsWaitSent();
    NDS_GX_DMA0_WAIT(9u);
    /* (libnds's words are a few.) */
    (void)ndsGxsLook(224u);
}

void ndsGxsRelease(void)
{
    const IrqState st = irqLock();

    if (--sGxsHeld == 0u)
    {
        if (sGxsDue != 0u)
        {
            sGxsDue = 0u;
            ndsGxsSend();
        }
        else
        {
            ndsGxsSwap();
        }
    }
    irqUnlock(st);
}

void ndsGxsFlush(void)
{
    if (gNdsGxs.step == 0u)
    {
        return;
    }
    ndsGxsRecordEnd();
    ndsGxsWaitSwap();
    ndsGxsSend();
    ndsGxsDirect();
    GFX_CONTROL = (uint16_t)(sGxs.control & ~((1u << 12) | (1u << 13)));
    GFX_ALPHA_TEST = (uint16_t)sGxs.alpha_ref;
}

/* Between two looks a direct frame's corners write forty words and what is set between
 * them: that fits the half of the queue which a look finds free. */
#define NDS_GXS_CORNERS 8u

static void ndsGxsLookSometimes(void)
{
    static uint32_t corners;

    if ((++corners % NDS_GXS_CORNERS) == 0u)
    {
        (void)ndsGxsLook(NDS_GXS_HALF);
    }
}

void ndsGxsSpill(void)
{
    if (gNdsGxs.step == 0u)
    {
        ndsGxsLookSometimes();
        return;
    }
    ndsGxsCloseRun();
    /* The frame before is shown first: the engine stands still until its swap,
     * and whoever commits it looks for a chain that has ended. */
    ndsPlatformQueueAwaitShown();
    ndsGxsSend();
    ndsGxsWaitSent();
    ndsGxsReset();
    gNdsGxsCount[5]++;
}

void ndsGxsWords(uint32_t command, const uint32_t *words, uint32_t count)
{
    const uint32_t step = gNdsGxs.step;
    volatile uint32_t *p = gNdsGxs.at;
    uint32_t i;

    *p = command;
    p = ndsGxsNext(p, step);
    for (i = 0u; i < count; i++)
    {
        *p = words[i];
        p = ndsGxsNext(p, step);
    }
    gNdsGxs.at = p;
}

/* Eight words at a time: a word by itself took 14 ticks, most of them spent on the
 * way to memory (2026-12-23). */
static uint32_t *__attribute__((noinline, target("arm")))
ndsGxsBurst(uint32_t *to, const uint32_t *from, uint32_t count)
{
    __asm__ volatile(
        "    subs    %2, %2, #8\n"
        "    blo     2f\n"
        "1:  ldmia   %1!, {r3-r9, r12}\n"
        "    subs    %2, %2, #8\n"
        "    stmia   %0!, {r3-r9, r12}\n"
        "    bhs     1b\n"
        "2:  adds    %2, %2, #8\n"
        "    beq     4f\n"
        "3:  ldr     r3, [%1], #4\n"
        "    subs    %2, %2, #1\n"
        "    str     r3, [%0], #4\n"
        "    bne     3b\n"
        "4:\n"
        : "+r"(to), "+r"(from), "+r"(count)
        :
        : "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r12", "cc", "memory");
    return to;
}

void ndsGxsCopy(const uint32_t *words, uint32_t count)
{
    const uint32_t step = gNdsGxs.step;

    while (count != 0u)
    {
        uint32_t n = count;
        volatile uint32_t *p;

        if (step != 0u)
        {
            uint32_t room;

            if (gNdsGxs.at + ((n < 1024u) ? n : 1024u) > gNdsGxs.limit)
            {
                ndsGxsSpill();
            }
            room = (uint32_t)(gNdsGxs.limit - gNdsGxs.at);
            n = (n < room) ? n : room;
        }
        else
        {
            (void)ndsGxsLook(NDS_GXS_HALF);
            n = (n < 96u) ? n : 96u;
        }
        p = gNdsGxs.at;
        count -= n;
        if (step == sizeof(uint32_t))
        {
            gNdsGxs.at = ndsGxsBurst((uint32_t *)p, words, n);
            words += n;
            continue;
        }
        while (n-- != 0u)
        {
            *p = *words++;
            p = ndsGxsNext(p, step);
        }
        gNdsGxs.at = p;
    }
}

void ndsGxsCall(const uint32_t *words, uint32_t count)
{
    if (count == 0u)
    {
        return;
    }
    if (gNdsGxs.at == &sGxsStray)
    {
        sGxsStray = words[0];       /* between two frames: nowhere */
        return;
    }
    if (gNdsGxs.step == 0u)
    {
        if ((DMA_CR(0) & DMA_BUSY) != 0u)
        {
            ndsGxDma0WaitSlow(6u);
            if (gNdsGxs.at != NDS_GXS_FIFO)
            {
                return;
            }
        }
        armDrainWriteBuffer();
        DMA_SRC(0) = (uint32_t)(uintptr_t)words;
        DMA_DEST(0) = (uint32_t)(uintptr_t)NDS_GXS_FIFO;
        DMA_CR(0) = DMA_FIFO | count;
        return;
    }
    /* Room for this one, the run before it and the frame's last. */
    if (sGxs.count + 3u > NDS_GXS_SEGMENTS)
    {
        ndsGxsSpill();
    }
    ndsGxsCloseRun();
    if ((sGxs.count != 0u) &&
        (sGxs.segment[sGxs.count - 1u].words +
             sGxs.segment[sGxs.count - 1u].count == words))
    {
        /* It goes on where the last one ended: one transfer. */
        sGxs.segment[sGxs.count - 1u].count += count;
        return;
    }
    sGxs.segment[sGxs.count].words = words;
    sGxs.segment[sGxs.count].count = count;
    sGxs.count++;
}

void ndsGxsKeep(const uint32_t *words, uint32_t count)
{
    uint32_t i;

    if (gNdsGxs.step == 0u)
    {
        return;
    }
    for (i = 0u; i < sGxs.count; i++)
    {
        const uint32_t *const at = sGxs.segment[i].words;

        if ((at < words + count) && (at + sGxs.segment[i].count > words))
        {
            /* Sent now, with all before it: the list is free again. */
            ndsGxsSpill();
            gNdsGxsCount[6]++;
            return;
        }
    }
}

uint32_t ndsGxsControl(void)
{
    return (gNdsGxs.step != 0u) ? sGxs.control :
        ((sGxsAlphaKept != 0u) ? sGxsOwnControl : GFX_CONTROL);
}

void ndsGxsSetControl(uint32_t control)
{
    /* Bits 12 and 13 are the engine's faults, cleared by writing them. */
    control &= ~((1u << 12) | (1u << 13));
    if (gNdsGxs.step != 0u)
    {
        sGxs.control = control;
    }
    else
    {
        if (sGxsAlphaKept != 0u)
        {
            sGxsOwnControl = control;
            control |= GL_ALPHA_TEST;
        }
        GFX_CONTROL = (uint16_t)control;
    }
}

void ndsGxsSetAlphaRef(uint32_t reference)
{
    if (gNdsGxs.step != 0u)
    {
        sGxs.alpha_ref = reference;
    }
    else
    {
        sGxsOwnAlphaRef = reference;
        if (sGxsAlphaKept == 0u)
        {
            GFX_ALPHA_TEST = (uint16_t)reference;
        }
    }
}

void ndsGxsKeepAlphaTest(uint32_t reference)
{
    const uint32_t own = (sGxsAlphaKept != 0u) ? sGxsOwnControl :
        (GFX_CONTROL & ~((1u << 12) | (1u << 13)));

    if ((reference | sGxsAlphaKept) == 0u)
    {
        return;
    }
    sGxsAlphaKept = reference;
    sGxsOwnControl = own;
    GFX_CONTROL = (uint16_t)(own | ((reference != 0u) ? GL_ALPHA_TEST : 0u));
    GFX_ALPHA_TEST = (uint16_t)((reference != 0u) ? reference : sGxsOwnAlphaRef);
}

void ndsGxsRecordedControl(uint32_t *control, uint32_t *alpha_ref)
{
    *control = sGxs.control;
    *alpha_ref = sGxs.alpha_ref;
}

#endif /* ARM9 */
