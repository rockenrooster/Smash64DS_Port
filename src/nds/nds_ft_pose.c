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
#if defined(ARM9)
#include <nds/arm9/cache.h>
#endif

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

#include <nds/nds_arm9_wram.h>
/* One fighter's block of WRAM (include/nds/nds_arm9_wram.h). */
typedef struct NdsFtPoseBlock
{
    NdsFtPoseTracks tracks;
    s32 due[nFTPartsJointNumMax];
    NdsFtPoseJoint joints[nFTPartsJointNumMax];
} NdsFtPoseBlock;
_Static_assert(NDS_FT_POSE_FIGHTERS <= NDS_ARM9_WRAM_POSE_SLOTS,
               "one WRAM pose slot per pose fighter");
_Static_assert(sizeof(NdsFtPoseBlock) <= NDS_ARM9_WRAM_POSE_SLOT_BYTES,
               "a pose slot's joints and tracks fit its WRAM slot");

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

/* No joint bound: the state a slot is claimed and released in. */
static void ndsFtPoseClear(NdsFtPose *pose)
{
    pose->entry_count = 0u;
    pose->bound = 0u;
    pose->attach_pending = 0u;
    pose->pool_used = 0u;
    pose->joint_mask_lo = 0u;
    pose->joint_mask_hi = 0u;
    pose->last_run = -1;
    pose->landing = 0u;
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
        NdsFtPoseBlock *block = (NdsFtPoseBlock *)(void *)
            ((u8 *)NDS_ARM9_WRAM_POSE_BASE +
             (u32)(pose - sNdsFtPose) * NDS_ARM9_WRAM_POSE_SLOT_BYTES);

        pose->tracks = &block->tracks;
        pose->due = block->due;
        pose->joints = block->joints;
    }
    else
    {
        pose->tracks = syTaskmanMalloc(sizeof(NdsFtPoseTracks), 0x4u);
        pose->due = syTaskmanMalloc(sizeof(s32) * capacity, 0x4u);
        pose->joints = syTaskmanMalloc(sizeof(NdsFtPoseJoint) * capacity,
                                       0x4u);
    }
    if ((pose->tracks == NULL) || (pose->due == NULL) ||
        (pose->joints == NULL))
    {
        pose->tracks = NULL;
        return NULL;
    }
    pose->gobj = gobj;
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

typedef u32 __attribute__((may_alias)) NdsFtPoseWord;
_Static_assert(((offsetof(NdsFtPoseJoint, joint_id) & 3u) == 0u) &&
               (offsetof(NdsFtPoseJoint, slot_of_track) ==
                offsetof(NdsFtPoseJoint, joint_id) + 3u) &&
               (NDS_FT_POSE_TRACKS == 10u), "ndsFtPoseBindTree's words");

