param([string]$Python = 'python')

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$generator = Join-Path $PSScriptRoot 'generate_nds_particle_banks.py'
$reportPath = Join-Path $root 'docs/optimization/archive/NDS_PARTICLE_BANKS.generated.json'
$headerPath = Join-Path $root 'include/nds/generated/nds_particle_banks.generated.h'
$effectHeaderPath = Join-Path $root 'include/ef/effect.h'
$runtimePath = Join-Path $root 'src/import/battleship_lbparticle.c'
$rendererPath = Join-Path $root 'src/nds/nds_renderer.c'
$objmanPath = Join-Path $root 'decomp/BattleShip-main/decomp/src/sys/objman.c'
$resultsPath = Join-Path $root 'decomp/BattleShip-main/decomp/src/mn/mnvsmode/mnvsresults.c'
$incPath = Join-Path $root 'src/nds/generated/nds_particle_banks.generated.inc'
$assetPath = Join-Path $root 'assets/particles/efcommon_particle_textures.ds.bin'
$whispyAssetPath = Join-Path $root 'assets/particles/grpupupu_whispy_native.ds.bin'
$stagePath = Join-Path $root 'src/import/battleship_grpupupu_ground.c'
$makefilePath = Join-Path $root 'Makefile'

if ($null -eq (Get-Command $Python -ErrorAction SilentlyContinue)) {
    throw "Python command not found: $Python"
}

# The images in the efcommon .txb are stored linearly. The RDP applies its
# odd-line TMEM word swap on both the load and the fetch, so it cancels, and a
# converter that "un-swizzles" them comb-stripes every odd row -- which is what
# the hit-spark sheet's generator did (gone since 2026-12-23: the source's own
# particles draw the sparks). Pin the two guards that keep this
# generator honest: the recorded reason, and the decode-back self-check that
# would catch any texel-order regression.
$source = Get-Content -LiteralPath $generator -Raw
foreach ($guard in @(
    'Images are stored linearly',
    'decode-back error',
    'must not apply the swizzle')) {
    if (-not $source.Contains($guard)) {
        throw "Particle bank generator lost its texel-order guard: $guard"
    }
}
# An odd-row swizzle needs a row-parity test; the hit-sparks generator spelled
# it `8 if y & 1 else 0`. This generator must never grow one.
if ($source -match 'y\s*&\s*1') {
    throw 'Particle bank generator grew an odd-row parity test.'
}

# BattleShip stores the particle-list slot in bank_id >> 3. Its public macro
# maps source genlink 0..3 to slots 1..4; a prior <<16 port typo indexed slot
# 8192 for the KO burst and data-aborted on its first spawn.
$effectHeader = Get-Content -LiteralPath $effectHeaderPath -Raw
if (-not $effectHeader.Contains(
        '#define LBPARTICLE_MASK_GENLINK(link) (((link) + 1) * 8)')) {
    throw 'Particle generator-link encoding differs from BattleShip.'
}

# The DS draw must consume the source transform and tint, not only the local
# script position. Ignoring this is visually valid-looking but puts Whispy,
# hit, and KO effects at the stage origin.
$runtime = Get-Content -LiteralPath $runtimePath -Raw
foreach ($token in @(
    'dLBParticleCurrentTransformID++;',
    'syMatrixTraRotRpyRScaF(',
    'world_pos->x = (xf->affine[0][0] * pc->pos.x)',
    # The ARGUMENT, not the whole call. The atlas is four sheets now and the
    # first argument became a per-cell lookup
    # (ndsRendererHardwareParticleAtlasNameForSheet(row->sheet)); pinning the
    # entire call text made an unrelated change to argument one read as a lost
    # transform contract. What this guard is actually about is world_pos, and
    # the regression case below names the thing it must not be.
    '&world_pos, pc->size,')) {
    if (-not $runtime.Contains($token)) {
        throw "Particle draw lost its source transform contract: $token"
    }
}
if ($runtime.Contains(
        'ndsRendererSubmitParticleQuad(atlas_name, &pc->pos, pc->size,')) {
    throw 'Particle draw regressed to a script-local position.'
}
# Billboard axes and the camera transform must come from the same current CObj.
# Results uses the source default perspective; its camera callback does not
# refresh gGMCameraMatrix, so that global must never return to this seam.
$cameraHelper = [regex]::Match(
    $runtime,
    '(?s)static sb32 ndsParticleSetCurrentCamera\(.*?^\}',
    [System.Text.RegularExpressions.RegexOptions]::Multiline).Value
if ([string]::IsNullOrEmpty($cameraHelper)) {
    throw 'Particle current-camera seam is missing.'
}
foreach ($token in @(
    'CObjGetStruct(gGCCurrentCamera)',
    'if (cobj->xobjs_num == 0)',
    'for (i = 0u; i < (u32)cobj->xobjs_num; i++)',
    'cobj->xobjs[i]->kind',
    'case nGCMatrixKindPerspFastF:',
    'case nGCMatrixKindPerspF:',
    'case nGCMatrixKindOrtho:',
    'syMatrixPerspF(projection_f, NULL,',
    'syMatrixOrthoF(&projection_f,',
    'syMatrixModLookAtF(&look_at_f,',
    'cobj->projection.persp.fovy',
    'cobj->projection.persp.aspect',
    'cobj->projection.persp.near',
    'cobj->projection.persp.far',
    'cobj->projection.persp.scale',
    'cobj->vec.eye.x',
    'cobj->vec.at.x',
    'cobj->vec.up.x',
    'right->x = look_at_f[0][0]',
    'right->y = look_at_f[1][0]',
    'right->z = look_at_f[2][0]',
    'up->x = look_at_f[0][1]',
    'up->y = look_at_f[1][1]',
    'up->z = look_at_f[2][1]',
    'renderer_reuse = ndsParticleCameraCanReuseRenderer(cobj);',
    'ndsRendererAdapterSetWorldQuadCameraBasisQ12(',
    'gNdsParticleCameraFixedBasisCount++;',
    'gNdsParticleCameraRendererReuseCount++;',
    'guMtxCatF(look_at_f, projection_f, projection_f)',
    'projection.m[row][col] = (row == col) ? 4096 : 0',
    '(s32)(projection_f[row][col] * 4096.0F)')) {
    if (-not $cameraHelper.Contains($token)) {
        throw "Particle current-camera seam lost: $token"
    }
}
foreach ($kind in @(6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17)) {
    if (-not $cameraHelper.Contains("case ${kind}:")) {
        throw "Particle XObj matrix case $kind is missing."
    }
}
# A camera without an XObj is the HUD's: its particles go through the flat pass (2026-12-24).
if (($cameraHelper -notmatch
        '(?s)if \(cobj->xobjs_num == 0\)\s*\{\s*return FALSE;[^}]*\}\s*else\s*\{\s*f32 forward_x') -or
    ([regex]::Matches($runtime, 'ndsParticleBeginFlatPass\(').Count -lt 2)) {
    throw 'Particle no-XObj camera no longer leaves its particles to the flat pass.'
}
if ($cameraHelper -notmatch
    '(?s)syMatrixPerspFastF\(projection_f.*?syMatrixLookAtF\(&look_at_f.*?for \(i = 0u;.*?switch \(kind\).*?case nGCMatrixKindPerspFastF:.*?case nGCMatrixKindPerspF:.*?case nGCMatrixKindOrtho:.*?case 6:.*?case 8:.*?case 10:.*?default:.*?syMatrixPerspFastF\(projection_f.*?syMatrixLookAtF\(&look_at_f.*?guMtxCatF\(look_at_f, projection_f, projection_f\)') {
    throw 'Particle XObj matrices no longer apply ordered source overrides.'
}
if (([regex]::Matches($cameraHelper,
        'guMtxCatF\(look_at_f, projection_f, projection_f\)').Count -ne 1) -or
    ([regex]::Matches($runtime,
        # (the particles' pass and ndsParticleDrawOwnTextureParallelogram)
        'ndsParticleSetCurrentCamera\(&').Count -ne 2)) {
    throw 'Particle camera is no longer composed once per draw callback.'
}
if ($cameraHelper.Contains('gGMCameraMatrix') -or
    $cameraHelper.Contains('combined_f') -or
    $cameraHelper.Contains('cobj->xobjs[0]') -or
    $cameraHelper.Contains('cobj->xobjs[1]')) {
    throw 'Particle transform no longer belongs exclusively to the current CObj.'
}
$objman = Get-Content -LiteralPath $objmanPath -Raw
if ($objman -notmatch
    'dGCPerspDefault\s*=\s*\{\s*NULL,\s*0,\s*30\.0F,\s*4\.0F\s*/\s*3\.0F,\s*100\.0F,\s*12800\.0F,\s*1\.0F\s*\}') {
    throw 'BattleShip default Results projection values changed.'
}
$results = Get-Content -LiteralPath $resultsPath -Raw
$resultsCamera = [regex]::Match(
    $results,
    '(?s)void mnVSResultsMakeFighterCamera\(void\).*?^\}',
    [System.Text.RegularExpressions.RegexOptions]::Multiline).Value
if (($resultsCamera -notmatch
        '(?s)COBJ_MASK_DLLINK\(18\).*?COBJ_MASK_DLLINK\(10\).*?TRUE') -or
    ($resultsCamera -notmatch
        '(?s)eye\.z\s*=\s*1800\.0F.*?at\.z\s*=\s*0\.0F.*?up\.y\s*=\s*1\.0F')) {
    throw 'Results fighter camera no longer uses its source default projection/CObj.'
}
$renderer = Get-Content -LiteralPath $rendererPath -Raw
# nds_renderer.c is now a translation-unit aggregator.  Keep checking the
# compiled renderer surface rather than the eight-line include list: append
# every local .c fragment the aggregator names and fail closed if one vanished.
$rendererDir = Split-Path -Parent $rendererPath
$rendererIncludes = @([regex]::Matches(
    $renderer, '(?m)^#include\s+"([^"]+\.c)"\s*$'))
if ($rendererIncludes.Count -eq 0) {
    throw 'nds_renderer.c has no implementation includes to inspect.'
}
foreach ($match in $rendererIncludes) {
    $includePath = Join-Path $rendererDir $match.Groups[1].Value
    if (-not (Test-Path -LiteralPath $includePath -PathType Leaf)) {
        throw "Renderer translation-unit include is missing: $($match.Groups[1].Value)"
    }
    $renderer += "`n" + (Get-Content -LiteralPath $includePath -Raw)
}
if (-not $renderer.Contains('glColor((rgb)color);')) {
    throw 'Particle draw lost source prim-color modulation.'
}

