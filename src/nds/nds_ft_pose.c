/* Fighter poses from the dense animation tracks: binds a fighter's joints to
 * their tracks at a status change (ndsFtPoseBindTree, from
 * lbCommonAddFighterPartsFigatree), evaluates them each tick, and tells the
 * source's animation which joints it owns (ndsFtPoseOwnsJoint) and whether
 * the body changed this tick. */

#include <nds/nds_ft_pose.h>

/* `used` on every counter: --gc-sections has removed diagnostic globals here
 * before and Boundary reported "Missing ELF symbol" rather than a flag. */
#define NDS_FT_POSE_COUNTER(name) \
    __attribute__((used)) volatile u32 name

NDS_FT_POSE_COUNTER(gNdsFtPoseEvalTick) = 1u;
NDS_FT_POSE_COUNTER(gNdsFtPoseBinds);
NDS_FT_POSE_COUNTER(gNdsFtPoseBindFull);
NDS_FT_POSE_COUNTER(gNdsFtPoseUpdates);
NDS_FT_POSE_COUNTER(gNdsFtPoseStepped);
NDS_FT_POSE_COUNTER(gNdsFtPoseUnbinds);
NDS_FT_POSE_COUNTER(gNdsFtPoseSlotClaims);
NDS_FT_POSE_COUNTER(gNdsFtPoseSlotReleases);
NDS_FT_POSE_COUNTER(gNdsFtPoseSlotLive);
NDS_FT_POSE_COUNTER(gNdsFtPoseSlotLiveMax);
NDS_FT_POSE_COUNTER(gNdsFtPoseTrackOverflow);
NDS_FT_POSE_COUNTER(gNdsFtPoseAObjLiveMax);
/* TraI evaluations skipped for want of a path (see ndsFtPosePlay), and the
 * first one's fighter kind, status, motion, joint entry, script cursor,
 * figatree, eval mask and pose tick. */
NDS_FT_POSE_COUNTER(gNdsFtPoseTraINullSkips);
__attribute__((used)) volatile u32 gNdsFtPoseTraINullWitness[8];

#include <stddef.h>
#include <string.h>
#include <sys/taskman.h>
#include <nds/nds_fcmp.h>
#include <nds/nds_anim_fixed.h>
/* ARM state for the clock adder, as its header asks: this TU is Thumb, and a
 * Thumb inline cannot inline into the ARM-state parser, so the adder became a
 * main-RAM Thumb function calling __clzsi2 (~105 cycles, ~300 calls a frame). */
#pragma GCC push_options
#pragma GCC target("arm")
#include <nds/nds_f32_exact.h>
#pragma GCC pop_options
#include <nds/nds_startup.h>
#include <nds/nds_p4.h>
#include <nds/nds_ft_pose_late.h>
#include <nds/nds_ft_trail.h>
#if defined(ARM9)
#include <nds/arm9/cache.h>
#endif

/* A clip's curves are played and read in nds_ft_pose_arm.s. What is here runs
 * once for a status change or a fighter's tick, from an empty instruction
 * cache: NDS_SMALL's reason (nds/nds_cold.h), for the file. */
#pragma GCC optimize("Os")

/* The runaway accounting the generic parser already keeps: a malformed script
 * is the same fault here, on the same counters, with its own mask bit. */
extern volatile u32 gNdsObjAnimRunawayCount;
extern volatile u32 gNdsObjAnimRunawayMask;
extern volatile u32 gNdsObjAnimRunawayScript;
extern volatile u32 gNdsObjAnimRunawayOpcode;
#define NDS_FT_POSE_RUNAWAY_BIT (1u << 8u)
#define NDS_FT_POSE_EVENT_LIMIT 4096u

/* `battleship_ftanim.c`'s Q writers, exported so the values a track carries
 * are the parser's own words. */
s32 ndsFtAnimTargetQ(s16 arg, s32 track, sb32 value_or_step);
s32 ndsFtAnimRecipQ30(u32 n);
/* decomp sys/interp.c, the TraI spline. */
void syInterpCubic(Vec3f *out, void *desc, f32 t);

/* The live AObj count, for sizing the AObj pool the engine displaces. */
u32 ndsAObjLiveCount(void);

static NdsFtPose sNdsFtPose[NDS_FT_POSE_FIGHTERS];

/* Inside a battle's tick (ndsFtPoseTickBegin), and the bodies owed there. */
u32 gNdsFtPoseMayOwe;
u32 gNdsFtPoseOwed;

/* Whose joints: the root's, everybody's, the body's. */
#define NDS_FT_POSE_ROOT 0u
#define NDS_FT_POSE_ALL 1u
#define NDS_FT_POSE_BODY 2u

#include <nds/nds_arm9_wram.h>
/* The pose fighters' part of WRAM (include/nds/nds_arm9_wram.h). */
typedef struct NdsFtPoseWram
{
    NdsFtPoseTracks tracks[NDS_ARM9_WRAM_POSE_SLOTS];
    struct
    {
        s32 due[nFTPartsJointNumMax];
        NdsFtPoseJoint joints[nFTPartsJointNumMax];
    } clock[NDS_ARM9_WRAM_POSE_SLOTS];
    NdsFtPoseOldTarget old[NDS_ARM9_WRAM_POSE_SLOTS][NDS_FT_POSE_OLD_TARGETS];
} NdsFtPoseWram;
_Static_assert(NDS_FT_POSE_FIGHTERS <= NDS_ARM9_WRAM_POSE_SLOTS,
               "one WRAM pose slot per pose fighter");
_Static_assert(sizeof(NdsFtPoseWram) <=
                   NDS_ARM9_WRAM_POSE_SLOTS * NDS_ARM9_WRAM_POSE_SLOT_BYTES,
               "the pose slots' joints, tracks and targets fit their WRAM");
_Static_assert((sizeof(NdsFtPoseTracks) % NDS_FT_POSE_TRACKS_ALIGN) == 0u,
               "the next pose slot's tracks are aligned too");

#define NDS_FT_POSE_KIND_NONE 0u
#define NDS_FT_POSE_TRACK_TRAI ((u32)(nGCAnimTrackTraI - nGCAnimTrackJointStart))
/* `dobj->anim_wait` while a joint is running under the engine. THE CLOCK LIVES
 * IN THE ENGINE (`due` and `frame`); the DObj field only carries the source's
 * three sentinels for the code that tests them -- the guard's
 * `!= AOBJ_ANIM_NULL`, ftParamUpdateAnimKeys' idle skip, the END hand-off --
 * and this non-sentinel value otherwise. Nothing outside the parser reads the
 * numeric anim_wait/anim_frame of a fighter joint; the GObj anim_frame the
 * motion scripts read is published once per update from the last joint
 * clock that wrote it, exactly the source's last-writer value.
 *
 * THE CLOCK IS BINARY32 (2026-09-04, scripts/fighters/
 * test_pose_clock_differential.py). No fixed-point precision crosses the
 * source's command boundaries on the source's ticks, because binary32 rounds
 * at a position that moves with the wait's magnitude: at Q12, 635 live cases
 * of Mario's and Fox's landing and rebound speeds were a tick out. So a clip
 * steps its waits and frames with binary32 adds (nds_f32_exact.h) -- except
 * at speed 1 from a whole frame, where every wait and frame is a whole number
 * below 2^24 and the adds are integer adds. That is 98% of fighter ticks, and
 * there the clock is one counter: a joint keeps the tick its wait runs out at
 * and its frame's offset from the counter, and a tick no joint is due on
 * touches no joint. A clip that changes speed carries on in binary32.
 *
 * The one difference: the source's `-anim_wait` at a Loop on wait 0 is -0.0F
 * and the whole clock publishes 0.0F. Every reader of a GObj's anim_frame
 * compares it or adds to it. */
#define NDS_FT_POSE_RUNNING 1.0F
#define NDS_FT_POSE_ONE_BITS 0x3f800000u

/* `NDS_AQ_VF - k` per track class, the shifts `ndsAnimArgToQ` applies:
 * values 1/512, 1/4, 1/4096 and rates 1/512, 1/32, 1/8192 read as powers of
 * two. Scale rates (2^-13, a negative shift that rounds) and TraI (not a power
 * of two) are stored pre-converted, so their eval shift is 0. */
static const u8 sNdsFtPoseShiftVal[NDS_FT_POSE_TRACKS] =
    { 3u, 3u, 3u, 0u, 10u, 10u, 10u, 0u, 0u, 0u };
static const u8 sNdsFtPoseShiftRate[NDS_FT_POSE_TRACKS] =
    { 3u, 3u, 3u, 0u, 7u, 7u, 7u, 0u, 0u, 0u };
/* Byte offset of each track's DObj pose float, in nGCAnimTrack order from
 * JointStart; TraI writes the whole translate through its path. */
static const u8 sNdsFtPoseStoreOffset[NDS_FT_POSE_TRACKS] =
{
    (u8)offsetof(DObj, rotate.vec.f.x),
    (u8)offsetof(DObj, rotate.vec.f.y),
    (u8)offsetof(DObj, rotate.vec.f.z),
    (u8)offsetof(DObj, translate.vec.f.x),
    (u8)offsetof(DObj, translate.vec.f.x),
    (u8)offsetof(DObj, translate.vec.f.y),
    (u8)offsetof(DObj, translate.vec.f.z),
    (u8)offsetof(DObj, scale.vec.f.x),
    (u8)offsetof(DObj, scale.vec.f.y),
    (u8)offsetof(DObj, scale.vec.f.z)
};

/* A track's word and bit in an NdsFtPoseSets row: the first track is the top
 * bit, so a CLZ walks them in order. */
#define NDS_FT_POSE_WORD(slot) ((slot) >> 5)
#define NDS_FT_POSE_BIT(slot) (0x80000000u >> ((slot) & 31u))

/* ---- lookup -------------------------------------------------------------- */

static void ndsFtPosePublishSlotOwnership(void)
{
    u32 live = 0u;
    u32 i;

    /* Arena generations retire the backing store wholesale.  Only slots whose
     * owner belongs to the CURRENT generation count as live; stale entries are
     * reusable by ndsFtPoseOpen and are not a leak. */
    for (i = 0u; i < NDS_FT_POSE_FIGHTERS; i++)
    {
        const NdsFtPose *pose = &sNdsFtPose[i];

        if ((pose->gobj != NULL) &&
            (pose->heap_generation == gNdsTaskmanHeapGeneration))
        {
            live++;
        }
    }
    gNdsFtPoseSlotLive = live;
    if (live > gNdsFtPoseSlotLiveMax)
    {
        gNdsFtPoseSlotLiveMax = live;
    }
}

static NdsFtPose *ndsFtPoseFind(const GObj *gobj)
{
    u32 i;

    if (gobj == NULL)
    {
        return NULL;
    }
    for (i = 0u; i < NDS_FT_POSE_FIGHTERS; i++)
    {
        NdsFtPose *pose = &sNdsFtPose[i];

        if ((pose->gobj == gobj) &&
            (pose->heap_generation == gNdsTaskmanHeapGeneration))
        {
            return pose;
        }
    }
    return NULL;
}

/* The body's last evaluation is made, or void. */
static inline void ndsFtPoseForget(NdsFtPose *pose)
{
    pose->owed = 0u;
    pose->kept = NULL;
    gNdsFtPoseOwed &= ~(1u << (pose - sNdsFtPose));
}

/* No clip bound, whatever the joints. */
static void ndsFtPoseEmpty(NdsFtPose *pose)
{
    ndsFtPoseForget(pose);
    pose->rests = 0u;
    pose->late = 0u;
    pose->bound = 0u;
    pose->attach_pending = 0u;
    pose->pool_used = 0u;
    pose->last_run = -1;
    pose->landing = 0u;
    pose->image = NULL;
    pose->taken = 0u;
}

/* No joint bound: the state a slot is claimed and released in. */
static void ndsFtPoseClear(NdsFtPose *pose)
{
    ndsFtPoseEmpty(pose);
    pose->entry_count = 0u;
    pose->joint_mask_lo = 0u;
    pose->joint_mask_hi = 0u;
    pose->listed = 0u;
}

/* The clip is about to be read past what its first parse took. */
static void __attribute__((noinline)) ndsFtPoseLanded(NdsFtPose *pose)
{
    ndsAnimClipLandTo(pose->landing_end);
    pose->landing = 0u;
}