sb32 __attribute__((noinline, target("arm"), optimize("O2")))
ndsFtPoseBindTree(DObj *root, void **figatree, const u8 *base, u32 size,
                  f32 anim_frame)
{
    NdsFtPose *pose = ndsFtPoseFind(root->parent_gobj);
    const FTStruct *fp = ftGetStruct(root->parent_gobj);
    const void *file = figatree;
    const sb32 has_static = ndsP4HasStaticParts(fp);
    NdsFtPoseJoint *joint;
    DObj *dobj = root;
    s32 *due;
    u32 bound[2] = { 0u, 0u };
    u32 room;
    u32 scripts = 0u;
    s32 entry = 0;

    if (pose == NULL)
    {
        pose = ndsFtPoseOpenFor(root);
        if (pose == NULL)
        {
            gNdsFtPoseBindFull++;
            return FALSE;
        }
    }
    ndsFtPoseClear(pose);
    memset(pose->tracks->set, 0, sizeof(pose->tracks->set));
    pose->phase_q = 0;
    pose->ending = 0u;
    pose->paths = 0u;
    pose->backward = 0u;
    pose->held = 0u;
    pose->held_q = 0;
    pose->scales = NULL;
    room = pose->capacity;
    joint = pose->joints;
    due = pose->due;
    if (gNdsAnimLandings != 0u)
    {
        const u8 *end = ndsAnimClipLandingEnd(base);

        if (end != NULL)
        {
            /* The slot table, a word a joint. */
            const u8 *table = base + (room * sizeof(u32));

            ndsAnimClipLandTo((table < end) ? table : end);
            pose->landing = 1u;
            pose->landing_end = end;
        }
    }

    do
    {
        FTParts *parts = ftGetParts(dobj);
        const AObjEvent16 *script = NULL;
        u32 joint_id = 0u;
        u32 bit = 0u;
        u32 *bits = bound;
        u32 *stale = pose->stale_kinds;

        if (room-- == 0u)
        {
            ndsFtPoseClear(pose);
            gNdsFtPoseBindFull++;
            return FALSE;
        }
        if (parts != NULL)
        {
            joint_id = parts->joint_id;
            if (joint_id < 64u)
            {
                bit = 1u << (joint_id & 31u);
                bits += joint_id >> 5;
                stale += joint_id >> 5;
                *bits |= bit;
            }
        }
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
                    ndsRelocResolvePointerFromFileBase(
                        file, (const void *)(uintptr_t)raw, sizeof(u32));
            }
        }
        joint->dobj = dobj;
        {
            /* joint_id, body and ending 0, then no track on any id. */
            NdsFtPoseWord *words = (NdsFtPoseWord *)(void *)&joint->joint_id;
            const u32 body = ((parts == NULL) ||
                              (joint_id >= nFTPartsJointCommonStart)) ? 1u : 0u;

            words[0] = joint_id | (body << 8) |
                ((u32)NDS_FT_POSE_NO_SLOT << 24);
            words[1] = words[2] = NDS_FT_POSE_NO_SLOT * 0x01010101u;
            joint->slot_of_track[9] = NDS_FT_POSE_NO_SLOT;
        }
        if (script != NULL)
        {
            /* The joint's own tracks stay without a kind, so that a generic
             * player reaching it finds nothing to evaluate. */
            if ((bit == 0u) || ((*stale & bit) != 0u))
            {
                AObj *aobj;

                for (aobj = dobj->aobj; aobj != NULL; aobj = aobj->next)
                {
                    aobj->kind = nGCAnimKindNone;
                }
                *stale &= ~bit;
            }
            dobj->anim_joint.event16 = (AObjEvent16 *)script;
            dobj->anim_wait = AOBJ_ANIM_CHANGED;
            dobj->anim_frame = anim_frame;
            joint->script = script;
            joint->frame = (s32)ndsAnimFloatBits(anim_frame);
            due[entry] = 0;
            pose->last_run = entry;
            scripts++;
        }
        else
        {
            dobj->anim_wait = AOBJ_ANIM_NULL;
            due[entry] = NDS_FT_POSE_STOPPED;
        }
        if (parts != NULL)
        {
            parts->is_have_anim = (script != NULL) ? TRUE : FALSE;
        }
        joint++;
        entry++;
        dobj = ndsFtPoseWalkNext(dobj, root);
    }
    while (dobj != NULL);

    pose->joint_mask_lo = bound[0];
    pose->joint_mask_hi = bound[1];
    pose->entry_count = (u8)entry;
    pose->bound = 1u;
    pose->attach_pending = 1u;
    gNdsFtPoseBinds++;
    NDS_DIAG(gNdsFighterNaturalMotionFigatreeAttachCount += scripts);
    NDS_DIAG(gNdsFighterNaturalMotionFigatreeNullCount += (u32)entry - scripts);
    {
        const u32 live = ndsAObjLiveCount();

        if (live > gNdsFtPoseAObjLiveMax)
        {
            gNdsFtPoseAObjLiveMax = live;
        }
    }
    return TRUE;
}

void ndsFtPoseNoteKinds(DObj *dobj)
{
    NdsFtPose *pose = ndsFtPoseFind(dobj->parent_gobj);
    const FTParts *parts = ftGetParts(dobj);

    if ((pose != NULL) && (parts != NULL) && (parts->joint_id < 64u))
    {
        pose->stale_kinds[parts->joint_id >> 5] |=
            1u << (parts->joint_id & 31u);
    }
}

