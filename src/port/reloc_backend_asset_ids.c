/* Relocation asset loading, file IDs to assets: the fighter manager's extern bits,
 * the per-fighter animation file IDs, the token-to-asset chain, loaded ranges and
 * the status buffers. A slice of reloc_backend.c. */

static u32 ndsRelocFileID(const void *file_id)
{
    return (u32)(uintptr_t)file_id;
}

extern size_t ndsBattleShipCSSSelectedFigatreeSize(const void *file_id);
extern void *ndsBattleShipLoadCSSSelectedFigatree(const void *file_id,
                                                  void *heap);
extern sb32 ndsBattleShipIsCSSSelectedFigatreeJoint(const void *ptr);

static u32 ndsFighterManagerExternBit(u32 token)
{
    if (token == ndsRelocFileID(&llFTManagerCommonFileID))
    {
        return NDS_FIGHTER_MANAGER_EXTERN_COMMON;
    }
    if (token == ndsRelocFileID(&llFTCommonMovesetFileID))
    {
        return NDS_FIGHTER_MANAGER_EXTERN_COMMON_MOVESET;
    }
    if (token == ndsRelocFileID(&llMarioMainFileID))
    {
        return NDS_FIGHTER_MANAGER_EXTERN_MARIO_MAIN;
    }
    if (token == ndsRelocFileID(&llFoxMainFileID))
    {
        return NDS_FIGHTER_MANAGER_EXTERN_FOX_MAIN;
    }
    return 0u;
}

static u32 ndsFighterManagerStatusBit(u32 token)
{
    if (token == ndsRelocFileID(&llMarioMainMotionFileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_MARIO_MAINMOTION;
    }
    if (token == ndsRelocFileID(&llMarioModelFileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_MARIO_MODEL;
    }
    if (token == ndsRelocFileID(&llMarioShieldPoseFileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_MARIO_SHIELD;
    }
    if (token == ndsRelocFileID(&llMarioSpecial1FileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_MARIO_SPECIAL1;
    }
    if (token == ndsRelocFileID(&llMarioSpecial2FileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_MARIO_SPECIAL2;
    }
    if (token == ndsRelocFileID(&llMarioSpecial3FileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_MARIO_SPECIAL3;
    }
    if (token == ndsRelocFileID(&llFoxMainMotionFileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_FOX_MAINMOTION;
    }
    if (token == ndsRelocFileID(&llFoxModelFileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_FOX_MODEL;
    }
    if (token == ndsRelocFileID(&llFoxShieldPoseFileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_FOX_SHIELD;
    }
    if (token == ndsRelocFileID(&llFoxSpecial1FileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_FOX_SPECIAL1;
    }
    if (token == ndsRelocFileID(&llFoxSpecial2FileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_FOX_SPECIAL2;
    }
    if (token == ndsRelocFileID(&llFoxSpecial3FileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_FOX_SPECIAL3;
    }
    if (token == ndsRelocFileID(&llFoxSpecial4FileID))
    {
        return NDS_FIGHTER_MANAGER_STATUS_FOX_SPECIAL4;
    }
    return 0u;
}

NDS_COLD static void ndsFighterManagerRefreshProof(void)
{
    u32 mask = 0u;

    mask |= 1u << 0;
    if ((gNdsFighterManagerExternMask &
         NDS_FIGHTER_MANAGER_EXTERN_REQUIRED_MASK) ==
        NDS_FIGHTER_MANAGER_EXTERN_REQUIRED_MASK)
    {
        mask |= 1u << 1;
    }
    if ((gNdsFighterManagerStatusBufferMask &
         NDS_FIGHTER_MANAGER_STATUS_REQUIRED_MASK) ==
        NDS_FIGHTER_MANAGER_STATUS_REQUIRED_MASK)
    {
        mask |= 1u << 2;
    }
    gNdsFighterManagerFigatreeHeapSize = (u32)gFTManagerFigatreeHeapSize;
    if (gNdsFighterManagerFigatreeHeapSize != 0u)
    {
        mask |= 1u << 3;
    }
    if ((gNdsFighterManagerFighterMask & 0x3u) == 0x3u)
    {
        mask |= 1u << 4;
    }
    if ((gNdsFighterManagerDataMask & 0x3u) == 0x3u)
    {
        mask |= 1u << 5;
    }
    if (((gNdsFighterManagerWaitMask | gNdsFighterManagerEntryMask) & 0x3u) ==
        0x3u)
    {
        mask |= 1u << 6;
    }
    if (gNdsFighterManagerStatusBufferHitCount >= 13u)
    {
        mask |= 1u << 7;
    }

    gNdsFighterManagerMask = mask;
    if ((mask & 0xffu) == 0xffu)
    {
        gNdsFighterManagerResult = NDS_FIGHTER_MANAGER_PASS;
    }
}

static void ndsFighterManagerRecordExternToken(u32 token, const void *file)
{
    u32 bit;

    if (file == NULL)
    {
        return;
    }
    bit = ndsFighterManagerExternBit(token);
    if (bit != 0u)
    {
        gNdsFighterManagerExternMask |= bit;
        ndsFighterManagerRefreshProof();
    }
}

static void ndsFighterManagerRecordStatusToken(u32 token, const void *file)
{
    u32 bit;

    if (file == NULL)
    {
        return;
    }
    bit = ndsFighterManagerStatusBit(token);
    if (bit != 0u)
    {
        gNdsFighterManagerStatusBufferMask |= bit;
        gNdsFighterManagerStatusBufferHitCount++;
        ndsFighterManagerRefreshProof();
    }
}

static u32 ndsFloatBits(f32 value)
{
    union {
        f32 f;
        u32 u;
    } bits;

    bits.f = value;
    return bits.u;
}


static u32 ndsPupupuStageAssetBit(u32 asset_id)
{
    if (asset_id == NDS_RELOC_ASSET_GR_PUPUPU_MAP) return 1u << 0;
    if (asset_id == NDS_RELOC_ASSET_STAGE_DREAM_LAND) return 1u << 1;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_103) return 1u << 2;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_104) return 1u << 3;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_152) return 1u << 4;
    return 0;
}

/* P2-4. Dream Land has had per-asset fixup counters since P1 and they are
 * what proves its reloc tree resolved; the two opt-in stages have none,
 * which is exactly why neither has ever been accepted on a ROM. One helper
 * covers both rather than one per stage, so the six still to come add a line
 * each. The bit numbering is stable: a mask read off a running build names
 * which files were fixed up. */
NDS_COLD static u32 ndsOptInStageAssetBit(u32 asset_id)
{
    if (asset_id == NDS_RELOC_ASSET_GR_YOSTER_MAP) return 1u << 0;
    if (asset_id == NDS_RELOC_ASSET_STAGE_YOSHI) return 1u << 1;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_111) return 1u << 2;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_110) return 1u << 26;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_154) return 1u << 3;
    if (asset_id == NDS_RELOC_ASSET_GR_CASTLE_MAP) return 1u << 4;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_106) return 1u << 5;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_156) return 1u << 6;
    if (asset_id == NDS_RELOC_ASSET_GR_JUNGLE_MAP) return 1u << 7;
    if (asset_id == NDS_RELOC_ASSET_STAGE_JUNGLE) return 1u << 8;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_108) return 1u << 9;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_158) return 1u << 10;
    if (asset_id == NDS_RELOC_ASSET_GR_ZEBES_MAP) return 1u << 11;
    if (asset_id == NDS_RELOC_ASSET_STAGE_ZEBES) return 1u << 12;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_105) return 1u << 13;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_157) return 1u << 14;
    if (asset_id == NDS_RELOC_ASSET_GR_YAMABUKI_MAP) return 1u << 15;
    if (asset_id == NDS_RELOC_ASSET_STAGE_POKEMON) return 1u << 16;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_112) return 1u << 17;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_159) return 1u << 18;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_160) return 1u << 19;
    if (asset_id == NDS_RELOC_ASSET_STAGE_HYRULE_WALLPAPER) return 1u << 20;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_107) return 1u << 21;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_155) return 1u << 22;
    if (asset_id == NDS_RELOC_ASSET_GR_SECTOR_MAP) return 1u << 23;
    if (asset_id == NDS_RELOC_ASSET_STAGE_SECTOR) return 1u << 24;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_153) return 1u << 25;
    return 0;
}

__attribute__((used)) volatile u32 gNdsStageOptInExternalFixupCount;
__attribute__((used)) volatile u32 gNdsStageOptInExternalFixupFailCount;
__attribute__((used)) volatile u32 gNdsStageOptInAssetMask;
__attribute__((used)) volatile u32 gNdsStageOptInDependencyMask;

