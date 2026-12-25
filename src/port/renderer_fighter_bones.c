/* The bones an electric hit shows (2026-12-25). Included by renderer_adapter_fighter.c
 * behind the lean path, whose statics it reads, and the steady draw, which asks here
 * first; not in CFILES.
 *
 * The source draws them in the fighter's place while colanim.skeleton_id is set: two or
 * three ticks out of five or six, up to ten times a hit (ftDisplayMainDrawAll). Until
 * this file two fighters had them, as a table of the lean path: the first hit made a
 * list, and every change from the body and back resolved him anew.
 *
 * Now each fighter's are a finished list in the match's heap (include/nds/
 * nds_fighter_bones.h). A draw writes a matrix a joint into it, by the bodies' own
 * kernel, and names it; the body's list stays armed beside it. What has no bones here --
 * no room at the start of the match, a joint that is hidden, a fighter of another kind
 * who has taken the place -- shows his body, as the source's without a table do.
 *
 * As with every list, the draw is the only one who writes these words, and it begins
 * when the last frame's chain has been sent (THE FRAME QUEUE, nds_platform.c). */

#include "nds_fighter_bones.generated.h"

typedef struct NDSFtrBonesSet
{
    DObj *top;                  /* the tree the table is of; NULL: none */
    u32 tint;
    u32 joint_count;
    NDSFtrLeanJoint joints[FTPARTS_JOINT_NUM_MAX];
    u32 *matrices[NDS_BONES_ROOTS];
} NDSFtrBonesSet;

typedef struct NDSFtrBones
{
    u32 key;
    u32 costume;                /* the fighter's; the lists wear it */
    u32 row;                    /* the span's of it */
    const NDSBonesRow *file;
    const NDSBonesSpan *span;
    NDSFtrBonesSet set[];       /* the span's sets */
} NDSFtrBones;

static struct
{
    NDSFtrBones *bones;
    u32 heap;                   /* the heap they lie in, plus one; 0: not loaded */
} sNdsFtrBones[GMCOMMON_PLAYERS_MAX];

#if NDS_TICK_HUD
/* Lists sent, their ticks; draws that showed the body for want of bones, of a list whose
 * joints were in order; joint tables made. Lab: poke gNdsFtrBonesOff for bodies alone. */
volatile u32 gNdsFtrBonesCount[5];
volatile u32 gNdsFtrBonesOff;
/* Lab: the script of an electric hit without one. Bits 0-3 whom, 4-5 how hard, 8-19
 * every how many ticks of the match, 20-31 from which on. Every tick: his bones in every
 * picture, without the script. */
volatile u32 gNdsFtrBonesShock;
#define NDS_FTR_BONES_COUNT(index, by) (gNdsFtrBonesCount[index] += (by))

static void ndsFtrBonesLabHit(GObj *fighter_gobj, u32 slot)
{
    static u32 sTurn[GMCOMMON_PLAYERS_MAX];
    const u32 shock = gNdsFtrBonesShock, tick = gSCManagerBattleState->time_passed;
    const u32 period = (shock >> 8) & 0xfffu, first = shock >> 20;
    const u32 turn = ((period == 0u) || (tick < first)) ? 0u : (tick - first) / period + 1u;

    if ((((shock >> slot) & 1u) != 0u) && (turn != sTurn[slot]))
    {
        sTurn[slot] = turn;
        if ((turn != 0u) && (period == 1u))
        {
            ftGetStruct(fighter_gobj)->colanim.skeleton_id = 1;
        }
        else if (turn != 0u)
        {
            (void)ftParamCheckSetSkeletonColAnimID(fighter_gobj, (s32)((shock >> 4) & 3u));
        }
    }
}
#else
#define NDS_FTR_BONES_COUNT(index, by) ((void)0)
#endif

static u32 ndsFtrBonesKey(const FTStruct *fp)
{
    return (fp->nds_p4_content != 0u) ?
        (NDS_BONES_CONTENT + fp->nds_p4_content) : (u32)fp->fkind;
}

