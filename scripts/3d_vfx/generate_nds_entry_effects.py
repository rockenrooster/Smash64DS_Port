#!/usr/bin/env python3
"""Bake landed fighter entry props, selected gameplay effects, ordinary
shields, Fox reflector, catch swirl, ordinary VS KO blast, and shield-break
shard packets.

The source BattleShip DObj animation remains authoritative at runtime; only the
immutable model/display-list/texture work is moved offline.  The generated
packet contains already-decoded triangle corners, already-resolved texture
images, and DS-native PAL16/A5I3 texture payloads.  Runtime rendering therefore
does not parse an N64 display list or convert an N64 texture for these entry
effects.  Shield/reflector live transforms, per-player prim/env, and XLU
depth/alpha stay runtime-owned; the packet keeps only immutable Gfx plus
per-group write masks telling runtime which baked words the source list
actually wrote.  A compiler default 0xFFFFFFFF is an unwritten default, never
an inheritance sentinel: runtime merges (incoming & ~mask) | (baked & mask)
and takes incoming colors only when their write bit is clear.
"""

from __future__ import annotations

import copy
import struct
import sys
from dataclasses import dataclass, replace
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))

import generate_battle_static_textures as static
import generate_battle_texture_census as census


OUTPUT = ROOT / "src/nds/nds_entry_effects.generated.inc"

MARIO = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/MarioSpecial2"),
    "42fabaea5d9d93b35f43c531601a477ecd85621cc72afa240df8ab582589d266",
    356,
)
FOX = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/FoxSpecial3"),
    "b928c17ea613e047bfa2e9a554456322153e410a80ecb7ec811b5ff96fb651e4",
    161,
)
DONKEY = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/DonkeySpecial2"),
    "5c8213669a9373ae999a6dc799908736fde84bb7a8fee553a1128232b2ac1094",
    355,
)
SAMUS = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/SamusSpecial2"),
    "46a0bcc0beb839c08c44e3a43569fbbe62a72d8c17ad90729e1762e7cf010503",
    349,
)
CAPTAIN = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/CaptainSpecial2"),
    "6cb72c3f7c0a161d30572c773c2316e18479c4e6bce182cd0d0777721e6d1f3c",
    350,
)
CAPTAIN_SPECIAL3 = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/CaptainSpecial3"),
    "d79b23c7ca0f6262c7481651ea9d4986acc0e7488f53fc29893f29ad6d555e33",
    333,
)
LINK_SPECIAL2 = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/LinkSpecial2"),
    "3decd2670e012cffb135b47b4caabf66db1b90fd637f45408a3e8641f1ea31f1",
    353,
)
LINK_SPECIAL3 = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/LinkSpecial3"),
    "3d3224bd445090f8f4cf52937d2b0ea7a2740656aba63826a9d396b4599e18fb",
    325,
)
LINK_MODEL = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/LinkModel"),
    "93c9ee108c0e8f1680c35d8d11ec980891850cadcac5eed5bd731c43e85f163e",
    324,
)
EXTERN109 = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_extern_data/ExternDataBank109"),
    "7670e2e1cd8bd02c895c18e028e57455323a81ee58567312f7f947be38c2f9b7",
    109,
)
SHIELD = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_common/FTManagerCommon"),
    "b849bc19eb5c1a347df276792302c43ceae7a84e279104803d69cba90b96d266",
    163,
)
REFLECTOR = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/FoxSpecial2"),
    "0d7c355c869c993f8476d3a7cd9a4fb75d04aba1c1c46e1f7822da53efbb1bfe",
    346,
)
CATCH = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_effects/EFCommonEffects2"),
    "bcdcb4c90323f5ddbfc1e24813382f4c7cb974437328bb5b2225ca4b3089a88a",
    84,
)
MBALLRAYS = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_effects/EFCommonEffects3"),
    "f0310bc543527d5099f52b513f8a0f4c72a5a5ea3d124a00a487309de63242d1",
    85,
    143,
    0,
)
KIRBY_SPECIAL2 = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/KirbySpecial2"),
    "170aa45c1fb013717928f18d0fd51830a087ed48112bcfdc8e7eb3c8c1efc885",
    348,
)
KIRBY_MODEL = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/KirbyModel"),
    "f25adca3c25b36d5c65bd00c4e0a5973d9e1c4519f8eab67ad2b3008a55ea9cc",
    328,
)
YOSHI_MODEL = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_fighters_main/YoshiModel"),
    "e2654cbdc969a473de1e78fa392211a4f465657a7c16ffc93e6bb2b073d4b04c",
    338,
)
CRATE_PIECE = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_extern_data/MiscData086"),
    "96e987d81b24497ad0c314372edb79f123016b59187b5f94b57b73e4bb122c04",
    86,
)
BOMB_PIECE = census.InputSpec(
    Path("decomp/BattleShip-main/BattleShip_o2r/reloc_extern_data/MiscData162"),
    "361173fa9420fbfee4c344f9ddce12fce05c94a9746063520779f20dc60614fd",
    162,
)

MARIO_ROOTS = (0x03C0, 0x04C0)
FOX_ROOTS = (0x1FA0, 0x2920, 0x29D0, 0x29F0, 0x2A20, 0x2868, 0x2A50, 0x2B00)
DONKEY_ROOTS = (0x0620,)
# dSamusSpecial2_EntryPointDObjDesc's one drawable child owns a DObjDLLink:
# link 0 is the main door at 0x0930 and link 1 its post-pass at 0x0AD0.  The
# live DObj/AnimJoint remains source-owned; these are only its immutable Gfx.
SAMUS_ROOTS = (0x0930, 0x0AD0)
# Samus's Catch grapple glow is a separate source effect in the same
# SamusSpecial2 file. Its immutable list gets G_SETTIMG from the live segment-E
# material branch, while the list itself owns tile/load/combine/geometry. Bake
# the geometry and both possible source IA8 frames offline; runtime keeps the
# looping MatAnim TEXID and selects the matching prepared DS texture.
SAMUS_GRAPPLE_ROOTS = (0x02E0,)
SAMUS_GRAPPLE_TEXTURE_OFFSETS = (0x0110, 0x0008)  # MObj sprites[0], sprites[1]
# dCaptainSpecial2_EntryCar is a source-owned 13-node DObj tree. Ten nodes
# carry DObjDLLinks; these are the exact immutable Gfx roots those links submit.
# BattleShip's 0x6200/0x6518/0x6598 AnimJoints continue to own every live DObj
# transform, car movement, and wheel/part animation at runtime.
CAPTAIN_ROOTS = (
    0x5690, 0x5C60, 0x5D20, 0x5D50, 0x5D80,
    0x5DB0, 0x5DE0, 0x5E10, 0x5E40, 0x5E70,
)
# Falcon Kick is a gameplay EFDesc in CaptainSpecial2, separate from the entry
# car above. Its one drawable child submits 0x0A30 through segment E slot 0.
# The live MObj flags are ALPHA|0x20|TEXTURE; MatAnim switches TEXID 0/1 while
# the root owns combine/blend/TLUT/geometry. Bake both CI4 frames and keep the
# source DObj/AnimJoint/MatAnimJoint plus current TEXID live at runtime.
FALCON_KICK_ROOTS = (0x0A30,)
FALCON_KICK_MOBJSUB_OFFSET = 0x0960
FALCON_KICK_EXPECTED_TEXTURE_OFFSETS = (0x04E0, 0x0058)
# Falcon Punch is the equivalent single-DObj owner in CaptainSpecial3. The root
# submits segment E slot 0 and MatAnim cycles TEXID 0/1/2. Its 0x50 + RotRpyR
# fighter-joint attachment remains source-owned; only immutable root work and
# the three source CI4 frames are prepared here.
FALCON_PUNCH_ROOTS = (0x0760,)
FALCON_PUNCH_MOBJSUB_OFFSET = 0x0690
FALCON_PUNCH_EXPECTED_TEXTURE_OFFSETS = (0x0490, 0x0288, 0x0080)
# Link's entry wave/beam and attached Spin Attack effect keep their live source
# DObjs/animation. Grounded Spin's collision weapon is NOT in LinkSpecial2:
# BattleShip llLinkMainSpinAttackWeaponAttributes (LinkMain+0x0C) resolves its
# DObjDesc/MObj/AnimJoint/MatAnimJoint into LinkModel, whose drawable child's
# DObjDLLink at 0x118F8 submits the immutable Gfx root at 0x11680.
LINK_ENTRY_ROOTS = (0x02D8, 0x0698)
# The wave's list loads its own green CI4 image (0x0030, TLUT 0x0008, 16x32)
# but leaves the render tile's size to its MObj's segment-E branch (MObjSub
# flag 0x20, unk0C x unk0E): 576x32, decomp relocData/353_LinkSpecial2.c. That
# clamp window is 36 of the tile's 16-texel S periods (masks 4) and holds the
# ring's whole S range (180-468 texels), so the RDP wraps the streaks around
# the ring (Compiler.unclamped_windows). Its MatAnim never moves the texture
# (TRAU/TRAV 0, SCAU/SCAV 1), so the size is constant.
LINK_ENTRY_WAVE_TEXTURE_SIZES = {LINK_ENTRY_ROOTS[0]: {0: (576, 32)}}
LINK_SPIN_EFFECT_ROOTS = (0x1100,)
LINK_SPECIAL2_ROOTS = LINK_ENTRY_ROOTS + LINK_SPIN_EFFECT_ROOTS
LINK_MODEL_SPIN_ROOTS = (0x11680,)
# Boomerang is a two-child source DObj tree in LinkSpecial3. Each child submits
# one wrapper root; the compiler follows their nested display-list calls.
LINK_SPECIAL3_ROOTS = (0x0458, 0x0580)
# Ordinary shield (decomp/src/ef/efmanager.c dEFManagerShieldEffectDesc: DL Link
# 15, file gFTManagerCommonFile, DObj llFTManagerCommonShieldDObjDesc, no
# MObj/AnimJoint/MatAnimJoint, render efManagerShieldProcDisplay). The drawable
# child owns DObjDLLink at 0x02F0 whose live link submits the immutable Gfx root
# at 0x0248 (21 Gfx, 0x0248..0x02F0). Live DObj/user_data transform, per-player
# prim/env (display sets prim white 0xC0 + env player color 0xC0 each frame),
# and XLU depth/alpha stay runtime-owned; the packet keeps only immutable Gfx
# plus write masks.  The list writes prim (constant white) and only OtherMode
# L bits 0..1, so its color mask is prim-only and env stays per-player.
SHIELD_ROOTS = (0x0248,)
# Fox reflector (dEFManagerFoxReflectorEffectDesc: DL Link 15, file
# gFTDataFoxSpecial2, DObj llFoxSpecial2ReflectorDObjDesc, no MObj/MatAnimJoint,
# AnimJoints Start/Loop/Hit/End, render gcDrawDObjTreeForGObj). The drawable
# child holds its immutable Gfx directly at 0x01B8 (31 Gfx, 0x01B8..0x02B0).
# Start/Loop/Hit/End AnimJoints own every live scale/translate; the list
# writes no prim/env (color mask 0) so both stay inherited from the battle
# display, and its OtherMode writes carry H/L bit masks for the merge.
REFLECTOR_ROOTS = (0x01B8,)
# Catch swirl (decomp/src/ef/efmanager.c dEFManagerCatchSwirlEffectDesc: flags
# 0x4|0x1, DL Link 18, file gEFManagerFiles[1] (EFCommonEffects2 asset 84),
# render gcDrawDObjTreeDLLinksForGObj, proc efManagerHaveStructProcUpdate).
# The scene graph is the 7-entry DObjDesc at 0x2760 (root, Y-rotation parent,
# four sprite quads, terminator id 18); each quad's DObjDLLink submits one
# immutable Gfx root below. The source MObj wrapper at 0x22b8 heads four live
# MObjs (one per quad) with AnimJoint and MatAnimJoint owning every live
# transform and the prim-color ramp; the packet keeps only immutable Gfx plus
# write masks and never bakes live MObj/animation state.
CATCH_ROOTS = (0x2500, 0x2588, 0x2610, 0x2698)
# Ordinary VS KO blast (decomp/src/ef/efmanager.c dEFManagerDeadExplodeEffectDesc:
# EFFECT_FLAG_SPECIALLINK|0x4, DL Link 18, file gEFManagerFiles[1]
# (EFCommonEffects2 asset 84), render gcDrawDObjTreeDLLinksForGObj, proc
# efManagerHaveStructProcUpdate). The scene graph is the 5-entry DObjDesc at
# 0x53E8 (root, three explosion shards, terminator id 18); each shard's
# DObjDLLink (at 0x53B8/0x53C8/0x53D8) submits one immutable Gfx root below.
# 0x5218 is a 5-Gfx wrapper that sets the shared texture PRIM/ENV combine and
# calls the nested drawable 0x5240 (14 Gfx); 0x5240 is NOT a top-level root.
# The three roots draw in order sharing one RSP state: 0x52B0/0x5310 inherit
# the 0xFC309661/0x552EFF7F combine 0x5218 left behind, exactly as on hardware.
# Runtime owns every live color: efManagerDeadExplodeMakeEffect selects a
# per-player MatAnimJoint (DeadExplode1..4) and stamps per-player env colors
# with MOBJ_FLAG_ENVCOLOR on the child/sibling MObjs
# (dEFManagerDeadExplodeEnvColorChild*/Sibling*). The baked IA8->A5I3
# grayscale ramps preserve coverage/intensity only; they do NOT render those
# colors by themselves. Main owns the C runtime/admission and palette handling
# that modulates these texels with the live per-player env and MatAnim prim
# ramps. No I4 texels here; the CatchSwirl I4 gate below stays
# source-combine-specific and rejects anything it does not recognize.
KO_ROOTS = (0x5218, 0x52B0, 0x5310)
# Shield-break shards (decomp/src/ef/efmanager.c dEFManagerReflectBreakEffectDesc:
# flags 0x4|0x1, DL Link 18, file gEFManagerFiles[1] (EFCommonEffects2 asset
# 84), render gcDrawDObjTreeDLLinksForGObj, proc efManagerHaveStructProcUpdate).
# The scene graph is the 6-entry DObjDesc at 0x3398 (root, X-translation
# parent, three shard quads, terminator id 18); each quad's DObjDLLink (at
# 0x3368/0x3378/0x3388) submits one immutable Gfx root below, verified against
# the actual O2R relocation (DL_0x31D0/DL_0x3258/DL_0x32E0, 17 Gfx each). The
# source 3-MObj wrapper at 0x2F78 heads live MObjs with AnimJoint and
# MatAnimJoint owning every live transform plus the prim white->transparent
# ramp and the 0xACE0FF light-1 ramp; the packet bakes no colors at all
# (color mask 0) and never bakes live MObj/animation state. Same grayscale
# caveat as KO above: Main owns the runtime color work.
REFLECTBREAK_ROOTS = (0x31D0, 0x3258, 0x32E0)
# Poke Ball entry rays (decomp/src/ef/efmanager.c dEFManagerMBallRaysEffectDesc:
# flags 0x4, DL Link 10, file gEFManagerFiles[2] (EFCommonEffects3 asset 85),
# render gcDrawDObjTreeDLLinksForGObj, proc efManagerHaveStructProcUpdate).
# ftcommonentry.c:99 spawns it from ftCommonAppearUpdateEffects for Pikachu,
# Jigglypuff and their polygon kinds -- match entry and every respawn -- so it
# is live in an items-off VS match.  It is NOT Thunder Jolt or ball lightning;
# the working name in the handoff carried a wrong gloss.  The scene graph is
# the 5-entry DObjDesc at 0x0628 (root, x3 scale parent, two mirrored ray fans,
# terminator id 18); the two fans' DObjDLLinks at 0x0608/0x0618 submit these
# two immutable Gfx roots, so ONE effect offers TWO lists per drawn frame.
# Each fan carries TWO live MObjs (all four MObjSubs flags 0x0200 = PRIMCOLOR
# only) and the DL selects segment-E slots 1 then 0.  The MatAnimJoint at
# 0x0860 owns the whole live presentation: a PRIMCOLOR ramp FFFFFF80 ->
# FFFFFFFF -> FFFFFF00 over 50 ticks.  The combine's alpha mux is
# TEXEL0_A * PRIM_A, so that ramp IS the resolved polygon alpha and the fade is
# entirely runtime-owned; nothing is baked here but immutable Gfx.
MBALLRAYS_ROOTS = (0x0440, 0x0518)
# Item-get swirl (dEFManagerItemGetSwirlEffectDesc, EFCommonEffects3 asset 85):
# the green pickup swirl itMainSetFighterHold spawns at the fighter's item
# joint.  In a Link mirror it arrives through his Down-B, ftLinkSpecialLwMakeBomb
# -> itLinkBombMakeItem -> itMainSetFighterHold, which is why it unmasked behind
# the Bomb rather than being a second piece of the Bomb model.  ONE GObj offers
# FOUR display lists: the DObjDesc has a root, a transform parent and four
# drawable children whose DObjDLLinks at 0x3130/0x3140/0x3150/0x3160 resolve to
# these roots.  Each child carries one live PRIMCOLOR-only MObj; the AnimJoint
# and MatAnimJoint stay source-owned.
#
# Its `ll` symbols are literal offsets rather than relocation pointers --
# efManagerMakeEffect computes `addr = *effect_desc->file_head` and reads
# `addr + offset` (efmanager.c:1977-2014) -- so a relocation census alone would
# not have found this owner.
ITEM_GET_SWIRL_ROOTS = (0x2EF0, 0x2F80, 0x3010, 0x30A0)
# Kirby Final Cutter's four source effects all use KirbySpecial2 and no MObj or
# MatAnimJoint.  Draw is attached to fighter joint 17; Up/Down/Trail keep their
# source AnimJoints.  Preserve those live DObj attachments/transforms and bake
# only the exact immutable roots they submit.  Keep Draw first so its root
# ordinal remains stable for the focused acceptance witness that introduced
# this family; append the sibling effects after it.
# Yoshi's egg, and it is ONE root serving two owner-reported invisibilities.
# dEFManagerYoshiShieldEffectDesc (efmanager.c:490) and
# dEFManagerYoshiEggEscapeEffectDesc (:1375) name the SAME
# &llYoshiModelShieldDObjDesc, differing only in flags and their secondary
# matrix field, so the shield and the egg-hatching intro share this list.
#
# Both states hide Yoshi's whole body ON PURPOSE -- ftcommonguard1.c:391 /
# ftcommonguard2.c:23 and efmanager.c:5441 each call ftParamHideModelPartAll
# behind `fp->fkind == nFTKindYoshi` -- so with no owner for the egg nothing
# draws at all and Yoshi simply disappears. ftcommonguard1/2 are an if/else on
# fkind, which is why SHIELD_ROOTS above (FTManagerCommon, asset 163) never
# fires for him.
#
# 0xa860 is NOT a DObjDesc despite the field's name: decoding it as one yields
# depths in the billions. Its MObjSub/AnimJoint/MatAnimJoint are all 0x0, and
# for that shape the field holds the immutable Gfx directly -- the same as the
# Fox reflector above. 29 commands, 232 bytes, 1 VTX, 1 TRI, ENDDL-terminated.
# The decomp labels the field `// DObj Setup attributes offset (?)` for exactly
# this reason.
#
# efManagerYoshiShieldProcDisplay (efmanager.c:4147-4166) derives the env colour
# from fp->shield_health every frame. That fade stays runtime-owned, exactly as
# the ordinary shield's per-player env does; nothing about it is baked here.
YOSHI_EGG_ROOTS = (0xA860,)
# What a crate, a barrel and the Race's barrel bomb fly apart in: their makers
# (itbox.c itBoxContainerSmashMakeEffect, ittarubomb.c) hang the bare list on
# seven DObjs of one effect, without MObj or animation.
CRATE_PIECE_ROOTS = (0x68F0,)
BOMB_PIECE_ROOTS = (0x08A0,)
KIRBY_SPECIAL2_EFFECTS = (
    (0x27A0,),                          # Draw
    (0x0C70, 0x0CE0),                   # Trail
    (0x11B0, 0x1218, 0x1280),           # Up
    (0x2210, 0x2270, 0x22D0, 0x2330),   # Down
    # Kirby's entry: the warp star he rides in (dEFManagerKirbyEntryStarEffectDesc,
    # EntryStar DObjDesc 0x1DA8 -> this one list). Same shape as the cutter
    # roots -- no MObj, no MatAnimJoint, a source AnimJoint -- and appended last
    # so every earlier root ordinal stays where it was. Once KirbySpecial2's
    # slot stopped reading NULL the effect existed, and drew NO_PROGRAM.
    (0x1CF8,),
)
KIRBY_CUTTER_ROOTS = tuple(root for effect in KIRBY_SPECIAL2_EFFECTS for root in effect)
# Final Cutter's travelling weapon is a separate BattleShip owner from the ten
# KirbySpecial2 effect roots above. dWPKirbyCutterWeaponDesc resolves its
# KirbyMain+0x08 WPAttributes into KirbyModel's DObjDesc at 0x1D388. That tree
# submits two lists in source order; 0x1D238 establishes the shared texture/RSP
# state and draws the leading triangle, then 0x1D308 draws the textured wave.
KIRBY_CUTTER_WEAPON_ROOTS = (0x1D238, 0x1D308)

