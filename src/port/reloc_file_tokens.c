/* The clips' file tokens.
 *
 * BattleShip names a file by the address of its &ll...FileID symbol, which on
 * the N64 the linker gives the file's number. Here a clip's symbol is an
 * address nothing lives at that holds the number of its asset
 * (nds/nds_file_token.h): NDS_FILE_TOKEN of its row's id. They were 1,721
 * variables of zeros, and tables of 17 KB to find an id by an address
 * (2026-12-22).
 *
 * An assignment in the assembler is the one way to give a symbol an address in
 * a C file; the function around it holds no code and is not linked. */
#include <nds/generated/nds_fighter_production.generated.h>
#include <nds/nds_file_token.h>
#include <ssb_types.h>

#define NDS_FILE_TOKEN_ROW(symbol_, id_, ...) \
    NDS_FILE_TOKEN_DEFINE(symbol_, id_)
#define NDS_FILE_TOKEN_DEFINE(symbol_, id_)                              \
    __asm__(".global " #symbol_ "\n\t.set " #symbol_ ", %c0" ::         \
            "i"(NDS_FILE_TOKEN(id_)));

/* Mario's and Fox's battle clips, one contiguous bank after the other. */
#define NDS_MARIO_BATTLE_ANIM_TOKENS(X) \
    X(llFTMarioAnimWaitFileID, 499u) \
    X(llFTMarioAnimWalk1FileID, 500u) \
    X(llFTMarioAnimWalk2FileID, 501u) \
    X(llFTMarioAnimWalk3FileID, 502u) \
    X(llFTMarioAnimWalkEndFileID, 503u) \
    X(llFTMarioAnimDashFileID, 504u) \
    X(llFTMarioAnimRunFileID, 505u) \
    X(llFTMarioAnimRunBrakeFileID, 506u) \
    X(llFTMarioAnimTurnFileID, 507u) \
    X(llFTMarioAnimTurnRunFileID, 508u) \
    X(llFTMarioAnimJumpFFileID, 509u) \
    X(llFTMarioAnimJumpBFileID, 510u) \
    X(llFTMarioAnimJumpAerialFFileID, 511u) \
    X(llFTMarioAnimJumpAerialBFileID, 512u) \
    X(llFTMarioAnimFallFileID, 513u) \
    X(llFTMarioAnimFallAerialFileID, 514u) \
    X(llFTMarioAnimCrouchFileID, 515u) \
    X(llFTMarioAnimCrouchIdleFileID, 516u) \
    X(llFTMarioAnimCrouchEndFileID, 517u) \
    X(llFTMarioAnimLandingAirXFileID, 518u) \
    X(llFTMarioAnimShieldDropFileID, 519u) \
    X(llFTMarioAnimTeeterFileID, 520u) \
    X(llFTMarioAnimTeeterstartFileID, 521u) \
    X(llFTMarioAnimSleepFileID, 522u) \
    X(llFTMarioAnimDamaged1FileID, 523u) \
    X(llFTMarioAnimDamaged2FileID, 524u) \
    X(llFTMarioAnimFalconDivePulledFileID, 525u) \
    X(llFTMarioAnimDamageX1FileID, 526u) \
    X(llFTMarioAnimDamageX2FileID, 527u) \
    X(llFTMarioAnimDamageX3FileID, 528u) \
    X(llFTMarioAnimDamaged3FileID, 529u) \
    X(llFTMarioAnimDamaged4FileID, 530u) \
    X(llFTMarioAnimDamaged5FileID, 531u) \
    X(llFTMarioAnimDamaged6FileID, 532u) \
    X(llFTMarioAnimDamageAirFileID, 533u) \
    X(llFTMarioAnimDamaged7FileID, 534u) \
    X(llFTMarioAnimDamageFlyX1FileID, 535u) \
    X(llFTMarioAnimDamageFlyX2FileID, 536u) \
    X(llFTMarioAnimDamage2FileID, 537u) \
    X(llFTMarioAnimShieldBreakFileID, 538u) \
    X(llFTMarioAnimDamageFlyTopFileID, 539u) \
    X(llFTMarioAnimDamagedFileID, 540u) \
    X(llFTMarioAnimFallSpecialFileID, 541u) \
    X(llFTMarioAnimCeilingBonkFileID, 542u) \
    X(llFTMarioAnimDownBounceDFileID, 543u) \
    X(llFTMarioAnimStunLandUFileID, 544u) \
    X(llFTMarioAnimDownStandDFileID, 545u) \
    X(llFTMarioAnimStunStartUFileID, 546u) \
    X(llFTMarioAnimTechFFileID, 547u) \
    X(llFTMarioAnimTechBFileID, 548u) \
    X(llFTMarioAnimDownForwardDFileID, 549u) \
    X(llFTMarioAnimDownForwardUFileID, 550u) \
    X(llFTMarioAnimDownBackDFileID, 551u) \
    X(llFTMarioAnimDownBackUFileID, 552u) \
    X(llFTMarioAnimDownAttackDFileID, 553u) \
    X(llFTMarioAnimDownAttackUFileID, 554u) \
    X(llFTMarioAnimTechFileID, 555u) \
    X(llFTMarioAnimClangRecoilFileID, 556u) \
    X(llFTMarioAnimShieldOnFileID, 557u) \
    X(llFTMarioAnimShieldOffFileID, 558u) \
    X(llFTMarioAnimRollFFileID, 559u) \
    X(llFTMarioAnimRollBFileID, 560u) \
    X(llFTMarioAnimCatchFileID, 561u) \
    X(llFTMarioAnimCatchPullFileID, 562u) \
    X(llFTMarioAnimThrowFFileID, 563u) \
    X(llFTMarioAnimThrowBFileID, 564u) \
    X(llFTMarioAnimEggLayPulledFileID, 565u) \
    X(llFTMarioAnimThrownDKPulledFileID, 566u) \
    X(llFTMarioAnimThrownMarioBrosFileID, 567u) \
    X(llFTMarioAnimThrownDKFileID, 568u) \
    X(llFTMarioAnimThrown2FileID, 569u) \
    X(llFTMarioAnimThrown1FileID, 570u) \
    X(llFTMarioAnimTauntFileID, 571u) \
    X(llFTMarioAnimCliffCatchFileID, 572u) \
    X(llFTMarioAnimCliffWaitFileID, 573u) \
    X(llFTMarioAnimCliffQuickFileID, 574u) \
    X(llFTMarioAnimCliffClimbQuick1FileID, 575u) \
    X(llFTMarioAnimCliffClimbQuick2FileID, 576u) \
    X(llFTMarioAnimCliffSlowFileID, 577u) \
    X(llFTMarioAnimCliffClimbSlow1FileID, 578u) \
    X(llFTMarioAnimCliffClimbSlow2FileID, 579u) \
    X(llFTMarioAnimCliffAttackQuick1FileID, 580u) \
    X(llFTMarioAnimCliffAttackQuick2FileID, 581u) \
    X(llFTMarioAnimCliffAttackSlow1FileID, 582u) \
    X(llFTMarioAnimCliffAttackSlow2FileID, 583u) \
    X(llFTMarioAnimCliffEscapeQuick1FileID, 584u) \
    X(llFTMarioAnimCliffEscapeQuick2FileID, 585u) \
    X(llFTMarioAnimCliffEscapeSlow1FileID, 586u) \
    X(llFTMarioAnimCliffEscapeSlow2FileID, 587u) \
    X(llFTMarioAnimLightItemPickupFileID, 588u) \
    X(llFTMarioAnimItemThrowSmashBFileID, 589u) \
    X(llFTMarioAnimItemThrowSmashUFileID, 590u) \
    X(llFTMarioAnimItemThrowSmashDFileID, 591u) \
    X(llFTMarioAnimItemThrowDashFileID, 592u) \
    X(llFTMarioAnimItemDropFileID, 593u) \
    X(llFTMarioAnimItemThrowAirSmashBFileID, 594u) \
    X(llFTMarioAnimItemThrowAirSmashUFileID, 595u) \
    X(llFTMarioAnimItemThrowAirSmashFFileID, 596u) \
    X(llFTMarioAnimHeavyItemPickupFileID, 597u) \
    X(llFTMarioAnimHeavyItemThrowSmashBFileID, 598u) \
    X(llFTMarioAnimStarRodNeutralFileID, 599u) \
    X(llFTMarioAnimStarRodTiltFileID, 600u) \
    X(llFTMarioAnimStarRodSmashFileID, 601u) \
    X(llFTMarioAnimStarRodDashFileID, 602u) \
    X(llFTMarioAnimHammerIdleFileID, 603u) \
    X(llFTMarioAnimHammerLandingFileID, 604u) \
    X(llFTMarioAnimFireFlowerShootFileID, 605u) \
    X(llFTMarioAnimJab1FileID, 606u) \
    X(llFTMarioAnimJab2FileID, 607u) \
    X(llFTMarioAnimJab3FileID, 608u) \
    X(llFTMarioAnimDashAttackFileID, 609u) \
    X(llFTMarioAnimFTiltHighFileID, 610u) \
    X(llFTMarioAnimFTiltFileID, 611u) \
    X(llFTMarioAnimFTiltLowFileID, 612u) \
    X(llFTMarioAnimUTiltFileID, 613u) \
    X(llFTMarioAnimDTiltFileID, 614u) \
    X(llFTMarioAnimFSmashHighFileID, 615u) \
    X(llFTMarioAnimFSmashMidHighFileID, 616u) \
    X(llFTMarioAnimFSmashFileID, 617u) \
    X(llFTMarioAnimFSmashMidLowFileID, 618u) \
    X(llFTMarioAnimFSmashLowFileID, 619u) \
    X(llFTMarioAnimUSmashFileID, 620u) \
    X(llFTMarioAnimDSmashFileID, 621u) \
    X(llFTMarioAnimAttackAirNFileID, 622u) \
    X(llFTMarioAnimAttackAirFFileID, 623u) \
    X(llFTMarioAnimAttackAirBFileID, 624u) \
    X(llFTMarioAnimAttackAirUFileID, 625u) \
    X(llFTMarioAnimAttackAirDFileID, 626u) \
    X(llFTMarioAnimLandingAirFFileID, 627u) \
    X(llFTMarioAnimLandingAirBFileID, 628u) \
    X(llFTMarioAnimLandingAirUFileID, 629u) \
    X(llFTMarioAnimEnterPipeFileID, 630u) \
    X(llFTMarioAnimExitPipeFileID, 631u) \
    X(llFTMarioAnimExitPipeWalkFileID, 632u) \
    X(llFTMarioAnimAppear1FileID, 633u) \
    X(llFTMarioAnimAppear2FileID, 634u) \
    X(llFTMarioAnimFireballGroundFileID, 635u) \
    X(llFTMarioAnimFireballAirFileID, 636u) \
    X(llFTMarioAnimSuperJumpPunchAirFileID, 637u) \
    X(llFTMarioAnimMarioTornadoGroundFileID, 638u) \
    X(llFTMarioAnimMarioTornadoAirFileID, 639u) \
    X(llFTMarioAnimDamageFileID, 640u) \
    X(llFTMarioAnimFireFlowerShootAirFileID, 641u)

