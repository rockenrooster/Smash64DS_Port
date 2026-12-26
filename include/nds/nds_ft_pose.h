#ifndef NDS_FT_POSE_H
#define NDS_FT_POSE_H

/* P2-2p6 -- the fighter figatree pose engine (owner ruling 2026-08-23: "do
 * both" -- precomputed/compact pose evaluation AND 30 Hz pose evaluation).
 *
 * WHAT IT REPLACES. For every fighter joint bound to a figatree the source
 * runs, per 60 Hz tick, `ftAnimParseDObjFigatree` (the script cursor, a walk
 * of the joint's linked AObj list to rebuild a track table, one AObj per
 * written track) followed by `gcPlayDObjAnimJoint` (a second walk of the same
 * list, one Hermite/linear/step evaluation per node, one f32 store per track).
 * On the four-CPU arm that lane is ~170K ARM9 ticks per presented frame
 * (`artifacts/performance/2026-08-23_p2-2-fourcpu-profile128-promoted/`):
 * `gcPlayDObjAnimJoint` 38K, `ndsAnimValueQ` 36K, the parser 28K,
 * `ndsFTParamsInvalidateSubtree` 27K, `ftParamUpdateAnimKeys` 18K, the track
 * table rebuild 6K, and the list walks are memory stalls on 36-byte nodes
 * scattered through the arena.
 *
 * WHAT IT IS. The SAME script state machine and the SAME Q12 evaluator
 * (`ndsAnimEvalQ`, one body shared through `nds_anim_fixed.h`) over compact
 * per-fighter state: a pool of up to 128 fixed-point tracks, no list, indexed
 * by a ten-entry slot map a joint fills on a track's first write exactly where
 * the source would have called `gcAddAObjForDObj`. The frame counts the motion
 * scripts consume (the GObj's `anim_frame`, `ms->script_wait`,
 * `ftAnimEndCheckSetStatus`) are the source's own; the pose values are the Q12
 * values the generic evaluator produces.
 *
 * WHAT A TICK COSTS (2026-12-21, four-CPU matches: 18 running joints and 71
 * tracks a fighter). Half the tracks are Steps already taken: their value
 * cannot move until their next key, so they are stored again and not
 * evaluated. The other half are mostly Cubic rotations in groups that one key
 * command wrote together, and share their Hermite basis. At speed 1 the clock
 * is one counter, and only a joint whose wait runs out is looked at.
 *
 * THE 30 Hz HALF (`NDS_FT_POSE_HOLD`). The clock runs every tick -- that is
 * gameplay frame data. The EVALUATION of the common (body) joints runs on the
 * last logic tick of each presented frame and on the tick a figatree is
 * attached (`ftMainSetStatus`'s own first play, the transition pose the owner
 * refused to lose on 2026-08-16), and is held on the other tick. The joints
 * below `nFTPartsJointCommonStart` -- TransN, XRotN, YRotN, the source's
 * materialised "hidden parts" that drive `fp->anim_vel` and the whole-body
 * rotation -- are evaluated every tick: `ftphysics.c:172/397-425` turns the
 * TransN delta into velocity, so holding it would change positions, not just a
 * hurtbox. The accepted deviation is exactly the board's: body hurtboxes read
 * one tick stale on the held tick. `gNdsFtPoseEvalTick` is published by the
 * battle's update loop (`taskman_seam.c`).
 *
 * A NEW CLIP'S BODY IS POSED WHEN IT IS LOOKED AT (2026-12-22). A status change
 * poses a clip that the next one may replace in the same tick, and the clip it
 * asks for is still on its way from the card, while nobody asks where a hand is
 * before the draw. So in a battle's tick the update that starts a clip -- and one
 * that ends it, for a status change mostly follows -- evaluates the root's
 * joints, which move the fighter, and leaves the body's owed: whoever is about
 * to read or change a body joint calls ndsFtPoseLook first, and the tick's end
 * makes the rest (ndsFtPoseTickEnd). A clip's first commands wait with it, and
 * its slot table too where no root joint needs one. What a reader finds, and
 * what the tick leaves behind, is what the evaluation in place gave: the pose's
 * phase and scales stand still between two updates, and an evaluation the next
 * one overwrites unread was of no use. (Every update left the body owed at
 * first: 630 ticks a tick for nothing where no status changes.)
 *
 * A CLIP'S START IS COPIED IN (2026-12-22). From frame 0 the first commands of a
 * clip leave some 78 tracks behind that depend on nothing but the clip, and
 * parsing them was the dearest part of a status change, ~25K ticks. The pack
 * keeps what they leave right before the clip (generate_battlepack_anim.py,
 * "the start image"); the engine writes it into its tracks, with the first
 * values into the joints -- at the start of its segment a track is at its base --
 * and goes on parsing behind the commands. Any other start, and a clip without
 * an image, takes the parser as ever. */

