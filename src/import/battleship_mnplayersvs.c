/* Compile the original BattleShip PlayersVS scene translation unit.
 *
 * The DS entry remains bounded: it runs original character-select setup,
 * records proof of the original object/file graph, and parks before the
 * continuous interactive loop unless a harness explicitly drives the original
 * ready/start transition.
 */
#include "nds_build_config.h"

#include <PR/gbi.h>
#include <PR/ultratypes.h>
#include <ft/fighter.h>
#include <string.h>
#include <gm/gmsound.h>
#include <if/interface.h>
#include <mn/menu.h>
#include <nds/nds_audio_bgm.h>
#include <nds/nds_audio_fgm.h>
#include <nds/nds_fighter_preview.h>
#include <nds/nds_frontend_overlay.h>
#include <nds/nds_reloc_assets.h>
#include <nds/nds_renderer.h>
#include <nds/nds_menu_shell.h>
#include <nds/nds_platform.h>
#include <nds/nds_startup.h>
#include <nds/nds_p4.h>
#include "nds_p4_css_screen.generated.h"
#include <sc/scene.h>
#include <sys/controller.h>
#include <sys/obj.h>
#include <sys/objhelper.h>
#include <sys/objman.h>
#include <sys/rdp.h>
#include <sys/taskman.h>
#include <sys/video.h>

extern void *ndsTaskmanArenaStart(void);
extern size_t ndsTaskmanArenaSize(void);
extern s32 gcGetGObjsActiveNum(void);
extern u32 sGCCamerasActiveNum;
extern u32 sGCSpritesActiveNum;
extern s32 sSYTaskmanStatus;
extern sb32 (*dLBCommonFuncMatrixList[])(void);
extern void efManagerInitEffects(void);
extern void ndsFighterManagerRegisterDisplayFighter(GObj *fighter_gobj,
                                                     u32 slot);
extern void ftManagerSetupFilesKind(s32 fkind);
extern void ndsFTManagerRestoreKirbyPreviewMainMotion(void);

extern void mnPlayersVSFuncLights(Gfx **dls);
void mnPlayersVSFuncStart(void);
void mnPlayersVSFuncRun(GObj *gobj);
s32 mnPlayersVSRandFighterKind(GObj *gobj);
sb32 mnPlayersVSCheckReady(void);
void mnPlayersVSSetSceneData(void);
void mnPlayersVSPauseSlotProcesses(void);
s32 mnPlayersVSGetNextTimeValue(s32 current_value);
s32 mnPlayersVSGetPrevTimeValue(s32 current_value);
sb32 mnPlayersVSCheckCostumeUsed(s32 fkind, s32 player, s32 costume);
s32 mnPlayersVSUpdateCursorPlacementPriorities(s32 player, s32 puck);
void mnPlayersVSUpdateCursor(GObj *gobj, s32 player, s32 cursor_status);
void mnPlayersVSAnnounceFighter(s32 player, s32 slot);
void mnPlayersVSMakePortraitFlash(s32 player);
void mnPlayersVSUpdateNameAndEmblem(s32 player);
void mnPlayersVSMakeHandicapLevel(s32 player);
void mnPlayersVSMakeHandicapLevelValue(s32 player);
void mnPlayersVSUpdateHandicapLevel(s32 player);
sb32 mnPlayersVSCheckHandicap(void);
sb32 mnPlayersVSCheckHandicapOn(void);
sb32 mnPlayersVSCheckHandicapAuto(void);
sb32 mnPlayersVSCheckHandicapArrowRInRange(GObj *gobj, s32 player);
sb32 mnPlayersVSCheckHandicapArrowLInRange(GObj *gobj, s32 player);
void mnPlayersVSUpdateCursorGrabPriorities(s32 player, s32 puck);
void mnPlayersVSUpdatePuck(GObj *gobj, s32 puck);
void lbCommonSetSpriteScissor(s32 xmin, s32 xmax, s32 ymin, s32 ymax);

#define mnPlayersVSFuncStart ndsBaseMNPlayersVSFuncStart
#define mnPlayersVSStartScene ndsBaseMNPlayersVSStartScene

void ndsBaseMNPlayersVSFuncStart(void);
void ndsBaseMNPlayersVSStartScene(void);

/* Remix's selection_action_table (CharacterSelect.asm): each selection's own
 * Selected pose -- a content's from its add_to_css row (Mad Piano Win4 where
 * his parent Mario plays Win3; Ganondorf, Wario, Marth, Roy, Crash and Lanky
 * differ from their parents too), selectable Metal Mario's Mario's Win3 (his
 * row 3: Mario's Selected clip with his own step sound). The definition's
 * argument text starts `s32`; every call's starts `sMNPlayersVSSlots`
 * (mnPlayersVSFighterProcUpdate: the slot, whose content says the pose) or
 * `ndsCssPreviewKindParent` (this file: the preview kind, content and all). */