#define NDS_FOX_BATTLE_ANIM_TOKENS(X) \
    X(llFTFoxAnimEggLayFileID, 642u) \
    X(llFTFoxAnimWalk1FileID, 643u) \
    X(llFTFoxAnimWalk2FileID, 644u) \
    X(llFTFoxAnimWalk3FileID, 645u) \
    X(llFTFoxAnimWalkEndFileID, 646u) \
    X(llFTFoxAnimDashFileID, 647u) \
    X(llFTFoxAnimRunFileID, 648u) \
    X(llFTFoxAnimRunBrakeFileID, 649u) \
    X(llFTFoxAnimTurnFileID, 650u) \
    X(llFTFoxAnimTurnRunFileID, 651u) \
    X(llFTFoxAnimJumpFFileID, 652u) \
    X(llFTFoxAnimJumpBFileID, 653u) \
    X(llFTFoxAnimJumpAerialFFileID, 654u) \
    X(llFTFoxAnimJumpAerialBFileID, 655u) \
    X(llFTFoxAnimFallFileID, 656u) \
    X(llFTFoxAnimFallAerialFileID, 657u) \
    X(llFTFoxAnimCrouchFileID, 658u) \
    X(llFTFoxAnimCrouchIdleFileID, 659u) \
    X(llFTFoxAnimCrouchEndFileID, 660u) \
    X(llFTFoxAnimLandingAirXFileID, 661u) \
    X(llFTFoxAnimShieldDropFileID, 662u) \
    X(llFTFoxAnimTeeterFileID, 663u) \
    X(llFTFoxAnimTeeterstartFileID, 664u) \
    X(llFTFoxAnimSleepFileID, 665u) \
    X(llFTFoxAnimDamaged1FileID, 666u) \
    X(llFTFoxAnimDamaged2FileID, 667u) \
    X(llFTFoxAnimFalconDivePulledFileID, 668u) \
    X(llFTFoxAnimDamageX1FileID, 669u) \
    X(llFTFoxAnimDamageX2FileID, 670u) \
    X(llFTFoxAnimDamageX3FileID, 671u) \
    X(llFTFoxAnimDamaged3FileID, 672u) \
    X(llFTFoxAnimDamaged4FileID, 673u) \
    X(llFTFoxAnimDamaged5FileID, 674u) \
    X(llFTFoxAnimDamaged6FileID, 675u) \
    X(llFTFoxAnimDamageAirFileID, 676u) \
    X(llFTFoxAnimDamaged7FileID, 677u) \
    X(llFTFoxAnimDamageFlyX1FileID, 678u) \
    X(llFTFoxAnimDamageFlyX2FileID, 679u) \
    X(llFTFoxAnimDamage2FileID, 680u) \
    X(llFTFoxAnimShieldBreakFileID, 681u) \
    X(llFTFoxAnimDamageFlyTopFileID, 682u) \
    X(llFTFoxAnimDamagedFileID, 683u) \
    X(llFTFoxAnimFallSpecialFileID, 684u) \
    X(llFTFoxAnimCeilingBonkFileID, 685u) \
    X(llFTFoxAnimStunLandDFileID, 686u) \
    X(llFTFoxAnimStunLandUFileID, 687u) \
    X(llFTFoxAnimStunStartDFileID, 688u) \
    X(llFTFoxAnimStunStartUFileID, 689u) \
    X(llFTFoxAnimTechFFileID, 690u) \
    X(llFTFoxAnimTechBFileID, 691u) \
    X(llFTFoxAnimDownForwardDFileID, 692u) \
    X(llFTFoxAnimDownForwardUFileID, 693u) \
    X(llFTFoxAnimDownBackDFileID, 694u) \
    X(llFTFoxAnimDownBackUFileID, 695u) \
    X(llFTFoxAnimDownAttackDFileID, 696u) \
    X(llFTFoxAnimDownAttackUFileID, 697u) \
    X(llFTFoxAnimTechFileID, 698u) \
    X(llFTFoxAnimClangRecoilFileID, 699u) \
    X(llFTFoxAnimShieldOnFileID, 700u) \
    X(llFTFoxAnimShieldOffFileID, 701u) \
    X(llFTFoxAnimRollFFileID, 702u) \
    X(llFTFoxAnimRollBFileID, 703u) \
    X(llFTFoxAnimCatchFileID, 704u) \
    X(llFTFoxAnimCatchPullFileID, 705u) \
    X(llFTFoxAnimThrowFFileID, 706u) \
    X(llFTFoxAnimThrowBFileID, 707u) \
    X(llFTFoxAnimEggLayPulledFileID, 708u) \
    X(llFTFoxAnimThrownDKPulledFileID, 709u) \
    X(llFTFoxAnimThrownMarioBrosFileID, 710u) \
    X(llFTFoxAnimThrownDKFileID, 711u) \
    X(llFTFoxAnimThrown2FileID, 712u) \
    X(llFTFoxAnimThrown1FileID, 713u) \
    X(llFTFoxAnimThrown3FileID, 714u) \
    X(llFTFoxAnimThrownFoxBFileID, 715u) \
    X(llFTFoxAnimTauntFileID, 716u) \
    X(llFTFoxAnimCliffCatchFileID, 717u) \
    X(llFTFoxAnimCliffWaitFileID, 718u) \
    X(llFTFoxAnimCliffQuickFileID, 719u) \
    X(llFTFoxAnimCliffClimbQuick1FileID, 720u) \
    X(llFTFoxAnimCliffClimbQuick2FileID, 721u) \
    X(llFTFoxAnimCliffSlowFileID, 722u) \
    X(llFTFoxAnimCliffClimbSlow1FileID, 723u) \
    X(llFTFoxAnimCliffClimbSlow2FileID, 724u) \
    X(llFTFoxAnimCliffAttackQuick1FileID, 725u) \
    X(llFTFoxAnimCliffAttackQuick2FileID, 726u) \
    X(llFTFoxAnimCliffAttackSlow1FileID, 727u) \
    X(llFTFoxAnimCliffAttackSlow2FileID, 728u) \
    X(llFTFoxAnimCliffEscapeQuick1FileID, 729u) \
    X(llFTFoxAnimCliffEscapeQuick2FileID, 730u) \
    X(llFTFoxAnimCliffEscapeSlow1FileID, 731u) \
    X(llFTFoxAnimCliffEscapeSlow2FileID, 732u) \
    X(llFTFoxAnimLightItemPickupFileID, 733u) \
    X(llFTFoxAnimItemThrowSmashBFileID, 734u) \
    X(llFTFoxAnimItemThrowSmashUFileID, 735u) \
    X(llFTFoxAnimItemThrowSmashDFileID, 736u) \
    X(llFTFoxAnimItemThrowDashFileID, 737u) \
    X(llFTFoxAnimItemDropFileID, 738u) \
    X(llFTFoxAnimItemThrowAirSmashBFileID, 739u) \
    X(llFTFoxAnimItemThrowAirSmashUFileID, 740u) \
    X(llFTFoxAnimItemThrowAirSmashFFileID, 741u) \
    X(llFTFoxAnimHeavyItemPickupFileID, 742u) \
    X(llFTFoxAnimHeavyItemThrowSmashBFileID, 743u) \
    X(llFTFoxAnimStarRodNeutralFileID, 744u) \
    X(llFTFoxAnimStarRodTiltFileID, 745u) \
    X(llFTFoxAnimStarRodSmashFileID, 746u) \
    X(llFTFoxAnimStarRodDashFileID, 747u) \
    X(llFTFoxAnimHammerIdleFileID, 748u) \
    X(llFTFoxAnimHammerLandingFileID, 749u) \
    X(llFTFoxAnimFireFlowerShootFileID, 750u) \
    X(llFTFoxAnimJab1FileID, 751u) \
    X(llFTFoxAnimJab2FileID, 752u) \
    X(llFTFoxAnimJabLoopStartFileID, 753u) \
    X(llFTFoxAnimJabLoopFileID, 754u) \
    X(llFTFoxAnimJabLoopEndFileID, 755u) \
    X(llFTFoxAnimDashAttackFileID, 756u) \
    X(llFTFoxAnimFTiltHighFileID, 757u) \
    X(llFTFoxAnimFTiltMidHighFileID, 758u) \
    X(llFTFoxAnimFTiltFileID, 759u) \
    X(llFTFoxAnimFTiltMidLowFileID, 760u) \
    X(llFTFoxAnimFTiltLowFileID, 761u) \
    X(llFTFoxAnimUTiltFileID, 762u) \
    X(llFTFoxAnimDTiltFileID, 763u) \
    X(llFTFoxAnimFSmashFileID, 764u) \
    X(llFTFoxAnimUSmashFileID, 765u) \
    X(llFTFoxAnimDSmashFileID, 766u) \
    X(llFTFoxAnimAttackAirNFileID, 767u) \
    X(llFTFoxAnimAttackAirFFileID, 768u) \
    X(llFTFoxAnimAttackAirBFileID, 769u) \
    X(llFTFoxAnimAttackAirUFileID, 770u) \
    X(llFTFoxAnimAttackAirDFileID, 771u) \
    X(llFTFoxAnimLandingAirFFileID, 772u) \
    X(llFTFoxAnimLandingAirBFileID, 773u) \
    X(llFTFoxAnimEnterPipeFileID, 774u) \
    X(llFTFoxAnimExitPipeFileID, 775u) \
    X(llFTFoxAnimExitPipeWalkFileID, 776u) \
    X(llFTFoxAnimAppearFileID, 777u) \
    X(llFTFoxAnimArwingFileID, 778u) \
    X(llFTFoxAnimLaserFileID, 779u) \
    X(llFTFoxAnimLaserAerialFileID, 780u) \
    X(llFTFoxAnimFireFoxStartGroundFileID, 781u) \
    X(llFTFoxAnimReadyingFireFoxGroundFileID, 782u) \
    X(llFTFoxAnimFireFoxGroundFileID, 783u) \
    X(llFTFoxAnimFireFoxEndGroundFileID, 784u) \
    X(llFTFoxAnimFireFoxStartAerialFileID, 785u) \
    X(llFTFoxAnimReadyingFireFoxAirFileID, 786u) \
    X(llFTFoxAnimFireFoxAirFileID, 787u) \
    X(llFTFoxAnimFireFoxEndAirFileID, 788u) \
    X(llFTFoxAnimLandingWhileFireFoxAirFileID, 789u) \
    X(llFTFoxAnimShineStartFileID, 790u) \
    X(llFTFoxAnimSwitchDirectionShineFileID, 791u) \
    X(llFTFoxAnimReflectingFileID, 792u) \
    X(llFTFoxAnimShineFileID, 793u) \
    X(llFTFoxAnimShireStartAirFileID, 794u) \
    X(llFTFoxAnimSwitchDirectionShineAirFileID, 795u) \
    X(llFTFoxAnimUnknownFileID, 796u) \
    X(llFTFoxAnimShineAirEndFileID, 797u) \
    X(llFTFoxAnimDamageFileID, 798u) \
    X(llFTFoxAnimFireFlowerShootAirFileID, 799u)

void ndsFileTokens(void)
{
    NDS_MARIO_BATTLE_ANIM_TOKENS(NDS_FILE_TOKEN_DEFINE)
    NDS_FOX_BATTLE_ANIM_TOKENS(NDS_FILE_TOKEN_DEFINE)
    NDS_LUIGI_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_LUIGI_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_DONKEY_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_DONKEY_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_CAPTAIN_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_CAPTAIN_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_SAMUS_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_SAMUS_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_LINK_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_LINK_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_PIKACHU_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_PIKACHU_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_YOSHI_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_YOSHI_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_NESS_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_NESS_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_PURIN_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_PURIN_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_KIRBY_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_KIRBY_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_MARIOFOX_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_LUIGI_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_DONKEY_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_CAPTAIN_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_SAMUS_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_LINK_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_PIKACHU_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_YOSHI_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_NESS_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_PURIN_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_KIRBY_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_1P_DEMO_ANIM_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
    NDS_1P_BOSS_AOBJ32_ASSET_ROWS(NDS_FILE_TOKEN_ROW)
}