static const void *ndsFtrBonesAt(const NDSBonesSpan *span, u32 at)
{
    return (const u8 *)span + at;
}

static u32 *ndsFtrBonesWords(const NDSBonesSpan *span, u32 index)
{
    return (u32 *)(uintptr_t)ndsFtrBonesAt(span, span->set[index].words_at);
}

/* A colour under the fighter's modulate, a COLOR's or both of a DIF_AMB's: the source's
 * blend toward it by its alpha (ndsFighterPreviewTint). */
static u32 ndsFtrBonesTint(u32 word, u32 tint)
{
    const u32 alpha = tint & 0xffu;
    u32 out = 0u;
    u32 i;

    for (i = 0u; i < 6u; i++)
    {
        const u32 at = ((i / 3u) * 16u) + ((i % 3u) * 5u);
        const u32 level = (word >> at) & 31u;
        const u32 other = (tint >> (27u - ((i % 3u) * 8u))) & 31u;

        out |= (((level * (255u - alpha)) + (other * alpha) + 127u) / 255u) << at;
    }
    return out;
}

static void __attribute__((noinline))
ndsFtrBonesShade(NDSFtrBones *bones, u32 index, u32 tint)
{
    const NDSBonesSpan *const span = bones->span;
    const NDSBonesSet *const layout = &span->set[index];
    const NDSBonesColour *const sites = ndsFtrBonesAt(span, layout->colours_at);
    const u32 *const colours = (const u32 *)
        ndsFtrBonesAt(span, span->colours_at) + (bones->row * span->colour_rows);
    u32 *const words = ndsFtrBonesWords(span, index);
    u32 i;

    for (i = 0u; i < layout->colours; i++)
    {
        words[sites[i].word] = (tint == 0u) ? colours[sites[i].row] :
            ndsFtrBonesTint(colours[sites[i].row], tint);
    }
    bones->set[index].tint = tint;
}

/* The lists put a costume on: its palettes and flat colours. (Another fighter of the kind
 * may take the place: a wave of the 1P Game's Kirbys.) */
static void __attribute__((noinline)) ndsFtrBonesDress(NDSFtrBones *bones, u32 costume)
{
    const NDSBonesSpan *const span = bones->span;
    const NDSBonesPicture *const pictures = ndsFtrBonesAt(span, span->pictures_at);
    u32 row = 0u;
    u32 i;
    u32 k;

    for (i = 0u; i < span->costumes; i++)
    {
        if (span->costume_ids[i] == (u8)costume)
        {
            row = i;
        }
    }
    for (i = 0u; i < span->sets; i++)
    {
        const NDSBonesSet *const layout = &span->set[i];
        const NDSBonesTexture *const textures = ndsFtrBonesAt(span, layout->textures_at);
        u32 *const words = ndsFtrBonesWords(span, i);

        for (k = 0u; k < layout->textures; k++)
        {
            const NDSBonesPicture *const picture = &pictures[textures[k].picture];

            if ((picture->colours & NDS_BONES_PICTURE_WORN) != 0u)
            {
                /* (PLTT_BASE counts in sixteen bytes.) */
                words[textures[k].word + 1u] +=
                    (row - bones->row) * ((picture->format == 3u) ? 2u : 4u);
            }
        }
    }
    bones->row = row;
    bones->costume = costume;
    for (i = 0u; i < span->sets; i++)
    {
        ndsFtrBonesShade(bones, i, 0u);
    }
}

/* The joints the set's matrices hang from, a parent before its children, as they are in
 * the tree now. FALSE when one of them is not to be seen. */
