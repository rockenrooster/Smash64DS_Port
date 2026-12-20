/* P2-6 step 8. 1P Mode menu (1P GAME / TRAINING / BONUS 1 / BONUS 2).
 *
 * Source import: textual include of
 * decomp/BattleShip-main/decomp/src/mn/mn1pmode/mn1pmode.c whole,
 * following src/import/battleship_mnoption.c (scene TU with the scene
 * entry imported as ndsBase* and re-exported under its source name, so a
 * later measured DS arena rebudget has a seam and the diff stays reviewable).
 * The adapter is a verbatim pass-through; no behaviour invented here.
 *
 * The include OWNS every symbol it defines under its source name
 * (unified-owner rule, see src/import/battleship_sc1pgame_runtime.c file doc).
 * No shims, no stubs in this TU.
 *
 * Reloc: dMN1PModeFileIDs (:39) loads llMNCommonFileID + llMN1PFileID.
 * Both staged: reloc_data.h externs + NDS_MN1P_RELOC_SYMBOLS block;
 * staged 2026-09-04 by scripts/menus/stage_reloc_file.py. No unstaged file.
 *
 * Shims vs unresolved, see handoff report:
 * - Menu enum MN1PModeOptions (decomp mn/mndef.h:205-216): in
 *   include/mn/mndef.h since the 2026-09-05 header widening.
 * - nMNOptionTabStatus* (decomp mn/mndef.h:218-225): already carried by port
 *   include/mn/mndef.h, no action.
 * - ovl1_VRAM / ovl18_BSS_END (used :885): left unresolved; arena owner
 *   decides (link reveals).
 * - All other externs (gc/gm/lb/sy/sc/ft/if/audio/controller/reloc):
 *   left unresolved, no shims, no stubs; link reveals the port owner.
 * - Collisions needing reported gating (not renamed away, behaviour must win):
 *   mn1PModeStartScene (adapter below) vs
 *   src/port/title_backend.c:412 NDS_SCENE_STUB.
 */

#include "nds_build_config.h"

#if NDS_1P_GAME

#include <stdint.h>
#include <PR/gbi.h>
#include <PR/ultratypes.h>
#include <gm/gmsound.h>
#include <mn/menu.h>
#if NDS_MENU_SHELL
#include <nds/nds_menu_shell.h>
#endif
#include <reloc_data.h>
#include <sc/scene.h>
#include <sys/audio.h>
#include <sys/controller.h>
#include <sys/obj.h>
#include <sys/objhelper.h>
#include <sys/objman.h>
#include <sys/rdp.h>
#include <sys/taskman.h>
#include <sys/video.h>

#define mn1PModeStartScene ndsBaseMN1PModeStartScene
void ndsBaseMN1PModeStartScene(void);

static void ndsMN1PModeDraw(void);

#define gcDrawAll ndsMN1PModeDraw
#include "../../decomp/BattleShip-main/decomp/src/mn/mn1pmode/mn1pmode.c"
#undef gcDrawAll

#undef mn1PModeStartScene

/* TRAINING MODE IS OPEN AGAIN (owner, 2026-10-18, P7 Board 4 C4; it was
 * closed on 2026-10-02 by a tap filter that answered its confirm with the
 * denied sound). Every tab reads the source's taps. */

static void ndsMN1PModeDraw(void)
{
#if NDS_MENU_SHELL
    /* The source owns state and transitions; the DS owns presentation.  This
     * menu has no 3D/display-time gameplay work, so do not run the retired N64
     * sprite/RDP draw path just to discover that it cannot reach the panel. */
    ndsMenuShellOnePlayerModePresent(
        (u32)sMN1PModeOption,
        (sMN1PModeIsProceedScene != FALSE) ? TRUE : FALSE);
#else
    gcDrawAll();
#endif
}

void mn1PModeStartScene(void)
{
#if NDS_1P_INTRO_BAKE
    /* The intro bake's loop (scripts/menus/bake_1p_intro_stills.ps1) comes
     * back here from each picture's soft reset, the 1P game's battle before
     * it: on to the 1P select as the menu's 1P GAME goes (mn1PModeFuncRun's
     * scene write, player 1), without the menu's frames. */
    if (gSCManagerSceneData.scene_prev == nSCKind1PGame)
    {
        gSCManagerSceneData.scene_prev = nSCKind1PMode;
        gSCManagerSceneData.scene_curr = nSCKind1PGamePlayers;
        gSCManagerSceneData.player = 0;
        return;
    }
#endif
    ndsBaseMN1PModeStartScene();
#if NDS_MENU_SHELL
    ndsMenuShellOnePlayerModeExit();
#endif
}

#endif /* NDS_1P_GAME */