G_VTX = 0x01
G_MODIFYVTX = 0x02
G_TRI1 = 0x05
G_TRI2 = 0x06
G_TEXTURE = 0xD7
G_GEOMETRYMODE = 0xD9
G_MOVEWORD = 0xDB
G_DL = 0xDE
G_ENDDL = 0xDF
G_SETOTHERMODE_L = 0xE2
G_SETOTHERMODE_H = 0xE3
G_LOADTLUT = 0xF0
G_LOADBLOCK = 0xF3
G_SETTILE = 0xF5
G_SETPRIMCOLOR = 0xFA
G_SETENVCOLOR = 0xFB
G_SETCOMBINE = 0xFC
G_SETTIMG = 0xFD
G_SETTILESIZE = 0xF2

G_MWO_POINT_ST = 0x14
G_MOVEMEM = 0xDC
G_MW_NUMLIGHT = 0x02
G_MW_LIGHTCOL = 0x0A
G_MV_LIGHT = 0x0A
G_TX_DXT_ONE = 2048

FMT_RGBA = 0
FMT_CI = 2
FMT_IA = 3
FMT_I = 4
SIZ_4B = 0
SIZ_8B = 1
SIZ_16B = 2

TEX_NONE = 0xFF
MATERIAL_NONE = 0xFF
TEX_PAL16 = 0
TEX_A5I3 = 1
TEX_RGBA = 2
# Appended, never renumbered: the generated rows already encode 0/1/2.
TEX_A3I5 = 3

# Per-group color write bits, ORed from actual G_SETPRIMCOLOR/G_SETENVCOLOR
# commands.  Never infer inheritance from a color's value: an explicitly
# written white and an unwritten default are both 0xFFFFFFFF.
COLOR_WRITE_PRIM = 0x01
COLOR_WRITE_ENV = 0x02


@dataclass(frozen=True)
class Vertex:
    x: int
    y: int
    z: int
    s: int
    t: int
    r: int
    g: int
    b: int
    a: int


@dataclass(frozen=True)
class TextureKey:
    image_asset: int
    image_offset: int
    tlut_asset: int
    tlut_offset: int
    fmt: int
    size: int
    width: int
    height: int
    upload_width: int
    upload_height: int
    cms: int
    cmt: int
    masks: int
    maskt: int


@dataclass
class Texture:
    key: TextureKey
    ds_format: int
    texels: bytes
    palette: tuple[int, ...]


@dataclass(frozen=True)
class GroupState:
    root_index: int
    geometry_mode: int
    geometry_clear: int
    light_color_1: int
    light_color_2: int
    light_mask: int
    combine_w0: int
    combine_w1: int
    othermode_h: int
    othermode_l: int
    prim_color: int
    env_color: int
    # Cumulative write masks snapshotted with the values above: which color
    # words (COLOR_WRITE_* bits) and which OtherMode H/L bits the source list
    # had actually written when this group's triangles were submitted.
    color_write_mask: int
    othermode_h_mask: int
    othermode_l_mask: int
    texture_key: TextureKey | None
    texture_scale_s: int
    texture_scale_t: int
    texture_origin_s: int
    texture_origin_t: int
    texture_filter_offset: int
    material_slot: int


@dataclass
class Group:
    state: GroupState
    corners: list[Vertex]
    # Matrix that was current when each RSP vertex-cache slot was loaded.
    # Mario's 0x04c0 pipe body deliberately reuses six slots from the 0x03c0
    # rim after changing DObj/modelview; preserving only the raw vertex makes
    # those six corners get transformed a second time by the body matrix and
    # collapses the barrel into a short band.
    matrix_roots: list[int]


def decode_vertex(payload: bytes, offset: int) -> Vertex:
    x, y, z, _flag, s, t, r, g, b, a = struct.unpack_from(
        ">hhhHhhBBBB", payload, offset
    )
    return Vertex(x, y, z, s, t, r, g, b, a)