static s32 __attribute__((noinline))
ndsFtrBonesJoints(NDSFtrBones *bones, u32 index, const FTStruct *fp)
{
    const NDSBonesSet *const layout = &bones->span->set[index];
    const NDSBonesRoot *const roots = ndsFtrBonesAt(bones->span, layout->roots_at);
    NDSFtrBonesSet *const set = &bones->set[index];
    DObj *const top = fp->joints[nFTPartsJointTopN];
    u8 parents[FTPARTS_JOINT_NUM_MAX];
    u8 needed[FTPARTS_JOINT_NUM_MAX];
    u8 last[NDS_FTR_LEAN_DEPTH_MAX];
    u32 joints = 0u;
    u32 found = 0u;
    u32 depth = 0u;
    DObj *dobj = top;
    u32 i;

    NDS_FTR_BONES_COUNT(4, 1u);
    set->top = NULL;
    while (dobj != NULL)
    {
        if ((dobj->flags & DOBJ_FLAG_HIDDEN) == 0u)
        {
            NDSFtrLeanJoint *const joint = &set->joints[joints];

            if ((joints >= FTPARTS_JOINT_NUM_MAX) || (depth >= NDS_FTR_LEAN_DEPTH_MAX))
            {
                return FALSE;
            }
            joint->dobj = dobj;
            joint->parent = dobj->parent;
            joint->depth = (u8)depth;
            joint->binding = 0xffu;
            joint->local_kind = (u8)ndsFtrLeanLocalKind(dobj);
            joint->pad = 0u;
            parents[joints] = (depth != 0u) ? last[depth - 1u] : 0xffu;
            last[depth] = (u8)joints;
            needed[joints] = FALSE;
            for (i = 0u; i < layout->roots; i++)
            {
                if (fp->joints[roots[i].joint] == dobj)
                {
                    joint->binding = (u8)i;
                    needed[joints] = TRUE;
                    found++;
                    break;
                }
            }
            joints++;
            if (dobj->child != NULL)
            {
                dobj = dobj->child;
                depth++;
                continue;
            }
        }
        while ((dobj != top) && (dobj->sib_next == NULL))
        {
            dobj = dobj->parent;
            depth--;
        }
        dobj = (dobj != top) ? dobj->sib_next : NULL;
    }
    if (found != layout->roots)
    {
        return FALSE;
    }
    for (i = joints; i-- != 0u;)
    {
        if ((needed[i] != FALSE) && (parents[i] != 0xffu))
        {
            needed[parents[i]] = TRUE;
        }
    }
    set->joint_count = 0u;
    for (i = 0u; i < joints; i++)
    {
        if (needed[i] != FALSE)
        {
            set->joints[set->joint_count++] = set->joints[i];
        }
    }
    set->top = top;
    return TRUE;
}

/* The set's list with this draw's joints written in; FALSE: it shows him as he is not. */
static s32 ndsFtrBonesPose(NDSFtrBones *bones, u32 index, const FTStruct *fp)
{
    static const u32 corners[3] = {
        NDS_FTR_LEAN_SITES_VTX10, NDS_FTR_LEAN_SITES_VTX10H, 0u
    };
    const NDSBonesSet *const layout = &bones->span->set[index];
    NDSFtrBonesSet *const set = &bones->set[index];
    u32 hidden = 0u;
    u32 pass;
    u32 i;

    ndsRendererAdapterSetShuffleOffset(fp);
    for (pass = 0u; ; pass++)
    {
        if ((set->top != NULL) && (set->top == fp->joints[nFTPartsJointTopN]) &&
            (ndsFtrLeanKernelCompose(
                 set->joints, set->joint_count, set->matrices, NULL,
                 corners[layout->corner], sNdsShuffleWorldX, sNdsShuffleWorldY,
                 (fp->is_use_animlocks != FALSE) ? 1u : 0u,
                 ndsFtrLeanSlowLocal) != FALSE))
        {
            break;
        }
        if ((pass != 0u) || (ndsFtrBonesJoints(bones, index, fp) == FALSE))
        {
            set->top = NULL;
            return FALSE;
        }
    }
    for (i = 0u; i < set->joint_count; i++)
    {
        hidden |= set->joints[i].dobj->flags &
            ((set->joints[i].binding != 0xffu) ?
                 (DOBJ_FLAG_HIDDEN | DOBJ_FLAG_NOTEXTURE) : DOBJ_FLAG_HIDDEN);
    }
    return (hidden == 0u) ? TRUE : FALSE;
}