#include <ft/fighter.h>
#include <sys/objman.h>


#define NDS_FT_POSE_TRACKS 10u
#define NDS_FT_POSE_FIGHTERS 4u
#define NDS_FT_POSE_NO_SLOT 0xffu
/* Tracks one fighter's current clip can hold. The roster-wide maximum per clip
 * is 127 (Kirby's FTKirbyAnim181; Mario 93, Fox 99, Luigi 81, DK 87 -- measured
 * over every AObj16 file in the bank, 2026-08-23), so 128 fits every clip of
 * every fighter with no runtime growth. A clip that needed more would count on
 * gNdsFtPoseTrackOverflow and leave its extra tracks still, never crash. */
#define NDS_FT_POSE_POOL 128u
/* The overflow track: written by the parser, never evaluated. */
#define NDS_FT_POSE_SPARE NDS_FT_POSE_POOL
#define NDS_FT_POSE_SET_WORDS ((NDS_FT_POSE_POOL / 32u) + 1u)

/* One track: 20 bytes, all its evaluation reads.
 *
 * `word` is the Q12 phase of a moving track, kept relative to the pose's
 * `phase_q` so that no tick writes it. A track in the `fixed` set holds its
 * value's binary32 bits there instead, and its phase in the rate words (both
 * zero while the value cannot move).
 *
 * `length_invert` is the source field of that name: Cubic's Q30 reciprocal,
 * Step's Q12 frame count. The source's Linear `rate_base` is kept apart
 * (NdsFtPoseTracks' `rate_linear_q`, Q16), because a command without a payload
 * leaves whichever of the two it does not write at its prior value: Samus
 * Catch joint 33 is one such case (SetValBlock TRAX|TRAZ with no payload), and
 * aliasing the two makes the default Q30 reciprocal look like an enormous Q16
 * rate.
 *
 * The four s16 words are the figatree's own authored arguments, shifted into
 * Q12 at evaluation by the track class (rotation <<3, translate <<10/<<7,
 * scale <<0) -- except the two non-shift classes (scale rates, whose 2^-13
 * frac rounds, and TraI, whose frac is not a power of two), which the parser
 * stores already in Q12 because both fit an s16. */
typedef struct NdsFtPoseTrack
{
    s32 word;
    u32 *dst;                           /* the DObj float; TraI's SYInterpDesc */
    s32 length_invert;
    s16 value_base;
    s16 value_target;
    union
    {
        struct
        {
            s16 rate_base;
            s16 rate_target;
        };
        s32 fixed_phase;
    };
} NdsFtPoseTrack;

/* Who evaluates 32 tracks, a bit each, the first the top bit. A track with a
 * kind is in exactly one of the first four while its joint runs. */
typedef struct NdsFtPoseSet
{
    u32 turn;                           /* moving Cubic rotations */
    u32 other;                          /* every other value that can move */
    u32 fixed;                          /* values that cannot until a new key */
    u32 path;                           /* TraI */
    u32 root;                           /* tracks of the joints below
                                         * nFTPartsJointCommonStart */
} NdsFtPoseSet;

typedef struct NdsFtPoseTracks
{
    NdsFtPoseSet set[NDS_FT_POSE_SET_WORDS];
    NdsFtPoseTrack track[NDS_FT_POSE_POOL + 1u];
    s32 rate_linear_q[NDS_FT_POSE_POOL + 1u];
    /* The Q kind (5 Step, 6 Linear, 7 Cubic), 0 for a track the script created
     * but gave no kind; with NDS_FT_POSE_KIND_FIXED while in the fixed set,
     * and with NDS_FT_POSE_KIND_LAST once its joint ended: `word` is its last
     * value. */
    u8 kind[NDS_FT_POSE_POOL + 1u];
    u8 id[NDS_FT_POSE_POOL + 1u];       /* the track id from JointStart */
    u8 entry[NDS_FT_POSE_POOL + 1u];    /* a TraI track's joint */
} NdsFtPoseTracks;
/* A block begins at a multiple of this, so a track's number is the low byte of
 * its place in `kind` (ndsFtPoseTakeJoints). */
#define NDS_FT_POSE_TRACKS_ALIGN 256u
#define NDS_FT_POSE_KIND_FIXED 0x80u
#define NDS_FT_POSE_KIND_LAST 0x40u