# The generator's Yoster rows are gated on NDS_STAGE_YOSTER in ITS OWN
# environment, so --check has to be run with the same flags the on-disk pack was
# baked with or it compares a flag-on pack against a flag-off bake and calls it
# stale. That is not hypothetical: every shipped configuration has Yoster on,
# and this check ran with an empty environment, so it reddened the whole
# Boundary profile on 2026-09-04 against a pack that was correct.
#
# The flags stamp the Makefile writes beside the pack is the authority -- it
# records what the bake actually used, so the checker follows the build instead
# of hardcoding a value that would go stale the moment a stage is turned off.
$flagsStampPath = Join-Path $root 'src/nds/generated/nds_particle_banks.flags.stamp'
$yosterFlag = '0'
if (Test-Path -LiteralPath $flagsStampPath -PathType Leaf) {
    $yosterFlag = ((Get-Content -LiteralPath $flagsStampPath -Raw).Trim())
    if ($yosterFlag -notmatch '^[01]$') {
        throw "Particle bank flags stamp is not 0 or 1: '$yosterFlag'"
    }
}
$previousYoster = $env:NDS_STAGE_YOSTER
$env:NDS_STAGE_YOSTER = $yosterFlag
try {
    & $Python $generator --repo-root $root --check
    if ($LASTEXITCODE -ne 0) {
        throw ('Generated particle bank pack differs from its BattleShip ' +
               "sources (checked with NDS_STAGE_YOSTER=$yosterFlag).")
    }
} finally {
    $env:NDS_STAGE_YOSTER = $previousYoster
}

$report = Get-Content -LiteralPath $reportPath -Raw | ConvertFrom-Json

# Enumeration. These are derived, not declared: the P1 effect seams are the
# explicit P1_PARTICLE_SEAMS list plus the census substitutes, and the rest is
# the bank's own spawn graph. A moved count is a finding to explain, never a
# number to edit into place. 2026-07-31: 22 -> 41 seams, 55 -> 87 scripts,
# because seeding from census.SUBSTITUTES alone described the effects Task 39
# REPLACES, not the ones that still need a script -- the runtime reject ring
# caught two P1 effects (Fox blaster glow, Results confetti) marked UNREACHABLE.
# 2026-08-01: 41 -> 45 seams, 87 -> 92 scripts, 31 -> 33 textures, and the same
# ring caught it again -- script 88 / bank 9 / reason 4 (slot holds the inert
# script) 49 times a match. ndsFTParamMakeSourceEffect began routing the
# motion-script kinds, so DustLight, DustHeavy, DustHeavyDouble and MusicNote
# became live seams whose scripts had never been packed. Fixing the seam list
# took the reject count to 0 and raised script starts 137 -> 226 with root
# spawns 251 -> 340, the same +89 on both, which is what a rejected start
# turning into a real one looks like.
# 2026-08-12: 45 -> 48 seams, 92 -> 93 scripts, 33 -> 34 textures, from
# BUGS.md "Missing fire burn effects". nEFKindFlameLR / FlameRandom /
# FlameStatic began routing to their real makers instead of the generic HitFire
# substitute, so the three Flame seams became live and pulled in script 0x12 and
# its texture 12. THIS CHECK WAS RED FROM THAT MOMENT and nothing noticed until
# the row was re-opened -- the acceptance that closed it never ran Boundary.
# 2026-08-30: 48 -> 49 seams, 93 -> 96 scripts, 34 -> 35 textures. The
# four-fighter reject ring caught efManagerImpactShockMakeEffect requesting
# source script 0x25; adding that natural seam closes over 0x25/0x23/0x24 and
# texture 30.
# 2026-09-09: 49 -> 50 seams, 96 -> 99 scripts, 35 -> 38 textures. Heart /
# healing sparkles enter through efManagerHealSparklesMakeEffect script 0x0E,
# whose source spawn graph closes over 0x0C/0x0D and textures 6/7/8.
# 2026-09-12: 50 -> 55 seams, 99 -> 110 scripts, 38 -> 41 textures. Restored
# stock snap/steal, battle-score and egg-break public forwards add direct roots
# 0x26/0x75/0x76/0x43/0x44/0x54 plus their source bytecode children.
# 2026-09-21: 55 -> 56 seams, 110 -> 111 scripts, 41 -> 42 textures. Pikachu's
# Thunder self-hit burst enters through efManagerThunderAmpMakeEffect, direct
# root 0x74, which brings one texture with it. Its kind (nEFKindThunderAmp) was
# being answered by the generic HitElectric sprite, so the maker had no caller
# and the seam derivation never saw it -- BUGS.md "Down-B blue self-hit
# explosion missing".
# 2026-10-04: 56 -> 61 seams, 111 -> 118 scripts, 42 -> 46 textures. The
# Sector Z four-CPU reject ring caught 0x69 (efManagerItemSpawnSwirlMakeEffect,
# itmanager.c:472) failing closed with reason 4; the P1 roster/items cut was
# hiding every public maker outside it. DustCollide, ItemSpawnSwirl, KirbyStar,
# Psionic and Ripple join, and the generator now refuses an unlisted maker.
# A moved count is a finding to explain, never a number to edit into place.
if (([int]$report.source.script_count -ne 119) -or
    ([int]$report.source.texture_count -ne 47) -or
    (@($report.reach.reachable_scripts).Count -ne 118) -or
    (@($report.reach.packed_textures).Count -ne 46) -or
    (@($report.reach.p1_seams).Count -ne 61)) {
    throw ('Particle bank enumeration changed: ' +
        "$(@($report.reach.reachable_scripts).Count)/$([int]$report.source.script_count) scripts, " +
        "$(@($report.reach.packed_textures).Count)/$([int]$report.source.texture_count) textures, " +
        "$(@($report.reach.p1_seams).Count) seams.")
}
$healSeed = @($report.reach.seed_scripts.'14')
$healSpawn = @($report.reach.spawn_edges.'14')
if (($healSeed -join ',') -ne 'efManagerHealSparklesMakeEffect' -or
    ($healSpawn -join ',') -ne '12,13' -or
    (@($report.reach.reachable_scripts) -notcontains 12) -or
    (@($report.reach.reachable_scripts) -notcontains 13) -or
    (@($report.reach.reachable_scripts) -notcontains 14) -or
    (@($report.reach.packed_textures) -notcontains 6) -or
    (@($report.reach.packed_textures) -notcontains 7) -or
    (@($report.reach.packed_textures) -notcontains 8)) {
    throw ('Heal-sparkle closure changed: seed [' + ($healSeed -join ',') +
        '], spawn [' + ($healSpawn -join ',') + '].')
}

# These seventeen P1 seams route to the display-list effect path
# (efManagerMakeEffect*), not to the particle bank, so the bank cannot change
# what they draw. Pinned so a future edit cannot quietly claim otherwise.
$expectedDisplayListSeams = @(
    'efManagerCatchSwirlMakeEffect',
    'efManagerDamageSlashMakeEffect',
    'efManagerDamageSpawnMDustMakeEffect',
    'efManagerDamageSpawnMDustRandomMakeEffect',
    'efManagerDamageSpawnOrbsMakeEffect',
    'efManagerDamageSpawnOrbsRandomMakeEffect',
    'efManagerDamageSpawnSparksMakeEffect',
    'efManagerDamageSpawnSparksRandomMakeEffect',
    'efManagerFireSparkMakeEffect',
    'efManagerFoxEntryArwingMakeEffect',
    'efManagerFoxReflectorMakeEffect',
    'efManagerImpactAirWaveMakeEffect',
    'efManagerImpactWaveMakeEffect',
    'efManagerMarioEntryDokanMakeEffect',
    'efManagerRebirthHaloMakeEffect',
    'efManagerReflectBreakMakeEffect',
    'efManagerShieldMakeEffect')
$actualDisplayListSeams = @($report.reach.p1_seams_without_bank_scripts)
if (($actualDisplayListSeams -join ',') -ne ($expectedDisplayListSeams -join ',')) {
    throw "Particle-bank seam split changed: $($actualDisplayListSeams -join ',')"
}