static NdsFtPose *ndsFtPoseOpen(GObj *gobj, u32 count)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);
    u32 capacity;
    u32 i;

    /* Also refresh the published live count after a scene-generation change,
     * before any stale slot is recycled below. */
    ndsFtPosePublishSlotOwnership();
    if (pose != NULL)
    {
        return (count <= pose->capacity) ? pose : NULL;
    }

    /* CSS preview fighters are destroyed and rebuilt repeatedly inside one
     * taskman arena generation. Reuse a released slot's backing storage before
     * allocating again, or those rebuilds consume the fixed pose slots and
     * eventually fall back to the much smaller generic AObj pool. */
    for (i = 0u; i < NDS_FT_POSE_FIGHTERS; i++)
    {
        pose = &sNdsFtPose[i];

        if ((pose->gobj == NULL) &&
            (pose->heap_generation == gNdsTaskmanHeapGeneration) &&
            (pose->tracks != NULL) &&
            (count <= pose->capacity))
        {
            pose->gobj = gobj;
            pose->common_attr = NULL;
            pose->old_count = 0u;
            pose->stale_kinds[0] = pose->stale_kinds[1] = 0xffffffffu;
            pose->body_evaluated = 1u;
            ndsFtPoseClear(pose);
            gNdsFtPoseSlotClaims++;
            ndsFtPosePublishSlotOwnership();
            return pose;
        }
    }

    /* A free slot, or one whose arena generation has been rewound out from
     * under it: both are reusable, the latter because its joints[] pointer is
     * dangling into a scene that no longer exists. */
    for (i = 0u; i < NDS_FT_POSE_FIGHTERS; i++)
    {
        pose = &sNdsFtPose[i];
        if ((pose->gobj == NULL) ||
            (pose->heap_generation != gNdsTaskmanHeapGeneration))
        {
            break;
        }
        pose = NULL;
    }
    if (pose == NULL)
    {
        return NULL;
    }
    /* BattleShip does not have an unbounded fighter hierarchy. Dynamic hidden
     * parts are inserted into fp->joints[] and every hidden-part root id is
     * therefore bounded by nFTPartsJointNumMax (37 in the source ABI). The old
     * `count + 3` heuristic happened to fit the original Mario/Fox trees but is
     * not the source contract: Samus Catch grows her live tree from 26 to 33
     * entries through ftMainUpdateHiddenPartID, causing the compact DS pose
     * engine to reject the SAME fighter and silently fall back to generic AObj.
     *
     * Reserve the source topology bound once per fighter instead. If a future
     * imported fighter somehow walks more than the source joint table, retain
     * that measured count rather than truncating it. This changes only DS pose
     * backing capacity; BattleShip still owns which joints exist and when. */
    capacity = (count < (u32)nFTPartsJointNumMax) ?
        (u32)nFTPartsJointNumMax : count;
    if (capacity > 0xffu)
    {
        return NULL;
    }
    /* P2-2p8: each pose slot owns a fixed block of ARM9 shared WRAM
     * (include/nds/nds_arm9_wram.h): the player's joints and tracks are
     * read every evaluated tick, and a WRAM line fill is about half a
     * main-RAM one. The rare fighter beyond the source joint bound takes
     * the arena: scene-lifetime, from the taskman general heap exactly where
     * the AObj nodes this replaces would have been carved, and rewound with
     * the scene. */
    if (capacity == (u32)nFTPartsJointNumMax)
    {
        NdsFtPoseWram *wram = (NdsFtPoseWram *)NDS_ARM9_WRAM_POSE_BASE;

        pose->tracks = &wram->tracks[pose - sNdsFtPose];
        pose->due = wram->clock[pose - sNdsFtPose].due;
        pose->joints = wram->clock[pose - sNdsFtPose].joints;
        pose->old = wram->old[pose - sNdsFtPose];
    }
    else
    {
        pose->tracks = syTaskmanMalloc(sizeof(NdsFtPoseTracks),
                                       NDS_FT_POSE_TRACKS_ALIGN);
        pose->due = syTaskmanMalloc(sizeof(s32) * capacity, 0x4u);
        pose->joints = syTaskmanMalloc(sizeof(NdsFtPoseJoint) * capacity,
                                       0x4u);
        pose->old = syTaskmanMalloc(
            sizeof(NdsFtPoseOldTarget) * NDS_FT_POSE_OLD_TARGETS, 0x4u);
    }
    if ((pose->tracks == NULL) || (pose->due == NULL) ||
        (pose->joints == NULL) || (pose->old == NULL))
    {
        pose->tracks = NULL;
        return NULL;
    }
    pose->gobj = gobj;
    pose->common_attr = NULL;
    pose->old_count = 0u;
    pose->heap_generation = gNdsTaskmanHeapGeneration;
    pose->capacity = (u8)capacity;
    pose->stale_kinds[0] = pose->stale_kinds[1] = 0xffffffffu;
    pose->body_evaluated = 1u;
    ndsFtPoseClear(pose);
    gNdsFtPoseSlotClaims++;
    ndsFtPosePublishSlotOwnership();
    return pose;
}

/* ---- bind ---------------------------------------------------------------- */

extern void *ndsRelocResolvePointerFromFileBase(const void *file_base,
                                                const void *ptr, size_t size);

/* The next joint of root's subtree (lb/lbcommon.c:757), a childless root its
 * only one. */
static inline __attribute__((always_inline)) DObj *
ndsFtPoseWalkNext(DObj *dobj, const DObj *root)
{
    if (dobj->child != NULL)
    {
        return dobj->child;
    }
    if (dobj == root)
    {
        return NULL;
    }
    if (dobj->sib_next != NULL)
    {
        return dobj->sib_next;
    }
    while (dobj->parent != root)
    {
        dobj = dobj->parent;
        if (dobj == NULL)
        {
            return NULL;
        }
        if (dobj->sib_next != NULL)
        {
            return dobj->sib_next;
        }
    }
    return NULL;
}

/* A slot for a fighter without one, if one can hold root's subtree. */
static NdsFtPose *__attribute__((noinline))
ndsFtPoseOpenFor(DObj *root)
{
    u32 count = 0u;
    DObj *dobj;

    for (dobj = root; dobj != NULL; dobj = ndsFtPoseWalkNext(dobj, root))
    {
        count++;
    }
    return ndsFtPoseOpen(root->parent_gobj, count);
}

/* The start image's first word (scripts/generate_battlepack_anim.py): how many
 * streams it is made from; a moving track is past its segment's start; how many
 * tracks. */
#define NDS_FT_POSE_IMAGE_STREAMS(word) ((word) >> 20)
#define NDS_FT_POSE_IMAGE_OF(streams) ((0x2bu << 6) | (streams))
#define NDS_FT_POSE_IMAGE_PLAYED (1u << 19)
#define NDS_FT_POSE_IMAGE_TRACKS(word) (((word) >> 12) & 127u)

/* Past the last joint ID that a status change puts back to its rest: the
 * fighter's DObjDesc rows, one a joint from nFTPartsJointCommonStart on
 * (ftMainSetStatus, ft/ftmain.c:4655). */
static u8 __attribute__((noinline)) ndsFtPoseCommonEnd(const FTStruct *fp)
{
    u32 end = nFTPartsJointNumMax;
    u32 detail;

    for (detail = 0u; detail < 2u; detail++)
    {
        const DObjDesc *desc =
            fp->attr->commonparts_container->commonparts[detail].dobjdesc;
        u32 id = nFTPartsJointCommonStart;

        if (desc == NULL)
        {
            continue;
        }
        for (; desc->id != DOBJ_ARRAY_MAX; desc++)
        {
            id++;
        }
        end = (id < end) ? id : end;
    }
    return (u8)end;
}

/* A slot word that is no offset into the clip's own bytes. */
const void *__attribute__((noinline, cold))
ndsFtPoseScriptOf(const void *figatree, u32 raw)
{
    return ndsRelocResolvePointerFromFileBase(
        figatree, (const void *)(uintptr_t)raw, sizeof(u32));
}

static void ndsFtPoseFindLastRun(NdsFtPose *pose)
{
    while ((pose->last_run >= 0) &&
           (pose->due[pose->last_run] == NDS_FT_POSE_STOPPED))
    {
        pose->last_run--;
    }
}

/* src/nds/nds_ft_pose_arm.s: ndsFtPoseScripts' loop for a skeleton without
 * static parts whose joints' AObjs have no kinds. Returns how many got one. */
u32 ndsFtPoseAttach(NdsFtPose *pose, void **figatree, const u8 *base, u32 size,
                    u32 frame_bits);

/* The bound joints' scripts from the slot table, with gcAddDObjAnimJoint's
 * setup (sys/objanim.c:137) of each joint that gets one. */
static u32 __attribute__((noinline, target("arm")))
ndsFtPoseAttachAny(NdsFtPose *pose, void **figatree, const u8 *base, u32 size,
                   f32 anim_frame, const FTStruct *fp, sb32 has_static)
{
    const s32 count = pose->entry_count;
    NdsFtPoseJoint *joint = pose->joints;
    s32 *due = pose->due;
    const void *file = figatree;
    u32 scripts = 0u;
    s32 entry;

    for (entry = 0; entry < count; entry++, joint++)
    {
        DObj *dobj = joint->dobj;
        FTParts *parts = ftGetParts(dobj);
        const u32 joint_id = joint->joint_id;
        const AObjEvent16 *script = NULL;

        /* EXTRA's static part (nds_p4.h static_parts): unless a hidden part
         * of the motion is rooted at it, it has no track in the figatree and
         * takes no entry (StaticPart.asm skip_static_parts_). */
        if ((has_static == FALSE) || (parts == NULL) ||
            (ndsP4StaticPartSkipsAnim(fp, joint_id) == FALSE))
        {
            const u32 raw = (u32)(uintptr_t)*figatree++;

            if (raw != 0u)
            {
                const u32 at = (u32)(uintptr_t)base + raw;

                script = ((raw <= size) && ((size - raw) >= sizeof(u32)) &&
                          ((at & 3u) == 0u)) ?
                    (const AObjEvent16 *)(uintptr_t)at :
                    ndsFtPoseScriptOf(file, raw);
            }
        }
        joint->script = script;
        if (script != NULL)
        {
            /* The joint's own tracks stay without a kind, so that a generic
             * player reaching it finds nothing to evaluate. */
            u32 *stale = &pose->stale_kinds[(joint_id >> 5) & 1u];
            const u32 bit = 1u << (joint_id & 31u);

            if ((parts == NULL) || (joint_id >= 64u) || ((*stale & bit) != 0u))
            {
                AObj *aobj;

                for (aobj = dobj->aobj; aobj != NULL; aobj = aobj->next)
                {
                    aobj->kind = nGCAnimKindNone;
                }
                if ((parts != NULL) && (joint_id < 64u))
                {
                    *stale &= ~bit;
                }
            }
            dobj->anim_joint.event16 = (AObjEvent16 *)script;
            dobj->anim_wait = AOBJ_ANIM_CHANGED;
            dobj->anim_frame = anim_frame;
            joint->frame = (s32)ndsAnimFloatBits(anim_frame);
            due[entry] = 0;
            scripts++;
        }
        else
        {
            if ((dobj->aobj == NULL) && (joint_id < 64u))
            {
                pose->stale_kinds[joint_id >> 5] &= ~(1u << (joint_id & 31u));
            }
            dobj->anim_wait = AOBJ_ANIM_NULL;
            due[entry] = NDS_FT_POSE_STOPPED;
        }
        if (parts != NULL)
        {
            parts->is_have_anim = (script != NULL) ? TRUE : FALSE;
        }
    }
    return scripts;
}

static void __attribute__((noinline))
ndsFtPoseScripts(NdsFtPose *pose, void **figatree, const u8 *base, u32 size,
                 f32 anim_frame)
{
    const FTStruct *fp = ftGetStruct(pose->gobj);
    const sb32 has_static = ndsP4HasStaticParts(fp);
    const u32 count = pose->entry_count;
    u32 scripts;

    if (pose->landing != 0u)
    {
        /* A word a joint. */
        const void *table = figatree + count;

        ndsAnimClipLandTo((table < pose->landing_end) ? table :
                                                        pose->landing_end);
    }
    if ((has_static == FALSE) && (count != 0u) && (size >= sizeof(u32)) &&
        (((pose->extras & NDS_FT_POSE_PARTLESS) |
          (pose->stale_kinds[0] & pose->joint_mask_lo) |
          (pose->stale_kinds[1] & pose->joint_mask_hi)) == 0u))
    {
        scripts = ndsFtPoseAttach(pose, figatree, base, size,
                                  ndsAnimFloatBits(anim_frame));
    }
    else
    {
        scripts = ndsFtPoseAttachAny(pose, figatree, base, size, anim_frame,
                                     fp, has_static);
    }
    pose->last_run = (s32)count - 1;
    ndsFtPoseFindLastRun(pose);
    if ((pose->image != NULL) &&
        (NDS_FT_POSE_IMAGE_STREAMS(pose->image[0]) !=
         NDS_FT_POSE_IMAGE_OF(scripts)))
    {
        /* Another skeleton's clip (a thrown fighter's), or the card did not
         * give it (ndsAnimLandingWait). */
        pose->image = NULL;
    }
    NDS_DIAG(gNdsFighterNaturalMotionFigatreeAttachCount += scripts);
    NDS_DIAG(gNdsFighterNaturalMotionFigatreeNullCount += count - scripts);
}

typedef u32 __attribute__((may_alias)) NdsFtPoseWord;
_Static_assert(((offsetof(NdsFtPoseJoint, joint_id) & 3u) == 0u) &&
               (offsetof(NdsFtPoseJoint, slot_of_track) ==
                offsetof(NdsFtPoseJoint, joint_id) + 3u) &&
               (NDS_FT_POSE_TRACKS == 10u), "ndsFtPoseBindTree's words");

/* joint_id, body and ending 0, then no track on any id. */
static inline __attribute__((always_inline)) void
ndsFtPoseJointFresh(NdsFtPoseJoint *joint, u32 id_and_body)
{
    NdsFtPoseWord *words = (NdsFtPoseWord *)(void *)&joint->joint_id;

    words[0] = id_and_body | ((u32)NDS_FT_POSE_NO_SLOT << 24);
    words[1] = words[2] = NDS_FT_POSE_NO_SLOT * 0x01010101u;
    joint->slot_of_track[9] = NDS_FT_POSE_NO_SLOT;
}