typedef struct NdsFtPoseJoint
{
    DObj *dobj;
    const AObjEvent16 *script;          /* the cursor */
    s32 frame;                          /* anim_frame: whole clock, the frame
                                         * less pose->now; else binary32 bits */
    u8 joint_id;                        /* fp->joints[] index, scale index */
    u8 body;                            /* at/after nFTPartsJointCommonStart */
    u8 ending;                          /* its last evaluation is still due */
    u8 slot_of_track[NDS_FT_POSE_TRACKS];   /* track id -> pool index, or
                                             * NO_SLOT */
} NdsFtPoseJoint;

/* A joint that is not running, in `due`: no whole wait and no binary32 one. */
#define NDS_FT_POSE_STOPPED 0x7fffffff

/* THE TARGETS THAT OUTLIVE A CLIP. The source's AObjs keep their last target when
 * the next clip is bound (gcAddDObjAnimJoint clears the kind alone), and a track
 * whose first key in a clip brings frames goes on from it. No clip of BattleShip's
 * begins one so, but 46 of Remix's do: the capes of Marth, Roy and Ike swing from
 * one move into the next that way, 12 tracks, and Sheik has 9. A track that has
 * been asked for once is kept here from bind to bind; there is room for more than
 * any of them asks. (An old target rate is not kept: the one track that begins
 * with a curve never had one.) */
#define NDS_FT_POSE_OLD_TARGETS 20u
typedef struct NdsFtPoseOldTarget
{
    s16 target;                         /* as the figatree has it */
    u8 joint_id;
    u8 track;
} NdsFtPoseOldTarget;

typedef struct NdsFtPose
{
    GObj *gobj;                         /* owner, NULL while the slot is free */
    u32 heap_generation;                /* arena generation this was carved in */
    NdsFtPoseTracks *tracks;
    NdsFtPoseJoint *joints;             /* capacity entries, in walk order */
    s32 *due;                           /* one a joint: whole clock, the `now`
                                         * its anim_wait reaches 0 at; else
                                         * anim_wait's binary32 bits */
    const Vec3f *scales;                /* the translate scales the fixed
                                         * values carry */
    u32 joint_mask_lo;                  /* bound fp->joints IDs 0..31 */
    u32 joint_mask_hi;                  /* bound fp->joints IDs 32..63 */
    s32 phase_q;                        /* Q12 frames played since the bind */
    s32 now;                            /* the whole clock: ticks since the bind */
    s32 next_due;                       /* the least `due` (whole clock) */
    s32 last_run;                       /* the last running entry, -1: none */
    s32 frame_entry;                    /* the last to write anim_frame at a
                                         * Loop or End */
    u32 pool_used;                      /* tracks handed out since the bind */
    u8 capacity;                        /* joints[] length */
    u8 entry_count;                     /* entries bound by the last attach */
    u8 bound;                           /* a figatree is attached */
    u8 attach_pending;                  /* first update after a bind: every
                                         * joint parses and evaluates */
    u8 body_evaluated;                  /* last update evaluated the body */
    u8 whole;                           /* the clock counts whole frames */
    u8 ending;                          /* some joint's last evaluation is due */
    u8 paths;                           /* the clip has a TraI track */
    u8 backward;                        /* anim_speed is negative: nothing is
                                         * fixed */
    u8 held;                            /* updates since the body was last
                                         * evaluated */
    u8 landing;                         /* the clip was not all there at the
                                         * last update */
    u8 owed;                            /* the last update's evaluation of the
                                         * body is still to be made */
    s32 held_q;                         /* their speeds' sum, Q12 (the whole
                                         * clock's are `held` ones) */
    u32 stale_kinds[2];                 /* joint IDs whose AObjs may have
                                         * kinds (ndsFtPoseNoteKinds) */
    const void *landing_end;            /* where a landing clip ends */
    u8 late;                            /* NDS_FT_POSE_LATE_*: what of the
                                         * bind waits for a look at the body */
    u8 roots;                           /* entries below
                                         * nFTPartsJointCommonStart */
    u8 extras;                          /* NDS_FT_POSE_EXTRA/_PARTLESS: some
                                         * joint is not one that a status change
                                         * puts back to its rest */
    u8 common_end;                      /* past the last of those, by ID */
    void **table;                       /* a late clip's slot table, where the
                                         * clip begins, and the clip's size */
    u32 table_bytes;
    const FTAttributes *common_attr;    /* whose common_end that is */
    const u32 *image;                   /* the clip's start image, or NULL */
    u8 listed;                          /* joints[] is the fighter's tree as it
                                         * stands (ndsFtPoseJointsChanged) */
    u8 taken;                           /* the image gave this update's values
                                         * too: nothing is left to play */
    f32 *kept;                          /* a body float that status code wrote
                                         * on top of the pose owed, or NULL */
    f32 kept_was;                       /* what it was before */
    u8 rests;                           /* NDS_FT_POSE_REST_*: the locked joints
                                         * go to rest (ndsFtPoseThenRest) */
    u8 old_count;                       /* how many of the next there are */
    u8 seeks;                           /* a start in a clip's middle: its keys
                                         * are not the clip's first */
    NdsFtPoseOldTarget *old;
} __attribute__((aligned(32))) NdsFtPose;
/* An ID past the fighter's DObjDesc rows; a DObj without FTParts. */
#define NDS_FT_POSE_EXTRA 1u
#define NDS_FT_POSE_PARTLESS 2u
/* Behind the pose that is owed; or before it, another update having come since the order:
 * that one's values go over the rest, where its clip has any for those joints. */
