/* Calico/ndstool overlay 0. Keep persistent menu state in the resident image;
 * code/read-only data and scene relocation workspaces share the VS loan.
 * This script is passed BEFORE nds_hot_text.ld, as in Calico's overlay example,
 * so these input sections are claimed before the resident .main wildcard. */
PHDRS {
    ovltable PT_LOAD FLAGS(0x200007);
    ovl_frontend PT_LOAD FLAGS(0x200007);
}

/* These guards are called from shared frame/input/sprite code even in battle.
 * Their mutable state already stays resident. Keep the complete UI commit
 * dependency set here so that no unloaded-code call is hidden behind a branch. */
SECTIONS {
    .text.frontend_resident : {
        :nds_menu_shell.o (.text.ndsMenuShellOnePlayerCssOwnsSource2D
            .text.ndsMenuShellWalkWantsResultsStart)
        :nds_ui_kit.o (.text.ndsUiKitCommit .text.ndsUiKitOam
            .text.ndsUiKitObjBase .text.ndsUiKitObjAt .text.ndsUiKitSpriteSize
            .text.ndsUiKitImageMetric
            .rodata.kNdsUiKitImageMetrics .rodata.kNdsUiKitNetImageMetrics
            .rodata.ndsUiKitCommit.*)
        /* The Results OBJ tenant's entry points that every scene's frame and
         * Thaw call (P8 R6); the rest of nds_results_oam.o is in the Results
         * block below. */
        :nds_results_oam.o (.text.ndsResultsOamEnterPending
            .text.ndsResultsOamEnterPending.* .text.ndsResultsOamExit
            .text.ndsResultsOamExit.* .text.ndsResultsOamBeginFrame
            .text.ndsResultsOamBeginFrame.* .text.ndsResultsOamEndFrame
            .text.ndsResultsOamEndFrame.* .text.ndsResultsOamCommit
            .text.ndsResultsOamCommit.*)
        /* The same of the 2D presenter; the rest of it is beside its scenes. */
        :nds_source2d.o (.text.ndsSource2DEnterForScene .text.ndsSource2DEnterForScene.*
            .text.ndsSource2DEnterPending .text.ndsSource2DEnterPending.*
            .text.ndsSource2DExit .text.ndsSource2DExit.*
            .text.ndsSource2DIsActive .text.ndsSource2DIsActive.*
            .text.ndsSource2DBeginFrame .text.ndsSource2DBeginFrame.*
            .text.ndsSource2DCommit .text.ndsSource2DCommit.*
            .text.ndsS2DSceneIsTenant .text.ndsS2DSceneIsTenant.*
            .text.ndsS2DIsHome .text.ndsS2DIsHome.*
            .text.ndsS2DResetCache .text.ndsS2DResetCache.*)
        . = ALIGN(4);
    } >main AT>lma9 :main = 0xff
}
INSERT BEFORE .main;