/* TRUE when `fp` was drawn as his bones, or is out of the picture. What it asks first is
 * what the steady draw asks (ndsFtrSteadyReady), and what it leaves for the next draws is
 * what that one leaves. */
static sb32 __attribute__((noinline)) ndsFtrBonesDraw(FTStruct *fp, u32 slot)
{
    extern Vec3f gLBCommonScale;
    NDSFtrBones *const bones = sNdsFtrBones[slot].bones;
    const NDSFtrHeadMemo *const head = &sNdsFtrHeadMemo[slot];
    const u32 index = (u32)(u8)fp->colanim.skeleton_id - 1u;
    const u32 glass = (fp == sNdsFighterMagnifyFp) ? TRUE : FALSE;
    void *const graphics_heap = gSYTaskmanGraphicsHeap.ptr;
    const NDSBonesSet *layout;
    CObj *cobj;
    u32 *words;
    u32 tint;
#if NDS_TICK_HUD
    const u32 start = NDS_TICK_HUD_SPAN_CLOCK();

    if (gNdsFtrBonesOff != 0u)
    {
        return FALSE;
    }
#endif
    if ((bones == NULL) ||
        (sNdsFtrBones[slot].heap != gNdsTaskmanHeapGeneration + 1u) ||
        (bones->key != ndsFtrBonesKey(fp)) || (index >= bones->span->sets))
    {
        NDS_FTR_BONES_COUNT(2, 1u);
        return FALSE;
    }
    if (((glass == FALSE) &&
         ((sNdsFighterMagnifyFp != NULL) ||
          (sNdsFighterDisplayContractLastFrame[slot] ==
           gNdsRendererProfileFrameCount))) ||
        (gNdsFtrDrawMemoRoute.route == 0u) || (NDS_FTR_LEAN_SLOW_WORD() != 0u) ||
        (sNdsIntroTransientActive != FALSE) || (gNdsFtrLeanAlphaPending != 0u) ||
        (gGCCurrentCamera == NULL) || (gGMCameraGObj == NULL) ||
        (gGCCurrentCamera->id != nGCCommonKindMainCamera) ||
        (fp->is_invisible != FALSE) || (fp->camera_mode == nFTCameraModeEntry) ||
        (fp->dl_link == 19u) || (ndsP4EnvAlpha(fp) != 0xFFu))
    {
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
            return FALSE;               /* the source does not ask for him */
        }
        if (ndsFtrHeadCull(fp, cobj) != FALSE)
        {
            sNdsFighterDisplayContractLastFrame[slot] =
                gNdsRendererProfileFrameCount;
            gNdsFighterFacingLr = fp->lr;
            gNdsFighterFacingSlot = slot;
            return TRUE;
        }
    }
    if ((ndsFtrLeanCameraReady() == FALSE) ||
        (ndsFtrBonesPose(bones, index, fp) == FALSE))
    {
        NDS_FTR_BONES_COUNT(3, 1u);
        return FALSE;
    }
    if (bones->costume != (u32)fp->costume)
    {
        ndsFtrBonesDress(bones, (u32)fp->costume);
    }
    layout = &bones->span->set[index];
    words = ndsFtrBonesWords(bones->span, index);
    /* The second set stands under the script's own colour, which is in its list. */
    tint = (index == 0u) ? ndsRendererAdapterFighterColorModulate(fp) : 0u;
    if (tint != bones->set[index].tint)
    {
        ndsFtrBonesShade(bones, index, tint);
    }
    if ((layout->light != 0u) && (head->valid != 0u) && (head->light_valid != 0u))
    {
        words[layout->light] = ndsRendererBonesLight(
            head->light.l.dir[0], head->light.l.dir[1], head->light.l.dir[2]);
    }
    ndsRendererBonesProjection(&words[NDS_BONES_PROJECTION_WORD],
                               (glass != FALSE) ? &sNdsFighterMagnifyProjection :
                                                  &sNdsFtrLeanProjection,
                               layout->corner);
    DC_FlushRange(words, layout->words * sizeof(u32));

    sNdsFtrHeld[slot] = 0u;
    sNdsFighterDisplayContractLastFrame[slot] = gNdsRendererProfileFrameCount;
    gNdsFighterFacingLr = fp->lr;
    gNdsFighterFacingSlot = slot;
    fp->is_magnify_show = FALSE;
    gLBCommonScale.x = 1.0F;
    gLBCommonScale.y = 1.0F;
    gLBCommonScale.z = 1.0F;
    if (head->valid != 0u)
    {
        sNdsFighterDisplayCurrentLightCount = head->light_count;
        sNdsFighterDisplayCurrentLight = head->light;
        sNdsFighterDisplayCurrentLightValid = head->light_valid;
    }
    ndsRendererBonesSend(words, layout->words, layout->triangles);
    ndsFtrLeanAccountDraw(slot, fp, layout->triangles);
    gNdsStageGCDrawAllLoopHardwareFighterSubmitCount++;
    if ((fp->afterimage.drawstatus >= 2) && (glass == FALSE))
    {
        const u32 saved_no_oracle = ndsRendererHardwareNoOracleEnabled();

        ndsRendererHardwareSetNoOracle(TRUE);
        ndsFighterDrawAfterImage(fp);
        ndsRendererHardwareSetNoOracle(saved_no_oracle);
    }
    NDS_FTR_BONES_COUNT(0, 1u);
