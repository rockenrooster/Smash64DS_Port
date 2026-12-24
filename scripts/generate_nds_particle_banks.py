#!/usr/bin/env python3
"""Pack the original EFCommon particle bank for the DS particle interpreter.

The bank pair is position-independent -- every internal pointer is a
file-relative offset that the source loader pointerises after DMA
(BattleShip lbParticleSetupBankID) -- so the script bank ships byte-identical
and only the textures are re-encoded for DS hardware.

Three things are derived here rather than declared:

* which EFCommon scripts a Dream Land Mario-vs-Fox items-off match can reach,
  from the port's own P1 effect-seam list plus the bytecode spawn graph;
* which textures those scripts name;
* which DS texel format each of those textures needs, chosen by measured
  premultiplied error rather than by a fixed N64->DS table.

Scripts outside the reachable set get NDS_PARTICLE_SCRIPT_UNREACHABLE in the
offset table and textures outside it get sentinel offsets, so an interpreter
that is asked for one fails closed instead of mis-indexing and drawing a
different effect (docs/BUGS.md Coin->Sparkle, Slash->HitNormal).
"""

from __future__ import annotations

import argparse
import colorsys
import hashlib
import json
import math
import os
import re
import struct
import sys
from collections import Counter
from pathlib import Path

# The census generator moved to scripts/2d_vfx/ in the 2026-07-30 area-folder
# reorganisation, which landed after this branch was cut, so a bare import finds
# nothing and the checker fails with ModuleNotFoundError rather than with
# anything about particle banks. Resolve it by location instead of relying on
# the caller's working directory -- check-nds-particle-banks.ps1 invokes this
# from the repo root, and a future reshuffle should break the path here loudly
# rather than change which module gets imported.
_CENSUS_DIR = Path(__file__).resolve().parent / "2d_vfx"
if str(_CENSUS_DIR) not in sys.path:
    sys.path.insert(0, str(_CENSUS_DIR))

import generate_fx_effect_census as census  # noqa: E402


ROOT = Path(__file__).resolve().parents[1]
O2R_PARTICLES = Path("decomp/BattleShip-main/BattleShip_o2r/particles")
EFMANAGER = Path("decomp/BattleShip-main/decomp/src/ef/efmanager.c")

# The common effects' two blobs.
SCRIPT_BANK = ("efcommon_particle_scb",
               "4c639924f0c1ce6e4b3d0c5b3d6b49605d237ff7b79816ddd26ff8631ab0eb1d")
TEXTURE_BANK = ("efcommon_particle_txb",
                "8bffc07309693cb79b29f4e4d1faf3fd29cb42a115ccb4ae143d9308480bc860")

# Dream Land's own bank, and the reason BUGS.md's wind row still had an open VFX
# half: `ndsParticleLoadEFCommonBank` covers the common bank and EVERY other
# bank takes `ndsParticleRegisterEmptyBank`, so `grPupupuWhispyLeavesMakeEffect`
# (script 0) and `grPupupuWhispyDustMakeEffect` (script 1) failed closed at
# reject reason 2 before the atlas was ever consulted. A 2026-08-01 both-CPU
# soak caught exactly that pair: `gNdsParticleRejectRing` script 0 and script 1,
# bank 0, reason 2, twice each.
#
# It is small: 416 bytes of bytecode over five scripts, three textures. Scripts
# 0 and 1 both draw TEXTURE 2 -- 16x16 with four frames, 1,024 texels -- and the
# quad sheet has 1,408 texels free after the common set, so Whispy's leaves and
# dust land without touching the 8,192-byte hard bound.
PUPUPU_SCRIPT_BANK = ("grpupupu_particle_scb",
                      "6d7b7769be48e778e1e48db2869a0a8388a7a9fd9795c6c0018429674e125166")
PUPUPU_TEXTURE_BANK = ("grpupupu_particle_txb",
                       "502f9a8eb3142d28e575a367610ac0ea278cf1af072fd221c1c437346e8dd98c")
# The quad frame table is keyed by (texture id, frame), and texture 2 means a
# different image in each bank. Pupupu rows are emitted at this stride so one
# scan still answers both banks and the draw path adds the stride when the
# particle's bank is Dream Land's.
PUPUPU_QUAD_TEXTURE_STRIDE = 64
# The two scripts the wind row needs, named in grpupupu.c:221 and :480. Only
# the textures THESE reference got measured-live standing in the atlas at first
# -- the very first attempt made all three Pupupu textures live and the two that
# scripts 3 and 4 draw (a 32x32 and a 16x16) took the space before the
# four-frame sheet that scripts 0 and 1 actually use, which is the exact failure
# the QUAD_MEASURED_LIVE comment above warns about, reproduced in one commit.
PUPUPU_MEASURED_LIVE_SCRIPTS = frozenset((0, 1))
# ...and then the RUNTIME settled it, which the script closure could not.
# With the bank drawing correctly for the first time (2026-08-01) a both-CPU
# soak reported 3,741 strided draws of which 2,084 missed, at pre-stride ids 0
# and 1 -- so Dream Land draws all three of its textures, not just the one the
# two named scripts reference. Measured beats derived: this set is the live one,
# and it costs the two non-live COMMON textures (3 and 9) their places, neither
# of which any measured match has drawn.
PUPUPU_MEASURED_LIVE_TEXTURES = frozenset((0, 1, 2))

# Ness's fighter-owned particle bank.  PK Fire's projectile becomes the source
# pillar item in itnesspkfire.c, and that item starts script 0 from THIS bank.
# Until this bank is packed, efParticleGetLoadBankID registers it empty and the
# source `lbParticleMakeScriptID(gFTNessParticleBankID, 0)` fails closed: the
# hitbox lives, but the entire PK Fire pillar is invisible.  The source bank is
# tiny (four scripts / two 32x32 textures); script 0 closes over scripts 1..3,
# so packing the whole bank is both cheaper and safer than maintaining another
# reachability list.
NESS_SCRIPT_BANK = ("particles_unk1_scb",
                    "9342234bab53af6a2bd391bcaf54414bb122f4f8409af7df7b7760f7e3a6de9c")
NESS_TEXTURE_BANK = ("particles_unk1_txb",
                     "54f8a23aeb74c41d23dd06b1aa530393b9e95030c76ca8f36a418222d6d4a945")
# u8 key space shared with the other banks: common <64, Pupupu 64, source
# assets 128, Ness 160, Yoster 192, item 224.  160/161 were unused and leave
# room on both sides for future source-asset growth without remapping anything.
NESS_QUAD_TEXTURE_STRIDE = 160
NESS_MEASURED_LIVE_SCRIPTS = frozenset((0, 1, 2, 3))
NESS_MEASURED_LIVE_TEXTURES = frozenset((0, 1))

# Yoshi's fighter-owned particle bank (particles_unk2). An Egg Throw that lands
# or expires calls efManagerYoshiEggExplodeMakeEffect (efmanager.c:5808), which
# starts script 3 of THIS bank; its bytecode makes scripts 0, 1 and 2, so all
# four and both textures are live. Unpacked, the bank registered empty and the
# explosion drew only efcommon's shell shards (owner r74: "Yoshi Up B egg
# explosions don't look the same (shrapnel pattern, explosion VFX)"). Quad rows
# at 176 + texture id: the free run between Ness (160/161) and Yoster (192).
YOSHI_SCRIPT_BANK = ("particles_unk2_scb",
                     "2ad2b1239271f688208773060af33662edd54e2b7a133287a2a325d9d4f6cf9e")
YOSHI_TEXTURE_BANK = ("particles_unk2_txb",
                      "f82665bfc9ef8f82eb94c40c749b4716a89ec6600ee1793017d0933a1ad50975")
YOSHI_QUAD_TEXTURE_STRIDE = 176
YOSHI_ENTRY_CLOSURE = {3: {0, 1, 2}}

# Kirby's fighter-owned particle bank (particles_unk0), unpacked for the same
# reason as Yoshi's above. Three source makers name it: the inhale wind
# (efManagerKirbyInhaleWindMakeEffect, efmanager.c:6112, script 12, which makes
# 6..11) and motion-script effect kinds 0x4C/0x4D (ftparam.c:2077/2081 ->
# func_ovl2_801031E0 script 2 -> 0, 1; func_ovl2_80103280 script 5 -> 3, 4).
# Thirteen scripts, all reachable; three small textures. Quad rows at
# 208 + texture id: the free run between Yoster (192) and the item bank (224).
KIRBY_SCRIPT_BANK = ("particles_unk0_scb",
                     "41886b4085511d778b3f02584fa58b97624d9ec12f9786001452fb1ad80d7fb9")
KIRBY_TEXTURE_BANK = ("particles_unk0_txb",
                      "90107f842754b3733b9ac1b9ebccf0de7e08c03f637370a40aed643ec2076173")
KIRBY_QUAD_TEXTURE_STRIDE = 208
KIRBY_ENTRY_CLOSURE = {2: {0, 1}, 5: {3, 4}, 12: {6, 7, 8, 9, 10, 11}}

# P2-4 Yoster Island's own bank: the cloud vapor. gryoster.c's
# grYosterCloudVaporMakeEffect names script 0 of this bank
# (decomp gr/grcommon/gryoster.c, grYosterCloudVaporMakeEffect), and the bank
# holds exactly one script drawing TEXTURE 0 -- 32x32, one frame -- so the
# whole-bank packing Pupupu uses needs no live-set tuning here. Quad rows are
# emitted at YOSTER_QUAD_TEXTURE_STRIDE so one frame table answers all three
# banks (common 0.., Pupupu 64.., source-asset 128.., Yoster 192..).
YOSTER_SCRIPT_BANK = ("gryoster_particle_scb",
                      "2a9f66ca8dd67305a2f2ee9465dc51353a9ae3c1a2aa73f6e0e931529e7ed0c8")
YOSTER_TEXTURE_BANK = ("gryoster_particle_txb",
                       "aeaa818cfdc2588b334e27a757c3cf64517f4771058bfb93e8f5fe52ebed1e53")
YOSTER_QUAD_TEXTURE_STRIDE = 192
YOSTER_MEASURED_LIVE_SCRIPTS = frozenset((0,))
YOSTER_MEASURED_LIVE_TEXTURES = frozenset((0,))
# Same gate as the SSS kit (scripts/menus/generate_mn_ui_kit.py): the default
# bake is the verified Dream Land pack, and the Yoster rows only exist when the
# Makefile bakes with NDS_STAGE_YOSTER=1. Flag-off outputs are byte-identical
# to the old ones, which --check enforces.
YOSTER_BAKE_ENABLED = os.environ.get("NDS_STAGE_YOSTER") == "1"

# The item particle bank: Lizardon's/Hitokage's/F-Flower's flame (script 0)
# and smoke (script 2). decomp it/itmanager.c:150 registers it FIRST, so a
# never-assigned port bank id sits at BSS zero and aliases bank 0 -- the
# Pupupu bank on Dream Land -- where scripts 0 and 2 are valid Whispy scripts
# and item particles draw the wrong effect instead of failing closed. Only
# scripts 0 and 2 are ever requested (itfflower.c:306-307/330-331,
# ithitokage.c:274-275/298-299, itlizardon.c:395-396/417-418); script 1
# (double MAKE_ID) has no maker and rides along as packed-whole dead weight,
# like Pupupu's and Yoster's non-live scripts.
ITMANAGER_SCRIPT_BANK = ("itmanager_particle_scb",
                         "da179b400d73ac1033620c52b4b2e79e4cd5991bf3aaa3c12c20265a544def88")
ITMANAGER_TEXTURE_BANK = ("itmanager_particle_txb",
                          "65493941e3288794e8b237fafd6119cdaf48fe7bdeaf8bfdaf443a25eca2bfb2")
# NDSParticleQuadFrame.texture_id is a u8, so the next 64-aligned stride (256)
# overflows the row key. 224 + texture id (0..1) sorts after Yoster's 192 and
# stays in range; one frame table still answers every bank.
ITEM_QUAD_TEXTURE_STRIDE = 224
ITEM_MEASURED_LIVE_SCRIPTS = frozenset((0, 2))
ITEM_MEASURED_LIVE_TEXTURES = frozenset((0, 1))
# Per-texture cells, NOT ladder rungs. Measured 2026-09-08 seating run: the
# Yoster-on sheet holds 31,872 of 32,768 bytes, and tex0 at 16x16 (256 B) plus
# tex1 at 8x8 over all 4 frames (256 B) = 512 B seats beside all 35 existing
# cells in the same four sheets. Full-size (5 32x32 cells = 5,120 B) does not,
# and neither does tex0 at 32x32 beside anything else. tex1 keeps every source
# frame because script 2's bytecode names frames 0..3 and they differ in about
# half their texels; tex0's script names frame 0 only. Every cell texel is an
# exact 2:1 / 4:1 box average of source texels -- reduced texture resolution,
# which PROJECT_GOAL.md allows explicitly, with no eye-tuned frame choice.
# 2026-10-04: source resolution in the sixth sheet (QUAD_ATLAS_SHEETS_MAX).
ITEM_QUAD_CELLS = {0: (32, 32, (0,)), 1: (32, 32, (0, 1, 2, 3))}

# Hyrule's source controller scripts create three generators each. Pack all
# eight scripts and every texture frame: grHyruleMakeTwister rejects the hazard
# itself if script 3 cannot produce a live LBTransform.
HYRULE_SCRIPT_BANK = ("grhyrule_particle_scb",
                      "6ba014e81d4174312729e155f20e3a48378a71d1ed4423f6b4d841696344c9d7")
HYRULE_TEXTURE_BANK = ("grhyrule_particle_txb",
                       "5705a91a251091be0007e88618d06278b64459a6ee00f8269dcb28bd58c2be6f")
DEFAULT_HYRULE_NATIVE_ASSET = Path("assets/particles/grhyrule_native.ds.bin")
HYRULE_NATIVE_ASSET_NITRO_PATH = "nitro:/particles/grhyrule_native.ds.bin"

# --------------------------------------------------------------------------
# Source-asset quads -- textures that are NOT in any particle bank
# --------------------------------------------------------------------------
# The shield and the respawn pad are not particles. They are GObj effects the
# port drew as untextured procedural discs, which is why BUGS.md carried
# *"Shield VFX is not correct"* and *"not using correct asset for the revival
# platform"* against them. Both source assets are single small textures sitting
# in ordinary reloc files, and those files are already extracted at build time
# under decomp/.../assets/us/relocData as decompressed .bin -- so the real art
# is reachable here without any new extraction step.
#
# They ride the quad sheet because the sheet is the port's only textured,
# alpha-blended, camera-facing draw, which is exactly what both effects are.
# They are NOT free of consequence and the cell caps below are measured, not
# chosen: at their native 16x32 and 32x16 the shelf packer drops texture 41,
# which IS in QUAD_MEASURED_LIVE -- a silently absent effect, the same class of
# bug as the saturated pools. At the default 16-texel cap both seat with every
# existing row still admitted and 1,344 texels spare, i.e. this addition costs
# the current sheet nothing. If the owner finds 8x16 too coarse the next lever
# is naming non-live common textures to drop, not raising the 8,192-byte bound.
RELOC_ASSET_DIR = Path("decomp/BattleShip-main/decomp/assets/us/relocData")
SOURCE_QUAD_TEXTURE_STRIDE = 128

# THE SHIELD LEFT THE SHARED SHEET, and the reason is a limit rather than a
# preference. Its combiner is `(PRIM - ENV) * TEXEL0 + ENV` with PRIM white and
# ENV the player's colour, so the intensity nibble is a PER-TEXEL LERP TOWARD
# WHITE. Measured against radius on 2026-08-06, masked to covered texels, that
# lerp runs 0.53 at the rim, 0.74 at r=5..7 and 0.60 at the core -- the glassy
# rim/ring/core the owner pointed at in the interpreter screenshot.
#
# A sheet cell cannot carry it. Every cell on the quad sheet is WHITE and takes
# its colour from the quad's single vertex colour, which is what lets one sheet
# serve every effect; one vertex colour cannot be #FF8686 at the rim and #FFBCBC
# at the ring. The sheet is also A3I5, three alpha bits, so even the exact
# two-quad decomposition of that lerp quantises the whole 0.53..0.74 swing into
# about two levels and bands straight back to the flat disc the owner rejected.
#
# GL_RGB8_A5 inverts the split -- THREE index bits and FIVE alpha bits -- which
# is the shape this asset actually needs: eight palette entries are enough for
# an eight-step ramp from the player's colour to white, and 32 alpha levels are
# more than the source's own coverage uses. The palette is per-player and built
# at match load, so the texels below are player-independent.
#
# SHIELD_TEX_A3I5 SWAPS WHICH HALF GETS THE BITS. True selects GL_RGB32_A3 --
# 32 palette entries and three alpha bits -- which is the better trade once the
# feather is off: coverage is then very nearly binary (0 or full, with the
# source's own two-texel margin), so 32 alpha levels go unused, while the
# intensity ramp gets the source's full 16 levels instead of being halved into
# eight. False keeps GL_RGB8_A5. Only this constant changes; the packing and the
# runtime both key off it.
SHIELD_TEX_A3I5 = True
SHIELD_A5I3_ASSET = {
    "name": "SHIELD",
    "file": "163.vpk0.bin",
    "offset": 0x0008,
    "format": "ia8",
    "width": 16,
    "height": 32,
    "symbol": "dFTManagerCommon_Tex_0x0008",
    # THE STORED ASSET IS HALF A BUBBLE. Decoded from the file's own DL on
    # 2026-08-06 (163_FTManagerCommon.c: Tex @0x0008, Vtx[4] @0x0208,
    # Gfx[21] @0x0248 -- the 21 matches the command count the c53 submit probe
    # measured):
    #
    #   Gfx[3]  SETCOMBINE   FC309661 552EFF7F
    #   Gfx[7]  SETTILE      cms=3 (CLAMP|MIRROR) masks=4 | cmt=2 (CLAMP)
    #   Gfx[9]  SETTILESIZE  lrs=31 lrt=31
    #   Vtx     pos +-30, s 0..32, t 0..32
    #
    # masks=4 is 16 texels, the tile spans S 0..31, and cms MIRROR makes 16..31
    # the reflection of 0..15 -- a 16-wide half read as a 32-wide full circle.
    # Baked rather than asked of the hardware: GL_TEXTURE_FLIP_S exists, but it
    # applies to the whole texture unit with wrapping on, and the runtime binds
    # this beside atlas sheets whose cells would wrap with it.
    "mirror_s": True,
    # cmt is plain CLAMP, so T is NOT mirrored -- but the quad puts t=0 at
    # y=-30, its BOTTOM, so texture row 0 belongs at the bottom of the quad and
    # a flat blit puts it at the top.
    "flip_t": True,
    # OFF at the owner's call, 2026-08-06. The mechanism is real -- the DS has
    # no bilinear filter to soften the coverage boundary the way the N64's does,
    # and at five alpha bits a feather resolves properly instead of quantising
    # away as it did on the A3I5 sheet -- but the source's own two-texel margin
    # turned out to carry enough of the edge on its own. Set this back to 2 to
    # restore it; nothing else has to change.
    "feather": 0,
}

# Mario's fireball. Unlike the shield this needs NO format compromise at all:
# the source is CI4 with an RGBA5551 TLUT whose entry 0 has alpha 0, which is
# bit-for-bit what GL_RGB16 + COLOR0_TRANSPARENT is. Sixteen entries, 4bpp, 128
# bytes of texels and 32 bytes of palette, and nothing is quantised on the way.
#
# The fireball SHARES Super Jump Punch's relocData file. Its WPAttributes
# (204_MarioSpecial1.c) point `data` at &dMarioSpecial3_JointVerts_Vtx[4] and
# `p_mobjsubs` at file 297's MObjSub, so 297 carries the texture, both palettes
# and the quad. Decoded from the file's own bytes on 2026-08-06:
#
#   Tex  @0x0058  CI4 16x16, indices 0..12 used, only index 0 transparent
#   Vtx  @0x0168  [0..3] pos (0, +-150, +-150), st 0..512 in S10.5 = 0..16
#   Vtx  @0x01A8  [4..6] decode as garbage -- this is the fireball's DObjDesc
#                 mistyped as Vtx, not geometry. Do not read it as vertices.
#
# So the model is ONE flat 300x300 quad, and WPDesc's secondary matrix kind
# 0x47 is the MVP-recalc billboard (reloc_backend_renderer_dl.c:1853), which
# means a camera-facing quad at the DObj's translation reproduces it.
FIREBALL_ASSET = {
    "name": "FIREBALL",
    "file": "297.vpk0.bin",
    "offset": 0x0058,
    "width": 16,
    "height": 16,
    "symbol": "dMarioSpecial3_Tex_0x0058",
    # dMarioSpecial3_palettes_0x00DC = {palette_0x0030, palette_0x0008, NULL},
    # and wpmariofireball.c:189 sets mobj->palette_id from the attributes'
    # anim_frame -- 0.0F for Mario, 1.0F for Luigi. Index 0 is therefore Mario's
    # red-orange ramp and index 1 is Luigi's green one, selected ONCE at spawn.
    # This is a character variant, not a per-frame palette animation, which is
    # what makes a static baked texture lossless here.
    "palette_offsets": (0x0030, 0x0008),
}

# The half-extent of the source quad in world units, straight off Vtx[0..3]
# above. The runtime multiplies nothing into it: WPDesc's main matrix kind is
# nGCMatrixKindTra, translation only, so unlike the shield there is no joint
# scale to recover.
FIREBALL_QUAD_HALF_EXTENT = 150.0

SOURCE_QUAD_ASSETS = (
    {
        # THE NAME IS WRONG AND IS KEPT ONLY BECAUSE IT IS ALREADY THE SYMBOL.
        # relocData/85_EFCommonEffects3.c calls 0x2BA8 "Halo glow texture ...
        # I4 32x16, 256 B" and this entry inherited that, but 0x2BA8 is NOT
        # reachable from dEFCommonEffects3_RebirthHalo. Decoded from the file's
        # own relocation chain on 2026-08-04 (artifacts/verification/
        # 2026-08-04-c66-row1-halo-asset-dl.txt): RebirthHalo's DObjDesc @0x2AC0
        # draws 0x2378, 0x2A88 and 0x27E8, whose leaves load images 0x918,
        # 0x9B8 and 0xA40 -- never 0x2BA8. 0x2BA8 sits between RebirthHalo's
        # AnimJoint (0x2B70) and ItemGetSwirl's MObjSub (0x2CA8), and the DLs
        # that do load it (0x2EF0/0x2F80/0x3010/0x30A0) are ItemGetSwirl's.
        # Inert today -- the procedural rebirth stand-in that consumed this
        # atlas entry was deleted on 2026-08-04. Renaming the symbol would
        # rewrite the generated header for a comment, so it stays; read this
        # block, not the name.
        "name": "REBIRTH",
        "file": "85.vpk0.bin",
        "offset": 0x2BA8,
        "format": "i4",
        "width": 32,
        "height": 16,
        "symbol": "dEFCommonEffects3_RebirthHalo_glow",
    },
)

DEFAULT_HEADER = Path("include/nds/generated/nds_particle_banks.generated.h")
DEFAULT_INC = Path("src/nds/generated/nds_particle_banks.generated.inc")
DEFAULT_REPORT = Path("docs/optimization/archive/NDS_PARTICLE_BANKS.generated.json")
DEFAULT_TEXTURE_ASSET = Path("assets/particles/efcommon_particle_textures.ds.bin")
DEFAULT_WHISPY_NATIVE_ASSET = Path(
    "assets/particles/grpupupu_whispy_native.ds.bin")

# Texels and palettes ship as a NitroFS payload rather than as linked .rodata.
# This is not a size preference; it is the only place they fit. Linked const
# data comes out of the same 4 MB the boot-time taskman arena search is trying
# to claim (src/port/diagnostics.c searches down from 0x150000 in 0x1000 steps
# and FLOORS at 0x130000), so 82,848 bytes of .rodata costs the arena 82,848
# bytes one-for-one. With the pack linked whole, that search bottomed out at
# the floor and the first battle allocation -- 4,896 bytes against 4,032 free --
# hung the ROM in syTaskmanMalloc's `while (TRUE);`. ROM is the cheap resource
# here (PROJECT_GOAL "ROM and RAM Philosophy"), main RAM is not.
#
# The script bank and the index tables stay linked: the interpreter walks the
# bytecode every frame and indexes the tables by SOURCE id, so paging those
# would put file I/O in a gameplay frame for 12,195 bytes of nothing.
#
# Layout is the raw texture block followed by the palette block, matching the
# offsets already in gNdsParticleTextures: data_offset is a byte offset from 0
# and palette_offset is a u16 ENTRY index from NDS_PARTICLE_PALETTE_ASSET_OFFSET.
TEXTURE_ASSET_NITRO_PATH = "nitro:/particles/efcommon_particle_textures.ds.bin"
WHISPY_NATIVE_ASSET_NITRO_PATH = \
    "nitro:/particles/grpupupu_whispy_native.ds.bin"

# The DS draw path's own payload: ONE RGB555+A1 atlas. See build_quad_sheet for
# why the texels are encoded twice.
#
# 128x128 -> 64x64 on 2026-08-01, and 8,192 bytes is a MEASURED HARD BOUND
# rather than a budget. With a 32,768-byte sheet resident,
# `ndsRendererHardwareResolveStageSourceFrameTexture` failed about one frame in
# ten -- reject site 2, 196 times in a 566-frame match, mask 4096 (TEXIMAGE),
# with the cache census at the first rejection reading Free 7 / Live 41 /
# Pinned 25 / ThisFrame 16 / Evictable 0. Each failure rejected the native
# stage owner and dropped that frame onto the generic renderer at five or more
# VBlanks: 196 of 566.
#
# It is NOT the byte count, and that had to be measured rather than assumed:
# 128x64 freed 16,384 bytes, kept both textures a live match draws, and
# rejected identically -- 196 and 197, to the digit. 64x64 fixes it completely.
# So what matters is where a 16-to-32 KB block lands in libnds's per-bank
# splitting, in the same allocator that has already refused a 4,096-byte upload
# with 268,800 bytes free (PORTING.md). At 64x64 the run comes back to the
# CONTROL's own numbers: StagePrepareBuildCount 2, Reuse 2,041, five-VBlank
# frames 4, and 117,937 quads emitted with ZERO misses.
#
# More coverage cannot come from another allocation either. A second 8 KiB page
# reproduced the exact same violation/rebuild pair: 1 and 197. The corrected KO
# path needs thirteen frames from textures 10/13/18/19/20/21. At 8x8 they use
# 832 texels, fitting the proven sheet's 896 free texels without changing its
# one-name, one-allocation contract.
#
# 128x64 IS BACK, AND IT IS STILL 8,192 BYTES. Everything above is about the
# ALLOCATION, and every refuted variant grew it: 128x64 and 64x128 failed at
# 16,384 bytes, 128x128 at 32,768, and a second page failed at two allocations.
# The sheet is now A5I3 at one byte per texel instead of RGB555+A1 at two, so
# 128x64 asks the allocator for exactly the 8,192-byte block that is already
# proven and gets twice the texels for it. Nothing about the one-name,
# one-allocation contract changes; the palette is sixteen bytes and lives in
# VRAM F/G, which is not the allocator that was refusing.
# 128x256 = 32,768 texels since 2026-08-03, and the ALLOCATION objection that
# capped this at 8,192 is retired rather than overruled. Everything below was
# right: a bigger sheet starved the stage's texture resolve because texture VRAM
# had about 8 KB of headroom and no more. It now has 74,496 more, because the 23
# static battle textures stopped being stored at two bytes a texel when 22 of
# them are sixteen-colour CI4 sources -- see the note on `ds_format` in
# include/nds/battle_static_textures.h. The sheet costs 24,576 of that
# and leaves 49,920 in hand.
#
# What it buys is the owner's row: "ALL VFX look low quality or low resolution.
# VFX should use source quality or 0.8x reduction MAX". At 8,192 the cells were
# 16x16 and 8x8 against 32x32 sources -- 0.5x and 0.25x. QUAD_CELL_MAX is now
# the source's own 32.
QUAD_ATLAS_WIDTH = 128
# 64, and TRIED AT 128 ON 2026-08-02 AT THE OWNER'S REQUEST -- MEASURED, BROKEN,
# REVERTED. Do not spend another round on it without reading this.
#
# The theory was that 16,384 fails for want of a CONTIGUOUS run rather than
# capacity (scvsbattle.c:168: 262,144 texture VRAM, 136,192 static, 57,344 for
# the interface's three atlases), and that the atlas failing closed made the
# experiment cheap. Both halves of that were right and it still broke, because
# the failure is not in the atlas -- the atlas UPLOADED FINE.
# gNdsRendererParticleAtlasFailCount stayed 0 and AtlasBytes read 16,400. What
# broke is everything that allocates AFTER it:
#   gNdsRendererBattleStaticTextureViolationCount  0 -> 1
#   gNdsStagePrepareBuildCount                   2 -> 244
# and the Results scoreboard panel (KOs/Pts/Place, the 1P/2P markers) vanished
# from the final frame. Taking the largest free run before the interface asks
# for one is precisely what scvsbattle.c warned about; preparing the atlas last
# only protects it from FAILING, not from succeeding at the interface's expense.
#
# The prize was real and is what makes this tempting: at 128 the sheet admits
# 35 of 36 textures in 148 frames and gNdsParticleQuadMissCount fell 684 -> 0.
# Anyone re-trying it needs a plan for the CONTIGUITY, not for the byte count --
# reserving the atlas block before the interface allocates, or splitting the
# sheet across two smaller allocations, not simply asking for more.
QUAD_ATLAS_HEIGHT = 64
# THE SHEET SIZE IS FIXED AT 8,192 BYTES AND THE SHEET COUNT IS THE VARIABLE.
# That is the whole answer to the note above, which asked for "a plan for the
# CONTIGUITY, not for the byte count -- ... splitting the sheet across two
# smaller allocations, not simply asking for more."
#
# 2026-08-03 measured the other branch to exhaustion. 74,496 bytes were freed
# losslessly from the static battle corpus (22 of its 24 textures are CI4
# sources that were stored at two bytes a texel), so a 32,768-byte sheet was
# affordable by every byte count -- 110,336 free against 32,768 asked. It still
# broke: 27.8 FPS -> 8.6, logic 55.6 Hz -> 17.2, and flat untextured white on
# the stage where the texture resolve had started failing every frame
# (artifacts/visibility/2026-08-03_atlas32k-candidate.png). Free space does not
# buy a contiguous run, because libnds splits texture VRAM per bank and the
# banks are already carved up by the static corpus and the interface atlases.
#
# So coverage grows by allocations of the size that has never once been
# refused, instead of one allocation of a size that failed at 16,384 and at
# 32,768. The runtime binds per sheet and the frame table carries which one --
# a quad's sheet is known before it is drawn, so a sheet change costs one
# texture bind and a new primitive group, exactly what an alpha-bucket change
# already costs on this path.
#
# 2026-09-12: restoring stock/score/egg source effects makes textures 23/32/44
# mandatory. Four sheets cannot hold the existing admitted set plus those
# source-live cells (37,376 texels > 32,768); a fifth 8 KiB allocation seats all
# prior rows plus the new three. The scene's older 136,192 B static-corpus
# accounting already left ~30 KiB after four sheets, and the current static
# prepare is 83,840 B, so this spends another proven-size block rather than
# reducing source-live effects below the project's texture-quality bar.
#
# 2026-10-04 (owner r74: "Fire texture/sprite looks low quality (Fire flower,
# charmander, charzard, etc)"): the item bank's flame and smoke sat in the 512
# bytes left beside everything else, at 16x16 and 8x8 from 32x32 sources --
# 2:1 and 4:1, below the owner's 0.8x bar. A sixth proven-size 8 KiB block
# seats them at source resolution (5 cells x 1,024 texels).
# The same day Yoshi's egg-explosion bank (YOSHI_SCRIPT_BANK) arrives: a 64x64
# and a 32x32 cell, 5,120 texels at the one-frame cap, in a seventh block.
#
# 2026-10-22 (owner: the explosion "looks a little different than the n64"):
# SparkleWhiteMulti, the item/bomb explosion, is texture 29's ten RGBA32
# frames -- fireball, red burn, smoke, star flash, rays -- and the one-frame
# cap held frame 0, a yellow puff, for the whole effect. The owner picked
# 24x24 (QUAD_CELL_SIZE); ten of those are 5,760 texels against the ~700 the
# seven sheets leave, so an eighth proven-size 8 KiB block carries them.
# Same day, same reason: SparkleWhite (texture 45; Fox's up-B trail among
# others) is nine RGBA32 frames -- fireball, smoke, star flash -- and held
# frame 0 too. Nine 24x24 cells need 4,160 more texels, exactly what the
# Yoster-on bake has left, so they never pack and the ladder would halve
# 16/17/23/32 instead; a ninth block carries them.
# The animation frames P8 loop V adds go in sheets of their own after these
# (QUAD_ANIMATION_SHEETS_MAX); these nine are the base set, uploaded at battle
# prepare as before.
QUAD_ATLAS_SHEETS_MAX = 9
# Admitted before anything else. These are the textures a natural single-CPU
# Mario-vs-Fox match was OBSERVED drawing, so they must survive admission
# whatever the packer does with the rest. Regrade this from the use mask after
# any change that adds effects -- an entry here that a match never draws is
# wasted sheet, and one missing from it becomes a QuadMiss. Read the mask as
# BITS, not as a hex digit pattern: 0x08400000 is 22 and 27, and reading it as
# 22/23/26 sent one round of this at textures the pack does not even carry.
# REGRADED 2026-08-01 from a both-CPU soak's own mask, after this list cost
# 127,989 QuadMisses in one match. It read (22, 27) because that was the single-
# CPU mask, and a single-CPU match is Mario standing still. The both-CPU mask is
# 0x08400007 -- bits 0, 1, 2, 22, 27 -- and admitting Pupupu had evicted texture
# 0, which alone carries almost every particle a moving match draws: 130,714
# visible particles produced 2,725 quads. Bits, not hex digits.
# Up-star script 0x5C uses texture 24; a forced source-status run proved that
# its missing cell produced one miss and zero quads. It fits only at 8x8.
# REGRADED AGAIN 2026-08-02, from a 3.5-minute both-CPU soak that reached
# Sudden Death. Two masks, read as BITS:
#   TextureUseMask 0x2B4582C7 / 0x2366 -- drawn at least once:
#     0 1 2 15 16 17 22 24 25 27 29 33 34 37 38 40 41 45
#   QuadMissMask   0x22020000 / 0x2346 -- REFUSED every time, 684 draws lost:
#     17 25 29 33 34 38 40 41 45
# The refused nine are not obscure. Scout-mapped against efmanager.c they are
# 17 DustDash, 25 DamageCoin, 29 SparkleWhiteMulti, 33/34 DamageNormalLight,
# 38 SetOff, 40 DamageFire, 41 DamageNormalHeavy, 45 SparkleWhite -- which is
# BUGS.md's "running foot dust VFX, fireball hit VFX ..." row almost verbatim.
# They are all in the live set now, and QUAD_FRAME_CAP is what makes room.
#
# 684 of 362,759 draws sounds like 0.19% and is the WRONG metric: these nine were
# refused 100% of the time they were asked for, so the effects are binary-absent,
# not slightly thinned. Grade this list by which EFFECTS lose their texture, not
# by share of draws.
#
# Everything demoted out of the list is demoted, not deleted -- the packer still
# admits it if the sheet has room after the live set, which is how 3/4/5/9/11/14
# got on the sheet in the first place. They drew nothing in this match, so they
# lose their places to the nine that did.
# Bits, not hex digits: 0x08400000 is 22 and 27, and reading it as 22/23/26 sent
# one whole round of this at textures the pack does not even carry.
#
# TEXTURE 12 ADDED 2026-08-12, and it is the exact failure mode the paragraph
# above warns about. It is the FIGHTER FIRE BURN: efManagerFlameLRMakeEffect
# calls lbParticleMakeScriptID(bank, 0x12) (efmanager.c:2538) and script 0x12's
# bank entry names texture 12. Its cell was in `quads.excluded` while the
# texture itself was packed, so every FlameLR particle reached
# ndsParticleQuadFrameFor, got NULL, and took the `continue` that draws nothing
# -- a live, correctly-positioned, correctly-scaled particle emitting zero
# pixels. That is BUGS.md's "Missing fire burn effects" after the colanim and
# maker plumbing was already restored, and it is why the owner's playtest of
# build-c127-fire still showed no burn while every counter read healthy.
#
# WHY THE GRADER NEVER SAW IT: this list is regraded from a soak's own
# TextureUseMask, and until 2026-08-12 fire colanim scripts 12..15 had no port
# entry, so ftParamCheckSetColAnimID rejected the burn before a Flame command
# ever ran. No soak could observe texture 12 being drawn, so it was demoted as
# "drew nothing in this match" -- correctly, for a match in which the effect was
# unreachable. A use-mask regrade is only as good as the effects the run could
# produce; after restoring a dead effect, re-check this list before the soak.
# FlameRandom and FlameStatic both take script 0x55 -> texture 15, which was
# already live, which is why the burn was partly present and wholly wrong.
# EVERY REACHABLE TEXTURE GETS A CELL. Until 2026-10-04 four of them -- 28,
# 31, 35 and 36 -- were held out by name under a P1 ruling ("Broad-audit
# exclusions 28/31/35/36 are not required" for the Mario-vs-Fox Dream Land
# items-off slice). P2 ships every fighter, stage and item, and all four are
# common gameplay: 28 is DamageElectric's spark (script 0x53 -> 0x4E..0x52),
# 35/36 are the children of DamageNormalLight's variants 0x4B/0x4C (half of
# every light hit), 31 is Purin's music notes (0x40..0x42). Each drew nothing
# while every counter but the quad miss mask read healthy -- the owner's r75
# "missing VFX again". build_quad_sheet now refuses to emit an atlas that
# leaves any packed texture without a cell.
QUAD_KO_LIVE = frozenset((10, 13, 18, 19, 20, 21, 24))
QUAD_MEASURED_LIVE = frozenset(
    (0, 1, 2, 10, 12, 13, 15, 16, 17, 18, 19, 20, 21, 22, 24, 25, 27, 29, 33,
     34, 37, 38, 40, 41, 45))