void ndsFtPoseUnbind(GObj *gobj)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);

    if ((pose != NULL) && (pose->bound != 0u))
    {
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
void ndsFtPosePlay(NdsFtPose *pose, u32 body);
const AObjEvent16 *ndsFtPoseKeys(NdsFtPose *pose, u32 e,
                                 const AObjEvent16 *pc, u32 command,
                                 u32 payload, s32 rel);
void ndsFtPoseParseWhole(NdsFtPose *pose, u32 e, s32 wait);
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
NDS_FT_POSE_AT(DObj, flags, 84);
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

/* A track's first value key in a clip reads the source AObj's old target
 * (ftanim.c: value_base = value_target), and the source's AObj outlives the
 * clip that made it; the engine's slot starts at 0. No BattleShip clip's first
 * key carries a payload (all 1,736 AObj16 files, 2026-10-12), so none reads
 * that base, but 46 Remix clips do: Sheik's neutral special begins her hip's
 * scale X/Z on a 7-frame line, and from 0 the hip was singular -- the hurtbox
 * inversion's own infinite loop (gmcollision.c:256, "zero div in
 * gcSetInvMatrix()"), a frozen match on Sector Z. The joint's pose float is
 * what the previous clip left there: its old target wherever that clip ended
 * its segment. Rotation and scale only; a translate-scaled fighter's float is
 * not the track's value. */
s32 __attribute__((noinline, cold))
ndsFtPoseSeedBase(const DObj *dobj, u32 i, s32 target)
{
    s32 q;

    if ((i >= 3u) && (i <= 6u))
    {
        return target;
    }
    q = ndsAnimF32ToFixed(*(const f32 *)(const void *)
                            ((const u8 *)dobj + sNdsFtPoseStoreOffset[i]),
                        NDS_AQ_VF);
    if (sNdsFtPoseShiftVal[i] != 0u)
    {
        q = (q + (1 << (sNdsFtPoseShiftVal[i] - 1u))) >> sNdsFtPoseShiftVal[i];
    }
    return (q > 32767) ? 32767 : ((q < -32768) ? -32768 : q);
}

/* Linear's Q16 rate: two Q12 integers divided, magnitude rounded to nearest,
 * battleship_ftanim.c's own arm. */
s32 __attribute__((noinline, target("arm")))
ndsFtPoseLinearRate(s32 base, s32 target, u32 frames, u32 i)
{
    s32 d = ((target << sNdsFtPoseShiftVal[i]) -
             (base << sNdsFtPoseShiftVal[i])) << (NDS_AQ_RF - NDS_AQ_VF);
    u32 h = frames >> 1;

    return (d < 0) ? -(s32)(((u32)(-d) + h) / frames) :
                     (s32)(((u32)d + h) / frames);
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
        gNdsFtPoseTrackOverflow++;
        slot = NDS_FT_POSE_SPARE;
    }
    else
    {
        pose->pool_used = slot + 1u;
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
        value *= (&pose->scales[pose->joints[tracks->entry[slot]].joint_id].x)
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
ndsFtPosePlayPaths(NdsFtPose *pose, u32 body)
{
    u32 slot;

    for (slot = 0u; slot < pose->pool_used; slot++)
    {
        const NdsFtPoseSet *set = &pose->tracks->set[NDS_FT_POSE_WORD(slot)];
        u32 moves;

        if ((set->path & ((body != 0u) ? ~0u : set->root) &
             NDS_FT_POSE_BIT(slot)) != 0u)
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

static void ndsFtPoseFindLastRun(NdsFtPose *pose)
{
    while ((pose->last_run >= 0) &&
           (pose->due[pose->last_run] == NDS_FT_POSE_STOPPED))
    {
        pose->last_run--;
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

/* The first update after a bind: AOBJ_ANIM_CHANGED's `anim_wait = -anim_frame`
 * and every joint's first commands. */
static void __attribute__((noinline, target("arm")))
ndsFtPoseStart(NdsFtPose *pose, u32 speed_bits)
{
    s32 next = NDS_FT_POSE_STOPPED;
    u32 e;

    pose->now = 0;
    pose->whole = (speed_bits == NDS_FT_POSE_ONE_BITS) ? 1u : 0u;
    for (e = 0u; e < pose->entry_count; e++)
    {
        NdsFtPoseJoint *joint = &pose->joints[e];
        const u32 frame_bits = (u32)joint->frame;
        int32_t frame = 0;

        if (pose->due[e] == NDS_FT_POSE_STOPPED)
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
        ndsFtPoseParseWhole(pose, e, -frame);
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

/* The clock's other ticks: a bind's first, a speed other than 1, a joint that
 * stopped while the body was held, other translate scales. Returns the entry
 * whose anim_frame the GObj takes. */
static s32 __attribute__((noinline))
ndsFtPoseStepAny(NdsFtPose *pose, const Vec3f *scales, u32 speed_bits,
                 u32 held)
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
        pose->attach_pending = 0u;
        pose->frame_entry = -1;
        pose->phase_q += speed_q;
        ndsFtPoseStart(pose, speed_bits);
        return pose->frame_entry;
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

sb32 NDS_FT_POSE_TICK
ndsFtPoseUpdate(GObj *gobj, FTStruct *fp, Vec3f *translate_scales,
                     u32 *owned_mask_lo, u32 *owned_mask_hi)
{
    NdsFtPose *pose = ndsFtPoseFind(gobj);
    const DObj *root;
    u32 speed_bits;
    u32 body;
    u32 held;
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
    if ((pose->landing != 0u) && (pose->attach_pending == 0u))
    {
        ndsFtPoseLanded(pose);
    }
    body = ((gNdsFtPoseEvalTick != 0u) ||
            (pose->attach_pending != 0u)) ? 1u : 0u;
    pose->body_evaluated = (u8)body;
    held = pose->held;
    pose->held = (u8)((body != 0u) ? 0u : (held + 1u));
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
    published = pose->last_run;
    if ((speed_bits == NDS_FT_POSE_ONE_BITS) && (pose->whole != 0u) &&
        (pose->attach_pending == 0u) && (pose->ending == 0u) &&
        (pose->scales == translate_scales) && (pose->backward == 0u))
    {
        ndsFtPoseStepWhole(pose);
    }
    else
    {
        published = ndsFtPoseStepAny(pose, translate_scales, speed_bits, held);
    }
    if (published >= 0)
    {
        const s32 frame = pose->joints[published].frame;

        gobj->anim_frame = (pose->whole != 0u) ?
            ndsFtPoseWholeF32(frame + pose->now) : ndsAQStore(frame);
    }
    if ((gobj->flags & GOBJ_FLAG_NOANIM) == 0u)
    {
        ndsFtPosePlay(pose, body);
    }
    if (pose->ending != 0u)
    {
        ndsFtPoseSettle(pose, body);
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
    for (e = 0u; e < pose->entry_count; e++)
    {
        if ((pose->joints[e].dobj == dobj) &&
            (pose->due[e] != NDS_FT_POSE_STOPPED))
        {
            pose->due[e] = NDS_FT_POSE_STOPPED;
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
