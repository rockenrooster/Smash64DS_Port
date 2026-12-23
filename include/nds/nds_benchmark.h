#ifndef NDS_BENCHMARK_H
#define NDS_BENCHMARK_H

/* The benchmark ROM (scripts/tools/build_benchmark_rom.ps1): the gate ROM's four
 * CPU players in one fixed match, at automatic pacing, and after so many frames
 * its numbers on the lower screen, for a photo. The emulator every measurement of
 * the port comes from can be held against a console that way. */

#include <PR/ultratypes.h>

#if defined(NDS_BENCHMARK) && NDS_BENCHMARK
/* Before the match: what the memories cost. */
void ndsBenchmarkMemories(void);
/* A frame was swapped in after `interval` VBlanks, before GO or later. */
void ndsBenchmarkShown(u32 interval, u32 after_go);
/* A frame is made; its buckets stand (nds_startup_hud.h). */
void ndsBenchmarkFrame(u32 frames);
#endif

#endif
