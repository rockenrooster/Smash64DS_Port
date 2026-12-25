/* The steady draw: a fighter whose list is the last one's but for its pose, its
 * tint and the camera (2026-12-21). Included by renderer_adapter_fighter.c after the
 * lean path, whose statics it reads; not in CFILES.
 *
 * ndsFighterDisplayContractSubmit proves a fighter's list on every draw: the
 * head or its replay, the plan, the status, the model file, the materials, the
 * list's textures, its tints and its light. That is about 8 KB of code, the
 * whole instruction cache, so each of four fighters fetched it again. Nearly
 * always nothing has moved, and what such a draw then does is the pose kernel,
 * one projection and one transfer.
 *
 * So a draw that took the lean path's quiet way leaves its list armed here,
 * and the next one asks every input the proofs read whether it moved: the
 * writers' serials, and the words themselves where no writer counts. If none
 * did, the list is posed and sent from this file. If any did, nothing has been
 * written that the submit does not write itself: it draws as it always has,
 * and arms the list again. */

typedef struct NDSFtrSteady
{
    const FTStruct *fp;         /* NULL: not armed */
    const GObj *gobj;
    u32 serial;                 /* the memo fill + 1 its preambles are from */
    u32 run_mode;
    u32 owner_slot;
    s32 pkind;
    u32 content;
    u32 sites;                  /* NDS_FTR_LEAN_SITES_* */
    NDSFtrLeanSteadyList list;
    u32 *mv_sites[NDS_FTR_LEAN_ROOT_MAX];
} NDSFtrSteady;

static NDSFtrSteady sNdsFtrSteady[GMCOMMON_PLAYERS_MAX];

#if NDS_TICK_HUD
/* Steady draws, and what kept the others from it (the order of the checks in
 * ndsFtrSteadyReady); 0 is the draws, 7 how many of them found a part or a picture
 * set again to what it was, or to another the list holds. */
volatile u32 gNdsFtrSteadyCount[8];
#define NDS_FTR_STEADY_COUNT(index) (gNdsFtrSteadyCount[index]++)
#else
#define NDS_FTR_STEADY_COUNT(index) ((void)0)
#endif

/* A HELD LOOK (2026-12-22). A fighter that takes another hand, face or form gets
 * another list. Eight four-player matches made one 18 times in 25 seconds, for
 * 190K ticks and up to 490K, and what changed the look -- a hit, a new move --
 * had made the tick long as well: most of the frames that missed their retrace
 * were these. So where the frame has no room for it, the draw poses the armed
 * list once more, and the new one is made in the next frame that has. The old
 * hand shows for a sixtieth of a second, three at most; a frame that has the
 * time shows the new one at once, as before.
 *
 * What the look takes is told by the display lists his joints name now, for a list
 * remembers which it was shown for: the slot has it, 28K ticks (with an eye shut 70K);
 * it is the one on the screen with other pictures, up to 90K; or it is a new one, 80K
 * to 290K. How much of that one is walked cannot be told so, and to guess it by what
 * the slot has drawn before does no better than one number for all (2026-12-23,
 * simulated on 498 looks of four matches).
 *
 * The room is the frame's own (2026-12-23). Until then the queue's was good enough,
 * which nearly always is: no look waited, and nearly half of the frames longer than a
 * refresh had a new list in them.
 *
 * Another form does not wait (2026-12-24): Samus's ball, Kirby's stone, Crash's spin
 * and the body after it. Nor does a look without a joint the old one shows, for the new
 * pose says nothing of it: Link's hookshot stood out of his shield at its full length,
 * and Mr. Game & Watch's tool hung in the air beside him. */
#define NDS_FTR_HOLD_ROOM_HELD 55000u
#define NDS_FTR_HOLD_ROOM_PICTURES 95000u
#define NDS_FTR_HOLD_ROOM_NEW 130000u
#define NDS_FTR_HOLD_DRAWS 3u
#define NDS_FTR_HOLD_FORM 3u            /* joints more that show: another form */
static u8 sNdsFtrHeld[GMCOMMON_PLAYERS_MAX];    /* held draws in a row */
#if NDS_TICK_HUD
volatile u32 gNdsFtrHoldMode;           /* lab: 1 never, 2 wherever it may */
volatile u32 gNdsFtrHoldCount[8];       /* held draws, holds that ran out,
                                           rehearsals put off; looks shown after
                                           none, 1, 2 and 3 held draws; forms that
                                           would have waited */
#define NDS_FTR_HOLD_COUNT(index) (gNdsFtrHoldCount[index]++)
#else
#define NDS_FTR_HOLD_COUNT(index) ((void)0)
#endif

/* The set of display lists `fp` would be drawn with, as half a word: a guess is made
 * of it, no list chosen. */