/* joints[] from the tree under `root`. FALSE: more joints than the slot holds. */
static sb32 __attribute__((noinline, target("arm"), optimize("O2")))
ndsFtPoseListJoints(NdsFtPose *pose, const FTStruct *fp, DObj *root)
{
    NdsFtPoseJoint *joint = pose->joints;
    DObj *dobj = root;
    u32 bound[2] = { 0u, 0u };
    u32 room = pose->capacity;
    u32 roots = 0u;
    u32 extras = 0u;
    u32 common_end;
    u32 entry = 0u;

    if (pose->common_attr != fp->attr)
    {
        pose->common_attr = fp->attr;
        pose->common_end = ndsFtPoseCommonEnd(fp);
    }
    common_end = pose->common_end;
    do
    {
        const FTParts *parts = ftGetParts(dobj);
        u32 joint_id = 0u;
        u32 body = 1u;

        if (room-- == 0u)
        {
            return FALSE;
        }
        if (parts == NULL)
        {
            extras |= NDS_FT_POSE_PARTLESS;
        }
        else
        {
            joint_id = parts->joint_id;
            if (joint_id < 64u)
            {
                bound[joint_id >> 5] |= 1u << (joint_id & 31u);
            }
            if (joint_id < nFTPartsJointCommonStart)
            {
                body = 0u;
                roots++;
            }
            else if (joint_id >= common_end)
            {
                extras |= NDS_FT_POSE_EXTRA;
            }
        }
        joint->dobj = dobj;
        ndsFtPoseJointFresh(joint, joint_id | (body << 8));
        joint++;
        entry++;
        dobj = ndsFtPoseWalkNext(dobj, root);
    }
    while (dobj != NULL);

    pose->joint_mask_lo = bound[0];
    pose->joint_mask_hi = bound[1];
    pose->entry_count = (u8)entry;
    pose->roots = (u8)roots;
    pose->extras = (u8)extras;
    return TRUE;
}

/* What the clip bound now has told the kept tracks last (NdsFtPoseOldTarget). One
 * that it does not name keeps what it had, over any number of clips. */
static void __attribute__((noinline, cold))
ndsFtPoseKeepTargets(NdsFtPose *pose)
{
    const NdsFtPoseJoint *const end = pose->joints + pose->entry_count;
    u32 k;

    for (k = 0u; k < pose->old_count; k++)
    {
        NdsFtPoseOldTarget *old = &pose->old[k];
        const NdsFtPoseJoint *joint = pose->joints;

        while ((joint != end) && (joint->joint_id != old->joint_id))
        {
            joint++;
        }
        if ((joint != end) &&
            (joint->slot_of_track[old->track] != NDS_FT_POSE_NO_SLOT))
        {
            old->target = pose->tracks->track[
                joint->slot_of_track[old->track]].value_target;
        }
    }
}

sb32 __attribute__((noinline, target("arm"), optimize("O2")))
ndsFtPoseBindTree(DObj *root, void **figatree, const u8 *base, u32 size,
                  const u32 *image, f32 anim_frame)
{
    NdsFtPose *pose = ndsFtPoseFind(root->parent_gobj);
    const FTStruct *fp = ftGetStruct(root->parent_gobj);
    /* No joint comes, goes or moves in a status change with none of these bits
     * in the old motion or the new (ftMainSetStatus, src/import/
     * battleship_ftmain.c). */
    const u32 fixed = ((fp->anim_desc.word & ~0x1Fu) == 0u) ? 1u : 0u;

    if (pose == NULL)
    {
        pose = ndsFtPoseOpenFor(root);
        if (pose == NULL)
        {
            gNdsFtPoseBindFull++;
            return FALSE;
        }
    }
    if (pose->old_count != 0u)
    {
        ndsFtPoseKeepTargets(pose);     /* before its tracks are handed out again */
    }
    if ((pose->listed != 0u) && (fixed != 0u) &&
        (pose->joints[0].dobj == root) && (pose->common_attr == fp->attr))
    {
        NdsFtPoseJoint *joint = pose->joints;
        u32 left = pose->entry_count;

        ndsFtPoseEmpty(pose);
        for (; left != 0u; left--, joint++)
        {
            ndsFtPoseJointFresh(joint, joint->joint_id |
                                           ((u32)joint->body << 8));
        }
    }
    else
    {
        ndsFtPoseClear(pose);
        if (ndsFtPoseListJoints(pose, fp, root) == FALSE)
        {
            ndsFtPoseClear(pose);
            gNdsFtPoseBindFull++;
            return FALSE;
        }
        pose->listed = fixed;
    }
    memset(pose->tracks->set, 0, sizeof(pose->tracks->set));
    pose->phase_q = 0;
    pose->ending = 0u;
    pose->paths = 0u;
    pose->backward = 0u;
    pose->held = 0u;
    pose->held_q = 0;
    pose->scales = NULL;
    if (gNdsAnimLandings != 0u)
    {
        pose->landing_end = ndsAnimClipLandingEnd(base);
        pose->landing = (pose->landing_end != NULL) ? 1u : 0u;
    }
    {
        const u32 bits = ndsAnimFloatBits(anim_frame);
        int32_t frame = 0;

        /* 0 is none of ndsF32BitsSmallInt's numbers, and nearly every clip
         * begins there: until 2026-12-23 no such start took its image
         * (scripts/fighters/test_pose_start_image.py). */
        if (((bits << 1) == 0u) ||
            ((ndsF32BitsSmallInt(bits, &frame) != 0) && (frame > 0)))
        {
            pose->image = image;
        }
    }
    if ((gNdsFtPoseMayOwe != 0u) &&
        ((image != NULL) || (size > NDS_FT_POSE_LATE_BYTES)) &&
        ((const void *)figatree == (const void *)base) &&
        (ndsAnimFloatBits(anim_frame) == 0u))
    {
        pose->late = (pose->roots != 0u) ? NDS_FT_POSE_LATE_START :
            (NDS_FT_POSE_LATE_START | NDS_FT_POSE_LATE_TABLE);
        pose->table = figatree;
        pose->table_bytes = size;
    }
    if ((pose->late & NDS_FT_POSE_LATE_TABLE) == 0u)
    {
        ndsFtPoseScripts(pose, figatree, base, size, anim_frame);
    }
    pose->bound = 1u;
    pose->attach_pending = 1u;
    gNdsFtPoseBinds++;
    {
        const u32 live = ndsAObjLiveCount();

        if (live > gNdsFtPoseAObjLiveMax)
        {
            gNdsFtPoseAObjLiveMax = live;
        }
    }
    return TRUE;
}

static void ndsFtPoseSettleUp(NdsFtPose *pose);

void ndsFtPoseNoteKinds(DObj *dobj)
{
    NdsFtPose *pose = ndsFtPoseFind(dobj->parent_gobj);
    const FTParts *parts = ftGetParts(dobj);

    if ((pose != NULL) && (parts != NULL) && (parts->joint_id < 64u))
    {
        if ((parts->joint_id >= nFTPartsJointCommonStart) ||
            ((pose->late & NDS_FT_POSE_LATE_TABLE) != 0u))
        {
            ndsFtPoseSettleUp(pose);
        }
        pose->stale_kinds[parts->joint_id >> 5] |=
            1u << (parts->joint_id & 31u);
    }
}

void ndsFtPoseUnbind(GObj *gobj)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);

    if ((pose != NULL) && (pose->bound != 0u))
    {
        ndsFtPoseSettleUp(pose);
        if (pose->landing != 0u)
        {
            /* The generic player has the scripts from here on. */
            ndsFtPoseLanded(pose);
        }
        pose->bound = 0u;
        gNdsFtPoseUnbinds++;
    }
}

void ndsAnimPinsDropGObj(GObj *gobj);

/* A zero-copy clip moved (reloc_backend_assets.c, ndsAnimPinRescue): every
 * script cursor and TraI descriptor this fighter's joints hold inside
 * [base, base + size) moves by `delta`. */
void ndsFtPoseRelocateScripts(GObj *gobj, const void *base, u32 size,
                              intptr_t delta)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);
    const u8 *lo = base;
    const u8 *hi = lo + size;
    u32 e;

    if (pose == NULL)
    {
        return;
    }
    if (pose->landing_end == (const void *)hi)
    {
        /* Nothing moves before it has landed. */
        pose->landing = 0u;
    }
    /* What moves is the clip, without the start image before it: if the root's
     * tracks came out of that, the body's have their places there. */
    if ((pose->image != NULL) && (pose->late != 0u) &&
        (pose->pool_used != 0u))
    {
        ndsFtPoseSettleUp(pose);
    }
    pose->image = NULL;
    if (((pose->late & NDS_FT_POSE_LATE_TABLE) != 0u) &&
        ((const void *)pose->table == base))
    {
        /* No joint has its script yet. */
        pose->table = (void **)(void *)((u8 *)pose->table + delta);
        return;
    }
    for (e = 0u; e < pose->entry_count; e++)
    {
        NdsFtPoseJoint *joint = &pose->joints[e];
        const u32 path = joint->slot_of_track[NDS_FT_POSE_TRACK_TRAI];
        const u8 *script = (const u8 *)joint->script;

        if ((pose->due[e] != NDS_FT_POSE_STOPPED) && (script >= lo) &&
            (script < hi))
        {
            joint->script = (const AObjEvent16 *)(const void *)(script + delta);
        }
        if (path != NDS_FT_POSE_NO_SLOT)
        {
            u8 *desc = (u8 *)pose->tracks->track[path].dst;

            if ((desc >= lo) && (desc < hi))
            {
                pose->tracks->track[path].dst = (u32 *)(void *)(desc + delta);
            }
        }
    }
}

void ndsFtPoseRelease(GObj *gobj)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);

    ndsAnimPinsDropGObj(gobj);
    ndsFtTrailDrop(gobj);
    if (pose == NULL)
    {
        return;
    }
    if (pose->bound != 0u)
    {
        gNdsFtPoseUnbinds++;
    }
    ndsFtPoseClear(pose);
    /* `gobj == NULL` is the NdsFtPose free-slot contract. Keep joints/tracks
     * resident so the next CSS rebuild reuses their arena. */
    pose->gobj = NULL;
    gNdsFtPoseSlotReleases++;
    ndsFtPosePublishSlotOwnership();
}

/* ---- the script cursor (ft/ftanim.c:73, in the port's Q form) ------------ */

/* The per-tick driver: ITCM, and small in it. */
#define NDS_FT_POSE_TICK \
    __attribute__((noinline, optimize("Os"), section(".itcm")))

/* src/nds/nds_ft_pose_arm.s, by these offsets. */
void ndsFtPosePlay(NdsFtPose *pose, u32 which);
const AObjEvent16 *ndsFtPoseKeys(NdsFtPose *pose, u32 e,
                                 const AObjEvent16 *pc, u32 command,
                                 u32 payload, s32 rel);