# linked_bytes did NOT move when the reachable set went 55 -> 87. It cannot:
# the bytecode bank ships whole and byte-identical (it is position-independent
# source data), and reachability is expressed only in the offset table, whose
# size is fixed at one entry per source script. Growing the P1 seam list
# therefore costs ROM and NitroFS payload, never arena -- which is why the
# corrected seam list could be generous rather than minimal.
#
# 2026-08-01 confirms that prediction a second time: 87 -> 92 scripts and
# 31 -> 33 textures moved every payload number below and left linked_bytes at
# 12195 and script_bank_bytes at 10912 exactly. index_table_bytes is also fixed
# at 1283 for the same reason -- one entry per SOURCE script id, not per packed
# one. Only the two byte counts that cost arena are allowed to be constants
# here in spirit; the rest are pinned so a payload change has to be noticed.
#
# 2026-08-12 does it a third time, and the prediction holds exactly: the three
# Flame seams took textures 33 -> 34, so every texture-payload number moved and
# script_bank_bytes, index_table_bytes and linked_bytes did not. The whole
# +6,272 is NitroFS asset, which by the note below does NOT compete with the
# boot-time arena search -- arena_headroom_bytes and spare_bytes are unchanged.
# Same red-since-the-fire-fix story as the enumeration above.
# 2026-08-30: ImpactShock adds texture 30 and moves only the NitroFS texture
# payload again. linked_bytes, script_bank_bytes, index_table_bytes, arena
# headroom and spare stay fixed exactly as the accounting predicts.
# 2026-09-09: HealSparkles adds source textures 6/7/8. The packed NitroFS
# payload grows 2,336 bytes; linked/index/script bytes and arena accounting do
# not move.
# 2026-09-12: restored weak-stub bodies add source textures 23/32/44. The
# NitroFS texture payload grows again; linked/index/script bytes and arena
# accounting remain unchanged.
# 2026-09-21: Pikachu's Thunder self-hit burst (script 0x74) adds one source
# texture. +12,328 source / +12,288 DS texel / +32 palette, so pack and asset
# both grow 12,320 -- and script_bank_bytes, index_table_bytes, linked_bytes,
# arena_headroom_bytes and spare_bytes do not move at all, which is the same
# NitroFS-only accounting every row above describes. The burst was previously
# replaced by the generic HitElectric sprite.
# 2026-10-04: the five public makers' textures (26, 42, 43 and the second
# Kirby-star frame set) add +6,264 source / +6,528 DS texel / +96 palette;
# pack and asset grow 6,624 and the linked/arena numbers again do not move.
if (([int64]$report.bytes.script_bank_bytes -ne 10912) -or
    ([int64]$report.bytes.source_texture_bytes -ne 314272) -or
    ([int64]$report.bytes.ds_texture_bytes -ne 218624) -or
    ([int64]$report.bytes.ds_texture_data_bytes -ne 217280) -or
    ([int64]$report.bytes.ds_palette_bytes -ne 1504) -or
    ([int64]$report.bytes.payload_bytes -ne 229696) -or
    ([int64]$report.bytes.index_table_bytes -ne 1283) -or
    ([int64]$report.bytes.pack_bytes -ne 230979) -or
    ([int64]$report.bytes.asset_bytes -ne 218784) -or
    ([int64]$report.bytes.linked_bytes -ne 12195) -or
    ([int64]$report.bytes.arena_headroom_bytes -ne 210320) -or
    ([int64]$report.bytes.spare_bytes -ne 198125)) {
    throw ('Particle bank footprint changed: pack ' +
        "$([int64]$report.bytes.pack_bytes), linked " +
        "$([int64]$report.bytes.linked_bytes), asset " +
        "$([int64]$report.bytes.asset_bytes), spare " +
        "$([int64]$report.bytes.spare_bytes).")
}
# Only the LINKED half competes with the boot-time taskman arena search. The
# whole pack did, until 2026-07-31: at 95,043 bytes the fine search bottomed out
# at its 0x130000 floor and the first battle allocation (4,896 asked, 4,032
# free) hung the ROM in syTaskmanMalloc. Charging the NitroFS payload here again
# would re-arm exactly that failure.
if ([int64]$report.bytes.linked_bytes -ge [int64]$report.bytes.arena_headroom_bytes) {
    throw 'Particle bank pack no longer fits measured arena headroom.'
}
if (([int64]$report.bytes.linked_bytes + [int64]$report.bytes.asset_bytes) -ne
    [int64]$report.bytes.pack_bytes) {
    throw 'Particle bank linked + asset bytes do not account for the pack.'
}
# The DRAW path's payload, which is a different question from the pack above:
# these bytes go into texture VRAM, not into NitroFS-and-forget.
#
# HALVING IT WAS TRIED AND REFUTED, 2026-08-01. With the 32,768-byte sheet
# resident, ndsRendererHardwareResolveStageSourceFrameTexture fails about one
# frame in ten -- reject site 2, 196 times in a 566-frame match -- each failure
# rejecting the native stage owner and dropping that frame onto the generic
# renderer at five or more VBlanks. 128x64 freed 16,384 bytes of texture VRAM
# and kept both textures a live match was measured drawing, and the rejections
# did not move AT ALL: 196 and 197, to the digit, on both sheets. So the
# stage's resolve is not failing for want of VRAM, and the coverage reduction
# (9 of 31 textures instead of 16) bought nothing and was reverted.
#
# A texture that is not admitted draws NOTHING -- it never draws something
# else -- and raises gNdsParticleQuadMissCount, so the excluded list is
# reported by name and a coverage loss is a number rather than a silent gap.
#
# 2026-08-01, second change: Dream Land's bank joined the sheet. Its texture 2
# -- 16x16 with four frames, the one grPupupuWhispyLeavesMakeEffect and
# grPupupuWhispyDustMakeEffect both draw -- is admitted at
# NDS_PARTICLE_QUAD_PUPUPU_STRIDE + 2 = 66, because texture 2 names a different
# image in each bank.
#
# 2026-08-01, third change, and it is a REGRESSION FIX. Admitting 66 evicted
# common textures 0 and 9, on the reasoning that "a measured match has never
# drawn them (the use mask has only ever reported 22 and 27)". That reasoning
# was reading a SINGLE-CPU mask, where Mario stands still. The first both-CPU
# soak on that atlas reported the mask as 0x08400007 -- bits 0, 1, 2, 22, 27 --
# and 127,989 QuadMisses against 2,725 emitted quads: texture 0 carries almost
# every particle a moving match draws. QUAD_MEASURED_LIVE is regraded to
# (0, 1, 2, 22, 27), and texture 0 only fits because atlas cells are now capped
# at 16x16 (QUAD_CELL_MAX): at its source 32x32 it takes a shelf of its own and
# wastes half of it, which is what pushed it off the sheet. Texture 1 is in the
# mask but has no image in the pack at all (width 0), so it can never be
# admitted and fails closed.
#
# 2026-08-01, fourth change: with the bank drawing correctly for the first time,
# a soak reported 3,741 strided draws of which 2,084 missed at pre-stride ids 0
# and 1 -- Dream Land draws ALL THREE of its textures, not only the sheet its
# two named scripts reference. All three are admitted now (64/65/66); it cost
# common textures 3 and 9, neither of which any measured match has drawn.
# 2026-08-01, fifth change: the upward-star KO runs efcommon script 0x5C,
# which requests texture 24. Its focused run reported one miss and zero quads;
# the 16x16 source cell fits the last 128 bytes when reduced to 8x8.
#
# 2026-08-01, sixth change, and the only one that bought room instead of
# spending it: the sheet was RGB5A1 at 2 bytes a texel and 1-bit alpha, and is
# now A5I3 (GL_RGB8_A5) at 1 byte, so the SAME 8,192-byte allocation holds twice
# the texels -- 64x64 -> 128x64, 27 frames -> 53, admitted 14 -> 23, and a soak
# put misses at 528 of 95,878 particles where they had been 1,343. 8,192 is the
# measured hard bound on the ALLOCATION, not on the texel count: 16,384, 32,768
# and a second 8 KiB page each broke stage texture resolves with VRAM free, so
# doubling the texel yield inside it is the only lever that has ever worked.
# A5I3 costs colour resolution the particle path does not use -- the quad pass
# runs in modulation mode and glColors pc->primcolor, so the sheet only ever
# carried shape. Admitted rose again to include 3, 4, 5, 9, 11, 13, 14, 15, 16,
# 21 and 37; the thirteen still out are long animations (28 is 20 frames, 25 is
# 15, 17 and 29 are 10) and no packing wins them inside 8,192.
#
# 2026-08-02: 128x128 was tried at the owner's request and REVERTED after one
# measured soak. The atlas itself uploaded (AtlasFailCount 0, AtlasBytes 16,400)
# and misses fell 684 -> 0, but everything allocating after it broke --
# ViolationCount 0 -> 1, StagePrepareBuildCount 2 -> 244, and the Results
# scoreboard panel disappeared. The generator carries the full note. These
# numbers are a record of what was measured safe, not a preference.
#
# 2026-08-02, eighth change, and it is the one that finally closed the misses
# WITHOUT touching the allocation: FRAME DECIMATION. The same 3.5-minute soak
# that killed 128x128 also named the casualties -- QuadMissMask gave textures
# 17, 25, 29, 33, 34, 38, 40, 41, 45, refused 100% of the time they were asked
# for, and those are DustDash ("running foot dust"), DamageFire ("fireball hit"),
# DamageNormalLight/Heavy, SparkleWhite(Multi), DamageCoin and SetOff -- the
# BUGS.md row almost verbatim. They were excluded for FRAME COUNT, not size, so
# the generator now packs an evenly-spaced subset of each animation and the
# runtime lookup returns the nearest EARLIER packed frame. Admitted 23 -> 33,
# every measured-live texture in, and atlas_bytes is UNCHANGED at 8,192 -- which
# is the property that matters, because the allocation is what broke twice.
# The cap is searched, not pinned (generator: QUAD_FRAME_CAP), so this asserts
# the OUTCOME rather than the setting.
#
# 2026-08-02, ninth change: RESOLUTION TAKES PRIORITY OVER FRAME RATE, because
# the owner's verdict on the decimation pass above was "better but looks
# extremely pixelated and low quality". The generator's search now tries the
# full 16x16 cell for long animations before falling back to 8x8, and takes the
# first setting that seats the whole live set -- which is 16x16 at one frame.
# Every effect BUGS.md names goes 8x8 -> 16x16, i.e. four times the texels per
# frame, and the allocation is STILL 8,192. 54 frames -> 32 and 8,000 texels ->
# 6,592 are both consequences of one frame per texture, not of a smaller sheet.
# 33 -> 32 admitted: the one that drops is not in QUAD_MEASURED_LIVE, which the
# live-set assertion below is what actually guards.
# 2026-08-02, tenth change: the shield and the respawn pad joined the sheet.
# Neither is a particle -- they are GObj effects the port drew as untextured
# procedural discs, which is what BUGS.md's "Shield VFX is not correct" and
# "not using correct asset for the revival platform" were about -- but the quad
# sheet is the port's only textured alpha-blended camera-facing draw, so their
# real source textures ride it at SOURCE_QUAD_TEXTURE_STRIDE.
#
# THE ADDITION COSTS THE EXISTING SHEET NOTHING, and that was established
# offline before a ROM was spent: at their native 16x32 and 32x16 the shelf
# packer drops texture 41, which IS in QUAD_MEASURED_LIVE, so native resolution
# is not affordable at any frame cap. At the default 16-texel cap both seat with
# all 32 previous rows still admitted -- 32 -> 34 admitted and 6,592 -> 6,848
# texels is exactly the two new cells (8x16 and 16x8) and nothing displaced.
# 8,192 IS STILL THE BOUND, AND 2026-08-03 MEASURED WHY IT IS NOT ABOUT CAPACITY.
#
# The sheet was taken to 128x256 / 32,768 with QUAD_CELL_MAX at the source's 32,
# funded by 74,496 bytes freed from the static battle corpus (22 of its 24
# textures are sixteen-colour CI4 sources that were stored at two bytes a texel).
# Capacity was therefore NOT short -- 110,336 bytes free against 60,416 before --
# and it broke anyway:
#
#   FPS 27.8 -> 8.6, logic 55.6 Hz -> 17.2 Hz, and flat UNTEXTURED WHITE on the
#   platform edge and lower-left -- the stage's texture resolve failing and
#   dropping every frame onto the generic renderer, exactly the "correct
#   geometry, untextured pond" signature PORTING.md already records at 4.2 FPS.
#   artifacts/visibility/2026-08-03_atlas32k-candidate.png against
#   artifacts/visibility/2026-08-03_atlas8k-reverted.png.
#
# THAT 32 KB READING WAS CONFOUNDED AND IS WITHDRAWN. The run that produced it
# had the static repack enabled at the same time, and the repack was ITSELF
# failing at runtime -- the prepare asserted the corpus straddles texture banks
# A and B, which shrinking it to 61,696 bytes stopped being true, so residency
# reported zero keys and zero bytes. A stage whose static textures never became
# resident renders untextured, which is precisely the symptom that was charged
# to the atlas. Two variables, one of which independently explains the picture.
#
# The bank mask is derived from preparedBytes now (nds_renderer.c), and the
# atlas takes the route the note above already named: FOUR separate 8,192-byte
# allocations rather than one of 32,768. Same texels, and every one of them is
# the block size that has never been refused. What it buys is the owner's row --
# every admitted cell is at its SOURCE resolution, cell cap 64, no reduction
# anywhere: the shield seats at its native 16x32 and the respawn halo at 32x16,
# the two that "is not affordable at any frame cap" was written about.
#
# The sheet SIZE is the invariant here, not the total. A change that grows
# atlas_bytes by raising sheet_bytes is re-running a measured failure; a change
# that grows it by adding sheets is not.
#
# 2026-08-07: the accepted native fireball quad moved its CI4 16x16 texture out
# of the shared A3I5 quad sheet and into its bit-exact GL_RGB16 own-texture path.
# That deliberately removes one admitted frame and 512 bytes from this report;
# the four 8,192-byte sheet allocations and every measured particle texture stay
# unchanged.
#
# 2026-08-14: 31 -> 34 admitted, 27,520 -> 30,592 texels, INSIDE THE SAME FOUR
# 8,192-byte allocations. Nothing about the VRAM contract moved. What moved is
# the packer: it was a shelf packer that abandoned a shelf whenever the cell
# height changed, so the sheet held 27,520 of 32,768 texels and still refused
# every 1,024-texel candidate, because the 5,248 free texels were 16-tall shelf
# tails no 32x32 cell could use. First-fit-decreasing over an occupancy bitmap
# seats shield-break texture 4 and side-KO textures 11 and 14 -- BUGS.md's open
# P1 coverage row -- in space the atlas already owned. cell_cap stays 64 and
# frame_cap stays 1, so no admitted texture gives up resolution or frames.
#
# The excluded set depends on the bake, so read it from the same flags stamp
# the pack check above used rather than hardcoding one configuration's answer.
# 2026-09-21: texture 46 joins the deferred set. It arrives with Pikachu's
# Thunder self-hit burst (script 0x74), which now takes the SOURCE particle
# path and reads its texels from the packed NitroFS pack, not from this 2D
# quad sheet -- so being outside the sheet is the intended state for it, and
# it evicted nothing: the admitted count and every admitted cell are unchanged.
# 46 LEFT THIS LIST ON 2026-09-22, and it is the owner's bug being closed.
# ThunderAmp's texture was excluded while its script and texels were packed, so
# Pikachu's down-B self-hit burst drew nothing -- gNdsParticleQuadFirstRow[46]
# read 0xFF and ndsParticleQuadFrameFor returned NULL. The quad sheet is the
# only draw path a common-bank particle has, so being off the sheet is not a
# benign deferral for it. It is admitted at 16x16 under
# QUAD_THUNDER_AMP_CELL_MAX and takes 256 B and one frame in both bakes,
# displacing nothing: the excluded SET is unchanged.
# 2026-10-04: THE SET IS EMPTY, and the generator now refuses to bake any
# other answer. 28 (DamageElectric), 35/36 (half of DamageNormalLight's
# variants) and 31 (Purin's music notes) were the P1-era deferrals; P2 reaches
# all four, and each drew nothing (owner r75: "missing VFX again").
$expectedExcluded = @()
$actualExcluded = @($report.quads.excluded |
    ForEach-Object { [int64]$_.texture } | Sort-Object)
