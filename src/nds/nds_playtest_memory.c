/* What this console's memories take, asked once at the start, for a playtest ROM's
 * lower screen (the MEM row, src/port/taskman_seam_battle_host.c): a photo of the
 * pause screen then says how far the emulator's rules hold. In tenths of a tick a
 * cache line of 32 bytes, main memory and shared WRAM:
 *   code   beyond running it from the cache
 *   data   until its first word is there, with the loop that asks for it */
#include <nds.h>
#include <calico/arm/mpu.h>
#include <string.h>

#include <nds/nds_arm9_wram.h>
#include <nds/nds_cold.h>
#include <nds/nds_platform.h>
#include <sys/video.h>

#if NDS_PLAYTEST_LINES
u32 gNdsPlaytestMemory[4];

/* 64 lines, one a set of the instruction cache, of `mov r0, r0`, and a return. */
#define NDS_PLAYTEST_CODE_LINES 64u
#define NDS_PLAYTEST_CODE_ROUNDS 16u
#define NDS_PLAYTEST_DATA_LINES 1024u

static NDS_COLD u32 ndsPlaytestTenths(u32 ticks, u32 lines)
{
    return ((ticks * 10u) + (lines >> 1)) / lines;
}

static u32 __attribute__((cold, noinline, target("arm")))
ndsPlaytestCodeLine(u32 *at)
{
    void (*const run)(void) = (void (*)(void))at;
    u32 start;
    u32 cold;
    u32 i;

    for (i = 0u; i < (NDS_PLAYTEST_CODE_LINES * 8u) - 1u; i++)
    {
        at[i] = 0xe1a00000u;
    }
    at[i] = 0xe12fff1eu;
    DC_FlushRange(at, NDS_PLAYTEST_CODE_LINES * 32u);
    start = cpuGetTiming();
    for (i = 0u; i < NDS_PLAYTEST_CODE_ROUNDS; i++)
    {
        IC_InvalidateAll();
        run();
    }
    cold = cpuGetTiming() - start;
    start = cpuGetTiming();
    for (i = 0u; i < NDS_PLAYTEST_CODE_ROUNDS; i++)
    {
        run();
    }
    return ndsPlaytestTenths(cold - (cpuGetTiming() - start),
                             NDS_PLAYTEST_CODE_LINES * NDS_PLAYTEST_CODE_ROUNDS);
}

static u32 __attribute__((cold, noinline, target("arm")))
ndsPlaytestDataLine(const u32 *at)
{
    u32 lines = NDS_PLAYTEST_DATA_LINES;
    u32 start;
    u32 word;

    DC_FlushAll();
    start = cpuGetTiming();
    do
    {
        __asm__ volatile("ldr %0, [%1], #32" : "=r"(word), "+r"(at));
    }
    while (--lines != 0u);
    (void)word;
    return ndsPlaytestTenths(cpuGetTiming() - start, NDS_PLAYTEST_DATA_LINES);
}

/* Before anything lives in WRAM or in the frame buffers. */
NDS_COLD void ndsPlaytestMemoryMeasure(void)
{
    u32 *const main_code = (u32 *)(((uintptr_t)gSYFramebufferSets + 31u) & ~(uintptr_t)31u);
    u32 *const wram_code = (u32 *)NDS_ARM9_WRAM_BASE;
    const IrqState st = irqLock();
    u32 round;
    u32 i;

    armMpuSetRegionCodePerm(3, CP15_PU_PERM_RW);
    armMpuSetRegionICacheEnable(3, true);
    memset(gNdsPlaytestMemory, 0xff, sizeof(gNdsPlaytestMemory));
    for (round = 0u; round < 4u; round++)
    {
        const u32 took[4] = {
            ndsPlaytestCodeLine(main_code), ndsPlaytestCodeLine(wram_code),
            ndsPlaytestDataLine((const u32 *)0x02100000u),
            ndsPlaytestDataLine((const u32 *)NDS_ARM9_WRAM_BASE)
        };

        for (i = 0u; i < 4u; i++)
        {
            gNdsPlaytestMemory[i] = (took[i] < gNdsPlaytestMemory[i]) ? took[i] :
                gNdsPlaytestMemory[i];
        }
    }
    armMpuSetRegionICacheEnable(3, false);
    armMpuSetRegionCodePerm(3, CP15_PU_PERM_NONE);
    memset(main_code, 0, NDS_PLAYTEST_CODE_LINES * 32u);
    memset(wram_code, 0, NDS_PLAYTEST_CODE_LINES * 32u);
    DC_FlushAll();
    IC_InvalidateAll();
    irqUnlock(st);
}
#endif