void ndsFtPoseParseWhole(NdsFtPose *pose, u32 e, s32 wait);
void ndsFtPoseTakeJoints(NdsFtPose *pose, const u32 *at, u32 which);
#if defined(__arm__)
#define NDS_FT_POSE_AT(type, field, offset) \
    _Static_assert(offsetof(type, field) == (offset), #type "." #field)
NDS_FT_POSE_AT(NdsFtPose, tracks, 8);
NDS_FT_POSE_AT(NdsFtPose, joints, 12);
NDS_FT_POSE_AT(NdsFtPose, due, 16);
NDS_FT_POSE_AT(NdsFtPose, scales, 20);
NDS_FT_POSE_AT(NdsFtPose, phase_q, 32);
NDS_FT_POSE_AT(NdsFtPose, now, 36);
NDS_FT_POSE_AT(NdsFtPose, frame_entry, 48);
NDS_FT_POSE_AT(NdsFtPose, paths, 63);
NDS_FT_POSE_AT(NdsFtPose, backward, 64);
NDS_FT_POSE_AT(NdsFtPoseJoint, script, 4);
NDS_FT_POSE_AT(NdsFtPoseJoint, frame, 8);
NDS_FT_POSE_AT(NdsFtPoseJoint, slot_of_track, 15);
_Static_assert(sizeof(NdsFtPoseJoint) == 28u, "NdsFtPoseJoint size");
NDS_FT_POSE_AT(NdsFtPoseSet, other, 4);
NDS_FT_POSE_AT(NdsFtPoseSet, fixed, 8);
NDS_FT_POSE_AT(NdsFtPoseSet, path, 12);
_Static_assert(sizeof(NdsFtPoseSet) == 20u, "NdsFtPoseSet size");
NDS_FT_POSE_AT(NdsFtPoseTracks, track, 100);
NDS_FT_POSE_AT(NdsFtPoseTracks, rate_linear_q, 2680);
NDS_FT_POSE_AT(NdsFtPoseTracks, kind, 3196);
NDS_FT_POSE_AT(NdsFtPoseTracks, id, 3325);
NDS_FT_POSE_AT(NdsFtPoseTrack, dst, 4);
NDS_FT_POSE_AT(NdsFtPoseTrack, length_invert, 8);
NDS_FT_POSE_AT(NdsFtPoseTrack, value_base, 12);
NDS_FT_POSE_AT(NdsFtPoseTrack, rate_base, 16);
_Static_assert(sizeof(NdsFtPoseTrack) == 20u, "NdsFtPoseTrack size");
NDS_FT_POSE_AT(NdsFtPose, next_due, 40);
NDS_FT_POSE_AT(NdsFtPose, entry_count, 57);
NDS_FT_POSE_AT(NdsFtPoseJoint, body, 13);
NDS_FT_POSE_AT(DObj, translate.vec.f.x, 28);
NDS_FT_POSE_AT(DObj, rotate.vec.f.x, 48);
NDS_FT_POSE_AT(DObj, scale.vec.f.x, 64);
NDS_FT_POSE_AT(DObj, flags, 84);
NDS_FT_POSE_AT(DObj, anim_joint, 112);
NDS_FT_POSE_AT(DObj, anim_wait, 116);
NDS_FT_POSE_AT(DObj, anim_frame, 124);
NDS_FT_POSE_AT(DObj, user_data, 132);
NDS_FT_POSE_AT(FTParts, is_have_anim, 14);
_Static_assert((nGCAnimTrackJointStart == 1) && (nGCAnimTrackTraI == 4),
               "track ids");
#endif

/* The Q30 reciprocal a Cubic segment's `length_invert` takes (P2-2p8,
 * 2026-09-29). ndsFtAnimRecipQ30 is a Thumb call into battleship_ftanim.c --
 * the compile-time reciprocal table, then the f32 -> Q30 conversion -- made
 * for every Cubic key, and a status change's first parse writes most of a
 * clip's tracks. Payloads are frame counts, so the first 256 are filled once
 * from that same function and read back: the same words by construction. */
#define NDS_FT_POSE_RECIP_LUT 256u
s32 gNdsFtPoseRecipQ30[NDS_FT_POSE_RECIP_LUT];

s32 __attribute__((noinline, cold)) ndsFtPoseRecipSlow(u32 n)
{
    u32 i;

    if (gNdsFtPoseRecipQ30[1] == 0)
    {
        for (i = 1u; i < NDS_FT_POSE_RECIP_LUT; i++)
        {
            gNdsFtPoseRecipQ30[i] = ndsFtAnimRecipQ30(i);
        }
    }
    return ndsFtAnimRecipQ30(n);
}

/* The base of a track's first value key in a clip, where that key brings frames:
 * the source AObj's old target (ftanim.c: value_base = value_target; include/nds/
 * nds_ft_pose.h, "the targets that outlive a clip").
 *
 * Until 2026-12-25 it was the joint's float in every case, taken for what the last
 * clip had left there. But a status change puts the joints back to their rest
 * before it binds the next clip (ft/ftmain.c:4655), so Marth's, Roy's and Ike's
 * capes jumped there at the start of idle, walks, falls and most attacks. It is
 * still what a track gets the first time it is asked for, when nobody has kept its
 * target. 0, the source's fresh AObj, would do for a cape, but Sheik's neutral
 * special begins her hip's scale X/Z so, and from 0 the hip was singular -- the
 * hurtbox inversion's own infinite loop (gmcollision.c:256, "zero div in
 * gcSetInvMatrix()"), a frozen match on Sector Z. Rotation and scale only: a
 * translate-scaled fighter's float is not the track's value, and there it is 0. */
s32 __attribute__((noinline, cold))
ndsFtPoseSeedBase(NdsFtPose *pose, const NdsFtPoseJoint *joint, u32 i)
{
    s32 q = 0;
    u32 k;

    for (k = 0u; k < pose->old_count; k++)
    {
        if ((pose->old[k].joint_id == joint->joint_id) &&
            (pose->old[k].track == i))
        {
            return pose->old[k].target;
        }
    }
    if ((i < 3u) || (i > 6u))
    {
        q = ndsAnimF32ToFixed(*(const f32 *)(const void *)
                                ((const u8 *)joint->dobj +
                                 sNdsFtPoseStoreOffset[i]),
                              NDS_AQ_VF);
        if (sNdsFtPoseShiftVal[i] != 0u)
        {
            q = (q + (1 << (sNdsFtPoseShiftVal[i] - 1u))) >>
                sNdsFtPoseShiftVal[i];
        }
        q = (q > 32767) ? 32767 : ((q < -32768) ? -32768 : q);
    }
    if ((k < NDS_FT_POSE_OLD_TARGETS) && (pose->seeks == 0u) &&
        (joint->joint_id != 0u))
    {
        pose->old[k].target = (s16)q;
        pose->old[k].joint_id = joint->joint_id;
        pose->old[k].track = (u8)i;
        pose->old_count = (u8)(k + 1u);
    }
    return q;
}

/* Linear's Q16 rate: two Q12 integers divided, magnitude rounded to nearest,
 * battleship_ftanim.c's own arm. The tracks of one command share the divisor,
 * and the next command's mostly do: one divide, of 2^32 - 1, serves them, whose
 * product is short of a quotient by two at the most. */
s32 __attribute__((noinline, target("arm")))
ndsFtPoseLinearRate(s32 base, s32 target, u32 frames, u32 i)
{
    static u32 divisor;
    static u32 whole;
    const s32 d = ((target << sNdsFtPoseShiftVal[i]) -
                   (base << sNdsFtPoseShiftVal[i])) << (NDS_AQ_RF - NDS_AQ_VF);
    const u32 n = ((d < 0) ? (0u - (u32)d) : (u32)d) + (frames >> 1);
    u32 q;
    u32 rest;

    if (frames != divisor)
    {
        divisor = frames;
        whole = 0xffffffffu / frames;
    }
    q = (u32)(((u64)n * whole) >> 32);
    for (rest = n - (q * frames); rest >= frames; rest -= frames)
    {
        q++;
    }
    return (d < 0) ? -(s32)q : (s32)q;
}

u32 ndsFtPoseValue(const NdsFtPose *pose, const NdsFtPoseTrack *track, u32 *moves);

/* A place in the full pool, or the spare one. Four of the contents' clips have
 * 129 to 138 tracks (Bowser's light throws, Crash's forward throw, Ike's second
 * jab), and until 2026-12-23 the last joints' stood still. Each of the four also
 * holds whole joints still from its first command to its end. Once a joint has
 * no command left but the end, such a track has said all it will: the ones that
 * say what the status change has put there already go first, then any, whose
 * value the joint keeps from here. */
static u32 __attribute__((noinline, cold))
ndsFtPosePlaceOfStill(NdsFtPose *pose)
{
    NdsFtPoseTracks *tracks = pose->tracks;
    const u32 count = pose->entry_count;
    u32 k;
    u32 i;

    for (k = 0u; k < (2u * count); k++)
    {
        const u32 e = (k < count) ? k : (k - count);
        NdsFtPoseJoint *joint = &pose->joints[e];

        /* No script, or commands of this tick still to come, or more later. */
        if ((joint->script == NULL) ||
            (pose->due[e] <= ((pose->whole != 0u) ? pose->now : 0)) ||
            ((joint->script->u & 31u) != nGCAnimEvent16End))
        {
            continue;
        }
        for (i = 0u; i < NDS_FT_POSE_TRACKS; i++)
        {
            const u32 slot = joint->slot_of_track[i];
            NdsFtPoseSet *set;
            u32 bit;
            u32 moves = 0u;
            u32 value;

            if ((slot == NDS_FT_POSE_NO_SLOT) ||
                (i == NDS_FT_POSE_TRACK_TRAI) ||
                (tracks->kind[slot] == NDS_FT_POSE_KIND_NONE))
            {
                continue;
            }
            set = &tracks->set[NDS_FT_POSE_WORD(slot)];
            bit = NDS_FT_POSE_BIT(slot);
            value = ((tracks->kind[slot] & (NDS_FT_POSE_KIND_FIXED |
                                            NDS_FT_POSE_KIND_LAST)) != 0u) ?
                (u32)tracks->track[slot].word :
                ndsFtPoseValue(pose, &tracks->track[slot], &moves);
            if ((moves != 0u) ||
                ((k < count) && (value != *tracks->track[slot].dst)))
            {
                continue;
            }
            *tracks->track[slot].dst = value;
            ndsFtPoseKeepTargets(pose);
            set->turn &= ~bit;
            set->other &= ~bit;
            set->fixed &= ~bit;
            set->root &= ~bit;
            joint->slot_of_track[i] = NDS_FT_POSE_NO_SLOT;
            return slot;
        }
    }
    gNdsFtPoseTrackOverflow++;
    return NDS_FT_POSE_SPARE;
}

/* gcAddAObjForDObj's creation site (decomp sys/objman.c:1187), with the fresh
 * node's `length_invert = 1.0F` in the Q form the converter in
 * battleship_ftanim.c writes for a kind-None AObj. */
u32 __attribute__((noinline))
ndsFtPoseNewTrack(NdsFtPose *pose, u32 entry, u32 i)
{
    NdsFtPoseTracks *tracks = pose->tracks;
    NdsFtPoseJoint *joint = &pose->joints[entry];
    NdsFtPoseTrack *track;
    u32 slot = pose->pool_used;

    if (slot >= NDS_FT_POSE_POOL)
    {
        slot = ndsFtPosePlaceOfStill(pose);
    }
    else
    {
        pose->pool_used = slot + 1u;
    }
    if (slot != NDS_FT_POSE_SPARE)
    {
        joint->slot_of_track[i] = (u8)slot;
        if (joint->body == 0u)
        {
            tracks->set[NDS_FT_POSE_WORD(slot)].root |= NDS_FT_POSE_BIT(slot);
        }
    }
    track = &tracks->track[slot];
    track->word = 0;
    track->dst = (i == NDS_FT_POSE_TRACK_TRAI) ? NULL :
        (u32 *)(void *)((u8 *)joint->dobj + sNdsFtPoseStoreOffset[i]);
    track->length_invert = 1 << NDS_AQ_IF;
    track->value_base = 0;
    track->value_target = 0;
    track->fixed_phase = 0;
    tracks->rate_linear_q[slot] = 0;
    tracks->kind[slot] = NDS_FT_POSE_KIND_NONE;
    tracks->id[slot] = (u8)i;
    tracks->entry[slot] = (u8)entry;
    return slot;
}

/* ---- a start in a clip's middle ------------------------------------------ */

/* A special that lands, a walk that changes its pace, a fighter who comes back:
 * their clips begin at a later frame, and the source makes every command from
 * the first one on -- 835 of them for Palutena's landing at its latest, 165K
 * ticks. What is left of them is little. A key hands a track's last target and
 * target rate on as the base, so two keys later nothing of it is there but the
 * length, where the later ones brought none, and a line's slope. So the joint's
 * commands are read once for their places and waits, and made from the last one
 * of each track that still counts; the rest is what they would have left. */
#define NDS_FT_POSE_KEYS_AT_ONCE 64u
#define NDS_FT_POSE_OPS_BLOCK 0x4296u   /* a payload is waited for */
#define NDS_FT_POSE_OPS_CUBIC 0x1b0u
#define NDS_FT_POSE_OPS_LINE 0x00cu
#define NDS_FT_POSE_OPS_STEP 0x600u
/* The tracks of a command. */
#define NDS_FT_POSE_MASK (0x3ffu << 5)
/* Words a track of the mask carries, two bits a command. */
#define NDS_FT_POSE_OP_WORDS 0x155a50u
/* Not worth the reading before this frame. */
#define NDS_FT_POSE_SEEK_FROM 4

typedef struct NdsFtPoseKeys
{
    u32 count;
    /* The tracks, by a command's own bits, that some key of these names, brings
     * a length, brings a slope. */
    u32 named;
    u32 lengths;
    u32 slopes;
    struct
    {
        s16 at;                         /* halfwords from the joint's cursor */
        s16 wait;                       /* the anim_wait it is made at */
    } key[NDS_FT_POSE_KEYS_AT_ONCE];
} NdsFtPoseKeys;

/* Those of `keys` that count, in their order; then there are none. */
static void __attribute__((noinline, target("arm"), optimize("O2")))
ndsFtPoseMakeKeys(NdsFtPose *pose, u32 e, const AObjEvent16 *from,
                  NdsFtPoseKeys *keys)
{
    const u32 count = keys->count;
    const u32 named = keys->named & NDS_FT_POSE_MASK;
    const u32 with_length = keys->lengths & NDS_FT_POSE_MASK;
    const u32 with_slope = keys->slopes & NDS_FT_POSE_MASK;
    u32 made[NDS_FT_POSE_KEYS_AT_ONCE / 32u] = { 0u, 0u };
    /* Tracks, by a command's own bits: with a value key behind this one, with
     * two; whose length and whose slope a later one brings; whose next value is
     * a slope's beginning. */
    u32 once = 0u;
    u32 twice = 0u;
    u32 length = 0u;
    u32 slope = 0u;
    u32 begins = 0u;
    u32 k = count;

    while ((k != 0u) &&
           (((named & ~twice) | (with_length & ~length) |
             (with_slope & ~slope) | begins) != 0u))
    {
        const AObjEvent16 *pc = from + keys->key[--k].at;
        const u32 command = pc->u;
        const u32 op = 1u << (command & 31u);
        const u32 mask = command & NDS_FT_POSE_MASK;
        const u32 payload = ((command & 0x8000u) != 0u) ? pc[1].u : 0u;
        u32 counts;

        if ((op & (1u << nGCAnimEvent16SetTargetRate)) != 0u)
        {
            counts = mask & ~twice;
        }
        else if ((op & (NDS_FT_POSE_OPS_CUBIC | NDS_FT_POSE_OPS_LINE |
                        NDS_FT_POSE_OPS_STEP)) == 0u)
        {
            /* A segment played on (1611). */
            counts = mask & ~once;
        }
        else
        {
            const u32 lengths =
                (((op & NDS_FT_POSE_OPS_STEP) != 0u) ||
                 (((op & NDS_FT_POSE_OPS_CUBIC) != 0u) && (payload != 0u))) ?
                (mask & ~length) : 0u;
            const u32 slopes =
                (((op & NDS_FT_POSE_OPS_LINE) != 0u) && (payload != 0u)) ?
                (mask & ~slope) : 0u;

            counts = (mask & (~twice | begins)) | lengths | slopes;
            begins = (begins & ~mask) | slopes;
            length |= lengths;
            slope |= slopes;
            twice |= once & mask;
            once |= mask;
        }
        if (counts != 0u)
        {
            made[k >> 5] |= 1u << (k & 31u);
        }
    }
    pose->seeks = 1u;
    for (; k < count; k++)
    {
        if (((made[k >> 5] >> (k & 31u)) & 1u) != 0u)
        {
            const AObjEvent16 *pc = from + keys->key[k].at;
            const u32 command = pc->u;
            const u32 payload = ((command & 0x8000u) != 0u) ? pc[1].u : 0u;

            (void)ndsFtPoseKeys(pose, e,
                                pc + (((command & 0x8000u) != 0u) ? 2 : 1),
                                command, payload,
                                -(pose->phase_q +
                                  ((s32)keys->key[k].wait *
                                   (1 << NDS_AQ_LF))));
        }
    }
    pose->seeks = 0u;
    keys->count = keys->named = keys->lengths = keys->slopes = 0u;
}

/* ndsFtPoseParseWhole for a wait far below 0. */
static void __attribute__((noinline, target("arm"), optimize("O2")))
ndsFtPoseSeekWhole(NdsFtPose *pose, u32 e, s32 wait)
{
    NdsFtPoseKeys keys;
    NdsFtPoseJoint *joint = &pose->joints[e];
    const AObjEvent16 *const from = joint->script;
    const AObjEvent16 *pc = from;
    u32 budget = NDS_FT_POSE_EVENT_LIMIT;

    keys.count = keys.named = keys.lengths = keys.slopes = 0u;
    do
    {
        const u32 command = pc->u;
        const u32 op = command & 31u;
        const AObjEvent16 *const at = pc;
        u32 payload = 0u;

        if ((op == nGCAnimEvent16End) ||
            (op == nGCAnimEvent16SetTranslateInterp) ||
            (op > nGCAnimEvent16SetFlags) || (--budget == 0u))
        {
            /* The parser knows what follows. */
            ndsFtPoseMakeKeys(pose, e, from, &keys);
            joint->script = pc;
            ndsFtPoseParseWhole(pose, e, wait);
            return;
        }
        pc++;
        if (op == nGCAnimEvent16Loop)
        {
            pc += pc->s / 2;
            joint->frame = -(pose->now + wait);
            pose->frame_entry = (s32)e;
            continue;
        }
        if ((command & 0x8000u) != 0u)
        {
            payload = (pc++)->u;
        }
        if (op == nGCAnimEvent16SetFlags)
        {
            joint->dobj->flags = (u8)(command >> 5);
        }
        else if (op != nGCAnimEvent16Block)
        {
            u32 values = (command >> 5) & 0x3ffu;

            if (keys.count == NDS_FT_POSE_KEYS_AT_ONCE)
            {
                ndsFtPoseMakeKeys(pose, e, from, &keys);
            }
            keys.key[keys.count].at = (s16)(at - from);
            keys.key[keys.count].wait = (s16)wait;
            keys.count++;
            keys.named |= command;
            if (((NDS_FT_POSE_OPS_LINE >> op) & 1u) != 0u)
            {
                keys.slopes |= (payload != 0u) ? command : 0u;
            }
            else if ((((NDS_FT_POSE_OPS_STEP >> op) & 1u) != 0u) ||
                     (payload != 0u))
            {
                keys.lengths |= (((NDS_FT_POSE_OPS_STEP |
                                   NDS_FT_POSE_OPS_CUBIC) >> op) & 1u) != 0u ?
                    command : 0u;
            }
            values -= (values >> 1) & 0x155u;
            values = (values & 0x333u) + ((values >> 2) & 0x333u);
            values = (values + (values >> 4) + (values >> 8)) & 15u;
            pc += values * ((NDS_FT_POSE_OP_WORDS >> (op * 2u)) & 3u);
        }
        if (((NDS_FT_POSE_OPS_BLOCK >> op) & 1u) != 0u)
        {
            wait += (s32)payload;
        }
    }
    while (wait <= 0);
    ndsFtPoseMakeKeys(pose, e, from, &keys);
    joint->script = pc;
    pose->due[e] = pose->now + wait;
}

/* The commands stop here: the joint's tracks play this tick's value once more
 * (ndsFtPoseSettle takes them out after it) and the clock is done with it. */
static void ndsFtPoseStop(NdsFtPose *pose, u32 e, const AObjEvent16 *pc,
                          f32 anim_wait)
{
    NdsFtPoseJoint *joint = &pose->joints[e];

    joint->script = pc;
    joint->dobj->anim_joint.event16 = (AObjEvent16 *)(uintptr_t)pc;
    joint->dobj->anim_wait = anim_wait;
    joint->ending = 1u;
    pose->ending = 1u;
    pose->due[e] = NDS_FT_POSE_STOPPED;
}

/* A stopping joint's moving tracks, `add_q` later in their segments. */
static void ndsFtPoseShiftJoint(NdsFtPose *pose, const NdsFtPoseJoint *joint,
                                s32 add_q)
{
    u32 i;

    for (i = 0u; i < NDS_FT_POSE_TRACKS; i++)
    {
        const u32 slot = joint->slot_of_track[i];

        if ((slot != NDS_FT_POSE_NO_SLOT) &&
            ((pose->tracks->set[NDS_FT_POSE_WORD(slot)].fixed &
              NDS_FT_POSE_BIT(slot)) == 0u))
        {
            pose->tracks->track[slot].word += add_q;
        }
    }
}

/* The clip's end, or a NULL cursor: ftanim.c adds `anim_speed + anim_wait` to
 * every live AObj and its player nothing. `tail_q` is anim_wait. */
void __attribute__((noinline))
ndsFtPoseEnd(NdsFtPose *pose, u32 e, const AObjEvent16 *pc, s32 tail_q)
{
    if (tail_q != 0)
    {
        ndsFtPoseShiftJoint(pose, &pose->joints[e], tail_q);
    }
    pose->frame_entry = (s32)e;
    ndsFtPoseStop(pose, e, pc, AOBJ_ANIM_END);
}

void __attribute__((noinline, cold))
ndsFtPoseRunaway(NdsFtPose *pose, u32 e, const AObjEvent16 *pc, u32 op)
{
    NDS_DIAG(gNdsObjAnimRunawayCount++);
    gNdsObjAnimRunawayMask |= NDS_FT_POSE_RUNAWAY_BIT;
    gNdsObjAnimRunawayScript = (u32)(uintptr_t)pc;
    gNdsObjAnimRunawayOpcode = op;
    ndsFtPoseStop(pose, e, pc, AOBJ_ANIM_NULL);
}

/* ndsFtPoseParseWhole on the binary32 clock. From main RAM: 2% of a four-CPU
 * match's fighter ticks run at another speed than 1. */
static void __attribute__((noinline, target("arm")))
ndsFtPoseParseF32(NdsFtPose *pose, u32 e, u32 wait)
{
    NdsFtPoseJoint *joint = &pose->joints[e];
    const AObjEvent16 *pc = joint->script;
    u32 events = 0u;

    do
    {
        const u32 command = (pc != NULL) ? pc->u : nGCAnimEvent16End;
        const u32 op = command & 31u;
        const s32 wait_q = ndsAnimF32ToFixed(ndsAQStore((s32)wait), NDS_AQ_LF);
        u32 payload = 0u;

        if (op == nGCAnimEvent16End)
        {
            joint->frame = (s32)wait;
            ndsFtPoseEnd(pose, e, pc, wait_q);
            return;
        }
        if ((op > nGCAnimEvent16SetFlags) ||
            (++events >= NDS_FT_POSE_EVENT_LIMIT))
        {
            ndsFtPoseRunaway(pose, e, pc, op);
            return;
        }
        pc++;
        if (op == nGCAnimEvent16Loop)
        {
            pc += pc->s / 2;
            joint->frame = (s32)(wait ^ 0x80000000u);
            pose->frame_entry = (s32)e;
            continue;
        }
        if (op == nGCAnimEvent16SetTranslateInterp)
        {
            u32 slot = joint->slot_of_track[NDS_FT_POSE_TRACK_TRAI];

            if (slot == NDS_FT_POSE_NO_SLOT)
            {
                slot = ndsFtPoseNewTrack(pose, e, NDS_FT_POSE_TRACK_TRAI);
            }
            pose->tracks->track[slot].dst =
                (u32 *)(uintptr_t)(const void *)(pc + (pc->s / 2));
            pose->paths = 1u;
            pc++;
            continue;
        }
        if ((command & 0x8000u) != 0u)
        {
            payload = (pc++)->u;
        }
        if (op == nGCAnimEvent16SetFlags)
        {
            joint->dobj->flags = (u8)((command >> 5) & 0x3ffu);
        }
        else if (op != nGCAnimEvent16Block)
        {
            pc = ndsFtPoseKeys(pose, e, pc, command, payload,
                               -wait_q - pose->phase_q);
        }
        if ((payload != 0u) &&
            ((op == nGCAnimEvent16Block) || (op == nGCAnimEvent16SetFlags) ||
             (op == nGCAnimEvent16SetValBlock) ||
             (op == nGCAnimEvent16SetValRateBlock) ||
             (op == nGCAnimEvent16SetVal0RateBlock) ||
             (op == nGCAnimEvent16SetValAfterBlock)))
        {
            wait = ndsF32AddBits(wait, ndsF32FromU32(payload));
        }
    }
    while (ndsF32BitsNonPositive(wait) != 0u);
    joint->script = pc;
    pose->due[e] = (s32)wait;
}

/* ---- the player (sys/objanim.c:714 / lb/lbcommon.c:1261, Q form) --------- */

static f32 __attribute__((noinline, target("arm")))
ndsFtPoseEval(s32 len, s32 inv, s32 vb, s32 vt, s32 rb, s32 rt, u32 kind)
{
    return ndsAnimFixedToF32(ndsAnimEvalQ(len, inv, vb, vt, rb, rt, kind),
                             NDS_AQ_VF);
}

/* One track's value now, as the bits its DObj float takes; `*moves` is zero
 * when only a new key can change it. The player's own arithmetic, for the
 * tracks it leaves to C: paths, scaled translates, a phase before its segment
 * or 1,024 frames into it. */
u32 __attribute__((noinline))
ndsFtPoseValue(const NdsFtPose *pose, const NdsFtPoseTrack *track, u32 *moves)
{
    const NdsFtPoseTracks *tracks = pose->tracks;
    const u32 slot = (u32)(track - tracks->track);
    const u32 kind = tracks->kind[slot];
    const u32 i = tracks->id[slot];
    const s32 phase = track->word + pose->phase_q;
    s32 rate_base = (s32)track->rate_base << sNdsFtPoseShiftRate[i];
    f32 value;

    if (kind == NDS_AQ_KIND_STEP)
    {
        *moves = (track->length_invert <= phase) ? 0u : 1u;
    }
    else if (kind == NDS_AQ_KIND_LINEAR)
    {
        rate_base = tracks->rate_linear_q[slot];
        *moves = (rate_base == 0) ? 0u : 1u;
    }
    else
    {
        *moves = ((track->value_base == track->value_target) &&
                  (rate_base == 0)) ? 0u : 1u;
    }
    *moves |= (u32)(track->rate_target != 0);
    value = ndsFtPoseEval(phase, track->length_invert,
                          (s32)track->value_base << sNdsFtPoseShiftVal[i],
                          (s32)track->value_target << sNdsFtPoseShiftVal[i],
                          rate_base,
                          (s32)track->rate_target << sNdsFtPoseShiftRate[i],
                          kind);
    if ((pose->scales != NULL) && (i > NDS_FT_POSE_TRACK_TRAI) &&
        (i < (NDS_FT_POSE_TRACK_TRAI + 4u)))
    {
        const FTParts *parts = ftGetParts((const DObj *)(const void *)
            ((const u8 *)track->dst - sNdsFtPoseStoreOffset[i]));

        value *= (&pose->scales[(parts != NULL) ? parts->joint_id : 0].x)
            [i - (NDS_FT_POSE_TRACK_TRAI + 1u)];
    }
    return ndsAnimFloatBits(value);
}

/* Cold: records the first TraI evaluation that has no path to follow. */
static void __attribute__((noinline, cold)) ndsFtPoseNoteTraINull(
    const NdsFtPose *pose, const NdsFtPoseJoint *joint)
{
    if (gNdsFtPoseTraINullSkips++ == 0u)
    {
        const FTStruct *fp = (pose->gobj != NULL) ?
            ftGetStruct((GObj *)pose->gobj) : NULL;

        gNdsFtPoseTraINullWitness[0] = (fp != NULL) ? (u32)fp->fkind : ~0u;
        gNdsFtPoseTraINullWitness[1] = (fp != NULL) ? (u32)fp->status_id : ~0u;
        gNdsFtPoseTraINullWitness[2] = (fp != NULL) ? (u32)fp->motion_id : ~0u;
        gNdsFtPoseTraINullWitness[3] = (u32)(joint - pose->joints);
        gNdsFtPoseTraINullWitness[4] = (u32)(uintptr_t)joint->script;
        gNdsFtPoseTraINullWitness[5] =
            (fp != NULL) ? (u32)(uintptr_t)fp->figatree : 0u;
        gNdsFtPoseTraINullWitness[6] = pose->pool_used;
        gNdsFtPoseTraINullWitness[7] = (u32)pose->phase_q;
#if defined(ARM9)
        DC_FlushRange((const void *)gNdsFtPoseTraINullWitness,
                      sizeof(gNdsFtPoseTraINullWitness));
#endif
    }
#if defined(ARM9)
    DC_FlushRange((const void *)&gNdsFtPoseTraINullSkips, sizeof(u32));
#endif
}

/* A TraI track's whole translate from its path at `bits`, clamped to it. */
static void ndsFtPoseFollowPath(const NdsFtPose *pose, u32 slot, u32 bits)
{
    const NdsFtPoseJoint *joint =
        &pose->joints[pose->tracks->entry[slot]];
    Vec3f *translate = &joint->dobj->translate.vec.f;
    f32 value = ndsAQStore((s32)bits);

    if (pose->landing != 0u)
    {
        /* The path lies behind every stream. */
        ndsAnimClipLandTo(pose->landing_end);
    }

    if (pose->tracks->track[slot].dst == NULL)
    {
        /* The source cannot reach this (its TraI AObj would read a NULL
         * path); count it rather than fault. */
        ndsFtPoseNoteTraINull(pose, joint);
        return;
    }
    if (NDS_FCMP_LT0(value))
    {
        value = 0.0F;
    }
    else if (NDS_FCMP_GT_C(value, 1.0F))
    {
        value = 1.0F;
    }
    syInterpCubic(translate, pose->tracks->track[slot].dst, value);
    if (pose->scales != NULL)
    {
        const Vec3f *scale = &pose->scales[joint->joint_id];

        translate->x *= scale->x;
        translate->y *= scale->y;
        translate->z *= scale->z;
    }
}

/* The TraI tracks, before the direct translate tracks: a joint's tracks play
 * in track order. */
void __attribute__((noinline))
ndsFtPosePlayPaths(NdsFtPose *pose, u32 which)
{
    u32 slot;

    for (slot = 0u; slot < pose->pool_used; slot++)
    {
        const NdsFtPoseSet *set = &pose->tracks->set[NDS_FT_POSE_WORD(slot)];
        const u32 mask = (which == NDS_FT_POSE_ALL) ? ~0u :
            ((which == NDS_FT_POSE_ROOT) ? set->root : ~set->root);
        u32 moves;

        if ((set->path & mask & NDS_FT_POSE_BIT(slot)) != 0u)
        {
            ndsFtPoseFollowPath(pose, slot,
                ndsFtPoseValue(pose, &pose->tracks->track[slot], &moves));
        }
    }
}

/* ---- the per-fighter update --------------------------------------------- */

/* A TICK THAT HOLDS THE BODY (gNdsFtPoseEvalTick 0: the first of two that share
 * a draw) steps the clock and the root's tracks; the body's are next evaluated
 * at the pose's phase, which every tick moves on by its own speed. Until
 * 2026-12-21 a held tick instead waited for the next evaluation, which added
 * that tick's speed once for each, and the matches played in pairs keep that
 * rule: where a clip changes speed under a hold, the body's running tracks move
 * by the difference (`late`: the speed now for each held tick, less the speeds
 * those had). */
static s32 ndsFtPoseHeldSum(const NdsFtPose *pose, u32 held)
{
    return (pose->whole != 0u) ? (s32)(held << NDS_AQ_LF) : pose->held_q;
}

static void __attribute__((noinline, cold))
ndsFtPoseShiftHeld(NdsFtPose *pose, s32 add_q)
{
    u32 e;

    for (e = 0u; e < pose->entry_count; e++)
    {
        const NdsFtPoseJoint *joint = &pose->joints[e];

        if ((joint->body != 0u) && (pose->due[e] != NDS_FT_POSE_STOPPED))
        {
            ndsFtPoseShiftJoint(pose, joint, add_q);
        }
    }
}

/* A body joint's commands on a held tick whose speed differs from the held ones
 * before it. A segment they start owes `late` less, and one they end has it
 * now: its last value is taken without the next evaluation's share. */
static void __attribute__((noinline, cold))
ndsFtPoseParseHeld(NdsFtPose *pose, u32 e, u32 wait_bits, s32 late)
{
    pose->phase_q += late;
    ndsFtPoseParseF32(pose, e, wait_bits);
    pose->phase_q -= late;
    if (pose->joints[e].ending != 0u)
    {
        ndsFtPoseShiftJoint(pose, &pose->joints[e], late);
    }
    /* Nothing these commands fixed is known to stay so: thaw it next tick. */
    pose->backward = 1u;
}

/* A joint that stopped on a tick that held the body still owes its last
 * evaluation at that tick's phase: step its tracks back as the pose's phase
 * goes on. */
static void __attribute__((noinline, cold))
ndsFtPoseHoldStopped(NdsFtPose *pose, s32 speed_q)
{
    u32 e;

    for (e = 0u; e < pose->entry_count; e++)
    {
        if (pose->joints[e].ending != 0u)
        {
            ndsFtPoseShiftJoint(pose, &pose->joints[e], -speed_q);
        }
    }
}

/* A joint's tracks out of every set, each with its last value for
 * ndsFtPoseReapply: the one in its DObj float when it has just played. */
static void ndsFtPoseRetire(NdsFtPose *pose, const NdsFtPoseJoint *joint,
                            u32 played)
{
    NdsFtPoseTracks *tracks = pose->tracks;
    u32 i;

    for (i = 0u; i < NDS_FT_POSE_TRACKS; i++)
    {
        const u32 slot = joint->slot_of_track[i];
        NdsFtPoseSet *set;
        u32 bit;
        u32 moves;

        if ((slot == NDS_FT_POSE_NO_SLOT) ||
            (tracks->kind[slot] == NDS_FT_POSE_KIND_NONE))
        {
            continue;
        }
        set = &tracks->set[NDS_FT_POSE_WORD(slot)];
        bit = NDS_FT_POSE_BIT(slot);
        if ((set->fixed & bit) == 0u)
        {
            tracks->track[slot].word = (s32)
                (((played != 0u) && (i != NDS_FT_POSE_TRACK_TRAI)) ?
                    *tracks->track[slot].dst :
                    ndsFtPoseValue(pose, &tracks->track[slot], &moves));
        }
        set->turn &= ~bit;
        set->other &= ~bit;
        set->fixed &= ~bit;
        set->path &= ~bit;
        tracks->kind[slot] = NDS_FT_POSE_KIND_LAST;
    }
}

/* The joints that stopped and have now played their last value: the source's
 * player turns END into NULL there, and nothing writes their pose again. */
static void __attribute__((noinline))
ndsFtPoseSettle(NdsFtPose *pose, u32 body)
{
    u32 e;

    pose->ending = 0u;
    for (e = 0u; e < pose->entry_count; e++)
    {
        NdsFtPoseJoint *joint = &pose->joints[e];

        if (joint->ending == 0u)
        {
            continue;
        }
        if ((body == 0u) && (joint->body != 0u))
        {
            pose->ending = 1u;
            continue;
        }
        joint->ending = 0u;
        joint->dobj->anim_wait = AOBJ_ANIM_NULL;
        ndsFtPoseRetire(pose, joint, 1u);
    }
    ndsFtPoseFindLastRun(pose);
}

/* Every fixed track back among the others, its phase restored: a value fixed
 * while the clip ran forward or under other scales is found again. */
static void __attribute__((noinline, cold)) ndsFtPoseThaw(NdsFtPose *pose)
{
    NdsFtPoseTracks *tracks = pose->tracks;
    u32 slot;

    for (slot = 0u; slot < pose->pool_used; slot++)
    {
        NdsFtPoseSet *set = &tracks->set[NDS_FT_POSE_WORD(slot)];
        const u32 bit = NDS_FT_POSE_BIT(slot);

        if ((set->fixed & bit) != 0u)
        {
            set->fixed ^= bit;
            set->other |= bit;
            tracks->kind[slot] ^= NDS_FT_POSE_KIND_FIXED;
            tracks->track[slot].word = tracks->track[slot].fixed_phase;
            tracks->track[slot].fixed_phase = 0;
        }
    }
}

/* Where entry e's stream has certainly ended: where the next one begins. The
 * packs lay a clip's streams in the order its slot table first names them
 * (generate_battlepack_anim.py emit_stream_pack; a stream two joints share lies
 * where the first of them put it), so the next is the first later entry's that
 * lies further on. A stream's loops stay inside it. */
static const void *ndsFtPoseStreamEnd(const NdsFtPose *pose, u32 e)
{
    const AObjEvent16 *script = pose->joints[e].script;

    while (++e < pose->entry_count)
    {
        if ((pose->due[e] != NDS_FT_POSE_STOPPED) &&
            (pose->joints[e].script > script))
        {
            return pose->joints[e].script;
        }
    }
    return pose->landing_end;
}

/* The whole clock's first commands of `which` joints out of the clip's start
 * image, and with them their first evaluation where that is a track's base: not
 * under translate scales, nor past the start of a segment. The image lies before
 * the clip, so it is there when the slot table is. */
static void __attribute__((noinline, target("arm"), optimize("O2")))
ndsFtPoseTake(NdsFtPose *pose, u32 which)
{
    NdsFtPoseTracks *tracks = pose->tracks;
    NdsFtPoseSet *set = tracks->set;
    const u32 *image = pose->image;
    const u32 *moves = image + 1;
    s32 count = (s32)NDS_FT_POSE_IMAGE_TRACKS(image[0]);

    if (gNdsFtPoseRecipQ30[1] == 0)
    {
        (void)ndsFtPoseRecipSlow(1u);
    }
    if (pose->pool_used == 0u)
    {
        /* A Linear key without frames keeps the rate that is there. */
        memset(tracks->rate_linear_q, 0, (u32)count * sizeof(s32));
        pose->pool_used = (u32)count;
    }
    ndsFtPoseTakeJoints(pose, moves + (((u32)count + 31u) >> 5) * 2u, which);
    if ((which != NDS_FT_POSE_BODY) && (pose->roots != 0u))
    {
        const NdsFtPoseJoint *joint = pose->joints;
        u32 left = pose->entry_count;

        for (; left != 0u; left--, joint++)
        {
            u32 i;

            for (i = 0u; (joint->body == 0u) && (i < NDS_FT_POSE_TRACKS); i++)
            {
                const u32 slot = joint->slot_of_track[i];

                if (slot != NDS_FT_POSE_NO_SLOT)
                {
                    set[NDS_FT_POSE_WORD(slot)].root |= NDS_FT_POSE_BIT(slot);
                }
            }
        }
    }
    for (; count > 0; count -= 32, moves += 2, set++)
    {
        const u32 all = (count < 32) ? ~(~0u >> count) : ~0u;
        const u32 mask = (which == NDS_FT_POSE_ALL) ? all :
            ((which == NDS_FT_POSE_ROOT) ? set->root : (all & ~set->root));

        set->turn |= moves[0] & mask;
        set->other |= moves[1] & mask;
        set->fixed |= ~(moves[0] | moves[1]) & mask;
    }
    if (pose->scales != NULL)
    {
        ndsFtPoseThaw(pose);
    }
    else if ((image[0] & NDS_FT_POSE_IMAGE_PLAYED) == 0u)
    {
        pose->taken = 1u;
    }
}

/* A clip begun at a whole frame past its first (a drop through a platform, at 1):
 * its image, and the commands between, as many ticks on. */
static void __attribute__((noinline))
ndsFtPoseStartLater(NdsFtPose *pose, u32 frame_bits)
{
    s32 next = NDS_FT_POSE_STOPPED;
    int32_t frame = 0;
    u32 e;

    (void)ndsF32BitsSmallInt(frame_bits, &frame);
    pose->taken = 0u;
    pose->phase_q += frame * (1 << NDS_AQ_LF);
    for (e = 0u; e < pose->entry_count; e++)
    {
        if (pose->due[e] == NDS_FT_POSE_STOPPED)
        {
            continue;
        }
        pose->joints[e].frame = frame;
        pose->due[e] -= frame;
        if (pose->due[e] <= 0)
        {
            if (pose->landing != 0u)
            {
                ndsFtPoseLanded(pose);
            }
            if (frame >= NDS_FT_POSE_SEEK_FROM)
            {
                ndsFtPoseSeekWhole(pose, e, pose->due[e]);
            }
            else
            {
                ndsFtPoseParseWhole(pose, e, pose->due[e]);
            }
        }
        if (pose->due[e] < next)
        {
            next = pose->due[e];
        }
    }
    pose->next_due = next;
}

/* The first update after a bind: AOBJ_ANIM_CHANGED's `anim_wait = -anim_frame`
 * and the first commands of `which` joints. */
static void __attribute__((noinline, target("arm")))
ndsFtPoseStart(NdsFtPose *pose, u32 speed_bits, u32 which)
{
    s32 next = NDS_FT_POSE_STOPPED;
    u32 e;

    /* At any speed: the first update moves no clock, it only makes the clip's
     * commands up to its frame, and a segment's place is what they leave of it.
     * Another speed takes the clock over at the next one. */
    pose->now = 0;
    pose->whole = 1u;
    if ((pose->image != NULL) &&
        ((pose->gobj->flags & GOBJ_FLAG_NOANIM) == 0u))
    {
        u32 frame_bits = 0u;

        /* Every joint starts at the bind's one anim_frame. */
        for (e = 0u; e < pose->entry_count; e++)
        {
            if (pose->due[e] != NDS_FT_POSE_STOPPED)
            {
                frame_bits = (u32)pose->joints[e].frame;
                break;
            }
        }
        ndsFtPoseTake(pose, which);
        if ((frame_bits << 1) != 0u)
        {
            ndsFtPoseStartLater(pose, frame_bits);
        }
        return;
    }
    for (e = 0u; e < pose->entry_count; e++)
    {
        NdsFtPoseJoint *joint = &pose->joints[e];
        const u32 frame_bits = (u32)joint->frame;
        int32_t frame = 0;

        if ((pose->due[e] == NDS_FT_POSE_STOPPED) ||
            ((which != NDS_FT_POSE_ALL) &&
             ((joint->body != 0u) != (which == NDS_FT_POSE_BODY))))
        {
            continue;
        }
        if (pose->landing != 0u)
        {
            ndsAnimClipLandTo(ndsFtPoseStreamEnd(pose, e));
        }
        joint->dobj->anim_wait = NDS_FT_POSE_RUNNING;
        /* Every joint starts at the bind's one anim_frame. */
        if ((pose->whole != 0u) && ((frame_bits << 1) != 0u) &&
            (ndsF32BitsSmallInt(frame_bits, &frame) == 0))
        {
            pose->whole = 0u;
        }
        if (pose->whole == 0u)
        {
            ndsFtPoseParseF32(pose, e, frame_bits ^ 0x80000000u);
            continue;
        }
        joint->frame = frame;
        if (frame >= NDS_FT_POSE_SEEK_FROM)
        {
            ndsFtPoseSeekWhole(pose, e, -frame);
        }
        else
        {
            ndsFtPoseParseWhole(pose, e, -frame);
        }
        if (pose->due[e] < next)
        {
            next = pose->due[e];
        }
    }
    pose->next_due = next;
}

/* One tick of the binary32 clock, taking over from the whole one at the first
 * tick of another speed. The joints of a clip mostly share a wait and a frame,
 * so each sum is kept for the next joint. */
static void __attribute__((noinline, target("arm")))
ndsFtPoseStepF32(NdsFtPose *pose, u32 speed_bits, s32 late)
{
    u32 wait_in = 0u;
    u32 wait_out = ndsF32SubBits(0u, speed_bits);
    u32 frame_in = 0u;
    u32 frame_out = ndsF32AddBits(0u, speed_bits);
    u32 e;

    for (e = 0u; e < pose->entry_count; e++)
    {
        NdsFtPoseJoint *joint = &pose->joints[e];
        u32 wait = (u32)pose->due[e];
        u32 frame = (u32)joint->frame;

        if (wait == NDS_FT_POSE_STOPPED)
        {
            continue;
        }
        if (pose->whole != 0u)
        {
            wait = ndsF32FromSmallInt((s32)wait - pose->now);
            frame = ndsF32FromSmallInt((s32)frame + pose->now);
        }
        if (wait != wait_in)
        {
            wait_in = wait;
            wait_out = ndsF32SubBits(wait, speed_bits);
        }
        if (frame != frame_in)
        {
            frame_in = frame;
            frame_out = ndsF32AddBits(frame, speed_bits);
        }
        pose->due[e] = (s32)wait_out;
        joint->frame = (s32)frame_out;
    }
    pose->whole = 0u;
    for (e = 0u; e < pose->entry_count; e++)
    {
        const u32 wait = (u32)pose->due[e];

        if ((wait != NDS_FT_POSE_STOPPED) &&
            (ndsF32BitsNonPositive(wait) != 0u))
        {
            if ((late != 0) && (pose->joints[e].body != 0u))
            {
                ndsFtPoseParseHeld(pose, e, wait, late);
            }
            else
            {
                ndsFtPoseParseF32(pose, e, wait);
            }
        }
    }
}

/* One tick of the whole clock: only the joints whose wait runs out on it. */
static void NDS_FT_POSE_TICK
ndsFtPoseStepWhole(NdsFtPose *pose)
{
    const s32 now = pose->now + 1;
    const s32 *due = pose->due;
    s32 next = NDS_FT_POSE_STOPPED;
    s32 e;

    pose->phase_q += 1 << NDS_AQ_LF;
    pose->now = now;
    if (now < pose->next_due)
    {
        return;
    }
    for (e = 0; e < (s32)pose->entry_count; e++)
    {
        s32 at = due[e];

        if (at < next)
        {
            if (at <= now)
            {
                ndsFtPoseParseWhole(pose, (u32)e, at - now);
                at = due[e];
            }
            next = (at < next) ? at : next;
        }
    }
    pose->next_due = next;
}

/* The whole clock's commands for the joints of the root or of the body that are
 * due by now; the next tick at which one of them is. */
static s32 __attribute__((noinline))
ndsFtPoseStepPart(NdsFtPose *pose, u32 body)
{
    s32 next = NDS_FT_POSE_STOPPED;
    u32 e;

    for (e = 0u; e < pose->entry_count; e++)
    {
        if (pose->joints[e].body == body)
        {
            if (pose->due[e] <= pose->now)
            {
                if (pose->landing != 0u)
                {
                    /* Behind a start image no stream was waited for. */
                    ndsFtPoseLanded(pose);
                }
                ndsFtPoseParseWhole(pose, e, pose->due[e] - pose->now);
            }
            if (pose->due[e] < next)
            {
                next = pose->due[e];
            }
        }
    }
    return next;
}

/* What the updates since the bind left for a look at the body: the joints'
 * scripts, and the commands each of those updates had for them. */
static void __attribute__((noinline))
ndsFtPoseCatchUp(NdsFtPose *pose)
{
    const s32 now = pose->now;
    const s32 root_next = pose->next_due;
    s32 next;

    if ((pose->late & NDS_FT_POSE_LATE_TABLE) != 0u)
    {
        ndsFtPoseScripts(pose, pose->table, (const u8 *)pose->table,
                         pose->table_bytes, 0.0F);
    }
    pose->late = 0u;
    if (pose->attach_pending != 0u)
    {
        return;
    }
    pose->phase_q = 1 << NDS_AQ_LF;
    ndsFtPoseStart(pose, NDS_FT_POSE_ONE_BITS, NDS_FT_POSE_BODY);
    next = pose->next_due;
    while (pose->now < now)
    {
        pose->now++;
        pose->phase_q += 1 << NDS_AQ_LF;
        next = ndsFtPoseStepPart(pose, 1u);
        pose->taken = 0u;
    }
    pose->next_due = (next < root_next) ? next : root_next;
}

/* The clock's other ticks: a bind's first, a speed other than 1, a joint that
 * stopped while the body was held, other translate scales, a clip whose start is
 * late. Returns the entry whose anim_frame the GObj takes. `owes`: this update
 * may leave the body for later. */
static s32 __attribute__((noinline))
ndsFtPoseStepAny(NdsFtPose *pose, const Vec3f *scales, u32 speed_bits,
                 u32 held, u32 owes)
{
    const s32 speed_q =
        ndsAnimF32ToFixed(ndsAQStore((s32)speed_bits), NDS_AQ_LF);
    const s32 held_q = ndsFtPoseHeldSum(pose, held);
    const s32 published = pose->last_run;
    s32 late = (speed_q * (s32)held) - held_q;

    pose->held_q = (pose->held != 0u) ? (held_q + speed_q) : 0;

    if (pose->ending != 0u)
    {
        ndsFtPoseHoldStopped(pose, speed_q);
    }
    if ((pose->scales != scales) || (speed_q < 0) || (pose->backward != 0u))
    {
        ndsFtPoseThaw(pose);
        pose->scales = scales;
        pose->backward = (speed_q < 0) ? 1u : 0u;
    }
    if (pose->attach_pending != 0u)
    {
        if ((pose->late != 0u) &&
            ((owes == 0u) || (speed_bits != NDS_FT_POSE_ONE_BITS)))
        {
            ndsFtPoseCatchUp(pose);
        }
        pose->attach_pending = 0u;
        pose->frame_entry = -1;
        pose->phase_q += speed_q;
        if (pose->late == 0u)
        {
            ndsFtPoseStart(pose, speed_bits, NDS_FT_POSE_ALL);
            return pose->frame_entry;
        }
        pose->now = 0;
        pose->whole = 1u;
        pose->next_due = NDS_FT_POSE_STOPPED;
        if (pose->roots != 0u)
        {
            ndsFtPoseStart(pose, speed_bits, NDS_FT_POSE_ROOT);
        }
        /* Every joint's, until a stream ends or loops. */
        pose->joints[0].frame = 0;
        return -1;
    }
    if (pose->late != 0u)
    {
        pose->now++;
        pose->phase_q += speed_q;
        pose->next_due = ndsFtPoseStepPart(pose, 0u);
        return (((pose->late & NDS_FT_POSE_LATE_TABLE) != 0u) ||
                (published >= 0)) ? 0 : -1;
    }
    if ((late != 0) && (pose->held == 0u))
    {
        ndsFtPoseThaw(pose);
        ndsFtPoseShiftHeld(pose, late);
        late = 0;
    }
    if ((pose->whole != 0u) && (speed_bits == NDS_FT_POSE_ONE_BITS))
    {
        ndsFtPoseStepWhole(pose);
        return published;
    }
    pose->phase_q += speed_q;
    ndsFtPoseStepF32(pose, speed_bits, late);
    return published;
}

static f32 __attribute__((noinline, target("arm"), section(".itcm")))
ndsFtPoseWholeF32(s32 n)
{
    return ndsAQStore((s32)ndsF32FromSmallInt(n));
}

/* ---- the body, when it is looked at (include/nds/nds_ft_pose.h) ---------- */

/* The order that ndsFtPoseThenRest left. */
static void ndsFtPoseRest(NdsFtPose *pose)
{
    if (pose->rests != 0u)
    {
        pose->rests = 0u;
        ndsP4AnimLocksRestNow(ftGetStruct(pose->gobj));
    }
}

/* What is owed of this pose, made now: what the last update would have left. */
static void __attribute__((noinline)) ndsFtPoseSettleUp(NdsFtPose *pose)
{
    f32 *kept = pose->kept;
    f32 written = 0.0F;

    if (pose->rests == NDS_FT_POSE_REST_UNDER)
    {
        ndsFtPoseRest(pose);
    }
    if (kept != NULL)
    {
        written = *kept;
        *kept = pose->kept_was;
    }
    if (pose->late != 0u)
    {
        ndsFtPoseCatchUp(pose);
    }
    if (pose->owed == 0u)
    {
        ndsFtPoseRest(pose);
        return;
    }
    ndsFtPoseForget(pose);
    if (pose->taken == 0u)
    {
        ndsFtPosePlay(pose, NDS_FT_POSE_BODY);
    }
    pose->taken = 0u;
    if (pose->ending != 0u)
    {
        ndsFtPoseSettle(pose, 1u);
    }
    /* Before what status code has written over it since. */
    ndsFtPoseRest(pose);
    if (kept != NULL)
    {
        *kept = written;
    }
}

/* Another update of the tick, with the last one's evaluation of the body still
 * owed. If this one evaluates the body too, the last one's is void -- a joint
 * that stopped there keeps its value (ndsFtPoseHoldStopped) -- and a clip whose
 * start is late can go on without its body for a few ticks at speed 1. */
static void __attribute__((noinline))
ndsFtPoseAgain(NdsFtPose *pose, u32 owes, u32 steady)
{
    if ((owes == 0u) || (pose->kept != NULL) ||
        ((pose->late != 0u) &&
         ((steady == 0u) || (pose->now >= (NDS_FT_POSE_LATE_TICKS - 1)))))
    {
        ndsFtPoseSettleUp(pose);
    }
    else if (pose->rests != 0u)
    {
        pose->rests = NDS_FT_POSE_REST_UNDER;
    }
}

static NdsFtPose *ndsFtPoseOwedBy(const GObj *gobj)
{
    u32 i;

    for (i = 0u; i < NDS_FT_POSE_FIGHTERS; i++)
    {
        if ((((gNdsFtPoseOwed >> i) & 1u) != 0u) &&
            (sNdsFtPose[i].gobj == gobj))
        {
            return &sNdsFtPose[i];
        }
    }
    return NULL;
}

sb32 ndsFtPoseThenRest(const GObj *gobj, sb32 rests)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);

    if (pose == NULL)
    {
        return FALSE;
    }
    pose->rests = ((rests != FALSE) && (ndsFtPoseOwedBy(gobj) != NULL)) ?
        NDS_FT_POSE_REST_OVER : 0u;
    return (pose->rests != 0u) ? TRUE : FALSE;
}