# These textures became mandatory when their public BattleShip makers stopped
# being weak no-ops. They are source-proven live by the restored call paths,
# but have not yet joined QUAD_MEASURED_LIVE's runtime-observation census.
# 46 is Pikachu's Thunder self-hit burst, the owner's "missing blue exp".
# 9d0de28d3b2 routed nEFKindThunderAmp to efManagerThunderAmpMakeEffect and
# seeded script 0x74, then recorded that "being outside that sheet is its
# intended state". That is false for a common-bank particle: the quad sheet is
# its ONLY draw path, so the texels were packed and the burst still drew
# nothing. It is exactly the texture-12 case documented above -- a live,
# correctly positioned, correctly scaled particle emitting zero pixels because
# its cell was excluded while its texels were packed -- and for the same
# reason, that a soak cannot observe an effect that was unreachable when the
# soak ran.
QUAD_RESTORED_SOURCE_LIVE = frozenset((23, 32, 44, 46))
# A5I3: one byte per texel, 5-bit alpha, 3-bit index into a shared palette.
# Two reasons, and the second is the one that shows on screen.
#
# RGB555+A1 gave particles ONE BIT of alpha -- `alpha >= 128 ? colour : 0` in
# the assembler below -- so every soft-edged particle in the game was drawing as
# a hard-edged blob. Particles are the one thing that needs a smooth fade.
# A5I3 gives 32 levels.
#
# Eight palette entries is not a compromise here: the draw path leaves the
# polygon in modulation mode and calls glColor with pc->primcolor per quad
# (nds_renderer.c, ndsRendererSubmitParticleQuad), so the texture supplies shape
# and the source supplies colour, exactly as the RDP's prim colour did.
# 8 -> 32 on 2026-08-03, which is A3I5 rather than A5I3.
#
# BUGS.md "Fox down B VFX is not correct or using correct asset" is the row that
# forces this, and it is the one asset on the sheet that carries COLOUR instead
# of shape: relocData/346.vpk0.bin is CI4 16x16 using exactly two LUT entries,
# a deep blue (0,8,239) body and a cyan (0,231,247) edge. Eight entries shared
# across the whole sheet cannot hold two specific blues AND the shapes every
# other effect needs, so the reflector came out as whatever the weighted palette
# had nearest -- which is what "not the correct asset" means here.
#
# THE COST IS ALPHA, AND IT IS THE SMALLER LOSS. A3I5 has 8 alpha levels where
# A5I3 has 32. The thing A5I3 was introduced to fix was RGB555+A1's ONE bit --
# soft-edged particles drawing as hard blobs -- and 8 levels is four times what
# that failure had, on cells that are now 32x32 instead of 16x16, so the edge
# has four times the texels to spread a gentler ramp over. Colour cannot be
# recovered any other way; alpha resolution can be spent.
QUAD_ATLAS_PALETTE_ENTRIES = 32
QUAD_SHEET_BUDGET_BYTES = QUAD_ATLAS_WIDTH * QUAD_ATLAS_HEIGHT
# The largest cell the atlas will hold, in texels per axis. This is the
# "halving" the exclusion note below always pointed at, and texture 0 is why it
# finally had to exist: at its source 32x32 it takes a shelf of its own -- the
# packer groups by exact height -- so admitting it costs 32 of the atlas's 64
# rows and wastes half of them, which pushed the 16x16 shelves past the bottom
# edge and dropped the one texture a moving match draws most. At 16x16 it is an
# ordinary cell. Reduced texture resolution is explicitly allowed by
# PROJECT_GOAL.md; a particle that does not draw at all is not.
# SOURCE RESOLUTION. The owner's bar is "source quality or 0.8x reduction MAX"
# and 0.8x of 32 is 25.6, which is worse than 32 in both directions: it is a
# non-integer resample, so it costs a blur the 2:1 halving never did, and it
# saves texels the sheet no longer needs. 1.0x is inside the bar and cheaper to
# produce.
#
# 64 IS "NO REDUCTION": the largest source in the bank is 64x64, so a cap at 64
# passes every texture through at its own resolution. The ladder below steps
# down from it only if four sheets cannot seat the live set, and the owner's bar
# ("source quality or 0.8x reduction MAX") is what makes 64 the entry rather
# than the fallback. 0.8x is not on the ladder because it is not reachable: a
# 2:1 box average is exact and a 0.8 resample is a blur, so 1.0x is both inside
# the bar and cheaper to produce than the thing the bar permits.
QUAD_CELL_MAX = 64
QUAD_CELL_LADDER = (64, 32, 16, 8)
QUAD_KO_CELL_MAX = 64
# A LONG ANIMATION PAYS PER FRAME, so it is sized per frame. After the A5I3
# conversion doubled the texel budget the set that still would not fit was not
# a set of big textures, it was a set of long ones: 28 is twenty frames, 25 is
# fifteen, 17 is ten at 64x64. At 16x16 texture 28 alone wants 5,120 of the
# 8,192 texels for an animation whose individual frames are on screen for one
# or two presented frames each. Halving those to 8x8 costs resolution nobody
# can resolve at that duration and buys the whole rest of the drawn set.
# Same trade the KO cap already makes, keyed on the thing that actually drives
# the cost. PROJECT_GOAL.md allows reduced texture resolution explicitly; it
# does not allow a particle that draws nothing.
QUAD_LONG_ANIMATION_FRAMES = 6
QUAD_LONG_ANIMATION_CELL_MAX = 64
# HealSparkles texture 7 has two 32x32 I4 frames. The four-sheet Yoster build
# has only 128 texels free after every already-admitted owner, so source-size
# cells cannot fit: two 32x32 frames need 2,048 texels. Keep the existing 8x8
# footprint, but preserve thin-line coverage when reducing it (see the atlas
# bake below) instead of averaging a 1-texel sparkle stroke into transparency.
# (The table names two cells at the source's size: QUAD_SOURCE_SIZE_TEXTURES.)
QUAD_HEAL_SPARKLE_CELL_MAX = 8
# ThunderAmp's texture 46 is the only 64x64 in the live set and it has three
# frames: 12,288 texels at source against the 1,536 the five sheets have free,
# so admitting it at source size would evict working cells.
#
# At 16x16 it is three frames of 256, and it seats in the space already there.
# The sheet carries SHAPE only -- glColor supplies the blue from the script's
# prim/env -- and 16x16 is the cell textures 25 and 44 already use.
#
# RUN THE GENERATOR THE WAY THE MAKEFILE DOES BEFORE READING ITS REPORT.
# A bare `python scripts/generate_nds_particle_banks.py` bakes with
# YOSTER_BAKE_ENABLED false, because that reads NDS_STAGE_YOSTER from the
# environment and the Makefile is what exports it. The committed
# NDS_PARTICLE_BANKS.generated.json is a flag-ON bake, so diffing a bare run
# against it shows the entire `yoster` bank disappearing and texture 192 being
# "evicted" by whatever change you just made. Nothing was evicted; the flag was
# off. That false alarm cost a cycle here on 2026-09-22 and is the same trap the
# stamp machinery above (Makefile: NDS_PARTICLE_BANKS_STAMP) exists to catch
# between two builds.
QUAD_THUNDER_AMP_CELL_MAX = 16
# ...and then DECIMATE what is left, because halving the cell stopped being
# enough. The cap above trades resolution; this one trades animation rate, which
# PROJECT_GOAL.md allows in as many words ("reduced animation update rates",
# "quantized animation poses"). It is the cheaper of the two for these assets:
# 25 is fifteen 8x8 frames of DamageCoin, and nobody resolves fifteen distinct
# poses of a coin that lives well under a second.
#
# WHY IT IS NEEDED, measured 2026-08-02 on a 3.5-minute both-CPU soak rather
# than argued: nine textures were refused every time they were asked for --
# 17, 25, 29, 33, 34, 38, 40, 41, 45 -- and the scout mapping puts the owner's
# own BUGS.md list on exactly those. 17 is efManagerDustDashMakeEffect, i.e.
# "running foot dust VFX". 40 is efManagerDamageFireMakeEffect, i.e. "fireball
# hit VFX". 33/34 are DamageNormalLight and 41 is DamageNormalHeavy, the two
# generic hit flashes. Admitting all nine at full frame counts costs 6,016 bytes
# against 448 free. Decimated to four frames it is 3,328, which the sheet can
# find once the live set below is regraded.
#
# THE RUNTIME HALF IS LOAD-BEARING AND LIVES ELSEWHERE. ndsParticleQuadFrameFor
# (src/import/battleship_lbparticle.c) returns the NEAREST EARLIER packed frame,
# so `frame` in the emitted row stays the SOURCE index and a decimated animation
# plays at reduced rate over its full arc. Before 2026-08-02 that lookup was an
# exact match returning NULL, and packing a subset here would have turned every
# unpacked frame into a QuadMiss -- i.e. this constant would have made the bug
# worse, not better. Do not raise the cap without checking that lookup still
# clamps.
QUAD_FRAME_CAP = 6
# The base set's own search keeps one frame a texture now that P8 loop V's
# animation sheets carry every frame a script shows (build_animation_sheets):
# at 0.75x (QUAD_BASE_SCALE) the base sheets could seat a higher cap, and its
# evenly spaced frames would spend texels on frames no script shows.
QUAD_BASE_FRAME_CAP = 1
# WHICH source frame a one-cell texture holds. The search above settles at cap 1
# and quad_frame_list then returns [0], so every multi-frame animation ships its
# opening frame -- 19 of the 32 admitted textures (commit 3d002c39 names and
# ranks all nineteen). That frame 0 is a FALLBACK, not a choice: nothing ever
# looked at the animation and decided the first frame represented it best.
#
# For texture 25 (DamageCoin, Mario's up-B coin, 16x16 CI4 x15) it is the worst
# of the fifteen -- the most opaque, 148 of 256 texels, which is why the effect
# reads as a flat yellow blob. The owner picked frame 2 by eye from
# artifacts/visibility/2026-08-04_upb-coin-timeline-source-vs-port.png and
# declined the same treatment for the other eighteen, so this table has exactly
# one row and the rest keep frame 0.
#
# THE LOOKUP KEY STAYS 0. ndsParticleQuadFrameFor returns the nearest EARLIER
# packed frame and NULL below the first one, so emitting the row as frame 2
# would make source frames 0 and 1 miss and the coin would not draw at all for
# its first two frames. What the held frame changes is the cell's CONTENT, not
# its index -- hence a separate `source` on the cell.
#
# Inert unless the texture packs exactly one cell: if the sheet ever affords
# more frames, the real animation wins and this table stops applying without
# anyone editing it out.
QUAD_HELD_FRAME = {25: 2}

# A global frame cap is the right budget control for long/common VFX, but it
# must not erase an animation whose identity is the animation itself. Results
# confetti uses efcommon texture 22, a 16x16 IA4 asset with exactly TWO source
# frames. With the current globally-selected cap of 1 the atlas used to pack
# only frame 0, so the source bytecode could advance frame_id correctly and the
# DS lookup would still clamp both source frames to the same cell. Keep both
# confetti frames as a per-texture minimum; this costs one 16x16 A3I5 cell
# (256 bytes) and leaves the global cap/resolution tradeoff unchanged for every
# other texture.
#
# Item smoke (strided key 225, source texture 1) is the same shape with four
# frames: the tuned cap is 1, which would freeze script 2's 0..3 cycle on
# frame 0, but the bytecode names all four frames and they differ in about
# half their texels (measured 2026-09-08: frame0 vs 1/2/3 differ in
# 482/639/587 of 1024 texels). Keyed by STRIDED id because admit_at decimates
# extra candidates by their quad key; 4 frames of 8x8 cost 256 bytes and seat
# in the 896-byte residual beside the existing set (same seating run).
#
# The explosion (texture 29) keeps all ten frames: its scripts step 0..8 a
# tick apiece and 0x21 draws 9, so any decimation drops a whole stage of the
# burn (see QUAD_ATLAS_SHEETS_MAX's 2026-10-22 note). SparkleWhite (45) keeps
# its nine for the same reason: script 0x73 steps 0..8.
QUAD_MIN_PACKED_FRAMES = {7: 2, 22: 2, 29: 10, 45: 9, 224: 1, 225: 4}

# A cell size that is not a halving of the source, by texture. quad_cell_dims
# only halves, and 32 -> 16 -> 8 has no step at 24; the owner chose 24x24 for
# the explosion (0.75x) as the size that keeps its ten frames readable in one
# 8 KiB sheet, and the same for SparkleWhite's nine. The atlas bake area-averages these (area_average_cell).
QUAD_CELL_SIZE = {29: 24, 45: 24}

# P8 loop V (owner, 2026-10-22: "Lets make a plan to fix this so we have
# actual animations now. resolution reductions may need to take place.
# 32x32>24x24 is approved automatically (0.75x reductions approved)").
# A texture whose reachable scripts step more frames than the rules above
# pack ships EVERY SCRIPTED FRAME, each cell this fraction of the source per
# axis (area_average_cell): 32 -> 24, 16 -> 12, 64 -> 48, 48 -> 36. The
# frame cap above settled at one, so twenty-eight efcommon effects and three
# fighter-bank ones showed frame 0 for their whole life (DamageElectric,
# the coins, the dusts, the hit flashes, PK Fire...). The textures that
# already pack all their frames (QUAD_MIN_PACKED_FRAMES) keep their cells.
# The missing frames go in animation sheets after the base ones
# (build_animation_sheets): texture VRAM cannot hold them beside the
# countdown's atlases (2026-10-22 census: the 24-sheet single atlas refused
# stage textures on every measured stage but Dream Land), so the runtime
# uploads them after the countdown releases its 57,344 bytes.
QUAD_ANIMATED_SCALE = (3, 4)
# The base cells too (owner 2026-10-23: "Anything not using 0.75x textures?"):
# every cell still at its source size, 16 texels or more a side, packs at this
# scale, so frame 0 matches the frames after it and the nine base sheets keep
# room for animation frames (build_animation_sheets). Cells the rules above
# already set smaller (QUAD_CELL_SIZE, the heal sparkle, ThunderAmp) keep theirs.
QUAD_BASE_SCALE = (3, 4)
# The two 64x64 dusts take 0.5x (owner 2026-10-23): at 0.75x their frames
# are 48x48 cells, two to a 128x64 sheet, and the fourteen missing ones
# needed about seven sheets by themselves; at 32x32 eight share a sheet.
QUAD_ANIMATED_SCALE_BY_TEXTURE = {16: (1, 2), 17: (1, 2)}
# The countdown frees 57,344 bytes of texture VRAM (its traffic and cloud
# atlases), exactly seven 8 KiB sheets, and that is the budget: the
# 2026-10-23 gate sweep with every animation sheet the stage could hold
# (up to 17) took the texture cache's own room and cost Hyrule Temple's
# heavy roster +146K WORK P95 and two native failures. Seven sheets leave
# the cache the free VRAM it had before loop V. The eighth (P8 V5,
# 2026-10-23) takes 8 KiB of the 40 KiB a VS battle's bank C loan adds
# (nds_native_wallpaper.c) and seats the last three animated textures --
# StockSnap (23), PK Fire (160) and Yoshi's egg (176); where C is not lent
# (1P, Training) a refused eighth leaves them on frame 0, as before.
QUAD_ANIMATION_SHEETS_MAX = 8
# The order the animation sheets fill in: the hit flashes every hit shows,
# electricity (the owner's first row), the heavy hit, the shock and flash
# rings, light dust and flames, fire, the coins, then the rest of the owner's
# 2026-10-22 list; every other animated texture after these, by key. In this
# order the seven sheets seat all of that list; the two 64x64 dusts
# (DustDash 17, DustHeavy 16) at 0.5x (QUAD_ANIMATED_SCALE_BY_TEXTURE).
QUAD_ANIMATION_PRIORITY = (33, 34, 35, 36, 28, 41, 30, 2, 15, 40, 25, 17, 5,
                           38, 44, 42, 16, 12, 46)


# THE SOFT SHEETS (2026-12-24). The N64 filters a particle (the game's RDP
# default is G_TF_BILERP and lbParticleDrawTextures leaves it on), the DS
# shows the nearest texel: a puff of dust, 16x16 in the source and 12x12 in
# its cell above, stands on 20 to 75 pixels of the screen and was a heap of
# squares. The images that stand there large and soft have a second cell at
# twice the source's size, each texel what the N64's filter shows at that
# place, in A5I3: A3I5's eight alphas make rings of a soft edge, and eight
# greys are enough for them. The N64 samples a rectangle from the texel's
# corner, so its image stands half a texel of the source further up and left
# than the cell above, and this one with it.
#
# A line a sheet, a cell all (texture, frame) that show the same image of the
# source, by their share in what one sees of particles at more than 1.5 pixels
# a texel (nine matches, 332 pixels a picture). They upload last, behind the animation sheets, and only where
# texture memory has room for them (NDS_PARTICLE_SOFT_RESERVE, the renderer);
# the cells above draw where it has none.
QUAD_SOFT_SHEETS = (
    # The puff: 101.
    tuple(((15, frame),) for frame in range(8)),
    # The glow round the items' flames, and an explosion's rays: 73.
    (((224, 0),), ((29, 9),)),
    # The white flash, of Smash attacks and at the end of two fires, and the
    # cloud of a KO: 29.
    (((24, 0), (29, 8), (45, 8)), ((19, 0),)),
)
# The scripts mirror the rays on both axes: sampled in the middle of the texel,
# their halves meet.
QUAD_SOFT_MIRRORED = frozenset(((29, 9),))
QUAD_SOFT_PALETTE_ENTRIES = 8
# THE SOURCE'S SIZE WHERE A BASE SHEET HAS ROOM (2026-12-24). The healing
# sparkles (the Star's for all its time, the Heart's, the Maxim Tomato's) are
# a cluster of small stars, 32x32 in the source, that the base set keeps at
# 8x8 (QUAD_HEAL_SPARKLE_CELL_MAX): a texel stood on 3 pixels of the screen in
# a match of four and on 6 in Training, a heap of blocks. Each frame has a
# second cell on the first base sheet with room for them all and their
# colours in its palette, and the table names those. No other cell and no
# palette changes; the first cells lie unused.
QUAD_SOURCE_SIZE_TEXTURES = (7,)
# How far, of 255, a channel may lie from its colour in that palette.
QUAD_SOURCE_SIZE_ERROR = 10


def script_frames(script: dict) -> set[int]:
    """The frame ids a script's bytecode can set: a wait command with the
    explicit-frame bit (`(command & 0xC0) == 0x40`, the frame id after the
    optional long-wait byte) or opcode 0xBC (`base + span * rand[0, 1)`,
    so base .. base + span - 1) -- lbparticle.c:1120, 1246. Empty when it
    never sets one (the particle keeps frame 0)."""
    frames = set()
    for opcode, operands in script["commands"]:
        if opcode < 0x80:
            command = operands[0]
            if (command & 0xC0) == 0x40:
                index = 1 + (1 if command & 0x20 else 0)
                if index < len(operands):
                    frames.add(operands[index])
        elif opcode == 0xBC and len(operands) >= 3:
            base, span = operands[1], operands[2]
            frames.add(base)
            frames.update(range(base, base + span))
    return frames


def script_frame_holds(script: dict) -> tuple[dict[int, list[int]], set[int]]:
    """Per frame a script sets, the ticks each setting holds it (the wait
    that follows: `cmd & 0x1F`, long form `next + (that << 8)`); a setting
    held 0 ticks is overwritten in the same tick and never drawn. Also the
    frames 0xBC can pick at random."""
    holds: dict[int, list[int]] = {}
    random: set[int] = set()
    pending = None
    for opcode, operands in script["commands"]:
        if opcode < 0x80:
            command = operands[0]
            timer = command & 0x1F
            index = 1
            if command & 0x20:
                timer = operands[1] + (timer << 8)
                index = 2
            if (command & 0xC0) == 0x40 and index < len(operands):
                pending = [operands[index]]
            if pending is not None and timer > 0:
                for frame in pending:
                    holds.setdefault(frame, []).append(timer)
                pending = None
        elif opcode == 0xBC and len(operands) >= 3:
            base, span = operands[1], operands[2]
            pending = list(range(base, base + max(1, span)))
            random.update(pending)
    return holds, random


def scripted_frame_holds(scripts: list[dict], stride: int = 0, live=None):
    """Quad key -> (frame -> every hold it gets, frames picked at random)."""
    out: dict[int, tuple[dict[int, list[int]], set[int]]] = {}
    for script in scripts:
        if live is not None and script["id"] not in live:
            continue
        holds, random = script_frame_holds(script)
        key = stride + script["texture_id"]
        merged, merged_random = out.setdefault(key, ({}, set()))
        for frame, ticks in holds.items():
            merged.setdefault(frame, []).extend(ticks)
        merged_random |= random
    return out


def scripted_frames(scripts: list[dict], textures: list[dict], stride: int = 0,
                    live=None) -> dict[int, list[int]]:
    """Quad key (stride + texture id) -> the source frames the scripts in
    `live` (default: all of them) show, frame 0 included."""
    shown: dict[int, set[int]] = {}
    for script in scripts:
        if live is not None and script["id"] not in live:
            continue
        shown.setdefault(script["texture_id"], {0}).update(
            script_frames(script))
    frames_of = {texture["id"]: texture["frames"] for texture in textures}
    return {stride + texture_id: sorted(frame for frame in frames
                                        if frame < frames_of.get(texture_id, 0))
            for texture_id, frames in shown.items()}