static u32 ndsFtrSetOf(const FTStruct *fp)
{
    u32 h = (2166136261u ^ gNdsTaskmanHeapGeneration) * 16777619u;
    u32 i;

    h = (h ^ (u32)fp->detail_curr) * 16777619u;
    for (i = 0u; i < ARRAY_COUNT(fp->joints); i++)
    {
        const DObj *joint = fp->joints[i];

        if (joint != NULL)
        {
            h = (h ^ (u32)(uintptr_t)joint->dl ^
                 ((u32)joint->flags << 28)) * 16777619u;
        }
    }
    return h >> 16;
}

/* What `slot`'s fighter would take to be shown as he is now. */
static u32 ndsFtrLookTicks(u32 slot, const FTStruct *fp)
{
    const u32 has = ndsFtrLeanPacketSet(slot, ndsFtrSetOf(fp));

    return (has == nNDSFtrLeanSetHeld) ? NDS_FTR_HOLD_ROOM_HELD :
        (has == nNDSFtrLeanSetShown) ? NDS_FTR_HOLD_ROOM_PICTURES :
                                       NDS_FTR_HOLD_ROOM_NEW;
}

/* TRUE when the list on the screen, `slot`'s, cannot stand for `fp` as he is now: one of
 * its joints shows nothing any more, or NDS_FTR_HOLD_FORM others do. */
static u32 ndsFtrFormMoved(u32 slot, const FTStruct *fp)
{
    const NDSFtrDrawMemoSlot *const memo = &sNdsFtrDrawMemo[slot];
    u32 gone = 0u;
    u32 come = 0u;
    u32 i;
    u32 k;

    for (i = 0u; i < memo->event_count; i++)
    {
        /* A joint with two lists has two events, one behind the other. */
        if ((i == 0u) || (memo->events[i].dobj != memo->events[i - 1u].dobj))
        {
            gone++;
        }
    }
    for (i = 0u; i < ARRAY_COUNT(fp->joints); i++)
    {
        const DObj *const joint = fp->joints[i];

        /* ndsFighterDisplayWalk's tests. */
        if ((joint == NULL) || (joint->dl == NULL) ||
            ((joint->flags & (DOBJ_FLAG_HIDDEN | DOBJ_FLAG_NOTEXTURE)) != 0) ||
            ((fp->nds_p4_content != 0u) &&
             ((((const u32 *)joint->dl)[0] >> 24) == 0xdfu) &&
             (((const u32 *)joint->dl)[1] == 0u)))
        {
            continue;
        }
        for (k = 0u; (k < memo->event_count) && (memo->events[k].dobj != joint); k++)
        {
        }
        if (k < memo->event_count)
        {
            gone--;
        }
        else
        {
            come++;
        }
    }
    return ((gone != 0u) || (come >= NDS_FTR_HOLD_FORM)) ? TRUE : FALSE;
}

/* TRUE when `slot`'s new list should wait. */
static u32 __attribute__((noinline))
ndsFtrHoldLook(u32 slot, const FTStruct *fp)
{
    u32 wait = FALSE;

    if (sNdsFtrHeld[slot] >= NDS_FTR_HOLD_DRAWS)
    {
        NDS_FTR_HOLD_COUNT(1);
    }
#if NDS_TICK_HUD
    else if (gNdsFtrHoldMode != 0u)
    {
        wait = (gNdsFtrHoldMode == 2u) ? TRUE : FALSE;
    }
#endif
    else
    {
        const u32 ticks = ndsFtrLookTicks(slot, fp);

        wait = ((ndsHostBattleOwnTicks() < ticks) ||
                (ndsHostBattleSpareTicks() < ticks)) ? TRUE : FALSE;
    }
    if ((wait != FALSE) && (ndsFtrFormMoved(slot, fp) != FALSE))
    {
        NDS_FTR_HOLD_COUNT(7);
        wait = FALSE;
    }
    if (wait == FALSE)
    {
        NDS_FTR_HOLD_COUNT(3u + sNdsFtrHeld[slot]);
    }
    return wait;
}

static void ndsFtrSteadyDisarm(u32 slot)
{
    if (slot < GMCOMMON_PLAYERS_MAX)
    {
        sNdsFtrSteady[slot].fp = NULL;
    }
}

/* The lean run just sent this slot's list: keep it armed if the next draw
 * could be nothing but its pose and its camera. */