void ndsFtPoseLookSlow(const GObj *gobj)
{
    NdsFtPose *pose = ndsFtPoseOwedBy(gobj);

    if ((gNdsFtPoseOwed >> NDS_FT_TRAIL_OWED) != 0u)
    {
        ndsFtTrailSettle(gobj);
    }
    if (pose != NULL)
    {
        ndsFtPoseSettleUp(pose);
    }
}

void ndsFtPoseLookJointSlow(const DObj *joint)
{
    NdsFtPose *pose = (joint != NULL) ? ndsFtPoseOwedBy(joint->parent_gobj) :
        NULL;
    const FTParts *parts = (pose != NULL) ? ftGetParts(joint) : NULL;

    if (((gNdsFtPoseOwed >> NDS_FT_TRAIL_OWED) != 0u) && (joint != NULL))
    {
        ndsFtTrailSettle(joint->parent_gobj);
    }
    if ((pose != NULL) && ((parts == NULL) ||
                           (parts->joint_id >= nFTPartsJointCommonStart)))
    {
        ndsFtPoseSettleUp(pose);
    }
}

void ndsFtPoseKeep(const GObj *gobj, f32 *at)
{
    NdsFtPose *pose = ndsFtPoseOwedBy(gobj);

    if ((pose == NULL) || (pose->kept == at))
    {
        return;
    }
    if (pose->kept != NULL)
    {
        ndsFtPoseSettleUp(pose);
        return;
    }
    pose->kept = at;
    pose->kept_was = *at;
}