#define mnPlayersVSGetStatusSelected(first) NDS_P4_SELECTED_##first)
#define NDS_P4_SELECTED_s32 ndsBaseMNPlayersVSGetStatusSelected(s32
#define NDS_P4_SELECTED_sMNPlayersVSSlots \
    ndsP4MNPlayersVSGetStatusSelectedSlot(&sMNPlayersVSSlots
#define NDS_P4_SELECTED_ndsCssPreviewKindParent \
    ndsP4MNPlayersVSGetStatusSelectedKind(
s32 ndsBaseMNPlayersVSGetStatusSelected(s32 fkind);
static s32 ndsP4MNPlayersVSGetStatusSelectedSlot(const s32 *p_fkind);
static s32 ndsP4MNPlayersVSGetStatusSelectedKind(s32 kind);

/* A content's slot keeps its parent's fkind (ndsCssPreviewSetShown), so the
 * source's same-fighter tests -- the team shade, a costume in use, the free
 * costume, the fighter count -- took Falco, Wolf, Peach and Sonic for Fox:
 * Peach beside a Fox lost her first costume and showed Remix's Daisy colours
 * (owner, 2026-10-11). The routines below (ndsCss*) compare the content too,
 * and a content's costume ids are its own rows (Remix's
 * set_default_costumes, NDSP4Present.default_costumes: the four royal
 * colours, then the red, blue and green teams), not its parent's. Each
 * definition's argument text starts `s32`; each call's starts with the slot
 * (`sMNPlayersVSSlots`), a slot index local (`held_player`, `player`, `i`),
 * or, inside the source's two costume routines these replace, `fkind`. */
#define ftParamGetCostumeCommonID(first, ...) NDS_P4_CCI_##first, __VA_ARGS__)
#define NDS_P4_CCI_sMNPlayersVSSlots ndsCssCostumeCommon(&sMNPlayersVSSlots
#define NDS_P4_CCI_fkind (ftParamGetCostumeCommonID)(fkind
#define ftParamGetCostumeTeamID(first, ...) NDS_P4_CTI_##first, __VA_ARGS__)
#define NDS_P4_CTI_sMNPlayersVSSlots ndsCssCostumeTeam(&sMNPlayersVSSlots
#define NDS_P4_CTI_fkind (ftParamGetCostumeTeamID)(fkind
#define mnPlayersVSCheckCostumeUsed(first, ...) NDS_P4_CCU_##first, __VA_ARGS__)
#define NDS_P4_CCU_s32 ndsBaseMNPlayersVSCheckCostumeUsed(s32
#define NDS_P4_CCU_sMNPlayersVSSlots ndsCssCheckCostumeUsed(sMNPlayersVSSlots
#define mnPlayersVSGetFreeCostumeRoyal(first, ...) NDS_P4_FCR_##first, __VA_ARGS__)
#define NDS_P4_FCR_s32 ndsBaseMNPlayersVSGetFreeCostumeRoyal(s32
#define NDS_P4_FCR_fkind ndsBaseMNPlayersVSGetFreeCostumeRoyal(fkind
#define NDS_P4_FCR_sMNPlayersVSSlots ndsCssGetFreeCostumeRoyal(sMNPlayersVSSlots
#define mnPlayersVSGetFreeCostume(first, ...) NDS_P4_FC_##first, __VA_ARGS__)
#define NDS_P4_FC_s32 ndsBaseMNPlayersVSGetFreeCostume(s32
#define NDS_P4_FC_sMNPlayersVSSlots ndsCssGetFreeCostume(sMNPlayersVSSlots
#define mnPlayersVSGetShade(first) NDS_P4_GS_##first)
#define NDS_P4_GS_s32 ndsBaseMNPlayersVSGetShade(s32
#define NDS_P4_GS_held_player ndsCssGetShade(held_player
#define NDS_P4_GS_player ndsCssGetShade(player
#define NDS_P4_GS_i ndsCssGetShade(i
#define mnPlayersVSGetFighterKindCount(first) NDS_P4_FKC_##first)
#define NDS_P4_FKC_s32 ndsBaseMNPlayersVSGetFighterKindCount(s32
#define NDS_P4_FKC_sMNPlayersVSSlots ndsCssGetFighterKindCount(&sMNPlayersVSSlots
s32 ndsCssCostumeCommon(const s32 *p_fkind, s32 color);
s32 ndsCssCostumeTeam(const s32 *p_fkind, s32 color);
sb32 ndsCssCheckCostumeUsed(s32 fkind, s32 player, s32 costume);
s32 ndsCssGetFreeCostumeRoyal(s32 fkind, s32 player);
s32 ndsCssGetFreeCostume(s32 fkind, s32 player);
s32 ndsCssGetShade(s32 player);
s32 ndsCssGetFighterKindCount(const s32 *p_fkind);

/* The last camera the source made: right after mnPlayersVSMakeFighterCamera
 * it is the fighter camera (ndsMNPlayersVSFitFighterCamera). */
static GObj *sNdsPlayersVSLastCamera;
static GObj *ndsPlayersVSNoteCamera(GObj *camera_gobj)
{
    sNdsPlayersVSLastCamera = camera_gobj;
    return camera_gobj;
}
#define gcMakeCameraGObj(...) \
    ndsPlayersVSNoteCamera(gcMakeCameraGObj(__VA_ARGS__))

#include "../../decomp/BattleShip-main/decomp/src/mn/mnplayers/mnplayersvs.c"

#undef gcMakeCameraGObj

/* The source draws the select's fighters into a (10,10)-(310,230) window of
 * its 320x240 frame. The DS narrowed GFX_VIEWPORT to that window (8..247 x
 * 8..183), which also clipped every fighter at its edges: the P4 select's
 * wider cards put the 1P and 4P previews partly outside it (owner BUGS.md
 * 2026-10-12: Meta Knight and Bowser cut at the outer card edges). The
 * window's projection is the whole frame's scaled by 300/320 in x and
 * 220/240 in y about the frame centre, which is the window's centre, so the
 * camera takes that projection (fovy 30 -> 32.588, aspect 4/3 -> 1.30370)
 * and the viewport stays whole: the same pixels, clipped only by the
 * screen. */
static void ndsMNPlayersVSFitFighterCamera(void)
{
    CObj *cobj;

    if (sNdsPlayersVSLastCamera == NULL)
    {
        return;
    }
    cobj = CObjGetStruct(sNdsPlayersVSLastCamera);
    cobj->projection.persp.fovy = 32.588150F;
    cobj->projection.persp.aspect = 1.3037037F;
}


#undef mnPlayersVSFuncStart
#undef mnPlayersVSStartScene

static GObj *sNdsPlayersVSMainGObj;
static sb32 sNdsPlayersVSPreviewActive;
static sb32 sNdsPlayersVSPreviewRulesReady;

/* P4 (include/nds/nds_p4.h): a Remix selection's preview is its own
 * preview kind, NDS_P4_SEL_BASE + content (above every FTKind), so nothing of
 * it aliases its parent's; the source slot keeps the parent's kind. These map
 * a preview kind back. Originals map to themselves. */
static u32 ndsCssPreviewKindContent(s32 kind)
{
    return (ndsP4Fighter(ndsP4SelContent((u32)kind)) != NULL) ?
        ndsP4SelContent((u32)kind) : 0u;
}

/* Selectable Metal Mario (p4_css.py KINDS) previews as his own source kind. */
static sb32 ndsCssPreviewKindIsMMario(s32 kind)
{
#if NDS_MMARIO
    return (kind == nFTKindMMario) ? TRUE : FALSE;
#else
    (void)kind;
    return FALSE;
#endif
}

static sb32 ndsCssPreviewKindValid(s32 kind)
{
    return (((kind >= nFTKindPlayableStart) &&
             (kind <= nFTKindPlayableEnd)) ||
            (ndsCssPreviewKindContent(kind) != 0u) ||
            (ndsCssPreviewKindIsMMario(kind) != FALSE)) ? TRUE : FALSE;
}

/* One bit per preview kind: the twelve, then the contents, then Metal Mario
 * (33 with P6's twenty contents). */
_Static_assert((nFTKindPlayableEnd + NDS_P4_CONTENT_LIMIT) < 64,
               "preview kind bits must fit a u64");
static u64 ndsCssPreviewKindBit(s32 kind)
{
    u32 content = ndsCssPreviewKindContent(kind);

    if (ndsCssPreviewKindIsMMario(kind) != FALSE)
    {
        return (u64)1u << (nFTKindPlayableEnd + NDS_P4_CONTENT_LIMIT);
    }
    return (content != 0u) ? ((u64)1u << (nFTKindPlayableEnd + content)) :
                             ((u64)1u << kind);
}

static s32 ndsCssPreviewKindParent(s32 kind)
{
    const NDSP4Fighter *f = ndsP4Fighter(ndsCssPreviewKindContent(kind));

    if (f != NULL)
    {
        return f->parent_kind;
    }
    return kind;
}

static FTData *ndsCssPreviewKindData(s32 kind)
{
    const NDSP4Fighter *f = ndsP4Fighter(ndsCssPreviewKindContent(kind));

    if (f != NULL)
    {
        return f->data;
    }
    return dFTManagerDataFiles[kind];
}

/* The preview kind each slot shows (nFTKindNull when empty). The source
 * slot's fkind is its parent. */
static s32 sNdsPlayersVSPreviewShownKind[GMCOMMON_PLAYERS_MAX];

static void ndsCssPreviewSetShown(u32 slot, s32 kind)
{
    sNdsPlayersVSPreviewShownKind[slot] = kind;
    sMNPlayersVSSlots[slot].fkind =
        (kind == nFTKindNull) ? nFTKindNull : ndsCssPreviewKindParent(kind);
    ndsP4SetPreviewContent(slot, (kind == nFTKindNull) ? 0u :
                                 ndsCssPreviewKindContent(kind));
}

/* The same-fighter, costume and shade rules for contents (the macros before
 * the source include). A slot is the same fighter as another when its kind
 * and its content both match. */
static s32 ndsCssSlotOfKind(const s32 *p_fkind)
{
    return (s32)(((uintptr_t)p_fkind - (uintptr_t)&sMNPlayersVSSlots[0].fkind) /
                 sizeof(sMNPlayersVSSlots[0]));
}

static u32 ndsCssSlotContent(s32 slot)
{
    return ((slot >= 0) && (slot < GMCOMMON_PLAYERS_MAX) &&
            (sMNPlayersVSSlots[slot].fkind != nFTKindNull)) ?
        ndsCssPreviewKindContent(sNdsPlayersVSPreviewShownKind[slot]) : 0u;
}

static sb32 ndsCssSameFighter(s32 a, s32 b)
{
    return ((sMNPlayersVSSlots[a].fkind == sMNPlayersVSSlots[b].fkind) &&
            (ndsCssSlotContent(a) == ndsCssSlotContent(b))) ? TRUE : FALSE;
}

static const u8 kNdsP4CssSelectedRow[NDS_P4_CONTENT_LIMIT] =
    NDS_P4_CSS_SELECTED_ROWS;

/* The Selected demo status of `parent` showing `content`: the content's own
 * add_to_css row (nFTDemoStatusWin1..4), else the source's for the parent,
 * selectable Metal Mario's being Mario's. */
static s32 ndsP4SelectedStatus(s32 parent, u32 content)
{
    if ((content != 0u) && (content < NDS_P4_CONTENT_LIMIT) &&
        (kNdsP4CssSelectedRow[content] >= 1u) &&
        (kNdsP4CssSelectedRow[content] <= 4u))
    {
        return nFTDemoStatusNull + (s32)kNdsP4CssSelectedRow[content];
    }
    return ndsBaseMNPlayersVSGetStatusSelected(
        (parent == nFTKindMMario) ? nFTKindMario : parent);
}

static s32 ndsP4MNPlayersVSGetStatusSelectedSlot(const s32 *p_fkind)
{
    return ndsP4SelectedStatus(*p_fkind,
                               ndsCssSlotContent(ndsCssSlotOfKind(p_fkind)));
}

static s32 ndsP4MNPlayersVSGetStatusSelectedKind(s32 kind)
{
    return ndsP4SelectedStatus(ndsCssPreviewKindParent(kind),
                               ndsCssPreviewKindContent(kind));
}

static const u8 *ndsCssSlotCostumes(s32 slot)
{
    const NDSP4Fighter *f = ndsP4Fighter(ndsCssSlotContent(slot));

    return ((f != NULL) && (f->present != NULL)) ?
        f->present->default_costumes : NULL;
}

s32 ndsCssCostumeCommon(const s32 *p_fkind, s32 color)
{
    const u8 *rows = ndsCssSlotCostumes(ndsCssSlotOfKind(p_fkind));

    return ((rows != NULL) && (color >= 0) && (color < 4)) ?
        (s32)rows[color] : (ftParamGetCostumeCommonID)(*p_fkind, color);
}

s32 ndsCssCostumeTeam(const s32 *p_fkind, s32 color)
{
    const u8 *rows = ndsCssSlotCostumes(ndsCssSlotOfKind(p_fkind));

    return ((rows != NULL) && (color >= 0) && (color < 3)) ?
        (s32)rows[4 + color] : (ftParamGetCostumeTeamID)(*p_fkind, color);
}

/* mnPlayersVSCheckCostumeUsed; the caller's fkind is its slot's. */
sb32 ndsCssCheckCostumeUsed(s32 fkind, s32 player, s32 costume)
{
    s32 i;

    (void)fkind;
    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        if ((player != i) && (ndsCssSameFighter(player, i) != FALSE) &&
            ((u32)costume == sMNPlayersVSSlots[i].costume))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* mnPlayersVSGetFreeCostumeRoyal: the first royal colour whose costume no
 * other slot of the same fighter holds. */
s32 ndsCssGetFreeCostumeRoyal(s32 fkind, s32 player)
{
    sb32 is_costume_used[GMCOMMON_PLAYERS_MAX];
    s32 i, j;

    (void)fkind;
    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        is_costume_used[i] = FALSE;
    }
    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        if ((i != player) && (ndsCssSameFighter(player, i) != FALSE))
        {
            for (j = 0; j < GMCOMMON_PLAYERS_MAX; j++)
            {
                if ((u32)ndsCssCostumeCommon(&sMNPlayersVSSlots[player].fkind, j) ==
                    sMNPlayersVSSlots[i].costume)
                {
                    is_costume_used[j] = TRUE;
                }
            }
        }
    }
    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        if (is_costume_used[i] == FALSE)
        {
            return i;
        }
    }
    return 0;
}

s32 ndsCssGetFreeCostume(s32 fkind, s32 player)
{
    if (sMNPlayersVSIsTeamBattle == FALSE)
    {
        return ndsCssCostumeCommon(&sMNPlayersVSSlots[player].fkind,
                                   ndsCssGetFreeCostumeRoyal(fkind, player));
    }
    return ndsCssCostumeTeam(&sMNPlayersVSSlots[player].fkind,
                             sMNPlayersVSSlots[player].team);
}

/* mnPlayersVSGetShade: in Team Battle, the lowest shade no teammate of the
 * same fighter holds. */
s32 ndsCssGetShade(s32 player)
{
    sb32 is_shade_used[GMCOMMON_PLAYERS_MAX];
    s32 i;

    if (sMNPlayersVSIsTeamBattle == FALSE)
    {
        return 0;
    }
    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        is_shade_used[i] = FALSE;
    }
    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        if ((player != i) && (ndsCssSameFighter(player, i) != FALSE) &&
            (sMNPlayersVSSlots[player].team == sMNPlayersVSSlots[i].team) &&
            (sMNPlayersVSSlots[i].shade < GMCOMMON_PLAYERS_MAX))
        {
            is_shade_used[sMNPlayersVSSlots[i].shade] = TRUE;
        }
    }
    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        if (is_shade_used[i] == FALSE)
        {
            return i;
        }
    }
    return 0;
}