static u32 ndsFighterMarioFoxAssetBit(u32 asset_id)
{
    if (asset_id == NDS_RELOC_ASSET_FT_MANAGER_COMMON) return 1u << 0;
    if (asset_id == NDS_RELOC_ASSET_MARIO_MAIN_MOTION) return 1u << 1;
    if (asset_id == NDS_RELOC_ASSET_MARIO_MAIN) return 1u << 2;
    if (asset_id == NDS_RELOC_ASSET_MARIO_SPECIAL1) return 1u << 3;
    if (asset_id == NDS_RELOC_ASSET_MARIO_MODEL) return 1u << 4;
    if (asset_id == NDS_RELOC_ASSET_MARIO_SPECIAL3) return 1u << 5;
    if (asset_id == NDS_RELOC_ASSET_MARIO_SHIELD_POSE) return 1u << 6;
    if (asset_id == NDS_RELOC_ASSET_MARIO_SPECIAL2) return 1u << 7;
    if (asset_id == NDS_RELOC_ASSET_FOX_SPECIAL3) return 1u << 8;
    if (asset_id == NDS_RELOC_ASSET_FOX_MAIN_MOTION) return 1u << 9;
    if (asset_id == NDS_RELOC_ASSET_FOX_MAIN) return 1u << 10;
    if (asset_id == NDS_RELOC_ASSET_FOX_SPECIAL1) return 1u << 11;
    if (asset_id == NDS_RELOC_ASSET_FOX_MODEL) return 1u << 12;
    if (asset_id == NDS_RELOC_ASSET_FOX_SHIELD_POSE) return 1u << 13;
    if (asset_id == NDS_RELOC_ASSET_FOX_SPECIAL4) return 1u << 14;
    if (asset_id == NDS_RELOC_ASSET_FOX_SPECIAL2) return 1u << 15;
    return 0;
}

static u32 ndsFighterMarioFoxDependencyBit(u32 asset_id)
{
    if (ndsFighterMarioFoxAssetBit(asset_id) != 0u)
    {
        return ndsFighterMarioFoxAssetBit(asset_id);
    }
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_201) return 1u << 16;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_299) return 1u << 17;
    if (asset_id == NDS_RELOC_ASSET_MISC_DATA_315) return 1u << 18;
    if (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_109) return 1u << 19;
    return 0;
}

NDS_COLD static void ndsRelocRecordExternalFixupSuccess(u32 source_asset_id,
                                               u32 dep_asset_id)
{
    if (ndsPupupuStageAssetBit(source_asset_id) != 0u)
    {
        NDS_DIAG(gNdsStagePupupuExternalFixupCount++);
        gNdsStagePupupuRelocDependencyMask |=
            ndsPupupuStageAssetBit(dep_asset_id);
    }
    if (ndsFighterMarioFoxAssetBit(source_asset_id) != 0u)
    {
        NDS_DIAG(gNdsFighterMarioFoxExternalFixupCount++);
        gNdsFighterMarioFoxRelocDependencyMask |=
            ndsFighterMarioFoxDependencyBit(dep_asset_id);
    }
    if (ndsOptInStageAssetBit(source_asset_id) != 0u)
    {
        gNdsStageOptInExternalFixupCount++;
        gNdsStageOptInAssetMask |= ndsOptInStageAssetBit(source_asset_id);
        gNdsStageOptInDependencyMask |= ndsOptInStageAssetBit(dep_asset_id);
    }
}

/* Every external fixup failure, not only the stage's and Mario/Fox's.
 * The two subsystem counters below were the ONLY record, so a fighter
 * outside them could fail every cross-file pointer in silence and present
 * as a data abort three frames away (P2-3f50, Purin, 2026-09-02). */
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailCount;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailFirstAsset;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailFirstDep;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailLastAsset;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailIndex;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailSlot;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailDeclared;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailDataSize;
/* P2-3f48. lbRelocGetFileSize's sizeof(Sprite) fallback, named. */
__attribute__((used)) volatile u32 gNdsRelocFileSizeFallbackCount;
__attribute__((used)) volatile u32 gNdsRelocFileSizeFallbackToken;
__attribute__((used)) volatile u32 gNdsRelocFileSizeFallbackAsset;
__attribute__((used)) volatile u32 gNdsRelocFileSizeFallbackStatusHit;
__attribute__((used)) volatile u32 gNdsRelocFileSizeFallbackStatusCount;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailFirstLR;
__attribute__((used)) volatile u32 gNdsRelocExternalFixupFailLastLR;
/* P2-4. A dependency whose token no row resolves, named at the point the
 * resolver gives up rather than inferred from the parent afterwards. */
__attribute__((used)) volatile u32 gNdsRelocUnresolvedDepCount;
__attribute__((used)) volatile u32 gNdsRelocUnresolvedDepToken;
__attribute__((used)) volatile u32 gNdsRelocUnresolvedDepParent;

static __attribute__((noinline)) void ndsRelocRecordExternalFixupFail(
    u32 source_asset_id)
{
    u32 caller_lr = (u32)(uintptr_t)__builtin_return_address(0);

    if (gNdsRelocExternalFixupFailCount == 0u)
    {
        gNdsRelocExternalFixupFailFirstAsset = source_asset_id;
        gNdsRelocExternalFixupFailFirstLR = caller_lr;
    }
    gNdsRelocExternalFixupFailLastLR = caller_lr;
    /* THE GDB STUB READS MAIN RAM BEHIND THE ARM9 DATA CACHE. A witness the
     * CPU wrote moments ago is still a dirty line, so the probe reads its old
     * value -- which for a fresh counter is zero, i.e. "this never happened".
     * That cost a whole round here: three new site counters all read 0 while
     * the failure count read 1, and the zeroes were taken as evidence that the
     * site was none of them, when in fact the caller address published beside
     * them named one of those very sites. `probe-arena-overflow.ps1` documents
     * the same trap for the malloc-halt globals. This path runs once per
     * failed fixup and never in a healthy boot, so flushing here is free. */
    DC_FlushAll();
    gNdsRelocExternalFixupFailCount++;
    gNdsRelocExternalFixupFailLastAsset = source_asset_id;
    if (ndsPupupuStageAssetBit(source_asset_id) != 0u)
    {
        gNdsStagePupupuExternalFixupFailCount++;
    }
    if (ndsFighterMarioFoxAssetBit(source_asset_id) != 0u)
    {
        gNdsFighterMarioFoxExternalFixupFailCount++;
    }
    if (ndsOptInStageAssetBit(source_asset_id) != 0u)
    {
        gNdsStageOptInExternalFixupFailCount++;
    }
}

static u32 ndsRelocReadBe32(const void *addr)
{
    const u8 *bytes = addr;

    return ((u32)bytes[0] << 24) |
           ((u32)bytes[1] << 16) |
           ((u32)bytes[2] << 8) |
           (u32)bytes[3];
}

/* Task 85. memcpy(&value, addr, 4) is the portable way to read a possibly
 * unaligned word, and on most targets the compiler turns it into one load. It
 * cannot here: the ARM946E-S has no unaligned-access support, so GCC must emit
 * a real call that handles the misaligned case byte by byte.
 *
 * Task 85 measured the result -- 51% of every memcpy call in the frame moves 2
 * or 4 bytes, and at ~70 ticks of call overhead each that is around 30,000
 * ticks/frame spent almost entirely on function-call machinery.
 *
 * The aligned test below is two instructions and the fallback keeps the exact
 * original behaviour, so this needs no proof about where these pointers come
 * from. That matters more than it looks: an unaligned LDR on this core does not
 * fault, it rotates, so a wrong alignment assumption would corrupt silently
 * rather than crash. */
static u32 ndsRelocReadNative32(const void *addr)
{
    u32 value;

    if ((((uintptr_t)addr) & 3u) == 0u)
    {
        return *(const u32 *)addr;
    }
    memcpy(&value, addr, sizeof(value));
    return value;
}

static void ndsRelocWriteNative32(void *addr, u32 value)
{
    if ((((uintptr_t)addr) & 3u) == 0u)
    {
        *(u32 *)addr = value;
        return;
    }
    memcpy(addr, &value, sizeof(value));
}

/* The bytes of `count` words turned round in place: every file from the N64
 * goes through here, some 600 KB of them while a match loads. Four words at a
 * time, so that a cache line comes and goes in bursts. */