void ndsFtPoseLeave(const GObj *gobj)
{
    NdsFtPose *pose = ndsFtPoseOwedBy(gobj);

    if ((gNdsFtPoseOwed >> NDS_FT_TRAIL_OWED) != 0u)
    {
        ndsFtTrailSettle(gobj);
    }
    /* (Forgo drops commands that wait for a look; the kept targets need them.) */
    if ((pose != NULL) &&
        ((pose->extras != 0u) ||
         ((pose->old_count != 0u) && (pose->late != 0u))))
    {
        ndsFtPoseSettleUp(pose);
    }
}

void ndsFtPoseForgo(const GObj *gobj)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);

    if (pose != NULL)
    {
        ndsFtPoseForget(pose);
        pose->rests = 0u;
        pose->late = 0u;
    }
}

void ndsFtPoseJointsChanged(const GObj *gobj)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);

    if (pose != NULL)
    {
        pose->listed = 0u;
    }
}

void ndsFtPoseSettleAll(void)
{
    u32 i;

    for (i = 0u; i < NDS_FT_POSE_FIGHTERS; i++)
    {
        if (((gNdsFtPoseOwed >> i) & 1u) != 0u)
        {
            ndsFtPoseSettleUp(&sNdsFtPose[i]);
        }
    }
}

