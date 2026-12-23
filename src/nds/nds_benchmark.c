/* The benchmark ROM's numbers (include/nds/nds_benchmark.h). */
#include <nds.h>

#include <nds/nds_audio_storage.h>
#include <nds/nds_benchmark.h>
#include <nds/nds_gx_stream.h>
#include <nds/nds_net_ui.h>
#include <nds/nds_startup_hud.h>

#define NDS_BENCHMARK_FRAMES 3400u
/* Curves of ticks in steps of 4,096. */
#define NDS_BENCHMARK_STEP 12u
#define NDS_BENCHMARK_STEPS 448u

typedef struct NDSBenchmarkCurve
{
    u16 frames[NDS_BENCHMARK_STEPS];
    u32 count;
    u32 most;
} NDSBenchmarkCurve;

const NdsAudioStorageHealth *ndsAudioStorageHealth(void);
extern volatile u32 gNdsAnimCacheMisses;
extern volatile u32 gNdsAudioStorageWaitTicks64;

static NDSBenchmarkCurve sWork;     /* the CPU's, for a frame */
static NDSBenchmarkCurve sLogic;    /* of it the game's logic */
static NDSBenchmarkCurve sEngine;   /* the 3D engine's, for a frame's list */
static u32 sShown[2];
static u32 sLate[2];
static u32 sTicks;                  /* the game's, up to so many ... */
static u32 sSum;                    /* ... every state in one word */
/* The match's own, from its start to those ticks. */
static u32 sCardWait;
static u32 sClips;

/* Tenths of a tick. */
static struct
{
    u32 code;       /* a line of code from main memory, beyond running it */
    u32 data;       /* a line of data, until its first word is there */
    u32 whole;      /* until all eight are */
    u32 wram;       /* the same from shared WRAM */
    u32 store;      /* a word into main memory, past the cache */
    u32 dma;        /* a line copied within main memory by DMA 3 */
} sMemory;

/* 64 lines of eight instructions that do nothing: one a set of the cache, whose
 * four ways share one counter, so that a second run finds them all. */
#define NDS_BENCHMARK_STRAIGHT 64u
void ndsBenchmarkStraight(void);
__asm__(
    "    .pushsection .text.ndsBenchmarkStraight,\"ax\",%progbits\n"
    "    .arm\n"
    "    .balign 32\n"
    "    .global ndsBenchmarkStraight\n"
    "    .type ndsBenchmarkStraight, %function\n"
    "ndsBenchmarkStraight:\n"
    "    .rept 511\n"
    "    mov   r0, r0\n"
    "    .endr\n"
    "    bx    lr\n"
    "    .size ndsBenchmarkStraight, .-ndsBenchmarkStraight\n"
    "    .popsection\n");

static u32 sPad[2][1024] __attribute__((aligned(32)));

static u32 __attribute__((noinline, target("arm")))
ndsBenchmarkRead(const u32 *at, u32 lines, u32 whole)
{
    const u32 start = cpuGetTiming();
    u32 word;

    if (whole == 0u)
    {
        do
        {
            __asm__ volatile("ldr %0, [%1], #32" : "=r"(word), "+r"(at));
        } while (--lines != 0u);
    }
    else
    {
        do
        {
            __asm__ volatile("ldr %0, [%1], #32\n\tldr %0, [%1, #-4]"
                             : "=&r"(word), "+r"(at));
        } while (--lines != 0u);
    }
    (void)word;
    return cpuGetTiming() - start;
}

static u32 __attribute__((noinline, target("arm")))
ndsBenchmarkStore(u32 *at, u32 lines)
{
    const u32 start = cpuGetTiming();

    do
    {
        __asm__ volatile("str %1, [%0], #32" : "+r"(at) : "r"(lines));
    } while (--lines != 0u);
    armDrainWriteBuffer();
    return cpuGetTiming() - start;
}

static u32 ndsBenchmarkRun(void)
{
    const u32 start = cpuGetTiming();

    ndsBenchmarkStraight();
    return cpuGetTiming() - start;
}

static void ndsBenchmarkLeast(u32 *least, u32 ticks, u32 lines)
{
    const u32 tenths = ((ticks * 10u) + (lines >> 1)) / lines;

    *least = (tenths < *least) ? tenths : *least;
}

void ndsBenchmarkMemories(void)
{
    const IrqState st = irqLock();
    u32 round;

    sCardWait = gNdsAudioStorageWaitTicks64;
    sClips = gNdsAnimCacheMisses;
    memset(&sMemory, 0xff, sizeof(sMemory));
    for (round = 0u; round < 4u; round++)
    {
        u32 first;
        u32 start;

        IC_InvalidateAll();
        first = ndsBenchmarkRun();
        ndsBenchmarkLeast(&sMemory.code, first - ndsBenchmarkRun(),
                          NDS_BENCHMARK_STRAIGHT);
        DC_FlushAll();
        ndsBenchmarkLeast(&sMemory.data,
            ndsBenchmarkRead((const u32 *)0x02100000u, 2048u, 0u), 2048u);
        DC_FlushAll();
        ndsBenchmarkLeast(&sMemory.whole,
            ndsBenchmarkRead((const u32 *)0x02100000u, 2048u, 1u), 2048u);
        DC_FlushAll();
        ndsBenchmarkLeast(&sMemory.wram,
            ndsBenchmarkRead((const u32 *)0x03000000u, 1024u, 0u), 1024u);
        DC_FlushAll();
        ndsBenchmarkLeast(&sMemory.store, ndsBenchmarkStore(sPad[0], 128u),
                          128u);
        start = cpuGetTiming();
        dmaCopyWords(3, sPad[0], sPad[1], sizeof(sPad[0]));
        ndsBenchmarkLeast(&sMemory.dma, cpuGetTiming() - start, 128u);
        DC_InvalidateRange(sPad[1], sizeof(sPad[1]));
    }
    irqUnlock(st);
}