static void __attribute__((noinline))
ndsFtrSteadyArm(u32 slot, const FTStruct *fp, const NDSFtrLeanInstance *inst,
                u32 *const *mv_sites, u32 sites, u32 owner_slot)
{
    NDSFtrSteady *steady;

    if ((slot >= GMCOMMON_PLAYERS_MAX) || (sNdsFtrLeanMemoFromSlot == 0u) ||
        (sNdsIntroTransientActive != FALSE) ||
        (sNdsFtrHeadMemo[slot].valid == 0u) || (fp->fighter_gobj == NULL) ||
        (inst->watch_count == NDS_FTR_LEAN_WATCH_ALL))
    {
        return;
    }
    steady = &sNdsFtrSteady[slot];
    if (ndsFtrLeanPacketSteadyArm(slot, ndsFtrSetOf(fp), &steady->list) == FALSE)
    {
        return;
    }
    memcpy(steady->mv_sites, mv_sites, inst->root_count * sizeof(u32 *));
    steady->gobj = fp->fighter_gobj;
    steady->serial = sNdsFtrLeanMemoFill[slot] + 1u;
    steady->run_mode = gNdsRendererFastRunMode;
    steady->owner_slot = owner_slot;
    steady->pkind = (s32)fp->pkind;
    steady->content = fp->nds_p4_content;
    steady->sites = sites;
    steady->fp = fp;
}

/* `slot`'s fighter is what he was but for the pictures of his materials: an eye that
 * shuts, a mouth. Nearly always the list has shown them before and keeps their words
 * (NDSFtrLeanVariant): TRUE when it shows them now (2026-12-23). Until then the submit
 * found them, 35K to 48K ticks for a list that changes in four words. */
static u32 __attribute__((noinline))
ndsFtrSteadyPictures(u32 slot, NDSFtrLeanInstance *inst)
{
    const MObj *watch[NDS_FTR_LEAN_WATCH_MAX];
    u32 watch_hash[NDS_FTR_LEAN_WATCH_MAX];
    const u32 watch_count = inst->watch_count;
    u32 ident = 2166136261u;
    u32 key = 2166136261u;
    u32 i;

    if ((inst->rebind != 0u) || (inst->reprove != 0u))
    {
        return FALSE;
    }
    memcpy(watch, inst->watch, sizeof(watch));
    memcpy(watch_hash, inst->watch_hash, sizeof(watch_hash));
    inst->watch_count = 0u;
    for (i = 0u; (i < inst->root_count) &&
                 (ndsFtrLeanFoldMaterials(inst, i, &ident) ==
                  inst->material_counts[i]); i++)
    {
        key = (key ^ gNdsFtrLeanRootMaterialKey[i]) * 16777619u;
    }
    if ((i == inst->root_count) && (inst->watch_count != NDS_FTR_LEAN_WATCH_ALL) &&
        (ndsFtrLeanPacketPictures(slot, key) != FALSE))
    {
        inst->ident_live = ident;
        return TRUE;
    }
    /* The submit, or a held look, goes by what was. */
    memcpy(inst->watch, watch, sizeof(watch));
    memcpy(inst->watch_hash, watch_hash, sizeof(watch_hash));
    inst->watch_count = (u8)watch_count;
    return FALSE;
}

/* Somebody has set a part or an eye of `slot`'s fighter since his last draw. TRUE when
 * they are what they were, and the armed list is his still: a grab and what follows it
 * move joints that show nothing, a move gives him the hand he has (2026-12-23). What the
 * submit proves of it (ndsFtrLeanRetuple, ndsFtrLeanProve), without its patch. */
static u32 __attribute__((noinline))
ndsFtrSteadySettle(u32 slot, const FTStruct *fp)
{
    NDSFtrLeanInstance *const inst = &sNdsFtrLeanInstances[slot];

    if ((sNdsFtrHeadMemo[slot].valid == 0u) || (inst->rebind != 0u) ||
        (inst->reprove != 0u) ||
        ((sNdsFtrDrawMemo[slot].valid == 0u) &&
         (ndsFtrPartsStand(slot, fp) == FALSE)))
    {
        return FALSE;
    }
    if (ndsRendererAdapterMaterialIdentity(inst->material_dobjs,
                                           inst->root_count) == inst->ident_live)
    {
        ndsFtrLeanBuildWatch(inst, inst->root_count);
        if (inst->watch_count == NDS_FTR_LEAN_WATCH_ALL)
        {
            return FALSE;
        }
    }
    else if (ndsFtrSteadyPictures(slot, inst) == FALSE)
    {
        return FALSE;
    }
    sNdsFtrDrawMemo[slot].valid = 1u;
    inst->status_gen = sNdsFighterStatusGeneration[slot];
    inst->texpart_serial = sNdsFtrLeanTexPartSerial[slot];
    NDS_FTR_STEADY_COUNT(7);
    return TRUE;
}

/* TRUE when a submit would draw the armed list again with nothing moved but
 * the joints, the camera and the tint of a flash or a team: what ndsFighterDisplayContractCapture,
 * ndsFtrHeadReplay, ndsFtrLeanRun and ndsFtrLeanProve ask before they get
 * there. The camera is brought up to date on the way, as they do.
 *
 * With `may_hold`, also TRUE when only the look has moved and its list should
 * wait (*held is then set). What a held draw reads is the armed list's own: the
 * instance's joints and roots, and the memo's preambles, which nothing fills
 * again before the submit. The materials may be gone: they are not looked at.
 *
 * A fighter out of the picture is drawn in the magnifying glass, by the same list
 * under the glass's projection (renderer_fighter_magnify.c): that draw comes here
 * too. The draw before it only finds him out of the picture, and that is all of it:
 * NDS_FTR_STEADY_AWAY. */