static __attribute__((noinline))
#if defined(__arm__)
__attribute__((target("arm")))
#endif
void ndsRelocReverseWords(void *data, u32 count)
{
    u8 *at = data;

#if defined(__arm__)
    if ((((uintptr_t)at) & 3u) == 0u)
    {
        for (; count >= 4u; count -= 4u)
        {
            __asm__ volatile(
                "ldmia %0, {r3, r4, r5, r6}\n\t"
                "eor   ip, r3, r3, ror #16\n\t"
                "bic   ip, ip, #0x00ff0000\n\t"
                "mov   r3, r3, ror #8\n\t"
                "eor   r3, r3, ip, lsr #8\n\t"
                "eor   ip, r4, r4, ror #16\n\t"
                "bic   ip, ip, #0x00ff0000\n\t"
                "mov   r4, r4, ror #8\n\t"
                "eor   r4, r4, ip, lsr #8\n\t"
                "eor   ip, r5, r5, ror #16\n\t"
                "bic   ip, ip, #0x00ff0000\n\t"
                "mov   r5, r5, ror #8\n\t"
                "eor   r5, r5, ip, lsr #8\n\t"
                "eor   ip, r6, r6, ror #16\n\t"
                "bic   ip, ip, #0x00ff0000\n\t"
                "mov   r6, r6, ror #8\n\t"
                "eor   r6, r6, ip, lsr #8\n\t"
                "stmia %0!, {r3, r4, r5, r6}"
                : "+r"(at) : : "r3", "r4", "r5", "r6", "ip", "memory");
        }
    }
#endif
    for (; count != 0u; count--, at += sizeof(u32))
    {
        ndsRelocWriteNative32(at, ndsRelocReadBe32(at));
    }
}

static void ndsRelocWriteNativePointer(void *addr, void *target)
{
    ndsRelocWriteNative32(addr, (u32)(uintptr_t)target);
}

static s32 ndsRelocIsMarioFoxAnimID(u32 asset_id)
{
    return (((asset_id >= NDS_RELOC_ASSET_MARIO_ANIM_WAIT) &&
             (asset_id <= NDS_RELOC_ASSET_MARIO_ANIM_FIRE_FLOWER_AIR)) ||
            ((asset_id >= NDS_RELOC_ASSET_FOX_ANIM_FIRST) &&
             (asset_id <= NDS_RELOC_ASSET_FOX_ANIM_LAST))) ?
        TRUE :
        FALSE;
}

/* VS Results demo poses (BUGS.md R02/R03/K06), and this is the only route that
 * can make them load.
 *
 * `mnVSResultsSetFighterStatus` gives every present fighter a demo status, and
 * `ftMainSetStatus` maps it through an identity table, so `status - 0x10000` IS
 * the `dFT<Kind>SubMotionDescs` row: Win1/Win2/Win3 are rows 1/2/3 and DemoLose
 * -- which No Contest gives EVERYONE -- is row 5. Those rows name Win/Claps
 * animations that live under `reloc_submotions/`, and nothing in any fighter's
 * motion or extern-table closure reaches that directory, so the build staged
 * none of them and no resolver answered their tokens.
 *
 * THE FAILURE WAS SILENT, which is why it survived as three separate bug rows.
 * ftmain.c does
 *
 *     lbRelocGetForceExternHeapFile(motion_desc->anim_file_id, fp->figatree_heap);
 *     fp->figatree = fp->figatree_heap;
 *
 * -- the assignment is unconditional and the return value is discarded. On an
 * unmappable token `lbRelocGetExternHeapFile` returns the heap untouched, so
 * the fighter bound whatever figatree the heap still held: his last battle
 * motion. No decline, no reject, no halt. Only row 0 resolved, which is exactly
 * why every fighter stood in his row-0 pose (Mario `Wait`, Kirby and nine
 * others `EggLay`).
 *
 * Three of these files belong to Mario and Fox, the always-compiled pair without
 * an `NDS_<KIND>` flag (Mario's Claps serves Luigi's DemoLose too), and their
 * numbers lie apart from every battle bank's, so they have a list of their
 * own. */
/* No row's number is less (the build stops at one that is). */
#define NDS_RELOC_DEMO_ANIM_FIRST 357u
#define NDS_RELOC_DEMO_ANIM_TOKEN_ROW(symbol_, id_, path_)               \
    (u16)((id_) + (0u * sizeof(char[((id_) >= NDS_RELOC_DEMO_ANIM_FIRST) \
                                        ? 1 : -1]))),
static const u16 sNdsRelocDemoAnimTokens[] =
{
    NDS_MARIOFOX_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
#if NDS_LUIGI
    NDS_LUIGI_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
#endif
#if NDS_DONKEY
    NDS_DONKEY_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
#endif
#if NDS_CAPTAIN
    NDS_CAPTAIN_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
#endif
    NDS_SAMUS_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
#if NDS_LINK
    NDS_LINK_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
#endif
    NDS_PIKACHU_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
    NDS_YOSHI_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
    NDS_NESS_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
    NDS_PURIN_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
    NDS_KIRBY_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
    /* The 1P scenes' rows: the intro's IntroL/IntroR poses (rows 13/14) and
     * the figure's DollFall/DollRevival (rows 9/10). Unresolved, every intro
     * fighter replayed his DemoNull Wait from the figatree heap and every
     * team member stood on the formation origin. */
#if NDS_1P_GAME
    NDS_1P_DEMO_ANIM_ASSET_ROWS(NDS_RELOC_DEMO_ANIM_TOKEN_ROW)
#endif
#undef NDS_RELOC_DEMO_ANIM_TOKEN_ROW
};

#define NDS_RELOC_DEMO_ANIM_TOKEN_COUNT \
    (sizeof(sNdsRelocDemoAnimTokens) / sizeof(sNdsRelocDemoAnimTokens[0]))

/* A row's number, which is also what its symbol's token holds
 * (nds/nds_file_token.h). */
static u32 ndsRelocDemoAnimAssetIDForToken(u32 token)
{
    u32 i;

    if (token < NDS_RELOC_DEMO_ANIM_FIRST)
    {
        return NDS_RELOC_ASSET_INVALID;
    }
    for (i = 0u; i < NDS_RELOC_DEMO_ANIM_TOKEN_COUNT; i++)
    {
        if (token == (u32)sNdsRelocDemoAnimTokens[i])
        {
            return token;
        }
    }
    return NDS_RELOC_ASSET_INVALID;
}

/* A demo pose file is a figatree like any other battle animation, so it must
 * answer the fighter-animation predicate too: that is what runs the AObj16
 * header normalizer and gives the file fighter scratch-heap lifetime. Without
 * it the file would load and then be parsed as the wrong kind. */
static s32 ndsRelocIsDemoAnimID(u32 asset_id)
{
    return (ndsRelocDemoAnimAssetIDForToken(asset_id) != NDS_RELOC_ASSET_INVALID)
        ? TRUE : FALSE;
}

/* P2-3 widens the generic fighter-animation ownership without widening P2-2's
 * Mario/Fox diagnostics.  In particular, K0 and the old 301-id R2-04 census
 * intentionally keep their original two-fighter universe; callers that care
 * about parser type, scratch-heap lifetime or relocation ownership use this
 * predicate instead. */
static u32 ndsRelocFighterAnimAssetIDForToken(u32 token);
static s32 ndsRelocIsFighterAnimID(u32 asset_id)
{
    return ((ndsRelocIsMarioFoxAnimID(asset_id) != FALSE) ||
            (ndsRelocFighterAnimAssetIDForToken(asset_id) !=
             NDS_RELOC_ASSET_INVALID) ||
            (ndsP4IsFighterAnim(asset_id) != FALSE) ||
            (ndsRelocIsDemoAnimID(asset_id) != FALSE)) ? TRUE : FALSE;
}

/* The clips of the fighters that have a bank of their own: a number in one is
 * its own answer. */