if (([int64]$report.quads.atlas_width -ne 128) -or
    ([int64]$report.quads.atlas_height -ne 64) -or
    ([int64]$report.quads.sheet_bytes -ne 8192) -or
    # 2026-10-23, P8 loop V: nine base sheets, uploaded at battle prepare as
    # before, then seven animation sheets (the countdown's 57,344 bytes)
    # holding 92 frames of 25 textures the base cells lack, the ones a 30 Hz
    # present shows, at 0.75x (44,784 texels), in QUAD_ANIMATION_PRIORITY
    # order, uploaded after the countdown.
    # Same day (owner: the dusts at 0.5x; "Anything not using 0.75x
    # textures?"): frame 0 at 0.75x too, so the frame-0 cells take seven of
    # the nine prepare sheets and the other two hold animation frames; the
    # set packs largest cells first: 108 frames of 28 textures (60,272
    # texels), the dusts' at 32x32.
    # P8 V5: an eighth animation sheet in the room a VS battle's bank C loan
    # adds: 115 frames of all 31 animated textures (67,472 texels), StockSnap,
    # PK Fire and Yoshi's egg joining.
    ([int64]$report.quads.base_sheets -ne 9) -or
    ([int64]$report.quads.animation_sheets -ne 8) -or
    ([int64]$report.quads.animation_texels -ne 67472) -or
    # 2026-12-24: three soft sheets behind them (QUAD_SOFT_SHEETS): 14 frames
    # at twice the source's size, whose coarse cells stay where they are.
    ([int64]$report.quads.soft_sheets -ne 3) -or
    ([int64]$report.quads.sheets -ne 20) -or
    ([int64]$report.quads.atlas_bytes -ne
        ([int64]$report.quads.sheets * [int64]$report.quads.sheet_bytes)) -or
    ([int64]$report.quads.cell_cap -ne 64) -or
    # 2026-08-30: ImpactShock texture 30 occupies one 32x32 cell in the
    # already-resident four-sheet atlas: 30,592 -> 31,616 used texels.
    # 2026-08-31: Results confetti texture 22 is a two-frame source animation;
    # its missing second 16x16 A3I5 cell adds 256 texels, 31,616 -> 31,872,
    # and 35 -> 36 admitted frames without changing the four-sheet allocation.
    # 2026-09-13: the two bakes no longer total the same. Since the 09-12
    # weak-stub textures 23/32/44 joined the five-sheet atlas, ImpactShock 30
    # fits in BOTH bakes and only the Yoster rows (texture 192, one 32x32
    # cell, one frame) separate them: Yoster-on 37,376 B / 48 frames / 43
    # admitted, Yoster-off 36,352 B / 47 / 42. Boundary builds the shell
    # (Yoster-on) and the four-CPU stress target (Yoster-off) into the SAME
    # shared generated outputs, so this pin follows the bake's flags stamp
    # like the excluded set below instead of blessing whichever target
    # baked last.
    # 2026-09-08: the item bank lands (itmanager.c:150 registration was missing
    # and BSS-zero aliased Whispy's bank): texture 224 (flame, 16x16x1) and 225
    # (smoke, 8x8x4, full arc) add 512 texels, 31,872 -> 32,384 of 32,768, and
    # 36 -> 41 frames, in the same four allocations, evicting nothing. Both
    # bakes total the same: the Yoster-off bake swaps 192 for 30 at identical
    # cost, as before.
    # 2026-09-09: HealSparkles texture 7 is capped through the existing cell
    # ladder at 8x8 and keeps both source frames (128 texels); texture 8 stays
    # 16x16 (256). Their exact 384-texel total fills the existing Yoster/item
    # residual without displacing any prior admitted texture: 32,768/32,768.
    # 2026-09-18: Ness's particles_unk1 bank adds exactly two source-sized
    # 32x32 atlas cells (keys 160/161). The current one-frame cap therefore
    # adds 2,048 bytes, two admitted rows and two packed frames to BOTH bakes;
    # it displaces none of the standing deferred textures below.
    # 2026-09-22: ThunderAmp's texture 46 is admitted at 16x16 in both bakes.
    # The frame cap at this rung is 1, so it costs 256 B, one packed frame and
    # one admitted row, and evicts nothing -- 39,680 of 40,960 with Yoster on.
    # 2026-10-04: the item flame (224) and smoke (225) go to source size,
    # 32x32x1 and 32x32x4 (were 16x16 and 8x8, 2:1 and 4:1 under the owner's
    # 0.8x bar; r74 "fire looks low quality"): +4,608 B in both bakes, in a
    # sixth 8,192-byte sheet; no other cell moves and nothing is evicted.
    # 2026-10-04: Yoshi's egg-explosion bank (keys 176/177: 64x64 and 32x32)
    # and Kirby's inhale-wind bank (208..210: 32x32, 16x16, 8x8) land at
    # source size, one frame each at the cap: +6,464 B, five frames and five
    # rows in both bakes, in a seventh sheet; nothing is evicted.
    # Then the four deferred textures (28/31/35/36) join at 32x32x1: +4,096 B,
    # four frames, four rows; grey and coloured cells pack on separate sheets.
    # Then the five new seams' textures (9's twin 26, 42, 43 and 1's ripple)
    # join and Dream Land's three cells leave (Whispy draws natively):
    # +1,792 B net, one frame and one row.
    # 2026-10-22: the explosion (texture 29) keeps all ten frames at 24x24
    # (owner pick; was frame 0 alone at 32x32) in an eighth 8,192-byte sheet:
    # +4,736 B and nine frames in both bakes; nothing else moves or leaves.
    # Then SparkleWhite (texture 45) likewise, nine frames at 24x24 in a ninth
    # sheet: +4,160 B and eight frames in both bakes.
    # 2026-10-23 (P8 loop V): `bytes` stays the base cells'; the animation
    # sheets add 92 frame rows in both bakes. Same day, the base cells at
    # 0.75x (QUAD_BASE_SCALE): 65,536 -> 41,904 B (Yoster off 41,328), and
    # the animation rows 92 -> 108. P8 V5: an eighth animation sheet seats
    # StockSnap, PK Fire and Yoshi's egg: +7 rows in both bakes.
    ([int64]$report.quads.bytes -ne $(if ($yosterFlag -eq '1') { 41904 } else { 41328 })) -or
    ([int64]$report.quads.frame_count -ne $(if ($yosterFlag -eq '1') { 207 } else { 206 })) -or
    (@($report.quads.admitted).Count -ne $(if ($yosterFlag -eq '1') { 56 } else { 55 })) -or
    # 7 -> 4 on 2026-08-14, and those four are QUAD_P1_DEFERRED rather than
    # packer casualties: 28/31/35/36 are reachable but outside the Mario-vs-Fox
    # items-off milestone, and they are held out BY NAME because the sheet now
    # has room for two of them. That room is not free on a paletted sheet --
    # admitting 31 and 35 measured texture 33 (DamageNormalLight) 39% worse.
    #
    # 2026-09-04: pin the SET, not the count, and make it follow the bake.
    # Yoster's rows take a 32x32 cell the atlas does not have -- 31,872 of
    # 32,768 texels are used, leaving 896 against the 1,024 a cell needs -- so
    # the Yoster-on bake evicts texture 30 (ImpactShock) and excludes five.
    # The count alone could not see that: 07f1a80b07b pinned four with 30
    # admitted, a00d6c2c6a4 rebaked five under different flags and left the pin
    # behind, and a checker comparing only counts would have missed an eviction
    # that swapped one texture for another at identical totals. The eviction is
    # a real visual loss and is tracked in docs/BUGS.md; it is pinned here so it
    # stays visible rather than silently blessed.
    ($expectedExcluded -join ',') -ne ($actualExcluded -join ',')) {
    throw ('Particle quad sheet changed: ' +
        "$([int64]$report.quads.sheets)x$([int64]$report.quads.sheet_bytes) B, " +
        "cell cap $([int64]$report.quads.cell_cap), " +
        "$([int64]$report.quads.bytes) B used, " +
        "$([int64]$report.quads.frame_count) frames, " +
        "$(@($report.quads.admitted).Count) admitted, excluded [" +
        ($actualExcluded -join ',') + "] where NDS_STAGE_YOSTER=" +
        "$yosterFlag expects [" + ($expectedExcluded -join ',') + '].')
}
$ness = $report.ness
$nessCells = @($report.quads.admitted_cells | Where-Object {
        ([int64]$_.texture -eq 160) -or ([int64]$_.texture -eq 161)
    })