#define NDS_FTR_STEADY_AWAY 2u
static u32 __attribute__((noinline))
ndsFtrSteadyReady(u32 slot, const NDSFtrSteady *steady, FTStruct *fp,
                  const GObj *fighter_gobj, u32 may_hold, u32 *held)
{
    const NDSFtrLeanInstance *inst = &sNdsFtrLeanInstances[slot];
    const NDSFtrHeadMemo *head = &sNdsFtrHeadMemo[slot];
    const NDSRelocLoadedFile *file = inst->owner_file;
    const u32 glass = (fp == sNdsFighterMagnifyFp) ? TRUE : FALSE;
    void *graphics_heap = gSYTaskmanGraphicsHeap.ptr;
    CObj *cobj;
    u32 inputs[NDS_FTR_HEAD_INPUT_WORDS];
    u32 moved = 0u;
    u32 i;

    if ((steady->fp != fp) || (steady->gobj != fighter_gobj) ||
        (steady->serial != sNdsFtrLeanMemoFill[slot] + 1u) ||
        (inst->valid == 0u) ||
        (inst->pre_serial != steady->serial) ||
        (inst->patch_serial != steady->serial) ||
        (inst->heap_gen != gNdsTaskmanHeapGeneration) ||
        (inst->root != fp->joints[nFTPartsJointTopN]))
    {
        NDS_FTR_STEADY_COUNT(1);
        return FALSE;
    }
    if (((glass == FALSE) &&
         ((sNdsFighterMagnifyFp != NULL) ||
          (sNdsFighterDisplayContractLastFrame[slot] ==
           gNdsRendererProfileFrameCount))) ||
        (gNdsFtrDrawMemoRoute.route == 0u) || (NDS_FTR_LEAN_SLOW_WORD() != 0u) ||
        (sNdsIntroTransientActive != FALSE) ||
        (gNdsFtrLeanAlphaPending != 0u) ||
        (gNdsRendererFastRunMode != steady->run_mode) ||
        (gGCCurrentCamera == NULL) || (gGMCameraGObj == NULL) ||
        (gGCCurrentCamera->id != nGCCommonKindMainCamera))
    {
        NDS_FTR_STEADY_COUNT(2);
        return FALSE;
    }
    if (((s32)fp->pkind != steady->pkind) || (fp->is_invisible != FALSE) ||
        (fp->camera_mode == nFTCameraModeEntry) || (fp->dl_link == 19u) ||
        (fp->nds_p4_content != steady->content) ||
        (ndsP4EnvAlpha(fp) != 0xFFu) ||
        (file == NULL) || (file->data != inst->file_data) ||
        (file->asset_id != inst->file_asset) ||
        (file->owner_generation != inst->file_generation) ||
        (file->data_size != inst->file_size))
    {
        NDS_FTR_STEADY_COUNT(3);
        return FALSE;
    }
    cobj = CObjGetStruct(gGMCameraGObj);
    if (cobj == NULL)
    {
        return FALSE;
    }
    ndsFtrCameraRefresh(cobj);
    gSYTaskmanGraphicsHeap.ptr = graphics_heap;
    if ((glass == FALSE) && (fp->status_id != nFTCommonStatusDeadUpStar) &&
        (fp->status_id != nFTCommonStatusDeadUpFall) &&
        (ndsFtrHeadOnScreen(fp, cobj) == FALSE))
    {
        if ((fp->pkind != nFTPlayerKindMan) && (fp->pkind != nFTPlayerKindCom) &&
            (fp->pkind != nFTPlayerKindGameKey))
        {
            NDS_FTR_STEADY_COUNT(6);    /* the source does not ask for him */
            return FALSE;
        }
        if (ndsFtrHeadCull(fp, cobj) != FALSE)
        {
            return NDS_FTR_STEADY_AWAY;
        }
    }
    if (((sNdsFtrDrawMemo[slot].valid == 0u) || (head->valid == 0u) ||
         (inst->rebind != 0u) || (inst->reprove != 0u) ||
         (inst->status_gen != sNdsFighterStatusGeneration[slot]) ||
         (inst->texpart_serial != sNdsFtrLeanTexPartSerial[slot])) &&
        (ndsFtrSteadySettle(slot, fp) == FALSE))
    {
        if ((may_hold == FALSE) || (ndsFtrHoldLook(slot, fp) == FALSE))
        {
            NDS_FTR_STEADY_COUNT(1);
            return FALSE;
        }
        *held = TRUE;
    }
    if (*held == FALSE)
    {
        ndsFtrHeadInputs(inputs, fp, (const void *)fighter_gobj->obj);
        for (i = 0u; i < NDS_FTR_HEAD_INPUT_WORDS; i++)
        {
            moved |= inputs[i] ^ head->in[i];
        }
        for (i = 0u; (moved == 0u) && (i < inst->watch_count); i++)
        {
            moved = ndsRendererAdapterMaterialAnimHash(inst->watch[i]) ^
                inst->watch_hash[i];
            if ((moved != 0u) &&
                (ndsFtrSteadyPictures(slot, &sNdsFtrLeanInstances[slot]) != FALSE))
            {
                NDS_FTR_STEADY_COUNT(7);
                moved = 0u;
                break;
            }
        }
        if (moved != 0u)
        {
            if ((may_hold == FALSE) || (ndsFtrHoldLook(slot, fp) == FALSE))
            {
                NDS_FTR_STEADY_COUNT(4);
                return FALSE;
            }
            *held = TRUE;
        }
    }
    if (ndsFtrLeanPacketSteady(slot, &steady->list) == FALSE)
    {
        NDS_FTR_STEADY_COUNT(5);
        return FALSE;
    }
    return (ndsFtrLeanCameraReady() != FALSE) ? TRUE : FALSE;
}

