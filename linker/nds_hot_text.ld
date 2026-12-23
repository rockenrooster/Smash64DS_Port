/* Repo copy of Calico 1.2.0-1 ds9.ld (source SHA-256
 * 3DC451DCA9FE7E2B005CD8CBADAD9FAD2A39DC2B83E901D7DBBC3CD92EE36F87).
 * Policy changes are the measured update/draw hot outputs and making the
 * Calico main-RAM load range begin at the leading update section. */
/*--------------------------------------------------------------------------------
	** Linker script for DS/DSi homebrew, ARM9 side **
--------------------------------------------------------------------------------*/
OUTPUT_ARCH(arm)
ENTRY(__ds9_bootstub)

/* MEMORY is owned by nds_memory.ld, passed first by the Makefile. */

PHDRS {
	/* ELF program headers for the ARM9 binary */
	stub    PT_LOAD FLAGS(7);
	crt0    PT_LOAD FLAGS(7);
	dldi    PT_LOAD FLAGS(7);
	vectors PT_LOAD FLAGS(7);
	itcm    PT_LOAD FLAGS(7);
	dtcm    PT_LOAD FLAGS(7);
	main    PT_LOAD FLAGS(7);
	tls     PT_LOAD FLAGS(7);
	bss     PT_LOAD FLAGS(7);
	ldlist  PT_LOAD FLAGS(7);

	/* ELF program headers for the ARM9i binary */
	twl     PT_LOAD FLAGS(0x100007);
	twlld   PT_LOAD FLAGS(0x100007);
}

/* Default initial stack locations and BIOS variables */
PROVIDE_HIDDEN( __sp_usr     = ORIGIN(dtcm) + LENGTH(dtcm) );
PROVIDE_HIDDEN( __sp_irq     = __sp_usr + 0x100            );
PROVIDE_HIDDEN( __sp_svc     = __sp_irq + 0x40             );
PROVIDE_HIDDEN( __irq_flags  = __sp_svc + 0x38             );
PROVIDE_HIDDEN( __irq_vector = __sp_svc + 0x3c             );

/* Overridable locations for ARM exception vectors (pointing to ARM9 BIOS by default) */
PROVIDE_HIDDEN( __arm_excpt_rst  = 0xffff0000 );
PROVIDE_HIDDEN( __arm_excpt_und  = 0xffff0004 );
PROVIDE_HIDDEN( __arm_excpt_svc  = 0xffff0008 );
PROVIDE_HIDDEN( __arm_excpt_pabt = 0xffff000c );
PROVIDE_HIDDEN( __arm_excpt_dabt = 0xffff0010 );
PROVIDE_HIDDEN( __arm_excpt_irq  = 0xffff0018 );
PROVIDE_HIDDEN( __arm_excpt_fiq  = 0xffff001c );

/* Not used */
PROVIDE_HIDDEN( __end__ = 0 );