/* mnPlayersVSGetFighterKindCount: the other slots with the slot's fighter. */
s32 ndsCssGetFighterKindCount(const s32 *p_fkind)
{
    s32 slot = ndsCssSlotOfKind(p_fkind);
    s32 count = 0, i;

    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        if (ndsCssSameFighter(slot, i) != FALSE)
        {
            count++;
        }
    }
    return (count != 0) ? count - 1 : count;
}

/* THE PREVIEWS. The native shell owns the select's 2D; its fighters are the
 * source's own objects, made by mnPlayersVSMakeFighter and run by its
 * processes. What the source reads of their files comes from a span of the
 * preview archive (nds_fighter_preview.c), which draws them too.
 *
 * A slot goes on showing the fighter it has until the one its token rests on
 * is in memory: most are, a second after the screen's entry, and are there in
 * the next frame. */

/* What the previews leave the scene's heap: the door underlay (41 KB), a card
 * (11 KB), the UI surface cache (13 KB) and the fighters' own objects come from
 * it. */
#define NDS_PLAYERS_VS_HEAP_KEEP_FREE (140u * 1024u)
#define NDS_PLAYERS_VS_HEAP_LENT_MIN (32u * 1024u)
/* What a preview fighter's objects may still take from the scene heap: a slot
 * whose fighter would leave less shows none rather than halt the select. */
#define NDS_PLAYERS_VS_FIGHTER_HEAP_FLOOR (24u * 1024u)
/* The select's cues fit in this much of the FGM arena; the rest is the
 * previews' until the exit, and the match's pinned cues get it back. */
#define NDS_PLAYERS_VS_FGM_KEEP (72u * 1024u)

typedef struct NDSPlayersVSPreview
{
    s32 wanted;         /* the kind asked for, nFTKindNull for none */
    u8 content;         /* the next sync's (ndsMNPlayersVSPreviewSetContent) */
    u8 travelling;      /* ... and whether its token is on its way */
    u8 remake;          /* the fighter shown is to be made again */
    s32 entry_kind;     /* the fighter and costume the last visit left, ... */
    s32 entry_costume;  /* ... -1 once a fighter was made */
#if NDS_PLAYTEST_LINES
    u32 wait_from;      /* VBlank count + 1 at the request, 0 when none waits */
#endif
} NDSPlayersVSPreview;

static NDSPlayersVSPreview sNdsPlayersVSPreviews[GMCOMMON_PLAYERS_MAX];
/* The preview kinds whose files were handed to the source in this visit, and
 * the addresses an added fighter's two motion rows had before. */
static u64 sNdsPlayersVSPreviewHanded;
static intptr_t sNdsPlayersVSPreviewScripts[NDS_P4_CONTENT_LIMIT][2];
static sb32 sNdsPlayersVSPreviewFgmLent;
volatile u32 gNdsPlayersVSPreviewFighterHeapShortCount;
/* Fighters made in this visit, and the source updates in which the frame was
 * the previews'. */
volatile u32 gNdsPlayersVSPreviewRebuildCount;
volatile u32 gNdsPlayersVSPreviewFrameCount;
volatile u32 gNdsPlayersVSPreviewDrawCount;
volatile f32 gNdsPlayersVSPreviewRotationY[GMCOMMON_PLAYERS_MAX];
volatile s32 gNdsPlayersVSPreviewStatus[GMCOMMON_PLAYERS_MAX];
volatile s32 gNdsPlayersVSPreviewMotion[GMCOMMON_PLAYERS_MAX];
volatile u32 gNdsPlayersVSPreviewFreeRotateFrames[GMCOMMON_PLAYERS_MAX];
volatile f32 gNdsPlayersVSPreviewLastFreeRotationY[GMCOMMON_PLAYERS_MAX];
volatile s32 gNdsPlayersVSPreviewLastFreeStatus[GMCOMMON_PLAYERS_MAX];
volatile s32 gNdsPlayersVSPreviewLastFreeMotion[GMCOMMON_PLAYERS_MAX];
volatile u32 gNdsPlayersVSPreviewSelectedMask;
volatile u32 gNdsPlayersVSPreviewVisibleMask;
volatile u32 gNdsPlayersVSPreviewExitCount;
volatile u32 gNdsPlayersVSPreviewCostumeChangeCount;
volatile u32 gNdsPlayersVSPreviewSelectedKindMask;
volatile u32
    gNdsPlayersVSPreviewSelectedKindFrames[NDS_MENU_SHELL_FIGHTER_KINDS];
volatile s32
    gNdsPlayersVSPreviewSelectedKindStatus[NDS_MENU_SHELL_FIGHTER_KINDS];
volatile s32
    gNdsPlayersVSPreviewSelectedKindMotion[NDS_MENU_SHELL_FIGHTER_KINDS];

_Static_assert((nFTKindPlayableEnd + 1) == NDS_MENU_SHELL_FIGHTER_KINDS,
               "PlayersVS production telemetry must cover every playable kind");
_Static_assert(nFTKindPlayableEnd < 32,
               "PlayersVS kind mask must cover every playable kind");

void ndsMNPlayersClearPreviewFighterFiles(s32 fkind)
{
    FTData *data;

    if (ndsCssPreviewKindValid(fkind) == FALSE)
    {
        return;
    }
    data = ndsCssPreviewKindData(fkind);
    if (data == NULL)
    {
        return;
    }
#define NDS_CSS_CLEAR_FILE(field_)                                             \
    do                                                                         \
    {                                                                          \
        if (data->field_ != NULL)                                              \
        {                                                                      \
            *data->field_ = NULL;                                              \
        }                                                                      \
    } while (0)
    NDS_CSS_CLEAR_FILE(p_file_main);
    NDS_CSS_CLEAR_FILE(p_file_mainmotion);
    NDS_CSS_CLEAR_FILE(p_file_submotion);
    NDS_CSS_CLEAR_FILE(p_file_model);
    NDS_CSS_CLEAR_FILE(p_file_special1);
    NDS_CSS_CLEAR_FILE(p_file_special2);
    NDS_CSS_CLEAR_FILE(p_file_special3);
    NDS_CSS_CLEAR_FILE(p_file_special4);
#undef NDS_CSS_CLEAR_FILE
    /* BattleShip stores the shield-pose file itself in this field at setup
     * time rather than dereferencing the pointer holder used by the siblings. */
    data->p_file_shieldpose = NULL;
}

/* The motion rows of an added fighter the select plays: his idle and his
 * picked pose. */
static FTMotionDesc *ndsMNPlayersVSPreviewMotion(s32 kind, u32 which)
{
    const s32 row = (which == 0u) ? 0 :
        (mnPlayersVSGetStatusSelected(ndsCssPreviewKindParent(kind)) -
         nFTDemoStatusNull);

    return &ndsCssPreviewKindData(kind)->submotion->motion_desc[row];
}

/* Hands a fighter's files to the source, which makes him from two things: his
 * attributes, where it looks for his main file (nothing is registered there,
 * so the attributes' offset in that file resolves to the address itself,
 * ndsRelocGetFileData), and an added fighter's two scripts (the cast's are in
 * the ROM's code). */
static void ndsMNPlayersVSPreviewHand(s32 kind,
                                      const NDSFighterPreviewSpan *span)
{
    const u32 content = ndsCssPreviewKindContent(kind);
    const u64 bit = ndsCssPreviewKindBit(kind);
    u32 i;

    *ndsCssPreviewKindData(kind)->p_file_main = span->attributes;
    for (i = 0u; (content != 0u) && (i < 2u); i++)
    {
        FTMotionDesc *const motion = ndsMNPlayersVSPreviewMotion(kind, i);

        if ((sNdsPlayersVSPreviewHanded & bit) == 0u)
        {
            sNdsPlayersVSPreviewScripts[content][i] = motion->offset;
        }
        motion->offset = (span->scripts[i] != NULL) ?
            (intptr_t)span->scripts[i] : (intptr_t)0x80000000;
    }
    sNdsPlayersVSPreviewHanded |= bit;
}

/* The spans are gone after the exit: no file, and the scripts where the
 * fighter's motion file goes (ndsP4BindMenuScripts). */
static void ndsMNPlayersVSPreviewTakeBack(s32 kind)
{
    const u32 content = ndsCssPreviewKindContent(kind);
    u32 i;

    if ((sNdsPlayersVSPreviewHanded & ndsCssPreviewKindBit(kind)) == 0u)
    {
        return;
    }
    ndsMNPlayersClearPreviewFighterFiles(kind);
    for (i = 0u; (content != 0u) && (i < 2u); i++)
    {
        ndsMNPlayersVSPreviewMotion(kind, i)->offset =
            sNdsPlayersVSPreviewScripts[content][i];
    }
}

static void ndsMNPlayersVSPreviewLendMemory(void)
{
    const u32 free_bytes = (u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
                                 (uintptr_t)gSYTaskmanGeneralHeap.ptr);
    u32 lent = 0u;
    void *memory;

    if (free_bytes >= (NDS_PLAYERS_VS_HEAP_KEEP_FREE +
                       NDS_PLAYERS_VS_HEAP_LENT_MIN + 0x40u))
    {
        lent = (free_bytes - NDS_PLAYERS_VS_HEAP_KEEP_FREE - 0x40u) & ~31u;
        ndsFighterPreviewLend(syTaskmanMalloc(lent, 0x20u), lent);
    }
    lent = 0u;
    memory = ndsAudioFgmLendTail(NDS_PLAYERS_VS_FGM_KEEP, &lent);
    sNdsPlayersVSPreviewFgmLent = (memory != NULL) ? TRUE : FALSE;
    ndsFighterPreviewLend(memory, lent);
    /* The front-end overlay before the select's own block: other scenes' code,
     * reloaded at the next scene dispatch. */
    lent = 0u;
    memory = ndsFrontendOverlayBorrowForSelect(&lent);
    ndsFighterPreviewLend(memory, lent);
}

/* A costume this slot's fighter has: one of its four common ids or a team
 * id (contents' own rows through the macros above). */