/* The armed list with this draw's joints, camera, tint and reflections written
 * in. A joint that hangs from another one (a grab's hidden parts) has the table
 * of them made again, as the submit does; FALSE when that is no use either. */
static sb32 ndsFtrSteadyPose(u32 slot, const NDSFtrSteady *steady,
                             const FTStruct *fp)
{
    NDSFtrLeanInstance *const inst = &sNdsFtrLeanInstances[slot];
    const u32 modulate = ndsRendererAdapterFighterColorModulate(fp);
    u32 pass;

    ndsRendererAdapterSetShuffleOffset(fp);
    for (pass = 0u; ndsFtrLeanKernelCompose(
             inst->joints, inst->joint_count, steady->mv_sites,
             sNdsFtrLeanWorlds, steady->sites, sNdsShuffleWorldX,
             sNdsShuffleWorldY, (fp->is_use_animlocks != FALSE) ? 1u : 0u,
             ndsFtrLeanSlowLocal) == FALSE; pass++)
    {
        if ((pass != 0u) ||
            (ndsFtrLeanBuildJoints(inst, fp->joints[nFTPartsJointTopN],
                                   inst->matrix_dobjs,
                                   inst->root_count) == FALSE))
        {
            return FALSE;
        }
    }
    if (inst->alias_dst != 0xffu)
    {
        ndsFtrLeanApplyAlias(inst, steady->mv_sites, steady->sites);
    }
    /* What a draw leaves for the next reader of Link's and Kirby's tables. */
    ndsRendererNativeFighterSetRootProgram(steady->owner_slot, inst->program);
    ndsRendererNativeKirbyTrioSetHeadKey(inst->head_key);
    if (ndsFtrLeanPacketSteadyTint(
            slot, &steady->list, sNdsFtrDrawMemo[slot].preambles,
            inst->event_index, modulate) == FALSE)
    {
        return FALSE;
    }
    return ndsFtrLeanPacketSteadyPatch(
        slot, &steady->list, steady->mv_sites, inst->root_count,
        (fp == sNdsFighterMagnifyFp) ? &sNdsFighterMagnifyProjection :
                                       &sNdsFtrLeanProjection,
        sNdsFtrLeanWorlds, steady->owner_slot, inst->detail);
}

static sb32 ndsFtrBonesDraw(FTStruct *fp, u32 slot);
#if NDS_TICK_HUD
extern volatile u32 gNdsFtrBonesShock;
static void ndsFtrBonesLabHit(GObj *fighter_gobj, u32 slot);
#endif