#define NDS_FT_POSE_REST_OVER 1u
#define NDS_FT_POSE_REST_UNDER 2u
/* The joints' first commands; and their scripts. */
#define NDS_FT_POSE_LATE_START 1u
#define NDS_FT_POSE_LATE_TABLE 2u

/* A clip on its way from the card (reloc_backend_motion_cache.c): how many
 * are, where the one at `clip` ends (NULL: it is all there), and the wait for
 * the bytes below `end`. */
extern u32 gNdsAnimLandings;
const void *ndsAnimClipLandingEnd(const void *clip);
void ndsAnimClipLandTo(const void *end);

/* Published by the battle update loop: 1 on the last source tick of a
 * presented frame (the pose the draw will show), 0 on the others. */
extern volatile u32 gNdsFtPoseEvalTick;

/* Counters. `used` so --gc-sections cannot drop them out from under a
 * verifier. */
extern volatile u32 gNdsFtPoseBinds;
extern volatile u32 gNdsFtPoseBindFull;
extern volatile u32 gNdsFtPoseUpdates;
extern volatile u32 gNdsFtPoseStepped;
extern volatile u32 gNdsFtPoseUnbinds;
/* Slot ownership is deliberately separate from motion bind/unbind activity.
 * One live fighter can bind many motions into the same slot, and Release can
 * return an already-unbound slot.  These counters answer the fixed-pool
 * question directly instead of treating binds-unbinds as an ownership count. */
extern volatile u32 gNdsFtPoseSlotClaims;
extern volatile u32 gNdsFtPoseSlotReleases;
extern volatile u32 gNdsFtPoseSlotLive;
extern volatile u32 gNdsFtPoseSlotLiveMax;
extern volatile u32 gNdsFtPoseTrackOverflow;
extern volatile u32 gNdsFtPoseAObjLiveMax;

/* lbCommonAddFighterPartsFigatree's walk over root's subtree (TopN->child),
 * an entry of `figatree` a joint, with gcAddDObjAnimJoint's setup
 * (sys/objanim.c:137) of each joint that gets a script; the port wrapper's
 * admission test is left out, a fighter's figatree being what this is. The
 * entries are offsets into the `size` bytes at `base`; any that is not one is
 * resolved the long way. `image` is the clip's start image or NULL.
 * `anim_frame` is ftMainSetStatus's frame_begin. FALSE,
 * with the engine off, when no slot holds the tree: the caller binds every
 * joint generically. */
extern u32 gNdsFtBindCount[4];      /* a player's motions bound, by whoever calls this */
sb32 ndsFtPoseBindTree(DObj *root, void **figatree, const u8 *base, u32 size,
                       const u32 *image, f32 anim_frame);

/* A joint of this fighter's tree was added, ejected or linked elsewhere: the
 * next bind walks it again. */
void ndsFtPoseJointsChanged(const GObj *gobj);

/* A generic script was attached to this joint, a fighter's or not: its AObjs
 * may have kinds until the next figatree bind clears them. */
void ndsFtPoseNoteKinds(DObj *dobj);

/* Something other than a figatree attach re-targeted this fighter's joint
 * animation (the event32 shield/guard pose); the engine steps aside until the
 * next figatree bind. */
void ndsFtPoseUnbind(GObj *gobj);

/* The fighter is being destroyed. Unlike Unbind, which retains ownership for
 * a live fighter whose joints were temporarily re-targeted, Release returns
 * the pose slot to the same-scene free pool so CSS destroy/rebuild cycles can
 * reuse its arena-backed storage. */