static sb32 ndsMNPlayersVSPreviewCostumeValid(u32 slot, s32 costume)
{
    s32 i;

    for (i = 0; i < 4; i++)
    {
        if ((ftParamGetCostumeCommonID(sMNPlayersVSSlots[slot].fkind, i) ==
             costume) ||
            ((i < 3) &&
             (ftParamGetCostumeTeamID(sMNPlayersVSSlots[slot].fkind, i) ==
              costume)))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* mnPlayersVSInitPlayer (mnplayersvs.c:4626) opens a slot in the costume the
 * last visit committed, and mnPlayersVSInitSlot makes its fighter in it; this
 * preview makes every fighter through mnPlayersVSUpdateFighter's free costume.
 * The shell names each slot's opening kind and committed costume
 * (ndsMNPlayersVSPreviewSetEntryCostume), and the slot's first fighter takes
 * the costume back if it is that kind. */
static void ndsMNPlayersVSPreviewTakeEntryCostume(u32 slot)
{
    NDSPlayersVSPreview *const preview = &sNdsPlayersVSPreviews[slot];
    const s32 costume = preview->entry_costume;
    GObj *fighter_gobj = sMNPlayersVSSlots[slot].player;

    if ((costume < 0) || (fighter_gobj == NULL) ||
        (sMNPlayersVSSlots[slot].is_fighter_selected == FALSE))
    {
        return;
    }
    /* First fighter made: a different kind is a new pick, which takes the
     * free costume as the source's does. */
    preview->entry_costume = -1;
    if ((sNdsPlayersVSPreviewShownKind[slot] != preview->entry_kind) ||
        ((s32)sMNPlayersVSSlots[slot].costume == costume) ||
        (ndsMNPlayersVSPreviewCostumeValid(slot, costume) == FALSE))
    {
        return;
    }
    sMNPlayersVSSlots[slot].costume = costume;
    ftParamInitAllParts(fighter_gobj, costume, sMNPlayersVSSlots[slot].shade);
}

/* The corrected source viewport maps BattleShip's 840-world-unit fighter-slot
 * pitch to exactly 64 DS pixels, so the source roots land at x=32/96/160/224.
 * That is ideal for the ordinary roster, but Donkey's wider silhouette can
 * cross the physical screen edge from the two 64-pixel outer panels. Keep the
 * inner pair source-exact and inset only 1P/4P by 80 world units (~6.1 DS px).
 *
 * This is presentation-only and deliberately lives after the source rebuild;
 * gameplay, the source CSS implementation, fighter scale, and joint transforms
 * remain untouched. Set the exact derived root position instead of accumulating
 * an offset so repeated player-kind / grab rebuilds are idempotent. */
#define NDS_CSS_OUTER_PREVIEW_INSET 40.0F
static u32 sNdsPlayersVSPreviewOnePlayer;

/* 0 the VS cards, 1 the 1P select's card, 2 the bonus selects' (P7 C2). */
void ndsMNPlayersVSPreviewSetOnePlayerLayout(u32 enabled)
{
    sNdsPlayersVSPreviewOnePlayer = (enabled <= 2u) ? enabled : 1u;
}

static void ndsMNPlayersVSPreviewApplyOuterSlotInset(u32 slot,
                                                      GObj *fighter_gobj)
{
    DObj *root;
    f32 x;

    if ((fighter_gobj == NULL) || (slot >= GMCOMMON_PLAYERS_MAX))
    {
        return;
    }
    root = DObjGetStruct(fighter_gobj);
    if (root == NULL)
    {
        return;
    }
    if ((sNdsPlayersVSPreviewOnePlayer != 0u) && (slot == 0u))
    {
        /* P7 C1: the 1P select's card is unscaled, so its fighter stands
         * where mnPlayers1PGameMakeFighter puts it (:1767-1774, x -1100,
         * y -850) at its own scale -- Remix's menu_zoom for a content. */
        s32 fkind = sMNPlayersVSSlots[slot].fkind;
        f32 scale = ((fkind >= nFTKindPlayableStart) &&
                     (fkind <= nFTKindPlayableEnd)) ?
            dSCSubsysFighterScales[fkind] : root->scale.vec.f.x;
        const NDSP4Fighter *f = ndsP4Fighter(
            ndsCssPreviewKindContent(sNdsPlayersVSPreviewShownKind[slot]));

        if ((f != NULL) && (f->present != NULL))
        {
            scale = f->present->menu_zoom;
        }
        else if (ndsCssPreviewKindIsMMario(
                     sNdsPlayersVSPreviewShownKind[slot]) != FALSE)
        {
            scale = dSCSubsysFighterScales[nFTKindMario];
        }
        /* The bonus selects' card (layout 2) is 33 px right: their fighter
         * stands at x -700 (mnPlayers1PBonusMakeFighter :1357). */
        root->translate.vec.f.x =
            (sNdsPlayersVSPreviewOnePlayer == 2u) ? -700.0F : -1100.0F;
        root->translate.vec.f.y = -850.0F;
        root->scale.vec.f.x = scale;
        root->scale.vec.f.y = scale;
        root->scale.vec.f.z = scale;
        return;
    }

    x = ((f32)slot * 840.0F) - 1250.0F;
    if (slot == 0u)
    {
        x += NDS_CSS_OUTER_PREVIEW_INSET;
    }
    else if (slot == (GMCOMMON_PLAYERS_MAX - 1u))
    {
        x -= NDS_CSS_OUTER_PREVIEW_INSET;
    }
    root->translate.vec.f.x = x;
    /* The P4 screen scales the cards by CARD_KN/CARD_KD at CARD_PITCH from
     * CARD_X, their top at CARD_Y (p4_css.py SCREEN). The camera (eye z 5000
     * on the origin, the viewport above) maps 840 world units to the source's
     * 69-unit panel pitch, world (0, 0) to source (160, 120): the source root
     * (-1250 + 840 x slot, -850) stands at the middle of its 69-unit panel,
     * 63.8 units below the panel's top (y 126). Each fighter now stands at
     * the middle of its card, as far below the card's top as the scaled
     * panel puts it, and scales with the card from its own scale row (the
     * outer inset above was for 64-pixel panels at the screen's edges; the
     * cards' middles are 34 pixels in). */
#define NDS_CSS_WORLD_PER_SOURCE (840.0F / 69.0F)
    {
        const f32 k = (f32)NDS_P4_CSS_CARD_KN / (f32)NDS_P4_CSS_CARD_KD;
        const f32 feet = (120.0F + (850.0F / NDS_CSS_WORLD_PER_SOURCE)) - 126.0F;

        root->translate.vec.f.x = (((f32)NDS_P4_CSS_CARD_X +
            ((f32)slot * (f32)NDS_P4_CSS_CARD_PITCH) + (34.5F * k)) - 160.0F) *
            NDS_CSS_WORLD_PER_SOURCE;
        root->translate.vec.f.y = -(((f32)NDS_P4_CSS_CARD_Y + (feet * k)) - 120.0F) *
            NDS_CSS_WORLD_PER_SOURCE;
    }
#undef NDS_CSS_WORLD_PER_SOURCE
    {
        s32 fkind = sMNPlayersVSSlots[slot].fkind;
        f32 scale = ((fkind >= nFTKindPlayableStart) &&
                     (fkind <= nFTKindPlayableEnd)) ?
            dSCSubsysFighterScales[fkind] : root->scale.vec.f.x;
        const NDSP4Fighter *f = ndsP4Fighter(
            ndsCssPreviewKindContent(sNdsPlayersVSPreviewShownKind[slot]));

        /* Remix's menu_zoom row stands in for dSCSubsysFighterScales
         * (Character.asm menu_zoom_patches, mnPlayersVSMakeFighter).
         * Selectable Metal Mario: the source's table stops at the twelve
         * (his read ran past it to a near-zero scale); Remix's row is
         * move_table_12's copy of Mario's. */
        if ((f != NULL) && (f->present != NULL))
        {
            scale = f->present->menu_zoom;
        }
        else if (ndsCssPreviewKindIsMMario(
                     sNdsPlayersVSPreviewShownKind[slot]) != FALSE)
        {
            scale = dSCSubsysFighterScales[nFTKindMario];
        }
        scale = scale * (f32)NDS_P4_CSS_CARD_KN / (f32)NDS_P4_CSS_CARD_KD;
        root->scale.vec.f.x = scale;
        root->scale.vec.f.y = scale;
        root->scale.vec.f.z = scale;
    }
}

static void ndsMNPlayersVSPreviewRemoveFighter(u32 slot)
{
    GObj *fighter_gobj = sMNPlayersVSSlots[slot].player;

    ndsFighterManagerRegisterDisplayFighter(NULL, slot);
    if (fighter_gobj != NULL)
    {
        ftManagerDestroyFighter(fighter_gobj);
        sMNPlayersVSSlots[slot].player = NULL;
    }
    ndsFighterPreviewHide(slot);
    ndsCssPreviewSetShown(slot, nFTKindNull);
}

/* mnPlayersVSUpdateFighter for the kind the slot shows from here on, which is
 * ready: a new fighter in place of the one it has, turned as that one was. */
static void ndsMNPlayersVSPreviewMake(u32 slot, s32 kind, s32 pkind,
                                      sb32 is_selected)
{
    const NDSFighterPreviewSpan *span;
    GObj *fighter_gobj;

    if (ndsSyMallocWouldFit(&gSYTaskmanGeneralHeap,
                            NDS_PLAYERS_VS_FIGHTER_HEAP_FLOOR, 4u) == FALSE)
    {
        gNdsPlayersVSPreviewFighterHeapShortCount++;
        ndsMNPlayersVSPreviewRemoveFighter(slot);
        return;
    }
    ndsCssPreviewSetShown(slot, kind);
    span = ndsFighterPreviewShow(
        slot, kind,
        mnPlayersVSGetFreeCostume(sMNPlayersVSSlots[slot].fkind, (s32)slot));
    ndsMNPlayersVSPreviewHand(kind, span);
    ndsFighterManagerRegisterDisplayFighter(NULL, slot);
    sMNPlayersVSSlots[slot].pkind = pkind;
    sMNPlayersVSSlots[slot].is_selected = is_selected;
    sMNPlayersVSSlots[slot].is_fighter_selected = is_selected;
    sMNPlayersVSSlots[slot].figatree_heap = ndsFighterPreviewFigatree(slot);
    mnPlayersVSUpdateFighter((s32)slot);
    ndsMNPlayersVSPreviewTakeEntryCostume(slot);
    fighter_gobj = sMNPlayersVSSlots[slot].player;
    ndsMNPlayersVSPreviewApplyOuterSlotInset(slot, fighter_gobj);
    if (fighter_gobj != NULL)
    {
        ndsFighterManagerRegisterDisplayFighter(fighter_gobj, slot);
    }
    gNdsPlayersVSPreviewRebuildCount++;
}

/* P2-1N Stage D: the native shell owns the 2D CSS, but its fighter previews
 * remain the source's real fighter objects. This is the smallest faithful
 * subset of mnPlayersVSFuncStart: the same reloc context, fighter manager,
 * fighter camera, light, mnPlayersVSMakeFighter and preview process. The
 * source portrait/cursor/gate GObjs are intentionally omitted because the UI
 * kit already owns those layers. */
void ndsMNPlayersVSPreviewInit(void)
{
    LBRelocSetup rl_setup;
    s32 i;

    if (sNdsPlayersVSPreviewActive != FALSE)
    {
        return;
    }
    gNdsPlayersVSPreviewRebuildCount = 0u;
    gNdsPlayersVSPreviewFrameCount = 0u;
    gNdsPlayersVSPreviewDrawCount = 0u;
    gNdsPlayersVSPreviewSelectedMask = 0u;
    gNdsPlayersVSPreviewVisibleMask = 0u;
    gNdsPlayersVSPreviewSelectedKindMask = 0u;
    for (i = 0; i < ARRAY_COUNT(sMNPlayersVSSlots); i++)
    {
        gNdsPlayersVSPreviewRotationY[i] = 0.0F;
        gNdsPlayersVSPreviewStatus[i] = -1;
        gNdsPlayersVSPreviewMotion[i] = -1;
        gNdsPlayersVSPreviewFreeRotateFrames[i] = 0u;
        gNdsPlayersVSPreviewLastFreeRotationY[i] = 0.0F;
        gNdsPlayersVSPreviewLastFreeStatus[i] = -1;
        gNdsPlayersVSPreviewLastFreeMotion[i] = -1;
    }
    for (i = 0; i <= nFTKindPlayableEnd; i++)
    {
        gNdsPlayersVSPreviewSelectedKindFrames[i] = 0u;
        gNdsPlayersVSPreviewSelectedKindStatus[i] = -1;
        gNdsPlayersVSPreviewSelectedKindMotion[i] = -1;
    }

    rl_setup.table_addr = (uintptr_t)&lLBRelocTableAddr;
    rl_setup.table_files_num = (u32)&llRelocFileCount;
    rl_setup.file_heap = NULL;
    rl_setup.file_heap_size = 0;
    rl_setup.status_buffer = sMNPlayersVSStatusBuffer;
    rl_setup.status_buffer_size = ARRAY_COUNT(sMNPlayersVSStatusBuffer);
    rl_setup.force_status_buffer = sMNPlayersVSForceStatusBuffer;
    rl_setup.force_status_buffer_size = ARRAY_COUNT(sMNPlayersVSForceStatusBuffer);
    lbRelocInitSetup(&rl_setup);

    /* BattleShip initializes the particle/effect owners before fighter setup
     * (mnPlayersVSFuncStart:4753-4757). The native-shell subset used to skip
     * both, so a CSS re-entry after Results inherited bank-0 pointers into the
     * Results taskman arena. That arena is rewound on PlayersVS entry; once a
     * preview spawned common script 91, lbParticleMakeChildScriptID dereferenced
     * the stale script-table slot and took a data abort. Recreate the source
     * scene-lifetime owners here before any preview fighter can run. */
    efParticleInitAll();
    efManagerInitEffects();
    ftManagerAllocFighter(FTDATA_FLAG_SUBMOTION, 4);
    ndsFighterPreviewOpen();
    ndsMNPlayersVSPreviewLendMemory();
    sNdsPlayersVSPreviewHanded = 0u;

    for (i = 0; i < ARRAY_COUNT(sMNPlayersVSSlots); i++)
    {
        memset(&sNdsPlayersVSPreviews[i], 0, sizeof(sNdsPlayersVSPreviews[i]));
        sNdsPlayersVSPreviews[i].wanted = nFTKindNull;
        sNdsPlayersVSPreviews[i].entry_costume = -1;
        sMNPlayersVSSlots[i].player = NULL;
        sMNPlayersVSSlots[i].figatree_heap = NULL;
        sMNPlayersVSSlots[i].pkind = nFTPlayerKindNot;
        sMNPlayersVSSlots[i].fkind = nFTKindNull;
        sMNPlayersVSSlots[i].costume = 0;
        sMNPlayersVSSlots[i].shade = 0;
        sMNPlayersVSSlots[i].is_selected = FALSE;
        sMNPlayersVSSlots[i].is_fighter_selected = FALSE;
        sMNPlayersVSSlots[i].is_status_selected = FALSE;
        sNdsPlayersVSPreviewShownKind[i] = nFTKindNull;
        ndsP4SetPreviewContent((u32)i, 0u);
    }
    /* The native shell seeds the actual rule/team values immediately after its
     * descriptor is loaded.  Start from a deterministic neutral state so a
     * second CSS entry cannot inherit this file-global from the prior scene. */
    sMNPlayersVSIsTeamBattle = FALSE;
    sNdsPlayersVSPreviewRulesReady = FALSE;
    mnPlayersVSMakeFighterCamera();
    ndsMNPlayersVSFitFighterCamera();
    scSubsysFighterSetLightParams(45.0F, 45.0F, 0xFF, 0xFF, 0xFF, 0xFF);
    sNdsPlayersVSPreviewActive = TRUE;
}

/* P2-2a: the shell owns the 2D controls, but costume/shade behavior stays in
 * BattleShip.  This mirrors mnPlayersVSUpdateGameMode + mnPlayersVSUpdateGateAll
 * and mnPlayersVSCheckTeamSelectInRangeAll rather than inventing DS-side team
 * appearance rules.  In particular, entering Team Battle first parks every
 * live shade at 4, then recomputes each fighter in slot order so duplicate
 * same-character teammates get the same shade allocation as the source. */
void ndsMNPlayersVSPreviewSyncRules(sb32 is_team_battle, const u8 *teams,
                                    u32 team_count)
{
    sb32 new_team_battle;
    sb32 mode_changed;
    u32 changed_mask = 0u;
    u32 i;

    if (sNdsPlayersVSPreviewActive == FALSE)
    {
        return;
    }
    ndsFighterPreviewService();
    new_team_battle = (is_team_battle != FALSE) ? TRUE : FALSE;
    mode_changed = ((sNdsPlayersVSPreviewRulesReady != FALSE) &&
                    (sMNPlayersVSIsTeamBattle != new_team_battle)) ? TRUE :
                                                                       FALSE;

    for (i = 0u; i < ARRAY_COUNT(sMNPlayersVSSlots); i++)
    {
        s32 team = (i < team_count && teams != NULL) ? (s32)teams[i] :
                                                       nSCBattleTeamIDRed;

        if ((team < nSCBattleTeamIDRed) || (team > nSCBattleTeamIDGreen))
        {
            team = nSCBattleTeamIDRed;
        }
        if ((sNdsPlayersVSPreviewRulesReady != FALSE) &&
            (sMNPlayersVSSlots[i].team != team))
        {
            changed_mask |= 1u << i;
        }
        sMNPlayersVSSlots[i].team = team;
    }

    if ((mode_changed != FALSE) && (new_team_battle != FALSE))
    {
        /* mnPlayersVSUpdateGameMode:1940-1946. Shade 4 is a temporary sentinel
         * so UpdateGateAll's sequential mnPlayersVSGetShade calls do not see a
         * stale 0..3 shade from the previous FFA arrangement. */
        for (i = 0u; i < ARRAY_COUNT(sMNPlayersVSSlots); i++)
        {
            if (sMNPlayersVSSlots[i].fkind != nFTKindNull)
            {
                sMNPlayersVSSlots[i].shade = 4;
            }
        }
    }
    sMNPlayersVSIsTeamBattle = new_team_battle;

    if (sNdsPlayersVSPreviewRulesReady != FALSE)
    {
        for (i = 0u; i < ARRAY_COUNT(sMNPlayersVSSlots); i++)
        {
            GObj *fighter_gobj = sMNPlayersVSSlots[i].player;

            if ((sMNPlayersVSSlots[i].fkind == nFTKindNull) ||
                (fighter_gobj == NULL) ||
                ((mode_changed == FALSE) &&
                 (((changed_mask >> i) & 1u) == 0u)))
            {
                continue;
            }
            sMNPlayersVSSlots[i].costume = mnPlayersVSGetFreeCostume(
                sMNPlayersVSSlots[i].fkind, (s32)i);
            sMNPlayersVSSlots[i].shade = mnPlayersVSGetShade(i);
            ftParamInitAllParts(fighter_gobj,
                                sMNPlayersVSSlots[i].costume,
                                sMNPlayersVSSlots[i].shade);
        }
    }
    sNdsPlayersVSPreviewRulesReady = TRUE;
}

/* P4: the Remix content each slot's next sync asks for (0 = the original on
 * that kind). Sync previews it as its own kind. */
void ndsMNPlayersVSPreviewSetContent(u32 slot, u32 content)
{
    if (slot < GMCOMMON_PLAYERS_MAX)
    {
        sNdsPlayersVSPreviews[slot].content = (u8)content;
    }
}

/* Whether the slot's token is on its way over the grid at the next sync. A
 * carried token crosses a portrait in seven tics; a travelling slot keeps its
 * fighter (owner, 2026-10-11: "CSS slowness/stuttering when panning over
 * fighter portraits"). */
void ndsMNPlayersVSPreviewSetTravelling(u32 slot, sb32 is_travelling)
{
    if (slot < GMCOMMON_PLAYERS_MAX)
    {
        sNdsPlayersVSPreviews[slot].travelling = (u8)is_travelling;
    }
}

void ndsMNPlayersVSPreviewSync(u32 slot, s32 pkind, s32 fkind,
                               sb32 is_selected)
{
    NDSPlayersVSPreview *preview;
    s32 shown;

    /* BattleShip's PlayersVS state is four independent player slots. */
    if ((sNdsPlayersVSPreviewActive == FALSE) ||
        (slot >= ARRAY_COUNT(sMNPlayersVSSlots)))
    {
        return;
    }
    preview = &sNdsPlayersVSPreviews[slot];
    if ((pkind == nFTPlayerKindNot) || (ndsCssPreviewKindValid(fkind) == FALSE))
    {
        fkind = nFTKindNull;
        is_selected = (pkind == nFTPlayerKindNot) ? FALSE : is_selected;
    }
    /* A Remix selection on its parent's kind previews as its own kind; from
     * here on `fkind` is the preview kind. */
    if ((fkind != nFTKindNull) && (preview->content != 0u))
    {
        const NDSP4Fighter *p4 = ndsP4Fighter(preview->content);

        if ((p4 != NULL) && (p4->parent_kind == fkind))
        {
            fkind = (s32)(NDS_P4_SEL_BASE + preview->content);
        }
    }
    shown = sNdsPlayersVSPreviewShownKind[slot];
    if (fkind == shown)
    {
        /* The source's events on the fighter that is there: the player's kind
         * changed, or his token was picked up again. */
        if ((fkind != nFTKindNull) &&
            ((sMNPlayersVSSlots[slot].player == NULL) ||
             (sMNPlayersVSSlots[slot].pkind != pkind) ||
             ((sMNPlayersVSSlots[slot].is_fighter_selected != FALSE) &&
              (is_selected == FALSE))))
        {
            preview->remake = TRUE;
        }
        preview->wanted = fkind;
        ndsFighterPreviewWant(slot, -1);
        sMNPlayersVSSlots[slot].pkind = pkind;
        sMNPlayersVSSlots[slot].is_selected = is_selected;
        sMNPlayersVSSlots[slot].is_fighter_selected = is_selected;
        if (preview->remake != FALSE)
        {
            preview->remake = FALSE;
            ndsMNPlayersVSPreviewMake(slot, fkind, pkind, is_selected);
        }
        return;
    }
    if (fkind == nFTKindNull)
    {
        /* An emptied slot has nothing to wait for. */
        ndsMNPlayersVSPreviewRemoveFighter(slot);
        ndsFighterPreviewWant(slot, -1);
        preview->wanted = nFTKindNull;
        preview->remake = FALSE;
        sMNPlayersVSSlots[slot].pkind = pkind;
        sMNPlayersVSSlots[slot].is_selected = FALSE;
        sMNPlayersVSSlots[slot].is_fighter_selected = FALSE;
        return;
    }
    /* A token on its way asks for nothing yet. A completed selection does, and
     * so does a slot that has no fighter to show meanwhile. */
    if ((preview->travelling != FALSE) && (is_selected == FALSE) &&
        (shown != nFTKindNull))
    {
        preview->wanted = nFTKindNull;
        ndsFighterPreviewWant(slot, -1);
        return;
    }
    if (preview->wanted != fkind)
    {
        preview->wanted = fkind;
#if NDS_PLAYTEST_LINES
        /* The entry's own fighters come behind the loading cover. */
        preview->wait_from = (gNdsPlayersVSPreviewFrameCount != 0u) ?
            ndsPlatformVBlankCount() + 1u : 0u;
#endif
    }
    ndsFighterPreviewWant(slot, fkind);
    if (ndsFighterPreviewHasFailed(fkind) != FALSE)
    {
        /* The card did not give it: the panel stays empty, and it is not
         * asked for again in this visit. */
        ndsMNPlayersVSPreviewRemoveFighter(slot);
        sMNPlayersVSSlots[slot].pkind = pkind;
        return;
    }
    if (ndsFighterPreviewIsReady(fkind) != FALSE)
    {
        preview->remake = FALSE;
        ndsMNPlayersVSPreviewMake(slot, fkind, pkind, is_selected);
        ndsFighterPreviewWant(slot, -1);
    }
}

/* P2-3 (owner, 2026-08-23: "should be able to change skins by selecting the 3d
 * preview").  THE SOURCE MECHANISM IS UNCHANGED -- this is only a different
 * button reaching it.  mnPlayersVSFuncRun gives each of the four C-buttons one
 * costume id through `ftParamGetCostumeCommonID(fkind, button)`, refuses a
 * costume another player already holds with `mnPlayersVSCheckCostumeUsed`, and
 * otherwise assigns costume+shade and re-inits the preview's parts
 * (mnplayersvs.c:3369-3406/:3287).  The DS pad has no C-buttons, so the shell
 * asks for the NEXT free id in that same four-entry cycle instead of a
 * specific one; every id, the used test, the shade and the re-init are the
 * source's own.
 *
 * Returns the new costume id, or -1 when the slot cannot change (no selected
 * fighter, Team Battle -- where the source takes the costume from the team --
 * or all four ids already held). */
s32 ndsMNPlayersVSPreviewCycleCostume(u32 slot)
{
    s32 fkind;
    s32 current;
    s32 i;
    s32 player = (s32)slot;

    if ((sNdsPlayersVSPreviewActive == FALSE) ||
        (slot >= ARRAY_COUNT(sMNPlayersVSSlots)))
    {
        return -1;
    }
    if (sMNPlayersVSIsTeamBattle != FALSE)
    {
        return -1;
    }
    if ((sMNPlayersVSSlots[slot].player == NULL) ||
        (sMNPlayersVSSlots[slot].is_fighter_selected == FALSE))
    {
        return -1;
    }
    fkind = sMNPlayersVSSlots[slot].fkind;
    if (fkind == nFTKindNull)
    {
        return -1;
    }
    current = sMNPlayersVSSlots[slot].costume;

    /* Start one past whichever button id currently matches, so repeated
     * presses walk the source's own 0,1,2,3 order rather than restarting. */
    {
        s32 start = 0;

        for (i = 0; i < 4; i++)
        {
            if (ftParamGetCostumeCommonID(sMNPlayersVSSlots[slot].fkind, i) ==
                current)
            {
                start = i + 1;
                break;
            }
        }
        for (i = 0; i < 4; i++)
        {
            s32 button = (start + i) & 3;
            s32 costume =
                ftParamGetCostumeCommonID(sMNPlayersVSSlots[slot].fkind, button);

            if (costume == current)
            {
                continue;
            }
            if (mnPlayersVSCheckCostumeUsed(sMNPlayersVSSlots[slot].fkind,
                                            player, costume) != FALSE)
            {
                continue;
            }
            sMNPlayersVSSlots[slot].costume = costume;
            sMNPlayersVSSlots[slot].shade = mnPlayersVSGetShade(player);
            ftParamInitAllParts(sMNPlayersVSSlots[slot].player, costume,
                                sMNPlayersVSSlots[slot].shade);
            NDS_DIAG(gNdsPlayersVSPreviewCostumeChangeCount++);
            return costume;
        }
    }
    return -1;
}

/* P3: a guest's character select shows the costume the host resolved for a
 * slot -- the host runs mnPlayersVSFuncRun's costume rules (the C-button ids,
 * mnPlayersVSCheckCostumeUsed, the team costumes) for every slot and publishes
 * the result. Applied only while the preview shows the same fighter, and only
 * a costume that fighter has (a common or a team id). TRUE when it changed. */
sb32 ndsMNPlayersVSPreviewSetCostume(u32 slot, s32 fkind, s32 costume)
{
    s32 player = (s32)slot;

    if ((sNdsPlayersVSPreviewActive == FALSE) ||
        (slot >= ARRAY_COUNT(sMNPlayersVSSlots)) ||
        (sMNPlayersVSSlots[slot].player == NULL) ||
        (sMNPlayersVSSlots[slot].fkind != fkind) || (fkind == nFTKindNull) ||
        ((s32)sMNPlayersVSSlots[slot].costume == costume) ||
        (ndsMNPlayersVSPreviewCostumeValid(slot, costume) == FALSE))
    {
        return FALSE;
    }
    sMNPlayersVSSlots[slot].costume = costume;
    sMNPlayersVSSlots[slot].shade = mnPlayersVSGetShade(player);
    ftParamInitAllParts(sMNPlayersVSSlots[slot].player, costume,
                        sMNPlayersVSSlots[slot].shade);
    return TRUE;
}

u32 ndsMNPlayersVSPreviewGetAppearance(u32 slot)
{
    if ((sNdsPlayersVSPreviewActive == FALSE) ||
        (slot >= ARRAY_COUNT(sMNPlayersVSSlots)))
    {
        return 0u;
    }
    return ((u32)sMNPlayersVSSlots[slot].costume & 0xffu) |
           (((u32)sMNPlayersVSSlots[slot].shade & 0xffu) << 8);
}

void ndsMNPlayersVSPreviewSetEntryCostume(u32 slot, u32 kind, s32 costume)
{
    if (slot < ARRAY_COUNT(sMNPlayersVSSlots))
    {
        sNdsPlayersVSPreviews[slot].entry_kind = (s32)kind;
        sNdsPlayersVSPreviews[slot].entry_costume = costume;
    }
}

sb32 ndsMNPlayersVSPreviewSettled(u32 slot)
{
    if ((sNdsPlayersVSPreviewActive == FALSE) ||
        (slot >= ARRAY_COUNT(sMNPlayersVSSlots)))
    {
        return FALSE;
    }
    return ((sMNPlayersVSSlots[slot].player != NULL) &&
            (sMNPlayersVSSlots[slot].is_fighter_selected != FALSE) &&
            (sNdsPlayersVSPreviews[slot].wanted ==
             sNdsPlayersVSPreviewShownKind[slot])) ? TRUE : FALSE;
}

void ndsMNPlayersVSPreviewFrame(void)
{
    GObj *fighters[NDS_FIGHTER_PREVIEW_SLOTS] = { NULL, NULL, NULL, NULL };
    u32 slot;

    if (sNdsPlayersVSPreviewActive == FALSE)
    {
        return;
    }
    gNdsRendererProfileFrameCount++;
    /* With the shell's func_start NULL, these are only the fighter camera and
     * fighter GObjs created above: rotation, figatree, script and the
     * selected-status transition advance here every CSS tic. */
    gcRunAll();

    gNdsPlayersVSPreviewFrameCount++;
    gNdsPlayersVSPreviewSelectedMask = 0u;
    gNdsPlayersVSPreviewVisibleMask = 0u;
    for (slot = 0u; slot < ARRAY_COUNT(sMNPlayersVSSlots); slot++)
    {
        GObj *fighter_gobj = sMNPlayersVSSlots[slot].player;

        if (sMNPlayersVSSlots[slot].is_fighter_selected != FALSE)
        {
            gNdsPlayersVSPreviewSelectedMask |= 1u << slot;
        }
        if (fighter_gobj != NULL)
        {
            FTStruct *fp = ftGetStruct(fighter_gobj);

            gNdsPlayersVSPreviewRotationY[slot] =
                DObjGetStruct(fighter_gobj)->rotate.vec.f.y;
            if (fp != NULL)
            {
                gNdsPlayersVSPreviewStatus[slot] = fp->status_id;
                gNdsPlayersVSPreviewMotion[slot] = fp->motion_id;
                if ((sMNPlayersVSSlots[slot].is_fighter_selected != FALSE) &&
                    (sMNPlayersVSSlots[slot].fkind >= nFTKindPlayableStart) &&
                    (sMNPlayersVSSlots[slot].fkind <= nFTKindPlayableEnd))
                {
                    u32 fkind = (u32)sMNPlayersVSSlots[slot].fkind;

                    gNdsPlayersVSPreviewSelectedKindMask |= 1u << fkind;
                    gNdsPlayersVSPreviewSelectedKindFrames[fkind]++;
                    gNdsPlayersVSPreviewSelectedKindStatus[fkind] = fp->status_id;
                    gNdsPlayersVSPreviewSelectedKindMotion[fkind] = fp->motion_id;
                }
                if (sMNPlayersVSSlots[slot].is_fighter_selected == FALSE)
                {
                    gNdsPlayersVSPreviewFreeRotateFrames[slot]++;
                    gNdsPlayersVSPreviewLastFreeRotationY[slot] =
                        gNdsPlayersVSPreviewRotationY[slot];
                    gNdsPlayersVSPreviewLastFreeStatus[slot] = fp->status_id;
                    gNdsPlayersVSPreviewLastFreeMotion[slot] = fp->motion_id;
                }
            }
            if ((fighter_gobj->flags & GOBJ_FLAG_HIDDEN) == 0u)
            {
                gNdsPlayersVSPreviewVisibleMask |= 1u << slot;
                fighters[slot] = fighter_gobj;
            }
        }
    }
    /* BattleShip hides an NA/null fighter object immediately, and an empty
     * frame shows none. BG0 stays on for the next one: to turn it on takes a
     * second retrace (ndsPlatformEndFrame), in the middle of the hand's way. */
    ndsPlatformSet3DLayerEnabled(TRUE);
    ndsFighterPreviewDraw(fighters);
    gNdsPlayersVSPreviewDrawCount++;
#if NDS_PLAYTEST_LINES
    for (slot = 0u; slot < ARRAY_COUNT(sMNPlayersVSSlots); slot++)
    {
        NDSPlayersVSPreview *const preview = &sNdsPlayersVSPreviews[slot];

        if ((preview->wait_from != 0u) && (fighters[slot] != NULL) &&
            (sNdsPlayersVSPreviewShownKind[slot] == preview->wanted))
        {
            /* On screen from the next VBlank. */
            ndsMenuShellPreviewWait(ndsPlatformVBlankCount() + 2u -
                                    preview->wait_from);
            preview->wait_from = 0u;
        }
    }
#endif
}

void ndsMNPlayersVSPreviewExit(void)
{
    u32 slot;
    s32 kind;

    sNdsPlayersVSPreviewOnePlayer = 0u;
    if (sNdsPlayersVSPreviewActive == FALSE)
    {
        return;
    }
    for (slot = 0u; slot < ARRAY_COUNT(sMNPlayersVSSlots); slot++)
    {
        ndsMNPlayersVSPreviewRemoveFighter(slot);
        sMNPlayersVSSlots[slot].figatree_heap = NULL;
    }
    /* The spans' memory is others' from here on: nothing of them may stay
     * behind in a fighter's data, and no read may be on its way. */
    for (kind = nFTKindPlayableStart;
         kind < (s32)(NDS_P4_SEL_BASE + NDS_P4_CONTENT_LIMIT); kind++)
    {
        if (ndsCssPreviewKindValid(kind) != FALSE)
        {
            ndsMNPlayersVSPreviewTakeBack(kind);
        }
    }
    ndsFighterPreviewClose();
    if (sNdsPlayersVSPreviewFgmLent != FALSE)
    {
        sNdsPlayersVSPreviewFgmLent = FALSE;
        ndsAudioFgmReclaimTail();
    }
    ndsFTManagerRestoreKirbyPreviewMainMotion();
    sNdsPlayersVSPreviewActive = FALSE;
    gNdsPlayersVSPreviewExitCount++;
}

/* Only mnPlayersVSStartScene below uses this, and that is compiled out with the
 * P2-1e menu shell on -- marked rather than bracketed so the guard stays one
 * block around the scene it belongs to. */
static SYTaskmanSetup ndsMNPlayersVSMakeTaskmanSetup(void)
    __attribute__((unused));

static SYTaskmanSetup ndsMNPlayersVSMakeTaskmanSetup(void)
{
    SYTaskmanSetup setup = dMNPlayersVSTaskmanSetup;

    setup.scene_setup.arena_start = ndsTaskmanArenaStart();
    setup.scene_setup.arena_size = ndsTaskmanArenaSize();
    setup.func_start = mnPlayersVSFuncStart;
    return setup;
}

static void ndsMNPlayersVSClearControllerState(void)
{
    s32 i;

    gSYControllerConnectedNum = 2;
    for (i = 0; i < MAXCONTROLLERS; i++)
    {
        gSYControllerDeviceStatuses[i] = -1;
        gSYControllerDevices[i].button_tap = 0;
        gSYControllerDevices[i].button_hold = 0;
        gSYControllerDevices[i].button_update = 0;
        gSYControllerDevices[i].button_release = 0;
        gSYControllerDevices[i].stick_range.x = 0;
        gSYControllerDevices[i].stick_range.y = 0;
    }
    gSYControllerDeviceStatuses[0] = 0;
    gSYControllerDeviceStatuses[1] = 1;
}

static void ndsMNPlayersVSRecordSlotProof(void)
{
    s32 i;
    u32 selected_mask = 0;
    u32 kind_mask = 0;
    u32 cursors = 0;
    u32 pucks = 0;
    u32 gates = 0;
    u32 heaps = 0;
    u32 controller_mask = 0;

    for (i = 0; i < ARRAY_COUNT(sMNPlayersVSSlots); i++)
    {
        if (sMNPlayersVSSlots[i].pkind != nFTPlayerKindNot)
        {
            kind_mask |= 1u << i;
        }
        if (sMNPlayersVSSlots[i].is_fighter_selected != FALSE)
        {
            selected_mask |= 1u << i;
        }
        if (sMNPlayersVSSlots[i].cursor != NULL)
        {
            cursors++;
        }
        if (sMNPlayersVSSlots[i].puck != NULL)
        {
            pucks++;
        }
        if (sMNPlayersVSSlots[i].panel != NULL)
        {
            gates++;
        }
        if (sMNPlayersVSSlots[i].figatree_heap != NULL)
        {
            heaps++;
        }
        if (sMNPlayersVSControllerOrders[i] != -1)
        {
            controller_mask |= 1u << i;
        }
    }

    gNdsPlayersVSOriginalControllerOrderMask = controller_mask;
    gNdsPlayersVSOriginalSlotKindMask = kind_mask;
    gNdsPlayersVSOriginalSlotSelectedMask = selected_mask;
    gNdsPlayersVSOriginalCursorCount = cursors;
    gNdsPlayersVSOriginalPuckCount = pucks;
    gNdsPlayersVSOriginalGateCount = gates;
    gNdsPlayersVSOriginalFigatreeHeapCount = heaps;
}

void mnPlayersVSFuncStart(void)
{
    GObj *main_gobj;
    LBRelocSetup rl_setup;
    s32 i;

    gNdsPlayersVSOriginalFuncStartResult =
        NDS_PLAYERS_VS_ORIGINAL_FUNC_START_PASS;

    rl_setup.table_addr = (uintptr_t)&lLBRelocTableAddr;
    rl_setup.table_files_num = (u32)&llRelocFileCount;
    rl_setup.file_heap = NULL;
    rl_setup.file_heap_size = 0;
    rl_setup.status_buffer = sMNPlayersVSStatusBuffer;
    rl_setup.status_buffer_size = ARRAY_COUNT(sMNPlayersVSStatusBuffer);
    rl_setup.force_status_buffer = sMNPlayersVSForceStatusBuffer;
    rl_setup.force_status_buffer_size =
        ARRAY_COUNT(sMNPlayersVSForceStatusBuffer);

    lbRelocInitSetup(&rl_setup);
    lbRelocLoadFilesListed(dMNPlayersVSFileIDs, sMNPlayersVSFiles);
    if (gNdsPlayersVSOriginalLoadedFileCount == 7u)
    {
        gNdsPlayersVSOriginalSetupMask |= (1u << 0);
    }

    main_gobj = gcMakeGObjSPAfter(nGCCommonKindPlayerSelect,
                                  mnPlayersVSFuncRun,
                                  15,
                                  GOBJ_PRIORITY_DEFAULT);
    sNdsPlayersVSMainGObj = main_gobj;
    if (main_gobj != NULL)
    {
        gNdsPlayersVSOriginalMainGObjID = main_gobj->id;
        gNdsPlayersVSOriginalSetupMask |= (1u << 1);
    }

    gcMakeDefaultCameraGObj(16, GOBJ_PRIORITY_DEFAULT, 100,
                            COBJ_FLAG_ZBUFFER,
                            GPACK_RGBA8888(0x00, 0x00, 0x00, 0x00));
    if (sGCCamerasActiveNum >= 1u)
    {
        gNdsPlayersVSOriginalCameraCount = sGCCamerasActiveNum;
        gNdsPlayersVSOriginalSetupMask |= (1u << 2);
    }

    efParticleInitAll();
    efManagerInitEffects();
    ndsMNPlayersVSClearControllerState();
    mnPlayersVSUpdateControllerOrders();
    mnPlayersVSInitVars();
    ftManagerAllocFighter(FTDATA_FLAG_SUBMOTION, 4);

    for (i = nFTKindPlayableStart; i <= nFTKindPlayableEnd; i++)
    {
        ftManagerSetupFilesAllKind(i);
    }
    for (i = 0; i < ARRAY_COUNT(sMNPlayersVSSlots); i++)
    {
        sMNPlayersVSSlots[i].figatree_heap =
            syTaskmanMalloc(gFTManagerFigatreeHeapSize, 0x10);
    }
    gNdsPlayersVSOriginalSetupMask |= (1u << 3);

    mnPlayersVSMakePortraitCamera();
    mnPlayersVSMakeCursorCamera();
    mnPlayersVSMakePuckCamera();
    mnPlayersVSMakePlayerKindCamera();
    mnPlayersVSMakeGateCamera();
    mnPlayersVSMakePlayerKindSelectCamera();
    mnPlayersVSMakeFighterCamera();
    ndsMNPlayersVSFitFighterCamera();
    mnPlayersVSMakeTeamSelectCamera();
    mnPlayersVSMakeHandicapLevelCamera();
    mnPlayersVSMakePortraitWallpaperCamera();
    mnPlayersVSMakePortraitFlashCamera();
    mnPlayersVSMakeReadyCamera();
    gNdsPlayersVSOriginalSetupMask |= (1u << 4);

    mnPlayersVSMakeWallpaper();
    mnPlayersVSMakePortraitAll();
    mnPlayersVSInitSlotAll();
    mnPlayersVSMakeLabels();
    mnPlayersVSMakePuckAdjust();
    mnPlayersVSMakePuckGlow();
    mnPlayersVSMakeCostumeSync();
    mnPlayersVSMakeSpotlight();
    mnPlayersVSMakeReady();
    scSubsysFighterSetLightParams(45.0F, 45.0F, 0xFF, 0xFF, 0xFF, 0xFF);
    gNdsPlayersVSOriginalSetupMask |= (1u << 5);

    ndsMNPlayersVSRecordSlotProof();

    gNdsPlayersVSOriginalGObjCount = (u32)gcGetGObjsActiveNum();
    gNdsPlayersVSOriginalSObjCount = sGCSpritesActiveNum;
    gNdsPlayersVSOriginalPortraitCount =
        (sGCSpritesActiveNum >= GMCOMMON_FIGHTERS_PLAYABLE_NUM) ?
        GMCOMMON_FIGHTERS_PLAYABLE_NUM : sGCSpritesActiveNum;
    gNdsPlayersVSOriginalTime = (u32)sMNPlayersVSTimeValue;
    gNdsPlayersVSOriginalStock = (u32)sMNPlayersVSStockValue;
    gNdsPlayersVSOriginalGameRule = (u32)sMNPlayersVSGameRule;
    gNdsPlayersVSOriginalIsTeam = (u32)sMNPlayersVSIsTeamBattle;
    gNdsPlayersVSOriginalIsStageSelect =
        (u32)gSCManagerTransferBattleState.is_stage_select;
    gNdsPlayersVSOriginalSetupMask |= (1u << 6);
    gNdsPlayersVSOriginalSetupMask |= (1u << 7);
    gNdsPlayersVSOriginalDeferredMask =
        (1u << 0) | /* continuous character-select input */
        (1u << 1) | /* fighter object import/display */
        (1u << 2);  /* continuous menu rendering/audio */
    gNdsPlayersVSOriginalSetupResult =
        NDS_PLAYERS_VS_ORIGINAL_SETUP_PASS;
}

static void ndsMNPlayersVSSeedReadyPlayers(void)
{
    s32 i;

    ndsMNPlayersVSClearControllerState();
    sMNPlayersVSTotalTimeTics = I_SEC_TO_TICS(1) + 1;
    sMNPlayersVSIsStart = FALSE;
    sMNPlayersVSStartProceedWait = 0;
    gSCManagerTransferBattleState.is_stage_select = TRUE;

    for (i = 0; i < ARRAY_COUNT(sMNPlayersVSSlots); i++)
    {
        sMNPlayersVSSlots[i].cursor_status = nMNPlayersCursorStatusPointer;
        sMNPlayersVSSlots[i].is_fighter_selected = FALSE;
        sMNPlayersVSSlots[i].is_selected = FALSE;
        sMNPlayersVSSlots[i].pkind = nFTPlayerKindNot;
        sMNPlayersVSSlots[i].fkind = nFTKindNull;
        sMNPlayersVSSlots[i].team = 0;
        sMNPlayersVSSlots[i].costume = 0;
        sMNPlayersVSSlots[i].shade = 0;
        sMNPlayersVSSlots[i].cpu_level = 1;
        sMNPlayersVSSlots[i].handicap = 0;
    }

    sMNPlayersVSSlots[0].pkind = nFTPlayerKindMan;
    sMNPlayersVSSlots[0].fkind = nFTKindMario;
    sMNPlayersVSSlots[0].is_fighter_selected = TRUE;
    sMNPlayersVSSlots[0].is_selected = TRUE;
    sMNPlayersVSSlots[0].holder_player = 0;
    sMNPlayersVSSlots[0].held_player = -1;

    sMNPlayersVSSlots[1].pkind = nFTPlayerKindMan;
    sMNPlayersVSSlots[1].fkind = nFTKindFox;
    sMNPlayersVSSlots[1].is_fighter_selected = TRUE;
    sMNPlayersVSSlots[1].is_selected = TRUE;
    sMNPlayersVSSlots[1].holder_player = 1;
    sMNPlayersVSSlots[1].held_player = -1;
}

static void ndsMNPlayersVSRunMainTick(u32 *updates)
{
    mnPlayersVSFuncRun(sNdsPlayersVSMainGObj);
    (*updates)++;
    gNdsPlayersVSReadyTransitionUpdateCount = *updates;
}

void ndsMNPlayersVSRunReadyTransitionProbe(void)
{
    u32 updates = 0;
    u32 mask = 0;
    u32 i;

    gNdsPlayersVSReadyTransitionResult =
        NDS_PLAYERS_VS_READY_TRANSITION_FAIL;
    gNdsPlayersVSReadyTransitionMask = 0;
    gNdsPlayersVSReadyTransitionScenePrevBefore =
        gSCManagerSceneData.scene_prev;
    gNdsPlayersVSReadyTransitionSceneCurrBefore =
        gSCManagerSceneData.scene_curr;

    if (((gNdsPlayersVSOriginalSetupMask & 0xffu) == 0xffu) &&
        (sNdsPlayersVSMainGObj != NULL))
    {
        mask |= (1u << 0);
    }

    ndsMNPlayersVSSeedReadyPlayers();
    if ((mnPlayersVSCheckReady() != FALSE) &&
        (gSCManagerTransferBattleState.is_stage_select != FALSE))
    {
        mask |= (1u << 1);
    }

    gNdsPlayersVSReadyTransitionInputMask = START_BUTTON;
    gSYControllerDevices[0].button_tap = START_BUTTON;
    gSYControllerDevices[0].button_hold = START_BUTTON;
    ndsMNPlayersVSRunMainTick(&updates);

    if (sMNPlayersVSIsStart != FALSE)
    {
        mask |= (1u << 2);
    }
    if (gNdsPlayersVSReadyTransitionInputMask == START_BUTTON)
    {
        mask |= (1u << 3);
    }

    for (i = 0; i < 31u; i++)
    {
        ndsMNPlayersVSClearControllerState();
        ndsMNPlayersVSRunMainTick(&updates);
        if (sSYTaskmanStatus == nSYTaskmanStatusLoadScene)
        {
            break;
        }
    }

    if ((gSCManagerTransferBattleState.pl_count == 2u) &&
        (gSCManagerTransferBattleState.cp_count == 0u))
    {
        mask |= (1u << 4);
    }
    if ((gSCManagerSceneData.scene_prev == nSCKindPlayersVS) &&
        (gSCManagerSceneData.scene_curr == nSCKindMaps))
    {
        mask |= (1u << 5);
    }

    gNdsPlayersVSReadyTransitionTaskmanStatus = (u32)sSYTaskmanStatus;
    if (sSYTaskmanStatus == nSYTaskmanStatusLoadScene)
    {
        mask |= (1u << 6);
    }

    gcEjectAll();
    NDS_DIAG(gNdsPlayersVSReadyTransitionCleanupCount++);
    mask |= (1u << 7);

    gNdsPlayersVSReadyTransitionPlayerCount =
        gSCManagerTransferBattleState.pl_count;
    gNdsPlayersVSReadyTransitionCpuCount =
        gSCManagerTransferBattleState.cp_count;
    gNdsPlayersVSReadyTransitionP0FKind =
        gSCManagerTransferBattleState.players[0].fkind;
    gNdsPlayersVSReadyTransitionP1FKind =
        gSCManagerTransferBattleState.players[1].fkind;
    gNdsPlayersVSReadyTransitionStageSelect =
        gSCManagerTransferBattleState.is_stage_select;
    gNdsPlayersVSReadyTransitionScenePrevFinal =
        gSCManagerSceneData.scene_prev;
    gNdsPlayersVSReadyTransitionSceneCurrFinal =
        gSCManagerSceneData.scene_curr;
    gNdsPlayersVSReadyTransitionMask = mask;
    if (mask == 0xffu)
    {
        gNdsPlayersVSReadyTransitionResult =
            NDS_PLAYERS_VS_READY_TRANSITION_PASS;
    }
}

#if !NDS_MENU_SHELL
/* P2-1e defines the real character-select scene in src/nds/nds_menu_shell.c.
 * This one runs the ORIGINAL mnPlayersVSFuncStart, which loads seven menu
 * files, sets up all twelve fighters and allocates four figatree heaps out of
 * the scene arena -- the bounded proof path, not a playable screen. */
void mnPlayersVSStartScene(void)
{
    dMNPlayersVSVideoSetup.zbuffer =
        SYVIDEO_ZBUFFER_START(320, 240, 0, 10, u16);
    syVideoInit(&dMNPlayersVSVideoSetup);

    gNdsPlayersVSOriginalStartResult =
        NDS_PLAYERS_VS_ORIGINAL_START_PASS;

    {
        SYTaskmanSetup setup = ndsMNPlayersVSMakeTaskmanSetup();
        scManagerFuncUpdate(&setup);
    }
}
#endif