/* TRUE when the fighter was drawn here. */
sb32 ndsFtrSteadyDraw(GObj *fighter_gobj)
{
    extern Vec3f gLBCommonScale;
    FTStruct *fp = ftGetStruct(fighter_gobj);
    const NDSFtrSteady *steady;
    const NDSFtrHeadMemo *head;
    u32 held = FALSE;
    u32 ready;
    u32 slot;
    u32 triangles;
#if NDS_TICK_HUD
    const u32 start = NDS_TICK_HUD_SPAN_CLOCK();
#endif

    if ((fp == NULL) || ((u32)fp->nds_slot >= GMCOMMON_PLAYERS_MAX))
    {
        return FALSE;
    }
    slot = (u32)fp->nds_slot;
#if NDS_TICK_HUD
    if (gNdsFtrBonesShock != 0u)
    {
        ndsFtrBonesLabHit(fighter_gobj, slot);
    }
#endif
    if ((fp->colanim.skeleton_id != 0) && (ndsFtrBonesDraw(fp, slot) != FALSE))
    {
        return TRUE;            /* his bones, for a tick or two (renderer_fighter_bones.c) */
    }
    steady = &sNdsFtrSteady[slot];
    /* A new look is not put off in the glass: the draw before it, which finds the
     * fighter away, does not know how long he has kept the old one. */
    ready = ndsFtrSteadyReady(slot, steady, fp, fighter_gobj,
                              (fp != sNdsFighterMagnifyFp) ? TRUE : FALSE,
                              &held);
    if (ready == NDS_FTR_STEADY_AWAY)
    {
        /* What his submit leaves. */
        sNdsFighterDisplayContractLastFrame[slot] =
            gNdsRendererProfileFrameCount;
        gNdsFighterFacingLr = fp->lr;
        gNdsFighterFacingSlot = slot;
        return TRUE;
    }
    if ((ready == FALSE) || (ndsFtrSteadyPose(slot, steady, fp) == FALSE))
    {
        sNdsFtrHeld[slot] = 0u;
        return FALSE;
    }
    if (held != FALSE)
    {
        sNdsFtrHeld[slot]++;
        NDS_FTR_HOLD_COUNT(0);
    }
    else
    {
        sNdsFtrHeld[slot] = 0u;
    }
    head = &sNdsFtrHeadMemo[slot];
    sNdsFighterDisplayContractLastFrame[slot] = gNdsRendererProfileFrameCount;
    gNdsFighterFacingLr = fp->lr;
    gNdsFighterFacingSlot = slot;
    fp->is_magnify_show = FALSE;
    gLBCommonScale.x = 1.0F;
    gLBCommonScale.y = 1.0F;
    gLBCommonScale.z = 1.0F;
    sNdsFighterDisplayCurrentLightCount = head->light_count;
    sNdsFighterDisplayCurrentLight = head->light;
    sNdsFighterDisplayCurrentLightValid = head->light_valid;
    gNdsFighterDisplayContractSelectedCount += sNdsFtrDrawMemo[slot].event_count;
    sNdsFtrLeanRunOwner = steady->owner_slot;
    ndsRendererProfileSetOwner(
        ndsFighterNativeOwnerProfileId(steady->owner_slot));
    triangles = ndsFtrLeanPacketSubmit(slot);
    if ((fp->fkind == nFTKindFox) || (fp->fkind == nFTKindKirby))
    {
        /* The pistol, a power's weapon, hat or tornado beside the body, under
         * the submit's own bracket and with the contract a replay leaves. */
        const u32 saved_no_oracle = ndsRendererHardwareNoOracleEnabled();

        ndsFtrHeadApply(slot);
        ndsRendererHardwareSetNoOracle(TRUE);
        ndsRendererHardwareSetTexelAlphaGraded(TRUE);
        ndsFtrLeanDrawSidecars(fp);
        ndsRendererHardwareSetTexelAlphaGraded(FALSE);
        ndsRendererHardwareSetNoOracle(saved_no_oracle);
    }
    ndsRendererProfileSetOwner(NDS_RENDERER_PROFILE_OWNER_NONE);
    ndsFtrLeanAccountDraw(slot, fp, triangles);
    gNdsStageGCDrawAllLoopHardwareFighterSubmitCount++;
    if ((fp->afterimage.drawstatus >= 2) && (fp != sNdsFighterMagnifyFp))
    {
        /* The sword's trail after the fighter, as in the submit. */
        const u32 saved_no_oracle = ndsRendererHardwareNoOracleEnabled();

        ndsRendererHardwareSetNoOracle(TRUE);
        ndsFighterDrawAfterImage(fp);
        ndsRendererHardwareSetNoOracle(saved_no_oracle);
    }
    NDS_FTR_STEADY_COUNT(0);
#if NDS_TICK_HUD
    gNdsTickHudFighterTicks += NDS_TICK_HUD_SPAN_CLOCK() - start;
#endif
    return TRUE;
}

/* A fighter that takes another hand, face or form gets another list, and that is
 * 150K to 220K ticks: with two or four fighters on, a frame. The tick that
 * changed it is followed by an idle, until the frame before has swapped in and
 * the next may be drawn. So the submit is rehearsed there, up to the transfer,
 * for each fighter whose status or parts moved in the tick: the draw then finds
 * the list built and poses it. A rehearsal that outlasts the idle takes no more
 * than the draw would have; one the frame has no room for waits (A HELD LOOK).
 *
 * Only what a draw will certainly do is rehearsed: a fighter on screen, in the
 * battle camera, not in an entry nor trailing a sword. */
#define NDS_FTR_PREPARE_IDLE 10000u     /* ticks worth starting for */