if (($null -eq $ness) -or
    ([int64]$ness.script_bank_bytes -ne 512) -or
    ([int64]$ness.script_count -ne 4) -or
    ([int64]$ness.texture_count -ne 2) -or
    ([int64]$ness.quad_stride -ne 160) -or
    ($nessCells.Count -ne 2) -or
    (($nessCells | Where-Object { [int64]$_.bytes -ne 576 }).Count -ne 0)) {
    throw ('Ness PK Fire particle bank changed: scripts=' +
        "$($ness.script_count) textures=$($ness.texture_count) stride=" +
        "$($ness.quad_stride) cells=$($nessCells.Count).")
}
# Yoshi's and Kirby's fighter banks: whole banks, every cell at 0.75x of its
# source (QUAD_BASE_SCALE, 2026-10-23) but Kirby's 8x8, which stays.
foreach ($pin in @(
        @{ Name = 'yoshi'; Bytes = 336; Scripts = 4; Textures = 2; Stride = 176
            Cells = @{ 176 = 2304; 177 = 576 } },
        @{ Name = 'kirby'; Bytes = 992; Scripts = 13; Textures = 3; Stride = 208
            Cells = @{ 208 = 576; 209 = 144; 210 = 64 } })) {
    $bank = $report.($pin.Name)
    $cells = @($report.quads.admitted_cells | Where-Object {
            $pin.Cells.ContainsKey([int]$_.texture) })
    $wrong = @($cells | Where-Object { [int64]$_.bytes -ne $pin.Cells[[int]$_.texture] })
    if (($null -eq $bank) -or
        ([int64]$bank.script_bank_bytes -ne $pin.Bytes) -or
        ([int64]$bank.script_count -ne $pin.Scripts) -or
        ([int64]$bank.texture_count -ne $pin.Textures) -or
        ([int64]$bank.quad_stride -ne $pin.Stride) -or
        ($cells.Count -ne $pin.Cells.Count) -or ($wrong.Count -ne 0)) {
        throw ("$($pin.Name) particle bank changed: scripts=" +
            "$($bank.script_count) textures=$($bank.texture_count) stride=" +
            "$($bank.quad_stride) cells=$($cells.Count).")
    }
}
if ([int64]$report.quads.bytes -gt [int64]$report.quads.atlas_bytes) {
    throw 'Particle quad atlas holds more texels than it has.'
}
$confettiTexture = @($report.textures | Where-Object {
        ([int64]$_.texture -eq 22)
    })
$confettiCell = @($report.quads.admitted_cells | Where-Object {
        ([int64]$_.texture -eq 22)
    })
if (($confettiTexture.Count -ne 1) -or
    ([int64]$confettiTexture[0].frames -ne 2) -or
    ($confettiCell.Count -ne 1) -or
    ([int64]$confettiCell[0].frames -ne 2)) {
    throw ('Results confetti texture 22 must preserve both source frames; ' +
        "source=$($confettiTexture[0].frames) atlas=$($confettiCell[0].frames)")
}
$heal7 = @($report.quads.admitted_cells | Where-Object { [int64]$_.texture -eq 7 })
$heal8 = @($report.quads.admitted_cells | Where-Object { [int64]$_.texture -eq 8 })
if (($heal7.Count -ne 1) -or ($heal8.Count -ne 1) -or
    ([int64]$heal7[0].width -ne 8) -or ([int64]$heal7[0].height -ne 8) -or
    ([int64]$heal7[0].frames -ne 2) -or
    ([int64]$heal8[0].width -ne 12) -or ([int64]$heal8[0].height -ne 12) -or
    ([int64]$heal8[0].frames -ne 1)) {
    throw 'Heal-sparkle quad closure changed; expected texture 7 8x8x2 and texture 8 12x12x1.'
}
# 2026-12-24: the table names two more cells for texture 7, at the source's size, in
# room a base sheet has left (QUAD_SOURCE_SIZE_TEXTURES); the two above lie unused.
$healLarge = @($report.quads.source_size_cells)
if (($healLarge.Count -ne 2) -or
    (@($healLarge | Where-Object {
            ([int64]$_.texture -ne 7) -or ([int64]$_.w -ne 32) -or ([int64]$_.h -ne 32) -or
            ([int64]$_.sheet -ge [int64]$report.quads.base_sheets) }).Count -ne 0)) {
    throw 'Heal-sparkle cells changed; expected both frames of texture 7 at 32x32 on a base sheet.'
}
# Every common texture a both-CPU match was measured drawing and the pack can
# supply (1 has no image), plus Dream Land's leaf/dust sheet. If admission order
# ever drops one the effects stop appearing and nothing else would say so --
# which is exactly what happened on 2026-08-01 with texture 0.
#
# 15, 16, 17, 25, 29, 33, 34, 37, 38, 40, 41 and 45 joined on 2026-08-02 off the
# same soak's TextureUseMask. The nine of those that were also on QuadMissMask
# had been refused every single time for months while the only symptom was a
# BUGS.md row saying some effects "aren't played" -- a bare miss COUNT reads as
# 0.19% of draws and hides that, because a texture nobody can draw is
# binary-absent rather than thinned. This list is the guard that makes the next
# regrade fail loudly instead of quietly.
#
# 12 joined on 2026-08-12 and it is the sharpest instance of that argument yet.
# It is efManagerFlameLRMakeEffect's texture -- script 0x12, the fighter fire
# burn -- and it was excluded while packed, so every FlameLR particle in every
# burn drew nothing at all. Measured on build-c127-fire: QuadMissMask bit 12
# set, bit 15 (FlameRandom) clear, i.e. the burn was exactly half-drawn. No soak
# could have caught it earlier, because until the same cycle the burn could not
# happen at all; a use-mask regrade only sees the effects the run can produce.
# 64/65/66 (Dream Land) left 2026-10-04: Whispy's native path draws them from
# their own native textures, so their atlas cells were never read.
foreach ($id in @(0, 2, 10, 12, 13, 15, 16, 17, 18, 19, 20, 21, 22, 24, 25, 27,
                  29, 33, 34, 37, 38, 40, 41, 45)) {
    if (@($report.quads.admitted) -notcontains $id) {
        throw "Particle quad sheet dropped measured texture $id."
    }
}
# 2026-09-08: the item bank's strided keys. A use-mask regrade only sees
# effects the run can produce, and item publishers (Lizardon/Hitokage/Flower)
# do not run items-off -- the exact blindness that hid texture 12's burn.
# Pin both cells so a future admission cannot silently trade them away.
foreach ($id in @(224, 225)) {
    if (@($report.quads.admitted) -notcontains $id) {
        throw "Particle quad sheet dropped item texture $id."
    }
}
# BUGS.md's open P1 coverage row, closed 2026-08-14. 4 is efManagerShieldBreak's
# second child and 11/14 are the side-KO DeadExplode children, so each of them is
# an EFFECT that draws nothing at all while it has no cell -- the same
# binary-absent failure mode as texture 12's fire burn, not a thinned one. They
# are guarded here rather than folded into the measured-live list above because
# they were never observed in a soak: a shield break and a side KO are rare
# enough that a use-mask regrade is the wrong instrument for them, which is
# exactly how they stayed excluded while the packer was leaving 5,248 texels
# unusable.
foreach ($id in @(4, 11, 14)) {
    if (@($report.quads.admitted) -notcontains $id) {
        throw ("Particle quad sheet dropped P1 coverage texture $id " +
               '(shield break / side-KO DeadExplode).')
    }
}
$koCells = @($report.quads.admitted_cells | Where-Object {
        [int]$_.texture -in @(10, 13, 18, 19, 20, 21, 24) })