#if NDS_TICK_HUD
    gNdsFtrBonesCount[1] += NDS_TICK_HUD_SPAN_CLOCK() - start;
    gNdsTickHudFighterTicks += NDS_TICK_HUD_SPAN_CLOCK() - start;
#endif
    return TRUE;
}

/* ---- before the match ----------------------------------------------------- */

/* A fighter takes the place of another (a wave of the 1P Game): his joints are others. */
void ndsFtrBonesNoteFighter(u32 slot)
{
    if ((slot < GMCOMMON_PLAYERS_MAX) && (sNdsFtrBones[slot].bones != NULL) &&
        (sNdsFtrBones[slot].heap == gNdsTaskmanHeapGeneration + 1u))
    {
        u32 i;

        for (i = 0u; i < sNdsFtrBones[slot].bones->span->sets; i++)
        {
            sNdsFtrBones[slot].bones->set[i].top = NULL;
        }
    }
}

/* The pictures into texture memory, the lists' words that name them, the costume, and
 * where the matrices go. FALSE: a picture has no room. */
static NDS_COLD s32 ndsFtrBonesFinish(NDSFtrBones *bones, const FTStruct *fp)
{
    const NDSBonesSpan *const span = bones->span;
    const NDSBonesPicture *const pictures = ndsFtrBonesAt(span, span->pictures_at);
    u32 teximage[NDS_BONES_PICTURES];
    u32 pltt[NDS_BONES_PICTURES];
    u32 i;
    u32 k;

    for (i = 0u; i < span->pictures; i++)
    {
        if (ndsRendererBonesPicture(
                &pictures[i], ndsFtrBonesAt(span, pictures[i].texels),
                ndsFtrBonesAt(span, pictures[i].palette),
                ((pictures[i].colours & NDS_BONES_PICTURE_WORN) != 0u) ? span->costumes : 1u,
                &teximage[i], &pltt[i]) == FALSE)
        {
            return FALSE;
        }
    }
    for (i = 0u; i < span->sets; i++)
    {
        const NDSBonesSet *const layout = &span->set[i];
        const NDSBonesTexture *const textures =
            ndsFtrBonesAt(span, layout->textures_at);
        const NDSBonesRoot *const roots = ndsFtrBonesAt(span, layout->roots_at);
        u32 *const words = ndsFtrBonesWords(span, i);

        for (k = 0u; k < layout->textures; k++)
        {
            words[textures[k].word] = teximage[textures[k].picture] |
                ((u32)textures[k].sampler << 16);
            words[textures[k].word + 1u] = pltt[textures[k].picture];
        }
        for (k = 0u; k < layout->roots; k++)
        {
            bones->set[i].matrices[k] = &words[roots[k].word];
        }
        if (layout->light != 0u)
        {
            words[layout->light] = ndsRendererBonesLight(0, 0, 127);
        }
        /* The table now, not under the first hit. */
        (void)ndsFtrBonesJoints(bones, i, fp);
    }
    ndsFtrBonesDress(bones, (u32)fp->costume);
    return TRUE;
}

