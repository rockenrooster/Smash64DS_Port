#ifndef NDS_CPU_PROFILE_H
#define NDS_CPU_PROFILE_H

/* The CPU census instrument (the cycle profiler's window; "Task 37").
 *
 * The repo-owned melonDS build carries a host-side ARM9 performance profiler
 * that attributes emulated cycles per program counter, including cache fills,
 * cache streaming, write-buffer drains, bus waits, interlocks, and pipeline
 * refills. It is driven entirely from the host environment
 * (MELONDS_ARM9_PROFILE_CSV=<path>) and needs no cooperation from the ROM to
 * collect, but it accumulates from reset -- so a plain run mixes several
 * seconds of boot, title, and menu traversal into the battle-loop numbers.
 *
 * The profiler exposes a control channel through the ARM946E-S Trace Process ID
 * register (CP15 c13,c0,1). Writes whose high halfword is 0x4D50 are consumed as
 * profiler commands. This header implements only that protocol: the constants
 * are the emulator's published interface, not vendored emulator code.
 *
 * On retail hardware these are ordinary CP15 writes. They cost a few cycles and
 * produce no output, so one ROM is valid on both, but nothing in a shipping
 * configuration should be paying for them: NDS_CPU_PROFILE stays 0 in every
 * published target and compiles to nothing at all.
 *
 * Window: reset the profiler at gNdsCpuProfileStart presented frames --
 * far enough in that the scene has settled -- and dump the CSV
 * gNdsCpuProfileFrames later. The dump is applied at the next instruction
 * boundary and does not stop the run. Both words start at the build's
 * NDS_CPU_PROFILE_START / _FRAMES and can be poked at boot, so one profiling
 * ROM serves any window (scripts/tools/calltree.py).
 */

#ifndef NDS_CPU_PROFILE
#define NDS_CPU_PROFILE 0
#endif

#if NDS_CPU_PROFILE

#ifndef NDS_CPU_PROFILE_START
#define NDS_CPU_PROFILE_START 438u
#endif

#ifndef NDS_CPU_PROFILE_FRAMES
#define NDS_CPU_PROFILE_FRAMES 128u
#endif

#define NDS_CPU_PROFILE_MARKER_MAGIC 0x4D500000u
#define NDS_CPU_PROFILE_MARKER_DUMP  0x4D50FFFDu
#define NDS_CPU_PROFILE_MARKER_RESET 0x4D50FFFEu

/* src/port/taskman_seam_battle_host.c */
extern volatile unsigned int gNdsCpuProfileStart;
extern volatile unsigned int gNdsCpuProfileFrames;

/* MCR is an ARM-mode instruction; the battle seam compiles to Thumb, so this
 * one function is forced to ARM and kept out of line. The interworking call is
 * paid twice per profiling run, on the two frames that open and close the
 * window, and never in a shipping build.
 *
 * Deliberately typed in plain unsigned int rather than u32 so the header has no
 * dependency on the port's type headers and can be included anywhere. */
__attribute__((noinline, target("arm")))
static void ndsCpuProfileWriteMarker(unsigned int value)
{
    __asm__ volatile("mcr p15, 0, %0, c13, c0, 1" : : "r"(value) : "memory");
}

/* Any marker value below the three reserved commands selects a profiler region,
 * and the emulator keys its accumulators on it, so numbering the regions by
 * frame makes the host ledger per-frame comparable with the ROM's own tick-HUD
 * ring. That comparison is the whole point: window totals can hide an error
 * that over-counts on clean frames and under-counts on the tail, and the tail
 * is where PROJECT_GOAL.md's P95 gate is decided. Costs one extra CP15 write
 * per frame, inside the window, in profile builds only. */
#ifndef NDS_CPU_PROFILE_PER_FRAME_REGION
#define NDS_CPU_PROFILE_PER_FRAME_REGION 0
#endif

#if NDS_CPU_PROFILE_PER_FRAME_REGION
/* Region ids run 1..FRAMES so that 0 keeps meaning "outside the window". */
#if (NDS_CPU_PROFILE_FRAMES + 1u) >= 0xFFFDu
#error "NDS_CPU_PROFILE_FRAMES would collide with the reserved marker commands"
#endif
#endif

/* Which loop drives the window. The battle path counts presented frames; the VS
 * Results loop carries no such counter -- it never increments
 * gNdsBattlePlayablePacingPresentedFrames -- so profiling Results needs its own
 * tick site keyed on sMNVSResultsTotalTimeTics, and the battle one must go quiet
 * or it would RESET at battle frame START and DUMP long before Results is
 * reached. Exactly one of the two is live in any build. */

/* Called once per presented battle iteration, after the frame counter has
 * advanced. Opens the census window on one frame and closes it on one frame;
 * every other frame costs a compare.
 *
 * The region write trails the frame it names: setting region r at the end of
 * iteration START+r-1 means iteration START+r is what accumulates into r. */
static inline void ndsCpuProfileFrameTick(unsigned int presented_frames)
{
    const unsigned int start = gNdsCpuProfileStart;
    const unsigned int frames = gNdsCpuProfileFrames;

    if (presented_frames == start) {
        ndsCpuProfileWriteMarker(NDS_CPU_PROFILE_MARKER_RESET);
    } else if (presented_frames == (start + frames)) {
        ndsCpuProfileWriteMarker(NDS_CPU_PROFILE_MARKER_DUMP);
        return;
    }
#if NDS_CPU_PROFILE_PER_FRAME_REGION
    if ((presented_frames >= start) && (presented_frames < (start + frames))) {
        ndsCpuProfileWriteMarker(
            NDS_CPU_PROFILE_MARKER_MAGIC + (presented_frames - start) + 1u);
    }
#endif
}

#define NDS_CPU_PROFILE_FRAME_TICK(frames) \
    ndsCpuProfileFrameTick((unsigned int)(frames))

#else

#define NDS_CPU_PROFILE_FRAME_TICK(frames) ((void)0)

#endif /* NDS_CPU_PROFILE */

#endif /* NDS_CPU_PROFILE_H */