if ($koCells.Count -ne 7) {
    throw "KO particle atlas closure has $($koCells.Count) textures, expected 7."
}
# 8x8 was never "measured-safe", it was measured-AFFORDABLE: the KO closure's
# thirteen frames had to fit 896 free texels on the 8,192-byte sheet. Across
# four sheets the same closure seats at the source's own size, which is the
# whole point of the owner's "ALL VFX ... source quality or 0.8x reduction MAX"
# row. The guard that still matters is that every one of the seven is PRESENT
# and none of them is smaller than the 8x8 the KO burst was proven to draw at.
foreach ($cell in $koCells) {
    if (([int]$cell.width -lt 8) -or ([int]$cell.height -lt 8) -or
        ([int]$cell.width -gt 64) -or ([int]$cell.height -gt 64)) {
        throw ("KO particle texture $($cell.texture) cell is " +
            "$([int]$cell.width)x$([int]$cell.height), outside 8..64.")
    }
}
if ($report.checksums.source_sha256_lo -ne '0xa2a1e85f') {
    throw "efcommon source identity changed: $($report.checksums.source_sha256_lo)"
}
# The source checksum above is the half that would mean an asset swap, and it
# has not moved. This one is the packed table, and it moved on 2026-08-01 for
# the two deliberate reasons recorded above: the A5I3 sheet and four more P1
# seams. src/nds/nds_particle_banks.c carries the same pin as a _Static_assert,
# so the value lives in exactly two places and both have to be argued for.
#
# 0x179aea12 -> 0xd22b30b6 on 2026-08-12, for BUGS.md "Missing fire burn
# effects": the three Flame seams were packed, taking 92 -> 93 scripts and
# 33 -> 34 textures. The SOURCE checksum above did not move, which is the pair
# that says "same assets, different selection". src/nds/nds_particle_banks.c
# carries the same pin as a _Static_assert -- it was updated when the seams
# landed and THIS ONE WAS NOT, so the two places the comment above insists on
# disagreed and Boundary was red until the row was re-opened. If you change one,
# grep for the other.
#
# 0xd22b30b6 -> 0x4392ec95 on 2026-08-30. A real four-fighter match requested
# efManagerImpactShockMakeEffect's source script 0x25 once; reason-4 in the
# reject ring proved the reachability seed, not the source bank, was incomplete.
# Adding that maker closes over scripts 0x25/0x23/0x24 and texture 30.
# 0x4392ec95 -> 0x9362a565 on 2026-09-09. HealSparkles names script 0x0E,
# whose spawn children 0x0C/0x0D admit source textures 6/7/8.
# 0x9362a565 -> 0x0badfd59 on 2026-09-12. Restored public forwards.
# 0x0badfd59 -> 0x7071e21e on 2026-09-21. Pikachu's Thunder self-hit
# burst, script 0x74, plus the one texture it names. The SOURCE checksum
# did not move: same assets, different selection.
# 0x7071e21e -> 0x57d8d606 on 2026-10-04. The five public makers outside the
# P1 cut (DustCollide, ItemSpawnSwirl, KirbyStar, Psionic, Ripple): 111 -> 118
# scripts, 42 -> 46 textures. src/nds/nds_particle_banks.c carries the pin too.
if ($report.checksums.table_sha256_lo -ne '0x57d8d606') {
    throw "Packed particle table changed: $($report.checksums.table_sha256_lo)"
}

# Fidelity gate. Particles are soft blobs, so a source with graded alpha may
# only land in a DS format that carries graded alpha; PAL4/PAL16/PAL256 own one
# transparency bit and would turn a dust puff into a stencil. The 1-bit-alpha
# CI4 sources must stay bit-exact.
$gradedFormats = @('A3I5', 'A5I3')
$paletteFormats = @('PAL4', 'PAL16', 'PAL256')
$packed = @($report.textures | Where-Object { $_.packed })
# 34 -> 35 on 2026-08-30: texture 30, reached by ImpactShock script 0x25.
# HealSparkles makes three more source texture IDs reachable, 35 -> 38, but
# texture 6 is the source's zero-frame stub and deliberately has no DS image.
# The payload-row count therefore moves only 35 -> 37 for textures 7/8.
# 40 -> 41 on 2026-09-21: Pikachu's Thunder self-hit burst, script 0x74, names
# one more source texture.
# 41 -> 45 on 2026-10-04: the public makers outside the P1 cut name four more
# image textures (1 is still the source's image-less id).
if ($packed.Count -ne 45) {
    throw "Expected 45 packed image textures, found $($packed.Count)."
}
foreach ($texture in $packed) {
    if ($texture.source_graded_alpha) {
        if ($gradedFormats -notcontains $texture.ds_format) {
            throw ("Texture $($texture.texture) has graded source alpha but " +
                "packed as $($texture.ds_format).")
        }
        # 40 -> 48 on 2026-07-31, when the corrected P1 seam list brought
        # texture 29 (ten 32x32 RGBA32 frames, 1,872 distinct opaque colours)
        # into the reachable set at 46. That is the DS ceiling, not a bad pick:
        # A3I5's 32-entry palette is the widest graded-alpha format the hardware
        # has, and every alternative measures worse on the same image --
        # A5I3 78, PAL256 128.8, DIRECT16 128.0, PAL16 139.1, PAL4 160.3. Mean
        # error is 8.07 on a soft ten-frame explosion. Raise this only with the
        # same kind of per-format measurement; never to make a build pass.
        if ([double]$texture.max_error -gt 48.0) {
            throw ("Texture $($texture.texture) conversion error " +
                "$($texture.max_error) exceeds its budget.")
        }
    }
    else {
        if ($paletteFormats -notcontains $texture.ds_format) {
            throw ("Texture $($texture.texture) has 1-bit source alpha but " +
                "packed as $($texture.ds_format).")
        }
        # A CI4 source IS a palette, so a palette format must reproduce it
        # exactly. An IA4 source is 3-bit greyscale, and its intensities are
        # not BGR555 values: 36/109/182/218 land between 5-bit steps, so 4.0
        # is the hardware colour-depth floor and demanding 0 would only force
        # DIRECT16 at four times the bytes for no visible gain. Anything above
        # the floor means the palette dropped a colour -- which is what this
        # caught on 2026-07-31, when textures 9 and 22 sat in 3-colour PAL4 at
        # error 28 because "nothing is exact, take the cheapest" picked the
        # worst survivor.
        $budget = if ($texture.source_format -eq 'CI4') { 0.0 } else { 4.0 }
        if ([double]$texture.max_error -gt $budget) {
            throw ("Texture $($texture.texture) is 1-bit alpha " +
                "$($texture.source_format) with error $($texture.max_error), " +
                "over its $budget budget.")
        }
    }
    if (([int]$texture.ds_palette_entries -lt 1) -or
        ([int]$texture.ds_palette_entries -gt 255)) {
        throw ("Texture $($texture.texture) needs " +
            "$($texture.ds_palette_entries) palette entries, which does not " +
            'fit NDSParticleTexture.palette_entries.')
    }
}
$exact = @($packed | Where-Object { [double]$_.max_error -eq 0.0 }).Count
# 8 -> 9 on 2026-08-12. The ninth is texture 12, the FlameLR burn sprite: a
# 32x32 RGBA16 source that lands in PAL256 with 63 entries at zero error, so it
# joins this set rather than costing it anything.
# 10 -> 11 on 2026-10-04: one of the four textures the public makers outside
# the P1 cut bring in converts at zero error.
if ($exact -ne 11) {
    throw "Expected 11 bit-exact packed textures, found $exact."
}

$header = Get-Content -LiteralPath $headerPath -Raw
foreach ($token in @(
    '#define NDS_PARTICLE_SCRIPT_COUNT 119u',
        # Every count below moved on 2026-08-12 with the three Flame seams
    # (92 -> 93 scripts, 33 -> 34 textures) and NONE of them was updated when
    # that landed, so Boundary was red from then until the row re-opened.
    # 2026-10-04: 111 -> 118 / 42 -> 46 with the public makers outside P1.
    '#define NDS_PARTICLE_SCRIPT_REACHABLE_COUNT 118u',
    '#define NDS_PARTICLE_SCRIPT_UNREACHABLE 0xffffffffu',
    '#define NDS_PARTICLE_SCRIPT_BANK_BYTES 10912u',
    '#define NDS_PARTICLE_TEXTURE_COUNT 47u',
    '#define NDS_PARTICLE_TEXTURE_PACKED_COUNT 46u',
    '#define NDS_PARTICLE_TEXTURE_DATA_BYTES 217280u',
    '#define NDS_PARTICLE_PALETTE_ENTRIES 752u',
    '#define NDS_PARTICLE_TEXTURE_ASSET_PATH "nitro:/particles/efcommon_particle_textures.ds.bin"',
    '#define NDS_PARTICLE_TEXTURE_ASSET_BYTES 218784u',
    '#define NDS_PARTICLE_PALETTE_ASSET_OFFSET 217280u',
    '#define NDS_PARTICLE_LINKED_BYTES 12195u',
    # The quad sheet is A5I3, so the asset carries an 8-entry palette after the
    # texels and the two byte counts differ: 8,192 texels + 16 palette bytes.
    # NDS_PARTICLE_QUAD_TEXEL_ASSET_BYTES is the allocation the renderer uploads
    # and is the number 8,192 is a hard bound on; TEXEL_BYTES is how much of it
    # the packer actually filled.
    '#define NDS_PARTICLE_QUAD_ASSET_PATH "nitro:/particles/efcommon_particle_quads.a5i3.bin"',
    # 8 -> 32 with the A3I5 conversion, 2026-08-03. The sheet is still one byte
    # a texel; the split moved from 5 alpha bits + 3 index bits to 3 + 5,
    # because Fox's reflector is two flat colours and eight shared entries could
    # not hold them. See the note on QUAD_ATLAS_PALETTE_ENTRIES in the
    # generator. (The asset PATH still says a5i3 -- it is a filename, not a
    # format declaration, and renaming it would churn the NitroFS manifest and
    # every consumer for no behavioural gain.)
    '#define NDS_PARTICLE_QUAD_PALETTE_ENTRIES 32u',
    '#define NDS_PARTICLE_QUAD_FIRST_ROW_COUNT 256u',
    '#define NDS_PARTICLE_QUAD_FIRST_ROW_NONE 0xffu',
    '#define NDS_PARTICLE_BANKS_SOURCE_CHECKSUM 0xa2a1e85fu',
    '#define NDS_PARTICLE_BANKS_TABLE_CHECKSUM 0x57d8d606u',
    # NOT const, deliberately: the loader byte-swaps the bank in place instead
    # of spending 10,912 bytes of taskman arena on a writable copy.
    'extern u8 gNdsParticleScriptBank[NDS_PARTICLE_SCRIPT_BANK_BYTES];',
    'extern const u32 gNdsParticleScriptBankBytes;',
    'extern const u32 gNdsParticleScriptOffsets[NDS_PARTICLE_SCRIPT_COUNT];',
    'extern const NDSParticleTexture gNdsParticleTextures[NDS_PARTICLE_TEXTURE_COUNT];',
    'extern const u32 gNdsParticleTextureCount;',
    'extern const u8 gNdsParticleTextureFrames[NDS_PARTICLE_TEXTURE_COUNT];',
    'gNdsParticleQuadFirstRow[NDS_PARTICLE_QUAD_FIRST_ROW_COUNT];',
    'BIG-ENDIAN N64 data')) {
    if (-not $header.Contains($token)) {
        throw "Generated particle bank header lost: $token"
    }
}