def quad_cell_dims(width: int, height: int,
                   cell_max: int = QUAD_CELL_MAX) -> tuple[int, int]:
    """Halve both axes until the cell fits cell_max. Aspect is preserved."""
    cell_w, cell_h = width, height
    while (cell_w > cell_max) or (cell_h > cell_max):
        cell_w = max(1, cell_w // 2)
        cell_h = max(1, cell_h // 2)
    return cell_w, cell_h


def quad_base_scale_row(row: dict) -> None:
    """QUAD_BASE_SCALE for a candidate row still at its source size."""
    src_w = row.get("source_width", row["width"])
    src_h = row.get("source_height", row["height"])
    if ((row["width"], row["height"]) != (src_w, src_h) or
            min(src_w, src_h) < 16):
        return
    num, den = QUAD_BASE_SCALE
    row["width"] = src_w * num // den
    row["height"] = src_h * num // den
    row["bytes"] = (row["width"] * row["height"] *
                    row.get("packed_frames", len(row.get("frame_list", [0]))))


def quad_frame_list(frames: int, cap: int = QUAD_FRAME_CAP) -> list[int]:
    """SOURCE frame indices to pack, evenly spaced across the animation.

    Always keeps frame 0 and the final frame: the runtime lookup has no earlier
    row to clamp to below the first packed frame, so dropping frame 0 would put
    the start of every animation back on the miss path.
    """
    if frames <= cap:
        return list(range(frames))
    if cap <= 1:
        return [0]
    return sorted({round(i * (frames - 1) / (cap - 1)) for i in range(cap)})


def quad_texture_frame_list(texture: int, frames: int,
                            cap: int = QUAD_FRAME_CAP) -> list[int]:
    """Texture-aware wrapper for mandatory short animation coverage."""
    min_frames = QUAD_MIN_PACKED_FRAMES.get(texture, 1)
    if min_frames < 1:
        raise SystemExit(
            f"quad minimum frame count {min_frames} for texture {texture} "
            "must be >= 1")
    return quad_frame_list(frames, max(cap, min_frames))


def quad_cell_source_frame(texture: int, frames: int, frame_list: list[int],
                           frame: int) -> int:
    """SOURCE frame whose texels this cell holds. See QUAD_HELD_FRAME."""
    if len(frame_list) != 1:
        return frame
    held = QUAD_HELD_FRAME.get(texture)
    if held is None:
        return frame
    if not (0 <= held < frames):
        raise SystemExit(
            f"quad held frame {held} for texture {texture} is outside its "
            f"{frames} source frames")
    return held
DEFAULT_QUAD_ASSET = Path("assets/particles/efcommon_particle_quads.a5i3.bin")
QUAD_ASSET_NITRO_PATH = "nitro:/particles/efcommon_particle_quads.a5i3.bin"

# The port's efcommon bank handle. Only calls whose bank argument names it can
# reach this bank; the per-fighter and per-stage banks are separate handles.
EFCOMMON_BANK_TOKEN = "gEFManagerParticleBankID"

# BattleShip constructors that take (bank_id, script_id, ...). The 1-based
# index is the position of the script id; lbParticleMakeChildScriptID takes a
# parent first. lbParticleMakeParam is excluded: it carries an explicit
# bytecode pointer rather than a bank script id.
SCRIPT_CONSTRUCTORS = {
    "lbParticleMakeScriptID": 1,
    "lbParticleMakeChildScriptID": 2,
    "lbParticleMakeCommon": 1,
    "lbParticleMakePosVel": 1,
    "lbParticleMakeGenerator": 1,
}

# efManagerShieldMakeEffect is classified SUBSTITUTE by
# generate_fx_effect_census.py through an explicit extra row rather than
# through SUBSTITUTES, so name it here to keep the two lists equivalent.
#
# The four below joined it on 2026-08-01, when ndsFTParamMakeSourceEffect
# started routing the motion-script effect kinds to their source makers. Until
# then ftParamMakeEffect answered nEFKindDustLight, DustHeavy, DustHeavyDouble
# and MusicNote with DS primitives, so those makers were never called and the
# derivation had no reason to consider them P1 -- which meant their scripts
# were never packed. The runtime then rejected script 0x58 forty-nine times a
# match with reason 4 (the slot holds sNdsParticleInertScript), i.e. the hard
# landing drew NOTHING. That is BUGS.md "Correct VFX isn't played for various
# things ... hard landing vfx".
#
# THE RULE THIS ENCODES: routing a maker to source is not finished until this
# list knows about it. A seam that becomes live without being named here fails
# CLOSED and silently -- the reject ring is the only place it shows.
P1_EXTRA_SEAMS = frozenset((
    "efManagerShieldMakeEffect",
    "efManagerDustLightMakeEffect",
    "efManagerDustHeavyMakeEffect",
    "efManagerDustHeavyDoubleMakeEffect",
    "efManagerMusicNoteMakeEffect",
    "efManagerHealSparklesMakeEffect",
    # Shipping-shell source forwards restored after the original P1 list was
    # named. The pack is shared by P2, so these public makers must seed their
    # source scripts even when the narrow Mario/Fox items-off path cannot fire
    # every one of them.
    "efManagerStockSnapMakeEffect",
    "efManagerStockStealStartMakeEffect",
    "efManagerStockStealEndMakeEffect",
    "efManagerBattleScoreMakeEffect",
    "efManagerEggBreakMakeEffect",
    # Pikachu's Thunder self-hit burst, script 0x74 (efmanager.c). The source
    # Hit motion script dPikachuMainMotion_GettingThundered_0x1668 issues
    # nEFKindThunderAmp when the descending head reaches Pikachu, and ftParam
    # maps that kind to this maker. The port answered the kind with the generic
    # HitElectric sprite instead, so the maker had no caller, the seam
    # derivation never saw it, and 0x74 stayed UNREACHABLE -- BUGS.md "Down-B
    # blue self-hit explosion missing". Routing the kind to its source maker
    # (reloc_backend_source_shims.c) is only half of it; per the rule above,
    # the route is not finished until this list knows about it.
    "efManagerThunderAmpMakeEffect",
    # 2026-10-04, the rest of the public makers that start an efcommon
    # script. P2 ships every fighter, stage and item, so the P1 roster/items
    # cut no longer holds; the Sector Z four-CPU reject ring caught 0x69
    # (item spawn swirl, itmanager.c:472) failing closed with reason 4.
    # derive_reachable_scripts now refuses a public maker that is not here.
    "efManagerDustCollideMakeEffect",
    "efManagerItemSpawnSwirlMakeEffect",
    "efManagerKirbyStarMakeEffect",
    "efManagerPsionicMakeEffect",
    "efManagerRippleMakeEffect",
))

# Makers whose script id is a parameter; their callers seed the constants
# (EXPLICIT_SEAM_SCRIPT_IDS), so the seam audit below skips them.
PARAMETERIZED_SEAM_HELPERS = frozenset(("efManagerStockCommonMakeEffectID",))

# efmanager.c routes these three public makers through
# efManagerStockCommonMakeEffectID(pos_x, pos_y, script_id). The reachability
# scanner follows helper calls but intentionally does not attempt C argument
# propagation, so preserve the source constants at that one boundary.
EXPLICIT_SEAM_SCRIPT_IDS = {
    "efManagerStockSnapMakeEffect": (0x26,),
    "efManagerStockStealStartMakeEffect": (0x75,),
    "efManagerStockStealEndMakeEffect": (0x76,),
}

# THE SUBSTITUTE LIST IS NOT THE SEAM LIST. This derivation used to seed from
# census.SUBSTITUTES alone, which is the set of effects Task 39 REPLACES with
# 2D sprites -- close to the exact complement of the set that still needs a
# packed script. The runtime settled it: the first full match with the
# interpreter alive started zero scripts, and the reject ring
# (gNdsParticleRejectRing*) named four (bank, script) pairs, of which two were
# efcommon ids marked UNREACHABLE by this very file:
#
#   bank 1 script 0x62 x8  efManagerFoxBlasterGlowMakeEffect  (Fox neutral-B)
#   bank 0 script 0x70 x2  efManagerConfettiMakeEffect        (Results)
#
# -- while not one substituted script was ever asked for, because the sprite
# path takes those calls before they reach the constructor.
#
# So the seed is now "the efmanager seams a Mario-vs-Fox Dream Land items-off
# match can reach", listed explicitly. Membership is decided by the P1
# configuration, not by taste:
#   * fighter-agnostic combat, movement, shield, grab, KO and respawn effects
#     are in -- either fighter can produce them;
#   * Mario-specific and Fox-specific effects are in;
#   * every other fighter's effects are out (no Kirby, Ness, Link, Pikachu,
#     Yoshi, Samus, DK, Captain Falcon, Jigglypuff, Master Ball);
#   * item effects are out (items off);
#   * water ripples are out (Dream Land has no water).
# Keeping the substitutes as well costs nothing measurable and keeps the pack
# correct if a substitute is ever switched back to its original route.
P1_PARTICLE_SEAMS = frozenset((
    # movement
    "efManagerDustExpandLargeMakeEffect",
    "efManagerDustExpandSmallMakeEffect",
    "efManagerDustDashMakeEffect",
    # hit reactions and debris
    "efManagerDamageSpawnOrbsMakeEffect",
    "efManagerDamageSpawnSparksMakeEffect",
    "efManagerDamageSpawnMDustMakeEffect",
    "efManagerImpactWaveMakeEffect",
    "efManagerImpactAirWaveMakeEffect",
    "efManagerImpactShockMakeEffect",
    "efManagerSetOffMakeEffect",
    "efManagerFireSparkMakeEffect",
    # Fire burn (BUGS.md). These were absent, so bank script 0x12 was never
    # packed. They ARE reachable in P1: the fire-damage colour-animation scripts
    # (colanim ids 12-15, restored 2026-08-12) issue nEFKindFlameLR and
    # nEFKindFlameRandom themselves, and a both-CPU match now measures both bits
    # set in gNdsFighterEffectKindMask0. FlameStatic is listed for the same
    # reason the substitutes are: it costs nothing and keeps the pack correct if
    # a script ever routes to it.
    "efManagerFlameLRMakeEffect",
    "efManagerFlameRandomMakeEffect",
    "efManagerFlameStaticMakeEffect",
    # sparkles and flashes
    "efManagerSparkleWhiteMultiMakeEffect",
    "efManagerSparkleWhiteMultiExplodeMakeEffect",
    "efManagerFlashSmallMakeEffect",
    "efManagerFlashLargeMakeEffect",
    "efManagerFuraSparkleMakeEffect",
    # defence and grabs
    "efManagerShieldBreakMakeEffect",
    "efManagerCatchSwirlMakeEffect",
    "efManagerReflectBreakMakeEffect",
    # KO, star KO and respawn
    "efManagerStarSplashMakeEffect",
    # fighter-specific: Fox
    "efManagerFoxBlasterGlowMakeEffect",
    "efManagerFoxEntryArwingMakeEffect",
    # fighter-specific: Mario
    "efManagerMarioEntryDokanMakeEffect",
    # match flow
    "efManagerConfettiMakeEffect",
))

O2R_BLOB_MAGIC = b"BLBO"
O2R_BLOB_SIZE_OFFSET = 0x40
O2R_BLOB_DATA_OFFSET = 0x44

LB_SCRIPT_HEADER_BYTES = 0x30
LB_TEXTURE_HEADER_BYTES = 0x18
RODATA_ALIGN = 16

G_IM_FMT_RGBA, G_IM_FMT_CI, G_IM_FMT_IA, G_IM_FMT_I = 0, 2, 3, 4
G_IM_SIZ_BITS = {0: 4, 1: 8, 2: 16, 3: 32}
SOURCE_FORMAT_NAMES = {G_IM_FMT_RGBA: "RGBA", G_IM_FMT_CI: "CI",
                       G_IM_FMT_IA: "IA", G_IM_FMT_I: "I"}

# DS TEXIMAGE_PARAM texture-format field values (libnds GL_RGB32_A3, GL_RGB4,
# GL_RGB16, GL_RGB256, GL_RGB8_A5, GL_RGBA). Emitting the hardware field value
# keeps the runtime from needing a second translation table.
DS_NONE, DS_A3I5, DS_PAL4, DS_PAL16, DS_PAL256, DS_A5I3, DS_DIRECT16 = \
    0, 1, 2, 3, 4, 6, 7
DS_FORMAT_NAMES = {DS_NONE: "NONE", DS_A3I5: "A3I5", DS_PAL4: "PAL4",
                   DS_PAL16: "PAL16", DS_PAL256: "PAL256", DS_A5I3: "A5I3",
                   DS_DIRECT16: "DIRECT16"}
DS_FORMAT_BITS = {DS_A3I5: 8, DS_PAL4: 2, DS_PAL16: 4, DS_PAL256: 8,
                  DS_A5I3: 8, DS_DIRECT16: 16}
# (palette colours excluding the transparent slot, distinct alpha levels)
DS_FORMAT_CAPS = {DS_A3I5: (32, 8), DS_PAL4: (3, 2), DS_PAL16: (15, 2),
                  DS_PAL256: (255, 2), DS_A5I3: (8, 32), DS_DIRECT16: (0, 2)}
# Palette formats reserve entry 0 as the transparent slot so the runtime can
# set the colour-0-transparent bit unconditionally; A3I5/A5I3 carry alpha in
# the texel and use every entry as a colour.
DS_PALETTE_FORMATS = (DS_PAL4, DS_PAL16, DS_PAL256)
DS_ALPHA_FORMATS = (DS_A5I3, DS_A3I5)
# The DS palette base register addresses 16-byte units for every format except
# PAL4, so start each palette on an 8-entry boundary.
DS_PALETTE_ALIGN_ENTRIES = 8
DS_TEXTURE_DATA_ALIGN = 4

SENTINEL_U32 = 0xFFFFFFFF

# The 2026-07-27 sizing in docs/KNOWN_ISSUES.md, restated here so the generator
# reports against it instead of a number someone has to look up.
ESTIMATE = {
    "scripts": 26,
    "textures": 18,
    "texture_bytes": 118856,
    "script_bank_bytes": 10912,
    "grpupupu_bytes": 4896,
    "arena_headroom_bytes": 210320,
}


# --------------------------------------------------------------------------
# source loading
# --------------------------------------------------------------------------
def load_o2r_blob(repo_root: Path, name: str, expected_sha256: str) -> bytes:
    """Return the raw bank payload from an O2R 'BLBO' resource."""
    path = repo_root / O2R_PARTICLES / name
    source = path.read_bytes()
    actual = hashlib.sha256(source).hexdigest()
    if actual != expected_sha256:
        raise SystemExit(f"{path}: SHA-256 {actual} != {expected_sha256}")
    if len(source) < O2R_BLOB_DATA_OFFSET:
        raise SystemExit(f"{path}: truncated O2R resource header")
    if source[4:8] != O2R_BLOB_MAGIC:
        raise SystemExit(f"{path}: {source[4:8]!r} is not an O2R blob resource")
    size = struct.unpack_from("<I", source, O2R_BLOB_SIZE_OFFSET)[0]
    if O2R_BLOB_DATA_OFFSET + size != len(source):
        raise SystemExit(
            f"{path}: declared {size} bytes but the resource holds "
            f"{len(source) - O2R_BLOB_DATA_OFFSET}"
        )
    return source[O2R_BLOB_DATA_OFFSET:]


# --------------------------------------------------------------------------
# .scb -- script bank
# --------------------------------------------------------------------------
# Operand widths taken from the BattleShip dispatcher
# (src/lb/lbparticle.c lbParticleUpdateStruct). Opcodes with a variable-length
# ushort or a channel mask are handled separately below.
OPCODE_FIXED_OPERANDS = {
    0xA1: 1, 0xA2: 4, 0xA3: 4, 0xA4: 2, 0xA5: 2, 0xA6: 4, 0xA7: 1,
    0xA8: 12, 0xA9: 4, 0xAA: 4, 0xAB: 4, 0xAD: 0, 0xAE: 0, 0xAF: 0,
    0xB0: 0, 0xB1: 0, 0xB2: 0, 0xB3: 0, 0xB4: 0, 0xB5: 0, 0xB6: 0,
    0xB7: 1, 0xB8: 5, 0xB9: 2, 0xBA: 4, 0xBB: 4, 0xBC: 2, 0xBD: 8,
    0xBE: 12, 0xBF: 1, 0xFA: 1, 0xFB: 0, 0xFC: 0, 0xFD: 0,
}
OPCODE_VECTOR = (0x80, 0x88, 0x90, 0x98)      # channel mask in the low 3 bits
OPCODE_SIZE_LERP, OPCODE_SIZE_RAND = 0xA0, 0xAC
OPCODE_PRIM_BLEND, OPCODE_ENV_BLEND = 0xC0, 0xD0
OPCODE_TERMINATORS = (0xFE, 0xFF)
# Opcodes that name another script in the same bank.
OPCODE_MAKE_SCRIPT, OPCODE_MAKE_GENERATOR = 0xA4, 0xA5
OPCODE_MAKE_RANDOM, OPCODE_MAKE_ID = 0xAA, 0xB9


def _decode_opcode(command: int) -> int:
    opcode = command & 0xF8
    if opcode > 0x98:
        opcode = command & 0xF0
        if opcode not in (OPCODE_PRIM_BLEND, OPCODE_ENV_BLEND):
            opcode = command
    return opcode


def decode_bytecode(bytecode: bytes, script_id: int) -> list[tuple[int, bytes]]:
    """Return [(opcode, operand_bytes)] up to and including the terminator."""
    commands = []
    cursor = 0
    while cursor < len(bytecode):
        start = cursor
        command = bytecode[cursor]
        cursor += 1
        if command < 0x80:
            if command & 0x20:
                cursor += 1          # long wait, second byte
            if command & 0x40:
                cursor += 1          # explicit frame id
            commands.append((command, bytecode[start:cursor]))
            continue
        opcode = _decode_opcode(command)
        if opcode in OPCODE_VECTOR:
            cursor += 4 * bin(command & 7).count("1")
        elif opcode in (OPCODE_SIZE_LERP, OPCODE_SIZE_RAND):
            cursor += (2 if bytecode[cursor] & 0x80 else 1)
            cursor += 4 if opcode == OPCODE_SIZE_LERP else 8
        elif opcode in (OPCODE_PRIM_BLEND, OPCODE_ENV_BLEND):
            cursor += (2 if bytecode[cursor] & 0x80 else 1)
            cursor += bin(command & 0xF).count("1")
        elif opcode in OPCODE_TERMINATORS:
            commands.append((opcode, bytecode[start:cursor]))
            return commands
        elif opcode in OPCODE_FIXED_OPERANDS:
            cursor += OPCODE_FIXED_OPERANDS[opcode]
        else:
            raise SystemExit(
                f"script {script_id}: unknown opcode 0x{opcode:02x} at "
                f"bytecode offset {start}"
            )
        if cursor > len(bytecode):
            raise SystemExit(
                f"script {script_id}: opcode 0x{opcode:02x} at {start} "
                "reads past the end of its bytecode"
            )
        commands.append((opcode, bytecode[start:cursor]))
    raise SystemExit(f"script {script_id}: bytecode has no DEAD/END terminator")


def parse_script_bank(payload: bytes) -> list[dict]:
    count = struct.unpack_from(">i", payload, 0)[0]
    if count <= 0 or 4 + 4 * count > len(payload):
        raise SystemExit(f"script bank declares {count} scripts")
    offsets = list(struct.unpack_from(f">{count}I", payload, 4))
    if offsets != sorted(offsets) or offsets[0] < 4 + 4 * count:
        raise SystemExit("script bank offsets are not an ascending table")
    scripts = []
    for index, offset in enumerate(offsets):
        end = offsets[index + 1] if index + 1 < count else len(payload)
        if offset + LB_SCRIPT_HEADER_BYTES > end:
            raise SystemExit(f"script {index} is shorter than its header")
        kind, texture_id = struct.unpack_from(">HH", payload, offset)
        bytecode = payload[offset + LB_SCRIPT_HEADER_BYTES:end]
        commands = decode_bytecode(bytecode, index)
        used = sum(len(operands) for _opcode, operands in commands)
        scripts.append({
            "id": index, "offset": offset, "kind": kind,
            "texture_id": texture_id, "bytecode": bytecode,
            "bytecode_used": used, "commands": commands,
        })
    # PARTICLE_BANK_DISCOVERIES.md section 5d: the whole file size is a
    # function of the per-script bytecode lengths. Recomputing it proves the
    # bytecode walk consumed exactly the right number of bytes per script.
    layout = 4 + 4 * count
    for script in scripts:
        layout += LB_SCRIPT_HEADER_BYTES + ((script["bytecode_used"] + 3) & ~3)
    layout = (layout + RODATA_ALIGN - 1) & ~(RODATA_ALIGN - 1)
    if layout != len(payload):
        raise SystemExit(
            f"script bank layout reconstructs to {layout} bytes but the file "
            f"holds {len(payload)}"
        )
    return scripts


def spawned_scripts(script: dict, script_count: int) -> set[int]:
    """Script ids this script's bytecode can instantiate."""
    children = set()
    for opcode, operands in script["commands"]:
        if opcode in (OPCODE_MAKE_SCRIPT, OPCODE_MAKE_GENERATOR,
                      OPCODE_MAKE_ID):
            children.add((operands[1] << 8) | operands[2])
        elif opcode == OPCODE_MAKE_RANDOM:
            base = (operands[1] << 8) | operands[2]
            span = (operands[3] << 8) | operands[4]
            children.update(range(base, base + span + 1))
    return {child for child in children if child < script_count}


# --------------------------------------------------------------------------
# .txb -- texture bank
# --------------------------------------------------------------------------
def parse_texture_bank(payload: bytes) -> list[dict]:
    count = struct.unpack_from(">i", payload, 0)[0]
    if count <= 0 or 4 + 4 * count > len(payload):
        raise SystemExit(f"texture bank declares {count} textures")
    offsets = list(struct.unpack_from(f">{count}I", payload, 4))
    if offsets != sorted(offsets) or offsets[0] < 4 + 4 * count:
        raise SystemExit("texture bank offsets are not an ascending table")
    textures = []
    accounted = offsets[0]
    for index, offset in enumerate(offsets):
        frames, fmt, siz, width, height, flags = struct.unpack_from(
            ">IiiiiI", payload, offset
        )
        if fmt not in SOURCE_FORMAT_NAMES or siz not in G_IM_SIZ_BITS:
            raise SystemExit(f"texture {index}: fmt {fmt} siz {siz}")
        accounted += LB_TEXTURE_HEADER_BYTES
        images: list[int] = []
        palettes: list[int] = []
        pointer_count = 0
        if frames:
            # data[] length is not a fixed function of frames/flags: the file
            # tells us, because data[0] is the first image and images follow
            # the pointer array directly.
            first = struct.unpack_from(">I", payload, offset +
                                       LB_TEXTURE_HEADER_BYTES)[0]
            span = first - (offset + LB_TEXTURE_HEADER_BYTES)
            if span <= 0 or span % 4:
                raise SystemExit(f"texture {index}: bad data[] span {span}")
            pointer_count = span // 4
            if pointer_count < frames:
                raise SystemExit(
                    f"texture {index}: data[{pointer_count}] cannot hold "
                    f"{frames} images"
                )
            pointers = struct.unpack_from(f">{pointer_count}I", payload,
                                          offset + LB_TEXTURE_HEADER_BYTES)
            images = list(pointers[:frames])
            palettes = list(pointers[frames:])
        image_bytes = width * height * G_IM_SIZ_BITS[siz] // 8
        palette_entries = 0
        palette_count = 0
        if fmt == G_IM_FMT_CI:
            palette_entries = 16 if siz == 0 else 256
            palette_count = 1 if (flags & 1) else frames
            if palette_count > len(palettes):
                raise SystemExit(
                    f"texture {index}: needs {palette_count} palettes but "
                    f"data[] holds {len(palettes)}"
                )
        accounted += 4 * pointer_count + image_bytes * frames \
            + 2 * palette_entries * palette_count
        textures.append({
            "id": index, "offset": offset, "frames": frames, "fmt": fmt,
            "siz": siz, "bits": G_IM_SIZ_BITS[siz], "width": width,
            "height": height, "flags": flags, "images": images,
            "palettes": palettes, "pointer_count": pointer_count,
            "image_bytes": image_bytes, "palette_entries": palette_entries,
            "palette_count": palette_count,
            "source_bytes": LB_TEXTURE_HEADER_BYTES + 4 * pointer_count
            + image_bytes * frames + 2 * palette_entries * palette_count,
        })
    accounted = (accounted + RODATA_ALIGN - 1) & ~(RODATA_ALIGN - 1)
    if accounted != len(payload):
        raise SystemExit(
            f"texture bank accounts for {accounted} bytes but the file holds "
            f"{len(payload)}"
        )
    return textures


def decode_texture_frame(payload: bytes, texture: dict,
                         frame: int) -> list[tuple[int, int, int, int]]:
    """Decode one frame to RGBA8888.

    Images are stored linearly. The RDP's odd-line TMEM word swap is applied
    on both the load and the fetch, so it cancels and the RDRAM image is plain
    row-major -- measured on every efcommon texture, and the reason this
    generator must not apply the swizzle that the old hit-spark sheet's
    generator applied.
    """
    width, height, bits = texture["width"], texture["height"], texture["bits"]
    base = texture["images"][frame]
    fmt = texture["fmt"]
    palette: list[tuple[int, int, int, int]] = []
    if fmt == G_IM_FMT_CI:
        palette_index = 0 if (texture["flags"] & 1) else frame
        palette_offset = texture["palettes"][palette_index]
        for entry in range(texture["palette_entries"]):
            palette.append(_rgba5551(struct.unpack_from(
                ">H", payload, palette_offset + 2 * entry)[0]))
    pixels = []
    for index in range(width * height):
        if bits == 4:
            byte = payload[base + index // 2]
            value = (byte >> 4) if (index % 2 == 0) else (byte & 0xF)
            if fmt == G_IM_FMT_CI:
                pixels.append(palette[value])
            elif fmt == G_IM_FMT_I:
                level = value * 0x11
                pixels.append((level, level, level, level))
            else:                                   # IA4: 3-bit I, 1-bit A
                level = ((value >> 1) & 7) * 255 // 7
                pixels.append((level, level, level, (value & 1) * 255))
        elif bits == 8:
            byte = payload[base + index]
            if fmt == G_IM_FMT_CI:
                pixels.append(palette[byte])
            elif fmt == G_IM_FMT_I:
                pixels.append((byte, byte, byte, byte))
            else:                                   # IA8: 4-bit I, 4-bit A
                level = (byte >> 4) * 0x11
                pixels.append((level, level, level, (byte & 0xF) * 0x11))
        elif bits == 16:
            if fmt == G_IM_FMT_IA:                  # IA16: 8-bit I, 8-bit A
                level, alpha = payload[base + 2 * index: base + 2 * index + 2]
                pixels.append((level, level, level, alpha))
            else:
                pixels.append(_rgba5551(struct.unpack_from(
                    ">H", payload, base + 2 * index)[0]))
        else:
            red, green, blue, alpha = payload[base + 4 * index:
                                              base + 4 * index + 4]
            pixels.append((red, green, blue, alpha))
    return pixels


def _rgba5551(value: int) -> tuple[int, int, int, int]:
    return (((value >> 11) & 31) * 255 // 31,
            ((value >> 6) & 31) * 255 // 31,
            ((value >> 1) & 31) * 255 // 31,
            255 if (value & 1) else 0)


# --------------------------------------------------------------------------
# reachability
# --------------------------------------------------------------------------
def strip_comments_and_literals(text: str) -> str:
    out = []
    index, size = 0, len(text)
    while index < size:
        char = text[index]
        if char == "/" and text.startswith("//", index):
            newline = text.find("\n", index)
            index = size if newline < 0 else newline
        elif char == "/" and text.startswith("/*", index):
            end = text.find("*/", index + 2)
            index = size if end < 0 else end + 2
            out.append(" ")
        elif char in "\"'":
            quote, cursor = char, index + 1
            while cursor < size and text[cursor] != quote:
                cursor += 2 if text[cursor] == "\\" else 1
            out.append(" ")
            index = cursor + 1
        else:
            out.append(char)
            index += 1
    return "".join(out)


def split_arguments(text: str) -> list[str]:
    arguments, depth, start = [], 0, 0
    for index, char in enumerate(text):
        if char in "([":
            depth += 1
        elif char in ")]":
            depth -= 1
        elif char == "," and depth == 0:
            arguments.append(text[start:index])
            start = index + 1
    arguments.append(text[start:])
    return [argument.strip() for argument in arguments]


def find_calls(text: str, name: str) -> list[list[str]]:
    calls = []
    cursor = 0
    token = name
    while True:
        found = text.find(token, cursor)
        if found < 0:
            return calls
        cursor = found + len(token)
        if found and (text[found - 1].isalnum() or text[found - 1] == "_"):
            continue
        open_paren = cursor
        while open_paren < len(text) and text[open_paren] in " \t\n":
            open_paren += 1
        if open_paren >= len(text) or text[open_paren] != "(":
            continue
        depth, index = 1, open_paren + 1
        while index < len(text) and depth:
            depth += text[index] == "("
            depth -= text[index] == ")"
            index += 1
        calls.append(split_arguments(text[open_paren + 1:index - 1]))


def parse_integer(token: str):
    token = token.strip().rstrip("uUlL")
    try:
        return int(token, 0)
    except ValueError:
        return None


def function_body(text: str, name: str):
    cursor = 0
    while True:
        found = text.find(name, cursor)
        if found < 0:
            return None
        cursor = found + len(name)
        if found and (text[found - 1].isalnum() or text[found - 1] == "_"):
            continue
        brace = text.find("{", cursor)
        paren = text.find("(", cursor)
        if paren < 0 or brace < 0 or paren > brace:
            continue
        if ";" in text[cursor:brace]:
            continue
        depth, index = 0, brace
        while index < len(text):
            depth += text[index] == "{"
            depth -= text[index] == "}"
            if depth == 0:
                return text[found:index + 1]
            index += 1
        return None


def byte_arrays(text: str) -> dict[str, list[int]]:
    """Every `u8 name[...] = { literals };` in the translation unit."""
    arrays: dict[str, list[int]] = {}
    cursor = 0
    while True:
        found = text.find("u8 ", cursor)
        if found < 0:
            return arrays
        cursor = found + 3
        if found and (text[found - 1].isalnum() or text[found - 1] == "_"):
            continue
        bracket = text.find("[", cursor)
        if bracket < 0:
            continue
        name = text[cursor:bracket].strip()
        if not name.isidentifier():
            continue
        close = text.find("]", bracket)
        equals = text.find("=", close)
        brace = text.find("{", close)
        end = text.find("}", brace)
        if -1 in (close, equals, brace, end) or equals > brace:
            continue
        values = [parse_integer(item)
                  for item in text[brace + 1:end].split(",") if item.strip()]
        if values and all(value is not None for value in values):
            arrays[name] = values


def resolve_script_ids(expression: str, arrays: dict[str, list[int]],
                       where: str) -> set[int]:
    expression = expression.strip()
    value = parse_integer(expression)
    if value is not None:
        return {value}
    if "?" in expression and ":" in expression:
        question = expression.index("?")
        depth = 0
        for index in range(question + 1, len(expression)):
            if expression[index] in "([":
                depth += 1
            elif expression[index] in ")]":
                depth -= 1
            elif expression[index] == ":" and depth == 0:
                return (resolve_script_ids(expression[question + 1:index],
                                           arrays, where)
                        | resolve_script_ids(expression[index + 1:],
                                             arrays, where))
    bracket = expression.find("[")
    if bracket > 0:
        name = expression[:bracket].strip()
        if name in arrays:
            return set(arrays[name])
    raise SystemExit(f"{where}: cannot resolve script id `{expression}`")


def _called_ef_functions(body: str) -> list[str]:
    """`ef*` identifiers this body calls, for the intra-module call closure."""
    names, index = [], 0
    while True:
        found = body.find("ef", index)
        if found < 0:
            return names
        index = found + 2
        if found and (body[found - 1].isalnum() or body[found - 1] == "_"):
            continue
        end = found
        while end < len(body) and (body[end].isalnum() or body[end] == "_"):
            end += 1
        cursor = end
        while cursor < len(body) and body[cursor] in " \t\n":
            cursor += 1
        if cursor < len(body) and body[cursor] == "(":
            names.append(body[found:end])
        index = end


def derive_reachable_scripts(repo_root: Path, scripts: list[dict]) -> dict:
    """Close the P1 effect seams over the bank's own spawn graph."""
    text = strip_comments_and_literals(
        (repo_root / EFMANAGER).read_text(encoding="utf-8", errors="replace")
    )
    arrays = byte_arrays(text)
    # Explicit live seams override the historical skipped census. Several P2
    # source forwards began life as weak no-ops and therefore remain named in
    # SKIPPED_OVERRIDES; once a public forward is admitted, reachability must
    # follow the live seam rather than that old classification.
    seams = sorted((census.SUBSTITUTES - census.SKIPPED_OVERRIDES) |
                   P1_EXTRA_SEAMS | P1_PARTICLE_SEAMS)
    seeds: dict[int, list[str]] = {}
    helpers: dict[str, list[str]] = {}
    for seam in seams:
        if seam in EXPLICIT_SEAM_SCRIPT_IDS:
            for script_id in EXPLICIT_SEAM_SCRIPT_IDS[seam]:
                seeds.setdefault(script_id, []).append(seam)
            continue
        # A seam may reach the bank through an efmanager-internal helper --
        # efManagerDamageSpawnOrbsRandomMakeEffect just forwards to
        # efManagerDamageSpawnOrbsMakeEffect -- so close over the module's own
        # call graph instead of reading one body.
        visited: set[str] = set()
        pending = [seam]
        while pending:
            name = pending.pop()
            if name in visited:
                continue
            visited.add(name)
            body = function_body(text, name)
            if body is None:
                if name == seam:
                    raise SystemExit(f"{EFMANAGER}: no body for P1 seam {seam}")
                continue
            if name != seam:
                helpers.setdefault(seam, []).append(name)
            for constructor, argument in SCRIPT_CONSTRUCTORS.items():
                for call in find_calls(body, constructor):
                    if len(call) <= argument:
                        continue
                    if EFCOMMON_BANK_TOKEN not in call[argument - 1]:
                        continue
                    for script_id in resolve_script_ids(
                            call[argument], arrays,
                            f"{seam}->{name}/{constructor}"):
                        seeds.setdefault(script_id, []).append(seam)
            for callee in sorted(set(_called_ef_functions(body)) - visited):
                pending.append(callee)
    if not seeds:
        raise SystemExit(f"{EFMANAGER}: P1 seams named no efcommon script")
    # Every public maker that can start an efcommon script must be a seam: a
    # maker left off the list fails closed at runtime with nothing but the
    # reject ring to show for it (0x69, the item spawn swirl, until 2026-10-04).
    unlisted = []
    for maker in sorted(set(re.findall(
            r"^[A-Za-z_][\w \t\*]*?\b(efManager\w*MakeEffect\w*)\s*\([^;{}]*\)\s*\{",
            text, re.M)) - set(seams)):
        visited: set[str] = set()
        pending = [maker]
        names_script = False
        while pending and not names_script:
            name = pending.pop()
            if name in visited:
                continue
            visited.add(name)
            body = function_body(text, name)
            if body is None:
                continue
            for constructor, argument in SCRIPT_CONSTRUCTORS.items():
                for call in find_calls(body, constructor):
                    if ((len(call) > argument) and
                            (EFCOMMON_BANK_TOKEN in call[argument - 1])):
                        names_script = True
            pending.extend(sorted(set(_called_ef_functions(body)) - visited))
        if (names_script and (maker not in EXPLICIT_SEAM_SCRIPT_IDS) and
                (maker not in PARAMETERIZED_SEAM_HELPERS)):
            unlisted.append(maker)
    if unlisted:
        raise SystemExit(f"{EFMANAGER}: makers start efcommon scripts but are "
                         f"not seams: {', '.join(unlisted)}")
    unknown = sorted(sid for sid in seeds if sid >= len(scripts))
    if unknown:
        raise SystemExit(f"P1 seams name out-of-range scripts {unknown}")

    reachable: set[int] = set()
    pending = sorted(seeds)
    spawn_edges: dict[int, list[int]] = {}
    while pending:
        script_id = pending.pop()
        if script_id in reachable:
            continue
        reachable.add(script_id)
        children = sorted(spawned_scripts(scripts[script_id], len(scripts)))
        if children:
            spawn_edges[script_id] = children
        pending.extend(children)
    return {
        "seams": seams,
        "seam_helpers": {seam: sorted(set(names))
                         for seam, names in helpers.items()},
        "seeds": {sid: sorted(set(names)) for sid, names in seeds.items()},
        "reachable": sorted(reachable),
        "spawn_edges": spawn_edges,
    }


# --------------------------------------------------------------------------
# DS texel conversion
# --------------------------------------------------------------------------
def expand_5bit(value: int) -> int:
    """The one 5-bit -> 8-bit expansion. Source decode, palette fitting and the
    decode-back check must all use it or the self-check reports phantom error."""
    return value * 255 // 31


def quantise_channel_5bit(value: int) -> int:
    return expand_5bit((value * 31 + 127) // 255)


def to_bgr555(colour: tuple[int, int, int]) -> int:
    return (((colour[0] * 31 + 127) // 255)
            | (((colour[1] * 31 + 127) // 255) << 5)
            | (((colour[2] * 31 + 127) // 255) << 10))


def build_palette(colours: Counter, budget: int) -> list[tuple[int, int, int]]:
    """Deterministic weighted k-means over 5-bit-quantised source colours."""
    unique = sorted({tuple(quantise_channel_5bit(channel)
                           for channel in colour) for colour in colours})
    if not unique:
        return []
    weights: Counter = Counter()
    for colour, count in colours.items():
        weights[tuple(quantise_channel_5bit(channel)
                      for channel in colour)] += count
    if len(unique) <= budget:
        return unique
    centres = [max(unique, key=lambda colour: (weights[colour], colour))]
    while len(centres) < budget:
        best, best_distance = None, -1
        for colour in unique:
            distance = min(sum((a - b) ** 2 for a, b in zip(colour, centre))
                           for centre in centres)
            if distance > best_distance or (distance == best_distance
                                            and colour < best):
                best, best_distance = colour, distance
        if best_distance <= 0:
            break
        centres.append(best)
    for _round in range(32):
        buckets: list[list[tuple[int, int, int]]] = [[] for _ in centres]
        for colour in unique:
            index = min(range(len(centres)),
                        key=lambda i: (sum((a - b) ** 2 for a, b
                                           in zip(colour, centres[i])), i))
            buckets[index].append(colour)
        moved = False
        for index, bucket in enumerate(buckets):
            if not bucket:
                continue
            total = sum(weights[colour] for colour in bucket)
            centre = tuple(
                quantise_channel_5bit(
                    round(sum(colour[channel] * weights[colour]
                              for colour in bucket) / total))
                for channel in range(3)
            )
            if centre != centres[index]:
                centres[index] = centre
                moved = True
        if not moved:
            break
    return sorted(set(centres))


def quantise_alpha(alpha: int, levels: int) -> int:
    if levels == 2:
        return 255 if alpha >= 128 else 0
    step = levels - 1
    return (alpha * step + 127) // 255 * 255 // step


def evaluate_format(frames: list[list[tuple[int, int, int, int]]],
                    ds_format: int):
    """Return (palette, mean_error, max_error) in premultiplied 0..255 units."""
    max_colours, alpha_levels = DS_FORMAT_CAPS[ds_format]
    histogram: Counter = Counter()
    for frame in frames:
        histogram.update(frame)
    opaque: Counter = Counter()
    for (red, green, blue, alpha), count in histogram.items():
        if alpha:
            opaque[(red, green, blue)] += count
    palette = ([] if ds_format == DS_DIRECT16
               else build_palette(opaque, max_colours))
    if len(palette) > max_colours:
        return None
    total = error_sum = 0
    error_max = 0.0
    for (red, green, blue, alpha), count in histogram.items():
        packed_alpha = quantise_alpha(alpha, alpha_levels)
        if ds_format == DS_DIRECT16:
            colour = tuple(quantise_channel_5bit(c)
                           for c in (red, green, blue))
        elif packed_alpha == 0 and ds_format in DS_PALETTE_FORMATS:
            colour = (0, 0, 0)
        elif palette:
            colour = min(palette,
                         key=lambda entry: sum((a - b) ** 2 for a, b in
                                               zip(entry, (red, green, blue))))
        else:
            colour = (0, 0, 0)
        error = max(abs(red * alpha - colour[0] * packed_alpha),
                    abs(green * alpha - colour[1] * packed_alpha),
                    abs(blue * alpha - colour[2] * packed_alpha)) / 255.0
        error_sum += error * count
        error_max = max(error_max, error)
        total += count
    return palette, error_sum / total, error_max


def choose_ds_format(texture: dict,
                     frames: list[list[tuple[int, int, int, int]]]):
    """Cheapest DS format that keeps the source's alpha resolution.

    Graded source alpha may only land in A5I3/A3I5; the palette formats carry
    one transparency bit and would flatten a particle's soft edge into a hard
    stencil. Within the surviving candidates the smallest image wins, and
    measured premultiplied error breaks ties -- which is what puts the
    RGBA32 explosion frames in A3I5 rather than the 48-bytes-cheaper A5I3.

    A palette format whose capacity is smaller than the source's own colour
    count is refused outright, for the same reason graded alpha refuses the
    palette formats: it is a resolution loss, not a rounding error. Without
    that test the "no candidate is exact, so take the cheapest" fallback picks
    the WORST survivor -- when the P1 seam list grew on 2026-07-31 it put two
    six- and four-grey IA4 sources (textures 9 and 22) into three-colour PAL4
    at max error 28, where one step up to PAL16 costs 128 bytes each of NitroFS
    payload and lands on 4, the irreducible BGR555 rounding floor.
    """
    alphas = {pixel[3] for frame in frames for pixel in frame}
    graded = not alphas <= {0, 255}
    candidates = DS_ALPHA_FORMATS if graded else \
        (DS_PAL4, DS_PAL16, DS_PAL256, DS_DIRECT16)
    # Counted after 5-bit quantisation: two source colours that land on the same
    # BGR555 entry are merged by the hardware's colour depth, not by the format
    # choice, and charging that to the palette would over-promote every texture.
    needed = len({tuple(quantise_channel_5bit(channel) for channel in pixel[:3])
                  for frame in frames for pixel in frame if pixel[3]})
    results = []
    for ds_format in candidates:
        if ds_format in DS_PALETTE_FORMATS and \
                DS_FORMAT_CAPS[ds_format][0] < needed:
            continue
        evaluated = evaluate_format(frames, ds_format)
        if evaluated is None:
            continue
        palette, mean_error, max_error = evaluated
        image_bytes = (texture["width"] * texture["height"]
                       * DS_FORMAT_BITS[ds_format] // 8)
        results.append((DS_FORMAT_BITS[ds_format], ds_format, palette,
                        mean_error, max_error,
                        image_bytes * texture["frames"]))
    if not results:
        raise SystemExit(f"texture {texture['id']}: no DS format fits")
    exact = [row for row in results if row[4] == 0.0]
    pool = exact or results
    cheapest_bits = min(row[0] for row in pool)
    pool = [row for row in pool if row[0] == cheapest_bits]
    return min(pool, key=lambda row: (row[3], row[4], -row[1]))


def encode_frame(pixels: list[tuple[int, int, int, int]], ds_format: int,
                 palette: list[tuple[int, int, int]], width: int) -> bytes:
    bits = DS_FORMAT_BITS[ds_format]
    if width * bits % 8:
        raise SystemExit(f"width {width} is not a whole number of bytes "
                         f"in {DS_FORMAT_NAMES[ds_format]}")
    _max_colours, alpha_levels = DS_FORMAT_CAPS[ds_format]
    base = 1 if ds_format in DS_PALETTE_FORMATS else 0
    out = bytearray()
    accumulator = shift = 0
    for red, green, blue, alpha in pixels:
        if ds_format == DS_DIRECT16:
            value = to_bgr555((red, green, blue))
            out += struct.pack("<H", value | (0x8000 if alpha >= 128 else 0))
            continue
        if ds_format in DS_PALETTE_FORMATS and alpha < 128:
            index = 0
        else:
            index = base + min(
                range(len(palette)),
                key=lambda i: (sum((a - b) ** 2 for a, b in
                                   zip(palette[i], (red, green, blue))), i)
            )
        if ds_format == DS_A3I5:
            out.append(((alpha * 7 + 127) // 255 << 5) | (index & 0x1F))
        elif ds_format == DS_A5I3:
            out.append(((alpha * 31 + 127) // 255 << 3) | (index & 0x07))
        elif ds_format == DS_PAL256:
            out.append(index)
        else:
            accumulator |= (index & ((1 << bits) - 1)) << shift
            shift += bits
            if shift == 8:
                out.append(accumulator)
                accumulator = shift = 0
    if shift:
        raise SystemExit("frame did not pack into whole bytes")
    if len(out) != len(pixels) * bits // 8:
        raise SystemExit("encoded frame size mismatch")
    return bytes(out)


def decode_ds_frame(data: bytes, ds_format: int, palette_entries: list[int],
                    count: int) -> list[tuple[int, int, int, int]]:
    """Decode packed DS texels back to RGBA8888.

    The encoder is only trustworthy if reading its own output reproduces the
    error the format chooser measured, so build_pack decodes every frame it
    emits and compares. A wrong nibble order or alpha shift moves that number.
    """
    bits = DS_FORMAT_BITS[ds_format]
    colours = [(expand_5bit(entry & 31), expand_5bit((entry >> 5) & 31),
                expand_5bit((entry >> 10) & 31)) for entry in palette_entries]
    pixels = []
    for index in range(count):
        if ds_format == DS_DIRECT16:
            value = struct.unpack_from("<H", data, 2 * index)[0]
            pixels.append((expand_5bit(value & 31),
                           expand_5bit((value >> 5) & 31),
                           expand_5bit((value >> 10) & 31),
                           255 if (value & 0x8000) else 0))
            continue
        if bits == 8:
            byte = data[index]
        else:
            per_byte = 8 // bits
            byte = (data[index // per_byte]
                    >> (bits * (index % per_byte))) & ((1 << bits) - 1)
        if ds_format == DS_A3I5:
            alpha = (byte >> 5) * 255 // 7
            colour = colours[byte & 0x1F]
        elif ds_format == DS_A5I3:
            alpha = (byte >> 3) * 255 // 31
            colour = colours[byte & 0x07]
        else:
            alpha = 0 if byte == 0 else 255
            colour = (0, 0, 0) if byte == 0 else colours[byte]
        pixels.append((colour[0], colour[1], colour[2], alpha))
    return pixels


def measure_error(source: list[list[tuple[int, int, int, int]]],
                  decoded: list[list[tuple[int, int, int, int]]]):
    total = 0
    error_sum = 0.0
    error_max = 0.0
    for source_frame, decoded_frame in zip(source, decoded):
        for (red, green, blue, alpha), (dr, dg, db, da) in zip(source_frame,
                                                               decoded_frame):
            error = max(abs(red * alpha - dr * da),
                        abs(green * alpha - dg * da),
                        abs(blue * alpha - db * da)) / 255.0
            error_sum += error
            error_max = max(error_max, error)
            total += 1
    return error_sum / total, error_max


# --------------------------------------------------------------------------
# pack
# --------------------------------------------------------------------------
def shelf_pack(cells: list[dict], width: int, height: int,
               sheets: int = 1):
    """Place fixed cells into `sheets` sheets. Placements, or None if it fails.

    NO LONGER A SHELF PACKER, AND THE DIFFERENCE IS THREE P1 TEXTURES.
    The old implementation swept one cursor across one shelf at a time and
    abandoned a shelf the moment the cell height changed, so a sheet could only
    ever be filled by descending height in one pass. That is optimal for a
    single sheet whose cells arrive sorted; it is NOT optimal across four
    sheets, because each height class strands the tail of its own last row and
    nothing can ever come back for it.

    MEASURED 2026-08-14, on the admitted set this file already produces: the
    four 8,192-byte sheets held 27,520 texels of 32,768 -- 5,248 FREE -- and
    the packer still refused every one of the seven excluded textures, each of
    which is a single 32x32 cell of 1,024 texels. Sheet 3 alone had 4,736 free
    texels, but they were 16-tall shelf tails and a 24-row strip at the bottom,
    and a 32x32 cell needs a 32-tall run. So shield-break texture 4 and side-KO
    textures 11 and 14 (BUGS.md's open P1 coverage row) were excluded by
    LAYOUT, not by VRAM, and every proposed fix -- more sheets, a bigger sheet,
    a dedicated allocation, dropping the cell cap to 32 -- was paying real
    resources for space the atlas already owned.

    First-fit-decreasing over a per-sheet occupancy bitmap gets them in.
    Cells are sorted by descending area (then height, then width, then input
    index, so the result is deterministic and does not depend on dict order),
    and each is placed at the first free position in sheet/row/column order.
    Every cell is a power of two on both axes and the sheet is 128x64, so the
    residue after a big cell is itself a run of aligned free columns that the
    smaller cells fit exactly -- which is why plain first-fit is enough here and
    a guillotine or buddy allocator would be extra machinery for no extra cells.

    Cells may not overlap and may not leave the sheet; nothing else constrains
    placement. The renderer takes each cell's (sheet, x, y, w, h) straight from
    the frame table into glTexCoord2t16, and the c156 MASKS/MASKT mirroring
    works on that cell's own UV span, so an arbitrary origin costs nothing.

    `sheets` is how many SEPARATE sheets of width x height may be used, and a
    placement is (sheet, x, y). Overflowing one sheet starts the next rather
    than failing; only running out of room in the last sheet fails. See
    QUAD_ATLAS_SHEETS_MAX for why the sheet count is the free variable and the
    sheet SIZE is not.

    The row bitmaps are Python ints, one per sheet row, and a candidate row's
    free columns are collapsed by a doubling shift-and so a 64-wide cell costs
    six ANDs rather than sixty-three. The total-area precheck exists because
    the admission loop calls this once per candidate at every rung of the cell
    ladder, and the overwhelmingly common answer once the sheet is full is
    "cannot possibly fit".
    """
    total = 0
    for cell in cells:
        if (cell["w"] > width) or (cell["h"] > height):
            return None
        total += cell["w"] * cell["h"]
    if total > width * height * sheets:
        return None

    full = (1 << width) - 1
    rows = [[0] * height for _ in range(sheets)]
    order = sorted(range(len(cells)),
                   key=lambda i: (-cells[i]["h"] * cells[i]["w"],
                                  -cells[i]["h"], -cells[i]["w"], i))
    placed = {}
    for index in order:
        cell = cells[index]
        cell_w = cell["w"]
        cell_h = cell["h"]
        mask = (1 << cell_w) - 1
        spot = None
        for sheet in range(sheets):
            sheet_rows = rows[sheet]
            for origin_y in range(height - cell_h + 1):
                band = 0
                for row in range(origin_y, origin_y + cell_h):
                    band |= sheet_rows[row]
                    if band == full:
                        break
                if band == full:
                    continue
                # Bit x survives iff columns x .. x + cell_w - 1 are all free.
                free = ~band & full
                span = 1
                while span < cell_w:
                    step = min(span, cell_w - span)
                    free &= free >> step
                    span += step
                if free == 0:
                    continue
                spot = (sheet, (free & -free).bit_length() - 1, origin_y)
                break
            if spot is not None:
                break
        if spot is None:
            return None
        sheet, origin_x, origin_y = spot
        placement_mask = mask << origin_x
        for row in range(origin_y, origin_y + cell_h):
            rows[sheet][row] |= placement_mask
        placed[index] = spot
    return placed


def palette_grouped_pack(cells: list[dict],
                         frames_by_texture: dict[int, list[list]],
                         sheets_max: int = QUAD_ATLAS_SHEETS_MAX):
    """shelf_pack, with the sheets split by what their palettes must hold.

    Each sheet has ONE 32-entry palette. Most particle textures are grey
    (I4/IA sources whose colour comes from the quad's vertex colour), and any
    number of grey cells share a grey ramp at no cost; a coloured cell on the
    same sheet takes entries away from all of them. Measured 2026-10-04 when
    28/31/35/36 joined: first-fit by area alone put seven textures, four of
    them coloured, on one sheet and raised DamageNormalLight (33) from 9.3 to
    14.5 mean premultiplied error. So grey cells pack first into the fewest
    sheets, and coloured cells fill the rest in hue order, a sheet at a time,
    so neighbouring hues share a table. None when that split does not fit;
    the caller then packs by area alone.
    """
    def chroma_key(cell: dict):
        texels = [texel for frame in frames_by_texture[cell["texture"]]
                  for texel in frame if texel[3] > 0]
        chroma = max((max(texel[:3]) - min(texel[:3]) for texel in texels),
                     default=0)
        if chroma <= 24:
            return None
        weight = sum(texel[3] for texel in texels) or 1
        red = sum(texel[0] * texel[3] for texel in texels) / weight
        green = sum(texel[1] * texel[3] for texel in texels) / weight
        blue = sum(texel[2] * texel[3] for texel in texels) / weight
        hue = colorsys.rgb_to_hsv(red / 255.0, green / 255.0, blue / 255.0)[0]
        return (hue, cell["texture"], cell["frame"])

    keys = [chroma_key(cell) for cell in cells]
    grey = [index for index, key in enumerate(keys) if key is None]
    coloured = sorted((index for index, key in enumerate(keys)
                       if key is not None), key=lambda index: keys[index])
    for grey_sheets in range(1, sheets_max):
        grey_placed = shelf_pack([cells[index] for index in grey],
                                 QUAD_ATLAS_WIDTH, QUAD_ATLAS_HEIGHT,
                                 grey_sheets)
        if grey_placed is None:
            continue
        placement = {grey[local]: spot for local, spot in grey_placed.items()}
        sheet = grey_sheets
        start = 0
        while start < len(coloured):
            if sheet >= sheets_max:
                break
            # The longest hue-ordered run from `start` that fits this sheet.
            end = start
            best = None
            while end < len(coloured):
                trial = shelf_pack([cells[index]
                                    for index in coloured[start:end + 1]],
                                   QUAD_ATLAS_WIDTH, QUAD_ATLAS_HEIGHT, 1)
                if trial is None:
                    break
                best = trial
                end += 1
            if best is None:
                break
            for local, (_, origin_x, origin_y) in best.items():
                placement[coloured[start + local]] = (sheet, origin_x,
                                                      origin_y)
            start = end
            sheet += 1
        if start == len(coloured):
            return fold_last_sheets(cells, placement)
    return None


def fold_last_sheets(cells: list[dict], placement: dict) -> dict:
    """Move the last sheet's cells into the free room of the sheets before
    it while all of them fit, nearest sheet first (the hue order puts the
    nearest colours there, the grey sheets last). 2026-10-23, P8 loop V: at
    0.75x the frame-0 cells grouped into eight sheets, the eighth holding two
    cells (704 texels) that the fourth grey sheet had room for, and that
    sheet is one more for animation frames. A cell only joins another sheet's
    palette; nothing else about it changes."""
    full = (1 << QUAD_ATLAS_WIDTH) - 1
    while True:
        last = max(sheet for sheet, _, _ in placement.values())
        if last == 0:
            return placement
        rows = [[0] * QUAD_ATLAS_HEIGHT for _ in range(last)]
        for index, (sheet, origin_x, origin_y) in placement.items():
            if sheet < last:
                mask = ((1 << cells[index]["w"]) - 1) << origin_x
                for row in range(origin_y, origin_y + cells[index]["h"]):
                    rows[sheet][row] |= mask
        moving = sorted((index for index, (sheet, _, _) in placement.items()
                         if sheet == last),
                        key=lambda index: (-cells[index]["w"] * cells[index]["h"],
                                           index))
        moved = {}
        for index in moving:
            cell = cells[index]
            spot = None
            for sheet in range(last - 1, -1, -1):
                if all(row == full for row in rows[sheet]):
                    continue
                origin = first_fit_cell(rows[sheet], cell["w"], cell["h"])
                if origin is not None:
                    spot = (sheet, origin[0], origin[1])
                    break
            if spot is None:
                return placement
            sheet, origin_x, origin_y = spot
            mask = ((1 << cell["w"]) - 1) << origin_x
            for row in range(origin_y, origin_y + cell["h"]):
                rows[sheet][row] |= mask
            moved[index] = spot
        placement = dict(placement)
        placement.update(moved)


def area_average_cell(pixels: list[tuple[int, int, int, int]],
                      src_w: int, src_h: int,
                      cell_w: int, cell_h: int) -> list[tuple[int, int, int, int]]:
    """A non-integer reduction (QUAD_CELL_SIZE): each cell texel averages the
    source texels it covers, weighted by covered area -- the integer box
    average below, generalised to fractional spans."""
    def spans(src: int, dst: int, index: int) -> list[tuple[int, float]]:
        start = index * src / dst
        end = (index + 1) * src / dst
        out = []
        texel = int(start)
        while texel < end and texel < src:
            weight = min(end, texel + 1) - max(start, texel)
            if weight > 0:
                out.append((texel, weight))
            texel += 1
        return out

    grid = []
    for row in range(cell_h):
        rows = spans(src_h, cell_h, row)
        for column in range(cell_w):
            columns = spans(src_w, cell_w, column)
            total = [0.0, 0.0, 0.0, 0.0]
            area = 0.0
            for y, wy in rows:
                for x, wx in columns:
                    texel = pixels[y * src_w + x]
                    weight = wy * wx
                    for channel in range(4):
                        total[channel] += texel[channel] * weight
                    area += weight
            grid.append(tuple(int(value / area + 0.5) for value in total))
    return grid


def build_quad_sheet(textures: list[dict], report_rows: list[dict],
                     frames_by_texture: dict[int, list[list]],
                     extra_candidates: list[dict] | None = None) -> dict:
    """The DS draw path's payload: one 64x64 RGB555+A1 atlas.

    A SECOND encoding of the same texels, on purpose. The pack above chooses a
    format per texture by measured error and gets the whole reachable set into
    137,152 bytes, which is right for a payload that only has to exist -- but
    those formats are paletted (PAL4/PAL16/PAL256) or alpha-indexed
    (A3I5/A5I3), and the renderer's texture cache uploads GL_RGBA and has no
    palette slot in its key. Teaching it palettes to save bytes we are not
    short of would be the expensive way round.

    One texture per frame would exhaust GL names and break the triangle batch.
    Any second or larger allocation was measured unsafe. The KO-only frames are
    therefore box-averaged to 8x8 so their exact closure fits in the 8 KiB sheet
    already proven by the stage-cache gate.

    Admission is by ascending texture size, keeping each candidate only if the
    whole set still packs -- the packer decides, not a byte budget, because
    shelf waste is real and a byte count would admit a set that cannot be laid
    out.

    Excluded textures are NAMED in the report rather than silently dropped: the
    runtime fails closed on a missing texture, so a BUGS.md row that needs one
    of the big multi-frame animations back reads the exclusion list, and the
    honest answer for those is halving 64x64x10 rather than growing the atlas.
    """
    def build_candidates(rung: int) -> list[dict]:
        rows = []
        for report in report_rows:
            if not report["packed"]:
                continue
            texture = textures[report["texture"]]
            cell_max = QUAD_CELL_MAX
            if texture["id"] in QUAD_KO_LIVE:
                cell_max = QUAD_KO_CELL_MAX
            elif texture["frames"] >= QUAD_LONG_ANIMATION_FRAMES:
                cell_max = QUAD_LONG_ANIMATION_CELL_MAX
            if texture["id"] == 7:
                cell_max = min(cell_max, QUAD_HEAL_SPARKLE_CELL_MAX)
            elif texture["id"] == 46:
                cell_max = min(cell_max, QUAD_THUNDER_AMP_CELL_MAX)
            # The ladder scales the whole sheet together rather than one class of
            # texture, so a rung is a single readable statement about the atlas
            # ("everything at source", "everything at half") instead of three
            # interacting caps. The per-class caps still bound their own rows.
            cell_max = min(cell_max, rung)
            cell_w, cell_h = quad_cell_dims(texture["width"],
                                            texture["height"], cell_max)
            if texture["id"] in QUAD_CELL_SIZE:
                cell_w = cell_h = min(QUAD_CELL_SIZE[texture["id"]], rung)
            frame_list = quad_texture_frame_list(texture["id"],
                                                 texture["frames"])
            rows.append({
                "texture": texture["id"],
                "width": cell_w,
                "height": cell_h,
                "source_width": texture["width"],
                "source_height": texture["height"],
                "frames": texture["frames"],
                "frame_list": frame_list,
                "packed_frames": len(frame_list),
                "bytes": cell_w * cell_h * len(frame_list),
            })
        return rows

    # Dream Land's leaves and dust are measured-live too -- a 2026-08-01
    # both-CPU soak caught the game asking for scripts 0 and 1 of that bank and
    # being refused -- so they sort with the common bank's live set rather than
    # behind it. They are 16x16x4 = 1,024 texels against the 1,408 the common
    # set leaves free.
    live = set(QUAD_MEASURED_LIVE | QUAD_RESTORED_SOURCE_LIVE)
    for candidate in (extra_candidates or ()):
        if candidate.get("live"):
            live.add(candidate["texture"])

    def candidate_set(rung: int) -> list[dict]:
        rows = build_candidates(rung)
        rows.extend(dict(row) for row in (extra_candidates or ()))
        for row in rows:
            quad_base_scale_row(row)
        # Measured-live first, then ascending size. Admission is greedy and the
        # sheet is now half what it was, so "smallest first" alone would fill it
        # with whatever happens to be small and let a texture a match actually
        # draws fall off the end.
        #
        # Ranked on SOURCE cost, not on the cell or the capped cost, so the
        # admission order is the same at every (cell cap, frame cap) the search
        # below tries. Ranking on the trial cost would reshuffle priorities as
        # the search moved and make one setting's result depend on the ceiling
        # it started from -- a very quiet way for the sheet to change when
        # somebody edits an unrelated constant.
        rows.sort(key=lambda row: (row["texture"] not in live,
                                   row.get("source_width", row["width"]) *
                                   row.get("source_height", row["height"]) *
                                   row["frames"], row["texture"]))
        return rows

    def cells_for(rows):
        cells = []
        for row in rows:
            # SOURCE frame indices, which may be a decimated subset -- see
            # quad_frame_list and the runtime's nearest-earlier lookup. Rows
            # without the key are the Pupupu extras, which are short enough
            # that the cap never bites.
            frame_list = row.get("frame_list")
            if frame_list is None:
                frame_list = quad_frame_list(row["frames"])
            for frame in frame_list:
                cells.append({"w": row["width"], "h": row["height"],
                              "src_w": row.get("source_width", row["width"]),
                              "src_h": row.get("source_height", row["height"]),
                              "texture": row["texture"], "frame": frame,
                              # Lookup key vs texels -- the same for every
                              # texture but the one QUAD_HELD_FRAME names.
                              "source": quad_cell_source_frame(
                                  row["texture"], row["frames"], frame_list,
                                  frame)})
        return cells

    def admit_at(rows: list[dict], cap: int) -> tuple[list[dict], list[dict]]:
        """Greedy admission with every animation decimated to `cap` frames."""
        admitted: list[dict] = []
        excluded: list[dict] = []
        for candidate in rows:
            trial = dict(candidate)
            trial["frame_list"] = quad_texture_frame_list(
                candidate["texture"], candidate["frames"], cap)
            trial["packed_frames"] = len(trial["frame_list"])
            trial["bytes"] = (candidate["width"] * candidate["height"] *
                              trial["packed_frames"])
            if shelf_pack(cells_for(admitted + [trial]), QUAD_ATLAS_WIDTH,
                          QUAD_ATLAS_HEIGHT, QUAD_ATLAS_SHEETS_MAX) is None:
                excluded.append(trial)
            else:
                admitted.append(trial)
        return admitted, excluded

    # SELF-TUNING, and the reason is that a hand-picked setting is a number
    # somebody has to re-derive every time an effect is added. The constraint is
    # not byte count -- at cap 3 the sheet had 896 free bytes and STILL could not
    # seat texture 66's four 16x16 cells, because shelf packing groups by exact
    # height and the 16-tall shelves were full. So the only honest way to choose
    # is to try the good settings and keep the best that refuses nothing live.
    #
    # RESOLUTION IS TRIED BEFORE FRAME RATE, and that order is the owner's, not a
    # preference. The 2026-08-02 decimation pass got every missing effect drawing
    # and his verdict on the row was "better but looks EXTREMELY PIXELATED and low
    # quality" -- so when two settings both seat the whole live set, the sheet is
    # better spent on texels than on frames. Swept on the host before any ROM
    # (scratchpad atlas_policy_sweep), inside the unchanged 8,192-byte sheet:
    #
    #   long cell  cap  admitted  texels  named effects
    #           8    2        33   8,000  DustDash/DamageFire/DamageNormal* 8x8
    #          16    1        32   6,592  ...all of them 16x16
    #
    # i.e. FOUR TIMES the texels per frame on exactly the effects BUGS.md names
    # ("running foot dust VFX, fireball hit VFX ..."), for one frame instead of
    # two. No cap from 6 down to 2 seats the live set at 16x16, so the choice is
    # genuinely 8x8x2f against 16x16x1f and not a free lunch: what is spent is the
    # animation, which PROJECT_GOAL.md allows in as many words ("static
    # substitutes for expensive animation", "reduced animation update rates"),
    # and what is bought is the resolution the owner actually complained about.
    # Two frames of a ten-frame animation was a strobe between frame 0 and frame
    # 9, not motion.
    #
    # The KO cap stays 8: at 16 the sheet drops texture 25 (DamageCoin), which is
    # live. If the sheet ever grows, this loop takes the better setting on its own
    # without anyone editing a constant.
    admitted, excluded = [], []
    chosen_cap = QUAD_BASE_FRAME_CAP
    chosen_rung = QUAD_CELL_LADDER[0]
    for rung in QUAD_CELL_LADDER:
        rows = candidate_set(rung)
        seated = False
        for cap in range(QUAD_BASE_FRAME_CAP, 0, -1):
            admitted, excluded = admit_at(rows, cap)
            chosen_cap = cap
            chosen_rung = rung
            if not excluded:
                seated = True
                break
        if seated:
            break
    # A packed texture with no cell is an effect that draws nothing: the
    # runtime fails closed on it and only the quad miss mask notices. That is
    # a build failure, not a report row.
    if excluded:
        raise SystemExit(
            "quad atlas cannot seat every packed particle texture; excluded: " +
            ", ".join(str(row["texture"]) for row in excluded))
    excluded.sort(key=lambda row: row["texture"])
    admitted.sort(key=lambda row: row["texture"])

    cells = cells_for(admitted)
    placement = palette_grouped_pack(cells, frames_by_texture)
    if placement is None:
        placement = shelf_pack(cells, QUAD_ATLAS_WIDTH, QUAD_ATLAS_HEIGHT,
                               QUAD_ATLAS_SHEETS_MAX)
    if placement is None:
        raise SystemExit("quad atlas failed to pack its own admitted set")
    sheets_used = max(sheet for sheet, _, _ in placement.values()) + 1
    # NDSParticleQuadFrame.sheet is a u8 and the runtime indexes a fixed array
    # with it, so an out-of-range sheet would bind another sheet's texels under
    # this cell's coordinates rather than fail. Cheap to assert here; impossible
    # to see on screen.
    if not (0 < sheets_used <= QUAD_ATLAS_SHEETS_MAX) or sheets_used > 255:
        raise SystemExit(f"quad atlas packed into {sheets_used} sheets, "
                         f"outside 1..{QUAD_ATLAS_SHEETS_MAX}")

    atlas, palettes, palette_payload, frame_rows = encode_quad_sheets(
        cells, placement, sheets_used, frames_by_texture)
    used = sum(row["bytes"] for row in admitted)
    return {
        "payload": bytes(atlas) + bytes(palette_payload),
        "admitted": admitted,
        "excluded": excluded,
        "frame_cap": chosen_cap,
        "cell_cap": chosen_rung,
        "frames": frame_rows,
        "held_frames": {str(cell["texture"]): cell["source"]
                        for cell in cells if cell["source"] != cell["frame"]},
        "bytes": used,
        "atlas_bytes": len(atlas),
        "palette_offset": len(atlas),
        "palette_entries": QUAD_ATLAS_PALETTE_ENTRIES,
        "palette_sheet_entries": [len(palette) for palette in palettes],
        "palette_stride_bytes": QUAD_ATLAS_PALETTE_ENTRIES * 2,
        "palette_bytes": len(palette_payload),
        "width": QUAD_ATLAS_WIDTH,
        "height": QUAD_ATLAS_HEIGHT,
        "sheets": sheets_used,
        "sheet_bytes": QUAD_SHEET_BUDGET_BYTES,
        "budget_bytes": QUAD_SHEET_BUDGET_BYTES * sheets_used,
    }


def encode_quad_sheets(cells: list[dict], placement: dict, sheets_used: int,
                       frames_by_texture: dict[int, list[list]]):
    """Reduce each cell from its source frame, build one palette a sheet and
    encode the sheets: (atlas bytes, palettes, palette block, frame rows)."""
    # Two passes: the shared palette has to see every admitted texel first.
    box_averaged = []
    for cell in cells:
        pixels = frames_by_texture[cell["texture"]][cell["source"]]
        if len(pixels) != cell["src_w"] * cell["src_h"]:
            raise SystemExit(
                f"quad atlas texture {cell['texture']} frame {cell['source']} "
                f"has {len(pixels)} pixels, expected "
                f"{cell['src_w'] * cell['src_h']}")
        if (cell["src_w"] % cell["w"]) or (cell["src_h"] % cell["h"]):
            box_averaged.append(area_average_cell(
                pixels, cell["src_w"], cell["src_h"], cell["w"], cell["h"]))
            continue
        step_x = cell["src_w"] // cell["w"]
        step_y = cell["src_h"] // cell["h"]
        preserve_sparkle_coverage = (
            cell["texture"] == 7 and (step_x > 1 or step_y > 1))
        grid = []
        for row in range(cell["h"]):
            for column in range(cell["w"]):
                red = green = blue = alpha = 0
                strongest = (0, 0, 0, 0)
                for sub_y in range(step_y):
                    source = ((row * step_y + sub_y) * cell["src_w"] +
                              column * step_x)
                    for sub_x in range(step_x):
                        texel = pixels[source + sub_x]
                        if (preserve_sparkle_coverage and
                                texel[3] > strongest[3]):
                            strongest = texel
                        red += texel[0]
                        green += texel[1]
                        blue += texel[2]
                        alpha += texel[3]
                if preserve_sparkle_coverage:
                    # Texture 7 is a thin white I4 sparkle. A 4x4 box average
                    # diluted its second frame from 19 covered 8x8 cells to 7
                    # after A3I5 alpha quantisation, which is the fragmented
                    # effect reported on Yoster. Max-coverage reduction keeps
                    # the source stroke connected without spending another
                    # atlas texel or changing any other particle texture.
                    grid.append(strongest)
                else:
                    taps = step_x * step_y
                    grid.append((red // taps, green // taps, blue // taps,
                                 alpha // taps))
        box_averaged.append(grid)

    # ONE PALETTE PER SHEET, NOT ONE PER ATLAS, AND IT COSTS NOTHING.
    # glColorTableEXT attaches a palette to the texture name BOUND AT THE TIME,
    # so ndsRendererHardwarePrepareParticleAtlas has always called it once per
    # sheet inside its upload loop -- four texture names, four 64-byte palette
    # blocks, 256 bytes of VRAM F/G already spent. Until 2026-08-14 all four
    # calls handed over the SAME 32 entries, so the atlas paid for 128 palette
    # slots and used 32 of them.
    #
    # WHY IT HAD TO CHANGE HERE: the packer above now seats five more textures
    # in the same four sheets, and a shared palette makes that a REGRESSION for
    # everything already on it. Measured on this pack, admitting 4/11/14/31/35
    # against one shared table raised the decode error of 29 of the 31
    # previously admitted textures -- texture 2 worst at +0.102 mean -- because
    # build_palette is texel-weighted and 5,120 new texels pull the centres.
    # Per-sheet tables reverse that completely: 31 of 36 textures decode
    # STRICTLY BETTER than the old 31-texture shared build and none decodes
    # worse, because each table now serves at most eighteen cells instead of
    # thirty-six and the two 64x64 cells on sheet 0 get eight entries to
    # themselves.
    #
    # The per-sheet stride is fixed at QUAD_ATLAS_PALETTE_ENTRIES so the runtime
    # indexes sheet * stride with no table; a sheet whose k-means settles on
    # fewer entries is padded, and the padding is never indexed because
    # encode_frame only ever emits indices into the real list.
    sheet_cells: list[list[int]] = [[] for _ in range(sheets_used)]
    for index in range(len(cells)):
        sheet_cells[placement[index][0]].append(index)

    palettes: list[list[tuple[int, int, int]]] = []
    for members in sheet_cells:
        # Weight by texel so a texture that covers more of the SHEET has more
        # say, and ignore fully transparent texels -- their colour is arbitrary
        # and would otherwise pull an entry towards black.
        colours = Counter()
        for index in members:
            for red, green, blue, alpha in box_averaged[index]:
                if alpha > 0:
                    colours[(quantise_channel_5bit(red),
                             quantise_channel_5bit(green),
                             quantise_channel_5bit(blue))] += 1
        palette = build_palette(colours, QUAD_ATLAS_PALETTE_ENTRIES)
        if not palette:
            palette = [(255, 255, 255)]
        palettes.append(palette)

    # Sheets are concatenated in order, so sheet N starts at
    # N * QUAD_SHEET_BUDGET_BYTES and the runtime reads one sheet per upload
    # without any table.
    atlas = bytearray(QUAD_SHEET_BUDGET_BYTES * sheets_used)
    frame_rows = []
    for index, cell in enumerate(cells):
        sheet, origin_x, origin_y = placement[index]
        encoded = encode_frame(box_averaged[index], DS_A3I5, palettes[sheet],
                               cell["w"])
        sheet_base = sheet * QUAD_SHEET_BUDGET_BYTES
        for row in range(cell["h"]):
            base = sheet_base + (origin_y + row) * QUAD_ATLAS_WIDTH + origin_x
            atlas[base:base + cell["w"]] = \
                encoded[row * cell["w"]:(row + 1) * cell["w"]]
        frame_rows.append({
            "texture": cell["texture"], "frame": cell["frame"],
            "sheet": sheet,
            "x": origin_x, "y": origin_y, "w": cell["w"], "h": cell["h"],
        })
    frame_rows.sort(key=lambda row: (row["texture"], row["frame"]))
    palette_payload = bytearray()
    for palette in palettes:
        if len(palette) > QUAD_ATLAS_PALETTE_ENTRIES:
            raise SystemExit(
                f"quad atlas sheet palette has {len(palette)} entries, "
                f"above the A3I5 ceiling of {QUAD_ATLAS_PALETTE_ENTRIES}")
        for colour in palette:
            palette_payload += struct.pack("<H", to_bgr555(colour))
        palette_payload += bytes(
            2 * (QUAD_ATLAS_PALETTE_ENTRIES - len(palette)))
    return atlas, palettes, palette_payload, frame_rows


def presented_animation_frames(frames: list[int], have: set[int],
                               holds: dict[int, list[int]],
                               random: set[int]) -> list[int]:
    """The missing frames a 30 Hz present can show. The battle presents
    every second source tick, so a frame every script holds for one tick
    is on screen only for particles of one tick parity, and leaving out
    every second such frame shows the one before it for that tick instead:
    the arc in the same time, a tick late at most. A frame set and
    overwritten in the same tick (held 0) never draws at all. Frames 0xBC
    picks at random stay."""
    kept = []
    available = set(have)
    dropped_last = False
    for frame in frames:
        ticks = holds.get(frame)
        if not ticks:
            continue
        if ((frame not in random) and (max(ticks) == 1) and
                ((frame - 1) in available) and not dropped_last):
            dropped_last = True
            continue
        kept.append(frame)
        available.add(frame)
        dropped_last = False
    return kept


def first_fit_cell(rows: list[int], cell_w: int, cell_h: int):
    """(x, y) of the first free cell_w x cell_h run in one sheet's row
    bitmaps (shelf_pack's search for one cell), or None."""
    full = (1 << QUAD_ATLAS_WIDTH) - 1
    for origin_y in range(QUAD_ATLAS_HEIGHT - cell_h + 1):
        band = 0
        for row in range(origin_y, origin_y + cell_h):
            band |= rows[row]
            if band == full:
                break
        if band == full:
            continue
        free = ~band & full
        span = 1
        while span < cell_w:
            step = min(span, cell_w - span)
            free &= free >> step
            span += step
        if free:
            return (free & -free).bit_length() - 1, origin_y
    return None


def build_animation_sheets(quads: dict, shown_frames: dict[int, list[int]],
                           frame_holds: dict,
                           frames_by_texture: dict[int, list[list]]) -> dict:
    """P8 loop V: the frames the base sheets lack, in sheets of their own.

    An animated texture is one whose scripts show more frames than its base
    cells hold (QUAD_MIN_PACKED_FRAMES' textures already hold all of theirs).
    Each missing frame a 30 Hz present can show (presented_animation_frames)
    is one cell at QUAD_ANIMATED_SCALE of the source. The base sheets, their
    palettes and their rows are untouched: the runtime uploads the base at
    battle prepare as before and these once the countdown's atlases are
    released, one a frame until texture VRAM refuses one, and until a sheet
    is resident its rows are skipped (the nearest earlier frame draws).

    The textures join in QUAD_ANIMATION_PRIORITY order, each whole or not at
    all: one joins when the set so far plus its cells still packs (shelf_pack,
    largest cells first) into the sheets the nine base ones leave plus the
    countdown's seven; one that does not keeps its base frames, and the
    textures after it may still fit. The set is then placed by palette
    (palette_grouped_pack, as the base is) and its sheets ordered by the
    best-ranked texture each holds: the first ones upload with the base set at
    battle prepare, the rest after the countdown.
    """
    missing: dict[int, list[int]] = {}
    cells_by_key: dict[int, list[dict]] = {}
    for row in quads["admitted"]:
        key = row["texture"]
        shown = shown_frames.get(key, [])
        if len(shown) <= 1 or QUAD_MIN_PACKED_FRAMES.get(key, 1) >= len(shown):
            continue
        have = set(row["frame_list"])
        holds, random = frame_holds.get(key, ({}, set()))
        frames = presented_animation_frames(
            [frame for frame in shown if frame not in have], have, holds,
            random)
        if not frames:
            continue
        missing[key] = frames
        num, den = QUAD_ANIMATED_SCALE_BY_TEXTURE.get(key, QUAD_ANIMATED_SCALE)
        src_w = row.get("source_width", row["width"])
        src_h = row.get("source_height", row["height"])
        cells_by_key[key] = [{"w": max(1, src_w * num // den),
                              "h": max(1, src_h * num // den),
                              "src_w": src_w, "src_h": src_h,
                              "texture": key, "frame": frame,
                              "source": frame} for frame in frames]
    if not cells_by_key:
        return {"sheets": 0, "atlas": b"", "palettes": [], "palette_block": b"",
                "frames": [], "missing": {}, "texels": 0}
    priority = {key: index for index, key in enumerate(QUAD_ANIMATION_PRIORITY)}
    order = sorted(cells_by_key,
                   key=lambda key: (priority.get(key, len(priority)), key))
    sheets_max = (QUAD_ATLAS_SHEETS_MAX - quads["sheets"] +
                  QUAD_ANIMATION_SHEETS_MAX)
    chosen: list[int] = []
    for key in order:
        trial = [cell for k in chosen + [key] for cell in cells_by_key[k]]
        if shelf_pack(trial, QUAD_ATLAS_WIDTH, QUAD_ATLAS_HEIGHT,
                      sheets_max) is None:
            del missing[key]
            continue
        chosen.append(key)
    cells = [cell for key in chosen for cell in cells_by_key[key]]
    if not cells:
        return {"sheets": 0, "atlas": b"", "palettes": [], "palette_block": b"",
                "frames": [], "missing": {}, "texels": 0}
    placement = palette_grouped_pack(cells, frames_by_texture, sheets_max)
    if placement is None:
        placement = shelf_pack(cells, QUAD_ATLAS_WIDTH, QUAD_ATLAS_HEIGHT,
                               sheets_max)
    rank: dict[int, int] = {}
    for index, (sheet, _, _) in placement.items():
        key = cells[index]["texture"]
        rank[sheet] = min(rank.get(sheet, len(priority) + 1),
                          priority.get(key, len(priority)))
    renumber = {sheet: new for new, sheet in
                enumerate(sorted(rank, key=lambda sheet: (rank[sheet], sheet)))}
    placement = {index: (renumber[sheet], x, y)
                 for index, (sheet, x, y) in placement.items()}
    sheets_used = len(renumber)
    atlas, palettes, palette_block, rows = encode_quad_sheets(
        cells, placement, sheets_used, frames_by_texture)
    base = quads["sheets"]
    for row in rows:
        row["sheet"] += base
    return {"sheets": sheets_used, "atlas": bytes(atlas), "palettes": palettes,
            "palette_block": bytes(palette_block), "frames": rows,
            "missing": missing,
            "texels": sum(cell["w"] * cell["h"] for cell in cells)}


def three_point(pixels: list[tuple[int, int, int, int]], width: int,
                height: int, s: float, t: float) -> tuple[float, ...]:
    """The RDP's filter (G_TF_BILERP) at texel coordinates (s, t), clamped at
    the image's edges: from the three nearest of the four texels around."""
    column, line = math.floor(s), math.floor(t)
    ds, dt = s - column, t - line

    def at(x: int, y: int):
        return pixels[min(max(y, 0), height - 1) * width +
                      min(max(x, 0), width - 1)]

    if ds + dt < 1.0:
        near, along, down = at(column, line), at(column + 1, line), at(column, line + 1)
    else:
        near = at(column + 1, line + 1)
        along, down = at(column, line + 1), at(column + 1, line)
        ds, dt = 1.0 - ds, 1.0 - dt
    return tuple(near[n] + ds * (along[n] - near[n]) + dt * (down[n] - near[n])
                 for n in range(4))


def soft_cell(pixels: list[tuple[int, int, int, int]], width: int,
              height: int, mirrored: bool) -> list[tuple[int, int, int, int]]:
    """A frame of the source at twice its size (QUAD_SOFT_SHEETS)."""
    off = -0.5 if mirrored else 0.0
    return [tuple(int(value + 0.5) for value in three_point(
                pixels, width, height, (x + 0.5) / 2 + off, (y + 0.5) / 2 + off))
            for y in range(2 * height) for x in range(2 * width)]


def add_soft_sheets(quads: dict,
                    frames_by_texture: dict[int, list[list]]) -> dict:
    """QUAD_SOFT_SHEETS behind the atlas's sheets. A soft cell's row stands
    before the other cell's of its frame: ndsParticleQuadFrameFor takes the
    first whose sheet is resident."""
    sizes = {row["texture"]: (row.get("source_width", row["width"]),
                              row.get("source_height", row["height"]))
             for row in quads["admitted"]}
    has = {(row["texture"], row["frame"]) for row in quads["frames"]}
    atlas = bytearray(quads["payload"][:quads["atlas_bytes"]])
    tables = bytearray(quads["payload"][quads["atlas_bytes"]:])
    entries = list(quads["palette_sheet_entries"])
    soft_rows = []
    for sheet, line in enumerate(QUAD_SOFT_SHEETS, quads["sheets"]):
        cells = []
        for users in line:
            key, frame = users[0]
            image = frames_by_texture[key][frame]
            if any(frames_by_texture[k][f] != image for k, f in users):
                raise SystemExit(f"soft particle cell {users}: not one image")
            if not all((k, 0) in has for k, _ in users):
                raise SystemExit(f"soft particle cell {users}: no cell to "
                                 "draw where its sheet has no room")
            width, height = sizes[key]
            cells.append({"w": 2 * width, "h": 2 * height, "users": users,
                          "pixels": soft_cell(image, width, height,
                                              users[0] in QUAD_SOFT_MIRRORED)})
        placement = shelf_pack(cells, QUAD_ATLAS_WIDTH, QUAD_ATLAS_HEIGHT)
        if placement is None:
            raise SystemExit(f"soft particle sheet {sheet} does not fit")
        colours = Counter()
        for cell in cells:
            for texel in cell["pixels"]:
                if texel[3] > 0:
                    colours[tuple(quantise_channel_5bit(value)
                                  for value in texel[:3])] += 1
        palette = build_palette(colours, QUAD_SOFT_PALETTE_ENTRIES)
        texels = bytearray(quads["sheet_bytes"])
        for index, cell in enumerate(cells):
            _, left, top = placement[index]
            encoded = encode_frame(cell["pixels"], DS_A5I3, palette, cell["w"])
            for row in range(cell["h"]):
                start = (top + row) * QUAD_ATLAS_WIDTH + left
                texels[start:start + cell["w"]] = \
                    encoded[row * cell["w"]:(row + 1) * cell["w"]]
            soft_rows += [{"texture": key, "frame": frame, "sheet": sheet,
                           "x": left, "y": top, "w": cell["w"], "h": cell["h"]}
                          for key, frame in cell["users"]]
        atlas += texels
        tables += b"".join(struct.pack("<H", to_bgr555(colour))
                           for colour in palette).ljust(
                               quads["palette_stride_bytes"], b"\0")
        entries.append(len(palette))
    merged = dict(quads)
    merged["frames"] = sorted(soft_rows + quads["frames"],
                              key=lambda row: (row["texture"], row["frame"]))
    merged["soft_sheets"] = len(QUAD_SOFT_SHEETS)
    merged["sheets"] = quads["sheets"] + merged["soft_sheets"]
    merged["payload"] = bytes(atlas + tables)
    merged["atlas_bytes"] = merged["palette_offset"] = len(atlas)
    merged["palette_bytes"] = len(tables)
    merged["palette_sheet_entries"] = entries
    merged["budget_bytes"] = quads["sheet_bytes"] * merged["sheets"]
    return merged


def source_size_places(quads: dict, sheet: int, images: list[list],
                       width: int, height: int):
    """(the sheet's palette, a free place for each image) where the palette
    has the images' colours, or None (add_source_size_cells)."""
    palette = [tuple(expand_5bit(value >> shift & 31) for shift in (0, 5, 10))
               for value in struct.unpack_from(
                   f"<{quads['palette_sheet_entries'][sheet]}H",
                   quads["payload"], quads["palette_offset"] +
                   sheet * quads["palette_stride_bytes"])]
    colours = {texel[:3] for image in images for texel in image if texel[3]}
    if any(min(max(abs(a - b) for a, b in zip(entry, colour))
               for entry in palette) > QUAD_SOURCE_SIZE_ERROR
           for colour in colours):
        return None
    used = [0] * QUAD_ATLAS_HEIGHT
    for cell in quads["frames"]:
        if cell["sheet"] == sheet:
            for y in range(cell["y"], cell["y"] + cell["h"]):
                used[y] |= ((1 << cell["w"]) - 1) << cell["x"]
    places = []
    for _ in images:
        place = first_fit_cell(used, width, height)
        if place is None:
            return None
        for y in range(place[1], place[1] + height):
            used[y] |= ((1 << width) - 1) << place[0]
        places.append(place)
    return palette, places


def add_source_size_cells(quads: dict,
                          frames_by_texture: dict[int, list[list]]) -> dict:
    """QUAD_SOURCE_SIZE_TEXTURES: cells in room the base sheets have left, and
    their rows in the table in place of the smaller cells'."""
    sizes = {row["texture"]: (row["source_width"], row["source_height"])
             for row in quads["admitted"] if "source_width" in row}
    merged = dict(quads)
    merged["source_size_cells"] = []
    for texture in QUAD_SOURCE_SIZE_TEXTURES:
        width, height = sizes[texture]
        mine = [row for row in merged["frames"] if row["texture"] == texture]
        images = [frames_by_texture[texture][row["frame"]] for row in mine]
        for sheet in range(quads["base_sheets"]):
            found = source_size_places(merged, sheet, images, width, height)
            if found is not None:
                break
        else:
            raise SystemExit(f"no base sheet has room and the colours for "
                             f"texture {texture} at its source's size")
        palette, places = found
        payload = bytearray(merged["payload"])
        rows = {}
        for row, image, (left, top) in zip(mine, images, places):
            encoded = encode_frame(image, DS_A3I5, palette, width)
            for line in range(height):
                start = (sheet * quads["sheet_bytes"] +
                         (top + line) * QUAD_ATLAS_WIDTH + left)
                payload[start:start + width] = \
                    encoded[line * width:(line + 1) * width]
            rows[row["frame"]] = {"texture": texture, "frame": row["frame"],
                                  "sheet": sheet, "x": left, "y": top,
                                  "w": width, "h": height}
        merged["payload"] = bytes(payload)
        merged["frames"] = [rows[row["frame"]] if row["texture"] == texture
                            else row for row in merged["frames"]]
        merged["source_size_cells"] += rows.values()
    return merged


def merge_animation_sheets(quads: dict, animation: dict) -> dict:
    """The base sheets, then the animation sheets, as one atlas: texels of
    every sheet in order, then every sheet's palette in the same order."""
    base_atlas = quads["payload"][:quads["atlas_bytes"]]
    base_palettes = quads["payload"][quads["atlas_bytes"]:]
    merged = dict(quads)
    # base_sheets is what uploads at battle prepare: the frame-0 sheets and
    # the animation sheets that fit the nine's room; the rest wait for the
    # countdown's 57,344 bytes.
    merged["frame0_sheets"] = quads["sheets"]
    merged["base_sheets"] = min(QUAD_ATLAS_SHEETS_MAX,
                                quads["sheets"] + animation["sheets"])
    merged["animation_sheets"] = (quads["sheets"] + animation["sheets"] -
                                  merged["base_sheets"])
    merged["animation_frames"] = {str(key): frames for key, frames
                                  in sorted(animation["missing"].items())}
    merged["animation_texels"] = animation["texels"]
    merged["sheets"] = quads["sheets"] + animation["sheets"]
    merged["frames"] = sorted(quads["frames"] + animation["frames"],
                              key=lambda row: (row["texture"], row["frame"]))
    atlas = base_atlas + animation["atlas"]
    palettes = base_palettes + animation["palette_block"]
    merged["payload"] = atlas + palettes
    merged["atlas_bytes"] = len(atlas)
    merged["palette_offset"] = len(atlas)
    merged["palette_bytes"] = len(palettes)
    merged["palette_sheet_entries"] = (quads["palette_sheet_entries"] +
                                       [len(p) for p in animation["palettes"]])
    merged["budget_bytes"] = QUAD_SHEET_BUDGET_BYTES * merged["sheets"]
    return merged


def build_pupupu_bank(repo_root: Path,
                      frames_by_texture: dict[int, list[list]]) -> dict:
    """Dream Land's own particle bank, packed whole.

    Whole rather than reachability-closed on purpose: the bank is 416 bytes of
    bytecode over five scripts, so closing it over its spawn graph would cost
    more analysis than it can possibly save, and a script the closure got wrong
    would fail closed and be invisible. `derive_reachable_scripts` exists for
    the common bank because that one is 10,912 bytes over 119 scripts.

    The two the wind row needs are 0 (`grPupupuWhispyLeavesMakeEffect`) and 1
    (`grPupupuWhispyDustMakeEffect`), both drawing TEXTURE 2 -- 16x16, four
    frames. Their cells are handed to the shared quad sheet under
    PUPUPU_QUAD_TEXTURE_STRIDE so one frame table still answers both banks.
    """
    script_payload = load_o2r_blob(repo_root, *PUPUPU_SCRIPT_BANK)
    texture_payload = load_o2r_blob(repo_root, *PUPUPU_TEXTURE_BANK)
    scripts = parse_script_bank(script_payload)
    textures = parse_texture_bank(texture_payload)

    wanted = sorted({script["texture_id"] for script in scripts})
    out_of_range = [tid for tid in wanted if tid >= len(textures)]
    if out_of_range:
        raise SystemExit(f"pupupu scripts name absent textures {out_of_range}")

    live_textures = ({script["texture_id"] for script in scripts
                      if script["id"] in PUPUPU_MEASURED_LIVE_SCRIPTS} |
                     set(PUPUPU_MEASURED_LIVE_TEXTURES))
    quad_candidates = []
    for texture in textures:
        if texture["id"] not in wanted or texture["frames"] <= 0:
            continue
        frames = [decode_texture_frame(texture_payload, texture, frame)
                  for frame in range(texture["frames"])]
        key = PUPUPU_QUAD_TEXTURE_STRIDE + texture["id"]
        frames_by_texture[key] = frames
        cell_w, cell_h = quad_cell_dims(texture["width"], texture["height"])
        # Same decimation the common bank gets, and `bytes` has to agree with it
        # or the admission sort ranks this candidate by a cost it does not pay.
        # It read the full frame count until 2026-08-02, which over-priced the
        # four-frame Pupupu sheet and sorted it last among the live set.
        frame_list = quad_frame_list(texture["frames"])
        quad_candidates.append({
            "texture": key,
            "width": cell_w,
            "height": cell_h,
            "source_width": texture["width"],
            "source_height": texture["height"],
            "frames": texture["frames"],
            "frame_list": frame_list,
            "packed_frames": len(frame_list),
            "bytes": cell_w * cell_h * len(frame_list),
            "live": texture["id"] in live_textures,
        })

    return {
        "script_payload": script_payload,
        "offsets": [script["offset"] for script in scripts],
        "scripts": scripts,
        "textures": textures,
        "texture_rows": [(texture["width"], texture["height"],
                          texture["frames"]) for texture in textures],
        "quad_candidates": quad_candidates,
        "wanted": wanted,
    }


def build_ness_bank(repo_root: Path,
                    frames_by_texture: dict[int, list[list]]) -> dict:
    """Ness's PK Fire particle bank, packed whole.

    The source bank has four scripts and two textures. Script 0 creates 1, 2
    and 3, so the whole four-script closure is live whenever the PK Fire item
    lands.  Both textures are therefore mandatory atlas candidates.  Runtime
    frame decimation is still owned by build_quad_sheet; source script/frame
    state remains untouched and nearest-earlier selection applies exactly as it
    does to the common bank.
    """
    script_payload = load_o2r_blob(repo_root, *NESS_SCRIPT_BANK)
    texture_payload = load_o2r_blob(repo_root, *NESS_TEXTURE_BANK)
    scripts = parse_script_bank(script_payload)
    textures = parse_texture_bank(texture_payload)

    if (len(scripts) != 4 or len(textures) != 2 or
            spawned_scripts(scripts[0], len(scripts)) != {1, 2, 3}):
        raise SystemExit("Ness PK Fire particle closure changed")

    wanted = sorted({script["texture_id"] for script in scripts})
    if wanted != [0, 1]:
        raise SystemExit(f"Ness PK Fire particle textures changed: {wanted}")

    quad_candidates = []
    for texture in textures:
        if texture["frames"] <= 0:
            raise SystemExit(
                f"Ness particle texture {texture['id']} has no source frames")
        frames = [decode_texture_frame(texture_payload, texture, frame)
                  for frame in range(texture["frames"])]
        key = NESS_QUAD_TEXTURE_STRIDE + texture["id"]
        frames_by_texture[key] = frames
        cell_w, cell_h = quad_cell_dims(texture["width"], texture["height"])
        frame_list = quad_frame_list(texture["frames"])
        quad_candidates.append({
            "texture": key,
            "width": cell_w,
            "height": cell_h,
            "source_width": texture["width"],
            "source_height": texture["height"],
            "frames": texture["frames"],
            "frame_list": frame_list,
            "packed_frames": len(frame_list),
            "bytes": cell_w * cell_h * len(frame_list),
            "live": texture["id"] in NESS_MEASURED_LIVE_TEXTURES,
        })

    return {
        "script_payload": script_payload,
        "offsets": [script["offset"] for script in scripts],
        "scripts": scripts,
        "textures": textures,
        "texture_rows": [(texture["width"], texture["height"],
                          texture["frames"]) for texture in textures],
        "quad_candidates": quad_candidates,
        "wanted": wanted,
    }


def build_yoster_bank(repo_root: Path,
                      frames_by_texture: dict[int, list[list]]) -> dict:
    """Yoster Island's own particle bank, packed whole.

    Same whole-bank reasoning as build_pupupu_bank, only smaller: 128 bytes of
    bytecode over one script, one 32x32 single-frame texture. The one the
    gameplay needs is script 0 (`grYosterCloudVaporMakeEffect`,
    decomp gr/grcommon/gryoster.c), drawing TEXTURE 0. Its cells are handed to
    the shared quad sheet under YOSTER_QUAD_TEXTURE_STRIDE so one frame table
    still answers every bank.
    """
    script_payload = load_o2r_blob(repo_root, *YOSTER_SCRIPT_BANK)
    texture_payload = load_o2r_blob(repo_root, *YOSTER_TEXTURE_BANK)
    scripts = parse_script_bank(script_payload)
    textures = parse_texture_bank(texture_payload)

    wanted = sorted({script["texture_id"] for script in scripts})
    out_of_range = [tid for tid in wanted if tid >= len(textures)]
    if out_of_range:
        raise SystemExit(f"yoster scripts name absent textures {out_of_range}")

    live_textures = ({script["texture_id"] for script in scripts
                      if script["id"] in YOSTER_MEASURED_LIVE_SCRIPTS} |
                     set(YOSTER_MEASURED_LIVE_TEXTURES))
    quad_candidates = []
    for texture in textures:
        if texture["id"] not in wanted or texture["frames"] <= 0:
            continue
        frames = [decode_texture_frame(texture_payload, texture, frame)
                  for frame in range(texture["frames"])]
        key = YOSTER_QUAD_TEXTURE_STRIDE + texture["id"]
        frames_by_texture[key] = frames
        cell_w, cell_h = quad_cell_dims(texture["width"], texture["height"])
        frame_list = quad_frame_list(texture["frames"])
        quad_candidates.append({
            "texture": key,
            "width": cell_w,
            "height": cell_h,
            "source_width": texture["width"],
            "source_height": texture["height"],
            "frames": texture["frames"],
            "frame_list": frame_list,
            "packed_frames": len(frame_list),
            "bytes": cell_w * cell_h * len(frame_list),
            "live": texture["id"] in live_textures,
        })

    return {
        "script_payload": script_payload,
        "offsets": [script["offset"] for script in scripts],
        "scripts": scripts,
        "textures": textures,
        "texture_rows": [(texture["width"], texture["height"],
                          texture["frames"]) for texture in textures],
        "quad_candidates": quad_candidates,
        "wanted": wanted,
    }


def build_fighter_bank(repo_root: Path,
                       frames_by_texture: dict[int, list[list]], label: str,
                       script_bank: tuple, texture_bank: tuple, stride: int,
                       closure: dict[int, set[int]]) -> dict:
    """A fighter-owned particle bank, packed whole like Ness's.

    `closure` maps each script a source maker starts to the scripts its
    bytecode makes; together they must name every script in the bank, so the
    whole bank is live and every texture is a mandatory atlas candidate.
    """
    script_payload = load_o2r_blob(repo_root, *script_bank)
    texture_payload = load_o2r_blob(repo_root, *texture_bank)
    scripts = parse_script_bank(script_payload)
    textures = parse_texture_bank(texture_payload)

    reached = set(closure)
    for entry, children in closure.items():
        if (entry >= len(scripts) or
                spawned_scripts(scripts[entry], len(scripts)) != children):
            raise SystemExit(f"{label} particle closure changed at script {entry}")
        reached |= children
    if reached != set(range(len(scripts))):
        raise SystemExit(f"{label} particle bank has unreached scripts: "
                         f"{sorted(set(range(len(scripts))) - reached)}")

    wanted = sorted({script["texture_id"] for script in scripts})
    if wanted != list(range(len(textures))):
        raise SystemExit(f"{label} particle textures changed: {wanted}")

    quad_candidates = []
    for texture in textures:
        if texture["frames"] <= 0:
            raise SystemExit(
                f"{label} particle texture {texture['id']} has no source frames")
        frames = [decode_texture_frame(texture_payload, texture, frame)
                  for frame in range(texture["frames"])]
        key = stride + texture["id"]
        frames_by_texture[key] = frames
        cell_w, cell_h = quad_cell_dims(texture["width"], texture["height"])
        frame_list = quad_frame_list(texture["frames"])
        quad_candidates.append({
            "texture": key,
            "width": cell_w,
            "height": cell_h,
            "source_width": texture["width"],
            "source_height": texture["height"],
            "frames": texture["frames"],
            "frame_list": frame_list,
            "packed_frames": len(frame_list),
            "bytes": cell_w * cell_h * len(frame_list),
            "live": True,
        })

    return {
        "script_payload": script_payload,
        "offsets": [script["offset"] for script in scripts],
        "scripts": scripts,
        "textures": textures,
        "texture_rows": [(texture["width"], texture["height"],
                          texture["frames"]) for texture in textures],
        "quad_candidates": quad_candidates,
        "wanted": wanted,
    }


def build_item_bank(repo_root: Path,
                    frames_by_texture: dict[int, list[list]]) -> dict:
    """The item particle bank, packed whole like Pupupu's and Yoster's.

    320 bytes of bytecode over 3 scripts: 0 draws TEXTURE 0 (32x32 IA16,
    1 frame, the flame), 1 and 2 draw TEXTURE 1 (32x32 RGBA16, 4 frames,
    the smoke). Only 0 and 2 have makers (see ITMANAGER comment above);
    script 1 is packed-whole dead weight no maker instantiates.

    Quad cells are FIXED by ITEM_QUAD_CELLS, not ladder-tuned: they are the
    measured fit for the 896-byte Yoster-on residual, and extra_candidates
    bypass the rung search verbatim (see build_quad_sheet). live marks both
    textures so the tuner refuses a pack that drops either.
    """
    script_payload = load_o2r_blob(repo_root, *ITMANAGER_SCRIPT_BANK)
    texture_payload = load_o2r_blob(repo_root, *ITMANAGER_TEXTURE_BANK)
    scripts = parse_script_bank(script_payload)
    textures = parse_texture_bank(texture_payload)

    wanted = sorted({script["texture_id"] for script in scripts})
    out_of_range = [tid for tid in wanted if tid >= len(textures)]
    if out_of_range:
        raise SystemExit(f"item scripts name absent textures {out_of_range}")
    if sorted(script["id"] for script in scripts) != [0, 1, 2]:
        raise SystemExit("item bank is no longer 3 scripts")

    live_textures = ({script["texture_id"] for script in scripts
                      if script["id"] in ITEM_MEASURED_LIVE_SCRIPTS} |
                     set(ITEM_MEASURED_LIVE_TEXTURES))
    quad_candidates = []
    for texture in textures:
        if texture["id"] not in wanted or texture["frames"] <= 0:
            continue
        if texture["id"] not in ITEM_QUAD_CELLS:
            raise SystemExit(
                f"item texture {texture['id']} has no measured cell")
        cell_w, cell_h, frame_list = ITEM_QUAD_CELLS[texture["id"]]
        if sorted(frame_list) != list(range(texture["frames"])):
            raise SystemExit(
                f"item texture {texture['id']} drops source frame "
                f"{texture['frames']}")
        frames = [decode_texture_frame(texture_payload, texture, frame)
                  for frame in range(texture["frames"])]
        key = ITEM_QUAD_TEXTURE_STRIDE + texture["id"]
        frames_by_texture[key] = frames
        quad_candidates.append({
            "texture": key,
            "width": cell_w,
            "height": cell_h,
            "source_width": texture["width"],
            "source_height": texture["height"],
            "frames": texture["frames"],
            "frame_list": list(frame_list),
            "packed_frames": len(frame_list),
            "bytes": cell_w * cell_h * len(frame_list),
            "live": texture["id"] in live_textures,
        })

    return {
        "script_payload": script_payload,
        "offsets": [script["offset"] for script in scripts],
        "scripts": scripts,
        "textures": textures,
        "texture_rows": [(texture["width"], texture["height"],
                          texture["frames"]) for texture in textures],
        "quad_candidates": quad_candidates,
        "wanted": wanted,
    }


def build_whispy_native_asset(repo_root: Path) -> dict:
    """Final DS texture representations for Dream Land's three live effects.

    The shared quad sheet is deliberately a lowest-common-denominator A3I5
    atlas.  It currently admits one cell per source texture, which freezes the
    four-frame RGBA16 leaf animation on frame zero, and its one shared palette
    adds colour error to all three Dream Land textures.

    The lab AOT route instead gives each source texture the DS format selected
    by the generator's decode-back error model: IA16 -> A5I3, I8 -> A3I5, and
    RGBA16 -> PAL16.  The leaf's four frames are one 16x64 PAL16 strip (P8
    loop V: it held frame zero until 2026-10-23); the draw offsets T by the
    frame (NDS_WHISPY_NATIVE_TEXTURE_2_FRAME_HEIGHT). There is no upload or
    texel conversion in the hot path.

    Everything stays in one NitroFS payload.  No texel or palette byte is linked
    into ARM9 RAM, where this project's measured boot headroom is only bytes.
    """
    texture_payload = load_o2r_blob(repo_root, *PUPUPU_TEXTURE_BANK)
    textures = parse_texture_bank(texture_payload)
    expected_formats = (DS_A5I3, DS_A3I5, DS_PAL16)
    required_palette_entries = {
        DS_A5I3: 8,
        DS_A3I5: 32,
        DS_PAL16: 16,
    }
    payload = bytearray()
    rows = []

    if len(textures) != len(expected_formats):
        raise SystemExit(
            f"Whispy native pack expected {len(expected_formats)} textures, "
            f"source carries {len(textures)}")

    for texture, expected_format in zip(textures, expected_formats):
        source_frames = [decode_texture_frame(texture_payload, texture, frame)
                         for frame in range(texture["frames"])]
        if texture["id"] == 2:
            if (texture["frames"], texture["width"], texture["height"]) != \
                    (4, 16, 16):
                raise SystemExit(
                    "Whispy RGBA16 animation is no longer four 16x16 frames")
            frames = source_frames
        else:
            if texture["frames"] != 1:
                raise SystemExit(
                    f"Whispy texture {texture['id']} unexpectedly animates")
            frames = source_frames
        runtime_texture = dict(texture)
        runtime_texture["frames"] = len(frames)
        _bits, ds_format, palette, model_mean, model_max, _image_bytes = \
            choose_ds_format(runtime_texture, frames)
        if ds_format != expected_format:
            raise SystemExit(
                f"Whispy texture {texture['id']} best DS format changed from "
                f"{DS_FORMAT_NAMES[expected_format]} to "
                f"{DS_FORMAT_NAMES[ds_format]}")

        upload_width = texture["width"]
        upload_height = texture["height"] * len(frames)
        frame_width = texture["width"]
        frame_height = texture["height"]
        # Frames stacked down the strip: frame N is rows N*height.. of it.
        upload_pixels = [pixel for frame in frames for pixel in frame]

        texels = encode_frame(upload_pixels, ds_format, palette, upload_width)
        packed_palette = ([0] if ds_format in DS_PALETTE_FORMATS else []) + \
            [to_bgr555(colour) for colour in palette]
        palette_entries = required_palette_entries[ds_format]
        if len(packed_palette) > palette_entries:
            raise SystemExit(
                f"Whispy texture {texture['id']} palette needs "
                f"{len(packed_palette)} entries, format owns {palette_entries}")
        packed_palette += [0] * (palette_entries - len(packed_palette))

        decoded_upload = decode_ds_frame(
            texels, ds_format, packed_palette, upload_width * upload_height)
        frame_texels = frame_width * frame_height
        decoded_frames = [decoded_upload[index * frame_texels:
                                         (index + 1) * frame_texels]
                          for index in range(len(frames))]
        mean_error, max_error = measure_error(frames, decoded_frames)
        if (abs(mean_error - model_mean) > 1e-6 or
                abs(max_error - model_max) > 1e-6):
            raise SystemExit(
                f"Whispy texture {texture['id']} atlas decode-back error "
                f"{mean_error:.4f}/{max_error:.4f} != modelled "
                f"{model_mean:.4f}/{model_max:.4f}")
        if texture["id"] == 2 and (mean_error != 0.0 or max_error != 0.0):
            raise SystemExit("Whispy PAL16 leaf frames are no longer lossless")

        while len(payload) % DS_TEXTURE_DATA_ALIGN:
            payload.append(0)
        texel_offset = len(payload)
        payload += texels
        while len(payload) & 1:
            payload.append(0)
        palette_offset = len(payload)
        payload += b"".join(struct.pack("<H", entry)
                            for entry in packed_palette)
        rows.append({
            "texture": texture["id"],
            "source_format":
                f"{SOURCE_FORMAT_NAMES[texture['fmt']]}{texture['bits']}",
            "ds_format": ds_format,
            "ds_format_name": DS_FORMAT_NAMES[ds_format],
            "upload_width": upload_width,
            "upload_height": upload_height,
            "frame_width": frame_width,
            "frame_height": frame_height,
            "frames": len(frames),
            "source_frames": texture["frames"],
            "texel_offset": texel_offset,
            "texel_bytes": len(texels),
            "palette_offset": palette_offset,
            "palette_entries": palette_entries,
            "mean_error": round(mean_error, 4),
            "max_error": round(max_error, 4),
        })

    return {
        "payload": bytes(payload),
        "textures": rows,
        "source_sha256": hashlib.sha256(texture_payload).hexdigest(),
        "payload_sha256": hashlib.sha256(payload).hexdigest(),
    }


def decode_source_asset_texels(payload: bytes, asset: dict
                               ) -> list[tuple[int, int, int, int]]:
    """One N64 texture out of a reloc file, as RGBA the sheet encoder accepts.

    ALL SHAPE GOES IN ALPHA; THE COLOUR IS A FLAT WHITE. That is not a shortcut,
    it is what A5I3 is for: five bits of alpha per texel against THREE bits of
    index into ONE eight-entry palette shared by the entire sheet. Both of these
    assets are greyscale on the N64 and are tinted at draw time, so encoding
    their intensity as colour makes them compete for palette entries against a
    sheet full of fire and sparks -- and lose.

    Measured, first attempt: the halo's grey ramp put 88 of its 128 texels on
    palette index 0, r24 g32 b16, near black, and the owner reported the respawn
    platform as *invisible*. The shield spread across three entries and read
    muddy. Encoding white and letting the quad's own colour do the tinting puts
    every texel on the brightest entry and spends the whole 5-bit alpha channel
    on the thing that actually varies.

    * IA8 -- one byte per texel, 4 bits intensity then 4 bits alpha. Both matter
      and both are coverage-like once the colour is gone, so they multiply: the
      bubble's soft rim lives in its intensity ramp and would be lost if only
      the alpha nibble survived.
    * I4  -- one nibble per texel, high nibble first, no alpha channel at all.
      Intensity IS the coverage for an additive glow.

    Nibbles expand by *17, which maps 0..15 onto 0..255 exactly and is the same
    expansion the pack path uses elsewhere.
    """
    width = asset["width"]
    height = asset["height"]
    count = width * height
    pixels: list[tuple[int, int, int, int]] = []

    if asset["format"] == "ia8":
        raw = payload[asset["offset"]:asset["offset"] + count]
        if len(raw) != count:
            raise SystemExit(
                f"{asset['name']}: wanted {count} IA8 bytes at "
                f"0x{asset['offset']:x}, file holds {len(raw)}")
        # WHICH NIBBLE IS COVERAGE IS THE ASSET'S COMBINER'S BUSINESS, not a
        # property of IA8. The default multiplies both, which is right when
        # intensity really is brightness-as-coverage. It is WRONG when the DL
        # spends intensity on something else -- see SHIELD, whose combiner reads
        # `(PRIM - ENV) * TEXEL0 + ENV`, making intensity a LERP FACTOR between
        # two colours and leaving the alpha nibble as the only coverage. Folding
        # them there did two kinds of damage at once: a flat, fully opaque disc
        # became a soft gradient blob, and the lerp that makes the bubble pastel
        # was discarded. The owner saw both ("looks worse", 2026-08-06).
        alpha_from_coverage_only = (asset.get("ia8_alpha") == "coverage")
        for byte in raw:
            intensity = (byte >> 4) * 17
            coverage = (byte & 0xF) * 17
            alpha = (coverage if alpha_from_coverage_only
                     else ((intensity * coverage) // 255))
            pixels.append((255, 255, 255, alpha))
    elif asset["format"] == "i4":
        raw = payload[asset["offset"]:asset["offset"] + (count // 2)]
        if len(raw) != (count // 2):
            raise SystemExit(
                f"{asset['name']}: wanted {count // 2} I4 bytes at "
                f"0x{asset['offset']:x}, file holds {len(raw)}")
        for byte in raw:
            for nibble in ((byte >> 4) & 0xF, byte & 0xF):
                pixels.append((255, 255, 255, nibble * 17))
    else:
        raise SystemExit(f"{asset['name']}: unhandled format "
                         f"{asset['format']!r}")
    return pixels


def apply_source_quad_wrap(asset: dict,
                           pixels: list) -> tuple[list, int, int]:
    """Bake the DL's texture wrap mode into the cell.

    A source quad's art is only half the picture when its DL mirrors a tile --
    see the SHIELD entry for the decode. The atlas has no per-cell wrap mode to
    hand the hardware, so whatever the tile does is resolved here, once, at
    build time. Returns the possibly-resized image with its new dimensions.
    """
    width = asset["width"]
    height = asset["height"]

    if asset.get("flip_t"):
        pixels = [pixels[(height - 1 - y) * width + x]
                  for y in range(height) for x in range(width)]

    if asset.get("mirror_s"):
        mirrored: list = []
        for y in range(height):
            row = pixels[y * width:(y + 1) * width]
            # row + reversed(row) puts the two copies of the last column
            # adjacent, which is exactly where G_TX_MIRROR folds: the bubble's
            # centre axis lands in the middle and its rim on both outer edges.
            mirrored.extend(row + row[::-1])
        pixels = mirrored
        width *= 2

    # THE FILTER THE DS DOES NOT HAVE. The N64 samples this disc bilinearly at
    # roughly two screen pixels per texel, which is what turns its hard 0/15
    # coverage boundary into the soft rim the owner sees on hardware. The DS 3D
    # engine has no bilinear texture filtering at all, so the identical cell
    # arrives nearest-neighbour and the same boundary reads as a blocky step --
    # the owner's *"somehow looks worse"* against an otherwise faithful disc.
    #
    # Baking a feather here is the cheap half of that trade: it costs nothing at
    # runtime and it is the only place the softness can come from. A 1-2-1 pass
    # per axis, run AFTER the mirror so the result stays symmetric, and with
    # outside-the-cell treated as fully transparent so the outer rim actually
    # falls off instead of smearing the edge column outward.
    for _ in range(int(asset.get("feather", 0))):
        pixels = feather_alpha_121(pixels, width, height)

    return pixels, width, height


def feather_alpha_121(pixels: list, width: int, height: int) -> list:
    """One separable 1-2-1 blur over the ALPHA channel only.

    Colour is untouched: these cells are white by construction and the tint is
    the quad's. Only coverage should soften.
    """
    def at(x: int, y: int) -> int:
        if (x < 0) or (y < 0) or (x >= width) or (y >= height):
            return 0
        return pixels[y * width + x][3]

    horizontal = []
    for y in range(height):
        for x in range(width):
            horizontal.append((at(x - 1, y) + (2 * at(x, y)) + at(x + 1, y)) // 4)

    def hat(x: int, y: int) -> int:
        if (x < 0) or (y < 0) or (x >= width) or (y >= height):
            return 0
        return horizontal[y * width + x]

    out = []
    for y in range(height):
        for x in range(width):
            r, g, b, _ = pixels[y * width + x]
            out.append((r, g, b,
                        (hat(x, y - 1) + (2 * hat(x, y)) + hat(x, y + 1)) // 4))
    return out


def shield_tex_geometry() -> tuple[int, int, int]:
    """(palette_entries, index_bits, alpha_bits) for the selected format."""
    return (32, 5, 3) if SHIELD_TEX_A3I5 else (8, 3, 5)


def build_shield_a5i3(repo_root: Path) -> tuple[bytes, int, int]:
    """The shield as its own standalone paletted texture.

    One byte a texel either way, with the index/alpha split chosen by
    SHIELD_TEX_A3I5. The index is the IA8 intensity nibble spread across the
    palette, which the runtime fills with a ramp from the shielding player's
    colour to white; the alpha is the coverage nibble. That reproduces the
    combiner exactly:

        colour = (PRIM - ENV) * TEXEL0 + ENV   -> the per-entry ramp
        alpha  = TEXEL0_alpha * PRIM_alpha     -> texel alpha x POLY_ALPHA

    Texels are player-independent; only the palette is not, which is why this
    is one static block rather than one per player.
    """
    asset = SHIELD_A5I3_ASSET
    path = repo_root / RELOC_ASSET_DIR / asset["file"]
    if not path.is_file():
        raise SystemExit(f"{path}: missing reloc payload for the shield "
                         f"({asset['symbol']})")
    count = asset["width"] * asset["height"]
    raw = path.read_bytes()[asset["offset"]:asset["offset"] + count]
    if len(raw) != count:
        raise SystemExit(f"SHIELD: wanted {count} IA8 bytes at "
                         f"0x{asset['offset']:x}, file holds {len(raw)}")

    # Intensity rides in slot 0 and coverage in slot 3, so the existing mirror,
    # flip and feather helpers apply unchanged -- they move whole tuples and
    # only feather touches the last element.
    pixels = [((byte >> 4) & 0xF, 0, 0, (byte & 0xF) * 17) for byte in raw]
    pixels, width, height = apply_source_quad_wrap(asset, pixels)

    entries, index_bits, alpha_bits = shield_tex_geometry()
    index_max = entries - 1
    alpha_max = (1 << alpha_bits) - 1
    texels = bytearray()
    for (intensity, _g, _b, coverage) in pixels:
        # Index low, alpha high, for both formats -- the packing this
        # generator's own atlas dump confirms for A3I5 and which A5I3 mirrors.
        # The intensity is spread across the whole palette rather than
        # truncated, so a wider palette buys real ramp steps: at 32 entries the
        # source's 16 intensity levels each land on their own exact colour.
        index = (intensity * index_max) // 15
        alpha = (coverage * alpha_max) // 255
        texels.append(((alpha & alpha_max) << index_bits) | (index & index_max))
    return bytes(texels), width, height


def parse_shield_colors(repo_root: Path) -> list[tuple[tuple, tuple]]:
    """dEFManagerShieldColors, READ FROM SOURCE rather than retyped here.

    Returns (prim, env) per entry. The runtime used to carry its own copy of
    the env column and assume prim was white; parsing both columns keeps the
    lerp's two endpoints tied to the file that defines them, and makes a source
    edit a regeneration rather than a silent divergence. Fails loudly: a shape
    this regex cannot read is a build error, not a default.
    """
    text = (repo_root / EFMANAGER).read_text(encoding="utf-8", errors="replace")
    block = re.search(
        r"dEFManagerShieldColors\s*\[[^\]]*\]\s*=\s*\{(.*?)\n\};", text, re.S)
    if block is None:
        raise SystemExit(f"{EFMANAGER}: dEFManagerShieldColors is absent")
    pairs = []
    for prim_text, env_text in re.findall(
            r"\{\s*\{([^}]*)\}\s*,\s*\{([^}]*)\}\s*\}", block.group(1)):
        prim = tuple(int(v, 0) for v in prim_text.split(","))
        env = tuple(int(v, 0) for v in env_text.split(","))
        if (len(prim) != 3) or (len(env) != 3):
            raise SystemExit(f"{EFMANAGER}: malformed dEFManagerShieldColors "
                             f"entry {prim_text!r} / {env_text!r}")
        pairs.append((prim, env))
    if not pairs:
        raise SystemExit(f"{EFMANAGER}: parsed no dEFManagerShieldColors rows")
    return pairs


def build_shield_palettes(repo_root: Path) -> list[list[int]]:
    """The combiner's ramp, one palette per shield colour entry.

    Entry i is `(PRIM - ENV) * (i / (N - 1)) + ENV` -- cycle 0 of the shield's
    SETCOMBINE evaluated at the intensity that texel index i stands for. Baked
    so the DS computes NOTHING for this texture: the texels are already in the
    hardware's own A3I5 layout and now the palette is too.
    """
    entries = shield_tex_geometry()[0]
    palettes = []
    for prim, env in parse_shield_colors(repo_root):
        ramp = []
        for i in range(entries):
            ramp.append(to_bgr555(tuple(
                int(round(env[c] + (((prim[c] - env[c]) * i) / (entries - 1))))
                for c in range(3))))
        palettes.append(ramp)
    return palettes


def build_fireball_pal16(repo_root: Path) -> tuple[bytes, int, int]:
    """Mario's fireball as its own GL_RGB16 texture -- a straight repack.

    The source nibbles are copied, not converted: CI4 and GL_RGB16 are the same
    4bpp paletted layout and the palette carries the alpha in both. The ONE
    difference is nibble order within the byte. N64 CI4 puts the leftmost texel
    in the HIGH nibble; DS 4bpp paletted puts it in the LOW one (GBATEK, "4bit
    depth: lower 4bit = left dot"). Swapping every byte is the whole conversion.
    """
    asset = FIREBALL_ASSET
    path = repo_root / RELOC_ASSET_DIR / asset["file"]
    if not path.is_file():
        raise SystemExit(f"{path}: missing reloc payload for the fireball "
                         f"({asset['symbol']})")
    count = (asset["width"] * asset["height"]) // 2
    raw = path.read_bytes()[asset["offset"]:asset["offset"] + count]
    if len(raw) != count:
        raise SystemExit(f"FIREBALL: wanted {count} CI4 bytes at "
                         f"0x{asset['offset']:x}, file holds {len(raw)}")
    texels = bytes(((byte & 0x0F) << 4) | (byte >> 4) for byte in raw)
    return texels, asset["width"], asset["height"]


def build_fireball_palettes(repo_root: Path) -> list[list[int]]:
    """The source TLUTs, requantised by NOTHING.

    Both formats are five bits a channel, so the fields move across as they
    stand: N64 RGBA5551 is (r << 11) | (g << 6) | (b << 1) | a big-endian, DS
    palette entries are BGR555. Entry 0's alpha bit is dropped on the floor
    because COLOR0_TRANSPARENT already says what it says -- and it is asserted
    rather than assumed, since a source palette whose entry 0 were opaque would
    render the fireball as a black square instead of a flame.
    """
    asset = FIREBALL_ASSET
    raw = (repo_root / RELOC_ASSET_DIR / asset["file"]).read_bytes()
    palettes = []
    for which, offset in enumerate(asset["palette_offsets"]):
        entries = []
        for i in range(16):
            word = struct.unpack_from(">H", raw, offset + i * 2)[0]
            r, g, b, a = ((word >> 11) & 31, (word >> 6) & 31,
                          (word >> 1) & 31, word & 1)
            if (i == 0) and (a != 0):
                raise SystemExit(
                    f"FIREBALL: palette {which} at 0x{offset:x} has entry 0 "
                    f"OPAQUE ({word:04X}); GL_RGB16 transparency is index 0, "
                    f"so this asset cannot be baked as it stands")
            entries.append(r | (g << 5) | (b << 10))
        palettes.append(entries)
    return palettes


def build_source_asset_quads(repo_root: Path,
                             frames_by_texture: dict[int, list[list]]
                             ) -> list[dict]:
    """Quad candidates for the non-particle source textures.

    Single-frame by construction -- neither asset animates its texture; the
    halo's motion is a rotation its AObj script drives on the DObj, not a frame
    sequence. They are marked live because a shield or a respawn pad that
    silently fails to seat is precisely the bug this is fixing.
    """
    candidates = []
    for index, asset in enumerate(SOURCE_QUAD_ASSETS):
        path = repo_root / RELOC_ASSET_DIR / asset["file"]
        if not path.is_file():
            raise SystemExit(f"{path}: missing reloc payload for "
                             f"{asset['name']} ({asset['symbol']})")
        payload = path.read_bytes()
        pixels = decode_source_asset_texels(payload, asset)
        pixels, src_w, src_h = apply_source_quad_wrap(asset, pixels)
        key = SOURCE_QUAD_TEXTURE_STRIDE + index
        frames_by_texture[key] = [pixels]
        cell_w, cell_h = quad_cell_dims(src_w, src_h)
        candidates.append({
            "texture": key,
            "width": cell_w,
            "height": cell_h,
            "source_width": src_w,
            "source_height": src_h,
            "frames": 1,
            "frame_list": [0],
            "packed_frames": 1,
            "bytes": cell_w * cell_h,
            "live": True,
            "source_asset": asset["name"],
        })
    return candidates


def build_hyrule_bank(repo_root: Path) -> dict:
    """Complete source bank plus hardware textures, independent of atlas caps."""
    script_payload = load_o2r_blob(repo_root, *HYRULE_SCRIPT_BANK)
    texture_payload = load_o2r_blob(repo_root, *HYRULE_TEXTURE_BANK)
    scripts = parse_script_bank(script_payload)
    textures = parse_texture_bank(texture_payload)
    if (len(scripts) != 8 or len(textures) != 3 or
            spawned_scripts(scripts[3], 8) != {0, 1, 2} or
            spawned_scripts(scripts[7], 8) != {4, 5, 6}):
        raise SystemExit("Hyrule particle controller closure changed")
    data = bytearray()
    palettes = []
    rows = []
    for texture in textures:
        frames = [decode_texture_frame(texture_payload, texture, frame)
                  for frame in range(texture["frames"])]
        _bits, ds_format, palette, mean_error, max_error, image_bytes = \
            choose_ds_format(texture, frames)
        entries = ([0] if ds_format in DS_PALETTE_FORMATS else []) + \
            [to_bgr555(colour) for colour in palette]
        encoded = [encode_frame(frame, ds_format, palette, texture["width"])
                   for frame in frames]
        decoded = [decode_ds_frame(frame, ds_format, entries,
                                  texture["width"] * texture["height"])
                   for frame in encoded]
        actual = measure_error(frames, decoded)
        if abs(actual[0] - mean_error) > 1e-6 or abs(actual[1] - max_error) > 1e-6:
            raise SystemExit("Hyrule native texture decode-back changed")
        while len(data) % DS_TEXTURE_DATA_ALIGN:
            data.append(0)
        while len(palettes) % DS_PALETTE_ALIGN_ENTRIES:
            palettes.append(0)
        rows.append({
            "width": texture["width"], "height": texture["height"],
            "frames": texture["frames"], "ds_format": ds_format,
            "palette_entries": len(entries), "data_offset": len(data),
            "palette_offset": len(palettes) * 2,
            "frame_bytes": len(encoded[0]),
            "mean_error": mean_error, "max_error": max_error,
        })
        data.extend(b"".join(encoded))
        palettes.extend(entries)
    while len(palettes) % DS_PALETTE_ALIGN_ENTRIES:
        palettes.append(0)
    for row in rows:
        row["palette_offset"] += len(data)
    return {
        "script_payload": script_payload,
        "offsets": [script["offset"] for script in scripts],
        "scripts": scripts,
        "textures": rows,
        "payload": bytes(data) + struct.pack(f"<{len(palettes)}H", *palettes),
        "texture_bytes": len(data), "palette_bytes": len(palettes) * 2,
    }


def render_hyrule_header(bank: dict) -> str:
    return f"""/* Hyrule: full source lifecycle and all seven source image frames. */
#define NDS_HYRULE_SCRIPT_COUNT {len(bank['scripts'])}u
#define NDS_HYRULE_SCRIPT_BANK_BYTES {len(bank['script_payload'])}u
#define NDS_HYRULE_NATIVE_TEXTURE_COUNT {len(bank['textures'])}u
#define NDS_HYRULE_NATIVE_FRAME_COUNT {sum(t['frames'] for t in bank['textures'])}u
#define NDS_HYRULE_NATIVE_ASSET_BYTES {len(bank['payload'])}u
#define NDS_HYRULE_NATIVE_ASSET_PATH "{HYRULE_NATIVE_ASSET_NITRO_PATH}"
typedef struct NDSHyruleNativeTexture
{{
    u16 width, height, palette_entries;
    u8 ds_format, frames;
    u32 data_offset, palette_offset, frame_bytes;
}} NDSHyruleNativeTexture;
#if NDS_STAGE_HYRULE
extern u8 gNdsHyruleScriptBank[NDS_HYRULE_SCRIPT_BANK_BYTES];
extern const u32 gNdsHyruleScriptOffsets[NDS_HYRULE_SCRIPT_COUNT];
extern const NDSHyruleNativeTexture gNdsHyruleNativeTextures[NDS_HYRULE_NATIVE_TEXTURE_COUNT];
#endif
"""


def render_hyrule_inc(bank: dict) -> str:
    offsets = ", ".join(f"{offset}u" for offset in bank["offsets"])
    rows = "\n".join(
        "    { " + ", ".join(f"{row[key]}u" for key in (
            "width", "height", "palette_entries", "ds_format", "frames",
            "data_offset", "palette_offset", "frame_bytes")) + " },"
        for row in bank["textures"])
    return f"""#if NDS_STAGE_HYRULE
/* Generated source bytecode; normalized once in place, like the other banks. */
u8 gNdsHyruleScriptBank[NDS_HYRULE_SCRIPT_BANK_BYTES] __attribute__((aligned(4))) = {{
{_hex_rows(bank['script_payload'])}
}};
const u32 gNdsHyruleScriptOffsets[NDS_HYRULE_SCRIPT_COUNT] = {{ {offsets} }};
const NDSHyruleNativeTexture gNdsHyruleNativeTextures[NDS_HYRULE_NATIVE_TEXTURE_COUNT] = {{
{rows}
}};
#endif
"""


def build_pack(repo_root: Path) -> dict:
    script_payload = load_o2r_blob(repo_root, *SCRIPT_BANK)
    texture_payload = load_o2r_blob(repo_root, *TEXTURE_BANK)
    scripts = parse_script_bank(script_payload)
    textures = parse_texture_bank(texture_payload)
    reach = derive_reachable_scripts(repo_root, scripts)
    reachable = reach["reachable"]

    wanted = sorted({scripts[sid]["texture_id"] for sid in reachable})
    out_of_range = [tid for tid in wanted if tid >= len(textures)]
    if out_of_range:
        raise SystemExit(f"reachable scripts name absent textures "
                         f"{out_of_range}")

    texture_data = bytearray()
    palette_data: list[int] = []
    frames_by_texture: dict[int, list[list]] = {}
    rows = []
    report_rows = []
    for texture in textures:
        packed = texture["id"] in wanted and texture["frames"] > 0
        if not packed:
            rows.append((texture["width"] if texture["id"] in wanted else 0,
                         texture["height"] if texture["id"] in wanted else 0,
                         DS_NONE, 0, SENTINEL_U32, SENTINEL_U32, 0))
            report_rows.append({
                "texture": texture["id"],
                "source_format":
                    f"{SOURCE_FORMAT_NAMES[texture['fmt']]}{texture['bits']}",
                "frames": texture["frames"],
                "width": texture["width"], "height": texture["height"],
                "source_bytes": texture["source_bytes"],
                "ds_format": "NONE", "ds_bytes": 0,
                "packed": False,
                "reason": "zero-frame source stub" if texture["id"] in wanted
                          else "not reachable from a P1 effect seam",
            })
            continue
        frames = [decode_texture_frame(texture_payload, texture, frame)
                  for frame in range(texture["frames"])]
        frames_by_texture[texture["id"]] = frames
        graded = not {pixel[3] for frame in frames
                      for pixel in frame} <= {0, 255}
        _bits, ds_format, palette, mean_error, max_error, image_bytes = \
            choose_ds_format(texture, frames)
        entries = len(palette) + (1 if ds_format in DS_PALETTE_FORMATS else 0)
        if entries > 0xFF:
            raise SystemExit(
                f"texture {texture['id']}: {entries} palette entries do not "
                "fit NDSParticleTexture.palette_entries"
            )
        while len(texture_data) % DS_TEXTURE_DATA_ALIGN:
            texture_data.append(0)
        data_offset = len(texture_data)
        encoded = [encode_frame(frame, ds_format, palette, texture["width"])
                   for frame in frames]
        for frame_bytes in encoded:
            texture_data += frame_bytes
        packed_entries = ([0] if ds_format in DS_PALETTE_FORMATS else []) \
            + [to_bgr555(colour) for colour in palette]
        decoded = [decode_ds_frame(frame_bytes, ds_format, packed_entries,
                                   texture["width"] * texture["height"])
                   for frame_bytes in encoded]
        round_trip_mean, round_trip_max = measure_error(frames, decoded)
        if (abs(round_trip_mean - mean_error) > 1e-6
                or abs(round_trip_max - max_error) > 1e-6):
            raise SystemExit(
                f"texture {texture['id']}: {DS_FORMAT_NAMES[ds_format]} "
                f"decode-back error {round_trip_mean:.4f}/{round_trip_max:.4f} "
                f"!= modelled {mean_error:.4f}/{max_error:.4f}"
            )
        if entries:
            while len(palette_data) % DS_PALETTE_ALIGN_ENTRIES:
                palette_data.append(0)
        palette_offset = len(palette_data) if entries else SENTINEL_U32
        palette_data.extend(packed_entries)
        rows.append((texture["width"], texture["height"], ds_format, entries,
                     data_offset, palette_offset, texture["frames"]))
        report_rows.append({
            "texture": texture["id"],
            "source_format":
                f"{SOURCE_FORMAT_NAMES[texture['fmt']]}{texture['bits']}",
            "frames": texture["frames"],
            "width": texture["width"], "height": texture["height"],
            "source_bytes": texture["source_bytes"],
            "ds_format": DS_FORMAT_NAMES[ds_format],
            "ds_palette_entries": entries,
            "ds_bytes": image_bytes + 2 * entries,
            "packed": True,
            "source_graded_alpha": graded,
            "mean_error": round(mean_error, 4),
            "max_error": round(max_error, 4),
        })
    while len(palette_data) % DS_PALETTE_ALIGN_ENTRIES:
        palette_data.append(0)

    # Fail-closed invariant: a reachable script whose texture is absent would
    # draw with whatever the runtime finds instead. The zero-frame source stub
    # is the only legitimate DS_NONE a reachable script may name.
    for script_id in reachable:
        texture_id = scripts[script_id]["texture_id"]
        if rows[texture_id][2] == DS_NONE and textures[texture_id]["frames"]:
            raise SystemExit(
                f"script {script_id} is reachable but texture {texture_id} "
                "was not packed"
            )

    live = set(reachable)
    offsets = [scripts[sid]["offset"] if sid in live else SENTINEL_U32
               for sid in range(len(scripts))]

    table_bytes = b"".join((
        b"".join(struct.pack("<I", value) for value in offsets),
        b"".join(struct.pack("<HHBBxxII", *row[:6]) for row in rows),
        bytes(row[6] for row in rows),
        bytes(texture_data),
        b"".join(struct.pack("<H", entry) for entry in palette_data),
    ))
    source_checksum = int(hashlib.sha256(
        script_payload + texture_payload).hexdigest()[:8], 16)
    table_checksum = int(hashlib.sha256(table_bytes).hexdigest()[:8], 16)

    packed_texture_bytes = sum(row["ds_bytes"] for row in report_rows
                               if row["packed"])
    source_texture_bytes = sum(row["source_bytes"] for row in report_rows
                               if row["packed"])
    # The whole pack, and then the half of it that actually competes with the
    # taskman arena. Only linked_bytes is charged against the measured arena
    # headroom -- texture_asset is a NitroFS payload and costs ROM, not RAM
    # (see TEXTURE_ASSET_NITRO_PATH for why that distinction decides whether
    # the ROM boots at all).
    texture_asset = (bytes(texture_data)
                     + b"".join(struct.pack("<H", entry)
                                for entry in palette_data))
    payload_bytes = len(script_payload) + len(texture_asset)
    # Matches `arm-none-eabi-size -A` on the compiled pack: index tables plus
    # the two exported scalars.
    table_bytes_resident = (4 * len(scripts)          # script offsets
                            + 16 * len(textures)      # texture rows
                            + len(textures)           # frame counts
                            + 8)                      # exported scalars
    linked = len(script_payload) + table_bytes_resident
    pupupu = build_pupupu_bank(repo_root, frames_by_texture)
    ness = build_ness_bank(repo_root, frames_by_texture)
    yoshi = build_fighter_bank(repo_root, frames_by_texture, "Yoshi",
                               YOSHI_SCRIPT_BANK, YOSHI_TEXTURE_BANK,
                               YOSHI_QUAD_TEXTURE_STRIDE, YOSHI_ENTRY_CLOSURE)
    kirby = build_fighter_bank(repo_root, frames_by_texture, "Kirby",
                               KIRBY_SCRIPT_BANK, KIRBY_TEXTURE_BANK,
                               KIRBY_QUAD_TEXTURE_STRIDE, KIRBY_ENTRY_CLOSURE)
    # Yoster rows are env-gated (see YOSTER_BAKE_ENABLED): the default pack is
    # the verified Dream Land one, byte for byte.
    yoster = (build_yoster_bank(repo_root, frames_by_texture)
              if YOSTER_BAKE_ENABLED else None)
    whispy_native = build_whispy_native_asset(repo_root)
    source_quads = build_source_asset_quads(repo_root, frames_by_texture)
    yoster_candidates = (yoster["quad_candidates"]
                         if yoster is not None else [])
    # Unconditional, unlike Yoster's env-gated rows: the item cells cost 512
    # bytes of the 896-byte residual and evict nothing, so no bake needs the
    # old sheet back. The Makefile bake flags and the flags stamp stay
    # Yoster-only.
    item = build_item_bank(repo_root, frames_by_texture)
    # Dream Land's cells left the sheet 2026-10-04: with
    # NDS_WHISPY_NATIVE_TEXTURES (default on, and required by the Whispy
    # AOT) its particles draw from their own three native textures and never
    # looked these 1,536 texels up. The space seats the full efcommon closure.
    # The frames each texture's scripts show: the efcommon closure's, and
    # every script of the banks packed whole (loop V, QUAD_ANIMATED_SCALE).
    shown = scripted_frames(scripts, textures, 0, set(reachable))
    for bank, stride in ((ness, NESS_QUAD_TEXTURE_STRIDE),
                         (yoshi, YOSHI_QUAD_TEXTURE_STRIDE),
                         (kirby, KIRBY_QUAD_TEXTURE_STRIDE),
                         (item, ITEM_QUAD_TEXTURE_STRIDE),
                         (yoster, YOSTER_QUAD_TEXTURE_STRIDE)):
        if bank is not None:
            shown.update(scripted_frames(bank["scripts"], bank["textures"],
                                         stride))
    quads = build_quad_sheet(textures, report_rows, frames_by_texture,
                             yoster_candidates +
                             ness["quad_candidates"] +
                             yoshi["quad_candidates"] +
                             kirby["quad_candidates"] +
                             item["quad_candidates"] + source_quads)
    holds = scripted_frame_holds(scripts, 0, set(reachable))
    for bank, stride in ((ness, NESS_QUAD_TEXTURE_STRIDE),
                         (yoshi, YOSHI_QUAD_TEXTURE_STRIDE),
                         (kirby, KIRBY_QUAD_TEXTURE_STRIDE),
                         (item, ITEM_QUAD_TEXTURE_STRIDE),
                         (yoster, YOSTER_QUAD_TEXTURE_STRIDE)):
        if bank is not None:
            holds.update(scripted_frame_holds(bank["scripts"], stride))
    quads = merge_animation_sheets(
        quads, build_animation_sheets(quads, shown, holds, frames_by_texture))
    quads = add_source_size_cells(quads, frames_by_texture)
    quads = add_soft_sheets(quads, frames_by_texture)
    shield_texels, shield_w, shield_h = build_shield_a5i3(repo_root)
    fireball_texels, fireball_w, fireball_h = build_fireball_pal16(repo_root)
    return {
        "pupupu": pupupu,
        "ness": ness,
        "yoshi": yoshi,
        "kirby": kirby,
        "yoster": yoster,
        "yoster_enabled": YOSTER_BAKE_ENABLED,
        "item": item,
        "whispy_native": whispy_native,
        "hyrule": build_hyrule_bank(repo_root),
        "source_quads": source_quads,
        "quads": quads,
        "shield": {"texels": shield_texels,
                   "width": shield_w, "height": shield_h,
                   "palettes": build_shield_palettes(repo_root)},
        "fireball": {"texels": fireball_texels,
                     "width": fireball_w, "height": fireball_h,
                     "palettes": build_fireball_palettes(repo_root)},
        "scripts": scripts, "textures": textures, "reach": reach,
        "script_payload": script_payload, "rows": rows,
        "texture_data": bytes(texture_data), "palette_data": palette_data,
        "texture_asset": texture_asset,
        "offsets": offsets, "report_rows": report_rows,
        "source_checksum": source_checksum, "table_checksum": table_checksum,
        "packed_texture_ids": wanted,
        "packed_texture_bytes": packed_texture_bytes,
        "source_texture_bytes": source_texture_bytes,
        "payload_bytes": payload_bytes,
        "table_bytes": table_bytes_resident,
        "pack_bytes": payload_bytes + table_bytes_resident,
        "asset_bytes": len(texture_asset),
        "linked_bytes": linked,
    }


# --------------------------------------------------------------------------
# emit
# --------------------------------------------------------------------------
def _hex_rows(data: bytes, per_row: int = 16) -> str:
    return "\n".join(
        "    " + ", ".join(f"0x{byte:02x}" for byte in data[index:index + per_row]) + ","
        for index in range(0, len(data), per_row)
    )


def render_header(pack: dict) -> str:
    scripts, textures = pack["scripts"], pack["textures"]
    admitted_keys = {row["texture"] for row in pack["quads"]["admitted"]}
    source_quad_defines = "\n".join(
        f"#define NDS_PARTICLE_QUAD_{asset['name']}_TEXTURE "
        f"{SOURCE_QUAD_TEXTURE_STRIDE + index}u"
        f"  /* {asset['symbol']}, {asset['format'].upper()} "
        f"{asset['width']}x{asset['height']}"
        f"{'' if (SOURCE_QUAD_TEXTURE_STRIDE + index) in admitted_keys else ', NOT SEATED'} */"
        for index, asset in enumerate(SOURCE_QUAD_ASSETS)
    )
    whispy_texture_defines = "\n".join(
        "\n".join((
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_FORMAT "
            f"{row['ds_format']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_WIDTH "
            f"{row['upload_width']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_HEIGHT "
            f"{row['upload_height']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_FRAME_WIDTH "
            f"{row['frame_width']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_FRAME_HEIGHT "
            f"{row['frame_height']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_FRAMES "
            f"{row['frames']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_TEXEL_OFFSET "
            f"{row['texel_offset']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_TEXEL_BYTES "
            f"{row['texel_bytes']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_PALETTE_OFFSET "
            f"{row['palette_offset']}u",
            f"#define NDS_WHISPY_NATIVE_TEXTURE_{row['texture']}_PALETTE_ENTRIES "
            f"{row['palette_entries']}u",
        ))
        for row in pack["whispy_native"]["textures"]
    )
    return f"""/* Generated by scripts/generate_nds_particle_banks.py. */
#ifndef SSB64_NDS_PARTICLE_BANKS_GENERATED_H
#define SSB64_NDS_PARTICLE_BANKS_GENERATED_H

#include <PR/ultratypes.h>

/*
 * gNdsParticleScriptBank is the original efcommon .scb, byte for byte. It is
 * BIG-ENDIAN N64 data: every u16/u32/f32 inside it needs a byte swap on read.
 * Internal offsets are file-relative, which is why no relocation is involved.
 *
 * gNdsParticleScriptOffsets is indexed by SOURCE script id. A reachable script
 * holds its offset into gNdsParticleScriptBank (the LBScript header; bytecode
 * starts 0x30 later). Anything else holds NDS_PARTICLE_SCRIPT_UNREACHABLE and
 * must not be instantiated -- its texture is not resident, so drawing it would
 * show a different effect.
 *
 * gNdsParticleTextures is indexed by SOURCE texture id, so
 * gNdsParticleTextures[script->texture_id] needs no remapping. An unpacked row
 * carries ds_format NDS_PARTICLE_FORMAT_NONE and sentinel offsets.
 *   data_offset    -- byte offset into the texel block of frame 0; frames are
 *                     contiguous, stride width*height*bits/8.
 *   palette_offset -- ENTRY index into the palette block.
 *   palette_entries-- entries owned by this texture. For PAL4/PAL16/PAL256
 *                     entry 0 is the transparent slot, so the runtime sets the
 *                     colour-0-transparent bit unconditionally; A3I5/A5I3 use
 *                     every entry as a colour and carry alpha in the texel.
 * Each palette starts on an {DS_PALETTE_ALIGN_ENTRIES}-entry boundary so the DS palette base
 * register can address it, and each image block is {DS_TEXTURE_DATA_ALIGN}-byte aligned.
 *
 * BOTH BLOCKS LIVE IN NDS_PARTICLE_TEXTURE_ASSET_PATH, NOT IN THE ARM9 IMAGE.
 * Texels start at 0 and the palette at NDS_PARTICLE_PALETTE_ASSET_OFFSET, so a
 * loader reads the file once and hands glTexImage2D/glColorTableEXT slices of
 * it. Linking them instead costs the boot-time taskman arena search the same
 * {pack["asset_bytes"]} bytes one-for-one and hangs the ROM before the first
 * battle allocation -- the reason for the split is in the generator, above
 * TEXTURE_ASSET_NITRO_PATH. Do not "simplify" this back into an array.
 */

#define NDS_PARTICLE_SCRIPT_COUNT {len(scripts)}u
#define NDS_PARTICLE_SCRIPT_REACHABLE_COUNT {len(pack["reach"]["reachable"])}u
#define NDS_PARTICLE_SCRIPT_UNREACHABLE 0x{SENTINEL_U32:08x}u
#define NDS_PARTICLE_SCRIPT_HEADER_BYTES 0x{LB_SCRIPT_HEADER_BYTES:02x}u
#define NDS_PARTICLE_SCRIPT_BANK_BYTES {len(pack["script_payload"])}u

#define NDS_PARTICLE_TEXTURE_COUNT {len(textures)}u
#define NDS_PARTICLE_TEXTURE_PACKED_COUNT {len(pack["packed_texture_ids"])}u
#define NDS_PARTICLE_TEXTURE_UNPACKED 0x{SENTINEL_U32:08x}u
#define NDS_PARTICLE_TEXTURE_DATA_BYTES {len(pack["texture_data"])}u
#define NDS_PARTICLE_PALETTE_ENTRIES {len(pack["palette_data"])}u

/* The NitroFS texel/palette payload. */
#define NDS_PARTICLE_TEXTURE_ASSET_PATH "{TEXTURE_ASSET_NITRO_PATH}"
#define NDS_PARTICLE_TEXTURE_ASSET_BYTES {pack["asset_bytes"]}u
#define NDS_PARTICLE_PALETTE_ASSET_OFFSET {len(pack["texture_data"])}u

/* .rodata in the ARM9 image, and therefore charged against the arena search:
 * script bank {len(pack["script_payload"])} + index tables {pack["table_bytes"]}. The other
 * {pack["asset_bytes"]} bytes of the {pack["pack_bytes"]}-byte pack are in the file above. */
#define NDS_PARTICLE_LINKED_BYTES {pack["linked_bytes"]}u

/* THE DRAW PATH'S PAYLOAD: one A5I3 atlas, a second encoding of the same
 * texels. The pack above chooses a DS format per texture by measured error and
 * gets the whole reachable set into the NitroFS payload; this sheet is what the
 * hardware quad path actually binds.
 *
 * ATLAS SHEETS, NOT ONE TEXTURE PER FRAME. GL names are a binding constraint
 * too: the cache holds 48 and the battle's static set pins 24, while the
 * admitted set is {len(pack["quads"]["frames"])} individual frames. {pack["quads"]["sheets"]} sheets keep
 * every particle in {pack["quads"]["sheets"]} binds instead of {len(pack["quads"]["frames"])}.
 *
 * 8,192 BYTES IS THE MEASURED-SAFE ALLOCATION, and it is the ALLOCATION that is
 * fixed here, not the texel count -- so coverage grows by asking for more of
 * them rather than for a bigger one. 16,384 and 32,768 both broke stage texture
 * resolves with VRAM free; each sheet here is {pack["quads"]["width"]}x{pack["quads"]["height"]} A3I5 at one byte
 * per texel, which is the block size that has never been refused.
 *
 * A3I5 also fixed a fidelity bug rather than only a capacity one: RGB555+A1
 * gave every particle ONE BIT of alpha, so soft-edged sprites drew as hard
 * blobs. Three bits is 8 levels. Five index bits carry the assets that encode
 * COLOUR rather than shape -- Fox's reflector is two flat blues and nothing
 * else -- while the draw path stays in modulation mode and calls glColor with
 * the source's primcolor for the rest.
 *
 * A texture the runtime asks for and does not find here draws nothing; it does
 * not draw something else. gNdsParticleTextureUseMask says which ones a real
 * match reached, and the excluded list is in the generated JSON report by name
 * so growing the atlas is an informed decision rather than a hopeful one. */
#define NDS_PARTICLE_QUAD_ASSET_PATH "{QUAD_ASSET_NITRO_PATH}"
#define NDS_PARTICLE_QUAD_ATLAS_WIDTH {pack["quads"]["width"]}u
#define NDS_PARTICLE_QUAD_ATLAS_HEIGHT {pack["quads"]["height"]}u
#define NDS_PARTICLE_QUAD_ATLAS_SHEETS {pack["quads"]["sheets"]}u
/* The first NDS_PARTICLE_QUAD_BASE_SHEETS upload at battle prepare; the rest
 * hold animation frames and upload once the countdown's atlases are released
 * (P8 loop V). A row in a sheet not yet resident is skipped by the lookup. */
#define NDS_PARTICLE_QUAD_BASE_SHEETS {pack["quads"]["base_sheets"]}u
/* The last of them, from this one on, are the soft ones: A5I3, images at twice
 * the source's size made with the N64's filter (QUAD_SOFT_SHEETS in the
 * generator). Each has a second row behind its own, in a sheet before these. */
#define NDS_PARTICLE_QUAD_SOFT_FIRST {pack["quads"]["sheets"] - pack["quads"]["soft_sheets"]}u
#define NDS_PARTICLE_QUAD_SHEET_BYTES {pack["quads"]["sheet_bytes"]}u
#define NDS_PARTICLE_QUAD_CELL_CAP {pack["quads"]["cell_cap"]}u
#define NDS_PARTICLE_HEAL_SPARKLE_COVERAGE_REDUCTION 1u

/* THE SHIELD IS NOT A QUAD-SHEET CELL. Its combiner is
 * `(PRIM - ENV) * TEXEL0 + ENV` with PRIM white and ENV the player's colour,
 * so the IA8 intensity nibble is a per-texel LERP TOWARD WHITE -- measured
 * against radius: 0.53 at the rim, 0.74 at r=5..7, 0.60 at the core. A sheet
 * cell cannot carry that: every cell is white and takes its colour from the
 * quad's one vertex colour, so no single tint can be both ends of the ramp.
 * This texture is the shield's own, and the runtime builds its palette per
 * shielding player at match load.
 *
 * NDS_SHIELD_TEX_A3I5 picks which half of the byte gets the bits: 1 is
 * GL_RGB32_A3, 32 palette entries and 3 alpha bits; 0 is GL_RGB8_A5, 8 entries
 * and 5 alpha bits. A3I5 is the better trade with the feather off, because the
 * coverage is then very nearly binary -- 0 or full, with the source's own
 * two-texel margin -- so the finer alpha buys nothing while the wider palette
 * gives the intensity ramp the source's full 16 levels instead of 8. */
#define NDS_SHIELD_TEX_A3I5 {1 if SHIELD_TEX_A3I5 else 0}
#define NDS_SHIELD_TEX_WIDTH {pack["shield"]["width"]}u
#define NDS_SHIELD_TEX_HEIGHT {pack["shield"]["height"]}u
#define NDS_SHIELD_TEX_BYTES {len(pack["shield"]["texels"])}u
#define NDS_SHIELD_TEX_PALETTE_ENTRIES {shield_tex_geometry()[0]}u
#define NDS_SHIELD_PALETTE_COUNT {len(pack["shield"]["palettes"])}u
extern const u8 gNdsShieldTexels[NDS_SHIELD_TEX_BYTES];
/* Indexed by dEFManagerShieldColors entry -- player 0..3 then shield-damage. */
extern const u16 gNdsShieldPalettes[NDS_SHIELD_PALETTE_COUNT]
                                   [NDS_SHIELD_TEX_PALETTE_ENTRIES];

/* THE FIREBALL IS NOT A QUAD-SHEET CELL EITHER, but for the opposite reason to
 * the shield: not because a cell is too lossy, but because the source asset is
 * ALREADY a DS texture. CI4 with an RGBA5551 TLUT whose entry 0 has alpha 0 is
 * bit-for-bit GL_RGB16 + COLOR0_TRANSPARENT, so this bakes with nothing
 * quantised -- no index/alpha trade, no ramp, no feather. Putting it in the
 * A3I5 sheet would have thrown that away and spent sheet texels the atlas has
 * measured to be scarce.
 *
 * Two palettes, selected by MObj palette_id at spawn: 0 is Mario's red-orange
 * ramp, 1 is Luigi's green. See FIREBALL_ASSET for why that is a character
 * variant and not an animation. */
#define NDS_FIREBALL_TEX_WIDTH {pack["fireball"]["width"]}u
#define NDS_FIREBALL_TEX_HEIGHT {pack["fireball"]["height"]}u
#define NDS_FIREBALL_TEX_BYTES {len(pack["fireball"]["texels"])}u
#define NDS_FIREBALL_TEX_PALETTE_ENTRIES 16u
#define NDS_FIREBALL_PALETTE_COUNT {len(pack["fireball"]["palettes"])}u
/* The source quad's half-extent in world units, off Vtx[0..3] of file 297. */
#define NDS_FIREBALL_QUAD_HALF_EXTENT {FIREBALL_QUAD_HALF_EXTENT}F
/* PACKED nibbles, two texels per byte, low nibble leftmost -- DS order, which
 * is the reverse of the source's. Not one byte per texel like the shield. */
extern const u8 gNdsFireballTexels[NDS_FIREBALL_TEX_BYTES];
extern const u16 gNdsFireballPalettes[NDS_FIREBALL_PALETTE_COUNT]
                                     [NDS_FIREBALL_TEX_PALETTE_ENTRIES];
#define NDS_PARTICLE_QUAD_ASSET_BYTES {len(pack["quads"]["payload"])}u
#define NDS_PARTICLE_QUAD_TEXEL_ASSET_BYTES {pack["quads"]["atlas_bytes"]}u
#define NDS_PARTICLE_QUAD_PALETTE_OFFSET {pack["quads"]["palette_offset"]}u
/* PER SHEET. The palette block is NDS_PARTICLE_QUAD_ATLAS_SHEETS tables of this
 * many entries laid end to end, so sheet N's table starts at
 * NDS_PARTICLE_QUAD_PALETTE_OFFSET + N * NDS_PARTICLE_QUAD_PALETTE_STRIDE_BYTES
 * and the upload loop needs no table of its own. Sheets whose k-means settles
 * on fewer than this are zero-padded to keep the stride constant; the padding
 * is unreachable because no cell on that sheet emits an index into it.
 *
 * It costs no VRAM. glColorTableEXT attaches a palette to the texture name
 * bound at the time, so the four sheets were ALREADY paying for four 64-byte
 * palette blocks in VRAM F/G -- they were simply being handed the same 32
 * colours four times. Four independent tables is 128 usable entries for the
 * bytes one shared table was already spending. */
#define NDS_PARTICLE_QUAD_PALETTE_ENTRIES {pack["quads"]["palette_entries"]}u
#define NDS_PARTICLE_QUAD_PALETTE_STRIDE_BYTES {pack["quads"]["palette_stride_bytes"]}u
#define NDS_PARTICLE_QUAD_PALETTE_BYTES {pack["quads"]["palette_bytes"]}u
#define NDS_PARTICLE_QUAD_TEXEL_BYTES {pack["quads"]["bytes"]}u
#define NDS_PARTICLE_QUAD_COUNT {len(pack["quads"]["admitted"])}u
#define NDS_PARTICLE_QUAD_FRAME_COUNT {len(pack["quads"]["frames"])}u
#define NDS_PARTICLE_QUAD_FIRST_ROW_COUNT 256u
#define NDS_PARTICLE_QUAD_FIRST_ROW_NONE 0xffu

/* One row per (SOURCE texture id, frame), sorted by both. The dense first-row
 * directory below skips preceding texture groups; the runtime then walks only
 * this texture's rows for exact/nearest-earlier frame selection. Coordinates
 * are atlas texels, which is what glTexCoord2t16 takes. */
typedef struct NDSParticleQuadFrame
{{
    u8 texture_id;
    u8 frame;
    /* Which of the NDS_PARTICLE_QUAD_ATLAS_SHEETS allocations holds this cell.
     * x/y are texels WITHIN that sheet, so the draw path binds by sheet and the
     * coordinates never have to encode which one. */
    u8 sheet;
    u8 x;
    u8 y;
    u8 width;
    u8 height;
}} NDSParticleQuadFrame;

extern const NDSParticleQuadFrame
    gNdsParticleQuadFrames[NDS_PARTICLE_QUAD_FRAME_COUNT];
/* Dense u8 texture-key -> first sorted frame-row index. 0xff means the atlas
 * has no row for that key. NDSParticleQuadFrame.texture_id is itself u8, so
 * this covers the complete runtime key domain without another search. */
extern const u8
    gNdsParticleQuadFirstRow[NDS_PARTICLE_QUAD_FIRST_ROW_COUNT];

/* DS TEXIMAGE_PARAM texture-format field values. */
#define NDS_PARTICLE_FORMAT_NONE {DS_NONE}u
#define NDS_PARTICLE_FORMAT_A3I5 {DS_A3I5}u
#define NDS_PARTICLE_FORMAT_PAL4 {DS_PAL4}u
#define NDS_PARTICLE_FORMAT_PAL16 {DS_PAL16}u
#define NDS_PARTICLE_FORMAT_PAL256 {DS_PAL256}u
#define NDS_PARTICLE_FORMAT_A5I3 {DS_A5I3}u
#define NDS_PARTICLE_FORMAT_DIRECT16 {DS_DIRECT16}u

#define NDS_PARTICLE_BANKS_SOURCE_CHECKSUM 0x{pack["source_checksum"]:08x}u
#define NDS_PARTICLE_BANKS_TABLE_CHECKSUM 0x{pack["table_checksum"]:08x}u

typedef struct NDSParticleTexture
{{
    u16 width;
    u16 height;
    u8 ds_format;
    u8 palette_entries;
    u32 data_offset;
    u32 palette_offset;
}} NDSParticleTexture;

/* NOT const: ndsParticleLoadEFCommonBank byte-swaps this bank to
 * little-endian IN PLACE, once, and points scripts[] straight at it. The
 * alternative was a syTaskmanMalloc + memcpy of the whole thing, which spent
 * 10,912 bytes of taskman arena to obtain somewhere writable -- on a target
 * where that is three arena steps and the battle boots or does not by about
 * that margin. Same image bytes either way; .data instead of .rodata. */
extern u8 gNdsParticleScriptBank[NDS_PARTICLE_SCRIPT_BANK_BYTES];
extern const u32 gNdsParticleScriptBankBytes;
extern const u32 gNdsParticleScriptOffsets[NDS_PARTICLE_SCRIPT_COUNT];
extern const NDSParticleTexture gNdsParticleTextures[NDS_PARTICLE_TEXTURE_COUNT];
extern const u32 gNdsParticleTextureCount;
/* NDSParticleTexture has no frame count; animation needs one. */
extern const u8 gNdsParticleTextureFrames[NDS_PARTICLE_TEXTURE_COUNT];

/* ------------------------------------------------------------------------
 * Dream Land's own bank. Whispy's leaves (script 0) and dust (script 1) live
 * here, and until 2026-08-01 every non-common bank registered EMPTY, so both
 * failed closed at reject reason 2 before the atlas was consulted.
 *
 * Carried far more cheaply than the common bank: 416 bytes of bytecode and a
 * width/height pair per texture, with no NitroFS texel payload at all. The
 * common bank ships one because its pack "only has to exist"; the DRAW path
 * reads the quad atlas, and these textures are in it.
 *
 * Quad rows for this bank are emitted at NDS_PARTICLE_QUAD_PUPUPU_STRIDE +
 * texture id, because texture 2 names a different image in each bank and one
 * frame table has to answer both. */
#define NDS_PUPUPU_SCRIPT_COUNT {len(pack["pupupu"]["scripts"])}u
#define NDS_PUPUPU_SCRIPT_BANK_BYTES {len(pack["pupupu"]["script_payload"])}u
#define NDS_PUPUPU_TEXTURE_COUNT {len(pack["pupupu"]["textures"])}u
#define NDS_PARTICLE_QUAD_PUPUPU_STRIDE {PUPUPU_QUAD_TEXTURE_STRIDE}u

/* Source-asset quads: textures that belong to no particle bank at all. The
 * shield and the respawn pad are GObj effects whose source art is a single
 * small texture in an ordinary reloc file, and the quad sheet is the port's
 * only textured alpha-blended camera-facing draw -- which is what both effects
 * are. Addressed by these keys, not by a bank id, because there is no bank. */
{source_quad_defines}

typedef struct NDSPupupuTexture
{{
    u8 width;
    u8 height;
    u8 frames;
}} NDSPupupuTexture;

extern u8 gNdsPupupuScriptBank[NDS_PUPUPU_SCRIPT_BANK_BYTES];
extern const u32 gNdsPupupuScriptBankBytes;
extern const u32 gNdsPupupuScriptOffsets[NDS_PUPUPU_SCRIPT_COUNT];
extern const NDSPupupuTexture gNdsPupupuTextures[NDS_PUPUPU_TEXTURE_COUNT];

/* ------------------------------------------------------------------------
 * Ness's fighter particle bank (particles_unk1). PK Fire's source pillar item
 * starts script 0, whose bytecode closes over scripts 1..3. Before this bank
 * was native-owned it registered empty and the source particle constructor
 * failed closed, leaving the hitbox without the visible pillar. */
#define NDS_NESS_SCRIPT_COUNT {len(pack["ness"]["scripts"])}u
#define NDS_NESS_SCRIPT_BANK_BYTES {len(pack["ness"]["script_payload"])}u
#define NDS_NESS_TEXTURE_COUNT {len(pack["ness"]["textures"])}u
#define NDS_PARTICLE_QUAD_NESS_STRIDE {NESS_QUAD_TEXTURE_STRIDE}u

extern u8 gNdsNessScriptBank[NDS_NESS_SCRIPT_BANK_BYTES];
extern const u32 gNdsNessScriptOffsets[NDS_NESS_SCRIPT_COUNT];
/* width, height, source frame count for each source texture. */
extern const u8 gNdsNessTextureDims[NDS_NESS_TEXTURE_COUNT * 3];

/* ------------------------------------------------------------------------
 * Yoshi's fighter particle bank (particles_unk2). The Egg Throw explosion
 * starts script 3, whose bytecode makes scripts 0..2. Unpacked it registered
 * empty and the explosion drew nothing but efcommon's shell shards. */
#define NDS_YOSHI_SCRIPT_COUNT {len(pack["yoshi"]["scripts"])}u
#define NDS_YOSHI_SCRIPT_BANK_BYTES {len(pack["yoshi"]["script_payload"])}u
#define NDS_YOSHI_TEXTURE_COUNT {len(pack["yoshi"]["textures"])}u
#define NDS_PARTICLE_QUAD_YOSHI_STRIDE {YOSHI_QUAD_TEXTURE_STRIDE}u

extern u8 gNdsYoshiScriptBank[NDS_YOSHI_SCRIPT_BANK_BYTES];
extern const u32 gNdsYoshiScriptOffsets[NDS_YOSHI_SCRIPT_COUNT];
/* width, height, source frame count for each source texture. */
extern const u8 gNdsYoshiTextureDims[NDS_YOSHI_TEXTURE_COUNT * 3];

/* ------------------------------------------------------------------------
 * Kirby's fighter particle bank (particles_unk0): the inhale wind (script 12,
 * making 6..11) and motion-script effect kinds 0x4C/0x4D (scripts 2 and 5).
 * Unpacked it registered empty and those effects drew nothing. */
#define NDS_KIRBY_SCRIPT_COUNT {len(pack["kirby"]["scripts"])}u
#define NDS_KIRBY_SCRIPT_BANK_BYTES {len(pack["kirby"]["script_payload"])}u
#define NDS_KIRBY_TEXTURE_COUNT {len(pack["kirby"]["textures"])}u
#define NDS_PARTICLE_QUAD_KIRBY_STRIDE {KIRBY_QUAD_TEXTURE_STRIDE}u
/* Yoster's bank tables are flag-baked into the .inc; its stride is not, and
 * the draw needs it whatever the bake (the .inc repeats it identically). */
#define NDS_PARTICLE_QUAD_YOSTER_STRIDE {YOSTER_QUAD_TEXTURE_STRIDE}u

extern u8 gNdsKirbyScriptBank[NDS_KIRBY_SCRIPT_BANK_BYTES];
extern const u32 gNdsKirbyScriptOffsets[NDS_KIRBY_SCRIPT_COUNT];
/* width, height, source frame count for each source texture. */
extern const u8 gNdsKirbyTextureDims[NDS_KIRBY_TEXTURE_COUNT * 3];

/* ------------------------------------------------------------------------
 * The item bank (decomp it/itmanager.c:109-150). Lizardon's, Hitokage's and
 * the F-Flower's flame (script 0) and smoke (script 2); script 1 has no
 * maker. Same big-endian-in-place contract as the banks above, and non-const
 * for the same reason. Always baked: 320 bytes of scripts plus 512 bytes of
 * quad cells in the 896-byte residual, evicting nothing.
 *
 * Quad rows for this bank are emitted at NDS_PARTICLE_QUAD_ITEM_STRIDE +
 * texture id, because texture ids 0 and 1 name different images in the
 * common bank and one frame table has to answer both. The stride is 224 and
 * not the next 64-aligned 256 because NDSParticleQuadFrame.texture_id is a
 * u8. */
#define NDS_ITEM_SCRIPT_COUNT {len(pack["item"]["scripts"])}u
#define NDS_ITEM_SCRIPT_BANK_BYTES {len(pack["item"]["script_payload"])}u
#define NDS_ITEM_TEXTURE_COUNT {len(pack["item"]["textures"])}u
#define NDS_PARTICLE_QUAD_ITEM_STRIDE {ITEM_QUAD_TEXTURE_STRIDE}u

extern u8 gNdsItemScriptBank[NDS_ITEM_SCRIPT_BANK_BYTES];
extern const u32 gNdsItemScriptBankBytes;
extern const u32 gNdsItemScriptOffsets[NDS_ITEM_SCRIPT_COUNT];
extern const u8 gNdsItemTextureDims[NDS_ITEM_TEXTURE_COUNT * 3];

/* Promoted Whispy native payload. Unlike the shared A3I5 quad sheet, this
 * stores each of Dream Land's three live textures in its best DS hardware
 * format. Texture 2 is one lossless PAL16 16x16 image from source frame zero;
 * the final draw deliberately holds that image while the source particle keeps
 * its own frame state. No runtime image conversion or frame-table scan. Texels
 * and palettes stay in NitroFS. */
#define NDS_WHISPY_NATIVE_ASSET_PATH "{WHISPY_NATIVE_ASSET_NITRO_PATH}"
#define NDS_WHISPY_NATIVE_ASSET_BYTES {len(pack["whispy_native"]["payload"])}u
#define NDS_WHISPY_NATIVE_TEXTURE_COUNT {len(pack["whispy_native"]["textures"])}u
{whispy_texture_defines}

{render_hyrule_header(pack['hyrule'])}

#endif
"""


def render_inc(pack: dict) -> str:
    offset_rows = "\n".join(
        "    " + ", ".join(f"0x{value:08x}u"
                           for value in pack["offsets"][index:index + 6]) + ","
        for index in range(0, len(pack["offsets"]), 6)
    )
    texture_rows = "\n".join(
        f"    {{ {row[0]:3d}, {row[1]:3d}, {row[2]}, {row[3]:3d}, "
        f"0x{row[4]:08x}u, 0x{row[5]:08x}u }}, /* texture {index} */"
        for index, row in enumerate(pack["rows"])
    )
    frame_rows = "\n".join(
        "    " + ", ".join(f"{row[6]:3d}" for row in
                           pack["rows"][index:index + 12]) + ","
        for index in range(0, len(pack["rows"]), 12)
    )
    quad_rows = "\n".join(
        f"    {{ {row['texture']:3d}, {row['frame']:3d}, {row['sheet']:2d}, "
        f"{row['x']:3d}, {row['y']:3d}, {row['w']:3d}, {row['h']:3d} }},"
        for row in pack["quads"]["frames"]
    )
    if len(pack["quads"]["frames"]) >= 0xff:
        raise SystemExit("quad first-row index requires fewer than 255 frame rows")
    quad_first_row = [0xff] * 256
    for index, row in enumerate(pack["quads"]["frames"]):
        texture = row["texture"]
        if not 0 <= texture <= 0xff:
            raise SystemExit(f"quad texture key {texture} does not fit u8")
        if quad_first_row[texture] == 0xff:
            quad_first_row[texture] = index

    # Prove the generated directory preserves the old sorted-scan lookup for
    # the complete u8 runtime input domain. This is cheap at generation time
    # (256 * 256 * 47 worst case) and makes a future packing-order change fail
    # here rather than silently selecting a different particle cell on hardware.
    quad_frames = pack["quads"]["frames"]
    for texture in range(256):
        for frame in range(256):
            scan_result = None
            for index, row in enumerate(quad_frames):
                if row["texture"] == texture:
                    if row["frame"] == frame:
                        scan_result = index
                        break
                    if row["frame"] > frame:
                        break
                    scan_result = index
                elif row["texture"] > texture:
                    break

            indexed_result = None
            index = quad_first_row[texture]
            if index != 0xff:
                while index < len(quad_frames):
                    row = quad_frames[index]
                    if row["texture"] != texture:
                        break
                    if row["frame"] == frame:
                        indexed_result = index
                        break
                    if row["frame"] > frame:
                        break
                    indexed_result = index
                    index += 1
            if indexed_result != scan_result:
                raise SystemExit(
                    "quad first-row lookup diverged from sorted scan: "
                    f"texture={texture} frame={frame} "
                    f"scan={scan_result} indexed={indexed_result}"
                )
    quad_first_rows = "\n".join(
        "    " + ", ".join(f"0x{value:02x}u" for value in
                           quad_first_row[index:index + 16]) + ","
        for index in range(0, len(quad_first_row), 16)
    )
    pupupu_offset_rows = "\n".join(
        "    " + ", ".join(f"0x{value:08x}u"
                           for value in pack["pupupu"]["offsets"][index:index + 6]) + ","
        for index in range(0, len(pack["pupupu"]["offsets"]), 6)
    )
    pupupu_texture_rows = "\n".join(
        f"    {{ {row[0]:3d}, {row[1]:3d}, {row[2]:3d} }}, /* texture {index} */"
        for index, row in enumerate(pack["pupupu"]["texture_rows"])
    )
    ness_offset_rows = "\n".join(
        "    " + ", ".join(f"0x{value:08x}u"
                           for value in pack["ness"]["offsets"][index:index + 6]) + ","
        for index in range(0, len(pack["ness"]["offsets"]), 6)
    )
    ness_texture_rows = "\n".join(
        f"    {row[0]:3d}, {row[1]:3d}, {row[2]:3d}, /* texture {index} */"
        for index, row in enumerate(pack["ness"]["texture_rows"])
    )
    yoshi_offset_rows = "\n".join(
        "    " + ", ".join(f"0x{value:08x}u"
                           for value in pack["yoshi"]["offsets"][index:index + 6]) + ","
        for index in range(0, len(pack["yoshi"]["offsets"]), 6)
    )
    yoshi_texture_rows = "\n".join(
        f"    {row[0]:3d}, {row[1]:3d}, {row[2]:3d}, /* texture {index} */"
        for index, row in enumerate(pack["yoshi"]["texture_rows"])
    )
    kirby_offset_rows = "\n".join(
        "    " + ", ".join(f"0x{value:08x}u"
                           for value in pack["kirby"]["offsets"][index:index + 6]) + ","
        for index in range(0, len(pack["kirby"]["offsets"]), 6)
    )
    kirby_texture_rows = "\n".join(
        f"    {row[0]:3d}, {row[1]:3d}, {row[2]:3d}, /* texture {index} */"
        for index, row in enumerate(pack["kirby"]["texture_rows"])
    )
    item_offset_rows = "\n".join(
        "    " + ", ".join(f"0x{value:08x}u"
                           for value in pack["item"]["offsets"][index:index + 6]) + ","
        for index in range(0, len(pack["item"]["offsets"]), 6)
    )
    item_texture_rows = "\n".join(
        f"    {row[0]:3d}, {row[1]:3d}, {row[2]:3d}, /* texture {index} */"
        for index, row in enumerate(pack["item"]["texture_rows"])
    )
    # P2-4 Yoster vapor bank. Literals, not header macros: the generated header
    # is owned by another agent this cycle, so this section carries its own
    # counts (pinned by the SHA-checked O2R banks above; a source change fails
    # the bake loudly rather than drifting a hand-kept number). Python-gated so
    # the default .inc is byte-identical to the old one, and C-guarded so a
    # flag-on .inc left in a switched worktree cannot leak into a flag-off link.
    if pack["yoster"] is not None:
        yoster = pack["yoster"]
        yoster_offset_rows = "\n".join(
            "    " + ", ".join(f"0x{value:08x}u"
                               for value in yoster["offsets"][index:index + 6]) + ","
            for index in range(0, len(yoster["offsets"]), 6)
        )
        yoster_texture_rows = "\n".join(
            f"    {row[0]:3d}, {row[1]:3d}, {row[2]:3d}, /* texture {index} */"
            for index, row in enumerate(yoster["texture_rows"])
        )
        yoster_inc_section = f"""#if NDS_STAGE_YOSTER
/* Yoster Island's cloud-vapor bank (decomp gr/grcommon/gryoster.c,
 * grYosterCloudVaporMakeEffect names script 0). Same big-endian-in-place
 * contract as the two banks above. Quad rows for this bank live in
 * gNdsParticleQuadFrames at 192 + texture id. */
#define NDS_YOSTER_SCRIPT_COUNT {len(yoster["scripts"])}u
#define NDS_YOSTER_SCRIPT_BANK_BYTES {len(yoster["script_payload"])}u
#define NDS_YOSTER_TEXTURE_COUNT {len(yoster["textures"])}u
#define NDS_PARTICLE_QUAD_YOSTER_STRIDE {YOSTER_QUAD_TEXTURE_STRIDE}u

const u32 gNdsYosterScriptOffsets[NDS_YOSTER_SCRIPT_COUNT] = {{
{yoster_offset_rows}
}};

const u32 gNdsYosterScriptBankBytes = NDS_YOSTER_SCRIPT_BANK_BYTES;

const u8 gNdsYosterTextureDims[NDS_YOSTER_TEXTURE_COUNT * 3] = {{
{yoster_texture_rows}
}};

u8 gNdsYosterScriptBank[NDS_YOSTER_SCRIPT_BANK_BYTES]
    __attribute__((aligned(4))) = {{
{_hex_rows(yoster["script_payload"])}
}};
#endif"""
    else:
        # Empty so the default .inc stays byte-identical to the old one.
        yoster_inc_section = ""
    shield = pack["shield"]["texels"]
    shield_rows = "\n".join(
        "    " + ", ".join(f"0x{value:02x}u" for value in shield[index:index + 12]) + ","
        for index in range(0, len(shield), 12)
    )
    shield_palette_rows = "\n".join(
        "    {\n"
        + "\n".join(
            "        " + ", ".join(f"0x{entry:04x}u"
                                   for entry in ramp[index:index + 8]) + ","
            for index in range(0, len(ramp), 8))
        + "\n    },"
        for ramp in pack["shield"]["palettes"]
    )
    fireball = pack["fireball"]["texels"]
    fireball_rows = "\n".join(
        "    " + ", ".join(f"0x{value:02x}u"
                           for value in fireball[index:index + 12]) + ","
        for index in range(0, len(fireball), 12)
    )
    fireball_palette_rows = "\n".join(
        "    {\n"
        + "\n".join(
            "        " + ", ".join(f"0x{entry:04x}u"
                                   for entry in ramp[index:index + 8]) + ","
            for index in range(0, len(ramp), 8))
        + "\n    },"
        for ramp in pack["fireball"]["palettes"]
    )
    return f"""/* Generated by scripts/generate_nds_particle_banks.py. */
/* efcommon source SHA256-lo 0x{pack["source_checksum"]:08x}, table 0x{pack["table_checksum"]:08x}. */

#include <nds/generated/nds_particle_banks.generated.h>

const u32 gNdsParticleScriptBankBytes = NDS_PARTICLE_SCRIPT_BANK_BYTES;
const u32 gNdsParticleTextureCount = NDS_PARTICLE_TEXTURE_COUNT;

const u32 gNdsParticleScriptOffsets[NDS_PARTICLE_SCRIPT_COUNT] = {{
{offset_rows}
}};

const NDSParticleTexture gNdsParticleTextures[NDS_PARTICLE_TEXTURE_COUNT] = {{
{texture_rows}
}};

const u8 gNdsParticleTextureFrames[NDS_PARTICLE_TEXTURE_COUNT] = {{
{frame_rows}
}};

/* Ordered by (SOURCE texture id, frame); the admission that built it was by
 * size and the layout by first-fit-decreasing over an occupancy bitmap, so
 * neither order survives here. A texture with NO row here draws nothing at all
 * -- ndsParticleQuadFrameFor returns NULL and the caller takes the `continue`
 * that emits zero pixels -- so this table IS the coverage contract. */
const NDSParticleQuadFrame
    gNdsParticleQuadFrames[NDS_PARTICLE_QUAD_FRAME_COUNT] = {{
{quad_rows}
}};

/* First row for each u8 texture key in the sorted frame table above. The
 * runtime still performs the exact nearest-earlier-frame walk; it merely starts
 * at this texture's first row instead of rescanning preceding textures. */
const u8 gNdsParticleQuadFirstRow[NDS_PARTICLE_QUAD_FIRST_ROW_COUNT] = {{
{quad_first_rows}
}};

/* Paletted texels for the shield, alpha in the high bits and palette index in
 * the low ones; NDS_SHIELD_TEX_A3I5 says how the byte splits. NOT on the quad
 * sheet: the shield's combiner needs a per-texel colour ramp and the sheet
 * stores one shared white. The palette is per-player and built at match load,
 * so these texels are player-independent. */
const u8 gNdsShieldTexels[NDS_SHIELD_TEX_BYTES] = {{
{shield_rows}
}};

/* One BGR555 ramp per dEFManagerShieldColors entry, `(PRIM - ENV) * i/(N-1) +
 * ENV` -- the shield combiner's cycle 0 evaluated at every intensity a texel
 * index can name. Baked so the DS computes nothing at all for this texture. */
const u16 gNdsShieldPalettes[NDS_SHIELD_PALETTE_COUNT]
                            [NDS_SHIELD_TEX_PALETTE_ENTRIES] = {{
{shield_palette_rows}
}};

/* The fireball's CI4 texels with each byte's nibbles swapped, and NOTHING
 * else: N64 CI4 puts the leftmost texel in the high nibble, the DS puts it in
 * the low one. Format, depth and palette semantics are identical, so this is
 * the one baked asset in this file that loses no precision anywhere. */
const u8 gNdsFireballTexels[NDS_FIREBALL_TEX_BYTES] = {{
{fireball_rows}
}};

/* The source TLUTs with the 5-bit fields moved from RGBA5551 to BGR555. Entry
 * 0 is transparent by COLOR0_TRANSPARENT rather than by an alpha bit; the
 * generator asserts the source agrees. Index 0 is Mario, 1 is Luigi. */
const u16 gNdsFireballPalettes[NDS_FIREBALL_PALETTE_COUNT]
                              [NDS_FIREBALL_TEX_PALETTE_ENTRIES] = {{
{fireball_palette_rows}
}};

u8 gNdsParticleScriptBank[NDS_PARTICLE_SCRIPT_BANK_BYTES]
    __attribute__((aligned(4))) = {{
{_hex_rows(pack["script_payload"])}
}};

/* Dream Land's bank. Same big-endian-in-place contract as the common one
 * above, and non-const for the same reason. */
const u32 gNdsPupupuScriptBankBytes = NDS_PUPUPU_SCRIPT_BANK_BYTES;

const u32 gNdsPupupuScriptOffsets[NDS_PUPUPU_SCRIPT_COUNT] = {{
{pupupu_offset_rows}
}};

const NDSPupupuTexture gNdsPupupuTextures[NDS_PUPUPU_TEXTURE_COUNT] = {{
{pupupu_texture_rows}
}};

u8 gNdsPupupuScriptBank[NDS_PUPUPU_SCRIPT_BANK_BYTES]
    __attribute__((aligned(4))) = {{
{_hex_rows(pack["pupupu"]["script_payload"])}
}};

/* Ness's PK Fire particle bank. Same mutable, normalize-once source-bytecode
 * contract as the banks above; quad rows live at 160 + source texture id. */
const u32 gNdsNessScriptOffsets[NDS_NESS_SCRIPT_COUNT] = {{
{ness_offset_rows}
}};

const u8 gNdsNessTextureDims[NDS_NESS_TEXTURE_COUNT * 3] = {{
{ness_texture_rows}
}};

u8 gNdsNessScriptBank[NDS_NESS_SCRIPT_BANK_BYTES]
    __attribute__((aligned(4))) = {{
{_hex_rows(pack["ness"]["script_payload"])}
}};

/* Yoshi's egg-explosion bank. Same mutable, normalize-once source-bytecode
 * contract as Ness's above; quad rows at 176 + texture id. */
const u32 gNdsYoshiScriptOffsets[NDS_YOSHI_SCRIPT_COUNT] = {{
{yoshi_offset_rows}
}};

const u8 gNdsYoshiTextureDims[NDS_YOSHI_TEXTURE_COUNT * 3] = {{
{yoshi_texture_rows}
}};

u8 gNdsYoshiScriptBank[NDS_YOSHI_SCRIPT_BANK_BYTES]
    __attribute__((aligned(4))) = {{
{_hex_rows(pack["yoshi"]["script_payload"])}
}};

/* Kirby's inhale-wind bank. Same contract; quad rows at 208 + texture id. */
const u32 gNdsKirbyScriptOffsets[NDS_KIRBY_SCRIPT_COUNT] = {{
{kirby_offset_rows}
}};

const u8 gNdsKirbyTextureDims[NDS_KIRBY_TEXTURE_COUNT * 3] = {{
{kirby_texture_rows}
}};

u8 gNdsKirbyScriptBank[NDS_KIRBY_SCRIPT_BANK_BYTES]
    __attribute__((aligned(4))) = {{
{_hex_rows(pack["kirby"]["script_payload"])}
}};

/* The item bank. Same big-endian-in-place contract as the banks above, and
 * non-const for the same reason. Quad rows for this bank live in
 * gNdsParticleQuadFrames at 224 + texture id (see ITEM_QUAD_TEXTURE_STRIDE).
 * Always emitted: the cells cost 512 bytes of the 896-byte residual. */
const u32 gNdsItemScriptBankBytes = NDS_ITEM_SCRIPT_BANK_BYTES;

const u32 gNdsItemScriptOffsets[NDS_ITEM_SCRIPT_COUNT] = {{
{item_offset_rows}
}};

const u8 gNdsItemTextureDims[NDS_ITEM_TEXTURE_COUNT * 3] = {{
{item_texture_rows}
}};

u8 gNdsItemScriptBank[NDS_ITEM_SCRIPT_BANK_BYTES]
    __attribute__((aligned(4))) = {{
{_hex_rows(pack["item"]["script_payload"])}
}};
{yoster_inc_section}
{render_hyrule_inc(pack['hyrule'])}
/* The {pack["asset_bytes"]}-byte texel and palette blocks are NOT here. They ship as
 * NDS_PARTICLE_TEXTURE_ASSET_PATH because linked .rodata is taken out of the
 * boot-time taskman arena search one-for-one, and this pack is large enough to
 * push that search past its 0x130000 floor. */
"""


def render_report(pack: dict) -> dict:
    reach = pack["reach"]
    estimate_total = (ESTIMATE["texture_bytes"] + ESTIMATE["script_bank_bytes"])
    report = {
        "source": {
            "script_bank": SCRIPT_BANK[0], "script_bank_sha256": SCRIPT_BANK[1],
            "texture_bank": TEXTURE_BANK[0],
            "texture_bank_sha256": TEXTURE_BANK[1],
            "script_bank_bytes": len(pack["script_payload"]),
            "script_count": len(pack["scripts"]),
            "texture_count": len(pack["textures"]),
        },
        "reach": {
            "p1_seams": reach["seams"],
            # A seam with no seed script reaches the display-list effect path
            # (efManagerMakeEffect*) rather than the particle bank, so packing
            # the bank cannot change what it draws.
            "p1_seams_without_bank_scripts": sorted(
                set(reach["seams"])
                - {seam for names in reach["seeds"].values() for seam in names}
            ),
            "seam_helpers": reach["seam_helpers"],
            "seed_scripts": {str(sid): names
                             for sid, names in sorted(reach["seeds"].items())},
            "reachable_scripts": reach["reachable"],
            "spawn_edges": {str(parent): children for parent, children
                            in sorted(reach["spawn_edges"].items())},
            "packed_textures": pack["packed_texture_ids"],
        },
        "bytes": {
            "source_texture_bytes": pack["source_texture_bytes"],
            "ds_texture_bytes": pack["packed_texture_bytes"],
            "ds_texture_data_bytes": len(pack["texture_data"]),
            "ds_palette_bytes": 2 * len(pack["palette_data"]),
            "script_bank_bytes": len(pack["script_payload"]),
            "payload_bytes": pack["payload_bytes"],
            "index_table_bytes": pack["table_bytes"],
            "pack_bytes": pack["pack_bytes"],
            "asset_bytes": pack["asset_bytes"],
            "linked_bytes": pack["linked_bytes"],
            "arena_headroom_bytes": ESTIMATE["arena_headroom_bytes"],
            "spare_bytes": (ESTIMATE["arena_headroom_bytes"]
                            - pack["linked_bytes"]),
            "estimate_2026_07_27_bytes": estimate_total,
            "estimate_2026_07_27_scripts": ESTIMATE["scripts"],
            "estimate_2026_07_27_textures": ESTIMATE["textures"],
        },
        # The draw path's own payload. `quad_excluded` is the point of this
        # block: a texture that is not here draws nothing, so a BUGS.md row
        # that needs one back reads this list rather than guessing at the
        # budget. The honest fix for the big entries is halving 64x64x10, not
        # raising 65,536.
        "quads": {
            "budget_bytes": pack["quads"]["budget_bytes"],
            "atlas_bytes": pack["quads"]["atlas_bytes"],
            # Reported so check-nds-particle-banks.ps1 can DERIVE the asset
            # size instead of carrying its own copy of the entry count -- that
            # copy is what had to be retyped when the sheet went A5I3 to A3I5.
            "palette_entries": pack["quads"]["palette_entries"],
            # ONE TABLE PER SHEET since 2026-08-14. `palette_entries` is the
            # per-sheet stride and `palette_sheet_entries` is what each sheet's
            # k-means actually settled on, so a checker can see that sheet 0 --
            # two 64x64 cells and nothing else -- needs only a handful and is
            # padded, without that padding being mistaken for a dropped colour.
            "palette_stride_bytes": pack["quads"]["palette_stride_bytes"],
            "palette_bytes": pack["quads"]["palette_bytes"],
            "palette_sheet_entries": pack["quads"]["palette_sheet_entries"],
            "atlas_width": pack["quads"]["width"],
            "atlas_height": pack["quads"]["height"],
            # Reported for the same reason as palette_entries: the checker
            # derives the payload size from sheets x sheet_bytes + palette
            # rather than pinning a total that changes whenever coverage does.
            "sheets": pack["quads"]["sheets"],
            # P8 loop V: the sheets uploaded at battle prepare, and after them
            # the animation sheets with the frames each texture's base cells
            # lack (uploaded after the countdown).
            "base_sheets": pack["quads"]["base_sheets"],
            "animation_sheets": pack["quads"]["animation_sheets"],
            "soft_sheets": pack["quads"]["soft_sheets"],
            # The rows add_source_size_cells put in place of smaller cells'.
            "source_size_cells": pack["quads"]["source_size_cells"],
            "animation_frames": pack["quads"]["animation_frames"],
            "animation_texels": pack["quads"]["animation_texels"],
            "sheet_bytes": pack["quads"]["sheet_bytes"],
            "cell_cap": pack["quads"]["cell_cap"],
            "frame_count": len(pack["quads"]["frames"]),
            "frame_cap": pack["quads"]["frame_cap"],
            "bytes": pack["quads"]["bytes"],
            # Textures whose single cell holds a source frame other than 0.
            # Everything absent from here is frozen on frame 0 -- see
            # QUAD_HELD_FRAME and docs/BACKLOG.md.
            "held_frames": pack["quads"]["held_frames"],
            "admitted": [row["texture"] for row in pack["quads"]["admitted"]],
            "admitted_cells": [
                {"texture": row["texture"], "bytes": row["bytes"],
                 "width": row["width"], "height": row["height"],
                 "frames": row["frames"]}
                for row in pack["quads"]["admitted"]
            ],
            "excluded": [{"texture": row["texture"], "bytes": row["bytes"],
                          "width": row["width"], "height": row["height"],
                          "frames": row["frames"]}
                         for row in pack["quads"]["excluded"]],
        },
        "ness": {
            "script_bank": NESS_SCRIPT_BANK[0],
            "script_bank_sha256": NESS_SCRIPT_BANK[1],
            "texture_bank": NESS_TEXTURE_BANK[0],
            "texture_bank_sha256": NESS_TEXTURE_BANK[1],
            "script_bank_bytes": len(pack["ness"]["script_payload"]),
            "script_count": len(pack["ness"]["scripts"]),
            "texture_count": len(pack["ness"]["textures"]),
            "texture_rows": pack["ness"]["texture_rows"],
            "quad_stride": NESS_QUAD_TEXTURE_STRIDE,
        },
        **{label: {
            "script_bank": script_bank[0],
            "script_bank_sha256": script_bank[1],
            "texture_bank": texture_bank[0],
            "texture_bank_sha256": texture_bank[1],
            "script_bank_bytes": len(pack[label]["script_payload"]),
            "script_count": len(pack[label]["scripts"]),
            "texture_count": len(pack[label]["textures"]),
            "texture_rows": pack[label]["texture_rows"],
            "quad_stride": stride,
        } for label, script_bank, texture_bank, stride in (
            ("yoshi", YOSHI_SCRIPT_BANK, YOSHI_TEXTURE_BANK,
             YOSHI_QUAD_TEXTURE_STRIDE),
            ("kirby", KIRBY_SCRIPT_BANK, KIRBY_TEXTURE_BANK,
             KIRBY_QUAD_TEXTURE_STRIDE))},
        "whispy_native": {
            "asset_bytes": len(pack["whispy_native"]["payload"]),
            "source_sha256": pack["whispy_native"]["source_sha256"],
            "payload_sha256": pack["whispy_native"]["payload_sha256"],
            "textures": pack["whispy_native"]["textures"],
        },
        "hyrule": {
            "script_bytes": len(pack["hyrule"]["script_payload"]),
            "script_count": len(pack["hyrule"]["scripts"]),
            "linked_bytes": len(pack["hyrule"]["script_payload"]) +
                len(pack["hyrule"]["offsets"]) * 4 +
                len(pack["hyrule"]["textures"]) * 20,
            "asset_bytes": len(pack["hyrule"]["payload"]),
            "payload_sha256": hashlib.sha256(pack["hyrule"]["payload"]).hexdigest(),
            "textures": pack["hyrule"]["textures"],
        },
        "checksums": {
            "source_sha256_lo": f"0x{pack['source_checksum']:08x}",
            "table_sha256_lo": f"0x{pack['table_checksum']:08x}",
        },
        "textures": pack["report_rows"],
    }
    # Env-gated like the pack itself: the default report is the verified one.
    if pack["yoster"] is not None:
        yoster = pack["yoster"]
        report["yoster"] = {
            "script_bank": YOSTER_SCRIPT_BANK[0],
            "script_bank_sha256": YOSTER_SCRIPT_BANK[1],
            "texture_bank": YOSTER_TEXTURE_BANK[0],
            "texture_bank_sha256": YOSTER_TEXTURE_BANK[1],
            "script_bank_bytes": len(yoster["script_payload"]),
            "script_count": len(yoster["scripts"]),
            "texture_count": len(yoster["textures"]),
            "texture_rows": yoster["texture_rows"],
            "quad_stride": YOSTER_QUAD_TEXTURE_STRIDE,
            "quad_admitted": [
                row["texture"] for row in pack["quads"]["admitted"]
                if row["texture"] in
                {YOSTER_QUAD_TEXTURE_STRIDE + index
                 for index in range(len(yoster["textures"]))}
            ],
        }
    item = pack["item"]
    report["item"] = {
        "script_bank": ITMANAGER_SCRIPT_BANK[0],
        "script_bank_sha256": ITMANAGER_SCRIPT_BANK[1],
        "texture_bank": ITMANAGER_TEXTURE_BANK[0],
        "texture_bank_sha256": ITMANAGER_TEXTURE_BANK[1],
        "script_bank_bytes": len(item["script_payload"]),
        "script_count": len(item["scripts"]),
        "texture_count": len(item["textures"]),
        "texture_rows": item["texture_rows"],
        "quad_stride": ITEM_QUAD_TEXTURE_STRIDE,
        "quad_admitted": [
            row["texture"] for row in pack["quads"]["admitted"]
            if row["texture"] in
            {ITEM_QUAD_TEXTURE_STRIDE + index
             for index in range(len(item["textures"]))}
        ],
    }
    return report


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo-root", type=Path,
                        default=Path(__file__).resolve().parents[1])
    parser.add_argument("--out-header", type=Path, default=DEFAULT_HEADER)
    parser.add_argument("--out-inc", type=Path, default=DEFAULT_INC)
    parser.add_argument("--out-json", type=Path, default=DEFAULT_REPORT)
    parser.add_argument("--out-texture-asset", type=Path,
                        default=DEFAULT_TEXTURE_ASSET)
    parser.add_argument("--out-quad-asset", type=Path,
                        default=DEFAULT_QUAD_ASSET)
    parser.add_argument("--out-whispy-native-asset", type=Path,
                        default=DEFAULT_WHISPY_NATIVE_ASSET)
    parser.add_argument("--out-hyrule-native-asset", type=Path,
                        default=DEFAULT_HYRULE_NATIVE_ASSET)
    parser.add_argument("--check", action="store_true",
                        help="rebuild in memory and compare existing outputs")
    args = parser.parse_args()
    repo_root = args.repo_root.resolve()
    outputs = []
    for path in (args.out_header, args.out_inc, args.out_json,
                 args.out_texture_asset, args.out_quad_asset,
                 args.out_whispy_native_asset, args.out_hyrule_native_asset):
        outputs.append(path if path.is_absolute() else repo_root / path)
    header_path, inc_path, json_path, asset_path, quad_path, whispy_path, hyrule_path = outputs

    pack = build_pack(repo_root)
    header = render_header(pack).encode("ascii")
    inc = render_inc(pack).encode("ascii")
    report = (json.dumps(render_report(pack), indent=2, sort_keys=True)
              + "\n").encode("ascii")

    if args.check:
        # The header and the report are committed, so they must always match.
        # The .inc is a build product under the gitignored src/nds/generated/
        # and the texture payload one under the gitignored assets/, so absence
        # means "not built yet" rather than "drifted".
        stale = [str(path) for path, wanted
                 in ((header_path, header), (json_path, report))
                 if not path.is_file() or path.read_bytes() != wanted]
        for path, wanted in ((inc_path, inc),
                             (asset_path, pack["texture_asset"]),
                             (quad_path, pack["quads"]["payload"]),
                             (whispy_path,
                              pack["whispy_native"]["payload"]),
                             (hyrule_path, pack["hyrule"]["payload"])):
            if path.is_file() and path.read_bytes() != wanted:
                stale.append(str(path))
        if stale:
            print("stale particle bank pack: " + ", ".join(stale),
                  file=sys.stderr)
            return 1
    else:
        for path, wanted in ((header_path, header), (inc_path, inc),
                             (json_path, report),
                             (asset_path, pack["texture_asset"]),
                             (quad_path, pack["quads"]["payload"]),
                             (whispy_path,
                              pack["whispy_native"]["payload"]),
                             (hyrule_path, pack["hyrule"]["payload"])):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(wanted)

    print(f"NDS_PARTICLE_BANKS=PASS "
          f"scripts={len(pack['reach']['reachable'])}/{len(pack['scripts'])} "
          f"textures={len(pack['packed_texture_ids'])}/{len(pack['textures'])} "
          f"tex_n64={pack['source_texture_bytes']} "
          f"tex_ds={pack['packed_texture_bytes']} "
          f"pack={pack['pack_bytes']} "
          f"linked={pack['linked_bytes']} "
          f"asset={pack['asset_bytes']} "
          f"atlas={pack['quads']['width']}x{pack['quads']['height']}"
          f"x{pack['quads']['sheets']} "
          f"quads={len(pack['quads']['admitted'])}/"
          f"{len(pack['quads']['admitted']) + len(pack['quads']['excluded'])}"
          f" {len(pack['quads']['frames'])}frames "
          f"cap={pack['quads']['frame_cap']} "
          f"cell={pack['quads']['cell_cap']} "
          f"whispy_native={len(pack['whispy_native']['payload'])} "
          f"headroom={ESTIMATE['arena_headroom_bytes']} "
          f"spare={ESTIMATE['arena_headroom_bytes'] - pack['linked_bytes']} "
          f"source=0x{pack['source_checksum']:08x} "
          f"table=0x{pack['table_checksum']:08x}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