static u32 ndsRelocFighterAnimAssetIDForToken(u32 token)
{
    if (NDS_FILE_TOKEN_HOLDS(token))
    {
        token = NDS_FILE_TOKEN_NUMBER(token);
    }
#if NDS_LUIGI
    if ((token >= NDS_LUIGI_ANIM_FIRST) &&
        (token <= NDS_LUIGI_ANIM_LAST))
    {
        return token;
    }
#endif
#if NDS_DONKEY
    if ((token >= NDS_DONKEY_ANIM_FIRST) &&
        (token <= NDS_DONKEY_ANIM_LAST))
    {
        return token;
    }
#endif
#if NDS_CAPTAIN
    if ((token >= NDS_CAPTAIN_ANIM_FIRST) &&
        (token <= NDS_CAPTAIN_ANIM_LAST))
    {
        return token;
    }
#endif
    if ((token >= NDS_SAMUS_ANIM_FIRST) &&
        (token <= NDS_SAMUS_ANIM_LAST))
    {
        return token;
    }
#if NDS_LINK
    if ((token >= NDS_LINK_ANIM_FIRST) &&
        (token <= NDS_LINK_ANIM_LAST))
    {
        return token;
    }
#endif
    if ((token >= NDS_PIKACHU_ANIM_FIRST) &&
        (token <= NDS_PIKACHU_ANIM_LAST))
    {
        return token;
    }
    if ((token >= NDS_YOSHI_ANIM_FIRST) &&
        (token <= NDS_YOSHI_ANIM_LAST))
    {
        return token;
    }
    if ((token >= NDS_NESS_ANIM_FIRST) &&
        (token <= NDS_NESS_ANIM_LAST))
    {
        return token;
    }
    if ((token >= NDS_PURIN_ANIM_FIRST) &&
        (token <= NDS_PURIN_ANIM_LAST))
    {
        return token;
    }
    if ((token >= NDS_KIRBY_ANIM_FIRST) &&
        (token <= NDS_KIRBY_ANIM_LAST))
    {
        return token;
    }
    /* The files a fighter borrows are another's own (Purin's 77 are Kirby's,
     * Kirby's 2 are Purin's, and those two are always built in). */
    return NDS_RELOC_ASSET_INVALID;
}

/* An asset's id in 16 bits. The stages' wallpapers are their file's number and
 * 0x10000 (nds/nds_reloc_assets.h); every other id is the number itself. */
#define NDS_RELOC_FILE_PACK(id_) \
    (u16)(((id_) & 0x7fffu) | ((((id_) >> 16) != 0u) ? 0x8000u : 0u))
#define NDS_RELOC_FILE_ID(packed_) \
    (((packed_) & 0x7fffu) | ((((packed_) & 0x8000u) != 0u) ? 0x10000u : 0u))

#define NDS_RELOC_FILE_SYMBOL(symbol_, id_) &symbol_,
#define NDS_RELOC_FILE_NUMBER(id_)
#define NDS_RELOC_FILE_BOTH(symbol_, id_) &symbol_,
static const uintptr_t *const sNdsRelocFileSymbols[] =
{
#include "reloc_backend_file_rows.inc"
};
#undef NDS_RELOC_FILE_SYMBOL
#undef NDS_RELOC_FILE_BOTH
#define NDS_RELOC_FILE_SYMBOL(symbol_, id_) NDS_RELOC_FILE_PACK(id_),
#define NDS_RELOC_FILE_BOTH(symbol_, id_) NDS_RELOC_FILE_PACK(id_),
static const u16 sNdsRelocFileSymbolIDs[] =
{
#include "reloc_backend_file_rows.inc"
};
#undef NDS_RELOC_FILE_SYMBOL
#undef NDS_RELOC_FILE_NUMBER
#define NDS_RELOC_FILE_SYMBOL(symbol_, id_)
#define NDS_RELOC_FILE_NUMBER(id_) NDS_RELOC_FILE_PACK(id_),
static const u16 sNdsRelocFileNumbers[] =
{
#include "reloc_backend_file_rows.inc"
};
#undef NDS_RELOC_FILE_SYMBOL
#undef NDS_RELOC_FILE_NUMBER
#undef NDS_RELOC_FILE_BOTH

static u32 ndsRelocAssetIDForTokenChain(u32 token)
{
    u32 i;

    if (NDS_FILE_TOKEN_HOLDS(token))
    {
        token = NDS_FILE_TOKEN_NUMBER(token);
    }
    /* A P4 numeric donor id lies past the source's own, which end at 0x853
     * (include/nds/nds_p4.h). A clip is one of its content's files; the search
     * for it is kept for the fetch, which asks it again, and the one for the
     * path was 2-10K ticks of the tick that changes the action (2026-12-22). */
    if ((token >= 0x854u) && (token < 0x10000u))
    {
        return ((ndsP4IsFighterAnim(token) != FALSE) ||
                (ndsP4RelocAssetPath(token) != NULL)) ?
            token : NDS_RELOC_ASSET_INVALID;
    }
    if (token >= 0x10000u)
    {
        for (i = 0u; i < ARRAY_COUNT(sNdsRelocFileSymbols); i++)
        {
            if (token == ndsRelocFileID(sNdsRelocFileSymbols[i]))
            {
                return NDS_RELOC_FILE_ID((u32)sNdsRelocFileSymbolIDs[i]);
            }
        }
        return NDS_RELOC_ASSET_INVALID;
    }
    if ((ndsRelocFighterAnimAssetIDForToken(token) !=
         NDS_RELOC_ASSET_INVALID) ||
        (ndsRelocIsMarioFoxAnimID(token) != FALSE))
    {
        return token;
    }
    for (i = 0u; i < ARRAY_COUNT(sNdsRelocFileNumbers); i++)
    {
        const u32 packed = sNdsRelocFileNumbers[i];

        if (token == (packed & 0x7fffu))
        {
            return NDS_RELOC_FILE_ID(packed);
        }
    }
    /* VS Results demo poses: their ids are the `reloc_submotions/` space,
     * disjoint from Mario's and Fox's banks and from every generated animation
     * id, so no row can shadow another. */
    return ndsRelocDemoAnimAssetIDForToken(token);
}

/* The answer above depends on the token alone, and a late row costs several
 * hundred compares. Effect makers ask it on every effect they create
 * (ndsRelocGetLoadedFileSize under the mapped-desc resolve): in four-Pikachu
 * Thunder frames it was ~27K cycles of the heavy frames' excess. A direct-
 * mapped memo answers a repeat token at once; a miss only refills its line.
 * Keys hold token + 1 so the zeroed table starts empty. */
#define NDS_RELOC_TOKEN_MEMO_LINES 64u
static u32 sNdsRelocTokenMemoKey[NDS_RELOC_TOKEN_MEMO_LINES];
static u32 sNdsRelocTokenMemoAsset[NDS_RELOC_TOKEN_MEMO_LINES];

static u32 ndsRelocAssetIDForToken(u32 token)
{
    u32 line = ((token * 2654435761u) >> 26) &
        (NDS_RELOC_TOKEN_MEMO_LINES - 1u);
    u32 asset_id;

    if (sNdsRelocTokenMemoKey[line] == token + 1u)
    {
        return sNdsRelocTokenMemoAsset[line];
    }
    asset_id = ndsRelocAssetIDForTokenChain(token);
    sNdsRelocTokenMemoKey[line] = token + 1u;
    sNdsRelocTokenMemoAsset[line] = asset_id;
    return asset_id;
}

static u32 ndsRelocOpeningRoomBitForAsset(u32 file_id)
{
    if (file_id == NDS_RELOC_ASSET_MV_COMMON) return (1u << 0);
    if (file_id == NDS_RELOC_ASSET_OPENING_ROOM_TRANSITION) return (1u << 1);
    if (file_id == NDS_RELOC_ASSET_OPENING_ROOM_SCENE1) return (1u << 2);
    if (file_id == NDS_RELOC_ASSET_OPENING_ROOM_SCENE2) return (1u << 3);
    if (file_id == NDS_RELOC_ASSET_OPENING_ROOM_SCENE3) return (1u << 4);
    if (file_id == NDS_RELOC_ASSET_OPENING_ROOM_SCENE4) return (1u << 5);
    if (file_id == NDS_RELOC_ASSET_OPENING_RUN_CRASH) return (1u << 6);
    if (file_id == NDS_RELOC_ASSET_OPENING_ROOM_WALLPAPER) return (1u << 7);
    return 0;
}

static s32 ndsRelocIsOpeningRoomAsset(u32 asset_id)
{
    return (ndsRelocOpeningRoomBitForAsset(asset_id) != 0u) ? TRUE : FALSE;
}

extern void ndsAObjEvent32ResetNormalizedScripts(void);
extern void ndsAObjEvent32ForgetRange(const void *base, size_t size);
extern sb32 ndsAObjEvent32ConfigureNormalizedCapacity(u32 gkind);

/* Task 44 item 3: the Dream Land stage-asset mutation generation.
 *
 * The complete-stage owner used to re-look-up its four assets and rebuild the
 * 57-DObj topology stamp on every preparation just to learn nothing had moved.
 * Steady-state admission now compares this counter instead, so EVERY path that
 * can replace, unload, or invalidate one of those four files must bump it.
 * The complete enumeration is exactly three seams, all of them below:
 *
 *   1. ndsRelocResetLoadedFiles  - every unload/reset path funnels here
 *      (scene-cache eviction, title backend teardown).
 *   2. ndsRelocRegisterLoadedFile - the only writer of NDSRelocLoadedFile::data;
 *      covers both a first load and a same-asset-id replacement in place.
 *      Bumped only for the four Dream Land ids, so fighter/animation loads do
 *      not force stage revalidation.
 *   3. ndsRelocPrepareSceneCache - bumps sNdsRelocSceneGeneration; covered
 *      explicitly because that path skips the reset when nothing was resident.
 *
 * It starts at 1 so a zero in the owner workspace always means "never
 * admitted" and takes the full validation path.
 */