# The 47-row quad table is sorted by source texture id. Runtime lookup used to
# restart at row zero for every emitted particle, so each draw repeatedly
# rescanned unrelated texture rows. The generated 256-byte u8 directory covers
# the complete texture-key domain and jumps directly to the first row. Pin both
# the producer and consumer: hand-maintaining this table would turn a generated
# asset reorder into a silent wrong-cell lookup.
foreach ($token in @(
    'quad_first_row = [0xff] * 256',
    'if quad_first_row[texture] == 0xff:',
    'quad_first_row[texture] = index',
    'const u8 gNdsParticleQuadFirstRow[NDS_PARTICLE_QUAD_FIRST_ROW_COUNT]')) {
    if (-not $source.Contains($token)) {
        throw "Particle quad first-row generator guard lost: $token"
    }
}
foreach ($token in @(
    'u32 index = gNdsParticleQuadFirstRow[texture_key];',
    'if (index == NDS_PARTICLE_QUAD_FIRST_ROW_NONE)',
    'for (; index < NDS_PARTICLE_QUAD_FRAME_COUNT; index++)')) {
    if (-not $runtime.Contains($token)) {
        throw "Particle quad first-row runtime guard lost: $token"
    }
}
# The quad-sheet geometry is DERIVED from the report, never pinned as literal
# text. It used to be seven hardcoded `#define ...` strings here, which is the
# same shape as the two hand-pinned FGM constants that shipped a silent ROM on
# 2026-08-02: the pin and the artifact are two copies of one fact, and a resize
# has to be typed into both or the checker guards the stale value. Comparing the
# header against the generator's own report cannot drift.
foreach ($pair in @(
    @{ Name = 'NDS_PARTICLE_QUAD_ATLAS_WIDTH';      Want = $report.quads.atlas_width },
    @{ Name = 'NDS_PARTICLE_QUAD_ATLAS_HEIGHT';     Want = $report.quads.atlas_height },
    @{ Name = 'NDS_PARTICLE_QUAD_TEXEL_ASSET_BYTES';Want = $report.quads.atlas_bytes },
    @{ Name = 'NDS_PARTICLE_QUAD_PALETTE_OFFSET';   Want = $report.quads.atlas_bytes },
    @{ Name = 'NDS_PARTICLE_QUAD_PALETTE_STRIDE_BYTES';
       Want = $report.quads.palette_stride_bytes },
    @{ Name = 'NDS_PARTICLE_QUAD_PALETTE_BYTES';    Want = $report.quads.palette_bytes },
    @{ Name = 'NDS_PARTICLE_QUAD_TEXEL_BYTES';      Want = $report.quads.bytes },
    @{ Name = 'NDS_PARTICLE_QUAD_COUNT';            Want = @($report.quads.admitted).Count },
    @{ Name = 'NDS_PARTICLE_QUAD_FRAME_COUNT';      Want = $report.quads.frame_count })) {
    $want = "$([int64]$pair.Want)u"
    $found = [regex]::Match($header, "#define $($pair.Name)\s+(\S+)")
    if (-not $found.Success) { throw "Generated particle bank header lost: #define $($pair.Name)" }
    if ($found.Groups[1].Value -ne $want) {
        throw ("$($pair.Name) is $($found.Groups[1].Value) but the generator " +
               "report says $want.")
    }
}
# ASSET_BYTES is texels plus the palette BLOCK, so it is derived too -- from the
# report's own byte count rather than a literal, which is what made this line a
# second copy of a fact that then had to be retyped when the sheet went A5I3
# (8 entries) to A3I5 (32), and again when the block went from one shared table
# to one per sheet on 2026-08-14.
$wantAsset = "$(([int64]$report.quads.atlas_bytes) +
                ([int64]$report.quads.palette_bytes))u"
$foundAsset = [regex]::Match($header, '#define NDS_PARTICLE_QUAD_ASSET_BYTES\s+(\S+)')
if ((-not $foundAsset.Success) -or ($foundAsset.Groups[1].Value -ne $wantAsset)) {
    throw "NDS_PARTICLE_QUAD_ASSET_BYTES is not $wantAsset (texels + palette)."
}
# ONE PALETTE PER SHEET, and the runtime indexes it as sheet * stride with no
# table of its own (ndsRendererHardwarePrepareParticleAtlas). A block that is
# not exactly sheets x stride would have three of the four sheets reading past
# their table into the next one -- wrong colours, never a failure. The C side
# carries the same relation as a _Static_assert; this catches a report that
# disagrees with the header before a ROM is spent.
$paletteSheetEntries = @($report.quads.palette_sheet_entries)
if (([int64]$report.quads.palette_stride_bytes -ne
        ([int64]$report.quads.palette_entries * 2)) -or
    ([int64]$report.quads.palette_bytes -ne
        ([int64]$report.quads.sheets * [int64]$report.quads.palette_stride_bytes)) -or
    ($paletteSheetEntries.Count -ne [int64]$report.quads.sheets)) {
    throw ('Particle quad palette block is not one table per sheet: ' +
        "$([int64]$report.quads.palette_bytes) B, " +
        "stride $([int64]$report.quads.palette_stride_bytes) B, " +
        "$($paletteSheetEntries.Count) tables, " +
        "$([int64]$report.quads.sheets) sheets.")
}
foreach ($entries in $paletteSheetEntries) {
    # A sheet may settle on fewer entries than the stride -- sheet 0 holds only
    # the two 64x64 cells and needs eight -- and the payload zero-pads it. More
    # than the stride would overrun the next sheet's table.
    if (([int]$entries -lt 1) -or
        ([int]$entries -gt [int64]$report.quads.palette_entries)) {
        throw "Particle quad sheet palette has $entries entries, outside 1..$([int64]$report.quads.palette_entries)."
    }
}

# Whispy's three source textures have different alpha/colour needs, so they are
# a dedicated generated payload instead of being forced through the shared
# atlas. Derive every assertion from the generated report: the report, header,
# bytes on disk, and runtime uploader must all move together.
$whispy = $report.whispy_native
$whispyTextures = @($whispy.textures)
if (($whispyTextures.Count -ne 3) -or
    (($whispyTextures.ds_format_name -join ',') -ne 'A5I3,A3I5,PAL16') -or
    ([int]$whispyTextures[2].source_frames -ne 4) -or
    # 2026-10-23 (P8 loop V): all four leaf frames, one 16x64 PAL16 strip,
    # still lossless; the draw offsets T by the frame.
    ([int]$whispyTextures[2].frames -ne 4) -or
    ([int]$whispyTextures[2].upload_height -ne 64) -or
    ([double]$whispyTextures[2].mean_error -ne 0.0) -or
    ([double]$whispyTextures[2].max_error -ne 0.0)) {
    throw 'Whispy native formats/leaf-frame fidelity changed.'
}
foreach ($pair in @(
    @{ Name = 'NDS_WHISPY_NATIVE_ASSET_BYTES'; Want = $whispy.asset_bytes },
    @{ Name = 'NDS_WHISPY_NATIVE_TEXTURE_COUNT'; Want = $whispyTextures.Count },
    @{ Name = 'NDS_WHISPY_NATIVE_TEXTURE_0_FORMAT'; Want = $whispyTextures[0].ds_format },
    @{ Name = 'NDS_WHISPY_NATIVE_TEXTURE_1_FORMAT'; Want = $whispyTextures[1].ds_format },
    @{ Name = 'NDS_WHISPY_NATIVE_TEXTURE_2_FORMAT'; Want = $whispyTextures[2].ds_format },
    @{ Name = 'NDS_WHISPY_NATIVE_TEXTURE_2_FRAMES'; Want = $whispyTextures[2].frames })) {
    $want = "$([int64]$pair.Want)u"
    $found = [regex]::Match($header, "#define $($pair.Name)\s+(\S+)")
    if ((-not $found.Success) -or ($found.Groups[1].Value -ne $want)) {
        throw "$($pair.Name) is not the generated value $want."
    }
}
if (-not $header.Contains(
        '#define NDS_WHISPY_NATIVE_ASSET_PATH "nitro:/particles/grpupupu_whispy_native.ds.bin"')) {
    throw 'Whispy native NitroFS path changed.'
}
if (-not (Test-Path -LiteralPath $whispyAssetPath -PathType Leaf)) {
    throw "Generated Whispy native payload is missing: $whispyAssetPath"
}
$whispyAsset = Get-Item -LiteralPath $whispyAssetPath
$whispySha = (Get-FileHash -LiteralPath $whispyAssetPath -Algorithm SHA256).Hash.ToLowerInvariant()
if (($whispyAsset.Length -ne [int64]$whispy.asset_bytes) -or
    ($whispySha -ne [string]$whispy.payload_sha256)) {
    throw ("Whispy native payload differs from its report: {0} B sha256 {1}." -f
        $whispyAsset.Length, $whispySha)
}