def triangle_indices(op: int, w0: int, w1: int) -> list[tuple[int, int, int]]:
    packed = [w0 & 0xFFFFFF]
    if op == G_TRI2:
        packed.append(w1 & 0xFFFFFF)
    return [
        (((word >> 16) & 0xFF) // 2, ((word >> 8) & 0xFF) // 2, (word & 0xFF) // 2)
        for word in packed
    ]


def apply_othermode(current: int, w0: int, w1: int) -> int:
    mask = othermode_write_mask(w0)
    return (current & ~mask) | (w1 & mask)


def othermode_write_mask(w0: int) -> int:
    """Bit mask of the OtherMode H/L word one G_SETOTHERMODE writes.

    An out-of-range command is rejected. The compiler ORs these masks to track
    exactly which baked bits runtime may take over the incoming display state.
    """
    bits = (w0 & 0xFF) + 1
    pos = (w0 >> 8) & 0xFF
    if bits > 32 or pos >= 32 or bits + pos > 32:
        raise ValueError(f"invalid entry OtherMode field {w0:#010x}")
    shift = 32 - pos - bits
    if bits == 32:
        return 0xFFFFFFFF
    return ((1 << bits) - 1) << shift


def source_ref(resource: census.O2RResource, command_offset: int, word: int) -> census.PointerRef:
    ref = resource.pointer_at(command_offset + 4)
    if ref is not None:
        return ref
    return census.PointerRef(resource.file_id, (word & 0xFFFF) * 4)


def source_mobjsub_texture_offsets(
        resource: census.O2RResource, table_offset: int,
        dobj_slots: int, texture_count: int) -> tuple[int, ...]:
    """Resolve TEXID images through the source MObjSub*** relocation graph."""
    material_lists = []
    for dobj_index in range(dobj_slots):
        slot = table_offset + dobj_index * 4
        ref = resource.pointer_at(slot)
        if ref is not None:
            if ref.asset_id != resource.file_id:
                raise SystemExit("Falcon MObjSub table crossed assets")
            material_lists.append(ref)
        elif census.checked_u32(resource.payload, slot, "Falcon MObjSub table") != 0:
            raise SystemExit("Falcon MObjSub table has an unresolved non-NULL pointer")
    if len(material_lists) != 1:
        raise SystemExit(
            f"Falcon MObjSub table at 0x{table_offset:x} has "
            f"{len(material_lists)} material lists, expected 1")

    material_list = material_lists[0]
    mobjsub = resource.pointer_at(material_list.offset)
    if mobjsub is None or mobjsub.asset_id != resource.file_id:
        raise SystemExit("Falcon material list did not resolve its source MObjSub")
    if (resource.pointer_at(material_list.offset + 4) is not None or
            census.checked_u32(resource.payload, material_list.offset + 4,
                               "Falcon material list terminator") != 0):
        raise SystemExit("Falcon material list is no longer a single MObjSub")

    sprites = resource.pointer_at(mobjsub.offset + 4)
    if sprites is None or sprites.asset_id != resource.file_id:
        raise SystemExit("Falcon MObjSub sprites array did not resolve in its source asset")
    images = []
    for texture_id in range(texture_count):
        image = resource.pointer_at(sprites.offset + texture_id * 4)
        if image is None or image.asset_id != resource.file_id:
            raise SystemExit(
                f"Falcon TEXID {texture_id} did not resolve to a source image")
        images.append(image.offset)
    return tuple(images)


def entry_source_bytes(fmt: int, size: int, texels: int) -> int:
    if fmt == FMT_RGBA and size == static.SIZ_32B:
        return texels * 4 if texels >= 0 else 0
    # static.source_bytes has no I lane; I4 packs two texels per byte exactly
    # like CI4. Nibble-packed sources read direct (no O2R lane xor); only
    # byte-granular IA sources xor. Keep the shared helper for the lanes it
    # owns and handle I4 locally so a future format stays a loud failure.
    if fmt == FMT_I:
        if size != SIZ_4B or texels < 0:
            return 0
        return (texels + 1) >> 1
    return static.source_bytes(fmt, size, texels)


def resolve_geometry_any(state: static.DisplayState):
    tile_index = state.texture_tile if state.texture_seen else static.RENDER_TILE
    tile = state.tiles[tile_index]
    if not tile.set_seen or not tile.size_seen:
        raise SystemExit("entry texture has incomplete render-tile state")
    load = static.active_load(state, tile)
    fmt = tile.format
    size = tile.size
    if fmt == FMT_CI and size != SIZ_4B:
        if state.tlut_count <= 16:
            size = SIZ_4B
        elif state.tlut_count <= 256 and size == SIZ_8B:
            # CI8: P4's Wolf gun (WOLF_WEAPON) is the one user; converted
            # locally below, never through the static CI4 lane.
            pass
        else:
            raise SystemExit("entry CI texture is no longer CI4")
    if (fmt, size) not in (
        (FMT_CI, SIZ_4B),
        (FMT_CI, SIZ_8B),
        (FMT_IA, SIZ_8B),
        (FMT_IA, SIZ_16B),
        (FMT_RGBA, SIZ_16B),
        (FMT_RGBA, static.SIZ_32B),
        (FMT_I, SIZ_4B),
    ):
        raise SystemExit(
            f"entry texture format escaped CI4/IA8/IA16/RGBA16/RGBA32/I4: {fmt}/{size}")

    loaded_bytes = load.load_texels * (4 if size == static.SIZ_32B else 2)
    width = tile.width
    height = tile.height
    if (
        width == 0
        or height == 0
        or width > static.MAX_TEXTURE_DIMENSION
        or height > static.MAX_TEXTURE_DIMENSION
        or entry_source_bytes(fmt, size, width * height) > loaded_bytes
    ):
        width = static.line_pixels(size, tile.line)
        if size == static.SIZ_32B:
            # A 32-bit tile splits each texel across TMEM's two banks (RG low,
            # BA high), so one qword of tile line holds four texels, not the
            # two its DRAM stride does. Kirby's entry star (line 4) is a 16x32
            # half star the tile mirrors in S; read as 8x64 it lost the mirror
            # and drew as a yellow column (owner r74: "we don't see the Star").
            width *= 2
        texels = load.load_texels * 2
        if size == SIZ_4B:
            texels *= 2
        elif size in (static.SIZ_16B, static.SIZ_32B):
            texels //= 2
        height = texels // width if width else 0
    if not (0 < width <= static.MAX_TEXTURE_DIMENSION and 0 < height <= static.MAX_TEXTURE_DIMENSION):
        raise SystemExit(f"invalid entry texture dimensions {width}x{height}")
    source_extent_width = width
    source_extent_height = height
    materialize_s = static.materializes_masked_clamp(
        tile.cms, tile.masks, source_extent_width, tile.width
    )
    materialize_t = static.materializes_masked_clamp(
        tile.cmt, tile.maskt, source_extent_height, tile.height
    )
    if materialize_s:
        width = tile.width
    if materialize_t:
        height = tile.height
    width = static.sampled_extent(tile.cms, tile.masks, tile.width, width)
    height = static.sampled_extent(tile.cmt, tile.maskt, tile.height, height)
    upload_width = static.next_pow2(width)
    upload_height = static.next_pow2(height)
    if upload_width > static.MAX_TEXTURE_DIMENSION or upload_height > static.MAX_TEXTURE_DIMENSION:
        raise SystemExit("entry texture cannot be padded")
    return (
        tile_index, tile, load, fmt, size, width, height,
        upload_width, upload_height, materialize_s, materialize_t,
        source_extent_width, source_extent_height,
    )


def texture_key(state: static.DisplayState) -> TextureKey:
    (
        _tile_index, tile, load, fmt, size, width, height,
        upload_width, upload_height, _materialize_s, _materialize_t,
        _source_extent_width, _source_extent_height,
    ) = resolve_geometry_any(state)
    tlut = state.tlut_image or census.PointerRef(0, 0)
    return TextureKey(
        load.image.asset_id, load.image.offset, tlut.asset_id, tlut.offset,
        fmt, size, width, height, upload_width, upload_height,
        sampled_mode(tile.cms, tile.masks, tile.width, width),
        sampled_mode(tile.cmt, tile.maskt, tile.height, height),
        tile.masks, tile.maskt,
    )


def sampled_mode(mode: int, mask: int, window: int, extent: int) -> int:
    """The tile clamps at its window's edge and repeats the mask's period before
    it. Where the texture holds one period of a wider window (one past 128
    texels, which no texture here repeats in itself), the DS has to repeat it:
    the stripes at the tail of the Blue Falcon are a window of 160 by 128 over
    32 by 32, and until 2026-12-25 the first period's edge was drawn on."""
    if mode & static.TX_CLAMP and 0 < mask < 31 and extent == 1 << mask and window > extent:
        return mode & ~static.TX_CLAMP
    return mode


def source_coords(state: static.DisplayState, x: int, y: int):
    (
        _tile_index, tile, load, _fmt, size, width, height,
        _upload_width, _upload_height, materialize_s, materialize_t,
        source_extent_width, _source_extent_height,
    ) = resolve_geometry_any(state)
    if load.load_kind == static.LOAD_KIND_TILE:
        origin_s = load.load_uls >> 2
        origin_t = load.load_ult >> 2
        source_width = load.image_width * 2 if size == SIZ_4B and load.image_size == static.SIZ_8B else load.image_width
    else:
        origin_s = 0
        origin_t = 0
        source_width = source_extent_width
        if load.load_dxt:
            qwords = (G_TX_DXT_ONE + load.load_dxt - 1) // load.load_dxt
            source_width = static.line_pixels(size, qwords)
    sx = static.masked_address(x, tile.cms, tile.masks) if materialize_s else x
    sy = static.masked_address(y, tile.cmt, tile.maskt) if materialize_t else y
    return origin_s + sx, origin_t + sy, source_width, width, height


def read_entry_ia8(image: census.O2RResource, image_offset: int, source_index: int) -> int:
    """Read one IA8 texel from an entry-effect O2R image plane.

    The O2R files consumed by this generator already store byte-granular IA8
    image planes in logical raster order.  Do not apply the runtime reloc
    resolver's 32-bit byte-lane xor here.  A host census over every IA8 plane
    emitted by this generator (Captain entry, Link entry/Spin, shield, KO,
    ReflectBreak, and MBallRays) makes identity the smoothest decode in every
    case; xor 1/2/3 introduces the characteristic four-texel scrambling.
    """
    physical = image_offset + source_index
    if physical < image_offset or physical >= len(image.payload):
        raise SystemExit("entry IA8 texel escaped source asset")
    return image.payload[physical]


def graded_texels(texels: list[tuple[int, int, int, int]]) -> tuple[bytes, tuple[int, ...]]:
    """RGBA of 8 bits each as A5I3: the DS's 32 alphas and the eight colours
    that serve the texels best, each weighted by its alpha. The glow around
    Kirby's star is a third of it; one bit of alpha cut it off until
    2026-12-25. (Of 255: 2.5 off the source on the average, A3I5 5.5, one bit
    39.)"""
    weights: dict[tuple[int, ...], int] = {}
    for r, g, b, a in texels:
        if a != 0:
            weights[r, g, b] = weights.get((r, g, b), 0) + a
    points = sorted(weights.items())

    def apart(p, q) -> float:
        return sum((x - y) ** 2 for x, y in zip(p, q))

    # Start from the colours farthest from each other, then settle them.
    centers = [max(points, key=lambda e: (e[1], e[0]))[0]] if points else [(0, 0, 0)]
    while len(centers) < min(8, len(points)):
        centers.append(max(points, key=lambda e: (min(apart(e[0], c) for c in centers) * e[1], e[0]))[0])
    for _ in range(40):
        sums = [[0, 0, 0, 0] for _ in centers]
        for color, weight in points:
            into = sums[min(range(len(centers)), key=lambda i: (apart(color, centers[i]), i))]
            for k in range(3):
                into[k] += color[k] * weight
            into[3] += weight
        settled = [(r / w, g / w, b / w) if w else c for (r, g, b, w), c in zip(sums, centers)]
        if settled == centers:
            break
        centers = settled
    five = [tuple(int(v * 31 / 255 + 0.5) for v in c) for c in centers]
    palette = tuple(r | (g << 5) | (b << 10) for r, g, b in five)
    index = {color: min(range(len(five)), key=lambda i: (apart([v * 31 / 255 for v in color], five[i]), i))
             for color in weights}
    packed = bytes((((a * 31 + 127) // 255) << 3) | index[r, g, b] if a else 0 for r, g, b, a in texels)
    return packed, palette + (0,) * (8 - len(palette))


def convert_texture(state: static.DisplayState, resources: dict[int, census.O2RResource]) -> Texture:
    (
        _tile_index, tile, load, fmt, size, width, height,
        upload_width, upload_height, materialize_s, materialize_t,
        _source_extent_width, _source_extent_height,
    ) = resolve_geometry_any(state)
    image = resources[load.image.asset_id]
    key = texture_key(state)

    if fmt == FMT_CI and size == SIZ_8B:
        # CI8, read as the CI4 lane reads its nibbles: index bytes in raster
        # order, big-endian RGBA5551 TLUT entries. Repacked to PAL16 when it
        # uses 16 colours or fewer, else kept as DS RGBA.
        if state.tlut_image is None or state.tlut_image.asset_id != load.image.asset_id:
            raise SystemExit("entry CI8 texture/TLUT crossed assets")
        canonical = bytearray(upload_width * upload_height * 2)
        for y in range(height):
            for x in range(width):
                sx, sy, source_width, _w, _h = source_coords(state, x, y)
                physical = load.image.offset + sy * source_width + sx
                if physical >= len(image.payload):
                    raise SystemExit("entry CI8 texel escaped source asset")
                ci = image.payload[physical]
                if ci >= state.tlut_count:
                    raise SystemExit(f"entry CI8 texel samples unloaded palette index {ci}")
                poff = state.tlut_image.offset + ci * 2
                if poff + 2 > len(image.payload):
                    raise SystemExit("entry CI8 TLUT entry escaped source asset")
                n64 = struct.unpack_from(">H", image.payload, poff)[0]
                struct.pack_into("<H", canonical, (y * upload_width + x) * 2,
                                 static.n64_rgba5551_to_ds(n64))
        ds_format, packed, palette = static.repack_paletted(bytes(canonical))
        if ds_format == static.DS_FORMAT_PAL16:
            palette = tuple(palette) + (0,) * (16 - len(palette))
            return Texture(key, TEX_PAL16, packed, palette)
        if ds_format == static.DS_FORMAT_RGBA:
            return Texture(key, TEX_RGBA, packed, ())
        raise SystemExit("entry CI8 texture converted to an unsupported DS format")

    if fmt == FMT_CI:
        if state.tlut_image is None or state.tlut_image.asset_id != load.image.asset_id:
            raise SystemExit("entry CI texture/TLUT crossed assets")
        # Fox reflector (FoxSpecial2 346) carries a partial TLUT: Lut3_0x0008
        # holds 8 RGBA16 entries but its DL LOADTLUT only covers the low
        # entries its 16x16 CI4 texels actually sample (indices 1..2). The
        # shared static converter requires a full 16-entry TLUT, so handle a
        # short TLUT locally: verify every sampled index is loaded, decode with
        # the loaded prefix, and pad unused palette slots with zero. This keeps
        # immutable texels exact without baking live state or truncating geometry.
        assert state.tlut_image is not None
        palette_base = tile.palette * 16
        if state.tlut_count < palette_base + 16:
            if tile.size != SIZ_4B or load.load_dxt == 0:
                raise SystemExit("partial entry TLUT requires a CI4 block with nonzero DXT")
            have = state.tlut_count - palette_base
            if have <= 0:
                raise SystemExit("entry CI texture has no loaded palette entries")
            qwords = (G_TX_DXT_ONE + load.load_dxt - 1) // load.load_dxt
            source_width = static.line_pixels(tile.size, qwords)
            for yy in range(height):
                sy = static.masked_address(yy, tile.cmt, tile.maskt) if materialize_t else yy
                for xx in range(width):
                    sx = static.masked_address(xx, tile.cms, tile.masks) if materialize_s else xx
                    si = sy * source_width + sx
                    if load.image.offset + (si >> 1) >= len(image.payload):
                        raise SystemExit("entry CI4 texel escaped source asset")
                    packed_byte = image.payload[load.image.offset + (si >> 1)]
                    ci = (packed_byte >> 4) if not (si & 1) else (packed_byte & 0xF)
                    if ci >= have:
                        raise SystemExit(
                            f"entry CI4 texel samples unloaded palette index {ci}"
                        )
            full_palette: list[int] = []
            for i in range(16):
                if i < have:
                    poff = state.tlut_image.offset + (palette_base + i) * 2
                    if poff + 2 > len(image.payload):
                        raise SystemExit("entry CI TLUT entry escaped source asset")
                    n64 = struct.unpack_from(">H", image.payload, poff)[0]
                    full_palette.append(static.n64_rgba5551_to_ds(n64))
                else:
                    full_palette.append(0)
            output = [0] * (upload_width * upload_height)
            for yy in range(height):
                sy = static.masked_address(yy, tile.cmt, tile.maskt) if materialize_t else yy
                for xx in range(width):
                    sx = static.masked_address(xx, tile.cms, tile.masks) if materialize_s else xx
                    si = sy * source_width + sx
                    packed_byte = image.payload[load.image.offset + (si >> 1)]
                    ci = (packed_byte >> 4) if not (si & 1) else (packed_byte & 0xF)
                    output[yy * upload_width + xx] = full_palette[ci]
            canonical = b"".join(struct.pack("<H", c) for c in output)
            ds_format, packed, palette = static.repack_paletted(canonical)
            if ds_format != static.DS_FORMAT_PAL16:
                raise SystemExit("entry CI4 texture stopped fitting PAL16")
            palette = tuple(palette) + (0,) * (16 - len(palette))
            return Texture(key, TEX_PAL16, packed, palette)
        blocks = [{
            "identity": {"asset_id": image.file_id, "offset": 0},
            "source_bytes": len(image.payload),
        }]
        record = static.capture_record(1, 0, copy.deepcopy(state), image, blocks)
        ds_format, packed, palette = static.repack_paletted(record.pixels)
        if ds_format != static.DS_FORMAT_PAL16:
            raise SystemExit("entry CI4 texture stopped fitting PAL16")
        palette = tuple(palette) + (0,) * (16 - len(palette))
        return Texture(key, TEX_PAL16, packed, palette)

    if fmt == FMT_RGBA and size == static.SIZ_32B:
        # Kirby's entry star is the one RGBA32 list here. An O2R payload swaps
        # lanes INSIDE a 32-bit word, and a 32-bit texel is exactly one word,
        # so it reads in logical order.
        texels = [(0, 0, 0, 0)] * (upload_width * upload_height)
        for y in range(height):
            for x in range(width):
                sx, sy, source_width, _w, _h = source_coords(state, x, y)
                physical = load.image.offset + (sy * source_width + sx) * 4
                if physical + 4 > len(image.payload):
                    raise SystemExit("entry RGBA32 texel escaped source asset")
                texels[y * upload_width + x] = tuple(image.payload[physical:physical + 4])
        return Texture(key, TEX_A5I3, *graded_texels(texels))

    if fmt == FMT_RGBA:
        # A payload is the file as the N64 has it, big-endian and in raster
        # order. (Until 2026-12-25 two neighbouring 16-bit texels were read
        # swapped, as the game has to in its memory, where the loader has turned
        # every word: the Blue Falcon's 7 had teeth.) Convert the exact source
        # RGB555+A1 texel to DS RGB555+A1, padding the power-of-two upload just
        # like the static texture generator does. This is intentionally local:
        # the shared static converter only admits its CI4/IA8 corpus lanes.
        canonical = bytearray(upload_width * upload_height * 2)
        for y in range(height):
            for x in range(width):
                sx, sy, source_width, _w, _h = source_coords(state, x, y)
                source_index = sy * source_width + sx
                physical = load.image.offset + source_index * 2
                if physical + 2 > len(image.payload):
                    raise SystemExit("entry RGBA16 texel escaped source asset")
                n64 = struct.unpack_from(">H", image.payload, physical)[0]
                ds = static.n64_rgba5551_to_ds(n64)
                struct.pack_into(
                    "<H", canonical, (y * upload_width + x) * 2, ds
                )
        # Keep the static generator's lossless PAL16 repack when <=16 colours
        # are present; otherwise retain the canonical 16-bit image verbatim.
        ds_format, packed, palette = static.repack_paletted(bytes(canonical))
        if ds_format == static.DS_FORMAT_PAL16:
            palette = tuple(palette) + (0,) * (16 - len(palette))
            return Texture(key, TEX_PAL16, packed, palette)
        if ds_format == static.DS_FORMAT_RGBA:
            return Texture(key, TEX_RGBA, packed, ())
        raise SystemExit("entry RGBA16 texture converted to an unsupported DS format")

    if fmt == FMT_I:
        # CatchSwirl I4 (EFCommonEffects2 asset 84, 32x16 at 0x21B8) -> A5I3.
        # Source combine is (K5-K5)*0+PRIM for RGB and
        # (TEXEL0-0)*PRIM+0 for alpha, so texel RGB is the live prim ramp
        # (MatAnimJoint, never baked) while texel alpha is I*prim-alpha.
        # Texture RGB is not an input to this source combine. White palette
        # entries let DS modulation preserve the live primitive RGB exactly;
        # a grayscale ramp would multiply intensity into the color a second time.
        # Nibble-packed sources read direct. Reject non-I4 sizes loudly.
        if size != SIZ_4B:
            raise SystemExit(f"entry I texture is not I4: {fmt}/{size}")
        palette = (0x7FFF,) * 8
        out = bytearray(upload_width * upload_height)
        for y in range(height):
            for x in range(width):
                sx, sy, source_width, _w, _h = source_coords(state, x, y)
                source_index = sy * source_width + sx
                byte_offset = load.image.offset + (source_index >> 1)
                if byte_offset >= len(image.payload):
                    raise SystemExit("entry I4 texel escaped source asset")
                packed_byte = image.payload[byte_offset]
                nibble = (packed_byte >> 4) if not (source_index & 1) else (packed_byte & 0xF)
                alpha = nibble * 0x11
                a5 = (alpha * 31 + 127) // 255
                out[y * upload_width + x] = a5 << 3
        return Texture(key, TEX_A5I3, bytes(out), palette)

    # THE SHIELD TAKES THE OTHER HALF OF THE FORMAT TRADE.
    #
    # The shield's source is a radial red-to-white ramp with 13 used intensity
    # levels and 11 used alpha levels. The runtime blends prim over env per
    # palette entry
    # (nds_renderer_textures_effects.c blend, ENV*(31-w)/31 + PRIM*w/31), so the
    # number of distinct colours it can show IS the palette entry count. A5I3's
    # three index bits give eight, so it necessarily merges some source intensity
    # levels.
    #
    # A3I5 inverts the split: 32 entries -- more than the source's own 16
    # possible intensity levels -- against 8 alpha levels.  That does reduce the
    # source's 11 alpha levels, so this remains a deliberate fidelity trade, not
    # a lossless conversion. The particle AOT path already ships 32-entry shield
    # palettes with the same split.
    #
    # Only the shield moves to A3I5. Other IA textures here keep A5I3, where
    # graded alpha is the half that matters and their tests pin it. CatchSwirl
    # itself is I4 and therefore does not pass through this IA branch.
    if key.image_asset == SHIELD.file_id:
        palette = tuple((i | (i << 5) | (i << 10)) for i in range(32))
        out = bytearray(upload_width * upload_height)
        for y in range(height):
            for x in range(width):
                sx, sy, source_width, _w, _h = source_coords(state, x, y)
                source_index = sy * source_width + sx
                if size == SIZ_8B:
                    value = read_entry_ia8(image, load.image.offset, source_index)
                    intensity = ((value >> 4) & 0xF) * 0x11
                    alpha = (value & 0xF) * 0x11
                else:
                    physical = load.image.offset + source_index * 2
                    intensity = image.payload[physical]
                    alpha = image.payload[physical + 1]
                i5 = (intensity * 31 + 127) // 255
                a3 = (alpha * 7 + 127) // 255
                out[y * upload_width + x] = (a3 << 5) | i5
        return Texture(key, TEX_A3I5, bytes(out), palette)

    # IA8/IA16 -> A5I3. The eight palette entries are a uniform grayscale ramp;
    # source intensity is quantised to the nearest 3-bit level while source
    # alpha maps to DS's five alpha bits. IA8 has 4-bit I + 4-bit A; no DS
    # format preserves both exactly, so this intentionally prioritises its
    # graded alpha (the same trade used by the particle AOT path) rather than
    # collapsing coverage to RGB555+A1.
    palette = tuple(
        ((i * 31 // 7) | ((i * 31 // 7) << 5) | ((i * 31 // 7) << 10))
        for i in range(8)
    )
    out = bytearray(upload_width * upload_height)
    for y in range(height):
        for x in range(width):
            sx, sy, source_width, _w, _h = source_coords(state, x, y)
            source_index = sy * source_width + sx
            if size == SIZ_8B:
                value = read_entry_ia8(image, load.image.offset, source_index)
                intensity = ((value >> 4) & 0xF) * 0x11
                alpha = (value & 0xF) * 0x11
            else:
                physical = load.image.offset + source_index * 2
                intensity = image.payload[physical]
                alpha = image.payload[physical + 1]
            i3 = (intensity * 7 + 127) // 255
            a5 = (alpha * 31 + 127) // 255
            out[y * upload_width + x] = (a5 << 3) | i3
    return Texture(key, TEX_A5I3, bytes(out), palette)


def hold_edges(texture: Texture) -> Texture:
    """The first texels past a picture that does not fill its texture are its
    edge's: the DS clamps at the texture, the N64 at the picture, and half a
    texel on (group_state) a quad reads that far."""
    key = texture.key
    if (key.width, key.height) == (key.upload_width, key.upload_height):
        return texture
    bits = {TEX_PAL16: 4, TEX_RGBA: 16}.get(texture.ds_format, 8)
    row = key.upload_width * bits // 8
    texels = bytearray(texture.texels)
    if key.width < key.upload_width:
        for y in range(key.height):
            at = y * row + key.width * bits // 8
            if bits == 4:
                last = key.width - 1
                edge = texels[y * row + last // 2] >> 4 * (last & 1) & 15
                texels[at] = (texels[at] & 15 | edge << 4) if key.width & 1 else (texels[at] & 0xf0 | edge)
            else:
                texels[at:at + bits // 8] = texels[at - bits // 8:at]
    if key.height < key.upload_height:
        at = key.height * row
        texels[at:at + row] = texels[at - row:at]
    return replace(texture, texels=bytes(texels))


class Compiler:
    def __init__(
            self, resource: census.O2RResource,
            resources: dict[int, census.O2RResource],
            material_images: dict[int, tuple[census.PointerRef, int, int, int]] | None = None,
            material_texture_sizes: dict[int, tuple[int, int]] | None = None,
            material_tluts: dict[int, tuple[census.PointerRef, int]] | None = None,
            material_aliases: dict[int, int] | None = None):
        self.resource = resource
        self.resources = resources
        self.material_images = material_images or {}
        self.material_texture_sizes = material_texture_sizes or {}
        # A material whose MObj has MOBJ_FLAG_PALETTE loads its TLUT in the
        # segment-E branch (palettes[palette_id]); P4's Wolf blaster is one.
        self.material_tluts = material_tluts or {}
        # Branch slots that are another slot's material. gcDrawMObjForDObj
        # writes one branch per MObj and the first MObj's body right after
        # them, so with one MObj slot 1 (E+8) is slot 0's body: a list that
        # calls both runs MObj 0's material twice (Sonic's spring: E+0 before
        # its LOADTLUT, E+8 before its LOADBLOCK).
        self.material_aliases = material_aliases or {}
        # Per material slot, the (s, t) axes that sample as wrap for the root
        # being compiled (compile_roots, unclamped_windows).
        self.material_wrap: dict[int, tuple[bool, bool]] = {}
        self.groups: list[Group] = []
        self.textures: dict[TextureKey, Texture] = {}
        self.new_effect()

    def new_effect(self) -> None:
        """The lists that follow belong to another effect: what the last one
        left is not theirs. (Until 2026-12-25 the opaque mode of the knife in
        Kirby's hand was noted for his trail and his warp star as well.)"""
        self.display = static.DisplayState()
        self.vertex_cache: dict[int, Vertex] = {}
        self.vertex_matrix_root: dict[int, int] = {}
        self.geometry_mode = 0
        self.geometry_clear = 0
        # gSPLightColor state.  RSP state persists across the roots of one
        # source tree in draw order (MARIO_ROOTS/FOX_ROOTS are listed in that
        # order), so a root that sets no colour of its own -- the pipe's
        # second list -- draws with the colours its predecessor left.
        self.light_color_1 = 0
        self.light_color_2 = 0
        self.light_mask = 0
        self.combine_w0 = 0
        self.combine_w1 = 0
        self.othermode_h = 0
        self.othermode_l = 0
        # 0xFFFFFFFF is the unwritten RSP default, not an inheritance
        # sentinel.  The *_mask fields record actual writes so runtime can
        # merge (incoming & ~mask) | (baked & mask) per group.
        self.prim_color = 0xFFFFFFFF
        self.env_color = 0xFFFFFFFF
        self.color_write_mask = 0
        self.othermode_h_mask = 0
        self.othermode_l_mask = 0
        self.texture_scale_s = 0xFFFF
        self.texture_scale_t = 0xFFFF
        self.material_slot = MATERIAL_NONE

    def group_state(self, root_index: int) -> GroupState:
        key = None
        origin_s = origin_t = 0
        if self.display.texture_on and self.display.loads:
            key = texture_key(self.display)
            if (key.fmt == FMT_I and
                    (self.combine_w0, self.combine_w1) != (0xFCFF97FF, 0xFF2DFEFF)):
                raise SystemExit("native I4 coverage texture requires the source PRIM/texel-alpha combine")
            if key not in self.textures:
                texture = hold_edges(convert_texture(self.display, self.resources))
                # The shared converter takes the size from its own state: at
                # another one than this packet's the DS refuses the upload.
                texels = key.upload_width * key.upload_height
                if len(texture.texels) != {TEX_PAL16: texels // 2, TEX_RGBA: texels * 2}.get(
                        texture.ds_format, texels):
                    raise SystemExit(f"entry texture's texels do not fill its size: {key}")
                self.textures[key] = texture
            tile = self.display.tiles[self.display.texture_tile if self.display.texture_seen else static.RENDER_TILE]
            origin_s, origin_t = tile.uls, tile.ult
        # Half a texel on for the N64's filter, whose texels have their centre
        # where the DS's begin. It is the battle's own (sys/rdp.c, G_TF_BILERP),
        # and nearly no list sets another; until 2026-12-25 only a list that set
        # it itself was moved.
        point = (self.othermode_h_mask & 0x00003000) != 0 and (self.othermode_h & 0x00003000) == 0
        filter_offset = 0 if point else 8
        return GroupState(
            root_index, self.geometry_mode, self.geometry_clear,
            self.light_color_1, self.light_color_2, self.light_mask,
            self.combine_w0, self.combine_w1,
            self.othermode_h, self.othermode_l, self.prim_color, self.env_color,
            self.color_write_mask, self.othermode_h_mask, self.othermode_l_mask,
            key, self.texture_scale_s, self.texture_scale_t,
            origin_s, origin_t, filter_offset, self.material_slot,
        )

    @staticmethod
    def final_uv(vertex: Vertex, state: GroupState) -> Vertex:
        s = ((vertex.s * state.texture_scale_s) >> 17) - (state.texture_origin_s << 2) + state.texture_filter_offset
        t = ((vertex.t * state.texture_scale_t) >> 17) - (state.texture_origin_t << 2) + state.texture_filter_offset
        return Vertex(vertex.x, vertex.y, vertex.z, s, t, vertex.r, vertex.g, vertex.b, vertex.a)

    def compile_roots(self, roots: tuple[int, ...], root_base: int,
                      root_texture_sizes: dict[int, dict[int, tuple[int, int]]] | None = None) -> None:
        """root_texture_sizes: per root offset, material slots whose MObj
        sets the render tile's size for that root only."""
        base_sizes = self.material_texture_sizes
        for local_index, root in enumerate(roots):
            # Segment 0xE is rebuilt by gcDrawMObjForDObj for each source DObj.
            # Its branch-slot selection must never leak between independent
            # top-level roots, while recursive file-relative G_DL calls retain
            # ordinary RSP state exactly as before.
            self.material_slot = MATERIAL_NONE
            root_sizes = (root_texture_sizes or {}).get(root, {})
            self.material_texture_sizes = {**base_sizes, **root_sizes}
            self.material_wrap = (self.unclamped_windows(root, root_base + local_index)
                                  if root_sizes else {})
            self.walk(root, root_base + local_index, ())
        self.material_texture_sizes = base_sizes
        self.material_wrap = {}

    def compile_effects(self, effects: tuple[tuple[int, ...], ...], root_base: int,
                        root_texture_sizes: dict[int, dict[int, tuple[int, int]]] | None = None) -> None:
        for roots in effects:
            self.new_effect()
            self.compile_roots(roots, root_base, root_texture_sizes)
            root_base += len(roots)

    def unclamped_windows(self, root: int, root_index: int) -> dict[int, tuple[bool, bool]]:
        """Per material slot, the axes (s, t) whose clamp window -- the tile
        size the MObj sets -- is wider than the mask period and holds every
        corner the root draws: the RDP never clamps them and wraps every
        period, so they sample as wrap (the DS repeats the one-period
        texture). Found by walking the root once on a copy."""
        probe = copy.deepcopy(self, {id(self.resources): self.resources,
                                     id(self.resource): self.resource})
        probe.material_wrap = {}
        first = len(probe.groups)
        probe.walk(root, root_index, ())
        ranges: dict[int, list[int]] = {}
        for group in probe.groups[first:]:
            key = group.state.texture_key
            slot = group.state.material_slot
            if key is None or slot not in self.material_texture_sizes:
                continue
            r = ranges.setdefault(slot, [1 << 30, -(1 << 30), 1 << 30, -(1 << 30), key])
            for v in group.corners:  # final UVs: 1/16 texel
                r[0], r[1] = min(r[0], v.s), max(r[1], v.s)
                r[2], r[3] = min(r[2], v.t), max(r[3], v.t)
        wrap = {}
        for slot, (s0, s1, t0, t1, key) in ranges.items():
            width, height = self.material_texture_sizes[slot]

            def unclamped(mode: int, mask: int, window: int, lo: int, hi: int) -> bool:
                return (bool(mode & static.TX_CLAMP) and 0 < mask < 31 and
                        window > (1 << mask) and lo >= 0 and hi < window * 16)

            wrap[slot] = (unclamped(key.cms, key.masks, width, s0, s1),
                          unclamped(key.cmt, key.maskt, height, t0, t1))
        return wrap

    def walk(self, start: int, root_index: int, stack: tuple[int, ...]) -> None:
        if start in stack:
            raise SystemExit(f"entry DL recursion at 0x{start:x}")
        stack = stack + (start,)
        pc = start
        for _guard in range(4096):
            w0, w1 = struct.unpack_from(">II", self.resource.payload, pc)
            op = w0 >> 24
            if op == G_DL:
                if (w1 >> 24) == 0x0E:
                    # BattleShip gcDrawMObjForDObj points segment 0xE at one
                    # 8-byte branch slot per live MObj. Link's grounded Spin
                    # weapon (LinkModel+0x11680) selects slots 8..0 this way.
                    # Do not follow this as a file-relative pointer: the branch
                    # body is built at runtime from the live material state.
                    material_offset = w1 & 0x00FFFFFF
                    if (material_offset & 7) != 0:
                        raise SystemExit(
                            f"entry segment-E material offset 0x{material_offset:x} is not Gfx-aligned"
                        )
                    self.material_slot = material_offset >> 3
                    if self.material_slot >= MATERIAL_NONE:
                        raise SystemExit("entry segment-E material slot exceeds u8")
                    self.material_slot = self.material_aliases.get(
                        self.material_slot, self.material_slot)
                    # Some material branches own only the source G_SETTIMG.
                    # Samus's grapple beam is the first: its MObj has
                    # MOBJ_FLAG_ALPHA and MatAnim switches texture_id_curr
                    # between two IA8 frames. Seed that image only for offline
                    # texture/UV resolution; runtime still snapshots and
                    # validates the live material/TEXID before selecting the
                    # corresponding prepared DS texture.
                    # gcDrawMObjForDObj's branch with MOBJ_FLAG_PALETTE
                    # first sets the texture image to palettes[palette_id]
                    # (and loads it itself only with SPLIT or ALPHA, else the
                    # list's own LOADTLUT reads it: the eggs and the grape),
                    # then the TEXID image last.
                    material_tlut = self.material_tluts.get(self.material_slot)
                    if material_tlut is not None:
                        self.display.tlut_image, self.display.tlut_count = material_tlut
                        self.display.image = material_tlut[0]
                        self.display.image_format = FMT_RGBA
                        self.display.image_size = SIZ_16B
                        self.display.image_width = 1
                    material_image = self.material_images.get(self.material_slot)
                    if material_image is not None:
                        ref, fmt, size, width = material_image
                        self.display.image = ref
                        self.display.image_format = fmt
                        self.display.image_size = size
                        self.display.image_width = width
                    material_texture_size = self.material_texture_sizes.get(
                        self.material_slot)
                    if material_texture_size is not None:
                        width, height = material_texture_size
                        tile = self.display.tiles[static.RENDER_TILE]
                        tile.size_seen = True
                        tile.uls = 0
                        tile.ult = 0
                        tile.lrs = (width - 1) << 2
                        tile.lrt = (height - 1) << 2
                        tile.width = width
                        tile.height = height
                        wrap_s, wrap_t = self.material_wrap.get(
                            self.material_slot, (False, False))
                        if wrap_s:
                            tile.cms &= ~static.TX_CLAMP
                        if wrap_t:
                            tile.cmt &= ~static.TX_CLAMP
                        self.display.texture_seen = True
                        self.display.texture_on = True
                        self.display.texture_tile = static.RENDER_TILE
                        self.texture_scale_s = 0xFFFF
                        self.texture_scale_t = 0xFFFF
                else:
                    ref = source_ref(self.resource, pc, w1)
                    if ref.asset_id != self.resource.file_id:
                        raise SystemExit("entry DL branch crossed assets")
                    self.walk(ref.offset, root_index, stack)
            elif op == G_ENDDL:
                return
            elif op == G_VTX:
                count = (w0 >> 12) & 0xFF
                end = (w0 >> 1) & 0x7F
                first = end - count
                ref = source_ref(self.resource, pc, w1)
                source = self.resources[ref.asset_id]
                for i in range(count):
                    self.vertex_cache[first + i] = decode_vertex(source.payload, ref.offset + i * 16)
                    self.vertex_matrix_root[first + i] = root_index
            elif op == G_MODIFYVTX:
                where = (w0 >> 16) & 0xFF
                if where != G_MWO_POINT_ST:
                    raise SystemExit(f"entry MODIFYVTX field 0x{where:x} is unsupported")
                index = (w0 & 0xFFFF) >> 1
                s, t = struct.unpack(">hh", w1.to_bytes(4, "big"))
                old = self.vertex_cache[index]
                self.vertex_cache[index] = Vertex(old.x, old.y, old.z, s, t, old.r, old.g, old.b, old.a)
            elif op in (G_TRI1, G_TRI2):
                state = self.group_state(root_index)
                if not self.groups or self.groups[-1].state != state:
                    self.groups.append(Group(state, [], []))
                group = self.groups[-1]
                for tri in triangle_indices(op, w0, w1):
                    for index in tri:
                        if index not in self.vertex_cache:
                            raise SystemExit(f"entry vertex cache miss root={root_index} pc=0x{pc:x} slot={index}")
                        if index not in self.vertex_matrix_root:
                            raise SystemExit(f"entry vertex matrix provenance miss root={root_index} pc=0x{pc:x} slot={index}")
                        v = self.vertex_cache[index]
                        group.corners.append(self.final_uv(v, state) if state.texture_key else v)
                        group.matrix_roots.append(self.vertex_matrix_root[index])
            elif op == G_SETTIMG:
                self.display.image = source_ref(self.resource, pc, w1)
                self.display.image_format = (w0 >> 21) & 7
                self.display.image_size = (w0 >> 19) & 3
                self.display.image_width = (w0 & 0xFFF) + 1
            elif op == G_SETTILE:
                index = (w1 >> 24) & 7
                tile = self.display.tiles[index]
                tile.set_seen = True
                tile.format = (w0 >> 21) & 7
                tile.size = (w0 >> 19) & 3
                tile.line = (w0 >> 9) & 0x1FF
                tile.tmem = w0 & 0x1FF
                tile.palette = (w1 >> 20) & 0xF
                tile.cmt = (w1 >> 18) & 3
                tile.maskt = (w1 >> 14) & 0xF
                tile.shiftt = (w1 >> 10) & 0xF
                tile.cms = (w1 >> 8) & 3
                tile.masks = (w1 >> 4) & 0xF
                tile.shifts = w1 & 0xF
            elif op == G_LOADTLUT:
                self.display.tlut_image = self.display.image
                self.display.tlut_count = ((w1 >> 14) & 0x3FF) + 1
            elif op == G_LOADBLOCK:
                index = (w1 >> 24) & 7
                tile = self.display.tiles[index]
                self.display.loads.append(static.LoadState(
                    self.display.image, self.display.image_format,
                    self.display.image_size, self.display.image_width,
                    static.LOAD_KIND_BLOCK, index,
                    (w0 >> 12) & 0xFFF, w0 & 0xFFF,
                    (w1 >> 12) & 0xFFF, w1 & 0xFFF,
                    ((w1 >> 12) & 0xFFF) + 1, tile.tmem,
                ))
            elif op == G_SETTILESIZE:
                index = (w1 >> 24) & 7
                tile = self.display.tiles[index]
                tile.size_seen = True
                tile.uls = (w0 >> 12) & 0xFFF
                tile.ult = w0 & 0xFFF
                tile.lrs = (w1 >> 12) & 0xFFF
                tile.lrt = w1 & 0xFFF
                tile.width = ((tile.lrs - tile.uls) >> 2) + 1 if tile.lrs >= tile.uls else 0
                tile.height = ((tile.lrt - tile.ult) >> 2) + 1 if tile.lrt >= tile.ult else 0
            elif op == G_TEXTURE:
                self.display.texture_seen = True
                self.display.texture_on = (w0 & 0xFF) != 0
                self.display.texture_tile = (w0 >> 8) & 7
                self.texture_scale_s = (w1 >> 16) & 0xFFFF
                self.texture_scale_t = w1 & 0xFFFF
            elif op == G_GEOMETRYMODE:
                # w0's low 24 bits are the AND mask (the bits to clear, inverted)
                # and w1 the bits to set.  Both lists run from whatever geometry
                # mode the battle display left in place -- scVSBattleFuncLights
                # sets G_LIGHTING before every display proc -- so a bit neither
                # cleared nor set here is INHERITED at runtime, not zero.  Mario's
                # pipe never mentions G_LIGHTING and is lit by exactly that
                # inheritance (its vertex r,g,b are unit normals).  Carry the
                # cleared set beside the set one; the runtime resolves
                # (initial & ~clear) | set per group.
                self.geometry_mode = (self.geometry_mode & w0) | w1
                self.geometry_clear = (self.geometry_clear | (~w0 & 0x00FFFFFF)) & (~w1 & 0xFFFFFFFF)
            elif op == G_SETCOMBINE:
                self.combine_w0, self.combine_w1 = w0, w1
            elif op == G_SETOTHERMODE_H:
                self.othermode_h_mask |= othermode_write_mask(w0)
                self.othermode_h = apply_othermode(self.othermode_h, w0, w1)
            elif op == G_SETOTHERMODE_L:
                self.othermode_l_mask |= othermode_write_mask(w0)
                self.othermode_l = apply_othermode(self.othermode_l, w0, w1)
            elif op == G_SETPRIMCOLOR:
                self.color_write_mask |= COLOR_WRITE_PRIM
                self.prim_color = w1
            elif op == G_SETENVCOLOR:
                self.color_write_mask |= COLOR_WRITE_ENV
                self.env_color = w1
            elif op == G_MOVEWORD:
                # Light COLOURS are the lists' own (pipe: diffuse white over
                # ambient 0x99; Arwing: white over 0x80) and travel in the
                # group row.  The light DIRECTION and count are the battle
                # display's (scVSBattleFuncLights / the fighter's own
                # ftDisplayLightsDrawReflect), which the runtime seeds, so a
                # direction or count word here would be silently dropped --
                # refuse those instead.
                index = (w0 >> 16) & 0xFF
                if index == G_MW_LIGHTCOL:
                    # gSPLightColor writes each colour twice (the a/b copies at
                    # +0x00/+0x04 for light 1 and +0x18/+0x1c for light 2).
                    offset = w0 & 0xFFFF
                    if offset in (0x00, 0x04):
                        self.light_color_1 = w1
                        self.light_mask |= 1
                    elif offset in (0x18, 0x1C):
                        self.light_color_2 = w1
                        self.light_mask |= 2
                    else:
                        raise SystemExit(f"entry DL light colour offset 0x{offset:x} at 0x{pc:x} is not light 1/2")
                elif index == G_MW_NUMLIGHT:
                    raise SystemExit(f"entry DL carries gSPNumLights at 0x{pc:x}; the runtime light seed no longer matches")
            elif op == G_MOVEMEM:
                if (w0 & 0xFF) == G_MV_LIGHT:
                    raise SystemExit(f"entry DL carries gSPLight at 0x{pc:x}; the runtime light seed no longer matches")
            pc += 8
        raise SystemExit(f"entry display-list guard expired at 0x{start:x}")


@dataclass
class P4Root:
    """One P4 content article root (scripts/p4/p4_articles.py), compiled. A
    TEXID material compiles once per source image; `variants` holds the
    other frames' compilers, which contribute textures only."""
    row: dict
    content_id: int
    compiler: Compiler
    variants: list[Compiler]


P4_CONTENTS = ROOT / "scripts" / "p4" / "contents.json"
# P5 (scripts/p5/p5_articles.py): a Remix stage's hazard item roots ride the
# P4 rows as a "content" of their own, one per stage from this id up; the
# runtime loads its corners and prepares its textures only on that stage
# (ndsRendererEntryEffectP4ContentInMatch).
P5_CONTENT_BASE = 64
# The runtime admits a P4 list's live material only from a DObj with one MObj
# (renderer_adapter_stage.c), whose segment-E slot 1 is slot 0's body.
P4_MATERIAL_ALIASES = {1: 0}


# A run of a content's entry-only corners shorter than this lends nothing.
P4_ENTRY_RUN_MIN = 64


def p4_entry_run_lines(p4: list, p4_root_first: int, group_rows: list,
                       blocks: dict[int, tuple[int, int, int]]) -> list[str]:
    """The P4 entry roots (articles.json "entry": the vehicles, gates and
    waves a content's entry draws, before GO) and the runs of each content's
    corner block only they draw, merged: a VS battle lends those runs once
    its entries are over (nds_renderer_native_common.c
    ndsRendererEntryP4RetireEntries), and an entry root then draws nothing.
    A root another row also names (the same storage and offset) is not an
    entry root here."""
    def merge(ranges):
        out = []
        for a, b in sorted(ranges):
            if out and a <= out[-1][1]:
                out[-1] = (out[-1][0], max(out[-1][1], b))
            else:
                out.append((a, b))
        return out

    named: dict[tuple, set] = {}
    for p4_root in p4:
        row = p4_root.row
        named.setdefault((row["storage"], row.get("via", 0), row["offset"]), set()).add(
            bool(row.get("entry")))
    entry = [bool(r.row.get("entry")) and r.row["storage"] is not None and
             named[(r.row["storage"], r.row.get("via", 0), r.row["offset"])] == {True}
             for r in p4]
    spans: dict[tuple[int, bool], list] = {}
    for first, triangles, group, _, _ in group_rows:
        root = group.state.root_index
        if root < p4_root_first:
            continue
        p = root - p4_root_first
        spans.setdefault((p4[p].content_id, entry[p]), []).append((first, first + 3 * triangles))
    runs = []
    for (content, is_entry), ranges in sorted(spans.items()):
        if not is_entry or content not in blocks:
            continue
        block_first = blocks[content][0]
        for lo, hi in merge(ranges):
            for x, y in merge(spans.get((content, False), [])):
                if x < hi and lo < y:
                    raise SystemExit(f"P4 content {content}: entry corners share a run "
                                     "with another root's")
            if hi - lo >= P4_ENTRY_RUN_MIN:
                runs.append((content, lo - block_first, hi - lo))
    lines = [
        "/* P4 entry roots (articles.json \"entry\", named by no other row): bit p",
        " * of word p / 32 for root p. The runs of each content's corner block only",
        " * they draw (first corner relative to the block's), which a VS battle",
        " * lends once its entries are over (ndsRendererEntryP4RetireEntries). */",
        f"#define NDS_ENTRY_EFFECT_P4_ENTRY_RUN_COUNT {len(runs)}u",
    ]
    if not runs:
        return lines + [""]
    words = [0] * ((len(p4) + 31) // 32)
    for p, is_entry in enumerate(entry):
        if is_entry:
            words[p // 32] |= 1 << (p % 32)
    lines += [
        "static const u32 sNdsEntryEffectP4EntryRoots"
        "[(NDS_ENTRY_EFFECT_P4_ROOT_COUNT + 31u) / 32u] = {",
        "    " + ", ".join(f"0x{w:08x}u" for w in words) + ",",
        "};",
        "typedef struct NDSEntryEffectP4EntryRun",
        "{",
        "    u16 content;",
        "    u16 first;",
        "    u16 count;",
        "} NDSEntryEffectP4EntryRun;",
        "static const NDSEntryEffectP4EntryRun "
        "sNdsEntryEffectP4EntryRuns[NDS_ENTRY_EFFECT_P4_ENTRY_RUN_COUNT] = {",
    ]
    lines += [f"    {{ {c}u, {first}u, {count}u }}," for c, first, count in runs]
    return lines + ["};", ""]


def load_p4_rows(paths: list[Path], resources: dict[int, census.O2RResource]) -> list[dict]:
    """--p4: each content's articles.json; its files are the content's O2R
    exports in the o2r directory beside it."""
    import json

    ids = {row["name"]: row["id"] for row in
           json.loads(P4_CONTENTS.read_text(encoding="utf-8"))["contents"]}
    rows = []
    for path in paths:
        data = json.loads(path.read_text(encoding="utf-8"))
        stage_gkinds = data.get("stage_gkinds", [])
        for row in data["roots"]:
            fid = row["file_id"]
            if fid not in resources:
                o2r = (path.parent / "o2r" / f"{fid:04x}").resolve()
                resources[fid] = census.load_o2r(
                    ROOT, census.InputSpec(str(o2r), census.sha256(o2r.read_bytes()), fid))
            if "stage_gkind" in row:
                content_id = P5_CONTENT_BASE + stage_gkinds.index(row["stage_gkind"])
            else:
                content_id = ids[data["content"]]
            rows.append(dict(row, content=data["content"], content_id=content_id))
    return rows


def compile_p4(rows: list[dict], resources: dict[int, census.O2RResource],
               root_base: int) -> list[P4Root]:
    compiled: list[P4Root | None] = [None] * len(rows)
    # An article's material-free lists share one compiler, walked in the
    # RDP's order: every list of display-list head 0 in tree order, then
    # head 1's (gcDrawDObjTreeDLLinks files a DObjDLLink's list into the
    # head its list_id names), so RSP/RDP state carries between them as the
    # source's does. The Wolfen's head-0 lists only load state; they compile
    # to rootless entries the runtime draws as nothing, as the source does.
    articles: dict[tuple, list[int]] = {}
    for index, row in enumerate(rows):
        if row["texid"] is None:
            articles.setdefault((row["content"], row["article"], row["file_id"]), []).append(index)
    for (_content, _article, file_id), indices in articles.items():
        # A sprite-less material's TLUT (p4_articles.material_palette: the
        # eggs and the grape) comes through the MObj's segment-E branch,
        # palettes[0]: the makers set palette_id 0.
        palettes = {(rows[i]["palette"]["offset"], rows[i]["palette"]["count"])
                    for i in indices if rows[i].get("palette") is not None}
        if len(palettes) > 1:
            raise SystemExit(f"P4 {_content} {_article}: roots disagree on the material TLUT")
        tluts = {0: (census.PointerRef(file_id, offset), count)
                 for offset, count in palettes}
        compiler = Compiler(resources[file_id], resources, material_tluts=tluts,
                            material_aliases=P4_MATERIAL_ALIASES)
        for index in sorted(indices, key=lambda i: (rows[i].get("head", 0), i)):
            compiler.material_slot = MATERIAL_NONE
            compiler.walk(rows[index]["offset"], root_base + index, ())
        for index in indices:
            compiled[index] = P4Root(rows[index], rows[index]["content_id"], compiler, [])
    for index, row in enumerate(rows):
        resource = resources[row["file_id"]]
        texid = row["texid"]
        if texid is None:
            continue
        # The MObj's segment-E branch supplies the TEXID image (and with
        # MOBJ_FLAG_PALETTE its TLUT, palettes[0]: the makers set palette_id
        # 0, except where palette_id follows the TEXID, Sonic's spring:
        # palettes[i] for frame i); the root list owns load, tile and
        # combine. Seed each frame the way Falcon Punch's is (block format
        # and size; the width is unused by block loads).
        tlut_count = 16 if texid["block_siz"] == SIZ_4B else 256
        frame_palettes = texid.get("palettes") or [texid["palette"]] * len(texid["images"])
        sizes = ({0: (texid["width"], texid["height"])}
                 if texid["flags"] & 0x20 else None)
        frames = []
        for image, palette in zip(texid["images"], frame_palettes):
            tluts = ({0: (census.PointerRef(resource.file_id, palette), tlut_count)}
                     if palette is not None else {})
            compiler = Compiler(
                resource, resources,
                material_images={0: (census.PointerRef(resource.file_id, image),
                                     texid["block_fmt"], texid["block_siz"], 32)},
                material_texture_sizes=sizes, material_tluts=tluts,
                material_aliases=P4_MATERIAL_ALIASES)
            compiler.compile_roots((row["offset"],), root_base + index)
            if len(compiler.textures) != 1:
                raise SystemExit(f"P4 {row['content']} {row['article']}: a TEXID frame "
                                 f"compiled {len(compiler.textures)} textures, expected 1")
            frames.append(compiler)
        first = frames[0]
        for alt in frames[1:]:
            for primary_group, alt_group in zip(first.groups, alt.groups):
                if (primary_group.corners != alt_group.corners or
                        primary_group.matrix_roots != alt_group.matrix_roots or
                        replace(primary_group.state, texture_key=None) !=
                        replace(alt_group.state, texture_key=None)):
                    raise SystemExit(f"P4 {row['content']} {row['article']}: TEXID frames "
                                     "changed immutable geometry/state")
        compiled[index] = P4Root(row, row["content_id"], first, frames[1:])
    return [p4_root for p4_root in compiled if p4_root is not None]


def c_bytes(name: str, data: bytes, per_line: int = 16) -> list[str]:
    # svcLZ77UncompWram reads the four-byte LZ10 header as a word.  The linker
    # otherwise packs these byte arrays back-to-back and may place one at an
    # odd address, making BIOS decode the preceding bytes as the size field.
    out = [f"static const u8 {name}[{len(data)}] "
           "__attribute__((aligned(4))) = {"]
    for i in range(0, len(data), per_line):
        out.append("    " + ", ".join(f"0x{x:02x}u" for x in data[i:i + per_line]) + ",")
    out.append("};")
    return out


def lz10(data: bytes) -> bytes:
    """Encode the DS BIOS LZ77/LZ10 stream consumed by svcLZ77UncompWram.

    The header is 0x10 plus the 24-bit decoded byte count. Each flag byte owns
    eight following tokens, MSB first; a set flag stores a 3..18-byte match in
    the preceding 4 KiB window. The encoder is deliberately simple/greedy --
    these assets are tiny build-time inputs, and runtime decompression is the
    DS BIOS routine rather than another port-owned codec.
    """
    if len(data) >= (1 << 24):
        raise ValueError("entry LZ10 payload exceeds the 24-bit BIOS size field")
    out = bytearray((0x10, len(data) & 0xff,
                     (len(data) >> 8) & 0xff,
                     (len(data) >> 16) & 0xff))
    pos = 0
    while pos < len(data):
        flag_pos = len(out)
        out.append(0)
        flags = 0
        for bit in range(8):
            if pos >= len(data):
                break
            best_len = 0
            best_disp = 0
            start = max(0, pos - 4096)
            for candidate in range(pos - 1, start - 1, -1):
                if data[candidate] != data[pos]:
                    continue
                match_len = 1
                while (match_len < 18 and
                       (pos + match_len) < len(data) and
                       data[candidate + match_len] == data[pos + match_len]):
                    match_len += 1
                if match_len >= 3 and match_len > best_len:
                    best_len = match_len
                    best_disp = pos - candidate
                    if match_len == 18:
                        break
            if best_len >= 3:
                flags |= 1 << (7 - bit)
                disp = best_disp - 1
                out.append(((best_len - 3) << 4) | ((disp >> 8) & 0x0f))
                out.append(disp & 0xff)
                pos += best_len
            else:
                out.append(data[pos])
                pos += 1
        out[flag_pos] = flags
    return bytes(out)


def unlz10(data: bytes) -> bytes:
    if len(data) < 4 or data[0] != 0x10:
        raise ValueError("invalid LZ10 header")
    size = int.from_bytes(data[1:4], "little")
    out = bytearray()
    pos = 4
    while len(out) < size:
        if pos >= len(data):
            raise ValueError("truncated LZ10 flag byte")
        flags = data[pos]
        pos += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if flags & (0x80 >> bit):
                if pos + 2 > len(data):
                    raise ValueError("truncated LZ10 match")
                token = (data[pos] << 8) | data[pos + 1]
                pos += 2
                length = (token >> 12) + 3
                distance = (token & 0x0fff) + 1
                if distance > len(out):
                    raise ValueError("LZ10 match precedes output")
                for _ in range(length):
                    out.append(out[-distance])
            else:
                if pos >= len(data):
                    raise ValueError("truncated LZ10 literal")
                out.append(data[pos])
                pos += 1
    if len(out) != size:
        raise ValueError("LZ10 token overruns decoded size")
    return bytes(out)


def emit(mario: Compiler, fox: Compiler, donkey: Compiler,
         samus: Compiler, captain: Compiler, link_special2: Compiler,
         link_model: Compiler, link_special3: Compiler,
         shield: Compiler | None = None,
         reflector: Compiler | None = None,
         catch: Compiler | None = None,
         ko: Compiler | None = None,
         reflectbreak: Compiler | None = None,
         mballrays: Compiler | None = None,
         kirby_cutter: Compiler | None = None,
         kirby_cutter_weapon: Compiler | None = None,
         samus_grapple: Compiler | None = None,
         samus_grapple_alt_texture: Compiler | None = None,
         falcon_kick: Compiler | None = None,
         falcon_kick_alt_texture: Compiler | None = None,
         falcon_punch: Compiler | None = None,
         falcon_punch_alt1_texture: Compiler | None = None,
         falcon_punch_alt2_texture: Compiler | None = None,
         yoshi_egg: Compiler | None = None,
         crate_piece: Compiler | None = None,
         bomb_piece: Compiler | None = None,
         p4: list[P4Root] | None = None,
         texels_file: bytearray | None = None,
         corners_file: bytearray | None = None) -> str:
    extra_groups: list[Group] = []
    extra_compilers: list[Compiler] = []
    p4 = p4 or []
    if shield is not None:
        extra_groups += shield.groups
        extra_compilers.append(shield)
    if reflector is not None:
        extra_groups += reflector.groups
        extra_compilers.append(reflector)
    if catch is not None:
        extra_groups += catch.groups
        extra_compilers.append(catch)
    if ko is not None:
        extra_groups += ko.groups
        extra_compilers.append(ko)
    if reflectbreak is not None:
        extra_groups += reflectbreak.groups
        extra_compilers.append(reflectbreak)
    if mballrays is not None:
        extra_groups += mballrays.groups
        extra_compilers.append(mballrays)
    if kirby_cutter is not None:
        extra_groups += kirby_cutter.groups
        extra_compilers.append(kirby_cutter)
    if kirby_cutter_weapon is not None:
        extra_groups += kirby_cutter_weapon.groups
        extra_compilers.append(kirby_cutter_weapon)
    if samus_grapple is not None:
        extra_groups += samus_grapple.groups
        extra_compilers.append(samus_grapple)
    if samus_grapple_alt_texture is not None:
        # Geometry is emitted only once. This second source-exact compile exists
        # solely to materialize the other MatAnim-selected texture frame.
        extra_compilers.append(samus_grapple_alt_texture)
    if falcon_kick is not None:
        extra_groups += falcon_kick.groups
        extra_compilers.append(falcon_kick)
    if falcon_kick_alt_texture is not None:
        extra_compilers.append(falcon_kick_alt_texture)
    if falcon_punch is not None:
        extra_groups += falcon_punch.groups
        extra_compilers.append(falcon_punch)
    if falcon_punch_alt1_texture is not None:
        extra_compilers.append(falcon_punch_alt1_texture)
    if falcon_punch_alt2_texture is not None:
        extra_compilers.append(falcon_punch_alt2_texture)
    if yoshi_egg is not None:
        extra_groups += yoshi_egg.groups
        extra_compilers.append(yoshi_egg)
    if crate_piece is not None:
        extra_groups += crate_piece.groups
        extra_compilers.append(crate_piece)
    if bomb_piece is not None:
        extra_groups += bomb_piece.groups
        extra_compilers.append(bomb_piece)
    # P4 articles append last, so every original root ordinal stays put;
    # a TEXID root's other frames add textures only. An article's
    # material-free lists share one compiler: add its groups once, in root
    # order, so each root's groups stay one contiguous run.
    seen_p4_compilers: set[int] = set()
    for p4_root in p4:
        if id(p4_root.compiler) not in seen_p4_compilers:
            seen_p4_compilers.add(id(p4_root.compiler))
            extra_groups += sorted(p4_root.compiler.groups,
                                   key=lambda group: group.state.root_index)
            extra_compilers.append(p4_root.compiler)
        extra_compilers.extend(p4_root.variants)
    groups = (mario.groups + fox.groups + donkey.groups + samus.groups +
              captain.groups + link_special2.groups + link_model.groups +
              link_special3.groups + extra_groups)
    textures_by_key: dict[TextureKey, Texture] = {}
    for compiler in (
        [mario, fox, donkey, samus, captain, link_special2, link_model,
         link_special3] + extra_compilers
    ):
        textures_by_key.update(compiler.textures)
    texture_keys = list(textures_by_key)
    texture_slot = {key: i for i, key in enumerate(texture_keys)}
    samus_grapple_texture_slots: tuple[int, int] | None = None
    if samus_grapple is not None:
        if samus_grapple_alt_texture is None:
            raise SystemExit("Samus grapple requires both source texture frames")
        primary_keys = tuple(samus_grapple.textures)
        alternate_keys = tuple(samus_grapple_alt_texture.textures)
        if len(primary_keys) != 1 or len(alternate_keys) != 1:
            raise SystemExit(
                "Samus grapple must compile exactly one texture per TEXID frame")
        samus_grapple_texture_slots = (
            texture_slot[primary_keys[0]], texture_slot[alternate_keys[0]])
        if samus_grapple_texture_slots[0] == samus_grapple_texture_slots[1]:
            raise SystemExit("Samus grapple source texture frames collapsed")
    falcon_kick_texture_slots: tuple[int, int] | None = None
    if falcon_kick is not None:
        if falcon_kick_alt_texture is None:
            raise SystemExit("Falcon Kick requires both source texture frames")
        kick_keys = tuple(falcon_kick.textures)
        kick_alt_keys = tuple(falcon_kick_alt_texture.textures)
        if len(kick_keys) != 1 or len(kick_alt_keys) != 1:
            raise SystemExit("Falcon Kick must compile exactly one texture per TEXID frame")
        falcon_kick_texture_slots = (
            texture_slot[kick_keys[0]], texture_slot[kick_alt_keys[0]])
        if falcon_kick_texture_slots[0] == falcon_kick_texture_slots[1]:
            raise SystemExit("Falcon Kick source texture frames collapsed")
    falcon_punch_texture_slots: tuple[int, int, int] | None = None
    if falcon_punch is not None:
        if falcon_punch_alt1_texture is None or falcon_punch_alt2_texture is None:
            raise SystemExit("Falcon Punch requires all three source texture frames")
        punch_keys = tuple(falcon_punch.textures)
        punch_alt1_keys = tuple(falcon_punch_alt1_texture.textures)
        punch_alt2_keys = tuple(falcon_punch_alt2_texture.textures)
        if len(punch_keys) != 1 or len(punch_alt1_keys) != 1 or len(punch_alt2_keys) != 1:
            raise SystemExit("Falcon Punch must compile exactly one texture per TEXID frame")
        falcon_punch_texture_slots = (
            texture_slot[punch_keys[0]], texture_slot[punch_alt1_keys[0]],
            texture_slot[punch_alt2_keys[0]])
        if len(set(falcon_punch_texture_slots)) != 3:
            raise SystemExit("Falcon Punch source texture frames collapsed")

    # VSBattle's fighter-specific entry props are a startup lifetime, not a
    # whole-match texture residency contract.  Keep this source-derived rather
    # than a hard-coded texture-slot cutoff: LinkSpecial2 also contains the
    # gameplay Spin effect at 0x1100, and future content can legitimately share
    # one converted texture between an entry root and a later gameplay root.
    # Only keys referenced exclusively by the initial entry roots may be
    # retired when VSBattle reaches GO.
    entry_root_count = (
        len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) +
        len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_ENTRY_ROOTS)
    )
    # A P4 content's entry craft (Wolf's Wolfen) is an entry lifetime too.
    p4_entry_root_indices = {
        group.state.root_index for p4_root in p4 if p4_root.row["entry"]
        for group in p4_root.compiler.groups
    }

    def is_entry_root(index: int) -> bool:
        return index < entry_root_count or index in p4_entry_root_indices

    entry_texture_keys = {
        group.state.texture_key for group in groups
        if is_entry_root(group.state.root_index) and
        group.state.texture_key is not None
    }
    persistent_texture_keys = {
        group.state.texture_key for group in groups
        if not is_entry_root(group.state.root_index) and
        group.state.texture_key is not None
    }
    startup_only_texture_keys = entry_texture_keys - persistent_texture_keys
    startup_only_texture_flags = [
        1 if key in startup_only_texture_keys else 0 for key in texture_keys
    ]

    def texture_vram_bytes(texture: Texture) -> int:
        pixels = texture.key.upload_width * texture.key.upload_height
        if texture.ds_format == TEX_PAL16:
            return pixels // 2
        if texture.ds_format in (TEX_A5I3, TEX_A3I5):
            return pixels
        if texture.ds_format == TEX_RGBA:
            return pixels * 2
        raise SystemExit(
            f"entry texture has unsupported DS format {texture.ds_format}"
        )

    startup_only_texture_bytes = sum(
        texture_vram_bytes(textures_by_key[key])
        for key in startup_only_texture_keys
    )

    roots = (list(MARIO_ROOTS) + list(FOX_ROOTS) + list(DONKEY_ROOTS) +
             list(SAMUS_ROOTS) + list(CAPTAIN_ROOTS) +
             list(LINK_SPECIAL2_ROOTS) + list(LINK_MODEL_SPIN_ROOTS) +
             list(LINK_SPECIAL3_ROOTS))
    # Keep old eight-compiler callers byte-identical: only append new roots when
    # their compilers are supplied. New packets append shield then reflector
    # then catch then KO then ReflectBreak so prior root ordinals remain stable.
    if shield is not None:
        roots += list(SHIELD_ROOTS)
    if reflector is not None:
        roots += list(REFLECTOR_ROOTS)
    if catch is not None:
        roots += list(CATCH_ROOTS)
    if ko is not None:
        roots += list(KO_ROOTS)
    if reflectbreak is not None:
        roots += list(REFLECTBREAK_ROOTS)
    if mballrays is not None:
        roots += list(MBALLRAYS_ROOTS + ITEM_GET_SWIRL_ROOTS)
    if kirby_cutter is not None:
        roots += list(KIRBY_CUTTER_ROOTS)
    if kirby_cutter_weapon is not None:
        roots += list(KIRBY_CUTTER_WEAPON_ROOTS)
    if samus_grapple is not None:
        roots += list(SAMUS_GRAPPLE_ROOTS)
    if falcon_kick is not None:
        roots += list(FALCON_KICK_ROOTS)
    if falcon_punch is not None:
        roots += list(FALCON_PUNCH_ROOTS)
    if yoshi_egg is not None:
        roots += list(YOSHI_EGG_ROOTS)
    crate_piece_first = len(roots)
    if crate_piece is not None:
        roots += list(CRATE_PIECE_ROOTS)
    bomb_piece_first = len(roots)
    if bomb_piece is not None:
        roots += list(BOMB_PIECE_ROOTS)
    p4_root_first = len(roots)
    roots += [p4_root.row["offset"] for p4_root in p4]
    root_groups: list[list[int]] = [[] for _ in roots]
    flat_vertices: list[Vertex] = []
    matrix_overrides: list[tuple[int, int]] = []
    group_rows = []
    lit_inherit = lit_clear = lit_set = 0
    cross_matrix_corners = 0
    for index, group in enumerate(groups):
        if group.state.geometry_mode & 0x00020000:
            lit_set += 1
        elif group.state.geometry_clear & 0x00020000:
            lit_clear += 1
        else:
            lit_inherit += 1
        if len(group.corners) % 3:
            raise SystemExit("entry group corner count is not triangular")
        if len(group.matrix_roots) != len(group.corners):
            raise SystemExit("entry group matrix provenance count drifted from corners")
        override_first = len(matrix_overrides)
        for corner_index, matrix_root in enumerate(group.matrix_roots):
            if matrix_root > group.state.root_index:
                raise SystemExit(
                    f"entry group root {group.state.root_index} references future matrix root {matrix_root}"
                )
            if matrix_root != group.state.root_index:
                cross_matrix_corners += 1
                matrix_overrides.append((corner_index, matrix_root))
        root_groups[group.state.root_index].append(index)
        first = len(flat_vertices)
        flat_vertices.extend(group.corners)
        group_rows.append((
            first, len(group.corners) // 3, group,
            override_first, len(matrix_overrides) - override_first,
        ))

    # Corner storage is a lossless dictionary, not a quantizer.  The old packet
    # repeated a 14-byte NDSRendererInputVertex plus one matrix-root byte for
    # every triangle corner.  Entry props are immutable and highly indexed in
    # the source DLs, so preserve the exact decoded s16/u8 values once and keep
    # compact corner indices.  The explicit <=256 checks are intentional: if a
    # later fighter expands one dictionary, generation fails loudly rather than
    # silently truncating a source coordinate or colour.
    def intern(value, values, slots):
        if value not in slots:
            slots[value] = len(values)
            values.append(value)
        return slots[value]

    positions: list[tuple[int, int, int]] = []
    s_values: list[int] = []
    t_values: list[int] = []
    colors: list[tuple[int, int, int, int]] = []
    position_slots = {}
    s_slots = {}
    t_slots = {}
    color_slots = {}
    corner_position: list[int] = []
    corner_s: list[int] = []
    corner_t: list[int] = []
    corner_color: list[int] = []
    for v in flat_vertices:
        corner_position.append(intern((v.x, v.y, v.z), positions, position_slots))
        corner_s.append(intern(v.s, s_values, s_slots))
        corner_t.append(intern(v.t, t_values, t_slots))
        corner_color.append(intern((v.r, v.g, v.b, v.a), colors, color_slots))
    if len(positions) > 65536:
        raise SystemExit(
            f"entry position dictionary grew to {len(positions)} entries; "
            "widen its generated u16 corner index"
        )
    for name, values in (("s", s_values), ("t", t_values)):
        if len(values) > (65536 if p4 else 256):
            raise SystemExit(
                f"entry {name} dictionary grew to {len(values)} entries; "
                "widen its generated corner index before adding more content"
            )
    if len(colors) > 65536:
        raise SystemExit(
            f"entry color dictionary grew to {len(colors)} entries; "
            "widen its generated u16 corner index"
        )

    geometry_states: list[tuple[int, int]] = []
    combine_states: list[tuple[int, int]] = []
    othermode_states: list[tuple[int, int]] = []
    prim_colors: list[int] = []
    env_colors: list[int] = []
    light_states: list[tuple[int, int, int]] = []
    geometry_slots = {}
    combine_slots = {}
    othermode_slots = {}
    prim_slots = {}
    env_slots = {}
    light_slots = {}
    compact_group_rows = []
    for first, triangles, group, override_first, override_count in group_rows:
        s = group.state
        compact_group_rows.append((
            first, triangles, group, override_first, override_count,
            intern((s.geometry_mode, s.geometry_clear), geometry_states,
                   geometry_slots),
            intern((s.combine_w0, s.combine_w1), combine_states, combine_slots),
            intern((s.othermode_h, s.othermode_l), othermode_states,
                   othermode_slots),
            intern(s.prim_color, prim_colors, prim_slots),
            intern(s.env_color, env_colors, env_slots),
            intern((s.light_color_1, s.light_color_2, s.light_mask),
                   light_states, light_slots),
        ))
    for name, values in (
        ("geometry state", geometry_states), ("combine state", combine_states),
        ("othermode state", othermode_states), ("prim color", prim_colors),
        ("env color", env_colors), ("light state", light_states),
    ):
        if len(values) > 256:
            raise SystemExit(f"entry {name} dictionary exceeds one-byte index")

    # Canonicalize byte-identical converted payloads independently of source
    # texture identity.  Two source states can legitimately differ in wrapping
    # or dimensions while pointing at the same converted bytes; descriptors
    # retain those state fields, only the immutable byte/palette arrays share
    # storage.
    texel_payloads: list[bytes] = []
    palette_payloads: list[tuple[int, ...]] = []
    texel_slots = {}
    palette_slots = {}
    texture_payload_refs = []
    for key in texture_keys:
        texture = textures_by_key[key]
        texel_index = intern(texture.texels, texel_payloads, texel_slots)
        palette_index = (
            intern(texture.palette, palette_payloads, palette_slots)
            if texture.palette else -1
        )
        texture_payload_refs.append((texel_index, palette_index))

    # P4 builds: a payload only P4-owned textures use is read at texture
    # preparation from nitro:/p4/entry_texels.bin (raw, 4-aligned), so the
    # eighteen contents' article texels cost no .main bytes in every scene
    # (NDS_ENTRY_EFFECT_COMPRESSION_FILE; the row's texels is 1 + offset).
    # P8 R3: so does a payload only startup-only textures use -- the fighters'
    # entries, prepared once at battle setup with the rest of the set and
    # never by the gameplay re-prepare (ndsRendererPrepareEntryEffectTextureSet
    # skip_startup); a payload a persistent texture shares stays resident.
    file_payloads: dict[int, int] = {}
    if p4 and texels_file is not None:
        owners = p4_texture_owners(p4, texture_keys, p4_root_first, groups)
        shared: set[int] = set()
        for slot, key in enumerate(texture_keys):
            if owners[slot] == 0 and not startup_only_texture_flags[slot]:
                shared.add(texture_payload_refs[slot][0])
        for slot, key in enumerate(texture_keys):
            index = texture_payload_refs[slot][0]
            if index in shared or index in file_payloads:
                continue
            if not texels_file:
                texels_file += b"P4TX"
            texels_file += b"\0" * (-len(texels_file) & 3)
            file_payloads[index] = len(texels_file)
            texels_file += texel_payloads[index]

    stored_texel_payloads: list[bytes] = []
    texel_compression: list[int] = []
    for index, payload in enumerate(texel_payloads):
        if index in file_payloads:
            stored_texel_payloads.append(b"")
            texel_compression.append(2)
            continue
        packed = lz10(payload)
        if unlz10(packed) != payload:
            raise ValueError("entry texture LZ10 round-trip mismatch")
        if len(packed) < len(payload):
            stored_texel_payloads.append(packed)
            texel_compression.append(1)
        else:
            stored_texel_payloads.append(payload)
            texel_compression.append(0)

    lines = [
        "/* Generated by scripts/3d_vfx/generate_nds_entry_effects.py. Do not edit. */",
        "/* Source fighter props/specials: no runtime N64 DL/vertex/texture decoding. */",
        f"/* G_LIGHTING per group: {lit_inherit} inherit the battle display's, {lit_clear} clear it, {lit_set} set it. */",
        "",
        f"#define NDS_ENTRY_EFFECT_ROOT_COUNT {len(roots)}u",
        f"#define NDS_ENTRY_EFFECT_GROUP_COUNT {len(groups)}u",
        f"#define NDS_ENTRY_EFFECT_VERTEX_COUNT {len(flat_vertices)}u",
        f"#define NDS_ENTRY_EFFECT_POSITION_COUNT {len(positions)}u",
        f"#define NDS_ENTRY_EFFECT_S_COUNT {len(s_values)}u",
        f"#define NDS_ENTRY_EFFECT_T_COUNT {len(t_values)}u",
        f"#define NDS_ENTRY_EFFECT_COLOR_COUNT {len(colors)}u",
        f"#define NDS_ENTRY_EFFECT_CROSS_MATRIX_CORNER_COUNT {cross_matrix_corners}u",
        f"#define NDS_ENTRY_EFFECT_GEOMETRY_STATE_COUNT {len(geometry_states)}u",
        f"#define NDS_ENTRY_EFFECT_COMBINE_STATE_COUNT {len(combine_states)}u",
        f"#define NDS_ENTRY_EFFECT_OTHERMODE_STATE_COUNT {len(othermode_states)}u",
        f"#define NDS_ENTRY_EFFECT_PRIM_COLOR_COUNT {len(prim_colors)}u",
        f"#define NDS_ENTRY_EFFECT_ENV_COLOR_COUNT {len(env_colors)}u",
        f"#define NDS_ENTRY_EFFECT_LIGHT_STATE_COUNT {len(light_states)}u",
        f"#define NDS_ENTRY_EFFECT_TEXTURE_COUNT {len(texture_keys)}u",
        f"#define NDS_ENTRY_EFFECT_STARTUP_ONLY_TEXTURE_COUNT {len(startup_only_texture_keys)}u",
        f"#define NDS_ENTRY_EFFECT_STARTUP_ONLY_TEXTURE_BYTES {startup_only_texture_bytes}u",
        f"#define NDS_ENTRY_EFFECT_MARIO_ROOT_COUNT {len(MARIO_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_FOX_ROOT_FIRST {len(MARIO_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_DONKEY_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_SAMUS_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_CAPTAIN_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_LINK_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_LINK_SPIN_WEAPON_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_LINK_BOOMERANG_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_SHIELD_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_SHIELD_ROOT_COUNT {len(SHIELD_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_REFLECTOR_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_REFLECTOR_ROOT_COUNT {len(REFLECTOR_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_CATCH_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_CATCH_ROOT_COUNT {len(CATCH_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_KO_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_KO_ROOT_COUNT {len(KO_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_REFLECTBREAK_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS) + len(KO_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_REFLECTBREAK_ROOT_COUNT {len(REFLECTBREAK_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_MBALLRAYS_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS) + len(KO_ROOTS) + len(REFLECTBREAK_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_MBALLRAYS_ROOT_COUNT {len(MBALLRAYS_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_KIRBY_CUTTER_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS) + len(KO_ROOTS) + len(REFLECTBREAK_ROOTS) + len(MBALLRAYS_ROOTS) + len(ITEM_GET_SWIRL_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_KIRBY_CUTTER_ROOT_COUNT {len(KIRBY_CUTTER_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_KIRBY_CUTTER_WEAPON_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS) + len(KO_ROOTS) + len(REFLECTBREAK_ROOTS) + len(MBALLRAYS_ROOTS) + len(ITEM_GET_SWIRL_ROOTS) + len(KIRBY_CUTTER_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_KIRBY_CUTTER_WEAPON_ROOT_COUNT {len(KIRBY_CUTTER_WEAPON_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_SAMUS_GRAPPLE_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS) + len(KO_ROOTS) + len(REFLECTBREAK_ROOTS) + len(MBALLRAYS_ROOTS) + len(ITEM_GET_SWIRL_ROOTS) + len(KIRBY_CUTTER_ROOTS) + len(KIRBY_CUTTER_WEAPON_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_SAMUS_GRAPPLE_ROOT_COUNT {len(SAMUS_GRAPPLE_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_SAMUS_GRAPPLE_TEXTURE0_SLOT {(samus_grapple_texture_slots[0] if samus_grapple_texture_slots is not None else 0)}u",
        f"#define NDS_ENTRY_EFFECT_SAMUS_GRAPPLE_TEXTURE1_SLOT {(samus_grapple_texture_slots[1] if samus_grapple_texture_slots is not None else 0)}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_KICK_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS) + len(KO_ROOTS) + len(REFLECTBREAK_ROOTS) + len(MBALLRAYS_ROOTS) + len(ITEM_GET_SWIRL_ROOTS) + len(KIRBY_CUTTER_ROOTS) + len(KIRBY_CUTTER_WEAPON_ROOTS) + len(SAMUS_GRAPPLE_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_KICK_ROOT_COUNT {len(FALCON_KICK_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_KICK_TEXTURE0_SLOT {(falcon_kick_texture_slots[0] if falcon_kick_texture_slots is not None else 0)}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_KICK_TEXTURE1_SLOT {(falcon_kick_texture_slots[1] if falcon_kick_texture_slots is not None else 0)}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_PUNCH_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS) + len(KO_ROOTS) + len(REFLECTBREAK_ROOTS) + len(MBALLRAYS_ROOTS) + len(ITEM_GET_SWIRL_ROOTS) + len(KIRBY_CUTTER_ROOTS) + len(KIRBY_CUTTER_WEAPON_ROOTS) + len(SAMUS_GRAPPLE_ROOTS) + len(FALCON_KICK_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_PUNCH_ROOT_COUNT {len(FALCON_PUNCH_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_YOSHI_EGG_ROOT_FIRST {len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) + len(LINK_SPECIAL3_ROOTS) + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS) + len(CATCH_ROOTS) + len(KO_ROOTS) + len(REFLECTBREAK_ROOTS) + len(MBALLRAYS_ROOTS) + len(ITEM_GET_SWIRL_ROOTS) + len(KIRBY_CUTTER_ROOTS) + len(KIRBY_CUTTER_WEAPON_ROOTS) + len(SAMUS_GRAPPLE_ROOTS) + len(FALCON_KICK_ROOTS) + len(FALCON_PUNCH_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_YOSHI_EGG_ROOT_COUNT {len(YOSHI_EGG_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_CRATE_PIECE_ROOT_FIRST {crate_piece_first}u",
        f"#define NDS_ENTRY_EFFECT_CRATE_PIECE_ROOT_COUNT {len(CRATE_PIECE_ROOTS)}u",
        f"#define NDS_ENTRY_EFFECT_BOMB_PIECE_ROOT_FIRST {bomb_piece_first}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_PUNCH_TEXTURE0_SLOT {(falcon_punch_texture_slots[0] if falcon_punch_texture_slots is not None else 0)}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_PUNCH_TEXTURE1_SLOT {(falcon_punch_texture_slots[1] if falcon_punch_texture_slots is not None else 0)}u",
        f"#define NDS_ENTRY_EFFECT_FALCON_PUNCH_TEXTURE2_SLOT {(falcon_punch_texture_slots[2] if falcon_punch_texture_slots is not None else 0)}u",
        "",
    ]
    if p4:
        # Remix's own files come after the original's 0x000-0x853, so a P4
        # root never shares an asset with an original root.
        p4_asset_min = min(p4_root.row["file_id"] for p4_root in p4)
        if p4_asset_min <= 0x853:
            raise SystemExit(f"P4 article asset 0x{p4_asset_min:x} is an original file id")
        lines += [
            f"#define NDS_ENTRY_EFFECT_P4_ROOT_FIRST {p4_root_first}u",
            f"#define NDS_ENTRY_EFFECT_P4_ROOT_COUNT {len(p4)}u",
            f"#define NDS_ENTRY_EFFECT_P4_ASSET_MIN 0x{p4_asset_min:04x}u",
            "",
        ]
    lines.append("static const NDSEntryEffectPosition sNdsEntryEffectPositions[NDS_ENTRY_EFFECT_POSITION_COUNT] = {")
    for x, y, z in positions:
        lines.append(f"    {{ {x}, {y}, {z} }},")
    lines.append("};")
    lines.append("")
    lines.append("static const s16 sNdsEntryEffectS[NDS_ENTRY_EFFECT_S_COUNT] = {")
    for i in range(0, len(s_values), 16):
        lines.append("    " + ", ".join(str(x) for x in s_values[i:i + 16]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("static const s16 sNdsEntryEffectT[NDS_ENTRY_EFFECT_T_COUNT] = {")
    for i in range(0, len(t_values), 16):
        lines.append("    " + ", ".join(str(x) for x in t_values[i:i + 16]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("static const NDSEntryEffectColor sNdsEntryEffectColors[NDS_ENTRY_EFFECT_COLOR_COUNT] = {")
    for r, g, b, a in colors:
        lines.append(f"    {{ {r}u, {g}u, {b}u, {a}u }},")
    lines.append("};")
    lines.append("")
    # The texcoord dictionaries index as u8 unless a P4 packet outgrows them
    # (Wolf's Wolfen alone adds ~60 S values); the runtime reads the type
    # through NDS_ENTRY_EFFECT_UV_INDEX_T (u8 unless defined here).
    uv_index_type = "u8" if max(len(s_values), len(t_values)) <= 256 else "u16"
    if uv_index_type != "u8":
        lines.append(f"#define NDS_ENTRY_EFFECT_UV_INDEX_T {uv_index_type}")
        lines.append("")
    # P4 builds: each content's article corners are one block of the four
    # index rows in nitro:/p4/entry_corners.bin, loaded per match for the
    # contents in it (ndsRendererEntryP4CornersLoad); the packet keeps the
    # original roots' rows. A content's groups are contiguous, after every
    # original group.
    base_corners = len(corner_position)
    corner_blocks: dict[int, list[int]] = {}
    if p4 and corners_file is not None:
        for first, triangles, group, _, _ in group_rows:
            root = group.state.root_index
            if root < p4_root_first:
                if first + 3 * triangles > base_corners:
                    base_corners = first + 3 * triangles
                continue
            content = p4[root - p4_root_first].content_id
            block = corner_blocks.setdefault(content, [first, first])
            if first != block[1]:
                raise SystemExit(f"P4 content {content}'s entry groups are not contiguous")
            block[1] = first + 3 * triangles
        if corner_blocks:
            base_corners = min(b[0] for b in corner_blocks.values())
            for first, triangles, group, _, _ in group_rows:
                if group.state.root_index < p4_root_first and first + 3 * triangles > base_corners:
                    raise SystemExit("an original entry group follows the P4 groups")
    count_macro = "NDS_ENTRY_EFFECT_VERTEX_COUNT"
    if corners_file is not None:
        count_macro = "NDS_ENTRY_EFFECT_BASE_VERTEX_COUNT"
        lines.append(f"#define NDS_ENTRY_EFFECT_BASE_VERTEX_COUNT {base_corners}u")
        lines.append("")
    uv_bytes = 1 if uv_index_type == "u8" else 2
    for name, values, index_type in (
        ("Position", corner_position, "u16"),
        ("S", corner_s, uv_index_type),
        ("T", corner_t, uv_index_type),
        ("Color", corner_color, "u16"),
    ):
        lines.append(
            f"static const {index_type} "
            f"sNdsEntryEffectCorner{name}[{count_macro}] = {{"
        )
        for i in range(0, base_corners, 24):
            lines.append("    " + ", ".join(f"{x}u" for x in values[i:min(i + 24, base_corners)]) + ",")
        lines.append("};")
        lines.append("")
    if corner_blocks:
        if uv_bytes != 2:
            raise SystemExit("P4 corner blocks expect u16 texcoord indices")
        rows = {}
        for content, (first, end) in sorted(corner_blocks.items()):
            if not corners_file:
                corners_file += b"P4CR"
            corners_file += b"\0" * (-len(corners_file) & 3)
            rows[content] = (first, end - first, len(corners_file))
            for values in (corner_position, corner_s, corner_t, corner_color):
                corners_file += struct.pack(f"<{end - first}H", *values[first:end])
        p5_gkinds = {}
        for p4_root in p4:
            if p4_root.content_id >= P5_CONTENT_BASE:
                p5_gkinds[p4_root.content_id] = p4_root.row["stage_gkind"]
        if p5_gkinds:
            if sorted(p5_gkinds) != list(range(P5_CONTENT_BASE, P5_CONTENT_BASE + len(p5_gkinds))):
                raise SystemExit("P5 stage article contents are not contiguous")
            lines += [
                "/* P5: the Remix stages' hazard item roots, one content per stage",
                " * from NDS_ENTRY_EFFECT_P5_CONTENT_BASE, each in the match only on",
                " * its ground kind (scripts/p5/p5_articles.py). */",
                f"#define NDS_ENTRY_EFFECT_P5_CONTENT_BASE {P5_CONTENT_BASE}u",
                f"#define NDS_ENTRY_EFFECT_P5_STAGE_COUNT {len(p5_gkinds)}u",
                "_Static_assert(NDS_P4_CONTENT_MAX_ID < NDS_ENTRY_EFFECT_P5_CONTENT_BASE,",
                "               \"P4 contents reach the P5 stage article ids\");",
                "static const u8 sNdsEntryEffectP5StageGkind[NDS_ENTRY_EFFECT_P5_STAGE_COUNT] = { "
                + ", ".join(f"{p5_gkinds[c]}u" for c in sorted(p5_gkinds)) + " };",
            ]
        slots = ("(NDS_ENTRY_EFFECT_P5_CONTENT_BASE + NDS_ENTRY_EFFECT_P5_STAGE_COUNT)"
                 if p5_gkinds else "(NDS_P4_CONTENT_MAX_ID + 1u)")
        lines += [
            "/* Each P4 content's article corners: first corner, count and the byte",
            " * offset of its block (position, s, t and colour rows, u16 each) in",
            " * nitro:/p4/entry_corners.bin; count 0: none. */",
            "#define NDS_ENTRY_EFFECT_P4_CORNER_BLOCKS 1",
            f"#define NDS_ENTRY_EFFECT_P4_CONTENT_SLOTS {slots}",
            "typedef struct NDSEntryEffectP4CornerBlock",
            "{",
            "    u16 first;",
            "    u16 count;",
            "    u32 offset;",
            "} NDSEntryEffectP4CornerBlock;",
            "static const NDSEntryEffectP4CornerBlock "
            "sNdsEntryEffectP4CornerBlocks[NDS_ENTRY_EFFECT_P4_CONTENT_SLOTS] = {",
        ]
        for content, (first, count, offset) in sorted(rows.items()):
            lines.append(f"    [{content}] = {{ {first}u, {count}u, {offset}u }},")
        lines += ["};", ""]
        lines += p4_entry_run_lines(p4, p4_root_first, group_rows, rows)

    # Only corners whose RSP cache slot was loaded under an earlier DObj root
    # need an override; the group root is the exact source default.
    lines.append("static const u16 sNdsEntryEffectMatrixOverrideCorner[NDS_ENTRY_EFFECT_CROSS_MATRIX_CORNER_COUNT] = {")
    for i in range(0, len(matrix_overrides), 18):
        lines.append("    " + ", ".join(f"{corner}u" for corner, _ in matrix_overrides[i:i + 18]) + ",")
    lines.append("};")
    lines.append("static const u8 sNdsEntryEffectMatrixOverrideRoot[NDS_ENTRY_EFFECT_CROSS_MATRIX_CORNER_COUNT] = {")
    for i in range(0, len(matrix_overrides), 24):
        lines.append("    " + ", ".join(f"{root}u" for _, root in matrix_overrides[i:i + 24]) + ",")
    lines.append("};")
    lines.append("")

    def emit_pair_table(name: str, values: list[tuple[int, int]], count_macro: str):
        lines.append(f"static const NDSEntryEffectPairState {name}[{count_macro}] = {{")
        for a, b in values:
            lines.append(f"    {{ 0x{a:08x}u, 0x{b:08x}u }},")
        lines.append("};")
        lines.append("")

    emit_pair_table("sNdsEntryEffectGeometryStates", geometry_states,
                    "NDS_ENTRY_EFFECT_GEOMETRY_STATE_COUNT")
    emit_pair_table("sNdsEntryEffectCombineStates", combine_states,
                    "NDS_ENTRY_EFFECT_COMBINE_STATE_COUNT")
    emit_pair_table("sNdsEntryEffectOthermodeStates", othermode_states,
                    "NDS_ENTRY_EFFECT_OTHERMODE_STATE_COUNT")
    for name, values, macro in (
        ("sNdsEntryEffectPrimColors", prim_colors, "NDS_ENTRY_EFFECT_PRIM_COLOR_COUNT"),
        ("sNdsEntryEffectEnvColors", env_colors, "NDS_ENTRY_EFFECT_ENV_COLOR_COUNT"),
    ):
        lines.append(f"static const u32 {name}[{macro}] = {{")
        lines.append("    " + ", ".join(f"0x{x:08x}u" for x in values) + ",")
        lines.append("};")
        lines.append("")
    lines.append("static const NDSEntryEffectPairState sNdsEntryEffectLightColors[NDS_ENTRY_EFFECT_LIGHT_STATE_COUNT] = {")
    for color1, color2, _mask in light_states:
        lines.append(f"    {{ 0x{color1:08x}u, 0x{color2:08x}u }},")
    lines.append("};")
    lines.append("static const u8 sNdsEntryEffectLightMasks[NDS_ENTRY_EFFECT_LIGHT_STATE_COUNT] = {")
    lines.append("    " + ", ".join(f"{mask}u" for _, _, mask in light_states) + ",")
    lines.append("};")
    lines.append("")

    # Per-group write masks in sNdsEntryEffectGroups order.  Runtime merges
    # (incoming & ~mask) | (baked & mask) for OtherMode H/L and takes the
    # incoming prim/env only when the corresponding COLOR_WRITE_* bit is
    # clear.  The group struct layout is untouched; these run parallel.
    lines.append("static const u8 sNdsEntryEffectColorWriteMasks[NDS_ENTRY_EFFECT_GROUP_COUNT] = {")
    for (first, triangles, group, override_first, override_count,
         geometry_state, combine_state, othermode_state, prim_index,
         env_index, light_state) in compact_group_rows:
        lines.append(f"    {group.state.color_write_mask}u,")
    lines.append("};")
    lines.append("")
    lines.append("static const NDSEntryEffectPairState sNdsEntryEffectOtherModeWriteMasks[NDS_ENTRY_EFFECT_GROUP_COUNT] = {")
    for (first, triangles, group, override_first, override_count,
         geometry_state, combine_state, othermode_state, prim_index,
         env_index, light_state) in compact_group_rows:
        lines.append(
            f"    {{ 0x{group.state.othermode_h_mask:08x}u, "
            f"0x{group.state.othermode_l_mask:08x}u }},"
        )
    lines.append("};")
    lines.append("")

    lines.append("static const NDSEntryEffectGroup sNdsEntryEffectGroups[NDS_ENTRY_EFFECT_GROUP_COUNT] = {")
    for (first, triangles, group, override_first, override_count,
         geometry_state, combine_state, othermode_state, prim_index,
         env_index, light_state) in compact_group_rows:
        s = group.state
        slot = TEX_NONE if s.texture_key is None else texture_slot[s.texture_key]
        key = s.texture_key
        cms = key.cms if key else 0
        cmt = key.cmt if key else 0
        masks = key.masks if key else 0
        maskt = key.maskt if key else 0
        lines.append(
            "    { "
            f"{first}u, {triangles}u, {override_first}u, {slot}u, {s.root_index}u, "
            f"{geometry_state}u, {combine_state}u, {othermode_state}u, "
            f"{prim_index}u, {env_index}u, {light_state}u, "
            f"{cms}u, {cmt}u, {masks}u, {maskt}u, {override_count}u, "
            f"{s.material_slot}u }},"
        )
    lines.append("};")
    lines.append("")

    lines.append("static const NDSEntryEffectRoot sNdsEntryEffectRoots[NDS_ENTRY_EFFECT_ROOT_COUNT] = {")
    for root_index, root in enumerate(roots):
        indices = root_groups[root_index]
        first = indices[0] if indices else 0
        count = len(indices)
        lines.append(f"    {{ 0x{root:04x}u, {first}u, {count}u }},")
    lines.append("};")
    lines.append("")

    for slot, payload in enumerate(stored_texel_payloads):
        if slot in file_payloads:
            continue
        lines.extend(c_bytes(f"sNdsEntryEffectTexels{slot}", payload))
        lines.append("")
    for slot, palette in enumerate(palette_payloads):
        lines.append(f"static const u16 sNdsEntryEffectPalette{slot}[{len(palette)}] = {{")
        lines.append("    " + ", ".join(f"0x{x & 0x7fff:04x}u" for x in palette) + ",")
        lines.append("};")
        lines.append("")

    lines.append("static const u8 sNdsEntryEffectTextureStartupOnly[NDS_ENTRY_EFFECT_TEXTURE_COUNT] = {")
    for i in range(0, len(startup_only_texture_flags), 24):
        lines.append(
            "    " + ", ".join(
                f"{flag}u" for flag in startup_only_texture_flags[i:i + 24]
            ) + ","
        )
    lines.append("};")
    lines.append("")

    lines.append("static const NDSEntryEffectTexture sNdsEntryEffectTextures[NDS_ENTRY_EFFECT_TEXTURE_COUNT] = {")
    for slot, key in enumerate(texture_keys):
        texture = textures_by_key[key]
        texel_index, palette_index = texture_payload_refs[slot]
        compression = texel_compression[texel_index]
        # repack_paletted reserves index 0 for transparency only when the
        # canonical source image actually contains alpha-0 texels.  Opaque CI4
        # images are also allowed to use palette slot 0 as a real colour (both
        # Mario pipe textures do).  Carry that distinction into the runtime --
        # blindly setting DS COLOR0_TRANSPARENT punches literal holes wherever
        # an opaque source texture legitimately samples index 0.
        color0_transparent = (
            texture.ds_format == TEX_PAL16
            and len(texture.palette) != 0
            and texture.palette[0] == 0
        )
        palette_expr = (
            f"sNdsEntryEffectPalette{palette_index}" if palette_index >= 0 else "NULL"
        )
        texels_expr = (
            f"(const u8 *)(uintptr_t){file_payloads[texel_index] + 1}u, "
            f"{len(texel_payloads[texel_index])}u"
            if texel_index in file_payloads else
            f"sNdsEntryEffectTexels{texel_index}, sizeof(sNdsEntryEffectTexels{texel_index})"
        )
        lines.append(
            "    { "
            f"{texels_expr}, "
            f"{palette_expr}, {len(texture.palette)}u, "
            f"{key.upload_width}u, {key.upload_height}u, {texture.ds_format}u, "
            f"{1 if color0_transparent else 0}u, {compression}u }},"
        )
    lines.append("};")
    lines.append("")
    if p4:
        lines += emit_p4_tables(p4, texture_keys, texture_slot, p4_root_first, groups)
    return "\n".join(lines) + "\n"


# TEXID frames a P4 root row can select (Peach's turnip uses faces 3-6;
# Dedede's Waddle Dee and Doo all nine). Ten keeps the row 28 bytes.
P4_VARIANT_SLOTS = 10


def p4_texture_owners(p4: list[P4Root], texture_keys: list, p4_root_first: int,
                      groups: list) -> list[int]:
    """Per texture, the one P4 content whose roots alone use it (its groups'
    and TEXID frames'), else 0."""
    key_contents: dict = {}
    for group in groups:
        if group.state.texture_key is None:
            continue
        index = group.state.root_index
        content = p4[index - p4_root_first].content_id if index >= p4_root_first else 0
        key_contents.setdefault(group.state.texture_key, set()).add(content)
    for p4_root in p4:
        if p4_root.row["texid"] is not None:
            for compiler in [p4_root.compiler] + p4_root.variants:
                (key,) = tuple(compiler.textures)
                key_contents.setdefault(key, set()).add(p4_root.content_id)
    owners = []
    for key in texture_keys:
        contents = key_contents.get(key, {0})
        owners.append(next(iter(contents)) if len(contents) == 1 else 0)
    return owners


def emit_p4_tables(p4: list[P4Root], texture_keys: list, texture_slot: dict,
                   p4_root_first: int, groups: list) -> list[str]:
    """The P4 rows the runtime reads beside the shared tables: each article
    root's admission (content special-file slot, asset, TEXID frames) and
    which textures only one content's roots use."""
    storages = sorted({p4_root.row["storage"] for p4_root in p4
                       if p4_root.row["storage"] is not None})
    lines = [
        "/* P4 content article roots (scripts/p4/p4_articles.py), after every",
        " * original root. The runtime admits a list as *storage + its root's",
        " * source_offset; a TEXID root draws variant_slots[texture_id_curr].",
        " * A model-part sidecar (storage NULL, its joint in sidecar_joint) is",
        " * drawn by the fighter renderer beside the body, never admitted. */",
    ]
    lines += [f"extern void *{name};" for name in storages]
    lines += [f"#define NDS_ENTRY_EFFECT_P4_VARIANT_SLOTS {P4_VARIANT_SLOTS}u"]
    lines += [
        "typedef struct NDSEntryEffectP4Root",
        "{",
        "    void **storage;",
        "    u16 asset_id;",
        "    u8 content;",
        "    u8 variant_count;",
        "    u16 mobj_flags;",
        "    u8 sidecar_joint;",
        "    /* Bit 0: the MObj's palette_id follows its TEXID (frame i was baked",
        "     * with palette i), else palette 0. Bit 1: a list with no TEXID",
        "     * frames takes its TLUT (palette 0 baked) or its colours from the",
        "     * MObj's segment-E branch, so its draw needs the live material.",
        "     * Bit 2: via names a place in the root's file, not the root (Crash's",
        "     * dig effect file base, Peach's turnip tree): the root is that place",
        "     * less via_bias plus source_offset. */",
        "    u8 material_flags;",
        "    u8 variant_slots[NDS_ENTRY_EFFECT_P4_VARIANT_SLOTS];",
        "    /* Nonzero: 1 + the storage file's offset of the pointer that names",
        "     * the root (a root in a file the special file depends on). */",
        "    u16 via;",
        "    u16 via_bias;",
        "} NDSEntryEffectP4Root;",
        "static const NDSEntryEffectP4Root "
        "sNdsEntryEffectP4Roots[NDS_ENTRY_EFFECT_P4_ROOT_COUNT] = {",
    ]
    for p4_root in p4:
        slots = []
        if p4_root.row["texid"] is not None:
            for compiler in [p4_root.compiler] + p4_root.variants:
                (key,) = tuple(compiler.textures)
                slots.append(texture_slot[key])
        if len(slots) > P4_VARIANT_SLOTS:
            raise SystemExit(f"P4 {p4_root.row['content']} {p4_root.row['article']}: "
                             f"{len(slots)} TEXID frames, the runtime row holds "
                             f"{P4_VARIANT_SLOTS}")
        flags = p4_root.row["texid"]["flags"] if p4_root.row["texid"] is not None else 0
        padded = slots + [0] * (P4_VARIANT_SLOTS - len(slots))
        storage = p4_root.row["storage"]
        sidecar = p4_root.row.get("sidecar_joint")
        lines.append(
            f"    {{ {('&' + storage) if storage else 'NULL'}, 0x{p4_root.row['file_id']:04x}u, "
            f"{p4_root.content_id}u, {len(slots)}u, 0x{flags:04x}u, "
            f"{0xFF if sidecar is None else sidecar}u, "
            f"{(1 if (p4_root.row['texid'] or {}).get('palettes') else 0) | (2 if (p4_root.row.get('palette') or p4_root.row.get('material')) else 0) | (4 if p4_root.row.get('via_base') else 0)}u, "
            f"{{ {', '.join(f'{s}u' for s in padded)} }}, {p4_root.row.get('via', 0)}u, "
            f"{p4_root.row.get('via_bias', 0)}u }}, "
            f"/* {p4_root.row['content']} {p4_root.row['article']} +0x{p4_root.row['offset']:x} */")
    lines += ["};", "",
              "/* Textures only one P4 content's roots use: prepared only when it is",
              " * in the match (0: always). */",
              "static const u8 sNdsEntryEffectTextureP4Content[NDS_ENTRY_EFFECT_TEXTURE_COUNT] = {"]
    owners = p4_texture_owners(p4, texture_keys, p4_root_first, groups)
    for i in range(0, len(owners), 24):
        lines.append("    " + ", ".join(f"{o}u" for o in owners[i:i + 24]) + ",")
    lines += ["};", ""]
    return lines


def main() -> None:
    check_only = False
    p4_paths: list[Path] = []
    p4_out: Path | None = None
    argv = sys.argv[1:]
    if argv == ["--check"]:
        check_only = True
    elif argv and argv[0] == "--p4":
        # P4 builds: every enabled content's articles.json (p4_articles.py),
        # appended after the original roots into a build-directory packet
        # that replaces the tracked one (nds_renderer_assets.c).
        if "--out" not in argv or argv.index("--out") != len(argv) - 2:
            raise SystemExit("usage: generate_nds_entry_effects.py --p4 ARTICLES... --out PATH")
        p4_paths = [Path(p) for p in argv[1:argv.index("--out")]]
        p4_out = Path(argv[-1])
    elif argv:
        raise SystemExit("usage: generate_nds_entry_effects.py [--check | --p4 ARTICLES... --out PATH]")
    resources = {
        spec.file_id: census.load_o2r(ROOT, spec)
        for spec in (
            MARIO, FOX, DONKEY, SAMUS, CAPTAIN, CAPTAIN_SPECIAL3, LINK_SPECIAL2,
            LINK_MODEL, LINK_SPECIAL3, EXTERN109, SHIELD, REFLECTOR, CATCH,
            MBALLRAYS, KIRBY_SPECIAL2, KIRBY_MODEL, YOSHI_MODEL, CRATE_PIECE,
            BOMB_PIECE
        )
    }
    falcon_kick_texture_offsets = source_mobjsub_texture_offsets(
        resources[CAPTAIN.file_id], FALCON_KICK_MOBJSUB_OFFSET, 2, 2)
    if falcon_kick_texture_offsets != FALCON_KICK_EXPECTED_TEXTURE_OFFSETS:
        raise SystemExit(
            "Falcon Kick source MObjSub TEXID images changed: "
            f"{falcon_kick_texture_offsets!r}")
    falcon_punch_texture_offsets = source_mobjsub_texture_offsets(
        resources[CAPTAIN_SPECIAL3.file_id], FALCON_PUNCH_MOBJSUB_OFFSET, 1, 3)
    if falcon_punch_texture_offsets != FALCON_PUNCH_EXPECTED_TEXTURE_OFFSETS:
        raise SystemExit(
            "Falcon Punch source MObjSub TEXID images changed: "
            f"{falcon_punch_texture_offsets!r}")
    mario = Compiler(resources[MARIO.file_id], resources)
    mario.compile_roots(MARIO_ROOTS, 0)
    fox = Compiler(resources[FOX.file_id], resources)
    fox.compile_roots(FOX_ROOTS, len(MARIO_ROOTS))
    donkey = Compiler(resources[DONKEY.file_id], resources)
    donkey.compile_roots(DONKEY_ROOTS, len(MARIO_ROOTS) + len(FOX_ROOTS))
    samus = Compiler(resources[SAMUS.file_id], resources)
    samus.compile_roots(
        SAMUS_ROOTS,
        len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS),
    )
    captain = Compiler(resources[CAPTAIN.file_id], resources)
    captain.compile_roots(
        CAPTAIN_ROOTS,
        len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) + len(SAMUS_ROOTS),
    )
    link_special2 = Compiler(resources[LINK_SPECIAL2.file_id], resources)
    link_special2.compile_effects(
        tuple((root,) for root in LINK_SPECIAL2_ROOTS),     # wave, beam, spin
        len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) +
        len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS),
        LINK_ENTRY_WAVE_TEXTURE_SIZES,
    )
    link_model = Compiler(resources[LINK_MODEL.file_id], resources)
    link_model.compile_roots(
        LINK_MODEL_SPIN_ROOTS,
        len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) +
        len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS),
    )
    link_special3 = Compiler(resources[LINK_SPECIAL3.file_id], resources)
    link_special3.compile_roots(
        LINK_SPECIAL3_ROOTS,
        len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) +
        len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) + len(LINK_SPECIAL2_ROOTS) +
        len(LINK_MODEL_SPIN_ROOTS),
    )
    shield_base = (len(MARIO_ROOTS) + len(FOX_ROOTS) + len(DONKEY_ROOTS) +
                   len(SAMUS_ROOTS) + len(CAPTAIN_ROOTS) +
                   len(LINK_SPECIAL2_ROOTS) + len(LINK_MODEL_SPIN_ROOTS) +
                   len(LINK_SPECIAL3_ROOTS))
    shield = Compiler(resources[SHIELD.file_id], resources)
    shield.compile_roots(SHIELD_ROOTS, shield_base)
    reflector = Compiler(resources[REFLECTOR.file_id], resources)
    reflector.compile_roots(REFLECTOR_ROOTS, shield_base + len(SHIELD_ROOTS))
    catch_base = shield_base + len(SHIELD_ROOTS) + len(REFLECTOR_ROOTS)
    catch = Compiler(resources[CATCH.file_id], resources)
    catch.compile_roots(CATCH_ROOTS, catch_base)
    ko_base = catch_base + len(CATCH_ROOTS)
    ko = Compiler(resources[CATCH.file_id], resources)
    ko.compile_roots(KO_ROOTS, ko_base)
    reflectbreak_base = ko_base + len(KO_ROOTS)
    reflectbreak = Compiler(resources[CATCH.file_id], resources)
    reflectbreak.compile_roots(REFLECTBREAK_ROOTS, reflectbreak_base)
    mballrays_base = reflectbreak_base + len(REFLECTBREAK_ROOTS)
    mballrays = Compiler(resources[MBALLRAYS.file_id], resources)
    mballrays.compile_effects((MBALLRAYS_ROOTS, ITEM_GET_SWIRL_ROOTS), mballrays_base)
    kirby_cutter_base = mballrays_base + len(MBALLRAYS_ROOTS) + len(ITEM_GET_SWIRL_ROOTS)
    kirby_cutter = Compiler(resources[KIRBY_SPECIAL2.file_id], resources)
    kirby_cutter.compile_effects(KIRBY_SPECIAL2_EFFECTS, kirby_cutter_base)
    kirby_cutter_weapon_base = kirby_cutter_base + len(KIRBY_CUTTER_ROOTS)
    kirby_cutter_weapon = Compiler(resources[KIRBY_MODEL.file_id], resources)
    kirby_cutter_weapon.compile_roots(
        KIRBY_CUTTER_WEAPON_ROOTS, kirby_cutter_weapon_base
    )
    samus_grapple_base = kirby_cutter_weapon_base + len(KIRBY_CUTTER_WEAPON_ROOTS)
    samus_grapple = Compiler(
        resources[SAMUS.file_id], resources,
        material_images={0: (
            census.PointerRef(SAMUS.file_id, SAMUS_GRAPPLE_TEXTURE_OFFSETS[0]),
            FMT_IA, SIZ_16B, 16,
        )},
    )
    samus_grapple.compile_roots(SAMUS_GRAPPLE_ROOTS, samus_grapple_base)
    samus_grapple_alt = Compiler(
        resources[SAMUS.file_id], resources,
        material_images={0: (
            census.PointerRef(SAMUS.file_id, SAMUS_GRAPPLE_TEXTURE_OFFSETS[1]),
            FMT_IA, SIZ_16B, 16,
        )},
    )
    samus_grapple_alt.compile_roots(SAMUS_GRAPPLE_ROOTS, samus_grapple_base)
    if len(samus_grapple.groups) != len(samus_grapple_alt.groups):
        raise SystemExit("Samus grapple TEXID frames changed group cardinality")
    for primary_group, alt_group in zip(
            samus_grapple.groups, samus_grapple_alt.groups):
        if (primary_group.corners != alt_group.corners or
                primary_group.matrix_roots != alt_group.matrix_roots or
                replace(primary_group.state, texture_key=None) !=
                replace(alt_group.state, texture_key=None)):
            raise SystemExit(
                "Samus grapple TEXID frames changed immutable geometry/state")
        if (primary_group.state.material_slot != 0 or
                primary_group.state.texture_key is None or
                alt_group.state.texture_key is None):
            raise SystemExit("Samus grapple lost its live material/texture contract")
        if (replace(primary_group.state.texture_key, image_offset=0) !=
                replace(alt_group.state.texture_key, image_offset=0)):
            raise SystemExit(
                "Samus grapple TEXID frames changed texture state beyond image identity")
    falcon_kick_base = samus_grapple_base + len(SAMUS_GRAPPLE_ROOTS)
    falcon_kick = Compiler(
        resources[CAPTAIN.file_id], resources,
        material_images={0: (
            census.PointerRef(CAPTAIN.file_id, falcon_kick_texture_offsets[0]),
            FMT_CI, SIZ_4B, 48,
        )},
        material_texture_sizes={0: (48, 48)},
    )
    falcon_kick.compile_roots(FALCON_KICK_ROOTS, falcon_kick_base)
    falcon_kick_alt = Compiler(
        resources[CAPTAIN.file_id], resources,
        material_images={0: (
            census.PointerRef(CAPTAIN.file_id, falcon_kick_texture_offsets[1]),
            FMT_CI, SIZ_4B, 48,
        )},
        material_texture_sizes={0: (48, 48)},
    )
    falcon_kick_alt.compile_roots(FALCON_KICK_ROOTS, falcon_kick_base)
    for primary_group, alt_group in zip(falcon_kick.groups, falcon_kick_alt.groups):
        if (primary_group.corners != alt_group.corners or
                primary_group.matrix_roots != alt_group.matrix_roots or
                replace(primary_group.state, texture_key=None) !=
                replace(alt_group.state, texture_key=None)):
            raise SystemExit("Falcon Kick TEXID frames changed immutable geometry/state")
        if (primary_group.state.material_slot != 0 or
                primary_group.state.texture_key is None or alt_group.state.texture_key is None):
            raise SystemExit("Falcon Kick lost its live material/texture contract")
        if (replace(primary_group.state.texture_key, image_offset=0) !=
                replace(alt_group.state.texture_key, image_offset=0)):
            raise SystemExit("Falcon Kick TEXID frames changed texture state beyond image identity")

    falcon_punch_base = falcon_kick_base + len(FALCON_KICK_ROOTS)
    falcon_punch_variants = []
    for image_offset in falcon_punch_texture_offsets:
        variant = Compiler(
            resources[CAPTAIN_SPECIAL3.file_id], resources,
            material_images={0: (
                census.PointerRef(CAPTAIN_SPECIAL3.file_id, image_offset),
                FMT_CI, SIZ_4B, 32,
            )},
            material_texture_sizes={0: (32, 32)},
        )
        variant.compile_roots(FALCON_PUNCH_ROOTS, falcon_punch_base)
        falcon_punch_variants.append(variant)
    falcon_punch = falcon_punch_variants[0]
    for alt_variant in falcon_punch_variants[1:]:
        for primary_group, alt_group in zip(falcon_punch.groups, alt_variant.groups):
            if (primary_group.corners != alt_group.corners or
                    primary_group.matrix_roots != alt_group.matrix_roots or
                    replace(primary_group.state, texture_key=None) !=
                    replace(alt_group.state, texture_key=None)):
                raise SystemExit("Falcon Punch TEXID frames changed immutable geometry/state")
            if (primary_group.state.material_slot != 0 or
                    primary_group.state.texture_key is None or alt_group.state.texture_key is None):
                raise SystemExit("Falcon Punch lost its live material/texture contract")
            if (replace(primary_group.state.texture_key, image_offset=0) !=
                    replace(alt_group.state.texture_key, image_offset=0)):
                raise SystemExit("Falcon Punch TEXID frames changed texture state beyond image identity")
    # One root, no MObjSub and no MatAnimJoint, so no live material or texture
    # variant to reconcile -- the same two-line shape as the ordinary shield.
    yoshi_egg_base = falcon_punch_base + len(FALCON_PUNCH_ROOTS)
    yoshi_egg = Compiler(resources[YOSHI_MODEL.file_id], resources)
    yoshi_egg.compile_roots(YOSHI_EGG_ROOTS, yoshi_egg_base)
    if len(yoshi_egg.groups) < 1:
        raise SystemExit("Yoshi egg root 0xa860 compiled to no geometry")
    crate_piece_base = yoshi_egg_base + len(YOSHI_EGG_ROOTS)
    crate_piece = Compiler(resources[CRATE_PIECE.file_id], resources)
    crate_piece.compile_roots(CRATE_PIECE_ROOTS, crate_piece_base)
    bomb_piece_base = crate_piece_base + len(CRATE_PIECE_ROOTS)
    bomb_piece = Compiler(resources[BOMB_PIECE.file_id], resources)
    bomb_piece.compile_roots(BOMB_PIECE_ROOTS, bomb_piece_base)
    p4_roots: list[P4Root] = []
    texels_file = bytearray()
    corners_file = bytearray()
    if p4_paths:
        p4_rows = load_p4_rows(p4_paths, resources)
        p4_roots = compile_p4(p4_rows, resources, bomb_piece_base + len(BOMB_PIECE_ROOTS))
    generated = emit(mario, fox, donkey, samus, captain, link_special2,
                     link_model, link_special3, shield, reflector, catch,
                     ko, reflectbreak, mballrays, kirby_cutter,
                     kirby_cutter_weapon, samus_grapple, samus_grapple_alt,
                     falcon_kick, falcon_kick_alt, falcon_punch,
                     falcon_punch_variants[1], falcon_punch_variants[2],
                     yoshi_egg, crate_piece, bomb_piece, p4=p4_roots,
                     texels_file=texels_file,
                     corners_file=corners_file if p4_out is not None else None)
    if p4_out is not None:
        p4_out.write_text(generated, encoding="ascii", newline="\n")
        p4_out.with_name("nds_p4_entry_texels.bin").write_bytes(bytes(texels_file))
        p4_out.with_name("nds_p4_entry_corners.bin").write_bytes(bytes(corners_file))
        p4_compilers = {id(r.compiler): r.compiler for r in p4_roots}
        print(f"wrote {p4_out}: {len(p4_roots)} P4 roots, "
              f"{sum(len(c.groups) for c in p4_compilers.values())} groups")
        return
    if check_only:
        if (not OUTPUT.exists()) or OUTPUT.read_text(encoding="ascii") != generated:
            raise SystemExit(
                f"stale generated entry-effect packet: rerun {Path(__file__).name}"
            )
    else:
        OUTPUT.write_text(generated, encoding="ascii")
    print(
        f"{'verified' if check_only else 'wrote'} {OUTPUT.relative_to(ROOT)}: "
        f"groups={len(mario.groups) + len(fox.groups) + len(donkey.groups) + len(samus.groups) + len(captain.groups) + len(link_special2.groups) + len(link_model.groups) + len(link_special3.groups) + len(shield.groups) + len(reflector.groups) + len(catch.groups) + len(ko.groups) + len(reflectbreak.groups) + len(mballrays.groups) + len(kirby_cutter.groups) + len(kirby_cutter_weapon.groups) + len(samus_grapple.groups)} "
        f"triangles={sum(len(g.corners) // 3 for g in mario.groups + fox.groups + donkey.groups + samus.groups + captain.groups + link_special2.groups + link_model.groups + link_special3.groups + shield.groups + reflector.groups + catch.groups + ko.groups + reflectbreak.groups + mballrays.groups + kirby_cutter.groups + kirby_cutter_weapon.groups + samus_grapple.groups)} "
        f"textures={len(set(mario.textures) | set(fox.textures) | set(donkey.textures) | set(samus.textures) | set(captain.textures) | set(link_special2.textures) | set(link_model.textures) | set(link_special3.textures) | set(shield.textures) | set(reflector.textures) | set(catch.textures) | set(ko.textures) | set(reflectbreak.textures) | set(mballrays.textures) | set(kirby_cutter.textures) | set(kirby_cutter_weapon.textures) | set(samus_grapple.textures) | set(samus_grapple_alt.textures))} "
        f"shield_groups={len(shield.groups)} shield_triangles={sum(len(g.corners) // 3 for g in shield.groups)} "
        f"reflector_groups={len(reflector.groups)} reflector_triangles={sum(len(g.corners) // 3 for g in reflector.groups)} "
        f"catch_groups={len(catch.groups)} catch_triangles={sum(len(g.corners) // 3 for g in catch.groups)} "
        f"yoshi_egg_groups={len(yoshi_egg.groups)} yoshi_egg_triangles={sum(len(g.corners) // 3 for g in yoshi_egg.groups)} "
        f"ko_groups={len(ko.groups)} ko_triangles={sum(len(g.corners) // 3 for g in ko.groups)} "
        f"reflectbreak_groups={len(reflectbreak.groups)} reflectbreak_triangles={sum(len(g.corners) // 3 for g in reflectbreak.groups)} "
        f"mballrays_groups={len(mballrays.groups)} mballrays_triangles={sum(len(g.corners) // 3 for g in mballrays.groups)} "
        f"kirby_cutter_groups={len(kirby_cutter.groups)} kirby_cutter_triangles={sum(len(g.corners) // 3 for g in kirby_cutter.groups)} "
        f"kirby_cutter_weapon_groups={len(kirby_cutter_weapon.groups)} kirby_cutter_weapon_triangles={sum(len(g.corners) // 3 for g in kirby_cutter_weapon.groups)} "
        f"samus_grapple_groups={len(samus_grapple.groups)} samus_grapple_triangles={sum(len(g.corners) // 3 for g in samus_grapple.groups)}"
    )


if __name__ == "__main__":
    main()