static void ndsBenchmarkAdd(NDSBenchmarkCurve *curve, u32 ticks)
{
    const u32 step = ticks >> NDS_BENCHMARK_STEP;

    curve->frames[(step < NDS_BENCHMARK_STEPS) ? step :
                      (NDS_BENCHMARK_STEPS - 1u)]++;
    curve->count++;
    curve->most = (ticks > curve->most) ? ticks : curve->most;
}

/* So many of a hundred frames take no longer; in thousands of ticks. */
static u32 ndsBenchmarkAt(const NDSBenchmarkCurve *curve, u32 percent)
{
    u32 left = ((curve->count * percent) + 99u) / 100u;
    u32 step = 0u;

    while ((step < NDS_BENCHMARK_STEPS - 1u) && (curve->frames[step] < left))
    {
        left -= curve->frames[step++];
    }
    return (((step << NDS_BENCHMARK_STEP) +
             (1u << (NDS_BENCHMARK_STEP - 1u))) + 500u) / 1000u;
}

static void ndsBenchmarkLine(u32 row, const char *name,
                             const NDSBenchmarkCurve *curve)
{
    ndsNetUiLine(row, "%-6s%5lu%5lu%5lu%6lu", name,
                 (unsigned long)ndsBenchmarkAt(curve, 50u),
                 (unsigned long)ndsBenchmarkAt(curve, 95u),
                 (unsigned long)ndsBenchmarkAt(curve, 99u),
                 (unsigned long)((curve->most + 500u) / 1000u));
}

static void ndsBenchmarkShow(void)
{
    const NdsAudioStorageHealth *const card = ndsAudioStorageHealth();

    ndsNetUiLine(5u, "BENCHMARK 1   SUM %08lX", (unsigned long)sSum);
    ndsNetUiLine(6u, "LATE %lu OF %lu, %lu BEFORE GO",
                 (unsigned long)sLate[1], (unsigned long)sShown[1],
                 (unsigned long)sLate[0]);
    ndsNetUiLine(8u, "1000 TICKS P50  P95  P99   MAX");
    ndsBenchmarkLine(9u, "CPU", &sWork);
    ndsBenchmarkLine(10u, "LOGIC", &sLogic);
    ndsBenchmarkLine(11u, "3D", &sEngine);
    ndsNetUiLine(13u, "CODE %lu.%lu DATA %lu.%lu ALL %lu.%lu",
                 (unsigned long)(sMemory.code / 10u),
                 (unsigned long)(sMemory.code % 10u),
                 (unsigned long)(sMemory.data / 10u),
                 (unsigned long)(sMemory.data % 10u),
                 (unsigned long)(sMemory.whole / 10u),
                 (unsigned long)(sMemory.whole % 10u));
    ndsNetUiLine(14u, "WRAM %lu.%lu STORE %lu.%lu DMA %lu.%lu",
                 (unsigned long)(sMemory.wram / 10u),
                 (unsigned long)(sMemory.wram % 10u),
                 (unsigned long)(sMemory.store / 10u),
                 (unsigned long)(sMemory.store % 10u),
                 (unsigned long)(sMemory.dma / 10u),
                 (unsigned long)(sMemory.dma % 10u));
    /* (Eighths of a tick of 1.91 us; the wait in units of 64 ticks.) */
    ndsNetUiLine(15u, "CARD %lu+%luUS %luK, %lu CLIPS",
                 (unsigned long)((card->start_ticks8 * 61u) >> 8),
                 (unsigned long)((card->sector_ticks8 * 61u) >> 8),
                 (unsigned long)((sCardWait * 8u) / 125u),
                 (unsigned long)sClips);
}

void ndsBenchmarkShown(u32 interval, u32 after_go)
{
    if (sTicks < NDS_BENCHMARK_FRAMES)
    {
        sShown[after_go]++;
        sLate[after_go] += (interval > 1u) ? 1u : 0u;
    }
}

void ndsBenchmarkFrame(u32 frames)
{
    u32 tick;

    if (sTicks < NDS_BENCHMARK_FRAMES)
    {
        ndsBenchmarkAdd(&sWork, gNdsTickHudBuckets[nNDSTickHudBucketWork]);
        ndsBenchmarkAdd(&sLogic,
                        gNdsTickHudBuckets[nNDSTickHudBucketSourceUpdate]);
        ndsBenchmarkAdd(&sEngine, ndsGxsSendTicks());
        for (tick = 0u; tick < 2u; tick++)
        {
            const u32 state = gNdsTickHudBuckets[
                (tick == 0u) ? nNDSTickHudBucketDigestA :
                               nNDSTickHudBucketDigestB];

            if ((state != 0u) && (sTicks < NDS_BENCHMARK_FRAMES))
            {
                sSum = (sSum ^ state) * 0x01000193u;
                sTicks++;
            }
        }
        if ((sTicks < NDS_BENCHMARK_FRAMES) && ((frames % 600u) == 0u))
        {
            ndsNetUiLine(5u, "BENCHMARK 1   %lu OF %lu",
                         (unsigned long)sTicks,
                         (unsigned long)NDS_BENCHMARK_FRAMES);
        }
        if (sTicks < NDS_BENCHMARK_FRAMES)
        {
            return;
        }
        sCardWait = gNdsAudioStorageWaitTicks64 - sCardWait;
        sClips = gNdsAnimCacheMisses - sClips;
        ndsBenchmarkShow();
    }
    /* The match goes on; what it writes there goes again. */
    if ((frames % 64u) == 0u)
    {
        ndsBenchmarkShow();
    }
}