# The first lab changes only the final draw texture. The AOT lab keeps every
# root, allocation pool, transform and child constructor in BattleShip's real
# objects, compiles the three exact emitted scripts' post-construction
# waits/loops/blends, copies the source lifetime-zero unlink/eject branch at
# that owning seam, and draws through the renderer's GXFIFO packet (route 7,
# the only route since its selector and arms 0-6 were deleted 2026-10-06).
# Pin exact Pupupu identity, all-or-source generator fallback, reversible source
# cursors, source-owned pools/transforms, and both promoted build defaults. The
# routed implementation itself defaults to the verified full-AOT/GXFIFO path.
foreach ($token in @(
    '(uintptr_t)&lGRPupupuParticleScriptBankLo',
    'ndsRendererHardwareWhispyNativeName(pc->texture_id)',
    'whispy_lean_source_frames |= 1u << pc->frame_id;',
    'gNdsWhispyNativeTextureDrawCount += pass.whispy_lean_draws',
    'gNdsWhispyNativeTextureMask |=',
    'NDS_WHISPY_NATIVE_TEXTURE_2_FRAME_WIDTH',
    'NDS_WHISPY_NATIVE_TEXTURE_2_FRAME_HEIGHT *')) {
    if (-not $runtime.Contains($token)) {
        throw "Whispy native texture runtime guard lost: $token"
    }
}
foreach ($banned in @(
    'ndsPupupuParticle',
    'NDS_WHISPY_NATIVE_POOL_COUNT')) {
    if ($runtime.Contains($banned)) {
        throw "Rejected Whispy native owner returned: $banned"
    }
}
foreach ($token in @(
    'ndsWhispyAOTDescForBytecode(',
    'gn->bank_id, (u8)gn->texture_id, gn->bytecode',
    'lbParticleGeneratorFuncRun(gobj);',
    'lbParticleMakeParam(',
    'all-or-source preflight',
    'LBPARTICLE_FLAG_VORTEX |',
    'ndsWhispyAOTAdvanceBytecode(',
    'ndsWhispyAOTEjectStruct(',
    'ndsWhispyAOTApplyBlendsLean(',
    'ndsWhispyAOTStructFuncRunLean(',
    'lbParticleEjectTransform(pc->xf);',
    'gNdsWhispyAOTTier2DirectUpdates += stats.direct_updates',
    'ndsWhispyAOTTier2TransformForDraw(',
    'whispy_lean_fixed_fallbacks++;')) {
    if (-not $runtime.Contains($token)) {
        throw "Whispy AOT ownership/fallback guard lost: $token"
    }
}
if (-not $source.Contains(
        '6d7b7769be48e778e1e48db2869a0a8388a7a9fd9795c6c0018429674e125166')) {
    throw 'Whispy AOT source-script identity hash changed.'
}
foreach ($token in @(
    'ndsRendererSetWhispyNativeBasis(',
    'ndsRendererSubmitWhispyNativeQuad(',
    'ndsRendererPrepareWhispyQuadState(',
    'ndsRendererWhispyFloatToFixed(',
    'NDS_RENDERER_WHISPY_PACKET_WORDS',
    'ndsGxsCopy(packet->words, packet->waiting);',
    'ARM946E-S has no FPU.',
    'NDS_RENDERER_WHISPY_COORD_SHIFT',
    'sNdsRendererWhispyPacket.lean_counters = TRUE;',
    'sNdsRendererWhispyLeanBindingMask',
    'sNdsRendererWhispyLegCacheValid',
    'ndsRendererWhispyCoordToV16Unchecked(',
    'for (corner = 0u; corner < 4u; corner++)',
    'return -1;')) {
    if (-not $renderer.Contains($token)) {
        throw "Whispy fixed GX submit/fallback guard lost: $token"
    }
}
if ($renderer.Contains('center[0] = (s32)(pos->x *')) {
    throw 'Whispy fixed submit regressed to libgcc float conversion.'
}
$stage = Get-Content -LiteralPath $stagePath -Raw
foreach ($banned in @(
    '#define lbParticleMakeScriptID',
    '#define lbParticleEjectStructID',
    'ndsPupupuParticle')) {
    if ($stage.Contains($banned)) {
        throw "Whispy stage ownership alias returned: $banned"
    }
}
# The Makefile as make reads it: each mk/ fragment included in place (P8 G).
$makefile = [regex]::Replace((Get-Content -LiteralPath $makefilePath -Raw),
    '(?m)^include \$\(PROJECT_ROOT\)/mk/([\w.-]+\.mk)[ \t]*$',
    { param($m) (Get-Content -LiteralPath (Join-Path $root "mk/$($m.Groups[1].Value)") -Raw).TrimEnd("`n") })
# Whispy's native textures are always staged (their build switches went with
# P8 G's knob removal).
foreach ($token in @(
    '$(NITROFS_DIR)/particles/grpupupu_whispy_native.ds.bin')) {
    if (-not $makefile.Contains($token)) {
        throw "Whispy promoted build guard lost: $token"
    }
}

# The texels must not come back into the image under any name. A declaration is
# how that regression would start.
foreach ($banned in @('gNdsParticleTextureData', 'gNdsParticlePaletteData')) {
    if ($header.Contains("$banned[")) {
        throw ("Generated particle bank header re-declares $banned as an " +
            'array; the texel/palette blocks ship as NitroFS payload.')
    }
}

# The .inc lives under the gitignored src/nds/generated, so it only exists once
# the Makefile rule has run. When it does exist, the sentinel count is the
# fail-closed contract and must match the enumeration exactly.
$incState = 'not built'
if (Test-Path -LiteralPath $incPath) {
    $inc = Get-Content -LiteralPath $incPath -Raw
    $offsetsBlock = [regex]::Match(
        $inc, 'gNdsParticleScriptOffsets\[[^\]]*\]\s*=\s*\{(?<body>[^}]*)\}')
    if (-not $offsetsBlock.Success) {
        throw 'Generated particle bank .inc has no script offset table.'
    }
    $entries = @([regex]::Matches($offsetsBlock.Groups['body'].Value,
        '0x[0-9a-f]{8}u') | ForEach-Object { $_.Value })
    if ($entries.Count -ne 119) {
        throw "Script offset table holds $($entries.Count) entries, expected 119."
    }
    $sentinels = @($entries | Where-Object { $_ -eq '0xffffffffu' }).Count
    if ($sentinels -ne (119 - 118)) {
        throw ("Script offset table holds $sentinels unreachable sentinels, " +
            "expected $(119 - 118).")
    }
    $textureBlock = [regex]::Match(
        $inc, 'gNdsParticleTextures\[[^\]]*\]\s*=\s*\{(?<body>.*?)\n\};',
        [System.Text.RegularExpressions.RegexOptions]::Singleline)
    if (-not $textureBlock.Success) {
        throw 'Generated particle bank .inc has no texture table.'
    }
    $unpacked = @([regex]::Matches($textureBlock.Groups['body'].Value,
        '\{\s*0,\s*0,\s*0,\s*0,\s*0xffffffffu,\s*0xffffffffu\s*\}')).Count
    if ($unpacked -ne (47 - 46)) {
        throw ("Texture table holds $unpacked sentinel rows, expected " +
            "$(47 - 46).")
    }
    if ($inc -notmatch '\{\s*32,\s*32,\s*0,\s*0,\s*0xffffffffu,\s*0xffffffffu\s*\},\s*/\* texture 6 \*/') {
        throw 'Texture 6 lost its reachable zero-frame metadata row.'
    }
    foreach ($banned in @('gNdsParticleTextureData', 'gNdsParticlePaletteData')) {
        if ($inc.Contains("$banned[")) {
            throw ("Generated particle bank .inc defines $banned; the texel " +
                'and palette blocks ship as NitroFS payload, and linking them ' +
                'takes their 199840 bytes straight out of the taskman arena.')
        }
    }
    $incState = 'built'
}

# assets/ is gitignored, so the payload only exists once the generator has run.
# When it does, its size is the contract the offset tables were written against.
$assetState = 'not built'
if (Test-Path -LiteralPath $assetPath) {
    $assetBytes = (Get-Item -LiteralPath $assetPath).Length
    if ($assetBytes -ne 218784) {
        throw "Particle texture payload is $assetBytes bytes, expected 218784."
    }
    $assetState = 'built'
}

# All four sheets' texels plus the palette block -- one table PER SHEET since
# 2026-08-14, not one shared table. The per-SHEET size is the allocation the VRAM
# bound applies to, not this total; the palettes ride behind the texels in the
# same file and are uploaded through glColorTableEXT, not through the texture,
# so they cost nothing the four texture names were not already spending. Derived
# from the report for the same reason as the header defines above -- this was a
# literal 8208 and the resize had to be typed into it by hand.
$quadPath = Join-Path $root 'assets/particles/efcommon_particle_quads.a5i3.bin'
$quadState = 'not built'
$quadExpect = ([int64]$report.quads.atlas_bytes) +
              ([int64]$report.quads.palette_bytes)
if (Test-Path -LiteralPath $quadPath) {
    $quadBytes = (Get-Item -LiteralPath $quadPath).Length
    if ($quadBytes -ne $quadExpect) {
        throw "Particle quad atlas is $quadBytes bytes, expected $quadExpect."
    }
    $quadState = 'built'
}

# Derived, like the quad clause below and for the same reason: this sentence
# read "110/119 ... 41/47 ... 199840 B" while the assertions above had already
# moved to 111/42/212160, so the one line anybody actually reads described a
# pack that no longer existed (2026-09-21).
Write-Output (("Particle bank pack passed: " +
    "$(@($report.reach.reachable_scripts).Count)/" +
    "$([int]$report.source.script_count) reachable efcommon scripts, " +
    "$(@($report.reach.packed_textures).Count)/" +
    "$([int]$report.source.texture_count) reachable texture IDs " +
    "($($packed.Count) image payloads), " +
    "$([int64]$report.bytes.source_texture_bytes) B N64 texture -> " +
    "$([int64]$report.bytes.ds_texture_bytes) B DS, " +
    "$([int64]$report.bytes.linked_bytes) B linked " +
    "($([int64]$report.bytes.script_bank_bytes) script bank + " +
    "$([int64]$report.bytes.index_table_bytes) index) of " +
    "$([int64]$report.bytes.arena_headroom_bytes) B arena headroom " +
    "($([int64]$report.bytes.spare_bytes) B spare) plus " +
    "$([int64]$report.bytes.asset_bytes) B NitroFS payload, " +
    '10 bit-exact textures, linear ' +
    "texel order pinned, .inc $incState, payload $assetState, " +
    # Derived, not typed. This line read "23/36 textures in 53 frames" while the
    # assertions above had already been updated to 33 and 54, so the success
    # message described a sheet that no longer existed -- the one place anybody
    # actually reads.
    ("quad atlas $($report.quads.sheets)x " +
     "$($report.quads.atlas_width)x$($report.quads.atlas_height) A3I5, " +
     "$(@($report.quads.admitted).Count)/" +
     "$(@($report.quads.admitted).Count + @($report.quads.excluded).Count) " +
     "textures in $([int64]$report.quads.frame_count) frames " +
     "(frame cap $($report.quads.frame_cap), cell cap " +
     "$($report.quads.cell_cap)) $quadState; Whispy native " +
     "$($whispy.asset_bytes) B A5I3/A3I5/PAL16 (four lossless leaf frames).")))