static u32 sNdsRelocStageAssetMutation = 1u;

static s32 ndsRelocIsDreamLandStageAsset(u32 asset_id)
{
    return ((asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_103) ||
            (asset_id == NDS_RELOC_ASSET_EXTERN_DATA_BANK_104) ||
            (asset_id == NDS_RELOC_ASSET_MISC_DATA_BANK_152) ||
            (asset_id == NDS_RELOC_ASSET_GR_PUPUPU_MAP)) ? TRUE : FALSE;
}

static void ndsRelocBumpStageAssetMutation(void)
{
    sNdsRelocStageAssetMutation++;
    if (sNdsRelocStageAssetMutation == 0u)
    {
        sNdsRelocStageAssetMutation = 1u;
    }
}

static void ndsRelocResetLoadedFiles(void)
{
    ndsAObjEvent32ResetNormalizedScripts();
    ndsRelocBumpStageAssetMutation();
    memset(sNdsRelocLoadedFiles, 0, sizeof(sNdsRelocLoadedFiles));
    sNdsRelocLoadedFileCount = 0;
    sNdsRelocLoadedFilesEpoch++;
    memset(sNdsRelocNormalizedMObjSubs, 0,
           sizeof(sNdsRelocNormalizedMObjSubs));
    sNdsRelocNormalizedMObjSubCount = 0u;
    memset(sNdsRelocNormalizedWeaponAttrs, 0,
           sizeof(sNdsRelocNormalizedWeaponAttrs));
    sNdsRelocNormalizedWeaponAttrCount = 0u;
    ndsFighterMarioFoxResetFileSlots();
}

/* The gkind this scene's event32 ledger is sized for (see the call below). */
static u32 ndsRelocEvent32CapacityGKind(void)
{
    u32 gkind;

    if (gSCManagerBattleState == NULL)
    {
        return 0xffffffffu;
    }
    gkind = (u32)gSCManagerBattleState->gkind;
    if (gSCManagerSceneData.scene_curr == nSCKindVSBattle)
    {
        return gkind;
    }
    if ((gSCManagerSceneData.scene_curr == nSCKind1PBonusStage) &&
        (ndsGrBonusClass((s32)gkind) != 0u))
    {
        return gkind;
    }
    return 0xffffffffu;
}

NDS_COLD static void ndsRelocPrepareSceneCache(void)
{
    u32 scene = (u32)gSCManagerSceneData.scene_curr;
    u32 evicted_files = 0u;
    u32 evicted_bytes = 0u;
    u32 i;

    /* Scene KIND is not scene INSTANCE, and this guard used to conflate them.
     *
     * Everything below is the port's only invalidation for a scene change: it
     * evicts the resident reloc files, discards the battle texture keys that
     * hold native pointers INTO those files, and bumps sNdsRelocSceneGeneration
     * -- which becomes each asset's owner_generation, which is where
     * topology_generation comes from, which is the only thing that resets the
     * Task 36 replay. Skipping it leaves every generation-keyed cache believing
     * data is live after the taskman heap has been rewound under it.
     *
     * Skipping on an equal kind is right for a repeated call WITHIN a scene and
     * wrong for a RE-ENTRY into the same kind. Sudden Death is exactly that --
     * nSCKindVSBattle to nSCKindVSBattle -- so it evicted nothing, discarded no
     * texture keys, and never advanced the generation. The owner's screenshot of
     * that state is duplicated fighter sprites at wrong positions over corrupt
     * stage geometry, drawn at a healthy 28.9 FPS with FTR 385,728: not a cost
     * defect, stale bindings replayed against reused memory.
     *
     * The heap generation below is therefore the ownership test.  Do NOT add a
     * pointer-vs-cursor fallback here: this reloc table also tracks live files in
     * fighter-manager intern buffers, caller-provided heaps and static stores.
     * During Mario/Mario construction the old range heuristic classified one of
     * those legal residents as stale while an external fixup was recursively
     * loading a dependency, memset the outer NDSRelocLoadedFile slot, and the
     * resumed fixup wrote through loaded->data == NULL. */
    if (sNdsRelocOwnerScene == scene)
    {
        /* THE HEAP GENERATION IS THE AUTHORITY, not the cursor.
         *
         * The cursor test was this guard's original re-entry fix, and it
         * is unsound for the same reason it was unsound in the animation cache:
         * a rewind does not move our data, it moves the CURSOR, and the new
         * scene's own allocations push that cursor straight back past the stale
         * files. Every one of them is then inside [start, cursor) again, the
         * scan could find nothing, and this function would early-return having evicted
         * nothing, discarded no texture keys or OAM names, and never advanced
         * sNdsRelocSceneGeneration. Whether it fires is a race between when
         * this runs and how much the new scene has allocated -- which is why
         * the symptom is intermittent and why it presents as wrong textures on
         * a second entry rather than as a crash.
         *
         * gNdsTaskmanHeapGeneration cannot be raced: it is bumped at the two
         * primitives that rewind the heap, before any new-scene allocation.  It
         * also does not inspect unrelated caller-owned address ranges, which is
         * what makes recursive dependency loading safe. */
        if (sNdsRelocResidentHeapGeneration == gNdsTaskmanHeapGeneration)
        {
            return;
        }
        gNdsRelocSceneReentryGenerationEvictCount++;
        gNdsRelocSceneReentryEvictCount++;
    }

    for (i = 0; i < sNdsRelocLoadedFileCount; i++)
    {
        evicted_files++;
        evicted_bytes += sNdsRelocLoadedFiles[i].data_size;
    }

    if (evicted_files != 0u)
    {
        /* Texture keys hold native pointers into the scene-owned reloc files.
         * Drop every battle entry before those files become stale. */
        ndsRendererHardwareDiscardBattleStaticTextures();
        /* And the native OAM path's retained texture NAMES, which point at the
         * VRAM the line above just released. They were cleared only by
         * ndsIFCommonNativeOamInit, which runs once at boot, so after a scene
         * reload ndsIFCommonNativeOamPrepareClouds saw them non-zero and
         * early-returned TRUE without re-uploading -- leaving the sprite path
         * emitting handles into reused VRAM. Same shape as the
         * sNdsRendererBattleStaticTexturePrepared latch, which already had its
         * invalidation wired; this one did not. */
        ndsIFCommonNativeOamDiscardTextures();
        ndsRelocResetLoadedFiles();
    }

    /* The event32 normalizer's large command ledger used to reserve Planet
     * Zebes' worst case in static BSS for every stage. Allocate it from this
     * scene's taskman heap instead, after any old ledger/files were discarded.
     * Only VS battle has a per-stage corpus proven by the nine-stage census;
     * every other scene keeps the 5120 ceiling rather than borrowing a stale
     * battle gkind from gSCManagerBattleState, except a bonus board, whose
     * battle state sc1PBonusStageInitVars (sc1pbonusstage.c:357-407) has
     * already pointed at this scene's board before sc1PBonusStageSetupFiles
     * makes the first load; only a bonus gkind is taken from it. */
    (void)ndsAObjEvent32ConfigureNormalizedCapacity(
        ndsRelocEvent32CapacityGKind());
    sNdsRelocStatusBufferCount = 0;
    sNdsRelocForceStatusBufferCount = 0;

    sNdsRelocOwnerScene = scene;
    /* Stamp the heap generation this resident set belongs to. Read here, after
     * the eviction above, because this is the point the set becomes current. */
    sNdsRelocResidentHeapGeneration = gNdsTaskmanHeapGeneration;
    sNdsRelocSceneGeneration++;
    /* Seam 3: a scene change with nothing resident skips the reset above, so
     * the stage owner would otherwise never learn its generation moved. */
    ndsRelocBumpStageAssetMutation();
    /* The adapter's frame-local matrix storage lives in this scene's original
     * taskman heap. Drop its pointer before that heap can be reused. */
    ndsRendererAdapterResetSceneCaches();
    gNdsMemoryLedgerEvictedFiles = evicted_files;
    gNdsMemoryLedgerEvictedBytes = evicted_bytes;
}