void ndsFtPoseRelease(GObj *gobj);

/* The per-tick update for one fighter. Returns TRUE when the engine owns this
 * fighter's figatree animation this tick (the caller must then skip the
 * generic parse/play and run only the MObj material animations), FALSE when
 * the generic path must run. `translate_scales` is ftParamUpdateAnimKeys'
 * own resolution of `fp->attr->translate_scales`, or NULL.
 *
 * The masks are the current bind's exact fp->joints[] ownership.
 * Export them with this lookup because the caller immediately walks that
 * indexed table; asking ndsFtPoseOwnsJoint once per joint would rescan all
 * four pose slots for information this lookup already has in hand. */
sb32 ndsFtPoseUpdate(GObj *gobj, FTStruct *fp, Vec3f *translate_scales,
                     u32 *owned_mask_lo, u32 *owned_mask_hi);

/* Something else plays this joint from here on (GuardOn's shield pose on
 * YRotN) while the rest of the figatree runs. The source stops the joint with
 * `anim_wait = AOBJ_ANIM_NULL`; the engine does not read that field back. */
void ndsFtPoseJointTaken(DObj *dobj);

/* TRUE only for an indexed fighter joint that belongs to the current compact
 * figatree bind. BattleShip ATTACHES by TopN hierarchy walk but PLAYS by the
 * complete fp->joints[] table (ftparam.c:380/406). Hidden / alternate joints
 * outside the hierarchy therefore remain generic-player owned even while the
 * compact engine owns the hierarchy. */
sb32 ndsFtPoseOwnsJoint(GObj *gobj, u32 joint_id);

/* Re-apply the current pose without advancing (ftParamUpdateAnimKeys'
 * `motion_id == -2` arm, which the source plays with anim_wait forced to END).
 * Returns TRUE when the engine owns the fighter. */
sb32 ndsFtPoseReapply(GObj *gobj, FTStruct *fp, Vec3f *translate_scales);


/* TRUE when the engine evaluated this fighter's body pose on the current tick
 * (or the fighter is not engine-owned); FALSE on a held tick, which lets
 * ftParamsUpdateFighterPartsTransform skip its invalidation walk. */
sb32 ndsFtPoseBodyChangedThisTick(GObj *gobj);

/* The fighters whose body's evaluation is owed, a bit a pose slot. */
extern u32 gNdsFtPoseOwed;
extern u32 gNdsFtPoseMayOwe;
void ndsFtPoseSettleAll(void);

/* A battle's tick: from Begin to End it may be. */
static inline void ndsFtPoseTickBegin(void)
{
    gNdsFtPoseMayOwe = 1u;
}

static inline void ndsFtPoseTickEnd(void)
{
    gNdsFtPoseMayOwe = 0u;
    if (gNdsFtPoseOwed != 0u)
    {
        ndsFtPoseSettleAll();
    }
}

void ndsFtPoseLookSlow(const GObj *gobj);
void ndsFtPoseLookJointSlow(const DObj *joint);

/* A body joint of this fighter is about to be read, or changed from what it
 * is. */
static inline void ndsFtPoseLook(const GObj *gobj)
{
    if (gNdsFtPoseOwed != 0u)
    {
        ndsFtPoseLookSlow(gobj);
    }
}

/* This joint's place is about to be worked out, up its chain of parents (a root
 * joint has only root joints there). */
static inline void ndsFtPoseLookJoint(const DObj *joint)
{
    if (gNdsFtPoseOwed != 0u)
    {
        ndsFtPoseLookJointSlow(joint);
    }
}

/* The fighter's locked joints are to take their rest over the pose his new clip
 * begins with (ndsP4AnimLocksRest). TRUE: that pose is still owed, and they do when it
 * is made (ndsP4AnimLocksRestNow); FALSE: there is none, the caller does it. `rests`
 * FALSE takes the order back. */
sb32 ndsFtPoseThenRest(const GObj *gobj, sb32 rests);

/* Status code is about to write `*at`, a float of a body joint, whatever it is
 * now: the pose owed leaves it alone. */
void ndsFtPoseKeep(const GObj *gobj, f32 *at);

/* The status setter: it is about to change the fighter's joints (Leave), and it
 * has put the common ones back to their rest to bind the next clip, so that
 * what was owed of the last is void (Forgo). */
void ndsFtPoseLeave(const GObj *gobj);
void ndsFtPoseForgo(const GObj *gobj);

#endif /* NDS_FT_POSE_H */