SECTIONS {

	/* Secure area (2K) */
	.secure : {
		. += 2K - 4;
		LONG(0)
	} >stub AT>lma9 :stub = 0

	/* Small bootstub that copies crt0 into the scratch boot memory */
	.bootstub : {
		KEEP( *(.bootstub .bootstub.*) )
		. = ALIGN(4);
	} >stub AT>lma9 :stub = 0

	/* Initialization code section (crt0) */
	.crt0 : {
		*(.crt0 .crt0.*)
		*.crt0.* (.text .stub .text.* .gnu.linkonce.t.*)
		*.crt0.* (.glue_7t .glue_7 .vfp11_veneer .v4_bx)
		*.crt0.* (.rodata .rodata.* .gnu.linkonce.r.*)
		*.crt0.* (.rodata1)
		. = ALIGN(32);
	} >main AT>lma9 :crt0 = 0xff

	/* Load information for crt0 */
	PROVIDE_HIDDEN( __crt0_lma   = LOADADDR(.crt0)             );
	PROVIDE_HIDDEN( __crt0_start = ADDR(.crt0)                 );
	PROVIDE_HIDDEN( __crt0_end   = ADDR(.crt0) + SIZEOF(.crt0) );

	/* Ensure crt0 does not overlap initial bootstrap */
	ASSERT( __crt0_end <= LOADADDR(.bootstub) || __crt0_start >= LOADADDR(.bootstub) + SIZEOF(.bootstub),
		"Error: crt0 section overlaps initial bootstrap" )

	/* DLDI area (copied to ARM7) */
	.dldi : {
		KEEP( *(.dldi) )
	} >dldi AT>lma9 :dldi = 0x00

	PROVIDE_HIDDEN( __dldi_lma = SIZEOF(.dldi) ? LOADADDR(.dldi) : 0 );

	/* ARM exception vectors (start of ITCM) */
	.vectors : {
		KEEP( *(.vectors) )
	} >vectors AT>lma9 :vectors = 0xff

	/* ITCM section */
	.itcm : {
		*(.itcm .itcm.*)
		/* decomp sys/vector.c's add, admitted by the 2026-09-27 census. */
		*(.text.syVectorAdd3D)
		/* P2-2p8 2026-09-27: the census section D pack for the calico bytes freed
		 * below -- main-RAM functions at 2,400+ non-mem stall cycles a byte. */
		*(.text.mpCollisionCheckExistLineID)
		/* ndsFtrLookAtOutputs (64 B, ~5.0K cycles/byte of rent) left 2026-09-29 for
		 * the integer lbCommonSin/Cos A/B arm. */
		*(.text.ndsCamMulQ)
		*(.text.syVectorDiff3D)
		*(.text.ndsFighterGetNativeOwnerSlot)
		*(.text.ndsGcGetGObjLifetimeSerial)
		*(.text.ndsCamDivQ)
		/* Second pack, same census, for the bytes ndsRendererCommitNativeStageSegment
		 * and __aeabi_l2f vacated: ranked by non-mem stall less the ITCM tier's own
		 * 0.31 cycles an instruction, per byte. ftCommonDeadCheckInterruptCommon
		 * left 2026-10-06: it was an 8 B forwarder to the source body and is
		 * now the 480 B integer-compare port (eight calls a frame). */
		*(.text.ftMainProcUpdateInterrupt)
		*(.text.mpCommonUpdateFighterSlopeContour)
		*(.text.__sinf)
		*(.text.mpProcessCheckTestFloorCollisionNew)
		*(.text.ftMainProcPhysicsMapDefault)
		*(.text.ftMainProcParams)
		*(.text.mpProcessCheckTestRWallCollision)
		*(.text.mpProcessCheckTestFloorCollision)
		*(.text.ndsCameraDefaultFuncCameraWitness)
		*(.text.__cosf)
		*(.text.mpProcessRunFloorEdgeAdjust)
		*(.text.ftCommonGuardOnCheckInterruptCommon)
		*(.text.ndsPlatformBeginFrame)
		*(.text.ndsRendererNativeKirbyTrioSetHeadKey)
		*(.text.ftMainProcSearchHitAll)
		*(.text.ndsFighterMarioFoxLivePreviewUpdateEnabled)
		*(.text.ndsMPProcessUpdateMainOnHotStack)
		*(.text.ftAnimEndSetWait)
		*(.text.func_8001663C)
		*(.text.mpProcessCheckTestLWallCollisionAdjNew)
		*(.text.mpProcessCheckTestCeilCollisionAdjNew)
		*(.text.portCoroutineIsFinished)
		*(.text.ftCommonAppealCheckInterruptCommon)
		*(.text.mpProcessCheckTestLWallCollision)
		*(.text.ftMainProcSearchCatch)
		*(.text.mpProcessCheckTestRWallCollisionAdjNew)
		*(.text.ndsFtPoseBodyChangedThisTick)
		/* ndsBaseMPProcessRunFloorEdgeAdjust: out 2026-09-29 (48 B, ~76 ticks a
		 * frame) for the stage GX run memo (nds_stage_gx.exec.inc). */
		*(.text.gcSetCameraMatrixMode)
		*(.text.ftParamsUpdateFighterPartsTransformAll)
		*(.text.ftMainUpdateMotionEventsAll)
		*(.text.gcDrawAll)
		*(.text.ftCommonAttackLw3CheckInterruptCommon)
		*(.text.gmCameraRunFuncCamera)
		*(.text.ndsCameraCurrentLookAt)
		/* 2026-09-29: ndsFighterDisplayContractSetLight left ITCM (88 B, ~140 ticks a
		 * frame) for the map-collision wall sweep's group reject. */
		*(.text.lbCommonTan)
		/* 2026-09-29: ndsRendererProfileSetOwner left ITCM too (116 B; the lab
		 * sweep build already ran without it) for the same wall sweep. */
		*(.text.ndsBaseMPProcessRunFloorCollisionAdjNewNULL)
		*(.text.ndsRendererAdapterBeginParticleViewPass)
		/* ndsFighterDisplayContractProjectTarget (368 B) left 2026-09-29 for the
		 * integer lbCommonSin/Cos core: the whole-match gate census puts it near the
		 * bottom of ITCM rent (~5.2K cycles/byte), and lab builds already evicted it. */
		/* Third pack (2026-09-27 dmiss6 census): these seven for ftComputerProcDefault,
		 * ndsBaseMPProcessCheckTestFloorCollision, osContStartReadData and fabsf. */
		*(.text.ftDisplayMainProcDisplay)
		*(.text.ndsMPFindLineYakumonoID)
		*(.text.DynamicArrayGet)
		/* Fourth pack (2026-10-04 late-window census, sz-lateprof03 section D) for
		 * the 2,016 B ndsStageMPAdjustFloorLoopWallSweep vacated (its fast path,
		 * first here, now answers most wall sweeps). Ranked by non-mem stall a
		 * byte; .text.hot members stay where they are. Not by name here:
		 * ndsRendererAdapterNdlDispatchEffect and ndsFtrLeanRunOnHotStack, 112 B
		 * and 10 B in the tick-HUD gate ROM but 1,300 B and 2,232 B in the
		 * shipping ROM, which inlines their bodies (the shipping link overflowed
		 * ITCM by 1,680 B with them). */
		*(.text.ndsMPNearLine)
		*(.text.ndsAObjEvent32CollectActiveMObjs)
		*(.text.ndsRendererAdapterFoldDisplayProcOtherModeL)
		*(.text.gcRunFuncCamera)
		*(.text.func_80017CC8)
		*(.text.ndsHurtboxRejectPoints)
		*(.text.ndsRendererProfileSetOwner)
		/* Fifth pack (2026-10-04): the 3,576 B ndsStageGxDraw left (every stage
		 * program is head-ordered and takes the one-pass commit) go to the
		 * fighter joint walk (src/port/nds_hurtbox_reject.c); since
		 * 2026-12-21 to the kernel that places a victim's boxes at once
		 * (nds_hurtbox_arm.s) and leaves that walk a few joints a tick. */
		/* Sixth pack (2026-10-05 gate census gp5-collision, section D), sized for
		 * the shipping ROM's 384 free bytes: entries the same size in the
		 * shipping and gate ELFs, by non-mem stall a byte. Not here:
		 * ndsMObjStepScaled and gcParseMObjMatAnimJoint (inlined into larger
		 * bodies in the shipping ROM) and ndsRendererAdapterNdlDispatchEffect. */
		*(.text.battleship_ftMainProcPhysicsMapDefault)
		*(.text.battleship_ftMainProcSearchHitAll)
		*(.text.ndsRendererHardwareSetNoOracle)
		*(.text.gcPrepCameraMatrix)
		*(.text.ndsFighterMarioFoxNaturalMotionUpdateEnabled)
		*(.text.ftMainProcPhysicsMapCapture)
		*(.text.ftCommonAttackHi4CheckInterruptCommon)
		/* Seventh pack (2026-10-06 Castle / Saffron / Sector Z over-gate
		 * censuses, section D), for the ITCM the A/B-word deletions freed
		 * (shipping 1,400 B, lab 1,256 B): main-RAM functions at 3,700+
		 * non-mem stall cycles a byte in all three, same size in the
		 * shipping and lab ELFs. Not here: ndsRendererAdapterNdlDispatchEffect
		 * (1,300 B inlined in the shipping ROM) and libgcc's __aeabi_lmul /
		 * __clzdi2 (archive members, not named sections). */
		/* Ninth pack (2026-10-07 Saffron / Sector Z over-gate censuses,
		 * section D), sized for the gate ROM's 464 free bytes: the AI's Q12
		 * coordinate edge, the shared float -> fixed edge and the contract's
		 * project-target leaf, 1,300-3,700 non-mem stall cycles a byte, the
		 * same size in the shipping and gate ELFs. */
		*(.text.ndsF32ToFixed)
		/* Tenth pack (P8 P8, 2026-10-23), the shipping ROM's 304 B the frame
		 * summary's recorders left (P8 P1): libgcc's unsigned divide (an
		 * archive member, 284 B with __aeabi_uidivmod; 2.1M non-mem stall
		 * cycles in each 800-frame heavy census, every stage) and the default
		 * camera's 12 B forwarder. */
		*libgcc.a:_udivsi3.o(.text)
		/* Eleventh pack (2026-12-21): the bytes the material players left when
		 * ftParamUpdateAnimKeys stopped calling them for idle materials. Ranked by
		 * the instruction-cache refill the stall attributor charges each function
		 * (four matchups, 200 frames each), a byte. Nothing was moved out for
		 * them: 31 residents that looked cheap by the same measure cost ~24K ticks
		 * a frame once in main RAM (each runs once a fighter tick and misses every
		 * time), and the stage commit that took their 5 KB returned less. */
		/* Twelfth pack (2026-12-21), for one tick a frame: call trees of four CPUs
		 * and a one-on-one, a function's worth its instruction-cache refill in main
		 * RAM, or, for a resident, its calls times the lines each touches. Left:
		 * the line-sweep wrappers, line queries and the map step's floor tests that
		 * the box test (reloc_backend_mp_near.c) leaves nearly uncalled, the
		 * sloped-floor height, the CPU's evade distance, the stage traversal's
		 * opening and ftParamUpdateAnimKeys (3.9 KB, under 1.3 ticks a byte). In:
		 * the box test's inner half and small draw leaves called 4 to 200 times a
		 * frame from far apart (4 to 29 ticks a byte). */
		*(.text.ndsF32Truncs)
		*(.text.ndsMPNearGroup)
		*(.text.ndsStageGxFlush*)
		*(.text.ndsStageGCDrawAllLoopIsEffectDisplay)
		*(.text.ndsParticleQuadFrameFor)
		/* The joint walk of a world position (effects, a charged shot, a held
		 * item), the pose engine's new tracks and the box test's one segment. */
		*(.text.ndsHbLocalFromDObj)
		*(.text.ndsHbToFixed)
		*(.text.ndsMPNearSweep*)
		/* Thirteenth pack (2026-12-22), chosen by simulation
		 * (scripts/tools/fastmem_select.py): the code that eight recorded windows of
		 * twelve frames ran, four fighters on seven stages, replayed line by line
		 * through the instruction cache's own rules, with candidates and residents
		 * tried in and out. A frame made some 5,260 refills, now 4,650; chosen by
		 * five of the windows, the other three gained 11 % too. Measured: 19,300
		 * ticks a frame (3.3 %) in five locked replays, state and pictures equal.
		 * What left -- some 70: forwarders to common checks, float helpers and
		 * leaves the integer paths no longer call -- ran rarely or beside code that
		 * is in the cache anyway. In: only functions of one size in the shipping
		 * and the lab ROM. */
		*(.text.ndsPlatformVBlankInterrupt)
		*(.text.ndsPlatformPresentLeadThisFrame)
		*(.text.ndsPlatformVCountInterrupt)
		*(.text.ndsPlatformQueueShownAt)
		*(.text.ndsPlatformQueueLastSwap)
		*(.text.ndsPlatformHeldKeys)
		*(.text.ndsGxsInterrupt)
		*(.text.ndsGxsHasBuffer)
		*(.text.ndsGxsSending)
		*(.text.ndsGxsWords)
		*(.text.ndsGxsCall)
		*(.text.ndsGxsControl)
		*(.text.ndsGxsSetControl)
		*(.text.ndsGxsSetAlphaRef)
		*(.text.ndsGxsRecordedControl)
		*(.text.ndsFxEffectsEngage)
		*(.text.ndsSource2DIsActive)
		*(.text.ndsAudioBgmIsPlaying)
		*(.text.ndsFtrLeanSteadyClean)
		*(.text.ndsRendererParticleTransformCenter)
		*(.text.ndsRendererHardwareBindTextureName)
		*(.text.ndsRendererBeginParticleViewPass)
		*(.text.ndsStageGxKick)
		*(.text.ndsRendererHardwareSetTexelAlphaGraded)
		*(.text.ndsRendererHardwareNoOracleEnabled)
		*(.text.ndsControllerMapPad)
		*(.text.sySchedulerSetTicCount)
		*(.text.ndsVideoSetSourceFade)
		*(.text.ndsRendererAdapterCloseDisplayProcSpan)
		*(.text.ndsFtrHeadInputs)
		*(.text.ndsFtrCameraRefresh)
		*(.text.ndsRendererAdapterSetShuffleOffset)
		*(.text.ndsRendererAdapterDirectParts)
		*(.text.ndsMPNearSegment)
		*(.text.ndsProjectToFixed)
		*(.text.ndsProjectToClipQ40)
		*(.text.ndsFtrHeadOnScreen)
		*(.text.ndsRendererAdapterFrameCameraEntry)
		*(.text.ndsRendererAdapterGetFrameCameraMatrices.part.*)
		*(.text.ndsFtrLeanCameraReady)
		*(.text.ftParamUpdate1PGameAttackStats)
		*(.text.ftCommonDamageCommonProcUpdate)
		*(.text.mpCollisionGetSpeedLineID)
		*(.text.syRdpResetSettings)
		*(.text.ndsFighterDisplayContractSetLight)
		*(.text.ndsFtDisplayMainProcDisplayOnHotStack)
		*(.text.ndsMPNearStep)
		*(.text.ndsMPNear)
		*(.text.lbCommonDrawSprite)
		*(.text.func_80017DBC)
		*(.text.ndsAtanUnitQ30.part.*)
		*(.text.syUtilsRandSeed)
		*(.text.syUtilsRandFloat)
		*(.text.gcGetMaxNumGObj)
		*(.text.scVSBattleFuncLights)
		*(.text.ndsBaseFTCommonSquatWaitProcUpdate)
		*(.text.ndsFtPoseFind.part.*)
		*(.text.ndsBaseMPProcessResetMultiWallCount)
		*(.text.mpProcessUpdateMain)
		*(.text.ifScreenFlashProcUpdate)
		*(.text.ndsLBFadeDiscardFrame)
		*(.text.ifCommonPlayerStockSingleProcDisplay)
		*(.text.efDisplayCLDProcDisplay)
		*(.text.efDisplayXLUProcDisplay)
		*(.text.efDisplayZPerspCLDProcDisplay)
		*(.text.ndsParticleDrawLink)
		*(.text.lbParticleDrawTextures)
		*(.text.ndsFireGrindPool)
		*coroutine_arm.o(.text)
		*(.text.threadSwitchTo)
		*(.text.threadBlock)
		*(.text.threadUnblockAllByMask)
		*libgcc.a:_divsi3.o(.text)
		*libgcc.a:_muldi3.o(.text .text.*)
		/* 2026-12-23, by simulation (scripts/tools/fastmem_select.py code), after the profile. */
		*(.text.ndsPlatformQueueCount)
		*(.text.ndsPlatformSchedulePresentAtVBlank)
		*(.text.ndsPlatformVBlankCount)
		*(.text.ndsGxsIsDirect)
		*(.text.ndsHostBattleNaturalMotionPassed)
		*(.text.ndsRendererCommitSealedPalettes)
		*(.text.threadIrqWait)
		*(.text.ndsGxsSendTicks)
		*(.text.ndsPlatformTicksUntilVBlank)
		*(.text.ndsRendererSetParticleCamera)
		*(.text.ndsRendererHardwareFoxBlasterGlowName)
		*(.text.ndsRendererHardwareParticleAtlasName)
		*(.text.ndsRendererHardwareWhispyNativeName)
		*(.text.ndsRendererSetParticleNoDepth)
		*(.text.ndsRendererFinishWhispyNativePacket)
		*(.text.ndsGxsCopy)
		*(.text.ftCommonDamageCommonProcInterrupt)
		*(.text.ftCommonKneeBendGetInputTypeCommon)
		*(.text.ftCommonKneeBendCheckInterruptCommon)
		*(.text.ftCommonAttackS4CheckInterruptCommon)
		*(.text.ftCommonCatchCheckInterruptCommon)
		*(.text.ftCommonSpecialHiCheckInterruptCommon)
		*(.text.ftCommonAttackHi3CheckInterruptCommon)
		*(.text.ftCommonAttack1CheckInterruptCommon)
		*(.text.portCoroutineResume)
		*(.text.portCoroutineCurrent)
		*(.text.portCoroutineInCoroutine)
		*(.text.osContStartReadData)
		*(.text.syControllerReadDeviceData)
		*(.text.keysHeld)
		*(.text.sySchedulerGetTicCount)
		*(.text.ndsAudioFgmTickEnd)
		*(.text.ndsAudioFgmTickBegin)
		*(.text.ndsBattleUpdateOnHotStack)
		*(.text.gmCameraDefaultFuncCamera)
		*(.text.ndsIFCommonPlayerDamageProcDisplayGate)
		*(.text.ndsRendererEntryPartsBegin)
		*(.text.gcParseGObjScript)
		*(.text.gcDefaultFuncRun)
		*(.text.ndsFtPoseFind)
		*(.text.ndsFTComputerForgetTarget)
		*(.text.ndsFighterDisplayContractSetLightCount)
		*(.text.mpProcessResetMultiWallCount)
		*(.text.ndsBaseMPProcessSetCollProjectFloorID)
		*(.text.ndsMPFloorDistQ12)
		*(.text.ndsMPNearOtherFloor)
		*(.text.ndsVideoGetTransitionBlackout)
		*(.text.ndsPlatformTransitionHolding)
		*(.text.ndsVideoSetTransitionBlackout)
		*(.text.ndsF32FromSmallInt)
		*(.text.ftCommonDamageAirCommonProcMap)
		*(.text.mpCollisionGetEdgeUnderLLineID)
		*(.text.ndsHbVec)
		*(.text.ndsCollisionF32ToFixed)
		*(.text.ndsP4BeforePhysicsMapSlow)
		*(.text.ftCommonDamageCommonProcPhysics)
		*(.text.ftParamKirbyTryMakeMapStarEffect)
		*(.text.ndsAttackRangeTest)
		*(.text.ndsStageGxCommit)
		*(.text.syTaskmanResetGraphicsHeap)
		*.itcm.* (.text .stub .text.* .gnu.linkonce.t.*)
		/* P2-2p8 2026-09-27: calico's thread scheduler and word copy/fill run from
		 * main RAM. The census rents them under 800 cycles a byte, and
		 * threadUnblockAllByValue, armCopyMem32 and armFillMem32 never run on the
		 * ARM9 in a match; the 1,264 B go to hotter code. */
		EXCLUDE_FILE(*thread_hot.32.o *arm-copy-fill.32.o) *.32.o (.text .stub .text.* .gnu.linkonce.t.*)
		*.itcm.* (.glue_7t .glue_7 .vfp11_veneer .v4_bx)
		*.32.o (.glue_7t .glue_7 .vfp11_veneer .v4_bx)
		*.itcm.* (.rodata .rodata.* .gnu.linkonce.r.*)
		*.32.o (.rodata .rodata.* .gnu.linkonce.r.*)
		*.itcm.* (.rodata1)
		*.32.o (.rodata1)
		. = ALIGN(4);
	} >itcm AT>lma9 :itcm = 0xff

	/* Load information for ITCM */
	PROVIDE_HIDDEN( __itcm_lma   = LOADADDR(.vectors)             );
	PROVIDE_HIDDEN( __itcm_start = ADDR(.itcm) - SIZEOF(.vectors) );
	PROVIDE_HIDDEN( __itcm_end   = ADDR(.itcm) + SIZEOF(.itcm)    );
	ASSERT( __itcm_lma + SIZEOF(.vectors) == LOADADDR(.itcm), "Error: gap between vectors and itcm" )

	/* DTCM section */
	.dtcm : {
		/* R2-03 E29's hot fighter vertex tables lead the section, then realign.
		 * Their combined size is data-driven (541 dense vertices), so without
		 * this ALIGN they push Calico's __irq_table off its 32-byte boundary
		 * whenever the fighter geometry changes. Input sections bind to the
		 * first matching rule, so the wildcard below does not re-match these. */
		*(.dtcm .dtcm.bss)
		*.32.o (.data .data.* .gnu.linkonce.d.*)
		*.32.o (.data1)
		/* P2-2p8 hot scalar statics. Sizing:
		 * artifacts/performance/2026-09-17_p2-2p8-locality-sizing/.
		 * 4-byte-ish scalars re-read tens to hundreds of times a frame from
		 * dozens of call sites. Scattered by -fdata-sections they hold 1,670
		 * bytes across 207 cache lines, so DTCM buys 7.4x more lines per byte
		 * here than for a contiguous table -- which is why the DTCM falsifier's
		 * K~1 result does not transfer. One section per line on purpose: a
		 * wildcard that matches nothing cannot be observed, and
		 * scripts/check-dtcm-residency.py proves each name below landed.
		 * Initialised half: these carry a value, so they belong in the LOADED
		 * .dtcm section. In NOLOAD .dtcm.bss the link succeeds and the
		 * initialiser is silently dropped. */
		/* The 2026-09-27 tail of each block was ranked by the D-cache fill
		 * census (artifacts/performance/2026-09-27_p2-2p8-fast-mem/dmiss2/):
		 * fills a frame per byte, ARM9-only objects. */
		/* DTCM-RESIDENT HOT SCALARS: BEGIN */
		*(.data.sNdsRendererRuntimeOwner)
		*(.data.sNdsRelocFindContainingMemo)
		*(.data.gNdsRendererFastRunMode)
		*(.data.gMPCollisionYakumonoDObjs)
		*(.data.sNdsNativeFighterActiveTables)
		*(.data.gNdsWhispyAOTRoute)
		*(.data.sNdsNativeFighterActiveOwner)
		*(.data.gNdsFtrDrawMemoStubRoot)
		*(.data.dLBParticleCurrentTransformID)
		*(.data.sNdsNativeStagePacketActive)
		*(.data.sNdsFighterDisplayContractLastFrame)
		*(.data.gNdsTaskmanGeneralHeapFreeMin)
		/* 2026-12-23, by simulation (scripts/tools/fastmem_select.py data). */
		*(.data.dIFCommonPlayerTagPrimColorsB)
		*(.data.dIFCommonPlayerTagPrimColorsG)
		*(.data.dIFCommonPlayerTagPrimColorsR)
		*(.data.dIFCommonTimerDigitsUnitLengths)
		*(.data.gMPCollisionSpeeds)
		*(.data.gNdsEffectPoolFreeMin)
		*(.data.gNdsFtPoseEvalTick)
		*(.data.gNdsHbSearch)
		*(.data.gNdsMenuShellScreen)
		*(.data.gNdsPresentLeadLines)
		*(.data.gNdsSceneManagerCurrKind)
		*(.data.sGxsStray)
		*(.data.sNdsBattleHudScoreFrame)
		*(.data.sNdsBattleHudStateHash)
		*(.data.sNdsCamBoundsHalfH)
		*(.data.sNdsCamBoundsHalfW)
		*(.data.sNdsDeferredBgmPlayer)
		*(.data.sNdsEntryRampEpoch)
		*(.data.sNdsFighterDisplayReplayPreambles)
		*(.data.sNdsFtrLookAtFrame)
		*(.data.sNdsIFCommonPreviousLowestOamID)
		*(.data.sNdsMPPlatformStamp)
		*(.data.sNdsParticleDrawPass)
		*(.data.sNdsParticleEnvVariantEpoch)
		*(.data.sNdsParticleMaterialGen)
		*(.data.sNdsRelocStageAssetMutation)
		*(.data.sNdsRendererAdapterMvpRecalcScaleX)
		*(.data.sNdsRendererHardwareProjectedBackground)
		*(.data.sNdsRendererHardwareProjectedDepth)
		*(.data.sNdsSObjHudRecordedPass)
		*(.data.sNdsTaskmanLibcLastSampleFrame)
		*(.data.sSYUtilsRandomSeed)
		*(.data.sSYUtilsRandomSeedPtr)
		*(.data.sViRetraceCount)
		*(.data.dFTComputerPlayerInputScript1)
		*(.data.count)
		*(.data.delay)
		/* DTCM-RESIDENT HOT SCALARS: END */
		/* 32, not 4. The ALIGN(32) after .dtcm.fighter above exists so that
		 * Calico's __irq_table keeps its 32-byte boundary whatever the
		 * data-driven fighter tables weigh -- but anything appended AFTER it
		 * undoes that, because .dtcm's total size is what positions
		 * .dtcm.bss and therefore ShieldPose and __irq_table. The hot-scalar
		 * block is 40 bytes, so with ALIGN(4) it left __irq_table at
		 * 0x02ff27c8, which is 8 bytes off a 32-byte boundary.
		 * scripts/check-dtcm-layout.ps1 catches exactly this; it is
		 * why that check pins the Calico boundaries and not just the sizes. */
		. = ALIGN(32);
	} >dtcm AT>lma9 :dtcm = 0xff

	/* Load information for DTCM */
	PROVIDE_HIDDEN( __dtcm_lma   = LOADADDR(.dtcm)             );
	PROVIDE_HIDDEN( __dtcm_start = ADDR(.dtcm)                 );
	PROVIDE_HIDDEN( __dtcm_end   = ADDR(.dtcm) + SIZEOF(.dtcm) );

	/* DTCM BSS area */
	.dtcm.bss . (NOLOAD) : {
		/* The DTCM hot stack leads the section (src/port/coroutine.c). */
		*(.sbss.gNdsDtcmHotStack)
		*(.sbss .sbss.*)
		*.32.o (.dynbss)
		*.32.o (.bss .bss.* .gnu.linkonce.b.*)
		*.32.o (COMMON)
		/* P2-2p8 hot scalar statics. Sizing:
		 * artifacts/performance/2026-09-17_p2-2p8-locality-sizing/.
		 * 4-byte-ish scalars re-read tens to hundreds of times a frame from
		 * dozens of call sites. Scattered by -fdata-sections they hold 1,670
		 * bytes across 207 cache lines, so DTCM buys 7.4x more lines per byte
		 * here than for a contiguous table -- which is why the DTCM falsifier's
		 * K~1 result does not transfer. One section per line on purpose: a
		 * wildcard that matches nothing cannot be observed, and
		 * scripts/check-dtcm-residency.py proves each name below landed.
		 * Zero-initialised half; NOLOAD is correct. */
		/* The 2026-09-27 tail of each block was ranked by the D-cache fill
		 * census (artifacts/performance/2026-09-27_p2-2p8-fast-mem/dmiss2/):
		 * fills a frame per byte, ARM9-only objects. */
		/* DTCM-RESIDENT HOT SCALARS: BEGIN */
		*(.bss.gNdsDtcmHotStackBusy)
		*(.bss.gNdsHardwareRendererFlushCount)
		*(.bss.sNdsStageGCDrawAllLoopCurrentDisplayGObj)
		*(.bss.gNdsStageHookBits)
		*(.bss.sNdsFtrLeanMemoFromSlot)
		*(.bss.gNdsFighterDLAllDrawP1MatrixMvpRecalcCount)
		*(.bss.sNdsRendererWhispyNativeName)
		*(.bss.sNdsFtrLeanMatchHeapGen)
		*(.bss.sNdsSObjHudPass)
		*(.bss.gNdsFtrPreResetTransient)
		*(.bss.gNdsTickHudBackgroundTicks)
		*(.bss.gNdsParticleScaleShiftMax)
		*(.bss.gNdsParticleQuadEmitMax)
		*(.bss.sVBlankCount)
		*(.bss.gSYTaskmanGraphicsHeap)
		*(.bss.sNdsAnimCacheArenaRawOnly)
		*(.bss.gNdsStageGCDrawAllLoopHardwareTextureBindCount)
		*(.bss.gNdsFrameCounter)
		*(.bss.gNdsBattlePlayablePacingDrawCalls)
		*(.bss.dSYTaskmanFrameCount)
		*(.bss.sNdsRendererBattleStaticTextureArmed)
		*(.bss.gNdsMPLineYakumonoHits)
		*(.bss.gSCManagerBattleState)
		*(.bss.gNdsFighterMarioFoxDLAllDrawCount)
		*(.bss.sFTDisplayMainSkyFogAlpha)
		*(.bss.sNdsOpeningRoomCurrentDrawCameraGObj)
		*(.bss.gNdsStageGCDrawAllLoopPrepared)
		*(.bss.sNdsRendererHardwareTextureKeyGeneration)
		*(.bss.gNdsMPVertexF32Hits)
		*(.bss.gNdsTaskmanHeapGeneration)
		*(.bss.sNdsRendererAdapterCameraCacheFrame)
		*(.bss.gGCCurrentCamera)
		*(.bss.gNdsSceneManagerCurrIsBattle)
		*(.bss.sNdsRendererFastRunCount)
		*(.bss.gNdsTickHudStageTicks)
		*(.bss.gNdsSceneHarnessMode)
		*(.bss.sNdsRendererHardwareBoundTextureName)
		*(.bss.sNdsRendererParticleAtlasPrepared)
		*(.bss.sGCRunStatus)
		*(.bss.gNdsFighterDisplayContractSubmittedCount)
		*(.bss.gMPCollisionGeometry)
		*(.bss.sNdsStageGCDrawAllLoopHardwareSubmitActive)
		*(.bss.gLBParticleStructsUsedNum)
		*(.bss.sNdsRendererHardwareNoOracle)
		*(.bss.sNdsRendererFastTriangleCount)
		*(.bss.sNdsRendererHardwareTriangleBatchOpen)
		*(.bss.sNdsRendererHardwareMatrixLoaded)
		*(.bss.sNdsRendererAdapterEffectSubmitActive)
		*(.bss.sNdsRendererHardwareSourceVertexLoadCount)
		*(.bss.sNdsFighterPacketDmaPending)
		*(.bss.sNdsRendererHardwareMatrixMode)
		*(.bss.gSYTaskmanDLHeads)
		*(.bss.gNdsFighterDLAllDrawSlotTriangleMask)
		*(.bss.gNdsFighterDisplayContractSelectedCount)
		*(.bss.sNdsMPVertexF32Geometry)
		*(.bss.gNdsStageGCDrawAllLoopHardwareFighterSubmitCount)
		*(.bss.gGRCommonLayerGObjs)
		*(.bss.dLBParticleCurrentGeneratorID)
		*(.bss.gGMCameraGObj)
		*(.bss.sGCAnimsActiveNum)
		*(.bss.sNdsFighterDisplayCurrentLightCount)
		*(.bss.sNdsRendererAdapterDisplayProcHeadMark)
		*(.bss.gNdsTickHudFighterTicks)
		*(.bss.sSYSchedulerTicCount)
		*(.bss.gNdsRendererProfileFrameCount)
		*(.bss.sIFCommonTimerIsStarted)
		*(.bss.sNdsRelocLoadedFileCount)
		*(.bss.sNdsRendererAdapterCameraCacheCount)
		*(.bss.gNdsFtrPreWalkSame)
		*(.bss.gNdsCameraFixedPerspCalls)
		*(.bss.sNdsRendererHardwareSubmitted)
		*(.bss.sNdsParticleCameraValid)
		*(.bss.gNdsIFCommonHUDLowerTextMode)
		*(.bss.gNdsFtPoseUpdates)
		*(.bss.gNdsFtAnimRecipHits)
		*(.bss.gMPCollisionUpdateTic)
		*(.bss.sNdsLightVectorWritten)
		*(.bss.gNdsTickHudSrcHitDetectTicks)
		*(.bss.gMPCollisionGroundData)
		*(.bss.gNdsIFCommonHUDP2Costume)
		*(.bss.sGCCommonsMaxNum)
		*(.bss.sNdsFtrDrawMemoState)
		*(.bss.gMPCollisionVertexInfo)
		*(.bss.gSYTaskmanTaskID)
		*(.bss.sNdsRendererAdapterEffectOtherModeL)
		*(.bss.gNdsBattlePlayablePacingPresentedFrames)
		*(.bss.sNdsRendererRuntimeTextureCacheEvictCount)
		*(.bss.gNdsIFCommonHUDRecordCount)
		*(.bss.sFTMainGroundHazardsNum)
		*(.bss.sNdsRendererHardwareSubmitClassCounts)
		*(.bss.gMPCollisionLightAngleY)
		*(.bss.gNdsHardwareRendererOverlayOnlyFlushCount)
		*(.bss.sNdsFtrLeanKeySeenCount)
		*(.bss.sNdsRendererGXStateShadow)
		*(.bss.gNdsMPWallSweepCalls)
		*(.bss.sNdsFtrLeanMemoFill)
		*(.bss.sNdsMPLineYakumonoState)
		*(.bss.gNdsFtPoseStepped)
		*(.bss.gIFCommonPlayerInterface)
		*(.bss.sNdsFighterManagerLiveGObjs)
		*(.bss.gSYTaskmanGeneralHeap)
		*(.bss.sGCProcessQueue)
		*(.bss.sNdsRendererFastOwnerTriangleCount)
		*(.bss.gGCCommonLinks)
		*(.bss.sNdsMPLineYakumonoValue)
		*(.bss.gNdsFtAnimNullSkips)
		*(.bss.gGRCommonStruct)
		*(.bss.gNdsFighterDLAllDrawP0HardwareTriangleCount)
		*(.bss.sNdsFighterStatusGeneration)
		*(.bss.sSYTaskmanDefaultGraphicsHeap)
		*(.bss.sNdsFtPose)
		*(.bss.gGMCameraMatrix)
		*(.bss.gLBCommonScale)
		*(.bss.gNdsTickHudAudioTicks)
		*(.bss.sNdsRendererParticleScaleShift)
		*(.bss.sLBParticleStructsAllocLinks)
		*(.bss.gNdsTickHudFlushTicks)
		*(.bss.sSYTaskmanDLBuffers)
		*(.bss.glGlobalData)
		/* 2026-12-23, by simulation (scripts/tools/fastmem_select.py data). */
		*(.bss.dSYRdpFuncLights)
		*(.bss.dSYTaskmanUpdateCount)
		*(.bss.gFTMainIsDamageDetect)
		*(.bss.gGCCurrentCommon)
		*(.bss.gGMCameraPauseCameraEyeX)
		*(.bss.gMPCollisionLightAngleX)
		*(.bss.gMPCollisionLinesNum)
		*(.bss.gNdsAnimLandings)
		*(.bss.gNdsAudioBgmPlaying)
		*(.bss.gNdsAudioFgmActiveHandles)
		*(.bss.gNdsAudioStorageWaitTicks64)
		*(.bss.gNdsBattleIterationStartTick)
		*(.bss.gNdsBattlePlayablePacingPresentIntervalMax)
		*(.bss.gNdsBattlePlayablePacingPresentIntervalMin)
		*(.bss.gNdsBattleTextHudP0Damage)
		*(.bss.gNdsBattleTextHudP1Stock)
		*(.bss.gNdsBattleTextHudTimeSeconds)
		*(.bss.gNdsCameraMatrixSerial)
		*(.bss.gNdsCubicEvals)
		*(.bss.gNdsFighterNaturalMotionResult)
		*(.bss.gNdsFighterNaturalMovesetPhase)
		*(.bss.gNdsFighterTintSetGeneration)
		*(.bss.gNdsFtPartsLatchWrites)
		*(.bss.gNdsFtPoseOwed)
		*(.bss.gNdsFtrLeanAlphaPending)
		*(.bss.gNdsFxArenaBootSize)
		*(.bss.gNdsFxEngagementMask)
		*(.bss.gNdsGCDrawsActiveMax)
		*(.bss.gNdsGcRunAllExitTapMask)
		*(.bss.gNdsHbPair)
		*(.bss.gNdsHurtboxLatchEpoch)
		*(.bss.gNdsIFCommonHUDActivePlayerMask)
		*(.bss.gNdsIFCommonHUDDamageFlashMask)
		*(.bss.gNdsIFCommonHUDLowerRouteMask)
		*(.bss.gNdsIFCommonHUDP0DamageMax)
		*(.bss.gNdsIFCommonHUDP0FighterKind)
		*(.bss.gNdsIFCommonHUDP1DamageCurrent)
		*(.bss.gNdsIFCommonHUDP1DamageMax)
		*(.bss.gNdsIFCommonHUDP1FighterKind)
		*(.bss.gNdsIFCommonHUDP1LowerStock)
		*(.bss.gNdsIFCommonHUDP2DamageMax)
		*(.bss.gNdsIFCommonHUDP3DamageMax)
		*(.bss.gNdsNetLocalPort)
		*(.bss.gNdsNetSessionState)
		*(.bss.gNdsP4EnvColor)
		*(.bss.gNdsParticleCameraLoads)
		*(.bss.gNdsParticleMatrixModeSeen)
		*(.bss.gNdsParticlePacketFlushes)
		*(.bss.gNdsParticlePacketWords)
		*(.bss.gNdsParticleQuadResidentSheets)
		*(.bss.gNdsParticleQuadSheetBreaks)
		*(.bss.gNdsPlatformFlushTick)
		*(.bss.gNdsStageGxProgram)
		*(.bss.gNdsStageGxQueuedWords)
		*(.bss.gNdsStageMPPlatformSpeedFloorLoopYakumonoID)
		*(.bss.gNdsStageTextureSerial)
		*(.bss.gNdsTaskmanArenaChosenSize)
		*(.bss.gNdsWhispyAOTTier4PacketFlushes)
		*(.bss.gNdsWhispyAOTTier4PacketWords)
		*(.bss.gSYControllerDevices)
		*(.bss.s3dLayerEnableOnNextPresent)
		*(.bss.sBattleFpsHudLastPresentedFrames)
		*(.bss.sBattleFpsHudSampleReady)
		*(.bss.sBattleTextHudReady)
		*(.bss.sBgmGeneration)
		*(.bss.sBgmInitialized)
		*(.bss.sBgmLastSequence)
		*(.bss.sEFManagerStructsFreeNum)
		*(.bss.sEFParticleScriptBanks)
		*(.bss.sEarliestPresentVBlank)
		*(.bss.sFTMainGroundObstaclesNum)
		*(.bss.sFTMainHitLogID)
		*(.bss.sFTPublicCallCount)
		*(.bss.sFTPublicCallWait)
		*(.bss.sFTPublicCommonTicsPast)
		*(.bss.sFTPublicDefeatedQueueCurrent)
		*(.bss.sFTPublicDefeatedQueueEnd)
		*(.bss.sFTPublicPlayersDown)
		*(.bss.sGCCommonHead)
		*(.bss.sGCDrawsActiveNum)
		*(.bss.sGCProcessHead)
		*(.bss.sGxsDue)
		*(.bss.sGxsHeld)
		*(.bss.sHeldKeys)
		*(.bss.sIFCommonPlayerStocksNum)
		*(.bss.sIFCommonTimerDigitsInterface)
		*(.bss.sIFCommonTimerLimit)
		*(.bss.sIFCommonTimerStamp)
		*(.bss.sLBFadeFrameActive)
		*(.bss.sLBParticleGeneratorsQueued)
		*(.bss.sLBParticleStructsAllocFree)
		*(.bss.sNativeWallpaperAffinePending)
		*(.bss.sNdsAnimCacheSetupGeneration)
		*(.bss.sNdsAnimPrefetchQueueCount)
		*(.bss.sNdsAnimWarmCursor)
		*(.bss.sNdsAudioBgmFadeFramesLeft)
		*(.bss.sNdsAudioFgmAsked)
		*(.bss.sNdsAudioFgmFillPartsInFlight)
		*(.bss.sNdsBattleDrawStart)
		*(.bss.sNdsBattleHudPrepared)
		*(.bss.sNdsBattlePackLoadState)
		*(.bss.sNdsBattlePlayableLastDeadFrames)
		*(.bss.sNdsBattlePlayableLastPresentVBlank)
		*(.bss.sNdsBattlePlayableLastRebirthFrames)
		*(.bss.sNdsBattleQueueAccounted)
		*(.bss.sNdsBattleQueueLive)
		*(.bss.sNdsDeadBoundsKey)
		*(.bss.sNdsEntryP4RetireCount)
		*(.bss.sNdsEntryPartProjection)
		*(.bss.sNdsEntryPartsAlphaTest)
		*(.bss.sNdsEntryPartsHeap)
		*(.bss.sNdsEntryPartsRetires)
		*(.bss.sNdsEntryRampPending)
		*(.bss.sNdsEntryRampPendingBanks)
		*(.bss.sNdsFastTimingHigh)
		*(.bss.sNdsFastTimingRef)
		*(.bss.sNdsFighterDisplayCurrentLight)
		*(.bss.sNdsFighterDisplayCurrentLightValid)
		*(.bss.sNdsFighterMagnifyFp)
		*(.bss.sNdsFighterTintGeneration)
		*(.bss.sNdsFighterTintQueueCount)
		*(.bss.sNdsFireGrindLastUpdateFrame)
		*(.bss.sNdsFireGrindLiveCount)
		*(.bss.sNdsFoxBlasterGlowAOTCount)
		*(.bss.sNdsFtAttachCount)
		*(.bss.sNdsFtPartsChanged)
		*(.bss.sNdsFtPartsFlatKeys)
		*(.bss.sNdsFtPartsFlatNext)
		*(.bss.sNdsFtrAdmitDone)
		*(.bss.sNdsFtrAdmitGen)
		*(.bss.sNdsFtrAdmitLocked)
		*(.bss.sNdsFtrAdmitRegions)
		*(.bss.sNdsFtrAdmitSeen)
		*(.bss.sNdsFtrLeanCamCobj)
		*(.bss.sNdsFtrLeanCamFrame)
		*(.bss.sNdsFtrLeanCamOk)
		*(.bss.sNdsFtrLeanTexPartSerial)
		*(.bss.sNdsFtrLookAtCObj)
		*(.bss.sNdsFtrLookAtIn)
		*(.bss.sNdsFtrLookAtSerial)
		*(.bss.sNdsFtrPreparing)
		*(.bss.sNdsFxHitSparkGfx)
		*(.bss.sNdsGcRunListCount)
		*(.bss.sNdsGcRunListValid)
		*(.bss.sNdsHbWorldGen)
		*(.bss.sNdsIFCommonFrameNeedsCommit)
		*(.bss.sNdsIFCommonPrepared)
		*(.bss.sNdsIFCommonTrainingBlend)
		*(.bss.sNdsIntroTransientActive)
		*(.bss.sNdsListRecordsFull)
		*(.bss.sNdsListRecordsHeap)
		*(.bss.sNdsMPBoundsStamp)
		*(.bss.sNdsMPKindGroupCounts)
		*(.bss.sNdsMPKindGroupGeometry)
		*(.bss.sNdsMPKindGroups)
		*(.bss.sNdsMPLineBoxes)
		*(.bss.sNdsMPNearGeneration)
		*(.bss.sNdsMPNearGeometry)
		*(.bss.sNdsMPNearHeld)
		*(.bss.sNdsMPPlatformSeen)
		*(.bss.sNdsMPTopologyFailedGeometry)
		*(.bss.sNdsMPTopologyGeometry)
		*(.bss.sNdsMPYakumonoIndexed)
		*(.bss.sNdsMvpMemo46Count)
		*(.bss.sNdsMvpMemoOwner)
		*(.bss.sNdsP5StageSongFrames)
		*(.bss.sNdsParticleAnimNextSheet)
		*(.bss.sNdsParticleBindMemoGen)
		*(.bss.sNdsParticleEnvLastSlot)
		*(.bss.sNdsParticleEnvVariantPending)
		*(.bss.sNdsParticleEnvVariantPendingBanks)
		*(.bss.sNdsParticleEnvVariantPendingReset)
		*(.bss.sNdsParticleLodHalve)
		*(.bss.sNdsParticleLodIteration)
		*(.bss.sNdsPresentLeadArmed)
		*(.bss.sNdsPresentLeadOn)
		*(.bss.sNdsPresentLeadPending)
		*(.bss.sNdsProjectQ)
		*(.bss.sNdsProjectSrc)
		*(.bss.sNdsProjectValid)
		*(.bss.sNdsQueueCount)
		*(.bss.sNdsQueueRecording)
		*(.bss.sNdsQueueShown)
		*(.bss.sNdsQueueShownAt)
		*(.bss.sNdsReflectAngleX)
		*(.bss.sNdsReflectAngleY)
		*(.bss.sNdsReflectValid)
		*(.bss.sNdsRelocHoleFileCount)
		*(.bss.sNdsRelocHoleGeneration)
		*(.bss.sNdsRelocSceneGeneration)
		*(.bss.sNdsRendererAdapterCustom4ARollDObj)
		*(.bss.sNdsRendererAdapterNativeOwnerProjection)
		*(.bss.sNdsRendererHardwareFrameSerial)
		*(.bss.sNdsRendererHardwareMatrixSnapshotOverflowCount)
		*(.bss.sNdsRendererHardwareMatrixSnapshotReuseCount)
		*(.bss.sNdsRendererHardwareTransformCacheHitCount)
		*(.bss.sNdsRendererIFCommonCloudQueueCount)
		*(.bss.sNdsRendererMatrixGenerationSerial)
		*(.bss.sNdsRendererParticlePacketStateDirty)
		*(.bss.sNdsRendererParticleQuadAlpha)
		*(.bss.sNdsRendererParticleQuadOpen)
		*(.bss.sNdsRendererParticleQuadPalette)
		*(.bss.sNdsRendererParticleQuadTexture)
		*(.bss.sNdsRendererParticleViewSpace)
		*(.bss.sNdsResultsActive)
		*(.bss.sNdsS2DActive)
		*(.bss.sNdsS2DEnterPending)
		*(.bss.sNdsSCVSBattleEntryRetire)
		*(.bss.sNdsSCVSBattleEntryRootsRetired)
		*(.bss.sNdsSObjFrameActive)
		*(.bss.sNdsSObjFrameForeground)
		*(.bss.sNdsSObjFramePendingWallpaper)
		*(.bss.sNdsSObjFramePendingWallpaperCombine)
		*(.bss.sNdsSharedMvpCameraCobj)
		*(.bss.sNdsStageGCDrawAllLoopHardwareSubmitCount)
		*(.bss.sNdsStageGCDrawAllLoopNativeStageArmed)
		*(.bss.sNdsStageGCDrawAllLoopPlatformBoard)
		*(.bss.sNdsStageGxQueuedFirst)
		*(.bss.sNdsTaskmanLibcTopDirect)
		*(.bss.sNdsTransitionHold)
		*(.bss.sNdsTransitionSnapshotBank)
		*(.bss.sNdsVideoBrightnessDirty)
		*(.bss.sNdsVideoSourceFadeLevel)
		*(.bss.sNdsVideoTransitionBlackout)
		*(.bss.sNdsVramBankCReturnPending)
		*(.bss.sNdsWallpaperPerspValid)
		*(.bss.sNextFramebuffer)
		*(.bss.sOriginalSpriteOverlayBg3ReturnPending)
		*(.bss.sOriginalSpriteOverlayRevealPending)
		*(.bss.sSYControllerClient)
		*(.bss.sSYControllerData)
		*(.bss.sSYControllerDeviceStatuses)
		*(.bss.sSYControllerIsUpdateData)
		*(.bss.sSYControllerWaitUpdate)
		*(.bss.sSYSchedulerClients)
		*(.bss.sSYSchedulerCurrentTaskAudio)
		*(.bss.sSYSchedulerCurrentTaskGfx)
		*(.bss.sSYSchedulerMainQueueHead)
		*(.bss.sSYSchedulerPausedQueueHead)
		*(.bss.sSYTaskmanClient)
		*(.bss.sSYTaskmanStatus)
		*(.bss.sTicks)
		*(.bss.sViMessage)
		*(.bss.sViQueue)
		*(.bss.sViRetracePhase)
		*(.bss.sWallpaperTilesFallback)
		*(.bss.sWallpaperTilesResident)
		*(.bss.sWallpaperTilesWant)
		*(.bss.s_highTickCount)
		*(.bss.s_keypad)
		*(.bss.s_pxiRecvState)
		*(.bss.s_pxiSendMutex)
		*(.bss.tickRef)
		*(.bss.sNdsReflectDir)
		*(.bss.D_ovl0_800D644E)
		*(.bss.gLBParticleTransformsUsedNum)
		*(.bss.sNdsAudioFgmDeferredId)
		*(.bss.s_soundPxiCredits)
		*(.bss.sNdsDeadBoundsValid)
		*(.bss.sSYSchedulerReadyBufferID)
		*(.bss.sSYSchedulerSwapBufferID)
		/* DTCM-RESIDENT HOT SCALARS: END */
		. = ALIGN(4);
	} >dtcm AT>lma9 :dtcm

	/* Information for DTCM BSS */
	PROVIDE_HIDDEN( __dtcm_bss_start = ADDR(.dtcm.bss)                     );
	PROVIDE_HIDDEN( __dtcm_bss_end   = ADDR(.dtcm.bss) + SIZEOF(.dtcm.bss) );

	/* R2-03 E29. DTCM data grows up from 0x02ff0000 and the boot stack grows
	 * down from __sp_usr = 0x02ff3e80; the region LENGTH covers both, so the
	 * linker alone cannot catch a collision. Measured 2026-07-28 by dumping DTCM
	 * at match frame 900: the boot stack's deepest reach is 0x02ff3340 (2,880
	 * bytes below __sp_usr) and game code runs on a calico thread stack in main
	 * RAM, never entering DTCM. 0x02ff3000 keeps 832 bytes of headroom under
	 * that measured low-water mark. Raising this ceiling requires re-running the
	 * measurement, not just moving the number. */
	ASSERT( __dtcm_bss_end <= 0x02ff3000,
		"Error: DTCM data reaches into the boot stack's measured low-water mark" )

	/* ================= */
	/*   Main RAM area   */
	/* ================= */

	/* Device-qualified update working set; decomp sources stay untouched. */
	.text.hot : {
		/* Task 94 moved gcPlayDObjAnimJoint from here into .itcm -- 500 bytes
		 * against 720 free, zero eviction, the top-ranked candidate on the Task
		 * 81 census -- and it REGRESSED WORK-H P50 by 6,144 on 122 of 128
		 * frames. STG rose 3,712 despite never calling it, which is the tell:
		 * this list is a curated 8 KiB working set and removing a member
		 * re-addresses the other ten. Do not re-try it, and do not size a
		 * placement move from a tier cyc/insn ratio -- that estimator predicted
		 * -7,894 here and got the sign wrong.
		 *
		 * R2-03 E66 tried the reverse and it REGRESSED TOO. E65 split
		 * ndsCubicValueFixed out as its own ARM function, shrinking
		 * gcPlayDObjAnimJoint 2,096 -> 272 bytes and leaving 3,944 free here; the
		 * Task 37 census then ranked that 2,032-byte callee the #1 unplaced
		 * candidate for the space, 1,815,752 recoverable non-mem stall cycles
		 * (~7,093 ticks/frame). Admitting it, immediately after its only caller,
		 * measured WORK-H P95 +24,448, P90 +8,000, over-gate 7 -> 8, and worse on
		 * 103 of 128 frames paired by frame number with a +2,624 median. So a
		 * SECOND independent estimator -- per-symbol recoverable stall, not the
		 * tier ratio -- also got the sign wrong on this list. Treat sections C and
		 * D of the Task 37 census as a cost ranking, never as a placement
		 * prediction, and treat .text.hot as closed in both directions. */
		*battleship_sys_objanim.o(.text.gcPlayDObjAnimJoint)
		*battleship_sys_objman.o(.text.gcRunGObjProcess)
		*battleship_sys_objman.o(.text.gcRunAll)
		*battleship_ftcomputer.o(.text.ndsBaseFTComputerProcessAll)
		*battleship_ftmain.o(.text.battleship_ftMainProcSearchHitAll)
		*battleship_ftmain.o(.text.battleship_ftMainProcSearchCatch)
		/* Cycle 92 renamed these three in place -- NOT moved. They gained port
		 * wrappers in src/import/battleship_ftmain.c so the SGCO residual could
		 * be split (SINT/SPHD/SPHC), and an input-section pattern that matches
		 * nothing fails SILENTLY, dropping the member out of hot text. Position
		 * is preserved because the Task 94 note above records that this list is
		 * a curated 8 KiB working set whose members re-address each other when
		 * the order changes. scripts/check-gbi-decode-fixtures.ps1 mirrors this
		 * list and must move with it. */
		*battleship_ftmain.o(.text.battleship_ftMainProcPhysicsMapDefault)
		*battleship_ftmain.o(.text.battleship_ftMainProcPhysicsMapCapture)
		*battleship_ftmain.o(.text.battleship_ftMainProcUpdateInterrupt)
		*battleship_ftcomputer.o(.text.ftComputerProcessAll)
		*battleship_ftmain.o(.text.ftMainProcPhysicsMap)
		. = ALIGN(4);
	} >main AT>lma9 :main = 0xff
	ASSERT(SIZEOF(.text.hot) <= 8192,
		"Task 17 update hot text exceeds 8 KiB")

	/* Device-refereed draw working set. The build-generated include is empty
	 * for control ROMs and contains only measured input sections when enabled. */
	.text.hot.draw : {
		INCLUDE nds_draw_hot.inc
		. = ALIGN(4);
	} >main AT>lma9 :main = 0xff
	ASSERT(SIZEOF(.text.hot.draw) <= 8192,
		"Task 32 draw hot text exceeds 8 KiB")

	/* Main user code/read-only data section */
	.main : ALIGN_WITH_INPUT {
		KEEP( *(SORT_NONE(.init)) )
		/* The functions a battle runs, each on a cache line of its own start: one that
		 * a frame enters once or twice fetches half a line less, some 200 lines a frame.
		 * (Not by -falign-functions: that raises the alignment of .text.hot as well,
		 * whose load address does not follow, and the ROM starts with shifted code.) */
		INCLUDE nds_battle_lines.ld
		EXCLUDE_FILE(*.twl.*) *(.text.unlikely .text.*_unlikely .text.unlikely.*)
		EXCLUDE_FILE(*.twl.*) *(.text.exit .text.exit.*)
		EXCLUDE_FILE(*.twl.*) *(.text.startup .text.startup.*)
		EXCLUDE_FILE(*.twl.*) *(.text.hot .text.hot.*)
		EXCLUDE_FILE(*.twl.*) *(.text .iplt .stub .text.* .gnu.linkonce.t.*)
		EXCLUDE_FILE(*.twl.*) *(.glue_7t .glue_7 .vfp11_veneer .v4_bx)
		KEEP( *(SORT_NONE(.fini)) )

		EXCLUDE_FILE(*.twl.*) *(.rodata .rodata.* .gnu.linkonce.r.*)
		EXCLUDE_FILE(*.twl.*) *(.rodata1)
		. = ALIGN(1024);
	} >main AT>lma9 :main = 0xff

	/* Main user data section. Starts on a 1 KB boundary -- one ARM9 D-cache way
	 * (4 KB, 4-way, 32 B lines); .main pads its own end, so the load image stays
	 * contiguous -- so a change in code size cannot re-phase every
	 * global's cache set; unpinned, a stage-draw memo measured -4.7K same-ROM
	 * read +6.5K across builds, the difference being SRC code it never touched
	 * (2026-09-27). The heap arena is pinned for the same reason. */
	.main.rw : ALIGN_WITH_INPUT {
		/* R2-03 E29's static Mario owner dense tables (.dtcm.fighter). Every VS
		 * kind draws through the lean list, which reads them only while it
		 * materializes a Mario list; their 8.5 KB of DTCM now hold the hot
		 * stack (gNdsDtcmHotStack, src/port/coroutine.c). */
		*(.dtcm.fighter)
		EXCLUDE_FILE(*.twl.*) *(.data .data.* .gnu.linkonce.d.*)
		EXCLUDE_FILE(*.twl.*) *(.data1)
		EXCLUDE_FILE(*.twl.*) *(.igot.plt)
		SORT(CONSTRUCTORS)
		. = ALIGN(4);
	} >main AT>lma9 :main = 0xff

	/* ARM exception table */
	.ARM.extab : ALIGN_WITH_INPUT {
		*(.ARM.extab* .gnu.linkonce.armextab.*)
	} >main AT>lma9 :main = 0xff

	/* ARM exception index table (replaces .eh_frame on AArch32) */
	.ARM.exidx : ALIGN_WITH_INPUT {
		*(.ARM.exidx* .gnu.linkonce.armexidx.*)
	} >main AT>lma9 :main = 0xff

	/* Symbols needed by exception unwind code */
	PROVIDE_HIDDEN( __exidx_start = ADDR(.ARM.exidx)                      );
	PROVIDE_HIDDEN( __exidx_end   = ADDR(.ARM.exidx) + SIZEOF(.ARM.exidx) );

	/* Exception frame header (not used on AArch32) */
	.eh_frame_hdr : ALIGN_WITH_INPUT {
		*(.eh_frame_hdr)
		*(.eh_frame_entry .eh_frame_entry.*)
	} >main AT>lma9 :main = 0xff

	/* Exception frame information (not used on AArch32) */
	.eh_frame : ALIGN_WITH_INPUT {
		KEEP( *(.eh_frame) )
		*(.eh_frame.*)
	} >main AT>lma9 :main = 0xff

	/* GCC language agnostic exception table (not used on AArch32?) */
	.gcc_except_table : ALIGN_WITH_INPUT {
		*(.gcc_except_table .gcc_except_table.*)
	} >main AT>lma9 :main = 0xff

	/* GNU exception table (not used on AArch32?) */
	.gnu_extab : ALIGN_WITH_INPUT {
		*(.gnu_extab*)
	} >main AT>lma9 :main = 0xff

	/* TLS metadata */
	.tinfo : ALIGN_WITH_INPUT SUBALIGN(4) {
		LONG(__tls_start)
		LONG(SIZEOF(.main.tls))
		LONG(SIZEOF(.tdata))
	} >main AT>lma9 :main = 0xff

	PROVIDE_HIDDEN( __tls_info = ADDR(.tinfo) );

	/* Table of special constructors that run before _init */
	.preinit_array : ALIGN_WITH_INPUT {
		PROVIDE_HIDDEN( __preinit_array_start = . );
		KEEP( *(.preinit_array) )
		PROVIDE_HIDDEN( __preinit_array_end = . );
	} >main AT>lma9 :main = 0xff

	/* Table of global constructors (runs after _init) */
	.init_array : ALIGN_WITH_INPUT {
		PROVIDE_HIDDEN( __init_array_start = . );
		KEEP( *(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)) )
		KEEP( *(.init_array .ctors) )
		PROVIDE_HIDDEN( __init_array_end = . );
	} >main AT>lma9 :main = 0xff

	/* Table of global destructors (runs before _fini) */
	.fini_array : ALIGN_WITH_INPUT {
		PROVIDE_HIDDEN( __fini_array_start = . );
		KEEP( *(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)) )
		KEEP( *(.fini_array .dtors) )
		PROVIDE_HIDDEN( __fini_array_end = . );
	} >main AT>lma9 :main = 0xff

	/* Load information for code/data on main RAM */
	PROVIDE_HIDDEN( __main_lma   = LOADADDR(.text.hot)                     );
	PROVIDE_HIDDEN( __main_start = ADDR(.text.hot)                         );
	PROVIDE_HIDDEN( __main_end   = ADDR(.fini_array) + SIZEOF(.fini_array) );
	/* crt0 copies all of it in one piece, so a gap where it runs must be one where
	 * it lies (an input section aligned to 32 in .text.hot made one that was not). */
	ASSERT( ADDR(.fini_array) - ADDR(.text.hot) == LOADADDR(.fini_array) - LOADADDR(.text.hot),
		"Error: the main program does not lie in the ROM as it runs" )

	/* TLS static data area */
	.tdata : {
		*(.tdata .tdata.* .gnu.linkonce.td.*)
		. = ALIGN(4);
	} >tls AT>lma9 :tls = 0xff

	/* TLS BSS area */
	.tbss (NOLOAD) : {
		*(.tbss .tbss.* .gnu.linkonce.tb.*)
		*(.tcommon)
		. = ALIGN(4);
	} >tls AT>lma9 :tls

	/* TLS sanity checks */
	ASSERT( ALIGNOF(.tdata) <= 8 || ALIGNOF(.tbss) <= 8,
		"Error: TLS is overaligned (up to 8-byte alignment is supported)" )
	ASSERT( ADDR(.tbss) + SIZEOF(.tbss) <= ORIGIN(tls) + LENGTH(tls),
		"Error: TLS section too large" )

	/* Main thread TLS area */
	.main.tls (NOLOAD) : ALIGN(8) {
		. += ADDR(.tbss) + SIZEOF(.tbss) - ADDR(.tdata);
	} >main :NONE

	/* Information for main thread TLS area */
	PROVIDE_HIDDEN( __tls_lma   = LOADADDR(.tdata)                 );
	PROVIDE_HIDDEN( __tls_start = ADDR(.main.tls)                  );
	PROVIDE_HIDDEN( __tls_end   = ADDR(.main.tls) + SIZEOF(.tdata) );

	/* Main BSS area, pinned to 1 KB like .main.rw above. */
	.main.bss ALIGN(1024) (NOLOAD) : {
		EXCLUDE_FILE(*.twl.*) *(.dynbss)
		EXCLUDE_FILE(*.twl.*) *(.bss .bss.* .gnu.linkonce.b.*)
		EXCLUDE_FILE(*.twl.*) *(COMMON)
		. = ALIGN(4);
	} >main :bss

	/* Information for BSS */
	PROVIDE_HIDDEN( __main_bss_start = ADDR(.main.bss)                     );
	PROVIDE_HIDDEN( __main_bss_end   = ADDR(.main.bss) + SIZEOF(.main.bss) );

	/* Define start of main heap in DS mode */
	. = .;
	PROVIDE_HIDDEN( __heap_start_ntr = . );

	/* Ensure DS-mode sections fit within the DS's main RAM allotted to ARM9 */
	ASSERT( . <= 0x2380000, "Error: DS-mode sections overflow DS ARM9 memory size (3.5 MB)" )

	/* DSi exclusive code/read-only data section */
	.twl ALIGN(32) : {
		*(.twl .twl.*)
		*.twl.* (.text .stub .text.* .gnu.linkonce.t.*)
		*.twl.* (.glue_7t .glue_7 .vfp11_veneer .v4_bx)
		*.twl.* (.rodata .rodata.* .gnu.linkonce.r.*)
		*.twl.* (.rodata1)
		. = ALIGN(4);
	} >main AT>lma9i :twl = 0xff

	/* DSi exclusive data section */
	.twl.rw . : ALIGN_WITH_INPUT {
		*.twl.* (.data .data.* .gnu.linkonce.d.*)
		*.twl.* (.data1)
		. = ALIGN(4);
	} >main AT>lma9i :twl = 0xff

	/* Load information for the DSi exclusive section */
	PROVIDE_HIDDEN( __twl_lma   = LOADADDR(.twl)                  );
	PROVIDE_HIDDEN( __twl_start = ADDR(.twl)                      );
	PROVIDE_HIDDEN( __twl_end   = ADDR(.twl.rw) + SIZEOF(.twl.rw) );

	/* DSi exclusive BSS area */
	.twl.bss . (NOLOAD) : {
		*(.twl_bss .twl_bss.*)
		*.twl.* (.dynbss)
		*.twl.* (.bss .bss.* .gnu.linkonce.b.*)
		*.twl.* (COMMON)
		. = ALIGN(4);
	} >main AT>lma9i :twl

	/* Information for DSi exclusive BSS area */
	PROVIDE_HIDDEN( __twl_bss_start = ADDR(.twl.bss)                    );
	PROVIDE_HIDDEN( __twl_bss_end   = ADDR(.twl.bss) + SIZEOF(.twl.bss) );

	/* Define start of main heap in DSi mode */
	. = .;
	PROVIDE_HIDDEN( __heap_start_twl = . );

	/* Craft a loadlist */
	.loadlist : {
		LONG(__itcm_start)
		LONG(__itcm_end)
		LONG(__itcm_end)

		LONG(__dtcm_start)
		LONG(__dtcm_end)
		LONG(__dtcm_bss_end)

		LONG(__main_start)
		LONG(__main_end)
		LONG(__main_end)

		LONG(__tls_start)
		LONG(__tls_end)
		LONG(__main_bss_end)
	} >stub AT>lma9 :ldlist = 0xff

	PROVIDE_HIDDEN( __loadlist_lma   = __itcm_lma );
	PROVIDE_HIDDEN( __loadlist_start = LOADADDR(.loadlist)                     );
	PROVIDE_HIDDEN( __loadlist_end   = LOADADDR(.loadlist) + SIZEOF(.loadlist) );

	/* Craft a loadlist for DSi exclusive sections */
	.twl.loadlist : {
		LONG(__twl_start)
		LONG(__twl_end)
		LONG(__twl_bss_end)
	} >stub AT>lma9i :twlld = 0xff

	PROVIDE_HIDDEN( __twl_loadlist_lma   = __twl_lma );
	PROVIDE_HIDDEN( __twl_loadlist_start = LOADADDR(.twl.loadlist)                         );
	PROVIDE_HIDDEN( __twl_loadlist_end   = LOADADDR(.twl.loadlist) + SIZEOF(.twl.loadlist) );

	/* ====================== */
	/*   Debugging metadata   */
	/* ====================== */

	/* Stabs debugging sections.  */
	.stab          0 : { *(.stab) } :NONE
	.stabstr       0 : { *(.stabstr) } :NONE
	.stab.excl     0 : { *(.stab.excl) } :NONE
	.stab.exclstr  0 : { *(.stab.exclstr) } :NONE
	.stab.index    0 : { *(.stab.index) } :NONE
	.stab.indexstr 0 : { *(.stab.indexstr) } :NONE
	.comment       0 : { *(.comment) } :NONE
	.gnu.build.attributes : { *(.gnu.build.attributes .gnu.build.attributes.*) } :NONE
	/* DWARF debug sections.
	   Symbols in the DWARF debugging sections are relative to the beginning
	   of the section so we begin them at 0. */
	/* DWARF 1 */
	.debug          0 : { *(.debug) } :NONE
	.line           0 : { *(.line) } :NONE
	/* GNU DWARF 1 extensions */
	.debug_srcinfo  0 : { *(.debug_srcinfo) } :NONE
	.debug_sfnames  0 : { *(.debug_sfnames) } :NONE
	/* DWARF 1.1 and DWARF 2 */
	.debug_aranges  0 : { *(.debug_aranges) } :NONE
	.debug_pubnames 0 : { *(.debug_pubnames) } :NONE
	/* DWARF 2 */
	.debug_info     0 : { *(.debug_info .gnu.linkonce.wi.*) } :NONE
	.debug_abbrev   0 : { *(.debug_abbrev) } :NONE
	.debug_line     0 : { *(.debug_line .debug_line.* .debug_line_end) } :NONE
	.debug_frame    0 : { *(.debug_frame) } :NONE
	.debug_str      0 : { *(.debug_str) } :NONE
	.debug_loc      0 : { *(.debug_loc) } :NONE
	.debug_macinfo  0 : { *(.debug_macinfo) } :NONE
	/* SGI/MIPS DWARF 2 extensions */
	.debug_weaknames 0 : { *(.debug_weaknames) } :NONE
	.debug_funcnames 0 : { *(.debug_funcnames) } :NONE
	.debug_typenames 0 : { *(.debug_typenames) } :NONE
	.debug_varnames  0 : { *(.debug_varnames) } :NONE
	/* DWARF 3 */
	.debug_pubtypes 0 : { *(.debug_pubtypes) } :NONE
	.debug_ranges   0 : { *(.debug_ranges) } :NONE
	/* DWARF Extension.  */
	.debug_macro    0 : { *(.debug_macro) } :NONE
	.debug_addr     0 : { *(.debug_addr) } :NONE
	.ARM.attributes 0 : { KEEP (*(.ARM.attributes)) KEEP (*(.gnu.attributes)) } :NONE
	.note.gnu.arm.ident 0 : { KEEP (*(.note.gnu.arm.ident)) } :NONE
	/DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) *(.stack) }
}