static s32 ndsRelocAssetIsInterface(u32 asset_id)
{
    switch (asset_id)
    {
    case NDS_RELOC_ASSET_IF_COMMON_ANNOUNCE:
    case NDS_RELOC_ASSET_IF_COMMON_PLAYER:
    case NDS_RELOC_ASSET_IF_COMMON_GAME_STATUS:
    case NDS_RELOC_ASSET_IF_COMMON_PLAYER_DAMAGE:
    case NDS_RELOC_ASSET_IF_COMMON_TIMER:
    case NDS_RELOC_ASSET_IF_COMMON_DIGITS:
    case NDS_RELOC_ASSET_IF_COMMON_BATTLE_PAUSE:
    case NDS_RELOC_ASSET_IF_COMMON_PLAYER_TAGS:
    case NDS_RELOC_ASSET_SY_KSEG1_VALIDATE:
        return TRUE;
    default:
        return FALSE;
    }
}

static s32 ndsRelocAssetIsStage(u32 asset_id)
{
    switch (asset_id)
    {
    case NDS_RELOC_ASSET_STAGE_CASTLE:
    case NDS_RELOC_ASSET_STAGE_DREAM_LAND:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_113:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_103:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_104:
    case NDS_RELOC_ASSET_MISC_DATA_BANK_152:
    case NDS_RELOC_ASSET_GR_PUPUPU_MAP:
    case NDS_RELOC_ASSET_GR_INISHIE_MAP:
    case NDS_RELOC_ASSET_GR_HYRULE_MAP:
#if NDS_1P_GAME
    case NDS_RELOC_ASSET_GR_LAST_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_114:
    case NDS_RELOC_ASSET_STAGE_LAST_WALLPAPER:
    case NDS_RELOC_ASSET_GR_METAL_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_117:
    case NDS_RELOC_ASSET_STAGE_METAL_WALLPAPER:
    case NDS_RELOC_ASSET_GR_YOSTER_SMALL_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_118:
    case NDS_RELOC_ASSET_GR_PUPUPU_SMALL_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_101:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_100:
    case NDS_RELOC_ASSET_GR_ZAKO_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_116:
    case NDS_RELOC_ASSET_STAGE_ZAKO_WALLPAPER:
    case NDS_RELOC_ASSET_STAGE_BONUS_WALLPAPER:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_120:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_121:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_122:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_123:
    case NDS_RELOC_ASSET_GR_BONUS1_MARIO_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_124:
    case NDS_RELOC_ASSET_GR_BONUS1_FOX_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_125:
    case NDS_RELOC_ASSET_GR_BONUS1_DONKEY_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_126:
    case NDS_RELOC_ASSET_GR_BONUS1_SAMUS_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_127:
    case NDS_RELOC_ASSET_GR_BONUS1_LUIGI_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_128:
    case NDS_RELOC_ASSET_GR_BONUS1_LINK_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_129:
    case NDS_RELOC_ASSET_GR_BONUS1_YOSHI_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_130:
    case NDS_RELOC_ASSET_GR_BONUS1_CAPTAIN_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_131:
    case NDS_RELOC_ASSET_GR_BONUS1_KIRBY_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_132:
    case NDS_RELOC_ASSET_GR_BONUS1_PIKACHU_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_133:
    case NDS_RELOC_ASSET_GR_BONUS1_PURIN_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_134:
    case NDS_RELOC_ASSET_GR_BONUS1_NESS_MAP:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_135:
    case NDS_RELOC_ASSET_GR_BONUS2_MARIO_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_137:
    case NDS_RELOC_ASSET_GR_BONUS2_FOX_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_138:
    case NDS_RELOC_ASSET_GR_BONUS2_DONKEY_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_139:
    case NDS_RELOC_ASSET_GR_BONUS2_SAMUS_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_140:
    case NDS_RELOC_ASSET_GR_BONUS2_LUIGI_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_141:
    case NDS_RELOC_ASSET_GR_BONUS2_LINK_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_142:
    case NDS_RELOC_ASSET_GR_BONUS2_YOSHI_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_143:
    case NDS_RELOC_ASSET_GR_BONUS2_CAPTAIN_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_144:
    case NDS_RELOC_ASSET_GR_BONUS2_KIRBY_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_145:
    case NDS_RELOC_ASSET_GR_BONUS2_PIKACHU_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_146:
    case NDS_RELOC_ASSET_GR_BONUS2_PURIN_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_147:
    case NDS_RELOC_ASSET_GR_BONUS2_NESS_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_148:
    case NDS_RELOC_ASSET_GR_BONUS3_MAP:
    case NDS_RELOC_ASSET_BONUS_DATA_BANK_149:
    case NDS_RELOC_ASSET_MISC_DATA_162:
    case NDS_RELOC_ASSET_IT_BONUS1_OBJECT:
    case NDS_RELOC_ASSET_IT_BONUS1_OBJECT_HEADER:
    case NDS_RELOC_ASSET_KIRBY_SPECIAL1:
#endif
        return TRUE;
    default:
        return FALSE;
    }
}

static s32 ndsRelocAssetIsFighter(u32 asset_id)
{
#define NDS_FIGHTER_ASSET_TEST(symbol_, id_, path_) \
    if (asset_id == (id_)) return TRUE;
#define NDS_FIGHTER_DEPENDENCY_TEST(id_, path_) \
    if (asset_id == (id_)) return TRUE;
#if NDS_LUIGI
    NDS_LUIGI_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_LUIGI_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
#endif
#if NDS_DONKEY
    NDS_DONKEY_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_DONKEY_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
#endif
#if NDS_CAPTAIN
    NDS_CAPTAIN_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_CAPTAIN_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
#endif
    NDS_SAMUS_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_SAMUS_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
#if NDS_LINK
    NDS_LINK_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_LINK_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
#endif
    NDS_PIKACHU_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_PIKACHU_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
    NDS_YOSHI_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_YOSHI_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
    NDS_NESS_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_NESS_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
    NDS_PURIN_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_PURIN_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
    NDS_KIRBY_CORE_ASSET_ROWS(NDS_FIGHTER_ASSET_TEST)
    NDS_KIRBY_DEPENDENCY_ASSET_ROWS(NDS_FIGHTER_DEPENDENCY_TEST)
#undef NDS_FIGHTER_DEPENDENCY_TEST
#undef NDS_FIGHTER_ASSET_TEST
    switch (asset_id)
    {
    case NDS_RELOC_ASSET_FT_MANAGER_COMMON:
    case NDS_RELOC_ASSET_MARIO_MAIN:
    case NDS_RELOC_ASSET_MARIO_MAIN_MOTION:
    case NDS_RELOC_ASSET_MARIO_MODEL:
    case NDS_RELOC_ASSET_MARIO_SHIELD_POSE:
    case NDS_RELOC_ASSET_MARIO_SPECIAL1:
    case NDS_RELOC_ASSET_MARIO_SPECIAL2:
    case NDS_RELOC_ASSET_MARIO_SPECIAL3:
    case NDS_RELOC_ASSET_FOX_MAIN:
    case NDS_RELOC_ASSET_FOX_MAIN_MOTION:
    case NDS_RELOC_ASSET_FOX_MODEL:
    case NDS_RELOC_ASSET_FOX_SHIELD_POSE:
    case NDS_RELOC_ASSET_FOX_SPECIAL1:
    case NDS_RELOC_ASSET_FOX_SPECIAL2:
    case NDS_RELOC_ASSET_FOX_SPECIAL3:
    case NDS_RELOC_ASSET_FOX_SPECIAL4:
    case NDS_RELOC_ASSET_MISC_DATA_201:
    case NDS_RELOC_ASSET_MISC_DATA_299:
    case NDS_RELOC_ASSET_MISC_DATA_315:
    case NDS_RELOC_ASSET_EXTERN_DATA_BANK_109:
        return TRUE;
    default:
        break;
    }
    return ndsRelocIsFighterAnimID(asset_id);
}

