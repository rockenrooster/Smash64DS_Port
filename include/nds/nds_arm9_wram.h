#ifndef NDS_ARM9_WRAM_H
#define NDS_ARM9_WRAM_H

/* P2-2p8 (NDS_ARM9_WRAM): ARM9's 32 KB of shared WRAM. src/nds/main.c
 * sets WRAMCNT = 0 and maps it cached at 0x03000000; ARM7 links in its
 * private WRAM (linker/nds_arm7_ds7_arm9wram.ld). Every user here is a
 * scene-lifetime block handed out again after each scene's reset, never a
 * static:
 *
 *   BASE ..        the fighter FTStruct pool (ftManagerAllocFighter)
 *   POSE_BASE ..   the pose fighters' tracks, then their joints and the
 *                  targets they keep (nds_ft_pose.c); the tracks want it at a
 *                  multiple of 256
 *   OBJ_BASE ..    one GObj + one DObj per battle fighter
 *                  (ndsGcDonateFighterObjs)
 *
 * Tried and not taken, 2026-12-24 (work/wram-code): 18 KB of battle code in the
 * pose slots' place, the 60 functions fetched most often of those ITCM has no room
 * for. It runs, the state is the same, and it gains nothing: 700 code lines a frame
 * from here (7.6 ticks each) and not from main RAM (20.1), but the slots' joints
 * and tracks, written as much as read, on the heap: -1.0K ticks a frame at the
 * median and +8.6K at P95 (mixE:1, 1,300 frames, two ticks a frame).
 */
#define NDS_ARM9_WRAM_BASE 0x03000000u
#define NDS_ARM9_WRAM_SIZE 0x8000u

/* Four FTStructs are 12,048 B; a larger pool stays on the heap. */
#define NDS_ARM9_WRAM_FTSTRUCT_POOL_MAX 0x3000u

#define NDS_ARM9_WRAM_POSE_SLOTS 4u
#define NDS_ARM9_WRAM_POSE_SLOT_BYTES 4848u
#define NDS_ARM9_WRAM_POSE_BASE                                                 \
    (NDS_ARM9_WRAM_BASE + NDS_ARM9_WRAM_FTSTRUCT_POOL_MAX)

#define NDS_ARM9_WRAM_OBJ_SLOTS 4u
#define NDS_ARM9_WRAM_GOBJ_BYTES 136u
#define NDS_ARM9_WRAM_DOBJ_BYTES 136u
#define NDS_ARM9_WRAM_OBJ_BASE                                                  \
    (NDS_ARM9_WRAM_BASE + NDS_ARM9_WRAM_SIZE -                                  \
     NDS_ARM9_WRAM_OBJ_SLOTS *                                                  \
         (NDS_ARM9_WRAM_GOBJ_BYTES + NDS_ARM9_WRAM_DOBJ_BYTES))

_Static_assert((NDS_ARM9_WRAM_POSE_BASE % 256u) == 0u,
               "NDS_FT_POSE_TRACKS_ALIGN");
_Static_assert(NDS_ARM9_WRAM_POSE_BASE +
                   NDS_ARM9_WRAM_POSE_SLOTS * NDS_ARM9_WRAM_POSE_SLOT_BYTES <=
                   NDS_ARM9_WRAM_OBJ_BASE,
               "ARM9 WRAM pose slots overlap the object slots");

/* Push the next free WRAM GObj and DObj slot onto the source free lists, so
 * the next gcGetGObjSetNextAlloc / gcGetDObjSetNextAlloc takes them. */
void ndsGcDonateFighterObjs(void);

#endif