/* An update's evaluation and what follows a stream's end: the root's now, the
 * body's too or, `owes`, when it is looked at. */
static void __attribute__((noinline))
ndsFtPoseUpdateEnd(NdsFtPose *pose, u32 body, u32 plays, u32 owes)
{
    if ((pose->ending != 0u) && (gNdsFtPoseMayOwe != 0u) &&
        ((body & plays) != 0u))
    {
        /* The clip is over: a status change will mostly follow. */
        owes = 1u;
    }
    if (owes != 0u)
    {
        pose->owed = 1u;
        gNdsFtPoseOwed |= 1u << (pose - sNdsFtPose);
        body = NDS_FT_POSE_ROOT;
    }
    if ((plays != 0u) && ((body | pose->roots) != 0u))
    {
        ndsFtPosePlay(pose, body);
    }
    if (pose->ending != 0u)
    {
        ndsFtPoseSettle(pose, body);
    }
}

/* Every update but the steady one: a bind's first, another speed or other
 * scales, a stream that ended on a tick that held the body, a second one of the
 * tick, a clip that is still landing. */
static void __attribute__((noinline))
ndsFtPoseUpdateAny(NdsFtPose *pose, const Vec3f *translate_scales,
                   u32 speed_bits)
{
    GObj *gobj = pose->gobj;
    const u32 body = ((gNdsFtPoseEvalTick != 0u) ||
                      (pose->attach_pending != 0u)) ? 1u : 0u;
    const u32 held = pose->held;
    u32 plays = ((gobj->flags & GOBJ_FLAG_NOANIM) == 0u) ? 1u : 0u;
    u32 owes = (((pose->attach_pending | pose->owed) != 0u) &&
                (gNdsFtPoseMayOwe != 0u) && ((body & plays) != 0u)) ? 1u : 0u;
    s32 published;

    if (pose->owed != 0u)
    {
        ndsFtPoseAgain(pose, owes,
                       ((speed_bits == NDS_FT_POSE_ONE_BITS) &&
                        (pose->scales == translate_scales)) ? 1u : 0u);
    }
    /* The whole clock reads the clip when a joint is due, not before: a hit
     * whose locks were looked at has its second update in the same tick, and
     * the card was waited for there, 70K ticks. */
    if ((pose->landing != 0u) && (pose->attach_pending == 0u) &&
        (pose->late == 0u) &&
        ((pose->whole == 0u) || (speed_bits != NDS_FT_POSE_ONE_BITS) ||
         ((pose->now + 1) >= pose->next_due)))
    {
        ndsFtPoseLanded(pose);
    }
    pose->body_evaluated = (u8)body;
    pose->held = (u8)((body != 0u) ? 0u : (held + 1u));
    published = pose->last_run;
    if ((speed_bits == NDS_FT_POSE_ONE_BITS) && (pose->whole != 0u) &&
        (pose->attach_pending == 0u) && (pose->ending == 0u) &&
        (pose->scales == translate_scales) && (pose->backward == 0u) &&
        (pose->late == 0u))
    {
        ndsFtPoseStepWhole(pose);
    }
    else
    {
        published = ndsFtPoseStepAny(pose, translate_scales, speed_bits, held,
                                     owes);
        if (pose->taken != 0u)
        {
            /* The start image had the values too: everybody's, or of a late
             * start the root's. */
            pose->taken = 0u;
            plays = 0u;
            owes = (pose->late != 0u) ? 1u : 0u;
        }
    }
    if (published >= 0)
    {
        const s32 frame = pose->joints[published].frame;

        gobj->anim_frame = (pose->whole != 0u) ?
            ndsFtPoseWholeF32(frame + pose->now) : ndsAQStore(frame);
    }
    ndsFtPoseUpdateEnd(pose, body, plays, owes);
}