static s32 ndsRelocAssetIsMenu(u32 asset_id)
{
    switch (asset_id)
    {
    case NDS_RELOC_ASSET_SC1P_TRAINING_SPRITES:
    case NDS_RELOC_ASSET_NNESS_MODEL:
    case NDS_RELOC_ASSET_NNESS_MAIN:
    case NDS_RELOC_ASSET_NPURIN_MODEL:
    case NDS_RELOC_ASSET_NPURIN_MAIN:
    case NDS_RELOC_ASSET_NPIKACHU_MODEL:
    case NDS_RELOC_ASSET_NPIKACHU_MAIN:
    case NDS_RELOC_ASSET_NKIRBY_MODEL:
    case NDS_RELOC_ASSET_NKIRBY_MAIN:
    case NDS_RELOC_ASSET_NCAPTAIN_MODEL:
    case NDS_RELOC_ASSET_NCAPTAIN_MAIN:
    case NDS_RELOC_ASSET_NYOSHI_MODEL:
    case NDS_RELOC_ASSET_NYOSHI_MAIN:
    case NDS_RELOC_ASSET_NLINK_MODEL:
    case NDS_RELOC_ASSET_NLINK_MAIN:
    case NDS_RELOC_ASSET_NLUIGI_MAIN:
    case NDS_RELOC_ASSET_NSAMUS_MODEL:
    case NDS_RELOC_ASSET_NSAMUS_MAIN:
    case NDS_RELOC_ASSET_NDONKEY_MODEL:
    case NDS_RELOC_ASSET_NDONKEY_MAIN:
    case NDS_RELOC_ASSET_NFOX_MODEL:
    case NDS_RELOC_ASSET_NFOX_MAIN:
    case NDS_RELOC_ASSET_NMARIO_MODEL:
    case NDS_RELOC_ASSET_NMARIO_MAIN:
#if NDS_GDONKEY
    case NDS_RELOC_ASSET_GDONKEY_MAIN:
#endif
#if NDS_MMARIO
    case NDS_RELOC_ASSET_MMARIO_MAIN:
    case NDS_RELOC_ASSET_MMARIO_MAIN_MOTION:
    case NDS_RELOC_ASSET_MMARIO_MODEL:
#endif
    case NDS_RELOC_ASSET_BOSS_MODEL:
    case NDS_RELOC_ASSET_BOSS_MAIN_MOTION:
    case NDS_RELOC_ASSET_BOSS_MAIN:
    case NDS_RELOC_ASSET_NCOMMON_TEXTURE:
    case NDS_RELOC_ASSET_MASTER_HAND_ICON:
    case NDS_RELOC_ASSET_MN_SCREEN_ADJUST:
    case NDS_RELOC_ASSET_BONUS2_COMMON:
    case NDS_RELOC_ASSET_BONUS_PICTURE_PLATFORM:
    case NDS_RELOC_ASSET_BONUS_PICTURE:
    case NDS_RELOC_ASSET_CHARACTER_NAMES:
    case NDS_RELOC_ASSET_MN_PLAYERS_DIFFICULTY:
    case NDS_RELOC_ASSET_SC_EXPLAIN_MAIN:
    case NDS_RELOC_ASSET_SC_EXPLAIN_GRAPHICS:
    case NDS_RELOC_ASSET_GR_WALLPAPER_TRAINING_YELLOW:
    case NDS_RELOC_ASSET_GR_WALLPAPER_TRAINING_BLUE:
    case NDS_RELOC_ASSET_SC1P_TRAINING_MODE:
    case NDS_RELOC_ASSET_MN_SOUND_TEST:
    case NDS_RELOC_ASSET_MN_BACKUP_CLEAR_HEADER_OPTION:
    case NDS_RELOC_ASSET_MN_BACKUP_CLEAR:
    case NDS_RELOC_ASSET_MN_OPTION:
    case NDS_RELOC_ASSET_MN_CHARACTERS:
    case NDS_RELOC_ASSET_MNVS_RECORD_MAIN:
    case NDS_RELOC_ASSET_MN_DATA_COMMON:
    case NDS_RELOC_ASSET_MN_DATA:
    case NDS_RELOC_ASSET_MN_CONGRA_YOSHI_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_YOSHI_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_SAMUS_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_SAMUS_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_PURIN_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_PURIN_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_PIKACHU_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_PIKACHU_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_NESS_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_NESS_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_MARIO_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_MARIO_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_LUIGI_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_LUIGI_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_LINK_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_LINK_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_KIRBY_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_KIRBY_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_FOX_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_FOX_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_DONKEY_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_DONKEY_BOTTOM:
    case NDS_RELOC_ASSET_MN_CONGRA_CAPTAIN_TOP:
    case NDS_RELOC_ASSET_MN_CONGRA_CAPTAIN_BOTTOM:
    case NDS_RELOC_ASSET_MV_ENDING:
    case NDS_RELOC_ASSET_SC_STAFFROLL:
    case NDS_RELOC_ASSET_MN_MESSAGE:
    case NDS_RELOC_ASSET_MN_PLAYERS1P_MODE:
    case NDS_RELOC_ASSET_MN1P_CONTINUE:
    case NDS_RELOC_ASSET_MN1P:
    case NDS_RELOC_ASSET_SC1P_INTRO:
    case NDS_RELOC_ASSET_SC1P_CHALLENGER:
    case NDS_RELOC_ASSET_SC1P_STAGE_CLEAR3:
    case NDS_RELOC_ASSET_SC1P_STAGE_CLEAR2:
    case NDS_RELOC_ASSET_SC1P_STAGE_CLEAR1:
    case NDS_RELOC_ASSET_MN_COMMON:
    case NDS_RELOC_ASSET_MN_TITLE:
    case NDS_RELOC_ASSET_MN_TITLE_FIRE_ANIM:
    case NDS_RELOC_ASSET_MN_VS_MODE:
    case NDS_RELOC_ASSET_MN_PLAYERS_COMMON:
    case NDS_RELOC_ASSET_MN_PLAYERS_GAME_MODES:
    case NDS_RELOC_ASSET_MN_PLAYERS_PORTRAITS:
    case NDS_RELOC_ASSET_FT_EMBLEM_SPRITES:
    case NDS_RELOC_ASSET_MN_SELECT_COMMON:
    case NDS_RELOC_ASSET_MN_PLAYERS_SPOTLIGHT:
    case NDS_RELOC_ASSET_GR_WALLPAPER_TRAINING_BLACK:
    case NDS_RELOC_ASSET_MN_MAPS:
    case NDS_RELOC_ASSET_MN_COMMON_FONTS:
        return TRUE;
    default:
        return FALSE;
    }
}

static s32 ndsRelocAssetIsOpening(u32 asset_id)
{
    switch (asset_id)
    {
    case NDS_RELOC_ASSET_N64_LOGO:
    case NDS_RELOC_ASSET_MV_COMMON:
    case NDS_RELOC_ASSET_OPENING_COMMON:
    case NDS_RELOC_ASSET_OPENING_ROOM_TRANSITION:
    case NDS_RELOC_ASSET_OPENING_ROOM_SCENE1:
    case NDS_RELOC_ASSET_OPENING_ROOM_SCENE2:
    case NDS_RELOC_ASSET_OPENING_ROOM_SCENE3:
    case NDS_RELOC_ASSET_OPENING_ROOM_SCENE4:
    case NDS_RELOC_ASSET_OPENING_RUN:
    case NDS_RELOC_ASSET_OPENING_YAMABUKI:
    case NDS_RELOC_ASSET_OPENING_SECTOR:
    case NDS_RELOC_ASSET_OPENING_RUN_CRASH:
    case NDS_RELOC_ASSET_OPENING_ROOM_WALLPAPER:
    case NDS_RELOC_ASSET_OPENING_PORTRAITS_SET1:
    case NDS_RELOC_ASSET_OPENING_PORTRAITS_SET2:
        return TRUE;
    default:
        return FALSE;
    }
}