static void ndsFtrRehearse(GObj *fighter_gobj)
{
    GObj *const saved_camera = gGCCurrentCamera;

    gGCCurrentCamera = ndsBattleCompatMainCameraGObj();
    if (sNdsFighterDisplayCurrentLightValid == FALSE)
    {
        /* A display ends with the stage's light set, and a list's key tells
         * whether one was: only a battle's first display finds none. */
        ndsFighterDisplayContractCapture(fighter_gobj);
    }
    sNdsFtrPreparing = 1u;
    ndsFighterDisplayContractSubmit(fighter_gobj);
    sNdsFtrPreparing = 0u;
    gGCCurrentCamera = saved_camera;
}
#if NDS_TICK_HUD
volatile u32 gNdsFtrPrepareOff;         /* lab: poke 1 for draws as before */
volatile u32 gNdsFtrPrepareCount[2];    /* rehearsals, and their ticks */
#endif

void ndsFighterPrepareDraw(void)
{
    const u32 swap = ndsPlatformPresentLeadSwap(0u);
    u32 slot;

    if ((ndsPlatformPresentLeadPending() == 0u) ||
        (gNdsSceneManagerCurrIsBattle == 0u) || (gGMCameraGObj == NULL) ||
        (CObjGetStruct(gGMCameraGObj) == NULL))
    {
        return;
    }
#if NDS_TICK_HUD
    if (gNdsFtrPrepareOff != 0u)
    {
        return;
    }
#endif
    for (slot = 0u; slot < GMCOMMON_PLAYERS_MAX; slot++)
    {
        const NDSFtrLeanInstance *inst = &sNdsFtrLeanInstances[slot];
        GObj *fighter_gobj = ndsFighterManagerLiveGObj(slot);
        FTStruct *fp = (fighter_gobj != NULL) ? ftGetStruct(fighter_gobj) :
                                                NULL;

        if ((fp == NULL) || ((u32)fp->nds_slot != slot) ||
            (inst->valid == 0u) ||
            (inst->heap_gen != gNdsTaskmanHeapGeneration) ||
            ((inst->status_gen == sNdsFighterStatusGeneration[slot]) &&
             (inst->texpart_serial == sNdsFtrLeanTexPartSerial[slot]) &&
             (inst->rebind == 0u) && (sNdsFtrHeld[slot] == 0u)) ||
            (fp->is_invisible != FALSE) ||
            (fp->camera_mode == nFTCameraModeEntry) ||
            (fp->afterimage.drawstatus >= 2) ||
            (ndsFtrHeadOnScreen(fp, CObjGetStruct(gGMCameraGObj)) == FALSE))
        {
            continue;
        }
        if (((s32)(ndsPlatformVBlankCount() - swap) >= 0) ||
            (ndsPlatformTicksUntilVBlank(swap) < NDS_FTR_PREPARE_IDLE))
        {
            break;
        }
        if ((sNdsFtrSteady[slot].fp == fp) &&
            (ndsFtrSteadySettle(slot, fp) != FALSE))
        {
            continue;
        }
        if ((sNdsFtrSteady[slot].fp == fp) && (ndsFtrHoldLook(slot, fp) != FALSE))
        {
            NDS_FTR_HOLD_COUNT(2);
            continue;
        }
#if NDS_TICK_HUD
        {
            const u32 start = cpuGetTiming();
#endif
        ndsFtrRehearse(fighter_gobj);
#if NDS_TICK_HUD
            gNdsFtrPrepareCount[0]++;
            gNdsFtrPrepareCount[1] += cpuGetTiming() - start;
        }
#endif
    }
}

/* The match loads: every fighter's list is built, by a rehearsal, before the
 * first frame. His entrance shows him in a tick that makes its effect as well,
 * and the list alone is 250K to 850K ticks. The loader leaves him in the parts
 * and the costume that nearly every entrance begins with, and a list is made of
 * nothing else: pose, camera and light are each draw's own. He is invisible
 * until then, which the source's display asks first; what it notes for the
 * magnifier of a fighter outside the picture is put back.
 *
 * An entry-only file (Sonic's plane) goes ahead of them. While one is still out,
 * a wide list waits for its own entrance too: its copy's 16 KB would be the
 * file's. */