/* Room for the bones of a match's fighters, before the motions' cache takes what the heap
 * has left; one who is alone (the boards) is hit by nobody. It goes by the table alone,
 * not by what the card gives: the consoles of a match compare what is taken of the heap
 * (ndsNetSetupDigest). Until 2026-12-25 only a match with Pikachu or Ness had bones, but
 * Samus, Fox, Master Hand, the Ray Gun and five of the contents hit with electricity
 * too. */
NDS_COLD void ndsFtrBonesTakeRoom(void)
{
    static const NDSBonesRow rows[] = { NDS_FIGHTER_BONES_ROWS };
    GObj *gobj = gGCCommonLinks[nGCCommonLinkIDFighter];

    memset(sNdsFtrBones, 0, sizeof(sNdsFtrBones));
    if ((gobj == NULL) || (gobj->link_next == NULL))
    {
        return;
    }
    for (; gobj != NULL; gobj = gobj->link_next)
    {
        const FTStruct *const fp = ftGetStruct(gobj);
        const u32 slot = (u32)fp->nds_slot;
        const u32 key = ndsFtrBonesKey(fp);
        const NDSBonesRow *row = NULL;
        NDSFtrBones *bones;
        u32 bytes;
        u32 i;

        for (i = 0u; i < ARRAY_COUNT(rows); i++)
        {
            if (rows[i].key == key)
            {
                row = &rows[i];
            }
        }
        if ((row == NULL) || (slot >= GMCOMMON_PLAYERS_MAX))
        {
            continue;
        }
        bytes = (sizeof(NDSFtrBones) + (row->sets * sizeof(NDSFtrBonesSet)) +
                 31u) & ~31u;
        if (((uintptr_t)gSYTaskmanGeneralHeap.end -
             (uintptr_t)gSYTaskmanGeneralHeap.ptr) <
            bytes + row->bytes + 32u + NDS_BATTLE_KEEP_FREE)
        {
            continue;
        }
        bones = syTaskmanMalloc(bytes + row->bytes, 32u);
        if (bones != NULL)
        {
            memset(bones, 0, bytes);
            bones->key = key;
            bones->file = row;
            bones->span = (const NDSBonesSpan *)((const u8 *)bones + bytes);
            sNdsFtrBones[slot].bones = bones;
        }
    }
}

/* The bones into their room, behind all else a match loads: their pictures take no
 * place in texture memory that another waits for. */
NDS_COLD void ndsFtrBonesPrepareMatch(void)
{
    GObj *gobj = gGCCommonLinks[nGCCommonLinkIDFighter];
    NdsRelocAssetStream stream;
    u32 wanted = 0u;
    u32 i;

    for (i = 0u; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        wanted += (sNdsFtrBones[i].bones != NULL) ? 1u : 0u;
    }
    if ((wanted == 0u) ||
        (ndsRelocAssetStreamOpen(&stream, NDS_BONES_PATH) == FALSE))
    {
        return;
    }
    for (; gobj != NULL; gobj = gobj->link_next)
    {
        const FTStruct *const fp = ftGetStruct(gobj);
        const u32 slot = (u32)fp->nds_slot;
        NDSFtrBones *const bones =
            (slot < GMCOMMON_PLAYERS_MAX) ? sNdsFtrBones[slot].bones : NULL;

        if ((bones != NULL) &&
            (ndsRelocAssetStreamRead(&stream, bones->file->at,
                                     (void *)(uintptr_t)bones->span,
                                     bones->file->bytes) != FALSE) &&
            (ndsFtrBonesFinish(bones, fp) != FALSE))
        {
            sNdsFtrBones[slot].heap = gNdsTaskmanHeapGeneration + 1u;
        }
    }
    ndsRelocAssetStreamClose(&stream);
}