static void ndsRelocUpdateMemoryLedger(void)
{
    u32 scene = (u32)gSCManagerSceneData.scene_curr;
    u32 capacity = (u32)ndsTaskmanArenaSize();
    u32 used = gNdsTaskmanGeneralHeapUsed;
    u32 i;

    if ((gSYTaskmanGeneralHeap.start != NULL) &&
        (gSYTaskmanGeneralHeap.ptr != NULL) &&
        ((uintptr_t)gSYTaskmanGeneralHeap.ptr >=
         (uintptr_t)gSYTaskmanGeneralHeap.start))
    {
        used = (u32)((uintptr_t)gSYTaskmanGeneralHeap.ptr -
                     (uintptr_t)gSYTaskmanGeneralHeap.start);
    }

    gNdsMemoryLedgerResult = 0;
    if ((gNdsMemoryLedgerScene != scene) ||
        (gNdsMemoryLedgerGeneration != sNdsRelocSceneGeneration))
    {
        gNdsMemoryLedgerArenaHighWater = 0u;
    }
    gNdsMemoryLedgerScene = scene;
    gNdsMemoryLedgerGeneration = sNdsRelocSceneGeneration;
    gNdsMemoryLedgerArenaCapacity = capacity;
    gNdsMemoryLedgerArenaUsed = used;
    if (used > gNdsMemoryLedgerArenaHighWater)
    {
        gNdsMemoryLedgerArenaHighWater = used;
    }
    gNdsMemoryLedgerArenaHeadroom = (capacity > used) ? (capacity - used) : 0u;
    gNdsMemoryLedgerDLBytes =
        gNdsTaskmanContexts * (u32)((sizeof(Gfx) * 7680u) +
                                    (sizeof(Gfx) * 2560u));
    gNdsMemoryLedgerGraphicsBytes =
        gNdsTaskmanContexts * gNdsTaskmanGraphicsHeapSize;
    gNdsMemoryLedgerRdpBytes = gNdsTaskmanRdpBufferSize;
    gNdsMemoryLedgerFigatreeHeapSize = (u32)gFTManagerFigatreeHeapSize;
    gNdsMemoryLedgerRelocFiles = sNdsRelocLoadedFileCount;
    gNdsMemoryLedgerRelocBytes = 0u;
    gNdsMemoryLedgerRelocStageBytes = 0u;
    gNdsMemoryLedgerRelocFighterBytes = 0u;
    gNdsMemoryLedgerRelocInterfaceBytes = 0u;
    gNdsMemoryLedgerRelocMenuBytes = 0u;
    gNdsMemoryLedgerRelocOpeningBytes = 0u;
    gNdsMemoryLedgerRelocOtherBytes = 0u;
    gNdsMemoryLedgerRelocStaleFiles = 0u;
    gNdsMemoryLedgerRelocStaleBytes = 0u;

    for (i = 0; i < sNdsRelocLoadedFileCount; i++)
    {
        NDSRelocLoadedFile *loaded = &sNdsRelocLoadedFiles[i];
        u32 bytes = loaded->data_size;

        gNdsMemoryLedgerRelocBytes += bytes;
        if (loaded->owner_scene != scene)
        {
            gNdsMemoryLedgerRelocStaleFiles++;
            gNdsMemoryLedgerRelocStaleBytes += bytes;
        }
        if (ndsRelocAssetIsInterface(loaded->asset_id) != FALSE)
        {
            gNdsMemoryLedgerRelocInterfaceBytes += bytes;
        }
        else if (ndsRelocAssetIsStage(loaded->asset_id) != FALSE)
        {
            gNdsMemoryLedgerRelocStageBytes += bytes;
        }
        else if (ndsRelocAssetIsFighter(loaded->asset_id) != FALSE)
        {
            gNdsMemoryLedgerRelocFighterBytes += bytes;
        }
        else if (ndsRelocAssetIsMenu(loaded->asset_id) != FALSE)
        {
            gNdsMemoryLedgerRelocMenuBytes += bytes;
        }
        else if (ndsRelocAssetIsOpening(loaded->asset_id) != FALSE)
        {
            gNdsMemoryLedgerRelocOpeningBytes += bytes;
        }
        else
        {
            gNdsMemoryLedgerRelocOtherBytes += bytes;
        }
    }

    if ((gNdsMemoryLedgerArenaHeadroom >=
         NDS_RELOC_MEMORY_LEDGER_RESERVE_BYTES) &&
        (gNdsMemoryLedgerRelocStaleFiles == 0u) &&
        (gNdsMemoryLedgerRelocStaleBytes == 0u))
    {
        gNdsMemoryLedgerResult = NDS_MEMORY_LEDGER_PASS;
    }
}

NDS_COLD void ndsRelocRecordSceneMemory(const SYTaskmanSceneSetup *setup)
{
    /* Final source-heap state, sampled before the next scene rewinds it.
     * Use the actual DS setup passed to taskman; the old diagnostic fields
     * describe N64 template sizes and may still be zero during construction. */
    ndsRelocUpdateMemoryLedger();
    gNdsMemoryLedgerDLBytes = (u32)setup->contexts_num *
        (u32)(setup->dl_buffer0_size + setup->dl_buffer1_size +
              setup->dl_buffer2_size + setup->dl_buffer3_size);
    gNdsMemoryLedgerGraphicsBytes = (u32)setup->contexts_num *
        (u32)setup->graphics_arena_size;
    gNdsMemoryLedgerRdpBytes = (u32)setup->rdp_output_buffer_size;
    /* The debugger reads main RAM at the next scene's eviction boundary.
     * Publish the finished snapshot out of ARM9's write-back cache before
     * returning; volatile alone does not make those reads coherent. */
    DC_FlushAll();
}

static NDSRelocLoadedFile *ndsRelocFindLoadedFileByAsset(u32 asset_id)
{
    u32 i;

    for (i = 0; i < sNdsRelocLoadedFileCount; i++)
    {
        if (sNdsRelocLoadedFiles[i].asset_id == asset_id)
        {
            return &sNdsRelocLoadedFiles[i];
        }
    }
    return NULL;
}

s32 ndsRelocGetLoadedAssetView(u32 asset_id, const void **out_data,
                               u32 *out_size)
{
    NDSRelocLoadedFile *loaded;

    if ((out_data == NULL) || (out_size == NULL))
    {
        return FALSE;
    }
    *out_data = NULL;
    *out_size = 0u;
    loaded = ndsRelocFindLoadedFileByAsset(asset_id);
    if ((loaded == NULL) || (loaded->data == NULL) ||
        (loaded->data_size == 0u) ||
        (loaded->owner_scene != (u32)gSCManagerSceneData.scene_curr) ||
        (loaded->owner_generation != sNdsRelocSceneGeneration))
    {
        return FALSE;
    }
    *out_data = loaded->data;
    *out_size = loaded->data_size;
    return TRUE;
}

/* lbRelocGetFileData asks this ~70 times a battle frame, mostly for the same
 * file, and materialization asks it per native asset address; the scan over
 * the whole table was the cost. Memo the last answer (the FIRST entry with
 * this data, or none) for the current table epoch. */
static NDSRelocLoadedFile *ndsRelocFindLoadedFileByData(void *file)
{
    static void *s_file;
    static u32 s_epoch = 0xffffffffu;
    static s32 s_index = -1;
    u32 i;

    if ((file == s_file) && (s_epoch == sNdsRelocLoadedFilesEpoch))
    {
        return (s_index >= 0) ? &sNdsRelocLoadedFiles[s_index] : NULL;
    }
    s_file = file;
    s_epoch = sNdsRelocLoadedFilesEpoch;
    s_index = -1;
    for (i = 0; i < sNdsRelocLoadedFileCount; i++)
    {
        if (sNdsRelocLoadedFiles[i].data == file)
        {
            s_index = (s32)i;
            return &sNdsRelocLoadedFiles[i];
        }
    }
    return NULL;
}

static s32 ndsRelocRangeInLoadedFile(const NDSRelocLoadedFile *loaded,
                                      uintptr_t offset, size_t size)
{
    if ((loaded == NULL) || (loaded->data == NULL))
    {
        return FALSE;
    }
    if ((offset > loaded->data_size) ||
        (size > (size_t)(loaded->data_size - offset)))
    {
        return FALSE;
    }
    return TRUE;
}

static void *ndsRelocFindStatusNode(LBFileNode *nodes, s32 count, u32 token)
{
    s32 i;

    for (i = 0; i < count; i++)
    {
        if (nodes[i].id == token)
        {
            return nodes[i].addr;
        }
    }
    return NULL;
}

static void ndsRelocAddStatusNode(LBFileNode *nodes, s32 *count,
                                  s32 max_count, u32 token, void *addr)
{
    if ((nodes == NULL) || (count == NULL) || (addr == NULL) ||
        (max_count <= 0))
    {
        return;
    }
    if (ndsRelocFindStatusNode(nodes, *count, token) != NULL)
    {
        return;
    }
    if (*count >= max_count)
    {
        gNdsRelocAssetOpenFailCount++;
        return;
    }
    nodes[*count].id = token;
    nodes[*count].addr = addr;
    (*count)++;
}

static void ndsRelocSetStatusNode(LBFileNode *nodes, s32 *count,
                                  s32 max_count, u32 token, void *addr)
{
    s32 i;

    if ((nodes == NULL) || (count == NULL) || (addr == NULL))
    {
        return;
    }
    for (i = 0; i < *count; i++)
    {
        if (nodes[i].id == token)
        {
            nodes[i].addr = addr;
            return;
        }
    }
    ndsRelocAddStatusNode(nodes, count, max_count, token, addr);
}

static void ndsRelocAddStatusBufferFile(u32 token, void *addr)
{
    ndsRelocAddStatusNode(sNdsRelocStatusBuffer, &sNdsRelocStatusBufferCount,
                          sNdsRelocStatusBufferMax, token, addr);
}

static void ndsRelocSetStatusBufferFile(u32 token, void *addr)
{
    ndsRelocSetStatusNode(sNdsRelocStatusBuffer, &sNdsRelocStatusBufferCount,
                          sNdsRelocStatusBufferMax, token, addr);
}

static void ndsRelocSetForceStatusBufferFile(u32 token, void *addr)
{
    ndsRelocSetStatusNode(sNdsRelocForceStatusBuffer,
                          &sNdsRelocForceStatusBufferCount,
                          sNdsRelocForceStatusBufferMax, token, addr);
}