sb32 NDS_FT_POSE_TICK
ndsFtPoseUpdate(GObj *gobj, FTStruct *fp, Vec3f *translate_scales,
                     u32 *owned_mask_lo, u32 *owned_mask_hi)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);
    const DObj *root;
    u32 speed_bits;
    u32 plays;
    u32 body;
    s32 published;

    (void)fp;
    if ((pose == NULL) || (pose->bound == 0u))
    {
        *owned_mask_lo = 0u;
        *owned_mask_hi = 0u;
        return FALSE;
    }
    *owned_mask_lo = pose->joint_mask_lo;
    *owned_mask_hi = pose->joint_mask_hi;
    gNdsFtPoseUpdates++;
    /* gcSetAnimSpeed writes every DObj of the GObj, so one speed serves every
     * joint. Remix's frame speed multiplier with flag 1 (nds_p4.c
     * ndsP4RemixFrameSpeed) slows the joints below the root and leaves the
     * root, the motion script's clock; the entries are the root's subtree, so
     * they take its first child's speed (Ganondorf's up tilt stamped at full
     * speed under its 0.1875 windup and its blast came late; owner,
     * 2026-10-11). */
    root = (const DObj *)gobj->obj;
    speed_bits = ndsAnimFloatBits((root->child != NULL) ?
        root->child->anim_speed : root->anim_speed);
    if ((speed_bits != NDS_FT_POSE_ONE_BITS) || (pose->whole == 0u) ||
        (pose->scales != translate_scales) ||
        ((pose->attach_pending | pose->ending | pose->backward | pose->landing |
          pose->owed) != 0u))
    {
        ndsFtPoseUpdateAny(pose, translate_scales, speed_bits);
        return TRUE;
    }
    body = (gNdsFtPoseEvalTick != 0u) ? 1u : 0u;
    pose->body_evaluated = (u8)body;
    pose->held = (u8)((body != 0u) ? 0u : (pose->held + 1u));
    published = pose->last_run;
    ndsFtPoseStepWhole(pose);
    if (published >= 0)
    {
        gobj->anim_frame = ndsFtPoseWholeF32(pose->joints[published].frame +
                                             pose->now);
    }
    plays = ((gobj->flags & GOBJ_FLAG_NOANIM) == 0u) ? 1u : 0u;
    if (pose->ending != 0u)
    {
        ndsFtPoseUpdateEnd(pose, body, plays, 0u);
    }
    else if ((plays != 0u) && ((body | pose->roots) != 0u))
    {
        ndsFtPosePlay(pose, body);
    }
    return TRUE;
}

void ndsFtPoseJointTaken(DObj *dobj)
{
    NdsFtPose *pose = ndsFtPoseFind(dobj->parent_gobj);
    u32 e;

    if ((pose == NULL) || (pose->bound == 0u))
    {
        return;
    }
    if ((pose->late & NDS_FT_POSE_LATE_TABLE) != 0u)
    {
        ndsFtPoseSettleUp(pose);
    }
    for (e = 0u; e < pose->entry_count; e++)
    {
        if ((pose->joints[e].dobj == dobj) &&
            (pose->due[e] != NDS_FT_POSE_STOPPED))
        {
            if (pose->joints[e].body != 0u)
            {
                ndsFtPoseSettleUp(pose);
                if (pose->due[e] == NDS_FT_POSE_STOPPED)
                {
                    return;
                }
            }
            pose->due[e] = NDS_FT_POSE_STOPPED;
            if (pose->attach_pending != 0u)
            {
                /* The image has every joint of the clip. */
                pose->image = NULL;
            }
            if ((pose->held != 0u) && (pose->joints[e].body != 0u))
            {
                /* Its values are the last evaluation's. */
                ndsFtPoseThaw(pose);
                ndsFtPoseShiftJoint(pose, &pose->joints[e],
                                    -ndsFtPoseHeldSum(pose, pose->held));
            }
            ndsFtPoseRetire(pose, &pose->joints[e], 0u);
            ndsFtPoseFindLastRun(pose);
        }
    }
}

sb32 ndsFtPoseOwnsJoint(GObj *gobj, u32 joint_id)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);

    if ((pose == NULL) || (pose->bound == 0u) || (joint_id >= 64u))
    {
        return FALSE;
    }
    if (joint_id < 32u)
    {
        return ((pose->joint_mask_lo & (1u << joint_id)) != 0u) ? TRUE : FALSE;
    }
    return ((pose->joint_mask_hi & (1u << (joint_id - 32u))) != 0u) ? TRUE : FALSE;
}

sb32 ndsFtPoseReapply(GObj *gobj, FTStruct *fp, Vec3f *translate_scales)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);
    u32 e;
    u32 i;

    (void)fp;
    if ((pose == NULL) || (pose->bound == 0u))
    {
        return FALSE;
    }
    ndsFtPoseSettleUp(pose);
    if (pose->held != 0u)
    {
        /* This counts as the body's evaluation, at its last one's phase: the
         * held ticks since are dropped, as they always were. */
        ndsFtPoseThaw(pose);
        ndsFtPoseShiftHeld(pose, -ndsFtPoseHeldSum(pose, pose->held));
        pose->held = 0u;
        pose->held_q = 0;
    }
    if ((gobj->flags & GOBJ_FLAG_NOANIM) != 0u)
    {
        return TRUE;
    }
    if (pose->scales != translate_scales)
    {
        ndsFtPoseThaw(pose);
        pose->scales = translate_scales;
    }
    /* ft/ftparam.c:430-471: every joint with an animation is played once with
     * anim_wait forced to END (no advance, values re-applied) and restored. */
    for (e = 0u; e < pose->entry_count; e++)
    {
        const NdsFtPoseJoint *joint = &pose->joints[e];
        const FTParts *parts = ftGetParts(joint->dobj);

        if ((parts == NULL) || (parts->is_have_anim == FALSE))
        {
            continue;
        }
        for (i = 0u; i < NDS_FT_POSE_TRACKS; i++)
        {
            const u32 slot = joint->slot_of_track[i];
            u32 moves;
            u32 bits;

            if ((slot == NDS_FT_POSE_NO_SLOT) ||
                (pose->tracks->kind[slot] == NDS_FT_POSE_KIND_NONE))
            {
                continue;
            }
            bits = ((pose->tracks->kind[slot] &
                     (NDS_FT_POSE_KIND_FIXED | NDS_FT_POSE_KIND_LAST)) != 0u) ?
                (u32)pose->tracks->track[slot].word :
                ndsFtPoseValue(pose, &pose->tracks->track[slot], &moves);
            if (i == NDS_FT_POSE_TRACK_TRAI)
            {
                ndsFtPoseFollowPath(pose, slot, bits);
            }
            else
            {
                *pose->tracks->track[slot].dst = bits;
            }
        }
    }
    return TRUE;
}


sb32 ndsFtPoseBodyChangedThisTick(GObj *gobj)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);

    if ((pose == NULL) || (pose->bound == 0u))
    {
        return TRUE;
    }
    return (pose->body_evaluated != 0u) ? TRUE : FALSE;
}