SECTIONS {
    /* FIVE OUTPUT SECTIONS, ONE LOAD SEGMENT (2026-10-11; training's, 2026-10-19). The linker merges
     * identical strings across the input sections of one output section, and
     * the VS Results block's fighter names were merged into a 1P select's copy
     * in the range Results lends (garbage names, a data abort). Each range a
     * scene keeps -- training's head, the 1P head, the select's block, the Results block -- is
     * its own output section, so its strings stay inside it. */
    /* TRAINING'S HEAD (P7 C4, 2026-10-19): a training battle runs only its
     * own scene and the common-file loader, so it keeps just this section and
     * borrows everything after __nds_frontend_training_end -- the 1P head
     * below too (the 1P Game's, the bonus stages', Master Hand's, the
     * Polygons' motion tables). Two contents on Hyrule Temple ran the heap out
     * with the whole head kept (sc1PTrainingModeFuncStart, 8 B left). Its own
     * output section, so its merged strings stay inside it;
     * check_frontend_overlay.py holds it to that range. */
    .ovl.frontend.training ALIGN(32) : {
        __nds_frontend_start = .;
        :battleship_sc1ptrainingmode.o (.text .text.* .rodata .rodata.*)
        :battleship_sc1pgame_runtime.o (.text.ndsSC1PLoadCommonFiles)
        /* Single functions and tables of other files, in every part: what only
         * that part reaches (scripts/tools/menu_only.py writes the lists). */
        /* menu_only.py training { */
        :nds_ifcommon_oam.o (.text.ndsIFCommonTrainingFillRect .text.ndsIFCommonTrainingFillRect.*)
        /* } */
        . = ALIGN(32);
        __nds_frontend_training_end = .;
    } AT>ovlmem :ovl_frontend = 0xff

    .ovl.frontend.head . : {
        /* 1P BATTLE-TIME HEAD (2026-10-01). Everything a 1P, bonus or
         * training battle can execute or read from this overlay sits
         * first; a battle of those kinds keeps it and borrows the tail
         * (__nds_frontend_1p_end..__nds_frontend_end, menu and scene code
         * plus the scene status buffers) as asset storage, as a VS battle
         * borrows the whole range. ndsFrontendOverlayRestoreTail reloads
         * the overlay before any tail code runs again.
         *
         * PER STAGE (2026-10-20): the head is five output sections -- this
         * core (the manager and the 1P Game, which every 1P battle runs and
         * returns into), Giant Donkey Kong's motion table, Master Hand's code
         * and table, the Fighting Polygon Team's motion tables, the bonus
         * boards' and Race to the Finish's code -- and a battle keeps the core
         * and only its own stage's parts (ndsFrontendOverlayBeginScene; Race
         * to the Finish runs the Polygons and its own code, adjacent): Bowser and
         * Ganondorf ended Giant Donkey Kong 12-13 KB from the heap's end with
         * the whole head kept. Each part is its own output section, so the
         * strings it merges stay inside it. */
        :battleship_sc1pmanager.o (.text .text.* .rodata .rodata.*)
        :battleship_sc1pgame_runtime.o (.text .text.* .rodata .rodata.*)
        :battleship_sc1pgame_runtime.o (.data.dSC1PGameStageDesc
            .data.dSC1PGameComputerDesc .data.dSC1PGameZoomEyeX .data.dSC1PGameZoomEyeY
            .data.dSC1PGameKirbyTeamCopyKinds .data.dSC1PGameStageCommonSleepTics)
        :battleship_sc1pmanager.o (.data.dSC1PManagerSubsysOverlay
            .data.dSC1PManagerObjectsOverlay .data.dSC1PManager1PIntroOverlay
            .data.dSC1PManager1PBonusStageOverlay .data.dSC1PManager1PGameOverlay
            .data.dSC1PManager1PContinueOverlay .data.dSC1PManager1PStageClearOverlay
            .data.dSC1PManager1PChallengerOverlay .data.dSC1PManagerEndingOverlay
            .data.dSC1PManagerStaffrollOverlay .data.dSC1PManagerCongraOverlay
            .data.dSC1PManagerMessageOverlay)
        /* menu_only.py head { */
        :battleship_ftcommon_entry.o (.text.ftCommonAppearSetPosition .text.ftCommonAppearSetPosition.*)
        :battleship_gmcamera.o (.text.gmCameraSetStatusAnim .text.gmCameraSetStatusAnim.*)
        :battleship_ifcommon.o (
            .text.ifCommonBattleBossDefeatSetGameStatus .text.ifCommonBattleBossDefeatSetGameStatus.*)
        :nds_kirby_hat_residency.o (.text.ndsKirbyHatPrepare1PMatch .text.ndsKirbyHatPrepare1PMatch.*)
        :nds_p7_progress.o (.text.ndsP7SetFighterUnlocked .text.ndsP7SetFighterUnlocked.*
            .text.ndsP7SetStageUnlocked .text.ndsP7SetStageUnlocked.*)
        :nds_p7_records.o (.text.ndsP7OnePParentBegin .text.ndsP7OnePParentBegin.*
            .text.ndsP7OnePParentEnd .text.ndsP7OnePParentEnd.*)
        :nds_p7_unlocks.o (.rodata.sNdsP7UnlockRows .rodata.sNdsP7UnlockRows.*
            .text.ndsP7UnlockCompanions .text.ndsP7UnlockCompanions.*
            .text.ndsP7UnlockCompiled .text.ndsP7UnlockCompiled.* .text.ndsP7UnlockDeliver .text.ndsP7UnlockDeliver.*
            .text.ndsP7UnlockMatch .text.ndsP7UnlockMatch.* .text.ndsP7UnlockPending .text.ndsP7UnlockPending.*
            .text.ndsP7UnlockRow .text.ndsP7UnlockRow.*)
        /* } */
        . = ALIGN(32);
        __nds_frontend_1p_gdonkey = .;
    } AT>ovlmem :ovl_frontend = 0xff

    /* The 1P Game's opponents' motion tables (2026-10-11): the Fighting
     * Polygon Team, Giant Donkey Kong and Master Hand are made only by the
     * 1P Game and its intro, which keep this head; their FTData rows stay
     * resident (ftManagerAllocFighter writes every kind's row, not these
     * tables). VS battles borrow these 36 KB; each 1P stage keeps only its
     * own opponents' table. */
    .ovl.frontend.gdonkey . : {
        :battleship_ftdata.o (.data.dFTGDonkeyMotionDescs)
        . = ALIGN(32);
        __nds_frontend_1p_boss = .;
    } AT>ovlmem :ovl_frontend = 0xff

    .ovl.frontend.boss . : {
        :battleship_sc1pgameboss.o (.text .text.* .rodata .rodata.*)
        :battleship_ftboss.o (.text .text.* .rodata .rodata.*)
        :battleship_ftboss_status_1.o (.text .text.* .rodata .rodata.*)
        :battleship_ftboss_status_2.o (.text .text.* .rodata .rodata.*)
        :battleship_ftboss_status_3.o (.text .text.* .rodata .rodata.*)
        :battleship_ftboss_status_4.o (.text .text.* .rodata .rodata.*)
        :battleship_wpbossbullet.o (.text .text.* .rodata .rodata.*)
        :battleship_ftboss.o (.data.dFTBossSpecialStatusDescs
            .data.ftbosswait .data.dFTBossWaitRandomStatusLookup
            .data.dFTBossWaitRandomStatusIDs)
        :battleship_wpbossbullet.o (.data.dWPBossBulletNormalWeaponDesc
            .data.dWPBossBulletHardWeaponDesc)
        :battleship_sc1pgameboss.o (.data.dSC1PGameBossWallpapers
            .data.dSC1PGameBossPlans0 .data.dSC1PGameBossPlans1
            .data.dSC1PGameBossPlans2 .data.dSC1PGameBossPlans3
            .data.dSC1PGameBossAnims0 .data.dSC1PGameBossAnims1
            .data.dSC1PGameBossAnims2 .data.dSC1PGameBossAnims3
            .data.dSC1PGameBossEffects0 .data.dSC1PGameBossEffects1
            .data.dSC1PGameBossEffects2 .data.dSC1PGameBossEffects3
            .data.dSC1PGameBossCometEnvColorR .data.dSC1PGameBossCometEnvColorG
            .data.dSC1PGameBossCometEnvColorB)
        :battleship_ftdata.o (.data.dFTBossMotionDescs)
        . = ALIGN(32);
        __nds_frontend_1p_polygon = .;
    } AT>ovlmem :ovl_frontend = 0xff

    .ovl.frontend.polygon . : {
        :battleship_ftdata.o (.data.dFTNMarioMotionDescs .data.dFTNFoxMotionDescs
            .data.dFTNDonkeyMotionDescs .data.dFTNSamusMotionDescs
            .data.dFTNLuigiMotionDescs .data.dFTNLinkMotionDescs
            .data.dFTNYoshiMotionDescs .data.dFTNCaptainMotionDescs
            .data.dFTNKirbyMotionDescs .data.dFTNPikachuMotionDescs
            .data.dFTNPurinMotionDescs .data.dFTNNessMotionDescs)
        . = ALIGN(32);
        __nds_frontend_1p_bonus = .;
    } AT>ovlmem :ovl_frontend = 0xff

    .ovl.frontend.bonus . : {
        :battleship_sc1pbonusstage.o (.text .text.* .rodata .rodata.*)
        :battleship_sc1pbonusstagefiles.o (.text .text.* .rodata .rodata.*)
        :battleship_grbonus3.o (.text .text.* .rodata .rodata.*)
        :battleship_item_tarubomb.o (.text .text.* .rodata .rodata.*)
        :battleship_item_target.o (.text .text.* .rodata .rodata.*)
        :battleship_item_target.o (.data.dITTargetItemDesc)
        :battleship_item_tarubomb.o (.data.dITTaruBombItemDesc
            .data.dITTaruBombStatusDescs)
        :battleship_sc1pbonusstage.o (.data.dSC1PBonusStageTargetDescs
            .data.dSC1PBonusStageBumperDescs .data.dSC1PBonusStagePlatformDescs
            .data.dSC1PBonusStageBoardedPlatformDescs
            .data.dSC1PBonusStageTimerUnitLengths .data.dSC1PBonusStageTimerDigitPositions)
        . = ALIGN(32);
        __nds_frontend_1p_end = .;
    } AT>ovlmem :ovl_frontend = 0xff

    .ovl.frontend . : {
        :battleship_mntitlefiles.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mntitle.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnvsmode.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnmaps.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        /* The stage select's previews: only the Maps scene runs them. */
        :nds_stage_preview.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnoption.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnbackupclear.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnsoundtest.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnscreenadjust.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnmessage.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mndata.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnvsrecord.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mncharacters.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mn1pmode.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mn1pcontinue.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnplayers1pgame.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnplayers1pbonus.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mncongra.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningroom.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningportraits.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningmario.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningdonkey.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeninglink.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningsamus.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningyoshi.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningkirby.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningfox.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvopeningpikachu.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mvending.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        /* Non-VS scenes retain this overlay for their complete nested call.
         * The 1P runtime's boss/death/camera closure moved here too: its shared
         * callers test the 1P game rule/type or are themselves boss code. */
        :battleship_sc1pintro.o (.text .text.* .rodata .rodata.*)
        :battleship_sc1pstageclear.o (.text .text.* .rodata .rodata.*)
        :battleship_sc1pchallenger.o (.text .text.* .rodata .rodata.*)
        :battleship_scstaffroll.o (.text .text.* .rodata .rodata.*)
        :battleship_scautodemo.o (.text .text.* .rodata .rodata.*)
        :battleship_scautodemofiles.o (.text .text.* .rodata .rodata.*)
        :battleship_scexplain.o (.text .text.* .rodata .rodata.*)
        :battleship_scexplainfiles.o (.text .text.* .rodata .rodata.*)
        /* The 2D presenter of the 1P intro, stage clear, continue, challenger,
         * message, staff roll and congratulations scenes, all in this section
         * (ndsS2DSceneIsTenant), but its resident entry points. */
        :nds_source2d.o (.text .text.* .rodata .rodata.*)
        /* menu_only.py middle { */
        :battleship_ftmanager.o (.text.ndsFTManagerSetupPreviewFilesP4 .text.ndsFTManagerSetupPreviewFilesP4.*)
        :battleship_lbparticle.o (
            .text.ndsParticleDrawOwnTextureParallelogram .text.ndsParticleDrawOwnTextureParallelogram.*)
        :battleship_mnstartup.o (.text.mnStartupFuncStart .text.mnStartupFuncStart.*
            .text.mnStartupLogoThreadUpdate .text.mnStartupLogoThreadUpdate.*
            .text.mnStartupStartScene .text.mnStartupStartScene.*)
        :battleship_scsubsyscontroller.o (
            .text.scSubsysControllerGetPlayerStickInRangeLR .text.scSubsysControllerGetPlayerStickInRangeLR.*
            .text.scSubsysControllerGetPlayerStickInRangeUD .text.scSubsysControllerGetPlayerStickInRangeUD.*
            .text.scSubsysControllerGetPlayerStickLR .text.scSubsysControllerGetPlayerStickLR.*
            .text.scSubsysControllerGetPlayerStickUD .text.scSubsysControllerGetPlayerStickUD.*)
        :battleship_sys_video.o (.text.syVideoSetCenterOffsets .text.syVideoSetCenterOffsets.*
            .text.syVideoSetFlags .text.syVideoSetFlags.*)
        :nds_audio_assets.o (.text.ndsAudioAssetDiagnosticsReset .text.ndsAudioAssetDiagnosticsReset.*)
        :nds_audio_bgm.o (.text.ndsAudioBgmDiagnosticsReset .text.ndsAudioBgmDiagnosticsReset.*)
        :nds_audio_fgm.o (.text.ndsAudioFgmDiagnosticsReset .text.ndsAudioFgmDiagnosticsReset.*)
        :nds_platform.o (.text.ndsPlatformClearOriginalSpritePreview .text.ndsPlatformClearOriginalSpritePreview.*
            .text.ndsPlatformSet3DViewportSource .text.ndsPlatformSet3DViewportSource.*
            .text.ndsPlatformTransitionSnapshotToN64Frame .text.ndsPlatformTransitionSnapshotToN64Frame.*)
        :scene_backend.o (.text.ndsCollisionRuntimeDiagnosticsReset .text.ndsCollisionRuntimeDiagnosticsReset.*
            .text.ndsOpeningMarioRecordRunTick .text.ndsOpeningMarioRecordRunTick.*
            .text.ndsOpeningNameRecordRunTick .text.ndsOpeningNameRecordRunTick.*
            .text.ndsOpeningNameRecordStart .text.ndsOpeningNameRecordStart.*
            .text.ndsOpeningRoomCObjViewportIsSet .text.ndsOpeningRoomCObjViewportIsSet.*
            .text.ndsOpeningRoomCaptureBossShadowCountsBefore .text.ndsOpeningRoomCaptureBossShadowCountsBefore.*
            .text.ndsOpeningRoomCaptureBossShadowCreation .text.ndsOpeningRoomCaptureBossShadowCreation.*
            .text.ndsOpeningRoomCaptureCloseUpOverlayCameraCountsBefore .text.ndsOpeningRoomCaptureCloseUpOverlayCameraCountsBefore.*
            .text.ndsOpeningRoomCaptureCloseUpOverlayCameraCreation .text.ndsOpeningRoomCaptureCloseUpOverlayCameraCreation.*
            .text.ndsOpeningRoomCaptureCloseUpOverlayCreation .text.ndsOpeningRoomCaptureCloseUpOverlayCreation.*
            .text.ndsOpeningRoomCaptureDeskCountsBefore .text.ndsOpeningRoomCaptureDeskCountsBefore.*
            .text.ndsOpeningRoomCaptureDeskCreation .text.ndsOpeningRoomCaptureDeskCreation.*
            .text.ndsOpeningRoomCaptureHazeCountsBefore .text.ndsOpeningRoomCaptureHazeCountsBefore.*
            .text.ndsOpeningRoomCaptureHazeCreation .text.ndsOpeningRoomCaptureHazeCreation.*
            .text.ndsOpeningRoomCaptureLogoCameraCountsBefore .text.ndsOpeningRoomCaptureLogoCameraCountsBefore.*
            .text.ndsOpeningRoomCaptureLogoCameraCreation .text.ndsOpeningRoomCaptureLogoCameraCreation.*
            .text.ndsOpeningRoomCaptureLogoCountsBefore .text.ndsOpeningRoomCaptureLogoCountsBefore.*
            .text.ndsOpeningRoomCaptureLogoCreation .text.ndsOpeningRoomCaptureLogoCreation.*
            .text.ndsOpeningRoomCaptureOutsideCountsBefore .text.ndsOpeningRoomCaptureOutsideCountsBefore.*
            .text.ndsOpeningRoomCaptureOutsideCreation .text.ndsOpeningRoomCaptureOutsideCreation.*
            .text.ndsOpeningRoomCapturePencilsCountsBefore .text.ndsOpeningRoomCapturePencilsCountsBefore.*
            .text.ndsOpeningRoomCapturePencilsCreation .text.ndsOpeningRoomCapturePencilsCreation.*
            .text.ndsOpeningRoomCaptureScene1CameraCountsBefore .text.ndsOpeningRoomCaptureScene1CameraCountsBefore.*
            .text.ndsOpeningRoomCaptureScene1CameraCreation .text.ndsOpeningRoomCaptureScene1CameraCreation.*
            .text.ndsOpeningRoomCaptureScene2CameraCountsBefore .text.ndsOpeningRoomCaptureScene2CameraCountsBefore.*
            .text.ndsOpeningRoomCaptureScene2CameraCreation .text.ndsOpeningRoomCaptureScene2CameraCreation.*
            .text.ndsOpeningRoomCaptureScene2CameraEjectBefore .text.ndsOpeningRoomCaptureScene2CameraEjectBefore.*
            .text.ndsOpeningRoomCaptureSpotlightCountsBefore .text.ndsOpeningRoomCaptureSpotlightCountsBefore.*
            .text.ndsOpeningRoomCaptureSpotlightCreation .text.ndsOpeningRoomCaptureSpotlightCreation.*
            .text.ndsOpeningRoomCaptureSunlightCountsBefore .text.ndsOpeningRoomCaptureSunlightCountsBefore.*
            .text.ndsOpeningRoomCaptureSunlightCreation .text.ndsOpeningRoomCaptureSunlightCreation.*
            .text.ndsOpeningRoomCaptureWallpaperCameraCountsBefore .text.ndsOpeningRoomCaptureWallpaperCameraCountsBefore.*
            .text.ndsOpeningRoomCaptureWallpaperCameraCreation .text.ndsOpeningRoomCaptureWallpaperCameraCreation.*
            .text.ndsOpeningRoomDObjDrawableForCallback .text.ndsOpeningRoomDObjDrawableForCallback.*
            .text.ndsOpeningRoomFindDObjCandidateRecurse .text.ndsOpeningRoomFindDObjCandidateRecurse.*
            .text.ndsOpeningRoomGetDObjDLForCallback .text.ndsOpeningRoomGetDObjDLForCallback.*
            .text.ndsOpeningRoomMakeDObjMeta .text.ndsOpeningRoomMakeDObjMeta.*
            .text.ndsOpeningRoomMakeTextureMObjMask .text.ndsOpeningRoomMakeTextureMObjMask.*
            .text.ndsOpeningRoomProbeSymbols .text.ndsOpeningRoomProbeSymbols.*
            .text.ndsOpeningRoomReadPointerArrayEntry .text.ndsOpeningRoomReadPointerArrayEntry.*
            .text.ndsOpeningRoomRecordBossShadowEject .text.ndsOpeningRoomRecordBossShadowEject.*
            .text.ndsOpeningRoomRecordDObjDrawIn .text.ndsOpeningRoomRecordDObjDrawIn.*
            .text.ndsOpeningRoomRecordDrawCamera .text.ndsOpeningRoomRecordDrawCamera.*
            .text.ndsOpeningRoomRecordLogoEject .text.ndsOpeningRoomRecordLogoEject.*
            .text.ndsOpeningRoomRecordOverlayEject .text.ndsOpeningRoomRecordOverlayEject.*
            .text.ndsOpeningRoomRecordScene2CameraEject .text.ndsOpeningRoomRecordScene2CameraEject.*
            .text.ndsOpeningRoomRecordSunlightEject .text.ndsOpeningRoomRecordSunlightEject.*
            .text.ndsOpeningRoomRecordTextureMaterialDObj .text.ndsOpeningRoomRecordTextureMaterialDObj.*
            .text.ndsOpeningRoomRecordTextureMaterialRecurse .text.ndsOpeningRoomRecordTextureMaterialRecurse.*
            .text.ndsRelocLoadExternTreeAssetID .text.ndsRelocLoadExternTreeAssetID.*
            .text.ndsRelocRegisterSyntheticFile .text.ndsRelocRegisterSyntheticFile.*
            .text.ndsResetStartupDiagnostics .text.ndsResetStartupDiagnostics.*)
        :video_blackout.o (.text.ndsVideoSetSceneFade .text.ndsVideoSetSceneFade.*)
        /* } */
        /* 1P-only TUs (2026-09-28): Training CSS, bonus stages, Master Hand
         * (fighter, bullet, Final Destination wallpaper), Race to the Finish
         * ground and its two ground items. Every resident entry is selected by
         * a non-VS scene, a 1P game rule/type, fighter kind Boss, item kind
         * Target/TaruBomb or ground kind Bonus1/2/3/Last; none is reachable in
         * VS (VS CSS/SSS cannot select them). Each pair is in the allowlist.
         * The VS loan grows with this range. See the 2026-09-28 1P overlay
         * receipt under artifacts/performance/. */
        :battleship_mntraining.o (.text .text.* .rodata .rodata.*)
        /* Read-only descriptor/lookup tables of 1P-only code, declared without
         * const by BattleShip (readers audited in the 2026-09-28 receipt; none
         * writes). Taskman/video setups, ll* offsets and tables whose address
         * is stored in resident interface state stay resident. */
        :battleship_mntraining.o (.data.dMNPlayers1PTrainingFileIDs)
        :battleship_sc1pstageclear.o (.data.dSC1PStageClearBonusData)
        :battleship_mncongra.o (.data.dMNCongraPictures)
        :battleship_scstaffroll.o (.data.dSCStaffrollTextBoxSpriteInfo
            .data.dSCStaffrollNameAndJobSpriteInfo .data.dSCStaffrollTextBoxDisplayList)
        /* Read-only source lookup tables declared without const by BattleShip.
         * Their scene code copies/reads them; persistent selections stay in BSS.
         * Keep StaffRoleCharacters resident: TryHideUnlocks mutates that array. */
        :battleship_mncharacters.o (
            .data.dMNCharactersCommonMotionDescs .data.dMNCharactersAttack1MotionDescs
            .data.dMNCharactersKirbyJumpAerialMotionDescs .data.dMNCharactersKirbyFallMotionDesc
            .data.dMNCharactersPurinJumpAerialMotionDescs .data.dMNCharactersPurinFallMotionDesc
            .data.dMNCharactersSpecialMotionMario .data.dMNCharactersSpecialMotionFox
            .data.dMNCharactersSpecialMotionDonkey .data.dMNCharactersSpecialMotionSamus
            .data.dMNCharactersSpecialMotionLuigi .data.dMNCharactersSpecialMotionLink
            .data.dMNCharactersSpecialMotionYoshi .data.dMNCharactersSpecialMotionCaptain
            .data.dMNCharactersSpecialMotionKirby .data.dMNCharactersSpecialMotionPikachu
            .data.dMNCharactersSpecialMotionPurin .data.dMNCharactersSpecialMotionNess)
        :battleship_scstaffroll.o (.data.dSCStaffrollNameCharacters
            .data.dSCStaffrollNameTextInfo .data.dSCStaffrollStaffRoleTextInfo
            .data.dSCStaffrollJobDescriptions .data.dSCStaffrollJobCharacters
            .data.dSCStaffrollJobTextInfo .data.dSCStaffrollCompanyCharacters
            .data.dSCStaffrollCompanyTextInfo .data.dSCStaffrollCompanyIDs)
        /* THE VS CHARACTER SELECT'S BLOCK (2026-10-11). Everything that select
         * runs or reads from this overlay sits last: the native menu shell and
         * UI kit, the source select and the Selected clips (scripts/
         * check_frontend_overlay.py --select-block checks that nothing here names
         * an overlay symbol before __nds_frontend_select_start). The select lends
         * [__nds_frontend_start, __nds_frontend_select_start) to its previews
         * (ndsFrontendOverlayBorrowForSelect); the next scene dispatch reloads the
         * overlay. */
        . = ALIGN(32);
    } AT>ovlmem :ovl_frontend = 0xff

    .ovl.frontend.results . : {
        /* THE VS RESULTS BLOCK (2026-10-11), between the middle and the
         * select's block: the select lends it with everything before it, and
         * Results lends both sides of it -- [__nds_frontend_start,
         * __nds_frontend_results_start) and the select's block,
         * [__nds_frontend_select_start, __nds_frontend_select_end) -- as its
         * scene-asset loan (ndsFrontendOverlayBeginScene);
         * check_frontend_overlay.py rejects a reference from this block into
         * either. */
        __nds_frontend_results_start = .;
        :battleship_mnvsresults.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnvsresults_spot.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        /* The Results OBJ tenant but its resident entry points (P8 R6):
         * Results' own scene code and the sprite backend's VSResults branch
         * call it. */
        :nds_results_oam.o (.text .text.* .rodata .rodata.*)
        /* menu_only.py results { */
        :battleship_efmanager.o (.text.efManagerConfettiMakeEffect .text.efManagerConfettiMakeEffect.*)
        :battleship_lbtransition.o (.text.lbTransitionMakeCamera .text.lbTransitionMakeCamera.*
            .text.lbTransitionMakeTransition .text.lbTransitionMakeTransition.*
            .text.lbTransitionSetupTransition .text.lbTransitionSetupTransition.*
            .text.ndsBaseLBTransitionSetupTransition .text.ndsBaseLBTransitionSetupTransition.*)
        :battleship_sys_controller.o (.text.ndsControllerEdgeTelemetryReset .text.ndsControllerEdgeTelemetryReset.*)
        :controller_backend.o (.text.ndsControllerLiveButtons .text.ndsControllerLiveButtons.*)
        :nds_p7_records.o (.text.ndsP7RecordsAddMatch .text.ndsP7RecordsAddMatch.*)
        /* } */
        . = ALIGN(32);
    } AT>ovlmem :ovl_frontend = 0xff

    .ovl.frontend.select . : {
        __nds_frontend_select_start = .;
        :nds_card_read.o (.text .text.* .rodata .rodata.*)
        :nds_fighter_preview.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :nds_ui_kit.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :nds_menu_shell.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        /* P7 U9: the VS Record screen's numbers (nds_menu_shell.o is the
         * only caller). */
        :nds_p7_vsrecord.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        :battleship_mnplayersvs.o (.text .text.* .gnu.linkonce.t.* .glue_7t .glue_7 .vfp11_veneer .v4_bx
            .rodata .rodata1 .rodata.* .gnu.linkonce.r.*)
        /* The select screens' Selected clips (battleship_scsubsysdata_ft.c,
         * 2026-10-11): only their preview loader reads them, and the resident
         * lookups touch them only while this tail is resident
         * (ndsFrontendOverlayTailResident). The VS loan grows by their size. */
        :battleship_scsubsysdata_ft.o (.data.dFT*AnimSelected*)
        /* The native sound test (nds_menu_shell.o) names these. */
        :battleship_mnsoundtest.o (.data.dMNSoundTestMusicIDs
            .data.dMNSoundTestSoundIDs .data.dMNSoundTestVoiceIDs)
        /* menu_only.py select { */
        :battleship_ftmanager.o (
            .text.ndsFTManagerRestoreKirbyPreviewMainMotion .text.ndsFTManagerRestoreKirbyPreviewMainMotion.*)
        :battleship_lbbackup.o (.text.lbBackupClear1PHighScore .text.lbBackupClear1PHighScore.*
            .text.lbBackupClearAllData .text.lbBackupClearAllData.*
            .text.lbBackupClearBonusStageTime .text.lbBackupClearBonusStageTime.*
            .text.lbBackupClearNewcomers .text.lbBackupClearNewcomers.*
            .text.lbBackupClearPrize .text.lbBackupClearPrize.*
            .text.lbBackupClearVSRecord .text.lbBackupClearVSRecord.*
            .text.lbBackupCorrectErrors .text.lbBackupCorrectErrors.*)
        :nds_audio_bgm.o (.text.ndsAudioBgmSetVolumeFade .text.ndsAudioBgmSetVolumeFade.*
            .text.syAudioSetBGMVolumeFade .text.syAudioSetBGMVolumeFade.*)
        :nds_audio_fgm.o (.text.ndsAudioFgmLendTail .text.ndsAudioFgmLendTail.*
            .text.ndsAudioFgmPlayWhenRoom .text.ndsAudioFgmPlayWhenRoom.*
            .text.ndsAudioFgmPrefetch .text.ndsAudioFgmPrefetch.* .text.ndsAudioFgmSettle .text.ndsAudioFgmSettle.*)
        :nds_match_config.o (.text.ndsMatchConfigItemTogglesFromRows .text.ndsMatchConfigItemTogglesFromRows.*)
        :nds_net_link.o (.text.ndsNetLinkStart .text.ndsNetLinkStart.*)
        :nds_net_lobby.o (.text.ndsNetGuestSendStartAck .text.ndsNetGuestSendStartAck.*
            .text.ndsNetHostOpen .text.ndsNetHostOpen.* .text.ndsNetHostSendLobby .text.ndsNetHostSendLobby.*
            .text.ndsNetJoinPoll .text.ndsNetJoinPoll.* .text.ndsNetJoinRequest .text.ndsNetJoinRequest.*
            .text.ndsNetJoinRooms .text.ndsNetJoinRooms.* .text.ndsNetJoinScanOpen .text.ndsNetJoinScanOpen.*
            .text.ndsNetJoinSend .text.ndsNetJoinSend.* .text.ndsNetLobbyGuestSnapshot .text.ndsNetLobbyGuestSnapshot.*
            .text.ndsNetLobbyHostPublish .text.ndsNetLobbyHostPublish.*
            .text.ndsNetLobbyHostSetPhase .text.ndsNetLobbyHostSetPhase.*
            .text.ndsNetLobbyHostStartMatch .text.ndsNetLobbyHostStartMatch.*
            .text.ndsNetLobbyHostTakeProposal .text.ndsNetLobbyHostTakeProposal.*
            .text.ndsNetLobbyMatchOver .text.ndsNetLobbyMatchOver.*
            .text.ndsNetLobbyP7FighterOpen .text.ndsNetLobbyP7FighterOpen.*
            .text.ndsNetLobbyP7StageOpen .text.ndsNetLobbyP7StageOpen.* .text.ndsNetLobbyPump .text.ndsNetLobbyPump.*
            .text.ndsNetLobbyReadyMask .text.ndsNetLobbyReadyMask.* .text.ndsNetLobbyReceive .text.ndsNetLobbyReceive.*
            .text.ndsNetLobbyRulesText .text.ndsNetLobbyRulesText.* .text.ndsNetRadioUp .text.ndsNetRadioUp.*)
        :nds_net_session.o (.text.ndsNetLockstepConfigure .text.ndsNetLockstepConfigure.*)
        :nds_net_ui.o (.text.ndsNetUiLobbyStatus .text.ndsNetUiLobbyStatus.*)
        :nds_p7_progress.o (.text.ndsP7ClearAll .text.ndsP7ClearAll.*
            .text.ndsP7ClearFighters .text.ndsP7ClearFighters.* .text.ndsP7ClearStages .text.ndsP7ClearStages.*
            .text.ndsP7UnlockAll .text.ndsP7UnlockAll.*)
        :nds_p7_records.o (.text.ndsP7OnePRecordsClear .text.ndsP7OnePRecordsClear.*
            .text.ndsP7OnePRecordsVisit .text.ndsP7OnePRecordsVisit.* .text.ndsP7RecordsClear .text.ndsP7RecordsClear.*
            .text.ndsP7RecordsReadRange .text.ndsP7RecordsReadRange.*)
        :nds_platform.o (.text.ndsPlatformSetTitleFireFrame .text.ndsPlatformSetTitleFireFrame.*)
        /* } */
        . = ALIGN(32);
        __nds_frontend_select_end = .;
    } AT>ovlmem :ovl_frontend = 0xff

    /* Each LBFileNode workspace is installed with count zero by its own
     * scene's lbRelocInitSetup. None is menu preference or campaign state.
     * Calico clears this BSS whenever frontend code is reloaded after VS. */
    .ovl.frontend.bss . (NOLOAD) : {
        /* The source's thread stacks (sys/main.c, 18,688 B, P8 R5): the port
         * runs threads 1-6 on coroutine stacks of its own (libultra_os.c
         * osStartThread takes `sp` for GObj threads only) and thread 0 is the
         * DS boot stack. Boot writes one canary word into each and nothing
         * reads them again (syMainVerifyStackProbes is not linked), so they
         * leave the resident image: the overlay grows by what the image
         * loses (menus unchanged) and every battle's loan takes them. */
        :battleship_sys_main.o (.bss.gSYMainThread0Stack .bss.sSYMainThread1Stack
            .bss.sSYMainThread3Stack .bss.sSYMainThread4Stack
            .bss.sSYMainThread5Stack .bss.sSYMainThread6Stack)
        :battleship_mvopeningroom.o (.bss.sMVOpeningRoomForceStatusBuffer)
        :battleship_mvopeningroom.o (.bss.sMVOpeningRoomStatusBuffer)
        :battleship_mvopeningportraits.o (.bss.sMVOpeningPortraitsForceStatusBuffer)
        :battleship_mvopeningportraits.o (.bss.sMVOpeningPortraitsStatusBuffer)
        :battleship_mvopeningmario.o (.bss.sMVOpeningMarioForceStatusBuffer)
        :battleship_mvopeningmario.o (.bss.sMVOpeningMarioStatusBuffer)
        :battleship_mvopeningdonkey.o (.bss.sMVOpeningDonkeyForceStatusBuffer)
        :battleship_mvopeningdonkey.o (.bss.sMVOpeningDonkeyStatusBuffer)
        :battleship_mvopeninglink.o (.bss.sMVOpeningLinkForceStatusBuffer)
        :battleship_mvopeninglink.o (.bss.sMVOpeningLinkStatusBuffer)
        :battleship_mvopeningsamus.o (.bss.sMVOpeningSamusForceStatusBuffer)
        :battleship_mvopeningsamus.o (.bss.sMVOpeningSamusStatusBuffer)
        :battleship_mvopeningyoshi.o (.bss.sMVOpeningYoshiForceStatusBuffer)
        :battleship_mvopeningyoshi.o (.bss.sMVOpeningYoshiStatusBuffer)
        :battleship_mvopeningkirby.o (.bss.sMVOpeningKirbyForceStatusBuffer)
        :battleship_mvopeningkirby.o (.bss.sMVOpeningKirbyStatusBuffer)
        :battleship_mvopeningfox.o (.bss.sMVOpeningFoxForceStatusBuffer)
        :battleship_mvopeningfox.o (.bss.sMVOpeningFoxStatusBuffer)
        :battleship_mvopeningpikachu.o (.bss.sMVOpeningPikachuForceStatusBuffer)
        :battleship_mvopeningpikachu.o (.bss.sMVOpeningPikachuStatusBuffer)
        /* The fighter movies' battle states (P8 R6, 2026-10-25): each movie's
         * start assigns its copy from dSCManagerDefaultBattleState before it
         * points gSCManagerBattleState at it, and every battle scene points
         * that at its own state first, so a lent overlay leaves none read. */
        :battleship_mvopeningmario.o (.bss.sMVOpeningMarioBattleState)
        :battleship_mvopeningdonkey.o (.bss.sMVOpeningDonkeyBattleState)
        :battleship_mvopeninglink.o (.bss.sMVOpeningLinkBattleState)
        :battleship_mvopeningsamus.o (.bss.sMVOpeningSamusBattleState)
        :battleship_mvopeningyoshi.o (.bss.sMVOpeningYoshiBattleState)
        :battleship_mvopeningkirby.o (.bss.sMVOpeningKirbyBattleState)
        :battleship_mvopeningfox.o (.bss.sMVOpeningFoxBattleState)
        :battleship_mvopeningpikachu.o (.bss.sMVOpeningPikachuBattleState)
        :battleship_mntitlefiles.o (.bss.sMNTitleStatusBuffer)
        :battleship_mnvsmode.o (.bss.sMNVSModeStatusBuffer)
        :battleship_mnplayersvs.o (.bss.sMNPlayersVSStatusBuffer)
        :battleship_mnplayersvs.o (.bss.sMNPlayersVSForceStatusBuffer)
        /* The previews' state, of one visit. */
        :battleship_mnplayersvs.o (.bss.sNdsPlayersVSPreview*)
        :battleship_mnmaps.o (.bss.sMNMapsForceStatusBuffer)
        :battleship_mnmaps.o (.bss.sMNMapsStatusBuffer)
        /* The select's entry sets it up. */
        :nds_stage_preview.o (.bss.sView)
        :nds_fighter_preview.o (.bss.sPreviews)
        :nds_menu_shell.o (.bss.sCssCard)
        /* What the kit's Enter reads from the card, and what it copies through. */
        :nds_ui_kit.o (.bss.sNdsUiKitGlyphs .bss.sNdsUiKitStaging
            .bss.sNdsUiKitTitleAnimLine)
        :battleship_mnscreenadjust.o (.bss.sMNScreenAdjustStatusBuffer)
        :battleship_mnscreenadjust.o (.bss.sMNScreenAdjustForceStatusBuffer)
        :battleship_sc1pstageclear.o (.bss.sSC1PStageClearForceStatusBuffer)
        :battleship_sc1pstageclear.o (.bss.sSC1PStageClearStatusBuffer)
        :battleship_sc1pintro.o (.bss.sSC1PIntroStatusBuffer)
        :battleship_sc1pintro.o (.bss.sSC1PIntroForceStatusBuffer)
        :battleship_sc1pchallenger.o (.bss.sSC1PChallengerStatusBuffer)
        :battleship_sc1pchallenger.o (.bss.sSC1PChallengerForceStatusBuffer)
        :battleship_mnmessage.o (.bss.sMNMessageStatusBuffer)
        :battleship_mncharacters.o (.bss.sMNCharactersForceStatusBuffer)
        :battleship_mncharacters.o (.bss.sMNCharactersStatusBuffer)
        :battleship_mn1pmode.o (.bss.sMN1PModeStatusBuffer)
        :battleship_mn1pcontinue.o (.bss.sMN1PContinueForceStatusBuffer)
        :battleship_mn1pcontinue.o (.bss.sMN1PContinueStatusBuffer)
        :battleship_mnplayers1pgame.o (.bss.sMNPlayers1PGameStatusBuffer)
        :battleship_mnplayers1pgame.o (.bss.sMNPlayers1PGameForceStatusBuffer)
        :battleship_mnplayers1pbonus.o (.bss.sMNPlayers1PBonusStatusBuffer)
        :battleship_mnplayers1pbonus.o (.bss.sMNPlayers1PBonusForceStatusBuffer)
        :battleship_mncongra.o (.bss.sMNCongraStatusBuffer)
        :battleship_mvending.o (.bss.sMVEndingForceStatusBuffer)
        :battleship_mvending.o (.bss.sMVEndingStatusBuffer)
        :battleship_scstaffroll.o (.bss.sSCStaffrollStatusBuffer)
        :battleship_scautodemofiles.o (.bss.sSCAutoDemoForceStatusBuffer)
        :battleship_scautodemofiles.o (.bss.sSCAutoDemoStatusBuffer)
        :battleship_scexplainfiles.o (.bss.sSCExplainForceStatusBuffer)
        :battleship_scexplainfiles.o (.bss.sSCExplainStatusBuffer)
        :battleship_mnvsresults.o (.bss.sMNVSResultsForceStatusBuffer)
        :battleship_mnvsresults.o (.bss.sMNVSResultsStatusBuffer)
        /* The Results OBJ tenant's tables (P8 R6), which its Enter rebuilds. */
        :nds_results_oam.o (.bss.sNdsResultsCells .bss.sNdsResultsPalettes
            .bss.sNdsResultsPlanMemo .bss.sNdsResultsIndexedScratch)
        /* The 2D presenter's tables: its Enter starts them empty. */
        :nds_source2d.o (.bss.sNdsS2DPlanMemo .bss.sNdsS2DCells .bss.sNdsS2DBanks
            .bss.sNdsS2DCI8 .bss.sNdsS2DHighColors .bss.sNdsS2DScratch)
        :battleship_mntraining.o (.bss.sMNPlayers1PTrainingStatusBuffer)
        :battleship_mntraining.o (.bss.sMNPlayers1PTrainingForceStatusBuffer)
        . = ALIGN(32);
        __nds_frontend_end = .;
    } AT>ovlmem :ovl_frontend
}
INSERT AFTER .main.bss;

SECTIONS {
    .ovltable 0 : {
        /* No constructors or destructors. Persistent menu state stays resident. */
        LONG(0)
        LONG(0)
        LONG(0)
    } AT>ovlmem :ovltable
}