NDS_COLD void ndsFighterPrepareMatch(void)
{
    const IFPlayerCommon interface = gIFCommonPlayerInterface;
    sb32 waits = FALSE;
    u32 slot;

    if ((gNdsSceneManagerCurrIsBattle == 0u) || (gGMCameraGObj == NULL) ||
        (CObjGetStruct(gGMCameraGObj) == NULL))
    {
        return;
    }
    for (slot = 0u; slot < GMCOMMON_PLAYERS_MAX; slot++)
    {
        GObj *fighter_gobj = ndsFighterManagerLiveGObj(slot);

        if (fighter_gobj != NULL)
        {
            ndsP4PrepareEntrance(ftGetStruct(fighter_gobj));
            waits |= ndsP4EntryFileWaits(ftGetStruct(fighter_gobj));
        }
    }
    if (ndsFtrLeanMatchRoom() == FALSE)
    {
        return;
    }
    /* The last battle's lists go now, not at the end of the first frame. */
    ndsFtrLeanMatchReset();
    syTaskmanResetGraphicsHeap();
    for (slot = 0u; slot < GMCOMMON_PLAYERS_MAX; slot++)
    {
        GObj *fighter_gobj = ndsFighterManagerLiveGObj(slot);
        FTStruct *fp = (fighter_gobj != NULL) ? ftGetStruct(fighter_gobj) :
                                                NULL;
        u32 owner_slot;

        if ((fp != NULL) && ((u32)fp->nds_slot == slot) &&
            ((waits == FALSE) ||
             (ndsFighterGetNativeOwnerSlot(fp, &owner_slot) == FALSE) ||
             (ndsFtrLeanOwnerIsWide(owner_slot) == FALSE)))
        {
            const u32 invisible = fp->is_invisible;
            const u32 magnify = fp->is_magnify_show;
            const Vec2f magnify_pos = fp->magnify_pos;

            fp->is_invisible = FALSE;
            ndsFtrRehearse(fighter_gobj);
            fp->is_invisible = invisible;
            fp->is_magnify_show = magnify;
            fp->magnify_pos = magnify_pos;
        }
    }
    gIFCommonPlayerInterface = interface;
}

#if NDS_TICK_HUD
/* Lab (poke 1): every fighter drawn by the submit, after the steady draw wrote
 * the list it would have sent. The submit writes the same list, so its words
 * must come out the same: [0] draws compared, [1] that differ, [2] the last
 * one's slot, first differing word and count. [5] fighters found away, [6] of whom
 * the source noted something else. */
volatile u32 gNdsFtrSteadyVerify;
volatile u32 gNdsFtrSteadyVerified[7];

void ndsFtrSteadyVerifyDraw(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);
    IFPlayerCommon interface;
    Vec2f away;
    u32 ready = FALSE;
    u32 armed = FALSE;

    if ((fp != NULL) && ((u32)fp->nds_slot < GMCOMMON_PLAYERS_MAX))
    {
        const NDSFtrSteady *steady = &sNdsFtrSteady[(u32)fp->nds_slot];
        NDSFtrLeanInstance *const inst =
            &sNdsFtrLeanInstances[(u32)fp->nds_slot];
        NDSFtrDrawMemoSlot *const memo = &sNdsFtrDrawMemo[(u32)fp->nds_slot];
        const u32 settled = gNdsFtrSteadyCount[7];
        const u32 status_gen = inst->status_gen;
        const u32 texpart_serial = inst->texpart_serial;
        const u32 ident_live = inst->ident_live;
        const u32 valid = memo->valid;
        const Vec2f away_before = fp->magnify_pos;
        const u32 show_before = fp->is_magnify_show;
        u32 held = FALSE;

        interface = gIFCommonPlayerInterface;
        ready = ndsFtrSteadyReady((u32)fp->nds_slot, steady, fp, fighter_gobj,
                                  FALSE, &held);
        if (ready == NDS_FTR_STEADY_AWAY)
        {
            const IFPlayerCommon noted = gIFCommonPlayerInterface;

            away = fp->magnify_pos;
            gIFCommonPlayerInterface = interface;
            interface = noted;
            fp->magnify_pos = away_before;
            fp->is_magnify_show = show_before;
        }
        else if ((ready != FALSE) &&
                 (ndsFtrSteadyPose((u32)fp->nds_slot, steady, fp) != FALSE))
        {
            armed = ndsFtrLeanPacketKeep((u32)fp->nds_slot);
        }
        if (gNdsFtrSteadyCount[7] != settled)
        {
            /* The submit finds out for itself (ndsFtrSteadySettle). */
            inst->status_gen = status_gen;
            inst->texpart_serial = texpart_serial;
            inst->ident_live = ident_live;
            inst->reprove = 1u;
            memo->valid = valid;
        }
    }
    ndsFighterDisplayContractSubmit(fighter_gobj);
    if (ready == NDS_FTR_STEADY_AWAY)
    {
        gNdsFtrSteadyVerified[5]++;
        if ((fp->is_magnify_show == FALSE) ||
            (memcmp(&away, &fp->magnify_pos, sizeof(away)) != 0) ||
            (memcmp(&interface, &gIFCommonPlayerInterface,
                    sizeof(interface)) != 0))
        {
            gNdsFtrSteadyVerified[6]++;
        }
    }
    if (armed != FALSE)
    {
        u32 first = 0u;
        const u32 differ =
            ndsFtrLeanPacketCompareKept((u32)fp->nds_slot, &first);

        gNdsFtrSteadyVerified[0]++;
        if (differ != 0u)
        {
            gNdsFtrSteadyVerified[1]++;
            gNdsFtrSteadyVerified[2] = (u32)fp->nds_slot;
            gNdsFtrSteadyVerified[3] = first;
            gNdsFtrSteadyVerified[4] = differ;
        }
    }
}
#endif
