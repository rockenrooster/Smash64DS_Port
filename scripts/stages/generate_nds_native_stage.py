#!/usr/bin/env python3
"""Generate the immutable Dream Land whole-stage transaction packet.

This host-only generator reads pinned BattleShip O2R resources and the pinned
typed/source control files.  It expands the exact eight stage callback owners,
including the four runtime segment-E material programs, into a compact packet
of callback segments, DObj topology, display-list bindings, triangle runs,
dense source vertices, corners, texture epochs, and material events.

The output is data only.  It does not enable a renderer path and cannot claim
M3 timing or parity.  Any source, relocation, topology, command, or packet
cardinality drift is a falsifier that must be reviewed rather than normalized.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import sys
from dataclasses import astuple, dataclass, replace
from pathlib import Path
from typing import Iterable, Mapping, Sequence

# Task 51: bit-exact host-side replica of the runtime stage-DObj matrix
# pipeline. Imported lazily so the host checker and unrelated generation paths
# are unaffected if the module is moved.
import sys as _sys
from pathlib import Path as _Path

_scripts_root = _Path(__file__).resolve().parent
while _scripts_root.name != "scripts":
    _scripts_root = _scripts_root.parent
if str(_scripts_root) not in _sys.path:
    _sys.path.insert(0, str(_scripts_root))
import _paths  # noqa: E402  -- puts every scripts/ area folder on sys.path

import native_matrix_math as stage_matrix_math

from native_stage_descriptors import get_descriptor as _get_stage_descriptor


def _resolve_stage(stage: str | object = "dreamland"):
    """Resolve a stage name (default ``dreamland``) to its descriptor."""
    return _get_stage_descriptor(stage)  # type: ignore[arg-type]


_STAGE_DEFAULT = _get_stage_descriptor("dreamland")


DEFAULT_OUTPUT = Path("src/nds/nds_native_stage_owner.generated.inc")
DEFAULT_CONSUMED_FIELDS_OUTPUT = Path(
    "docs/optimization/archive/NDS_NATIVE_STAGE_CONSUMED_FIELDS.generated.json"
)
# Per-stage const slab cap. The packets are static const, so every LINKED
# stage's slab is resident in main RAM (Sector Z is the largest VS stage at
# 16,307). Raised on 2026-09-05 for the Board the Platforms boards -- Captain
# Falcon 18,041, Link 17,829, Jigglypuff 21,245 (451 triangles, 36 DObjs) --
# to 24 KiB; the u8 index fields, not this byte count, are the structural
# limit. With 41 stages linked the slabs are ~500 KB of RAM, which is the
# argument for loading packets from NitroFS per scene
# (docs/archive/p2/P2-4-stage-production.md, remaining seams).
MAX_SLAB_BYTES = 24 * 1024

FIELD_CLASS_IMMUTABLE = "immutable_generation"
FIELD_CLASS_CAMERA = "live_camera_dependent"
FIELD_CLASS_LIVE = "live_camera_independent"
FIELD_CLASS_CALLBACK = "callback_visible_mutation_output"
FIELD_CLASSES = (
    FIELD_CLASS_IMMUTABLE,
    FIELD_CLASS_CAMERA,
    FIELD_CLASS_LIVE,
    FIELD_CLASS_CALLBACK,
)

EXPECTED_CALLBACKS = _STAGE_DEFAULT.expected_counts["callbacks"]
EXPECTED_DOBJS = _STAGE_DEFAULT.expected_counts["dobjs"]
EXPECTED_BINDINGS = _STAGE_DEFAULT.expected_counts["bindings"]
EXPECTED_COMMANDS = _STAGE_DEFAULT.expected_counts["commands"]
EXPECTED_VERTEX_COMMANDS = _STAGE_DEFAULT.expected_counts["vertex_commands"]
EXPECTED_SOURCE_VERTICES = _STAGE_DEFAULT.expected_counts["source_vertices"]
EXPECTED_MODIFY_VERTEX_COMMANDS = _STAGE_DEFAULT.expected_counts[
    "modify_vertex_commands"
]
# The ten ST modifications target cache vertices loaded by the preceding
# binding.  Clone-on-write keeps the already-submitted source vertex immutable
# while preserving the modified cache value for the following triangles.
EXPECTED_DENSE_VERTICES = EXPECTED_SOURCE_VERTICES + EXPECTED_MODIFY_VERTEX_COMMANDS
EXPECTED_TRIANGLE_COMMANDS = _STAGE_DEFAULT.expected_counts["triangle_commands"]
EXPECTED_TRIANGLES = _STAGE_DEFAULT.expected_counts["triangles"]
EXPECTED_RUNS = _STAGE_DEFAULT.expected_counts["runs"]
EXPECTED_TEXTURE_EPOCHS = _STAGE_DEFAULT.expected_counts["texture_epochs"]
EXPECTED_MATERIAL_EVENTS = _STAGE_DEFAULT.expected_counts["material_events"]
EXPECTED_SUBMIT_CLASSES = _STAGE_DEFAULT.expected_counts["submit_classes"]
EXPECTED_PROJECTED_CROSS_MATRIX_RUNS = _STAGE_DEFAULT.expected_counts["cross_runs"]
EXPECTED_PROJECTED_CROSS_MATRIX_TRIANGLES = _STAGE_DEFAULT.expected_counts[
    "cross_tris"
]
EXPECTED_PROJECTED_CROSS_MATRIX_FOREIGN_CORNERS = _STAGE_DEFAULT.expected_counts[
    "cross_corners"
]
EXPECTED_STATE_EVENTS = _STAGE_DEFAULT.expected_counts["state_events"]
EXPECTED_STATE_DELTAS = _STAGE_DEFAULT.expected_counts["state_deltas"]
EXPECTED_SYNC_EVENTS = _STAGE_DEFAULT.expected_counts["sync_events"]
EXPECTED_STATE_SPANS = EXPECTED_RUNS + EXPECTED_BINDINGS

PRODUCTION_PACKET_ABI = 0x4D335031
PRODUCTION_SYMBOL_BYTES = 4

GENERATED_SEGMENT_INDEX = _STAGE_DEFAULT.generated_segment_index
LIVE_OPERAND_ASSET_BASES = 0
LIVE_OPERAND_BINDING_COMPOSED = 1
LIVE_OPERAND_MATERIALS = 2
LIVE_OPERAND_CONFIG = 3
LIVE_OPERAND_COUNT = 4
GENERATED_SEGMENT_COLD_BYTES = 40
GENERATED_SEGMENT_HOT_ROW_BYTES = 2

# Filled after the first independently checked generation.  Keeping the
# packet hash outside the generated file avoids a self-referential checksum.
EXPECTED_INCLUDE_SHA256 = _STAGE_DEFAULT.include_sha

INVALID_U8 = 0xFF
INVALID_U16 = 0xFFFF

OP_VTX = 0x01
OP_MODIFYVTX = 0x02
OP_TRI1 = 0x05
OP_TRI2 = 0x06
OP_TEXTURE = 0xD7
OP_MTX = 0xDA
OP_GEOMETRYMODE = 0xD9
OP_MOVEWORD = 0xDB
OP_MOVEMEM = 0xDC
OP_DL = 0xDE
OP_ENDDL = 0xDF
OP_SETOTHERMODE_H = 0xE3
OP_SETOTHERMODE_L = 0xE2
OP_RDPSETOTHERMODE = 0xEF
OP_RDPPIPESYNC = 0xE7
OP_RDPLOADSYNC = 0xE6
OP_RDPTILESYNC = 0xE8
OP_SETPRIMDEPTH = 0xEE
OP_SETCOMBINE = 0xFC
OP_SETFOGCOLOR = 0xF8
OP_SETBLENDCOLOR = 0xF9
OP_SETENVCOLOR = 0xFB
OP_SETPRIMCOLOR = 0xFA
OP_SETTIMG = 0xFD
OP_SETTILE = 0xF5
OP_LOADTILE = 0xF4
OP_LOADBLOCK = 0xF3
OP_LOADTLUT = 0xF0
OP_SETTILESIZE = 0xF2

SUBMIT_RAW_CURRENT = 0
SUBMIT_PROJECTED_NO_Z = 3
SUBMIT_PROJECTED_RANGE_OR_MATRIX = 6

RUN_FLAG_PROJECTED_CROSS_MATRIX = 1 << 0
# A run whose source triangles carried a per-VERTEX alpha gradient on an
# untextured material (a descriptor's alpha_ramp_roots). POLYGON_ATTR alpha is
# one value per polygon, so averaging the corners drew such a triangle as one
# flat sheet, and subdividing only makes more flat sheets; the DS interpolates
# TEXEL alpha per pixel. The runtime binds one 8x32 A5I3 ramp for these runs
# (white, row r = alpha r of 31), every corner's T says where its source alpha
# sits on that ramp, and the run's polygon alpha is the triangle's peak. Mirror:
# NDS_NATIVE_STAGE_RUN_FLAG_ALPHA_RAMP, src/nds/nds_renderer_native_owners.c.
RUN_FLAG_VERTEX_ALPHA_RAMP = 1 << 1
# A run on a Sec layer's display head 1 that draws under the render mode the
# head entered with (head_entry_othermode_l): translucent, so an I tile's texel
# alpha is its intensity. The runtime requests intensity coverage for its
# texture (sNdsRendererHardwareIntensityCoverage). An alpha compare beside that
# mode does not change it, but only a light (draws_a_light) is asked for then.
# Mirror: NDS_NATIVE_STAGE_RUN_FLAG_HEAD_XLU, src/nds/nds_renderer_native_owners.c.
RUN_FLAG_HEAD_XLU = 1 << 2
# A run of a descriptor's cull_back_roots: the source draws it two-sided, the
# DS culls its back faces. Mirror: NDS_NATIVE_STAGE_RUN_FLAG_CULL_BACK,
# src/nds/nds_renderer_native_owners.c. (Bit 5: bits 3 and 4 are the
# generator-internal flags below.)
RUN_FLAG_CULL_BACK = 1 << 5
# Generator-internal run flags, spent before the packet is written
# (_strip_generator_run_flags), so no runtime run table carries them.
#
# A run drawn with G_SHADING_SMOOTH clear: the RSP flat-shades each triangle
# with the colour of its first vertex. The RSP reset list every task starts
# from sets the bit (sys/rdp.c:26-33); the boards' lists clear it beside
# G_LIGHTING. Tracked, not drawn: their lit faces carry one normal per face,
# so after bake_source_lighting a face's vertices share one colour anyway.
RUN_FLAG_FLAT_SHADE = 1 << 3
# A run the RSP draws with G_LIGHTING set (SourceState.lighting): its vertex
# colour bytes are normals, lit by the scene's light. bake_source_lighting
# folds the light into the colours.
RUN_FLAG_SOURCE_LIT = 1 << 4
G_SHADING_SMOOTH = 1 << 21
G_LIGHTING_BIT = 1 << 17
G_MW_LIGHTCOL = 0x0A
ALPHA_RAMP_TEXELS = 32
# S10.5 texel units, as every packet ST is: the mid column of the 8-wide ramp,
# and the T of a corner that carries the triangle's peak alpha.
ALPHA_RAMP_S = 4 << 5
ALPHA_RAMP_T_PEAK = ALPHA_RAMP_TEXELS << 5

MOBJ_FLAG_ALPHA = 1 << 0
MOBJ_FLAG_SPLIT = 1 << 1
MOBJ_FLAG_PALETTE = 1 << 2
MOBJ_FLAG_FRAC = 1 << 4
MOBJ_FLAG_TEXTURE = 1 << 7
MOBJ_FLAG_PRIMCOLOR = 1 << 9
MOBJ_FLAG_ENVCOLOR = 1 << 10
MOBJ_FLAG_BLENDCOLOR = 1 << 11
MOBJ_FLAG_LIGHT1 = 1 << 12
MOBJ_FLAG_LIGHT2 = 1 << 13

GEOMETRY_ZBUFFER = 1 << 0
# RDP othermode_l Z_CMP is a per-pixel depth-compare request independent of
# the RSP G_ZBUFFER geometry bit (BattleShip gbi.h:684). A triangle belongs on
# a source-depth submit path when either state machine requests depth compare.
OTHERMODE_Z_CMP = 1 << 4
# F3DEX2 G_CULL_BACK. The RSP reset list every task starts from sets
# G_ZBUFFER | G_SHADE | G_CULL_BACK | G_SHADING_SMOOTH (sys/rdp.c:26-33) and
# the layer procs in gr/grdisplay.c touch only G_ZBUFFER, so a map list
# enters with back-face culling ON; the lists that want two-sided faces
# clear it themselves (Hyrule's platform list clears and restores it around
# its two-sided runs). Until 2026-09-07 the walk started every layer with
# cull clear, so every run before a list's first explicit set drew both
# sides: Hyrule's rear roof/wall faces over the front ones (owner report).
GEOMETRY_CULL_BACK = 1 << 10
DEFAULT_OTHERMODE_H = (1 << 19) | (2 << 12)
# The render mode a Sec layer's display head 1 enters with (gr/grdisplay.c:66-
# 145): layer 1 (link 6) sets G_RM_AA_ZB_XLU_SURF, layers 0, 2 and 3 set
# G_RM_AA_XLU_SURF. A head-1 list that sets no mode of its own draws
# translucent under it; folding head 1 into the zero word drew Race to the
# Finish's lights and Sector Z's glows opaque (owner 10-01). Head 0 enters
# with an opaque surface mode, which the runtime treats exactly as zero, so
# its word stays zero and every head-0 policy is unchanged. Mirror:
# ndsNativeStageHeadEntryOtherModeL, src/nds/nds_renderer_native_owners.c.
OTHERMODE_L_AA_XLU_SURF = 0x005041C8
OTHERMODE_L_AA_ZB_XLU_SURF = 0x005049D8


def head_entry_othermode_l(link: int, head: int) -> int:
    if head != 1:
        return 0
    return OTHERMODE_L_AA_ZB_XLU_SURF if link == 6 else OTHERMODE_L_AA_XLU_SURF

TEXTURE_INVALIDATING_OPS = frozenset(
    (
        OP_TEXTURE,
        OP_GEOMETRYMODE,
        OP_SETCOMBINE,
        OP_SETTIMG,
        OP_SETTILE,
        OP_LOADTILE,
        OP_LOADBLOCK,
        OP_LOADTLUT,
        OP_SETTILESIZE,
        OP_SETOTHERMODE_H,
        OP_SETOTHERMODE_L,
        OP_RDPSETOTHERMODE,
        OP_SETENVCOLOR,
        OP_SETPRIMCOLOR,
    )
)

SYNC_OPS = frozenset((OP_RDPLOADSYNC, OP_RDPPIPESYNC, OP_RDPTILESYNC))

STATE_EFFECT_OTHERMODE = 2
STATE_EFFECT_COMBINE = 3
STATE_EFFECT_TEXTURE = 4
STATE_EFFECT_GEOMETRY = 5
STATE_EFFECT_IMAGE = 6
STATE_EFFECT_TILE = 7
STATE_EFFECT_LOAD_TLUT = 8
STATE_EFFECT_LOAD_BLOCK = 9
STATE_EFFECT_TILE_SIZE = 10
STATE_EFFECT_PRIM = 11
STATE_EFFECT_BLEND = 12
STATE_EFFECT_MATERIAL = 13
# P2-4n1 step 4: Yoster's display lists execute SETENVCOLOR (0xFB) in
# state-affecting positions. Dream Land never does, so the Dream Land packet
# (which contains no such delta) renders byte-identical with this entry
# present; it only lets the second stage's genuinely present op through the
# same hashing path PRIM/BLEND already use.
STATE_EFFECT_ENVCOLOR = 14
# P2-4n1 step 4, continued: state_effect was partial over STATE_OPS. Dream
# Land's lists never execute these, so each new id only activates on a second
# stage's genuinely present op, through the same hashing path as the rest.
STATE_EFFECT_MTX = 15
STATE_EFFECT_MOVEWORD = 16
STATE_EFFECT_MOVEMEM = 17
STATE_EFFECT_PRIMDEPTH = 18
STATE_EFFECT_FOGCOLOR = 19
STATE_EFFECT_LOADTILE = 20
GENERATED_SEGMENT0_EFFECT_MACROS = {
    STATE_EFFECT_OTHERMODE: "OTHERMODE",
    STATE_EFFECT_COMBINE: "COMBINE",
    STATE_EFFECT_TEXTURE: "TEXTURE",
    STATE_EFFECT_GEOMETRY: "GEOMETRY",
    STATE_EFFECT_IMAGE: "IMAGE",
    STATE_EFFECT_TILE: "TILE",
    STATE_EFFECT_LOAD_TLUT: "LOAD_TLUT",
    STATE_EFFECT_LOAD_BLOCK: "LOAD_BLOCK",
    STATE_EFFECT_TILE_SIZE: "TILE_SIZE",
    STATE_EFFECT_BLEND: "BLEND",
    STATE_EFFECT_ENVCOLOR: "ENVCOLOR",
    STATE_EFFECT_MTX: "MTX",
    STATE_EFFECT_MOVEWORD: "MOVEWORD",
    STATE_EFFECT_MOVEMEM: "MOVEMEM",
    STATE_EFFECT_PRIMDEPTH: "PRIMDEPTH",
    STATE_EFFECT_FOGCOLOR: "FOGCOLOR",
    STATE_EFFECT_LOADTILE: "LOADTILE",
}

STATE_OPS = frozenset(
    (
        OP_TEXTURE,
        OP_MTX,
        OP_GEOMETRYMODE,
        OP_MOVEWORD,
        OP_MOVEMEM,
        OP_SETOTHERMODE_H,
        OP_SETOTHERMODE_L,
        OP_RDPSETOTHERMODE,
        OP_SETPRIMDEPTH,
        OP_SETCOMBINE,
        OP_SETFOGCOLOR,
        OP_SETBLENDCOLOR,
        OP_SETENVCOLOR,
        OP_SETPRIMCOLOR,
        OP_SETTIMG,
        OP_SETTILE,
        OP_LOADTILE,
        OP_LOADBLOCK,
        OP_LOADTLUT,
        OP_SETTILESIZE,
    )
)


class Falsifier(RuntimeError):
    """A pinned M3 source or transaction invariant changed."""


def falsify(message: str) -> Falsifier:
    return Falsifier(f"M3_STAGE_FALSIFIER: {message}")


def sha256(payload: bytes) -> str:
    return hashlib.sha256(payload).hexdigest()


def fnv1a_u32(words: Iterable[int], seed: int = 2166136261) -> int:
    value = seed
    for word in words:
        word &= 0xFFFFFFFF
        for shift in (0, 8, 16, 24):
            value ^= (word >> shift) & 0xFF
            value = (value * 16777619) & 0xFFFFFFFF
    return value


def fnv1a_bytes(payload: bytes, seed: int = 2166136261) -> int:
    value = seed
    for byte in payload:
        value ^= byte
        value = (value * 16777619) & 0xFFFFFFFF
    return value


@dataclass(frozen=True)
class InputSpec:
    path: str
    sha256: str
    file_id: int | None = None
    internal_fixups: int | None = None
    external_fixups: int | None = None
    payload_sha256: str | None = None


def _o2r_inputs_from_descriptor(desc) -> dict[str, InputSpec]:
    return {
        key: InputSpec(
            entry["path"],
            entry["sha256"],
            entry.get("file_id"),
            entry.get("internal_fixups"),
            entry.get("external_fixups"),
            entry.get("payload_sha256"),
        )
        for key, entry in desc.o2r_inputs.items()
    }


def _text_inputs_from_descriptor(desc) -> dict[str, InputSpec]:
    return {
        key: InputSpec(entry["path"], entry["sha256"])
        for key, entry in desc.text_inputs.items()
    }


O2R_INPUTS = _o2r_inputs_from_descriptor(_STAGE_DEFAULT)

TEXT_INPUTS = _text_inputs_from_descriptor(_STAGE_DEFAULT)


def _classified(classification: str, fields: str) -> dict[str, str]:
    return {field: classification for field in fields.split()}


# The field certificate deliberately follows named production closures instead
# of line numbers. Every pointer-field access in a closure must be classified;
# tracked_bases additionally pins the expected primary inputs so a rename or
# removal fails with a direct diagnostic.
SOURCE_CLOSURE_POLICIES = (
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererNativeStageValidateTopologyFull",
        "tracked_bases": (
            "binding", "dense", "epoch", "event", "expected", "frame",
            "live", "run", "segment",
        ),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                """
                binding.asset_index binding.first_epoch binding.first_run
                binding.first_vertex binding.material_event binding.root_offset
                binding.run_count binding.source_vertex_count
                binding.texture_epoch_count dense.matrix_binding
                dense.packed_cache_shift dense.rgba
                dense.x dense.y dense.z epoch.asset_index epoch.material_event
                epoch.policy_index epoch.source_command_offset event.asset_index
                event.binding_index event.material_slot event.mobj_offset
                event.segment_index event.source_command_count
                expected.binding_index expected.depth expected.owner
                expected.parent_index expected.transform_flags frame.asset_bases
                frame.binding_display_lists frame.dobjs
                frame.topology_generation frame.topology_stamp live.binding_index
                live.depth live.identity live.owner live.parent_index
                live.transform_flags run.binding_index run.first_corner run.flags
                run.state_policy run.submit_class run.texture_epoch
                run.triangle_count segment.binding_count segment.dobj_count
                segment.first_binding segment.first_dobj segment.first_run
                segment.reserved segment.run_count
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                summary.cross_foreign_corners summary.cross_runs
                summary.cross_triangles summary.projected_no_z_triangles
                summary.projected_range_triangles summary.raw_triangles
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererNativeStageApplyStateSpan",
        "tracked_bases": ("delta", "frame", "span"),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                """
                delta.asset_index delta.effect delta.material_command
                delta.material_event delta.w0 delta.w1 frame.asset_bases
                span.first_state span.state_count span.sync_count
                """,
            ),
            **_classified(FIELD_CLASS_LIVE, "frame.materials"),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                stats.blend_color stats.color_command_count
                stats.env_color stats.sync_command_count
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererNativeApplyMaterial",
        "tracked_bases": ("material",),
        "fields": {
            **_classified(
                FIELD_CLASS_LIVE,
                """
                material.blend_color material.block_image
                material.block_image_w0 material.command_count
                material.current_image material.current_image_w0
                material.effects material.env_color material.light1
                material.light2 material.load_block_w0 material.load_block_w1
                material.palette_image material.palette_image_w0
                material.palette_tile_w0 material.palette_tile_w1
                material.palette_tlut_w1 material.prim_w0 material.prim_w1
                material.render_tile_size_w0 material.render_tile_size_w1
                material.scroll_tile_size_w0 material.scroll_tile_size_w1
                material.sync_count material.texture_w0 material.texture_w1
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                stats.blend_color stats.branch_call_count
                stats.branch_command_count stats.branch_jump_count
                stats.color_command_count stats.command_count
                stats.end_command_count stats.env_color stats.prim_color
                stats.prim_lod_fraction stats.prim_min_level
                stats.segment_resolve_count stats.sync_command_count
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererNativeStagePolicyMatches",
        "tracked_bases": ("policy", "stats"),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                """
                policy.combine_w0 policy.combine_w1 policy.geometry_mode
                policy.othermode_h policy.othermode_l
                """,
            ),
            **_classified(
                FIELD_CLASS_LIVE,
                """
                stats.geometry_mode stats.othermode_h stats.othermode_l
                stats.texture_combine_w0 stats.texture_combine_w1
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererNativeStagePrepareRun",
        "tracked_bases": (
            "dense", "entry", "frame", "render_tile", "run", "stats",
        ),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                """
                dense.matrix_binding dense.rgba dense.s dense.t
                frame.rigid_binding_mask
                policy.combine_w0 policy.combine_w1 policy.geometry_mode
                policy.othermode_h policy.othermode_l
                run.first_corner run.flags run.state_policy run.submit_class
                run.texture_epoch
                run.triangle_count
                """,
            ),
            **_classified(FIELD_CLASS_CAMERA, "frame.binding_composed"),
            **_classified(
                FIELD_CLASS_LIVE,
                """
                entry.key_generation entry.stage_warm frame.config
                render_tile.uls render_tile.ult
                stats.blend_color stats.geometry_mode stats.othermode_h
                stats.othermode_l stats.texture_combine_w0
                stats.texture_combine_w1 stats.texture_scale_s
                stats.texture_scale_t stats.texture_state_flags
                stats.texture_tiles stats.texture_format stats.texture_image
                stats.texture_load_block_dxt stats.texture_load_block_lrs
                stats.texture_load_block_uls stats.texture_load_block_ult
                stats.texture_load_kind stats.texture_load_texels
                stats.texture_size
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                prepared.alpha_ref prepared.alpha_test prepared.coordinate_shift
                prepared.poly_fmt
                prepared.texture_entry prepared.texture_format
                prepared.texture_generation prepared.texture_height prepared.texture_name
                prepared.texture_params prepared.texture_width
                prepared.textured prepared_dense.near_inside
                prepared_dense.packed_color prepared_dense.s prepared_dense.t
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererPrepareNativeStageOwner",
        "tracked_bases": ("binding", "frame", "segment"),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                """
                binding.first_run binding.run_count
                frame.asset_bases frame.binding_display_lists frame.binding_world
                frame.dobjs frame.rigid_binding_mask
                frame.topology_generation frame.topology_stamp
                segment.binding_count segment.first_binding
                segment.initial_geometry segment.link
                """,
            ),
            **_classified(
                FIELD_CLASS_CAMERA,
                "frame.binding_composed frame.camera_modelview frame.projection",
            ),
            **_classified(
                FIELD_CLASS_LIVE,
                "frame.config frame.hidden_binding_mask frame.materials",
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                stats.command_count stats.sync_command_count
                stats.triangle_command_count stats.vertex_command_count
                stats.vertex_count
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererCommitNativeStageSegment",
        "tracked_bases": ("run", "segment"),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                """
                run.binding_index run.first_corner run.flags
                run.submit_class run.triangle_count
                segment.first_run segment.owner segment.run_count
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                stats.triangle_count
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwareResolveOrBindTexture",
        "tracked_bases": (
            "config", "entry", "load", "primary_load", "render_tile",
            "stats", "tile",
        ),
        "fields": {
            **_classified(
                FIELD_CLASS_LIVE,
                """
                config.texture_data_layout
                entry.key_generation entry.key_hash entry.last_used_frame
                entry.name entry.params entry.pinned entry.ready
                load.image load.image_format
                load.image_size load.image_width load.load_dxt load.load_kind
                load.load_lrs load.load_texels load.load_tile load.load_uls
                load.load_ult primary_load.image primary_load.image_format
                primary_load.image_size primary_load.image_width
                primary_load.load_dxt primary_load.load_kind
                primary_load.load_lrs primary_load.load_texels
                primary_load.load_tile primary_load.load_uls
                primary_load.load_ult render_tile.cms render_tile.cmt
                render_tile.flags render_tile.format render_tile.height
                render_tile.line render_tile.lrs render_tile.lrt
                render_tile.masks render_tile.maskt render_tile.palette
                render_tile.set_seen render_tile.shifts render_tile.shiftt
                render_tile.size render_tile.tmem render_tile.uls
                render_tile.ult render_tile.width stats.env_color
                stats.hardware_texture_format
                stats.hardware_texture_height stats.hardware_texture_ready_count
                stats.hardware_texture_upload_count stats.hardware_texture_width
                stats.othermode_l stats.prim_color stats.prim_lod_fraction
                stats.texture_combine_w0
                stats.texture_combine_w1 stats.texture_format
                stats.texture_image stats.texture_image_width
                stats.texture_load_block_dxt stats.texture_load_block_lrs
                stats.texture_load_block_uls stats.texture_load_block_ult
                stats.texture_load_kind stats.texture_load_texels
                stats.texture_load_tile stats.texture_size
                stats.texture_state_flags stats.texture_tiles
                stats.texture_tlut_count stats.texture_tlut_image tile.cms
                tile.cmt tile.line tile.lrs tile.lrt tile.masks tile.maskt
                tile.palette tile.shifts tile.shiftt tile.tmem tile.uls tile.ult
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                resolved.entry resolved.format resolved.height resolved.name
                resolved.params resolved.width
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwareColorSource",
        "tracked_bases": ("stats",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            "stats.env_color stats.prim_color stats.texture_combine_count",
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwareAlphaUsesVertex",
        "tracked_bases": ("stats",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            "stats.othermode_l stats.texture_combine_count",
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwareUseMaterialColor",
        "tracked_bases": ("stats",),
        "fields": _classified(
            FIELD_CLASS_LIVE, "stats.texture_combine_count"
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwareUseVertexColor",
        "tracked_bases": ("stats",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            """
            stats.texture_combine_count stats.texture_combine_w0
            stats.texture_combine_w1
            """,
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwareAlpha",
        "tracked_bases": ("stats", "vtx"),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            """
            stats.env_color stats.othermode_l stats.prim_color
            stats.texture_combine_count vtx.a
            """,
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwarePolyFmt",
        "tracked_bases": ("stats",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            "stats.geometry_mode stats.texture_combine_count",
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwareUseTexture",
        "tracked_bases": ("stats",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            """
            stats.texture_combine_count stats.texture_combine_w0
            stats.texture_combine_w1 stats.texture_state_flags
            """,
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererHardwareTextureImplicitStateOn",
        "tracked_bases": ("render_tile", "stats"),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            """
            render_tile.height render_tile.line render_tile.set_seen
            render_tile.size_seen render_tile.width stats.texture_image
            stats.texture_load_texels stats.texture_mask
            stats.texture_state_flags stats.texture_tiles
            """,
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererActiveTextureTile",
        "tracked_bases": ("stats",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            "stats.texture_state_flags stats.texture_tile",
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        # b42d8ac9c07 split this in two: the reading half is
        # ...ForSourceFrame, and ...TextureFilterOffset became a wrapper that
        # forwards `stats` without dereferencing it. The certificate follows
        # named closures, so it must name the half that actually reads the
        # field -- pointed at the wrapper it fails with "tracked pointer bases
        # are no longer read ['stats']" on any CLEAN build, which is how this
        # sat latent: every incremental build found the generated include newer
        # than its prerequisites and skipped the generator entirely.
        "closure": "ndsRendererHardwareTextureFilterOffsetForSourceFrame",
        "tracked_bases": ("stats",),
        "fields": _classified(FIELD_CLASS_LIVE, "stats.othermode_h"),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererStageTextureSiteRemember",
        "tracked_bases": ("entry", "state", "stats"),
        "fields": {
            **_classified(
                FIELD_CLASS_LIVE,
                """
                entry.key_generation entry.ready state.source_command_site
                stats.texture_source_hash1 stats.texture_source_hash2
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                candidate.site plan.entry plan.entry_generation plan.format
                plan.height plan.prim_lod_fraction plan.site plan.size
                plan.state_hash1 plan.state_hash2 plan.uses_texel1 plan.width
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererInitTraversalState",
        "tracked_bases": ("config", "state"),
        "fields": {
            **_classified(
                FIELD_CLASS_LIVE,
                """
                config.color_modulate config.initial_geometry_mode config.initial_modelview
                config.initial_projection stats.geometry_mode
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                state.current_matrix_snapshot state.current_transform_vertex_mask
                state.color_modulate
                state.input_vertex_valid_mask state.input_vertices
                state.matrix_generation state.matrix_snapshot_count
                state.matrix_snapshots state.matrix_valid
                state.matrix_word_valid state.modelview
                state.modelview_stack_depth state.modelview_valid
                state.prepared_light_direction_valid
                state.prepared_projected_source_z_valid_mask
                state.prepared_projected_xy_valid_mask
                state.prepared_texcoord_valid_mask
                state.prepared_vertex_color_valid_mask state.projection
                state.projection_valid state.raw_vertex_fit_mask
                state.source_command_site state.texture_prepare_valid state.vertex_clip_snapshot
                state.vertex_color_valid_mask state.vertex_colors
                state.vertex_matrix_snapshot state.vertex_valid_mask
                state.vertices stats.hardware_matrix_seed_count
                vertex_storage.input_vertices vertex_storage.vertex_clip_snapshot
                vertex_storage.vertex_colors vertex_storage.vertex_matrix_snapshot
                vertex_storage.vertices
                """,
            ),
        },
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererResolveDataPointer",
        "tracked_bases": ("config",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            "config.resolve_data config.user config.validate_range",
        ),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterBuildCameraMatrices",
        "tracked_bases": ("cobj", "xobj", "particle", "lookat"),
        # The optional particle output is the 0x4C's two factors, built in
        # place in the frame's camera entry; these are camera-derived data.
        "fields": _classified(
            FIELD_CLASS_CAMERA,
            """
            cobj.projection.ortho.b cobj.projection.ortho.f
            cobj.projection.ortho.l cobj.projection.ortho.n
            cobj.projection.ortho.r cobj.projection.ortho.scale
            cobj.projection.ortho.t cobj.projection.persp.aspect
            cobj.projection.persp.far cobj.projection.persp.fovy
            cobj.projection.persp.near cobj.projection.persp.norm
            cobj.projection.persp.scale cobj.vec.at.x cobj.vec.at.y
            cobj.vec.at.z cobj.vec.eye.x cobj.vec.eye.y cobj.vec.eye.z
            cobj.vec.up.x cobj.vec.up.y cobj.vec.up.z cobj.xobjs
            cobj.xobjs_num xobj.kind
            particle.projection particle.modelview particle.valid lookat.m
            """,
        ),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterBuildDObjXObjMatrix",
        "tracked_bases": ("dobj", "rotate", "scale", "translate", "xobj"),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            """
            dobj.rotate.a dobj.rotate.vec.f.x dobj.rotate.vec.f.y
            dobj.rotate.vec.f.z dobj.scale.vec.f.x dobj.scale.vec.f.y
            dobj.scale.vec.f.z dobj.translate.vec.f.x
            dobj.translate.vec.f.y dobj.translate.vec.f.z dobj.xobjs_num
            rotate.a
            rotate.vec.f.x rotate.vec.f.y rotate.vec.f.z scale.vec.f.x
            scale.vec.f.y scale.vec.f.z translate.vec.f.x translate.vec.f.y
            translate.vec.f.z xobj.kind xobj.mtx
            """,
        ),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterBuildDObjLocalMatrix",
        "tracked_bases": ("dobj",),
        "fields": _classified(
            FIELD_CLASS_IMMUTABLE, "dobj.xobjs dobj.xobjs_num"
        ),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterMvpParentScaleX",
        "tracked_bases": ("cursor", "dobj", "scale"),
        "fields": {
            **_classified(FIELD_CLASS_IMMUTABLE,
                          "cursor.parent cursor.xobjs cursor.xobjs_num dobj.parent"),
            **_classified(FIELD_CLASS_LIVE, "cursor.scale.vec.f.x scale.vec.f.x"),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterMvpPerspectiveF",
        "tracked_bases": ("cobj",),
        "fields": _classified(FIELD_CLASS_CAMERA,
            "cobj.projection.persp.aspect cobj.projection.persp.far "
            "cobj.projection.persp.fovy cobj.projection.persp.near "
            "cobj.projection.persp.norm cobj.projection.persp.scale"),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterMvpMod1Q",
        "tracked_bases": ("cobj",),
        # The fixed-point Mod1 (44bdf2ed21f) reads back its own camera
        # operands (`out`) while it builds them.
        "fields": _classified(FIELD_CLASS_CAMERA,
            "cobj.vec.at.x cobj.vec.at.y cobj.vec.at.z "
            "cobj.vec.eye.x cobj.vec.eye.y cobj.vec.eye.z "
            "out.l1_q30 out.l2_q30 out.zero"),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterApplyMvpRecalc",
        "tracked_bases": ("cobj", "dobj", "camera"),
        "fields": {
            **_classified(
                FIELD_CLASS_CAMERA,
                """
                cobj.projection.persp.aspect cobj.projection.persp.far
                cobj.projection.persp.fovy cobj.projection.persp.near
                cobj.projection.persp.norm cobj.projection.persp.scale
                cobj.xobjs cobj.xobjs_num modelview.m
                camera.perspective camera.perspective_f camera.mod1
                camera.perspective_f_valid camera.mod1_valid
                """,
            ),
            **_classified(
                FIELD_CLASS_LIVE,
                """
                dobj.rotate.vec.f.x dobj.rotate.vec.f.y dobj.rotate.vec.f.z
                dobj.scale.vec.f.x
                dobj.scale.vec.f.y dobj.xobjs dobj.xobjs_num
                """,
            ),
            # The parent-scale walk this closure performs -- the same one
            # ndsRendererAdapterMvpParentScaleX classifies under the name
            # `cursor`. It reached this closure without its reads being
            # classified here, so the falsifier had been failing every stage
            # whose owner include was rebuilt; it only stayed quiet while that
            # generated file was up to date. Same classes as the sibling:
            # topology is immutable, the scale value is live. `xobj.kind` is
            # immutable, matching its classification in the camera closure.
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                """
                dobj.parent scale_ancestor.parent scale_ancestor.xobjs
                scale_ancestor.xobjs_num xobj.kind
                """,
            ),
            **_classified(FIELD_CLASS_LIVE, "scale_ancestor.scale.vec.f.x"),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterMaterialFlags",
        "tracked_bases": ("mobj",),
        "fields": _classified(FIELD_CLASS_LIVE, "mobj.sub.flags"),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterMaterialLoadBlock",
        "tracked_bases": ("mobj",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            "mobj.sub.block_dxt mobj.sub.block_siz mobj.sub.unk36",
        ),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterMaterialTextureState",
        "tracked_bases": ("mobj",),
        "fields": _classified(
            FIELD_CLASS_LIVE,
            """
            mobj.sub.scau mobj.sub.scav mobj.sub.scrollu mobj.sub.scrollv
            mobj.sub.trau mobj.sub.trav mobj.sub.unk10 mobj.sub.unk24
            mobj.sub.unk28 mobj.sub.unk44
            """,
        ),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterBuildNativeMaterialSnapshot",
        "tracked_bases": ("mobj",),
        "fields": {
            **_classified(
                FIELD_CLASS_LIVE,
                """
                mobj.lfrac mobj.palette_id mobj.sub.blendcolor
                mobj.sub.block_fmt mobj.sub.block_siz mobj.sub.envcolor
                mobj.sub.fmt mobj.sub.light1color mobj.sub.light2color
                mobj.sub.palettes mobj.sub.prim_m mobj.sub.primcolor
                mobj.sub.siz mobj.sub.sprites mobj.sub.unk08
                mobj.sub.unk0A mobj.sub.unk0C mobj.sub.unk0E
                mobj.sub.unk10 mobj.sub.unk38 mobj.sub.unk3A
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                mobj.texture_id_curr mobj.texture_id_next out.blend_color
                out.block_image out.block_image_w0 out.command_count
                out.current_image out.current_image_w0 out.effects
                out.env_color out.light1 out.light2 out.load_block_w0
                out.load_block_w1 out.palette_image out.palette_image_w0
                out.palette_tile_w0 out.palette_tile_w1 out.palette_tlut_w1
                out.prim_w0 out.prim_w1 out.render_tile_size_w0
                out.render_tile_size_w1 out.scroll_tile_size_w0
                out.scroll_tile_size_w1 out.sync_count out.texture_w0
                out.texture_w1
                """,
            ),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterBuildNativeStageTopologyStamp",
        "tracked_bases": (
            "binding_dobj", "dobj", "gobj", "live", "loaded", "workspace", "xobj",
        ),
        # P2-4n1 step 7 (DLLink packets) added the binding_dobj walk: a
        # binding's DObj is read through its dl_link array (Sec callbacks) or
        # its dv list (Pri callbacks), and the workspace records which link
        # each binding came from. All three are topology reads at build time,
        # immutable like the rest of this closure.
        "fields": _classified(
            FIELD_CLASS_IMMUTABLE,
            """
            binding_dobj.dl_link binding_dobj.dv
            dobj.child dobj.dv dobj.flags dobj.mobj dobj.parent
            dobj.parent_gobj dobj.sib_next dobj.sib_prev dobj.xobjs
            dobj.xobjs_num gobj.dl_link_id gobj.flags gobj.proc_display
            live.binding_index live.depth live.identity live.owner
            live.parent_index live.transform_flags loaded.asset_id
            loaded.data loaded.data_size loaded.owner_generation
            workspace.binding_count workspace.binding_display_lists
            workspace.binding_dobjs workspace.binding_link_index
            workspace.dobj_count workspace.dobjs
            workspace.live_dobjs workspace.loaded workspace.segments xobj.kind
            """,
        ),
    },
    {
        # Task 44 item 4 split the per-binding compose out of the iteration so
        # steady state can walk the dense dynamic list. The operand reads moved
        # with it; both halves stay bound here.
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterPrepareNativeStageBindingMatrix",
        "tracked_bases": ("workspace", "camera"),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE, "workspace.binding_dobjs"
            ),
            **_classified(
                FIELD_CLASS_CAMERA,
                "workspace.binding_composed workspace.projection "
                "camera.modelview camera.modelview_valid camera.projection "
                "camera.projection_valid camera.recalc",
            ),
            # The dynamic bindings' pinning (a binding whose world held still
            # keeps its matrix) and the rigid guard's stride cursor: runtime
            # state the binding reads every frame.
            **_classified(
                FIELD_CLASS_LIVE,
                "workspace.dyn_pinned_mask workspace.dyn_quiet "
                "workspace.slice44_validate_cursor",
            ),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterPrepareNativeStageMatrices",
        "tracked_bases": ("workspace",),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                "workspace.binding_count",
            ),
            # Camera operands are produced once for all bindings in this frame.
            **_classified(
                FIELD_CLASS_CAMERA,
                """
                workspace.camera_modelview
                workspace.projection
                """,
            ),
            # BUGS.md row 1 (Whispy), 2026-08-14: this closure no longer reads
            # `slice44_validate_cursor`. Slice 44 strided the DYNAMIC bindings'
            # allow_stale through the cursor here, which froze an animated
            # stage world matrix for up to eight presented frames; the stride
            # now applies only to the rigid guard in
            # ndsRendererAdapterValidateHwStageWorld, which is not a
            # tracked closure. The field is still classified under
            # ndsRendererAdapterPrepareNativeStageOwner, which advances it, so
            # dropping it here narrows the certificate to what the code does
            # rather than retiring the field.
            **_classified(
                FIELD_CLASS_LIVE,
                """
                workspace.hw_runtime_rigid_mask
                """,
            ),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterPrepareNativeStageMaterials",
        "tracked_bases": ("workspace",),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE, "workspace.binding_count workspace.binding_dobjs"
            ),
            # The slot's own MObj is the binding DObj's list walked to the
            # material event's branch index (gcDrawMObjForDObj's order).
            **_classified(FIELD_CLASS_LIVE, "workspace.materials mobj.next"),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                workspace.material_curr workspace.material_mobjs
                workspace.material_next
                """,
            ),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterCommitNativeStageMaterials",
        "tracked_bases": ("workspace",),
        "fields": _classified(
            FIELD_CLASS_CALLBACK,
            """
            workspace.material_curr workspace.material_mobjs
            workspace.material_next
            """,
        ),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        # The body the DTCM hot-stack wrapper runs (2026-09-27).
        "closure": "ndsRendererAdapterPrepareNativeStageOwnerBody",
        "tracked_bases": ("workspace",),
        "fields": {
            **_classified(
                FIELD_CLASS_IMMUTABLE,
                """
                workspace.binding_count workspace.binding_display_lists
                workspace.binding_dobjs
                workspace.binding_world
                workspace.frame.asset_bases
                workspace.frame.binding_display_lists workspace.frame.dobjs
                workspace.frame.binding_world workspace.frame.rigid_binding_mask
                workspace.frame.topology_generation
                workspace.frame.topology_stamp
                workspace.live_dobjs workspace.loaded
                workspace.topology_generation workspace.topology_stamp
                workspace.topology_valid
                """,
            ),
            **_classified(
                FIELD_CLASS_CAMERA,
                """
                workspace.binding_composed workspace.camera_modelview
                workspace.frame.binding_composed workspace.frame.camera_modelview
                workspace.frame.projection workspace.projection
                """,
            ),
            **_classified(
                FIELD_CLASS_LIVE,
                """
                workspace.config workspace.config.immutable_command_span
                workspace.config.max_commands workspace.config.max_depth
                workspace.config.max_list_commands
                workspace.config.resolve_branch workspace.config.resolve_data
                workspace.config.texture_data_layout workspace.config.user
                workspace.config.validate_range workspace.frame
                workspace.frame.config workspace.frame.hidden_binding_mask
                workspace.frame.materials
                workspace.materials workspace.resolver
                workspace.resolver.primary_file workspace.stats
                workspace.hw_runtime_rigid_mask
                workspace.steady_admission_generation
                workspace.slice44_validate_cursor
                """,
            ),
            **_classified(
                FIELD_CLASS_CALLBACK,
                "workspace.active workspace.next_segment "
                "workspace.packet_active",
            ),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterDrawStageWallpaper",
        "tracked_bases": ("cobj",),
        "fields": {
            **_classified(FIELD_CLASS_IMMUTABLE, "gSCManagerBattleState.gkind"),
            **_classified(
                FIELD_CLASS_CAMERA,
                "cobj.vec.at.x cobj.vec.at.y cobj.vec.at.z "
                "cobj.vec.eye.x cobj.vec.eye.y cobj.vec.eye.z",
            ),
        },
    },
    # A stage whose GX program is live (renderer_adapter_stage_live.c): what
    # its frames read of the DObj tree.
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsStageLiveWatch",
        "tracked_bases": ("dobj", "row"),
        "fields": {
            **_classified(FIELD_CLASS_IMMUTABLE, "row.dobj row.parent"),
            **_classified(FIELD_CLASS_CAMERA, "row.always"),
            **_classified(
                FIELD_CLASS_LIVE,
                "dobj.flags dobj.translate.vec.f.x "
                "row.flags row.place row.turn",
            ),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsStageLiveTurnMark",
        "tracked_bases": ("dobj",),
        "fields": _classified(FIELD_CLASS_LIVE,
                              "dobj.rotate.vec.f.x dobj.scale.vec.f.x"),
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsStageLiveReady",
        "tracked_bases": ("workspace",),
        "fields": {
            **_classified(FIELD_CLASS_IMMUTABLE, "workspace.topology_valid"),
            **_classified(FIELD_CLASS_LIVE,
                          "workspace.steady_admission_generation"),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterCommitNativeStageDisplay",
        "tracked_bases": ("workspace",),
        "fields": {
            # `segment_bloom` is rebuilt whenever `segments` is written.
            **_classified(FIELD_CLASS_IMMUTABLE,
                          "workspace.segment_bloom workspace.segments"),
            **_classified(FIELD_CLASS_CALLBACK, "workspace.packet_active"),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterCommitLiveStageDisplay",
        "tracked_bases": ("workspace",),
        "fields": {
            **_classified(FIELD_CLASS_IMMUTABLE,
                          "workspace.segment_bloom workspace.segments "
                          "workspace.steady_segment_roots"),
            **_classified(FIELD_CLASS_LIVE,
                          "workspace.steady_admission_generation"),
            **_classified(FIELD_CLASS_CALLBACK, "workspace.packet_active"),
        },
    },
    {
        "path": "src/port/reloc_backend_renderer_dl.c",
        "closure": "ndsRendererAdapterFinishNativeStageOwner",
        "tracked_bases": ("workspace",),
        "fields": _classified(
            FIELD_CLASS_CALLBACK,
            "workspace.active workspace.next_segment workspace.packet_active",
        ),
    },
)


# Task 23R's 588-field source certificate remains a stable baseline.  Task 26
# adds only these generated-program closures, so keep their reads separately
# counted while applying the same fail-closed classification audit.
SEGMENT0_GENERATED_CLOSURE_POLICIES = (
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererNativeStageValidateGeneratedSegment0",
        "tracked_bases": (
            "certificate", "generated", "run", "segment", "span", "tail",
        ),
        "fields": _classified(
            FIELD_CLASS_IMMUTABLE,
            """
            certificate.asset_base_mask certificate.binding_count
            certificate.dobj_count certificate.final_tail_span
            certificate.first_binding certificate.first_dobj
            certificate.first_run certificate.first_state
            certificate.first_texture_epoch certificate.hot_checksum
            certificate.link certificate.live_operand_mask
            certificate.material_count certificate.owner
            certificate.prepared_dense_checksum
            certificate.prepared_dense_count
            certificate.prepared_dense_offset_count certificate.run_count
            certificate.segment_index certificate.source_checksum
            certificate.state_count certificate.submit_class
            certificate.sync_count certificate.table_checksum
            certificate.texture_epoch_count certificate.triangle_count
            generated.binding_composed_index generated.run_index
            run.binding_index run.flags run.submit_class run.texture_epoch
            run.triangle_count segment.binding_count segment.dobj_count
            segment.first_binding segment.first_dobj segment.first_run
            segment.link segment.owner segment.run_count span.first_state
            span.state_count span.sync_count tail.first_state
            tail.state_count tail.sync_count
            """,
        ),
    },
    {
        "path": "src/nds/nds_renderer.c",
        "closure": "ndsRendererNativeStagePrepareGeneratedSegment0",
        # The certificate's counts were read only by the counters the flag
        # resolution removed (cb344c4671b).
        "tracked_bases": ("frame", "stats"),
        "fields": {
            **_classified(FIELD_CLASS_IMMUTABLE, "frame.asset_bases"),
            **_classified(
                FIELD_CLASS_CALLBACK,
                """
                stats.blend_color stats.color_command_count
                stats.geometry_clear_mask stats.geometry_command_count
                stats.geometry_mode stats.geometry_set_mask
                stats.sync_command_count
                """,
            ),
        },
        "tracked_static_bases": ("sNdsNativeStageValidationCache",),
        "static_fields": _classified(
            FIELD_CLASS_IMMUTABLE,
            "sNdsNativeStageValidationCache.valid",
        ),
    },
    # ndsRendererNativeStageHashGeneratedSegment0Outputs, the lab GX
    # hash's segment-0 output hash, went with its flag (cb344c4671b).
)


GENERATED_RUNTIME_FIELDS = {
    "NDSNativeStageAsset": ("payload_size",),
    "NDSNativeStageSegment": (
        "first_dobj", "dobj_count", "owner", "first_binding",
        "binding_count", "initial_geometry", "first_run", "run_count",
        "reserved",
    ),
    "NDSNativeStageDObj": (
        "parent_index", "binding_index", "transform_flags", "owner", "depth",
    ),
    "NDSNativeStageBinding": (
        "root_offset", "first_vertex", "first_run", "first_epoch",
        "source_vertex_count", "run_count", "texture_epoch_count",
        "asset_index", "material_event",
    ),
    "NDSNativeStageRun": (
        "first_corner", "triangle_count", "binding_index", "texture_epoch",
        "submit_class", "state_policy", "flags",
    ),
    "NDSNativeStageDenseVertex": (
        "x", "y", "z", "s", "t", "matrix_binding", "packed_cache_shift",
        "rgba",
    ),
    "NDSNativeStageTextureEpoch": (
        "source_command_offset", "asset_index", "policy_index",
        "material_event",
    ),
    "NDSNativeStageMaterialEvent": (
        "mobj_offset", "binding_index", "asset_index", "material_slot",
        "segment_index", "source_command_count",
    ),
    "NDSNativeStageStatePolicy": (
        "combine_w0", "combine_w1", "othermode_h", "othermode_l",
        "geometry_mode",
    ),
    "NDSNativeStageStateDelta": (
        "w0", "w1", "effect", "asset_index", "material_event",
        "material_command",
    ),
    "NDSNativeStageStateSpan": ("first_state", "state_count", "sync_count"),
    "NDSNativeStageGeneratedRun": (
        "run_index", "binding_composed_index",
    ),
    "NDSNativeStageGeneratedCertificate": (
        "source_checksum", "table_checksum", "hot_checksum",
        "prepared_dense_checksum", "first_state", "state_count",
        "sync_count", "segment_index", "first_dobj", "dobj_count",
        "owner", "link", "submit_class", "first_binding",
        "binding_count", "first_run", "run_count", "first_texture_epoch",
        "triangle_count", "texture_epoch_count", "live_operand_mask",
        "asset_base_mask", "material_count", "final_tail_span",
        "prepared_dense_count", "prepared_dense_offset_count",
    ),
    "sNdsNativeStageCorners": ("all_indices",),
    "sNdsNativeStageStateSequence": ("all_indices",),
}


@dataclass(frozen=True, order=True)
class PointerRef:
    asset_id: int
    offset: int


@dataclass(frozen=True)
class O2RResource:
    spec: InputSpec
    source: bytes
    payload: bytes
    file_id: int
    internal: dict[int, PointerRef]
    external: dict[int, PointerRef]

    def pointer_at(self, slot_offset: int) -> PointerRef | None:
        return self.internal.get(slot_offset) or self.external.get(slot_offset)


def checked_bytes(repo_root: Path, spec: InputSpec) -> bytes:
    path = repo_root / spec.path
    if not path.is_file():
        raise falsify(f"required input is absent: {spec.path}")
    payload = path.read_bytes()
    actual = sha256(payload)
    if actual != spec.sha256:
        raise falsify(f"{spec.path}: SHA256 {actual} != pinned {spec.sha256}")
    return payload


def load_o2r(repo_root: Path, spec: InputSpec) -> O2RResource:
    source = checked_bytes(repo_root, spec)
    if len(source) < 0x50 or source[4:8] != b"OLER":
        raise falsify(f"{spec.path}: invalid O2R header")
    file_id, internal_head, external_head, extern_count = struct.unpack_from(
        "<IHHI", source, 0x40
    )
    if spec.file_id is not None and file_id != spec.file_id:
        raise falsify(f"{spec.path}: file ID {file_id} != {spec.file_id}")
    extern_ids_offset = 0x4C
    extern_ids_end = extern_ids_offset + extern_count * 2
    if extern_ids_end + 4 > len(source):
        raise falsify(f"{spec.path}: truncated extern table")
    extern_ids = (
        list(struct.unpack_from(f"<{extern_count}H", source, extern_ids_offset))
        if extern_count
        else []
    )
    data_size = struct.unpack_from("<I", source, extern_ids_end)[0]
    payload = source[extern_ids_end + 4 :]
    if len(payload) != data_size:
        raise falsify(
            f"{spec.path}: payload bytes {len(payload)} != declared {data_size}"
        )
    if spec.payload_sha256 is not None and sha256(payload) != spec.payload_sha256:
        raise falsify(f"{spec.path}: payload SHA256 changed")

    def walk_chain(
        head: int, dependencies: Sequence[int] | None
    ) -> dict[int, PointerRef]:
        result: dict[int, PointerRef] = {}
        dependency_index = 0
        guard = len(payload) // 4 + 1
        cursor = head
        while cursor != 0xFFFF:
            slot = cursor * 4
            if guard == 0 or slot + 4 > len(payload) or slot in result:
                raise falsify(f"{spec.path}: malformed relocation chain")
            guard -= 1
            word = struct.unpack_from(">I", payload, slot)[0]
            target_file = file_id
            if dependencies is not None:
                if dependency_index >= len(dependencies):
                    raise falsify(f"{spec.path}: extern chain exceeds file table")
                target_file = dependencies[dependency_index]
                dependency_index += 1
            result[slot] = PointerRef(target_file, (word & 0xFFFF) * 4)
            cursor = word >> 16
        if dependencies is not None and dependency_index != len(dependencies):
            raise falsify(f"{spec.path}: extern chain/file table mismatch")
        return result

    internal = walk_chain(internal_head, None)
    external = walk_chain(external_head, extern_ids)
    if spec.internal_fixups is not None and len(internal) != spec.internal_fixups:
        raise falsify(
            f"{spec.path}: internal fixups {len(internal)} != "
            f"{spec.internal_fixups}"
        )
    if spec.external_fixups is not None and len(external) != spec.external_fixups:
        raise falsify(
            f"{spec.path}: external fixups {len(external)} != "
            f"{spec.external_fixups}"
        )
    return O2RResource(spec, source, payload, file_id, internal, external)


def load_and_validate_text(
    repo_root: Path, stage: str | object = "dreamland"
) -> dict[str, str]:
    desc = _resolve_stage(stage)
    specs = _text_inputs_from_descriptor(desc)
    texts = {
        name: checked_bytes(repo_root, spec).decode("utf-8")
        for name, spec in specs.items()
    }
    required = {key: tuple(tokens) for key, tokens in desc.text_contract_tokens.items()}
    for name, tokens in required.items():
        for token in tokens:
            if token not in texts[name]:
                raise falsify(f"{specs[name].path}: missing contract {token!r}")
    return texts


OWNER_LAYER0 = 0
OWNER_LAYER1 = 1
OWNER_LAYER2 = 2
OWNER_LAYER3 = 3
OWNER_MAP0 = 4
OWNER_MAP1 = 5
OWNER_MAP2 = 6
OWNER_MAP3 = 7


@dataclass(frozen=True)
class OwnerSpec:
    owner: int
    name: str
    resource_name: str
    dobj_offset: int
    descriptor_count: int
    link: int
    callback: str
    dl_links: bool = False
    # Source-created DObjs whose display list is not stored in a DObjDesc
    # table. Inishie's two scale platforms are constructed directly from
    # GRInishieMap.map_nodes (grinishie.c:372), which points at file-155 DL
    # 0x05F0. Their live translation remains runtime-owned.
    direct_root: int | None = None


@dataclass(frozen=True)
class SourceBindingRoot:
    dobj_index: int
    offset: int
    head: int


# Actual gcCaptureCameraGObj link order, not constructor/source declaration
# order.  Keeping binding/run spans contiguous removes runtime indirection.
def _owner_specs_from_descriptor(desc) -> tuple:
    return tuple(OwnerSpec(*row) for row in desc.owner_specs)


def _owner_live_dobj_count(owner: OwnerSpec) -> int:
    return 1 if owner.direct_root is not None else owner.descriptor_count - 1


def _binding_lookup_key(owner: OwnerSpec, resource: O2RResource,
                        root: int) -> tuple[int, ...]:
    # The two Inishie platform GObjs intentionally share one source DL. They
    # remain separate runtime DObjs and therefore separate native bindings.
    return ((resource.file_id, root, owner.owner)
            if owner.direct_root is not None else
            (resource.file_id, root))


def _material_sources_from_descriptor(desc) -> tuple:
    return tuple(MaterialSource(*row) for row in desc.material_sources)


OWNER_SPECS = _owner_specs_from_descriptor(_STAGE_DEFAULT)


@dataclass(frozen=True)
class MaterialSource:
    asset_id: int
    binding_root: int
    mobj_offset: int
    # gcDrawMObjForDObj branches the consumer DL to segment 0xE + 8*i, one
    # Gfx per MObj of the DObj. Dream Land's single-material bindings keep
    # the historical three-field rows (index 0); a DObj with several MObjs
    # must name the slot its DL selects.
    segment_index: int = 0


MATERIAL_SOURCES = _material_sources_from_descriptor(_STAGE_DEFAULT)


@dataclass(frozen=True)
class MaterialEvent:
    mobj_offset: int
    binding_index: int
    asset_index: int
    material_slot: int
    segment_index: int
    source_command_count: int
    flags: int
    opcodes: tuple[int, ...]


@dataclass(frozen=True)
class CommandEvent:
    source_offset: int
    op: int
    w0: int
    w1: int
    asset_id: int
    material_event: int = INVALID_U8
    material_command: int = INVALID_U8


@dataclass(frozen=True)
class StageAsset:
    asset_id: int
    payload_size: int
    payload_checksum: int
    flags: int


@dataclass(frozen=True)
class StageSegment:
    first_dobj: int
    dobj_count: int
    owner: int
    link: int
    first_binding: int
    binding_count: int
    initial_geometry: int
    first_run: int
    run_count: int


@dataclass(frozen=True)
class StageDObj:
    source_checksum: int
    parent_index: int
    binding_index: int
    transform_flags: int
    owner: int
    depth: int


@dataclass(frozen=True)
class StageBinding:
    root_offset: int
    traversal_checksum: int
    first_vertex: int
    first_run: int
    first_epoch: int
    source_command_count: int
    vertex_command_count: int
    source_vertex_count: int
    triangle_command_count: int
    triangle_count: int
    run_count: int
    texture_epoch_count: int
    asset_index: int
    material_event: int


@dataclass(frozen=True)
class StageRun:
    first_corner: int
    triangle_count: int
    binding_index: int
    texture_epoch: int
    submit_class: int
    state_policy: int
    flags: int


@dataclass(frozen=True)
class DenseVertex:
    x: int
    y: int
    z: int
    s: int
    t: int
    matrix_binding: int
    cache_slot: int
    rgba: int


@dataclass(frozen=True)
class TextureEpoch:
    source_command_offset: int
    asset_index: int
    policy_index: int
    material_event: int
    flags: int


@dataclass(frozen=True)
class StatePolicy:
    state_hash: int
    texture_hash: int
    combine_w0: int
    combine_w1: int
    othermode_h: int
    othermode_l: int
    geometry_mode: int


@dataclass(frozen=True)
class StateDelta:
    w0: int
    w1: int
    effect: int
    asset_index: int
    material_event: int
    material_command: int


@dataclass(frozen=True)
class StateSpan:
    first_state: int
    state_count: int
    sync_count: int


@dataclass(frozen=True)
class Packet:
    assets: tuple[StageAsset, ...]
    segments: tuple[StageSegment, ...]
    dobjs: tuple[StageDObj, ...]
    bindings: tuple[StageBinding, ...]
    runs: tuple[StageRun, ...]
    vertices: tuple[DenseVertex, ...]
    corners: tuple[int, ...]
    epochs: tuple[TextureEpoch, ...]
    materials: tuple[MaterialEvent, ...]
    policies: tuple[StatePolicy, ...]
    state_deltas: tuple[StateDelta, ...]
    state_sequence: tuple[int, ...]
    state_spans: tuple[StateSpan, ...]
    source_command_count: int
    vertex_command_count: int
    triangle_command_count: int
    # Task 51: baked world matrix per binding (flat-16 s20.12, row-major).
    # Lives outside the 16 KiB slab as a flag-gated const table; not counted
    # in slab_bytes so the published ROM stays byte-identical at default.
    baked_world_matrices: tuple[tuple[int, ...], ...] = ()
    # Supplemental linkage for packets with source DObjDLLink owners. Empty
    # for the frozen direct-DL ABI; multiple bindings may share one DObj.
    binding_dobjs: tuple[int, ...] = ()
    binding_heads: tuple[int, ...] = ()
    dl_link_owner_mask: int = 0

    def slab_bytes(self) -> int:
        return (
            len(self.assets) * 16
            + len(self.segments) * 12
            + len(self.dobjs) * 12
            + len(self.bindings) * 28
            + len(self.runs) * 8
            + len(self.vertices) * 16
            + len(self.corners) * 2
            + len(self.epochs) * 8
            + len(self.materials) * 12
            + len(self.policies) * 28
            + len(self.state_deltas) * 12
            + len(self.state_sequence)
            + len(self.state_spans) * 4
            + PRODUCTION_SYMBOL_BYTES
            + len(self.binding_dobjs) * 2
            + len(self.binding_heads)
        )


@dataclass(frozen=True)
class GeneratedStageRun:
    run_index: int
    binding_composed_index: int


@dataclass(frozen=True)
class GeneratedStageCertificate:
    source_checksum: int
    table_checksum: int
    hot_checksum: int
    prepared_dense_checksum: int
    first_state: int
    state_count: int
    sync_count: int
    segment_index: int
    first_dobj: int
    dobj_count: int
    owner: int
    link: int
    submit_class: int
    first_binding: int
    binding_count: int
    first_run: int
    run_count: int
    first_texture_epoch: int
    triangle_count: int
    texture_epoch_count: int
    live_operand_mask: int
    asset_base_mask: int
    material_count: int
    final_tail_span: int
    prepared_dense_count: int
    prepared_dense_offset_count: int


@dataclass(frozen=True)
class GeneratedStageProgram:
    certificate: GeneratedStageCertificate
    runs: tuple[GeneratedStageRun, ...]
    instructions: tuple[tuple[str, tuple[int, ...]], ...]

    def footprint_bytes(self) -> int:
        return (
            GENERATED_SEGMENT_COLD_BYTES
            + len(self.runs) * GENERATED_SEGMENT_HOT_ROW_BYTES
        )


def checked_u32(payload: bytes, offset: int, context: str) -> int:
    if offset < 0 or offset + 4 > len(payload):
        raise falsify(f"{context}: u32 at 0x{offset:x} is out of range")
    return struct.unpack_from(">I", payload, offset)[0]


def material_opcodes(flags: int, has_palettes: bool) -> tuple[int, ...]:
    # First command is the segment table's branch-list command.  The rest are
    # exactly gcDrawMObjForDObj's generated material program, including ENDDL.
    result = [OP_DL]
    if not (flags & MOBJ_FLAG_PALETTE) and has_palettes:
        result.append(OP_SETTIMG)
    if flags & MOBJ_FLAG_PALETTE:
        result.append(OP_SETTIMG)
        if flags & (MOBJ_FLAG_SPLIT | MOBJ_FLAG_ALPHA):
            result.extend(
                (OP_RDPTILESYNC, OP_SETTILE, OP_RDPLOADSYNC, OP_LOADTLUT,
                 OP_RDPPIPESYNC)
            )
    if flags & MOBJ_FLAG_LIGHT1:
        result.extend((OP_MOVEWORD, OP_MOVEWORD))
    if flags & MOBJ_FLAG_LIGHT2:
        result.extend((OP_MOVEWORD, OP_MOVEWORD))
    if flags & (MOBJ_FLAG_PRIMCOLOR | MOBJ_FLAG_FRAC | 0x8):
        result.append(OP_SETPRIMCOLOR)
    if flags & MOBJ_FLAG_ENVCOLOR:
        result.append(OP_SETENVCOLOR)
    if flags & MOBJ_FLAG_BLENDCOLOR:
        result.append(OP_SETBLENDCOLOR)
    if flags & (MOBJ_FLAG_FRAC | MOBJ_FLAG_SPLIT):
        result.append(OP_SETTIMG)
        if flags & (MOBJ_FLAG_FRAC | MOBJ_FLAG_ALPHA):
            result.extend((OP_RDPLOADSYNC, OP_LOADBLOCK, OP_RDPLOADSYNC))
    if flags & (MOBJ_FLAG_FRAC | MOBJ_FLAG_ALPHA):
        result.append(OP_SETTIMG)
    if flags & 0x20:
        result.append(OP_SETTILESIZE)
    if flags & 0x40:
        result.append(OP_SETTILESIZE)
    if flags & MOBJ_FLAG_TEXTURE:
        result.append(OP_TEXTURE)
    result.append(OP_ENDDL)
    return tuple(result)


def build_material_events(
    resources: dict[str, O2RResource],
    binding_lookup: dict[tuple[int, int], int],
    asset_index: dict[int, int],
    stage: str | object = "dreamland",
) -> tuple[MaterialEvent, ...]:
    desc = _resolve_stage(stage)
    sources = _material_sources_from_descriptor(desc)
    by_id = {resource.file_id: resource for resource in resources.values()}
    result: list[MaterialEvent] = []
    seen_segments: set[tuple[int, int]] = set()
    for slot, source in enumerate(sources):
        resource = by_id[source.asset_id]
        if source.mobj_offset + 0x78 > len(resource.payload):
            raise falsify(f"MObjSub 0x{source.mobj_offset:x} is truncated")
        if source.segment_index % 8 != 0:
            raise falsify(
                f"MObjSub 0x{source.mobj_offset:x}: segment index "
                f"0x{source.segment_index:x} is not a Gfx-aligned branch slot"
            )
        flags = struct.unpack_from(">H", resource.payload, source.mobj_offset + 0x30)[0]
        if flags == 0:
            # gcDrawMObjForDObj (sys/objdisplay.c:1239-1242) draws a zero
            # flag word as TEXTURE | 0x20 | ALPHA; the runtime's material
            # flags (ndsRendererAdapterMaterialFlags) say the same.
            flags = MOBJ_FLAG_TEXTURE | 0x20 | MOBJ_FLAG_ALPHA
        palette_ref = resource.pointer_at(source.mobj_offset + 0x2C)
        palette_word = checked_u32(
            resource.payload, source.mobj_offset + 0x2C, "MObj palettes"
        )
        if palette_ref is None and palette_word != 0:
            raise falsify(f"MObjSub 0x{source.mobj_offset:x}: unresolved palettes")
        opcodes = material_opcodes(flags, palette_ref is not None)
        binding_index = binding_lookup.get((source.asset_id, source.binding_root))
        if binding_index is None:
            raise falsify(
                f"material root {source.asset_id}:0x{source.binding_root:x} "
                "is not a selected binding"
            )
        segment_key = (binding_index, source.segment_index)
        if segment_key in seen_segments:
            raise falsify(
                f"binding {binding_index}: two materials claim segment index "
                f"0x{source.segment_index:x}"
            )
        seen_segments.add(segment_key)
        result.append(
            MaterialEvent(
                source.mobj_offset,
                binding_index,
                asset_index[source.asset_id],
                slot,
                source.segment_index,
                len(opcodes),
                flags,
                opcodes,
            )
        )
    if tuple(event.source_command_count for event in result) != tuple(
        desc.material_command_partition
    ):
        raise falsify(
            "segment-E command partition changed: "
            f"{tuple(event.source_command_count for event in result)}"
        )
    return tuple(result)


def descriptor_rows(
    resource: O2RResource,
    owner: OwnerSpec,
    global_first: int,
    binding_lookup: dict[tuple[int, int], int],
) -> tuple[list[StageDObj], list[int]]:
    result: list[StageDObj] = []
    display_offsets: list[int] = []

    if owner.direct_root is not None:
        root = SourceBindingRoot(0, owner.direct_root, 0)
        resolved_index = binding_lookup.get(
            _binding_lookup_key(owner, resource, root.offset), INVALID_U16)
        if resolved_index == INVALID_U16:
            raise falsify(
                f"{owner.name}: direct display list 0x{root.offset:x} is unbound"
            )
        # A gcAddDObjForGObj(display-list) platform has no source DObjDesc
        # row. Keep a source-derived synthetic identity with the live display
        # root and a translation-only, parentless pose; runtime supplies the
        # current translation from the source DObj each frame.
        descriptor_bytes = bytearray(44)
        descriptor_bytes[4:8] = struct.pack(">I", root.offset)
        result.append(
            StageDObj(
                fnv1a_bytes(bytes(descriptor_bytes)),
                INVALID_U16,
                resolved_index,
                0,
                owner.owner,
                0,
            )
        )
        display_offsets.append(root.offset)
        return result, display_offsets

    depth_stack: list[int] = []
    roots_by_dobj: dict[int, list[SourceBindingRoot]] = {}
    for root in source_binding_roots(resource, owner):
        roots_by_dobj.setdefault(root.dobj_index, []).append(root)
    for local_index in range(owner.descriptor_count):
        offset = owner.dobj_offset + local_index * 44
        if offset + 44 > len(resource.payload):
            raise falsify(f"{owner.name}: DObjDesc table is truncated")
        descriptor_id = checked_u32(resource.payload, offset, "DObj id")
        ref = resource.pointer_at(offset + 4)
        raw_pointer = checked_u32(resource.payload, offset + 4, "DObj display")
        if local_index == owner.descriptor_count - 1:
            if descriptor_id != 18 or ref is not None or raw_pointer != 0:
                raise falsify(f"{owner.name}: invalid DObj sentinel")
            continue
        depth = descriptor_id & 0xFFF
        transform_flags = (descriptor_id >> 12) & 0xF
        if local_index == 0:
            if depth != 0:
                raise falsify(f"{owner.name}: first DObj depth is {depth}")
            parent_index = INVALID_U16
        else:
            if depth == 0 or depth - 1 >= len(depth_stack):
                raise falsify(
                    f"{owner.name}: DObj {local_index} has no parent at depth {depth}"
                )
            parent_index = global_first + depth_stack[depth - 1]
        if len(depth_stack) <= depth:
            depth_stack.append(local_index)
        else:
            depth_stack[depth] = local_index
            del depth_stack[depth + 1 :]

        binding_index = INVALID_U16
        normalized_pointer = 0
        if ref is not None:
            if ref.asset_id != resource.file_id:
                raise falsify(f"{owner.name}: external DObj display list")
            for root in roots_by_dobj.get(local_index, ()):
                resolved_index = binding_lookup.get(
                    _binding_lookup_key(owner, resource, root.offset), INVALID_U16)
                if resolved_index == INVALID_U16:
                    raise falsify(f"{owner.name}: display list 0x{root.offset:x} is unbound")
                if binding_index == INVALID_U16:
                    binding_index = resolved_index
                    normalized_pointer = root.offset
                display_offsets.append(root.offset)
        elif raw_pointer != 0:
            raise falsify(f"{owner.name}: unresolved DObj display pointer")

        descriptor_bytes = bytearray(resource.payload[offset : offset + 44])
        descriptor_bytes[4:8] = struct.pack(">I", normalized_pointer)
        result.append(
            StageDObj(
                fnv1a_bytes(bytes(descriptor_bytes)),
                parent_index,
                binding_index,
                transform_flags,
                owner.owner,
                depth,
            )
        )
    return result, display_offsets


# Task 51: baked world matrix per binding. The runtime computes these every
# frame via ndsRendererAdapterBuildDObjWorldMatrixUncached (parent-chain
# compose of syMatrixTraRotRpyRSca local matrices); the bake reproduces that
# host-side bit-for-bit so a Task 51 path can emit MTX_MULT4x3 of a constant
# matrix instead of CPU-composing projection x view x model per binding. The
# Task 49 differ is the correctness gate (Tier 1 geometry = 0, Tier 2 matrix
# effective-transform <= 1.0 screen-px).
def baked_stage_world_matrices(
    resources: dict[str, O2RResource],
    dobjs: list[StageDObj],
    repo_root: Path,
    stage: str | object = "dreamland",
    binding_dobjs: Sequence[int] = (),
) -> tuple[tuple[int, ...], ...]:
    """One flat-16 world matrix (row-major s20.12) per binding, indexed by
    binding_index. Each binding has exactly one owning DObj (verified 1:1), so
    a binding's world = its DObj's parent-chain world.
    """
    desc = _resolve_stage(stage)
    owners = _owner_specs_from_descriptor(desc)
    sin_table = stage_matrix_math._load_sint_table(repo_root)

    # Walk every owner's descriptor table once, building a per-global-DObj local
    # matrix.  The global index ordering matches generate()'s dobjs list
    # (owner-by-owner, sentinel excluded).
    local_matrices: list[stage_matrix_math.NdsMatrix20p12] = []
    for owner in owners:
        resource = resources[owner.resource_name]
        if owner.direct_root is not None:
            # Direct platform roots have no authored local descriptor pose;
            # their source collision DObj translation is live at draw time.
            local_matrices.append(stage_matrix_math.NdsMatrix20p12.identity())
            continue
        for local_index in range(owner.descriptor_count - 1):
            offset = owner.dobj_offset + local_index * 44
            tail = resource.payload[offset + 8 : offset + 44]
            translate_rotate_scale = struct.unpack(">9f", tail)
            translate = translate_rotate_scale[0:3]
            rotate = translate_rotate_scale[3:6]
            scale = translate_rotate_scale[6:9]
            local_matrices.append(
                stage_matrix_math.build_local_from_descriptor(
                    translate, rotate, scale, sin_table))

    if len(local_matrices) != len(dobjs):
        raise falsify(
            f"baked local matrix count {len(local_matrices)} != dobj count "
            f"{len(dobjs)}")

    # Compose each DObj's parent-chain world (root -> self), matching
    # ndsRendererAdapterBuildDObjWorldMatrixUncached.
    world_by_dobj: list[stage_matrix_math.NdsMatrix20p12] = []
    for index, dobj in enumerate(dobjs):
        chain_indices: list[int] = []
        cursor = index
        # parent_index is INVALID_U16 at the root; the depth is bounded by the
        # topology the generator already validated.
        guard = 0
        while cursor != INVALID_U16 and guard <= len(dobjs):
            chain_indices.append(cursor)
            parent = dobjs[cursor].parent_index
            if parent == INVALID_U16:
                break
            cursor = parent
            guard += 1
        chain = [local_matrices[i] for i in reversed(chain_indices)]
        world_by_dobj.append(stage_matrix_math.build_world_from_chain(chain))

    # Bind by binding_index: each binding owns exactly one DObj.
    baked: list[tuple[int, ...] | None] = [None] * int(
        desc.expected_counts["bindings"]
    )
    mapping = (enumerate(binding_dobjs) if binding_dobjs else
               ((dobj.binding_index, index) for index, dobj in enumerate(dobjs)
                if dobj.binding_index != INVALID_U16))
    for binding_index, index in mapping:
        matrix = world_by_dobj[index]
        flat = tuple(
            int(matrix.m[row][col]) for row in range(4) for col in range(4))
        if baked[binding_index] is None:
            baked[binding_index] = flat
    if any(entry is None for entry in baked):
        missing = [i for i, entry in enumerate(baked) if entry is None]
        raise falsify(f"baked world matrix missing for bindings {missing}")
    return tuple(baked)  # type: ignore[return-value]



def source_binding_roots(resource: O2RResource, owner: OwnerSpec) -> list[SourceBindingRoot]:
    """Resolve every source display list, including all entries of a DLLink.

    gcDrawDObjTreeDLLinksForGObj walks to list_id 4, emitting each non-null
    entry to its own display head. A DObj may therefore own multiple bindings.
    Keep DObj/link preorder here; execution ordering is a separate concern.
    """
    if owner.direct_root is not None:
        return [SourceBindingRoot(0, owner.direct_root, 0)]

    roots: list[SourceBindingRoot] = []
    for index in range(owner.descriptor_count - 1):
        slot = owner.dobj_offset + index * 44 + 4
        ref = resource.pointer_at(slot)
        if ref is None:
            if checked_u32(resource.payload, slot, "DObj display") != 0:
                raise falsify(f"{owner.name}: unresolved display pointer")
            continue
        if ref.asset_id != resource.file_id:
            raise falsify(f"{owner.name}: external selected display list")
        if not owner.dl_links:
            roots.append(SourceBindingRoot(index, ref.offset, 0))
            continue
        for link_offset in range(ref.offset, len(resource.payload) - 7, 8):
            head = checked_u32(resource.payload, link_offset, "DLLink head")
            target = resource.pointer_at(link_offset + 4)
            raw_target = checked_u32(resource.payload, link_offset + 4, "DLLink target")
            if head == 4:
                if target is not None or raw_target != 0:
                    raise falsify(f"{owner.name}: non-null DLLink sentinel")
                break
            if head > 3:
                raise falsify(f"{owner.name}: invalid display head {head}")
            if target is None:
                if raw_target != 0:
                    raise falsify(f"{owner.name}: unresolved DLLink target")
                continue
            if target.asset_id != resource.file_id:
                raise falsify(f"{owner.name}: external DLLink target")
            roots.append(SourceBindingRoot(index, target.offset, head))
        else:
            raise falsify(f"{owner.name}: unterminated DLLink table")
    return roots


def selected_roots(resource: O2RResource, owner: OwnerSpec) -> list[int]:
    return [root.offset for root in source_binding_roots(resource, owner)]


def decode_vertex(resource: O2RResource, offset: int) -> tuple[int, ...]:
    if offset < 0 or offset + 16 > len(resource.payload):
        raise falsify(f"vertex 0x{offset:x} is out of range")
    x, y, z, _flag, s, t, r, g, b, a = struct.unpack_from(
        ">hhhHhhBBBB", resource.payload, offset
    )
    if a == 0:
        # LOAD-BEARING, and conditioned at the triangle rather than removed.
        # Measured over all 39 stage descriptors: every all-zero triangle sits
        # on a material whose combine alpha mux never selects SHADE, so the
        # byte is unused and 0xFF is the N64 result -- while POLY_ALPHA 0 is
        # WIREFRAME on DS, not invisible. Four other generators call this, so
        # the promotion stays here; the triangle rule below is what decides
        # when a zero byte is real data.
        a = 0xFF
    return x, y, z, s, t, (r << 24) | (g << 16) | (b << 8) | a


def decode_triangles(op: int, w0: int, w1: int) -> tuple[tuple[int, int, int], ...]:
    packed = [w0 & 0xFFFFFF]
    if op == OP_TRI2:
        packed.append(w1 & 0xFFFFFF)
    result = []
    for triangle in packed:
        result.append(
            (
                ((triangle >> 16) & 0xFF) // 2,
                ((triangle >> 8) & 0xFF) // 2,
                (triangle & 0xFF) // 2,
            )
        )
    return tuple(result)


@dataclass
class SourceState:
    geometry_mode: int
    othermode_h: int = DEFAULT_OTHERMODE_H
    othermode_l: int = 0
    # The RSP's G_SHADING_SMOOTH bit, tracked apart from geometry_mode so the
    # policies (and every runtime policy match) stay as they were.
    shading_smooth: bool = True
    # The RSP's G_LIGHTING bit as the battle scenes leave it: every battle's
    # pre-render function (scVSBattleFuncLights, sc1PGameFuncLights,
    # sc1PBonusStageFuncLights) sets it before the map draws. Also tracked
    # apart from geometry_mode, for the same reason.
    lighting: bool = True
    # gSPLightColor words (G_MW_LIGHTCOL): light 1 is the directional
    # light, light 2 the ambient one under gSPNumLights(1). None until set.
    light_diffuse: int | None = None
    light_ambient: int | None = None
    combine_w0: int = 0
    combine_w1: int = 0
    state_hash: int = 2166136261
    texture_hash: int = 2166136261

    def policy(self) -> StatePolicy:
        return StatePolicy(
            self.state_hash,
            self.texture_hash,
            self.combine_w0,
            self.combine_w1,
            self.othermode_h,
            self.othermode_l,
            self.geometry_mode,
        )


G_ACMUX_COMBINED = 0
G_ACMUX_TEXEL0 = 1
G_ACMUX_SHADE = 4
G_CCMUX_SHADE = 4
G_AC_MASK = 3           # othermode_l's alpha compare
G_CYCLETYPE_MASK = 3 << 20
G_CYC_2CYCLE = 1 << 20


def draws_a_light(state: "SourceState") -> bool:
    """One cycle of colour = SHADE, alpha = TEXEL0: the texture is only how
    much of the light there is (Board the Platforms, Mario's hot floor)."""
    w0, w1 = state.combine_w0, state.combine_w1
    return (
        (state.othermode_h & G_CYCLETYPE_MASK) != G_CYC_2CYCLE
        and ((w0 >> 20) & 15, (w1 >> 28) & 15, (w0 >> 15) & 31, (w1 >> 15) & 7)
        == (15, 15, 31, G_CCMUX_SHADE)
        and ((w0 >> 12) & 7, (w1 >> 12) & 7, (w0 >> 9) & 7, (w1 >> 9) & 7)
        == (7, 7, 7, G_ACMUX_TEXEL0))


def combine_alpha_reads_shade(state: "SourceState") -> bool:
    """TRUE when the combine's alpha output can read shade (vertex) alpha.

    Mirror of ndsRendererHardwareOutputUsesAlpha(stats, ACMUX_SHADE),
    src/nds/nds_renderer_textures_effects.c:797 -- the runtime's own decision
    for a stage run. The c/d-slot-only test is that function's, not a loosened
    one: a and b are the lerp endpoints and cannot matter when c is zero.
    """
    w0 = state.combine_w0
    w1 = state.combine_w1
    if w0 == 0 and w1 == 0:
        return False
    cycle1 = (((w0 >> 9) & 7) == G_ACMUX_SHADE or
              ((w1 >> 9) & 7) == G_ACMUX_SHADE)
    if (state.othermode_h & G_CYCLETYPE_MASK) != G_CYC_2CYCLE:
        return cycle1
    if ((w1 >> 18) & 7) == G_ACMUX_SHADE or (w1 & 7) == G_ACMUX_SHADE:
        return True
    if (((w1 >> 18) & 7) == G_ACMUX_COMBINED or
            (w1 & 7) == G_ACMUX_COMBINED):
        return cycle1
    return False


def combine_reads_texel(state: "SourceState") -> bool:
    """TRUE when any combiner input of either cycle can select a texel.

    Deliberately wider than the runtime's use-texture test: a run that is
    handed the alpha ramp must have no texture of its own to lose, and a DS
    polygon samples exactly one.
    """
    w0 = state.combine_w0
    w1 = state.combine_w1
    color_ab = ((w0 >> 20) & 0xF, (w1 >> 28) & 0xF,
                (w0 >> 5) & 0xF, (w1 >> 24) & 0xF)
    # c also reaches TEXEL0_ALPHA (8) and TEXEL1_ALPHA (9).
    color_c = ((w0 >> 15) & 0x1F, w0 & 0x1F)
    small = ((w1 >> 15) & 7, (w0 >> 12) & 7, (w0 >> 9) & 7,
             (w1 >> 12) & 7, (w1 >> 9) & 7, (w1 >> 6) & 7,
             (w1 >> 21) & 7, (w1 >> 18) & 7, (w1 >> 3) & 7, w1 & 7)
    return (any(mux in (1, 2) for mux in color_ab + small)
            or any(mux in (1, 2, 8, 9) for mux in color_c))


def apply_othermode(current: int, op: int, w0: int, w1: int) -> int:
    if op == OP_RDPSETOTHERMODE:
        return w1
    bits = (w0 & 0xFF) + 1
    pos = (w0 >> 8) & 0xFF
    if bits > 32 or pos >= 32 or bits + pos > 32:
        return current
    shift = 32 - pos - bits
    mask = 0xFFFFFFFF if bits == 32 else ((1 << bits) - 1) << shift
    return (current & ~mask) | (w1 & mask)


def state_effect(op: int) -> int:
    effects = {
        OP_SETOTHERMODE_H: STATE_EFFECT_OTHERMODE,
        OP_SETOTHERMODE_L: STATE_EFFECT_OTHERMODE,
        OP_RDPSETOTHERMODE: STATE_EFFECT_OTHERMODE,
        OP_SETCOMBINE: STATE_EFFECT_COMBINE,
        OP_TEXTURE: STATE_EFFECT_TEXTURE,
        OP_GEOMETRYMODE: STATE_EFFECT_GEOMETRY,
        OP_SETTIMG: STATE_EFFECT_IMAGE,
        OP_SETTILE: STATE_EFFECT_TILE,
        OP_LOADTLUT: STATE_EFFECT_LOAD_TLUT,
        OP_LOADBLOCK: STATE_EFFECT_LOAD_BLOCK,
        OP_SETTILESIZE: STATE_EFFECT_TILE_SIZE,
        OP_SETPRIMCOLOR: STATE_EFFECT_PRIM,
        OP_SETBLENDCOLOR: STATE_EFFECT_BLEND,
        OP_SETENVCOLOR: STATE_EFFECT_ENVCOLOR,
        OP_MTX: STATE_EFFECT_MTX,
        OP_MOVEWORD: STATE_EFFECT_MOVEWORD,
        OP_MOVEMEM: STATE_EFFECT_MOVEMEM,
        OP_SETPRIMDEPTH: STATE_EFFECT_PRIMDEPTH,
        OP_SETFOGCOLOR: STATE_EFFECT_FOGCOLOR,
        OP_LOADTILE: STATE_EFFECT_LOADTILE,
    }
    try:
        return effects[op]
    except KeyError as exc:
        raise falsify(f"unsupported executable state opcode 0x{op:02x}") from exc


def compile_state_delta(
    resource: O2RResource,
    event: CommandEvent,
    asset_index: dict[int, int],
) -> StateDelta:
    if event.material_event != INVALID_U8:
        return StateDelta(
            event.w0,
            event.w1,
            STATE_EFFECT_MATERIAL,
            INVALID_U8,
            event.material_event,
            event.material_command,
        )
    ref = resource.pointer_at(event.source_offset + 4)
    if ref is not None:
        if event.op != OP_SETTIMG:
            raise falsify(
                f"asset {resource.file_id}: unsupported state pointer "
                f"for opcode 0x{event.op:02x}"
            )
        if ref.asset_id not in asset_index:
            # The texture lives in a file the descriptor did not list, which
            # is a descriptor fault, not a generator limit: the Fox targets
            # board (2026-09-05) copied Mario's Bonus1CommonImages1 (120) while
            # its display list loads from Bonus1CommonImages2 (121).
            raise falsify(
                f"asset {resource.file_id}: SETTIMG at 0x{event.source_offset:x} "
                f"points into file 0x{ref.asset_id:x} ({ref.asset_id}), which is "
                f"not among this descriptor's o2r_inputs; add that bank "
                f"(reloc_extern_data/ExternDataBank{ref.asset_id}) to the descriptor"
            )
        resolved_w1 = ref.offset
        resolved_asset = asset_index[ref.asset_id]
    else:
        resolved_w1 = event.w1
        resolved_asset = INVALID_U8
    return StateDelta(
        event.w0,
        resolved_w1,
        state_effect(event.op),
        resolved_asset,
        INVALID_U8,
        INVALID_U8,
    )


def apply_state_words(state: SourceState, op: int, w0: int, w1: int) -> None:
    if op == OP_GEOMETRYMODE:
        state.geometry_mode = (state.geometry_mode & w0) | w1
        state.shading_smooth = (
            (state.shading_smooth and (w0 & G_SHADING_SMOOTH) != 0)
            or (w1 & G_SHADING_SMOOTH) != 0)
        state.lighting = (
            (state.lighting and (w0 & G_LIGHTING_BIT) != 0)
            or (w1 & G_LIGHTING_BIT) != 0)
    elif op == OP_SETCOMBINE:
        state.combine_w0 = w0
        state.combine_w1 = w1
    elif op == OP_RDPSETOTHERMODE:
        state.othermode_h = w0 & 0xFFFFFF
        state.othermode_l = w1
    elif op == OP_SETOTHERMODE_H:
        state.othermode_h = apply_othermode(state.othermode_h, op, w0, w1)
    elif op == OP_SETOTHERMODE_L:
        state.othermode_l = apply_othermode(state.othermode_l, op, w0, w1)
    elif op == OP_MOVEWORD and ((w0 >> 16) & 0xFF) == G_MW_LIGHTCOL:
        if (w0 & 0xFFFF) == 0x00:
            state.light_diffuse = (w1 >> 8) & 0xFFFFFF
        elif (w0 & 0xFFFF) == 0x18:
            state.light_ambient = (w1 >> 8) & 0xFFFFFF


def apply_compiled_state_delta(
    assets: Sequence[StageAsset], state: SourceState, delta: StateDelta
) -> None:
    op = delta.w0 >> 24
    if delta.material_event != INVALID_U8:
        normalized = (
            0x4D415433,
            delta.material_event,
            delta.material_command,
            op,
        )
    elif delta.asset_index != INVALID_U8:
        if delta.asset_index >= len(assets):
            raise falsify("compiled state delta asset index is out of range")
        normalized = (
            op,
            delta.w0,
            assets[delta.asset_index].asset_id,
            delta.w1,
        )
    else:
        normalized = (op, delta.w0, delta.w1)
    state.state_hash = fnv1a_u32(normalized, state.state_hash)
    if op in TEXTURE_INVALIDATING_OPS:
        state.texture_hash = fnv1a_u32(normalized, state.texture_hash)
    if delta.material_event == INVALID_U8:
        apply_state_words(state, op, delta.w0, delta.w1)


def normalized_event_words(
    resource: O2RResource, event: CommandEvent
) -> tuple[int, ...]:
    if event.material_event != INVALID_U8:
        return (
            0x4D415433,
            event.material_event,
            event.material_command,
            event.op,
        )
    ref = resource.pointer_at(event.source_offset + 4)
    if ref is not None:
        return (event.op, event.w0, ref.asset_id, ref.offset)
    return (event.op, event.w0, event.w1)


def apply_source_state(
    resource: O2RResource, state: SourceState, event: CommandEvent
) -> None:
    op = event.op
    if op in STATE_OPS or event.material_event != INVALID_U8:
        state.state_hash = fnv1a_u32(
            normalized_event_words(resource, event), state.state_hash
        )
    if op in TEXTURE_INVALIDATING_OPS:
        state.texture_hash = fnv1a_u32(
            normalized_event_words(resource, event), state.texture_hash
        )
    if event.material_event != INVALID_U8:
        return
    apply_state_words(state, op, event.w0, event.w1)


def walk_display_list(
    resource: O2RResource,
    start: int,
    binding_materials: Mapping[int, int],
    materials: Sequence[MaterialEvent],
    stack: tuple[int, ...] = (),
) -> list[CommandEvent]:
    """Expand one display list. ``binding_materials`` maps this binding's
    segment-E branch offsets (0xE0000000 | offset words) to material event
    indices; gcDrawMObjForDObj assigns one 8-byte branch slot per MObj of
    the owning DObj, so a multi-material DObj resolves each branch to its
    own material program."""
    if start in stack:
        raise falsify(f"asset {resource.file_id}: recursive DL 0x{start:x}")
    if start < 0 or start + 8 > len(resource.payload):
        raise falsify(f"asset {resource.file_id}: DL 0x{start:x} is out of range")
    stack += (start,)
    result: list[CommandEvent] = []
    pc = start
    for _ in range(4096):
        w0, w1 = struct.unpack_from(">II", resource.payload, pc)
        op = w0 >> 24
        result.append(CommandEvent(pc, op, w0, w1, resource.file_id))
        if op == OP_DL:
            ref = resource.pointer_at(pc + 4)
            if ref is not None:
                if ref.asset_id != resource.file_id:
                    raise falsify(
                        f"asset {resource.file_id}: external DL at 0x{pc:x}"
                    )
                result.extend(
                    walk_display_list(
                        resource, ref.offset, binding_materials, materials, stack
                    )
                )
                if w0 & (1 << 16):
                    return result
            elif (w1 & 0xFF000000) == 0x0E000000:
                if not binding_materials:
                    raise falsify(
                        f"asset {resource.file_id}: unbound segment-E at 0x{pc:x}"
                    )
                segment_index = w1 & 0xFFFFFF
                material_index = binding_materials.get(segment_index)
                if material_index is None:
                    raise falsify(
                        f"asset {resource.file_id}: segment-E 0x{segment_index:x} "
                        f"at 0x{pc:x} selects no material of this binding"
                    )
                material = materials[material_index]
                for command_index, material_op in enumerate(material.opcodes):
                    result.append(
                        CommandEvent(
                            0x80000000
                            | (material_index << 8)
                            | command_index,
                            material_op,
                            material_op << 24,
                            0,
                            resource.file_id,
                            material_index,
                            command_index,
                        )
                    )
                if w0 & (1 << 16):
                    return result
            else:
                raise falsify(
                    f"asset {resource.file_id}: unresolved DL at 0x{pc:x}"
                )
        if op == OP_ENDDL:
            return result
        pc += 8
        if pc + 8 > len(resource.payload):
            break
    raise falsify(f"asset {resource.file_id}: unterminated DL 0x{start:x}")


def event_checksum(resource: O2RResource, events: Sequence[CommandEvent]) -> int:
    value = 2166136261
    for event in events:
        value = fnv1a_u32((event.source_offset,), value)
        value = fnv1a_u32(normalized_event_words(resource, event), value)
    return value


def validate_callback_contract(
    texts: dict[str, str], stage: str | object = "dreamland"
) -> None:
    desc = _resolve_stage(stage)
    owners = _owner_specs_from_descriptor(desc)
    expected = tuple(tuple(row) for row in desc.callback_partition)
    actual = tuple(
        (owner.name, owner.callback, owner.link)
        for owner in sorted(owners, key=lambda item: item.owner)
    )
    if actual != expected:
        raise falsify(f"callback partition changed: {actual}")
    # The hashes pin the complete files; these targeted checks keep failures
    # comprehensible when the source contract is deliberately updated.
    for _name, callback, _link in expected:
        if not any(callback in text for text in texts.values()):
            raise falsify(f"missing callback definition {callback}")
    if (
        texts[desc.map_constructor_text_key].count(desc.map_constructor_token)
        < desc.map_constructor_min_count
    ):
        raise falsify("Pupupu map constructor call partition changed")


def _append_alpha_midpoint(
    vertices: list[DenseVertex],
    source_alpha: dict[int, int],
    left_index: int,
    right_index: int,
) -> int:
    """One source-derived midpoint on an alpha-graded edge.

    The DS carries alpha per POLYGON, the N64 carried it per vertex and
    interpolated, so a source triangle spanning alpha 0 to 220 collapses to a
    single flat facet here.  Subdividing at edge midpoints keeps every emitted
    vertex on the source surface -- the midpoints are exact averages of source
    positions, so a planar fan stays planar -- while giving the collapse four
    smaller facets to quantize instead of one large one.  Nothing interpolates
    at runtime; this is entirely generation-time.
    """
    left = vertices[left_index]
    right = vertices[right_index]
    if left.matrix_binding != right.matrix_binding:
        raise falsify("alpha subdivision edge crosses matrix bindings")

    def midpoint_signed(a: int, b: int) -> int:
        total = a + b
        return -(((-total) + 1) // 2) if total < 0 else (total + 1) // 2

    def midpoint_u8(a: int, b: int) -> int:
        return (a + b + 1) // 2

    left_alpha = source_alpha.get(left_index, left.rgba & 0xFF)
    right_alpha = source_alpha.get(right_index, right.rgba & 0xFF)
    rgba = 0
    for shift in (24, 16, 8):
        rgba |= (
            midpoint_u8(
                (left.rgba >> shift) & 0xFF,
                (right.rgba >> shift) & 0xFF,
            )
            << shift
        )
    alpha = midpoint_u8(left_alpha, right_alpha)
    rgba |= alpha
    index = len(vertices)
    vertices.append(
        DenseVertex(
            midpoint_signed(left.x, right.x),
            midpoint_signed(left.y, right.y),
            midpoint_signed(left.z, right.z),
            midpoint_signed(left.s, right.s),
            midpoint_signed(left.t, right.t),
            left.matrix_binding,
            left.cache_slot,
            rgba,
        )
    )
    source_alpha[index] = alpha
    return index


def _alpha_ramp_corners(
    vertices: list[DenseVertex],
    dense_indices: Sequence[int],
    corner_alphas: Sequence[int],
    peak: int,
) -> list[int]:
    """Clone one triangle's corners onto the runtime's alpha ramp.

    The source alpha is linear across the triangle, so ``T = peak_T * a / peak``
    at the corners is linear across it too and the ramp texel under any pixel
    holds that pixel's source alpha as a fraction of the peak; the run's
    POLY_ALPHA supplies the peak. Position, colour and matrix binding are the
    source corner's own, so nothing but ST and the alpha byte moves.
    """
    clone_indices = []
    for dense_index, alpha in zip(dense_indices, corner_alphas):
        source = vertices[dense_index]
        clone_indices.append(len(vertices))
        vertices.append(
            DenseVertex(
                source.x,
                source.y,
                source.z,
                ALPHA_RAMP_S,
                (ALPHA_RAMP_T_PEAK * alpha + peak // 2) // peak,
                source.matrix_binding,
                source.cache_slot,
                (source.rgba & 0xFFFFFF00) | peak,
            )
        )
    return clone_indices


def _root_peak_source_alpha(
    resource: O2RResource, events: Sequence[CommandEvent]
) -> int:
    """Largest raw alpha byte any VTX command of one binding loads."""
    peak = 0
    for event in events:
        if event.op != OP_VTX:
            continue
        ref = resource.pointer_at(event.source_offset + 4)
        if ref is None or ref.asset_id != resource.file_id:
            raise falsify(
                f"asset {resource.file_id}: unresolved VTX at "
                f"0x{event.source_offset:x}")
        count = (event.w0 >> 12) & 0xFF
        if ref.offset + count * 16 > len(resource.payload):
            raise falsify(f"asset {resource.file_id}: VTX source truncated")
        for index in range(count):
            peak = max(peak, resource.payload[ref.offset + index * 16 + 15])
    return peak


def stage_light_angles(desc, texts, resources) -> tuple[float, float] | None:
    """MPGroundData.light_angle (x, y) from the stage's map header (mptypes.h:
    four 16-byte gr_desc, map_geometry, layer_mask, wallpaper, fog colour and
    alpha, four emblem colours, an unused word, then light_angle at +0x60).
    mpCollisionInitGroundData copies it to gMPCollisionLightAngleX/Y."""
    res = resources.get("stage_map")
    symbols = [token for token in desc.text_contract_tokens.get("reloc_symbols", ())
               if token.endswith("MapMapHeader")]
    if res is None or not symbols or "reloc_symbols" not in texts:
        return None
    match = re.search(
        r"#define " + re.escape(symbols[0]) + r" \(\(intptr_t\)(0x[0-9A-Fa-f]+)\)",
        texts["reloc_symbols"])
    if match is None:
        return None
    header = int(match.group(1), 16)
    if header + 0x6C > len(res.payload):
        raise falsify(f"{symbols[0]}: map header runs past the map payload")
    angle_x, angle_y = struct.unpack_from(">ff", res.payload, header + 0x60)
    return angle_x, angle_y


def reflect_light_direction(angle_x: float, angle_y: float) -> tuple[int, int, int]:
    """ftDisplayLightsDrawReflect (ftdisplaylights.c:10-27): light 1's
    direction as the s8 words the RSP receives."""
    import math
    dtor = math.pi / 180.0
    vy = -math.sin(-angle_y * dtor)
    vz = math.cos(-angle_y * dtor)
    vx = math.sin(angle_x * dtor) * vz
    vz *= math.cos(angle_x * dtor)
    return tuple(max(-128, min(127, int(c * 100.0))) for c in (vx, vy, vz))


def bake_source_lighting(desc, texts, resources, runs, run_lights, vertices,
                         corners, baked_world) -> None:
    """Fold the RSP's lighting into the vertex colours of the runs drawn with
    G_LIGHTING set (RUN_FLAG_SOURCE_LIT).

    Every battle's pre-render function sets G_LIGHTING and aims light 1
    (scVSBattleFuncLights, sc1PGameFuncLights, sc1PBonusStageFuncLights), and
    a map list that never clears it is lit: its colour bytes are normals. The
    native stage path has no lighting, so those normals drew as colours (the
    boards' blue/red/green blocks, owner 10-01). The light is the map's fixed
    angle and the lists' own gSPLightColor words, and a rigid binding's
    rotation is baked, so each lit vertex has one constant colour:
    ambient + diffuse * max(0, N.L), L in the object's frame (the battle
    camera's view rides the projection, so the modelview is the model).
    """
    import math
    lit = [i for i, run in enumerate(runs) if run.flags & RUN_FLAG_SOURCE_LIT]
    angles = stage_light_angles(desc, texts, resources) if lit else None
    if angles is None:
        # No lit run, or a stage whose descriptor carries no map header
        # (Sector Z: its one lit list is the wing-platform collision proxy,
        # hidden by the native stage owner).
        _strip_generator_run_flags(runs)
        return
    light = reflect_light_direction(*angles)
    norm = math.sqrt(sum(c * c for c in light)) or 1.0
    world_light = tuple(c / norm for c in light)
    baked: dict[int, int] = {}
    for run_index in lit:
        run = runs[run_index]
        colours = run_lights[run_index] if run_index < len(run_lights) else None
        if colours is None or colours[0] is None or colours[1] is None:
            raise falsify(f"run {run_index}: lit before both light colours were set")
        diffuse, ambient = colours
        object_light = world_light
        if run.binding_index < len(baked_world) and baked_world[run.binding_index]:
            m = baked_world[run.binding_index]
            rows = (m[0:3], m[4:7], m[8:11])
            projected = []
            for row in rows:
                length = math.sqrt(sum(float(c) * float(c) for c in row)) or 1.0
                projected.append(
                    sum(float(row[k]) * world_light[k] for k in range(3)) / length)
            plen = math.sqrt(sum(c * c for c in projected)) or 1.0
            object_light = tuple(c / plen for c in projected)
        for corner in corners[run.first_corner:run.first_corner + run.triangle_count * 3]:
            vertex = vertices[corner]
            normal = []
            for shift in (24, 16, 8):
                byte = (vertex.rgba >> shift) & 0xFF
                normal.append((byte - 256 if byte > 127 else byte) / 128.0)
            intensity = max(0.0, sum(normal[k] * object_light[k] for k in range(3)))
            rgb = 0
            for shift in (16, 8, 0):
                channel = (((ambient >> shift) & 0xFF)
                           + intensity * ((diffuse >> shift) & 0xFF))
                rgb = (rgb << 8) | min(255, int(channel))
            rgba = (rgb << 8) | (vertex.rgba & 0xFF)
            previous = baked.get(corner)
            if previous is not None and previous != rgba:
                raise falsify(f"dense vertex {corner} lit two ways")
            baked[corner] = rgba
    for run_index, run in enumerate(runs):
        if run.flags & RUN_FLAG_SOURCE_LIT:
            continue
        for corner in corners[run.first_corner:run.first_corner + run.triangle_count * 3]:
            if corner in baked:
                raise falsify(f"dense vertex {corner} shared by a lit and an unlit run")
    for dense, rgba in baked.items():
        vertices[dense] = replace(vertices[dense], rgba=rgba)
    _strip_generator_run_flags(runs)


def _strip_generator_run_flags(runs) -> None:
    """RUN_FLAG_SOURCE_LIT is spent here and flat shading is not drawn yet:
    neither reaches the packet, so no runtime run table moves for them."""
    for index, run in enumerate(runs):
        if run.flags & (RUN_FLAG_SOURCE_LIT | RUN_FLAG_FLAT_SHADE):
            runs[index] = replace(
                run, flags=run.flags & ~(RUN_FLAG_SOURCE_LIT | RUN_FLAG_FLAT_SHADE))


def generate(repo_root: Path, stage: str | object = "dreamland") -> Packet:
    desc = _resolve_stage(stage)
    owners = _owner_specs_from_descriptor(desc)
    o2r_specs = _o2r_inputs_from_descriptor(desc)
    repo_root = repo_root.resolve()
    texts = load_and_validate_text(repo_root, desc)
    validate_callback_contract(texts, desc)
    resources = {
        name: load_o2r(repo_root, spec) for name, spec in o2r_specs.items()
    }
    resource_by_id = {resource.file_id: resource for resource in resources.values()}
    if len(resource_by_id) != len(resources):
        raise falsify("duplicate O2R file IDs")

    assets = tuple(
        StageAsset(
            resources[name].file_id,
            len(resources[name].payload),
            fnv1a_bytes(resources[name].payload),
            flags,
        )
        for name, flags in desc.asset_order
    )
    asset_index = {asset.asset_id: index for index, asset in enumerate(assets)}

    owner_roots: dict[int, list[int]] = {}
    owner_source_roots: dict[int, list[SourceBindingRoot]] = {}
    binding_dobjs: list[int] = []
    binding_heads: list[int] = []
    dobj_first = 0
    dl_link_owner_mask = sum(1 << owner.owner for owner in owners if owner.dl_links)
    binding_order: list[tuple[OwnerSpec, O2RResource, int]] = []
    for owner in owners:
        resource = resources[owner.resource_name]
        source_roots = source_binding_roots(resource, owner)
        roots = [root.offset for root in source_roots]
        owner_source_roots[owner.owner] = source_roots
        owner_roots[owner.owner] = roots
        binding_order.extend((owner, resource, root) for root in roots)
        binding_dobjs.extend(dobj_first + root.dobj_index for root in source_roots)
        binding_heads.extend(root.head for root in source_roots)
        dobj_first += _owner_live_dobj_count(owner)
    if len(binding_order) != int(desc.expected_counts["bindings"]):
        raise falsify(
            f"selected bindings {len(binding_order)} != "
            f"{desc.expected_counts['bindings']}"
        )
    if len({
        _binding_lookup_key(owner, resource, root)
        for owner, resource, root in binding_order
    }) != len(binding_order):
        raise falsify("selected display-list identities are not unique")
    binding_lookup = {
        _binding_lookup_key(owner, resource, root): index
        for index, (owner, resource, root) in enumerate(binding_order)
    }
    materials = build_material_events(resources, binding_lookup, asset_index, desc)
    materials_by_binding: dict[int, dict[int, int]] = {}
    for index, event in enumerate(materials):
        by_segment = materials_by_binding.setdefault(event.binding_index, {})
        if event.segment_index in by_segment:
            raise falsify(
                f"binding {event.binding_index}: materials "
                f"{by_segment[event.segment_index]} and {index} share segment "
                f"index 0x{event.segment_index:x}"
            )
        by_segment[event.segment_index] = index

    dobjs: list[StageDObj] = []
    segment_dobj_spans: dict[int, tuple[int, int]] = {}
    for owner in owners:
        resource = resources[owner.resource_name]
        first = len(dobjs)
        rows, display_offsets = descriptor_rows(
            resource, owner, first, binding_lookup
        )
        if display_offsets != owner_roots[owner.owner]:
            raise falsify(f"{owner.name}: DObj/list preorder changed")
        dobjs.extend(rows)
        segment_dobj_spans[owner.owner] = (first, len(rows))
    if len(dobjs) != int(desc.expected_counts["dobjs"]):
        raise falsify(f"live DObjs {len(dobjs)} != {desc.expected_counts['dobjs']}")

    bindings: list[StageBinding] = []
    runs: list[StageRun] = []
    # Per run: the (diffuse, ambient) colours a lit run was drawn under.
    run_lights: list[tuple[int | None, int | None] | None] = []
    vertices: list[DenseVertex] = []
    # Unpromoted source alpha per dense vertex: decode_vertex promotes zero to
    # 0xFF for every caller, and the per-triangle rule below needs the raw byte.
    source_alpha: dict[int, int] = {}
    corners: list[int] = []
    epochs: list[TextureEpoch] = []
    policies: list[StatePolicy] = []
    policy_lookup: dict[StatePolicy, int] = {}
    state_deltas: list[StateDelta] = []
    state_delta_lookup: dict[StateDelta, int] = {}
    state_sequence: list[int] = []
    run_state_spans: list[StateSpan] = []
    tail_state_spans: list[StateSpan] = []
    source_command_total = 0
    vertex_command_total = 0
    triangle_command_total = 0
    modify_vertex_total = 0
    segments: list[StageSegment] = []

    binding_cursor = 0
    omitted_draws = set(desc.omitted_draw_roots)
    cull_back_draws = set(desc.cull_back_roots)
    matched_cull_backs = set()
    # (file_id, root) keeps one level, the shape every existing row used;
    # (file_id, root, levels) asks for more. Level N splits each triangle of
    # level N-1 at ITS edge midpoints, so the facet count is 4**N and the alpha
    # quantization gets that many smaller facets to spread over.
    alpha_subdivide_roots = {}
    for row in desc.alpha_subdivide_roots:
        if len(row) == 2:
            alpha_subdivide_roots[(row[0], row[1])] = 1
        elif len(row) == 3:
            if row[2] < 1:
                raise falsify(
                    "alpha_subdivide_roots level must be at least 1")
            alpha_subdivide_roots[(row[0], row[1])] = row[2]
        else:
            raise falsify(
                "alpha_subdivide_roots row must be (file_id, root) or "
                "(file_id, root, levels)")
    # (file_id, root) rows. A ramp root carries each graded triangle's source
    # alpha as texel alpha (RUN_FLAG_VERTEX_ALPHA_RAMP); a uniform root submits
    # every triangle at the peak alpha its source vertices carry, one polygon
    # alpha for the whole surface, so no facet edge can show. Both replace the
    # per-triangle average, so neither may share a root with a subdivision.
    alpha_ramp_roots = {tuple(row) for row in desc.alpha_ramp_roots}
    alpha_uniform_roots = {tuple(row) for row in desc.alpha_uniform_roots}
    for name, rows in (("alpha_ramp_roots", alpha_ramp_roots),
                       ("alpha_uniform_roots", alpha_uniform_roots)):
        if any(len(row) != 2 for row in rows):
            raise falsify(f"{name} row must be (file_id, root)")
    if (alpha_ramp_roots & alpha_uniform_roots
            or (alpha_ramp_roots | alpha_uniform_roots)
            & set(alpha_subdivide_roots)):
        raise falsify("an alpha root is listed under two alpha treatments")
    alpha_ramp_triangles = 0
    alpha_uniform_triangles = 0
    matched_omissions = set()
    for owner in owners:
        resource = resources[owner.resource_name]
        roots = owner_roots[owner.owner]
        first_binding = binding_cursor
        first_run = len(runs)
        state = SourceState(
            desc.layer_entry_geometry | (GEOMETRY_ZBUFFER if owner.link == 6 else 0),
            state_hash=fnv1a_u32((0x53454733, owner.owner, owner.link)),
            texture_hash=fnv1a_u32((0x54455833, owner.owner, owner.link)),
        )
        # F3DEX2's vertex cache persists across display lists in one callback.
        # Dream Land uses that contract in five adjacent map-list pairs: the
        # second list modifies ST on slots 0/1 loaded by the first list, then
        # loads slots 2/3 and submits the stitched quad.
        slots: dict[int, int] = {}
        states_by_head = {0: state}
        slots_by_head = {0: slots}
        for source_root in owner_source_roots[owner.owner]:
            root = source_root.offset
            head = source_root.head
            if head not in states_by_head:
                states_by_head[head] = SourceState(
                    desc.layer_entry_geometry | (GEOMETRY_ZBUFFER if owner.link == 6 else 0),
                    othermode_l=head_entry_othermode_l(owner.link, head),
                    state_hash=fnv1a_u32((0x53454733, owner.owner, owner.link)),
                    texture_hash=fnv1a_u32((0x54455833, owner.owner, owner.link)))
                slots_by_head[head] = {}
            state = states_by_head[head]
            slots = slots_by_head[head]
            binding_index = binding_cursor
            binding_cursor += 1
            binding_materials = materials_by_binding.get(binding_index, {})
            draw_identity = (resource.file_id, owner.name,
                             source_root.dobj_index, head, root)
            if draw_identity in omitted_draws:
                if binding_materials:
                    raise falsify(
                        f"binding {binding_index}: omitted drawable carries "
                        f"material events"
                    )
                events = []
                matched_omissions.add(draw_identity)
            else:
                events = walk_display_list(
                    resource, root, binding_materials, materials
                )
            # Every material of this binding must be entered at least once:
            # gcDrawMObjForDObj emits one branch slot per MObj and the source
            # DL selects slots by branching to segment 0xE + 8*i. Dream Land
            # re-enters one material from several sub-lists; Zebes enters each
            # of a DObj's several materials exactly once.
            expansion_counts: dict[int, int] = {}
            for walked_event in events:
                if walked_event.material_event != INVALID_U8:
                    expansion_counts[walked_event.material_event] = (
                        expansion_counts.get(walked_event.material_event, 0) + 1
                    )
            for segment_index in sorted(binding_materials):
                walked_material = binding_materials[segment_index]
                if expansion_counts.get(walked_material, 0) < 1:
                    raise falsify(
                        f"binding {binding_index}: material {walked_material} "
                        f"(segment 0x{segment_index:x}) is never entered"
                    )
            material_index = (
                binding_materials[min(binding_materials)]
                if binding_materials
                else INVALID_U8
            )
            uniform_alpha = None
            if (resource.file_id, root) in alpha_uniform_roots:
                uniform_alpha = _root_peak_source_alpha(resource, events)
                if uniform_alpha < 8:
                    raise falsify(
                        f"binding {binding_index}: uniform alpha "
                        f"{uniform_alpha} submits POLY_ALPHA 0 (wireframe)"
                    )
            ramp_root = (resource.file_id, root) in alpha_ramp_roots
            first_vertex = len(vertices)
            binding_first_run = len(runs)
            first_epoch = len(epochs)
            texture_prepare_valid = False
            current_epoch = INVALID_U8
            current_run: dict[str, object] | None = None
            vertex_commands = 0
            source_vertices = 0
            triangle_commands = 0
            triangle_count = 0
            modify_vertex_commands = 0
            material_seen = INVALID_U8
            pending_state_first = len(state_sequence)
            pending_sync_count = 0

            def finish_run() -> None:
                nonlocal current_run, current_epoch
                if current_run is None:
                    return
                classes = current_run["classes"]
                assert isinstance(classes, set)
                if len(classes) != 1:
                    raise falsify(
                        f"binding {binding_index}: mixed submit classes in one run"
                    )
                run_class = next(iter(classes))
                policy = state.policy()
                policy_index = policy_lookup.get(policy)
                if policy_index is None:
                    policy_index = len(policies)
                    if policy_index > 0xFF:
                        raise falsify("state-policy table exceeds u8 index")
                    policy_lookup[policy] = policy_index
                    policies.append(policy)
                run_epoch = int(current_run["epoch"])
                if epochs[run_epoch].policy_index == INVALID_U8:
                    epoch = epochs[run_epoch]
                    epochs[run_epoch] = TextureEpoch(
                        epoch.source_command_offset,
                        epoch.asset_index,
                        policy_index,
                        epoch.material_event,
                        epoch.flags,
                    )
                elif epochs[run_epoch].policy_index != policy_index:
                    # The texture prepare is still valid but a state op
                    # between two runs changed the policy; the runtime
                    # holds one policy per epoch (native_owners.c:640),
                    # so give this run a clone of the epoch carrying the
                    # new policy. Bonus1 Pikachu binding 5 needed it.
                    epoch = epochs[run_epoch]
                    if len(epochs) >= INVALID_U8:
                        raise falsify("texture-epoch table exceeds u8 index")
                    run_epoch = len(epochs)
                    epochs.append(
                        TextureEpoch(
                            epoch.source_command_offset,
                            epoch.asset_index,
                            policy_index,
                            epoch.material_event,
                            epoch.flags,
                        )
                    )
                    current_epoch = run_epoch
                runs.append(
                    StageRun(
                        int(current_run["first_corner"]),
                        int(current_run["triangles"]),
                        binding_index,
                        run_epoch,
                        run_class,
                        policy_index,
                        int(current_run["flags"]),
                    )
                )
                span = current_run["state_span"]
                assert isinstance(span, StateSpan)
                run_state_spans.append(span)
                run_lights.append(current_run.get("light"))
                current_run = None

            for event in events:
                op = event.op
                if op not in (OP_TRI1, OP_TRI2):
                    finish_run()
                if event.material_event != INVALID_U8:
                    material_seen = event.material_event
                if op in STATE_OPS or event.material_event != INVALID_U8:
                    delta = compile_state_delta(resource, event, asset_index)
                    delta_index = state_delta_lookup.get(delta)
                    if delta_index is None:
                        delta_index = len(state_deltas)
                        if delta_index > 0xFF:
                            raise falsify("state-delta table exceeds u8 index")
                        state_delta_lookup[delta] = delta_index
                        state_deltas.append(delta)
                    state_sequence.append(delta_index)
                elif op in SYNC_OPS:
                    pending_sync_count += 1
                apply_source_state(resource, state, event)
                if op in TEXTURE_INVALIDATING_OPS:
                    texture_prepare_valid = False
                if op == OP_MODIFYVTX:
                    modify_vertex_commands += 1
                    where = (event.w0 >> 16) & 0xFF
                    encoded_slot = event.w0 & 0xFFFF
                    if where != 0x14 or (encoded_slot & 1) != 0:
                        raise falsify(
                            f"binding {binding_index}: unsupported MODIFYVTX "
                            f"where=0x{where:02x} slot=0x{encoded_slot:04x}"
                        )
                    cache_slot = encoded_slot >> 1
                    dense_index = slots.get(cache_slot)
                    if dense_index is None:
                        raise falsify(
                            f"binding {binding_index}: MODIFYVTX uses unloaded "
                            f"cache slot {cache_slot}"
                        )
                    source = vertices[dense_index]
                    s = (event.w1 >> 16) & 0xFFFF
                    t = event.w1 & 0xFFFF
                    if s & 0x8000:
                        s -= 0x10000
                    if t & 0x8000:
                        t -= 0x10000
                    # Packet vertices are immutable.  Clone the cached vertex
                    # so triangles already emitted by the preceding binding
                    # retain their original ST while later triangles see the
                    # exact gSPModifyVertex result.
                    slots[cache_slot] = len(vertices)
                    source_alpha[slots[cache_slot]] = source_alpha.get(
                        dense_index, source.rgba & 0xFF
                    )
                    vertices.append(
                        DenseVertex(
                            source.x,
                            source.y,
                            source.z,
                            s,
                            t,
                            source.matrix_binding,
                            source.cache_slot,
                            source.rgba,
                        )
                    )
                if op == OP_VTX:
                    vertex_commands += 1
                    count = (event.w0 >> 12) & 0xFF
                    end = (event.w0 >> 1) & 0x7F
                    if count == 0 or count > 32 or end < count or end > 32:
                        raise falsify(
                            f"binding {binding_index}: invalid F3DEX2 VTX command"
                        )
                    v0 = end - count
                    ref = resource.pointer_at(event.source_offset + 4)
                    if ref is None or ref.asset_id != resource.file_id:
                        raise falsify(
                            f"binding {binding_index}: unresolved/external VTX source"
                        )
                    if ref.offset + count * 16 > len(resource.payload):
                        raise falsify(f"binding {binding_index}: VTX source truncated")
                    for index in range(count):
                        x, y, z, s, t, rgba = decode_vertex(
                            resource, ref.offset + index * 16
                        )
                        dense_index = len(vertices)
                        source_alpha[dense_index] = resource.payload[
                            ref.offset + index * 16 + 15
                        ]
                        vertices.append(
                            DenseVertex(
                                x, y, z, s, t, binding_index, v0 + index, rgba
                            )
                        )
                        slots[v0 + index] = dense_index
                    source_vertices += count
                elif op in (OP_TRI1, OP_TRI2):
                    if current_run is None:
                        if not texture_prepare_valid:
                            current_epoch = len(epochs)
                            epochs.append(
                                TextureEpoch(
                                    event.source_offset,
                                    asset_index[resource.file_id],
                                    INVALID_U8,
                                    material_seen,
                                    0,
                                )
                            )
                            texture_prepare_valid = True
                        if current_epoch == INVALID_U8:
                            raise falsify(f"binding {binding_index}: run has no epoch")
                        current_run = {
                            "first_corner": len(corners),
                            "triangles": 0,
                            "epoch": current_epoch,
                            "classes": set(),
                            "flags": 0,
                            "alpha": None,
                            "ramp": None,
                            "state_span": StateSpan(
                                pending_state_first,
                                len(state_sequence) - pending_state_first,
                                pending_sync_count,
                            ),
                        }
                        pending_state_first = len(state_sequence)
                        pending_sync_count = 0
                    triangle_commands += 1
                    for indices in decode_triangles(op, event.w0, event.w1):
                        dense_indices = []
                        for cache_slot in indices:
                            if cache_slot not in slots:
                                raise falsify(
                                    f"binding {binding_index}: triangle uses unloaded "
                                    f"cache slot {cache_slot}"
                                )
                            dense_indices.append(slots[cache_slot])
                        # DS alpha is per POLYGON; the N64 interpolated it
                        # per vertex.  A source triangle spanning alpha 0 to
                        # 220 therefore collapses to one flat facet, and on
                        # Zebes those seven radial facets are what reads as a
                        # "low-poly dome" over geometry that is measurably
                        # planar (every acid vertex is Y=0 exactly, and all
                        # seven source triangles are emitted).  Subdividing
                        # once at edge midpoints keeps every vertex on the
                        # source surface and gives the collapse four smaller
                        # facets to quantize.  Opt-in per root, so every
                        # other packet stays byte-identical.
                        dense_triangles = [tuple(dense_indices)]
                        subdivide_levels = alpha_subdivide_roots.get(
                            (resource.file_id, root), 0
                        )
                        for _level in range(subdivide_levels):
                            split = []
                            for a_i, b_i, c_i in dense_triangles:
                                ab = _append_alpha_midpoint(
                                    vertices, source_alpha, a_i, b_i
                                )
                                bc = _append_alpha_midpoint(
                                    vertices, source_alpha, b_i, c_i
                                )
                                ca = _append_alpha_midpoint(
                                    vertices, source_alpha, c_i, a_i
                                )
                                split.extend((
                                    (a_i, ab, ca),
                                    (ab, b_i, bc),
                                    (ca, bc, c_i),
                                    (ab, bc, ca),
                                ))
                            dense_triangles = split
                        for dense_triangle in dense_triangles:
                            dense_indices = list(dense_triangle)
                            tri_alphas = [
                                source_alpha.get(
                                    dense_index,
                                    vertices[dense_index].rgba & 0xFF,
                                )
                                for dense_index in dense_indices
                            ]
                            if tri_alphas == [0, 0, 0]:
                                # A WHOLLY ZERO TRIANGLE IS UNUSED PADDING; A ZERO
                                # CORNER BESIDE NON-ZERO SIBLINGS IS A GRADIENT.
                                # Measured over 39 descriptors / 1,945 runs: every
                                # all-zero triangle is on `alpha = TEXEL0` or on a
                                # material the runtime ignores vertex alpha for, so
                                # decode_vertex's 0xFF is the N64 answer. Averaging
                                # a promoted zero instead flattened 15 graded runs
                                # on Saffron City and Zebes toward opaque.
                                if combine_alpha_reads_shade(state):
                                    raise falsify(
                                        f"binding {binding_index}: fully "
                                        f"transparent triangle on a shade-alpha "
                                        f"material; POLY_ALPHA 0 is wireframe"
                                    )
                                tri_alphas = [0xFF, 0xFF, 0xFF]
                            ramp = False
                            if uniform_alpha is not None:
                                # One polygon alpha for the whole surface: the
                                # facets cannot disagree, so no edge between
                                # them can show (Zebes' acid, owner 2026-09-22).
                                tri_alpha = uniform_alpha
                                alpha_uniform_triangles += 1
                            elif ramp_root and len(set(tri_alphas)) > 1:
                                if (not combine_alpha_reads_shade(state)
                                        or combine_reads_texel(state)):
                                    raise falsify(
                                        f"binding {binding_index}: an alpha ramp "
                                        f"needs an untextured shade-alpha material"
                                    )
                                tri_alpha = max(tri_alphas)
                                ramp = True
                                alpha_ramp_triangles += 1
                            else:
                                tri_alpha = (
                                    tri_alphas[0] + tri_alphas[1]
                                    + tri_alphas[2] + 1
                                ) // 3
                            if 0 < tri_alpha < 8:
                                raise falsify(
                                    f"binding {binding_index}: triangle alpha "
                                    f"{tri_alpha} submits POLY_ALPHA 0 (wireframe)"
                                )
                            if ramp:
                                # Always cloned: the ramp ST belongs to this run
                                # alone, and a dense vertex is prepared once.
                                dense_indices = _alpha_ramp_corners(
                                    vertices, dense_indices, tri_alphas,
                                    tri_alpha)
                            elif (
                                tri_alphas[0] != tri_alpha
                                or tri_alphas[1] != tri_alpha
                                or tri_alphas[2] != tri_alpha
                            ):
                                clone_indices = []
                                for dense_index in dense_indices:
                                    source = vertices[dense_index]
                                    clone_indices.append(len(vertices))
                                    vertices.append(
                                        DenseVertex(
                                            source.x,
                                            source.y,
                                            source.z,
                                            source.s,
                                            source.t,
                                            source.matrix_binding,
                                            source.cache_slot,
                                            (source.rgba & 0xFFFFFF00) | tri_alpha,
                                        )
                                    )
                                dense_indices = clone_indices
                            cross_matrix = any(
                                vertices[dense_index].matrix_binding != binding_index
                                for dense_index in dense_indices
                            )
                            if ramp and cross_matrix:
                                raise falsify(
                                    f"binding {binding_index}: an alpha ramp run "
                                    f"cannot also be cross-matrix"
                                )
                            source_z = (
                                (state.geometry_mode & GEOMETRY_ZBUFFER) != 0
                                or (state.othermode_l & OTHERMODE_Z_CMP) != 0
                            )
                            if not source_z:
                                submit_class = SUBMIT_PROJECTED_NO_Z
                            else:
                                raw_fit = all(
                                    -2048 <= coordinate <= 2047
                                    for dense_index in dense_indices
                                    for coordinate in (
                                        vertices[dense_index].x,
                                        vertices[dense_index].y,
                                        vertices[dense_index].z,
                                    )
                                )
                                submit_class = (
                                    SUBMIT_RAW_CURRENT
                                    if raw_fit
                                    else SUBMIT_PROJECTED_RANGE_OR_MATRIX
                                )
                                # A Z-buffered triangle with source vertices from
                                # different live matrices needs the native
                                # projected-range path; raw GX cannot apply one
                                # matrix to those mixed corners.
                                if cross_matrix:
                                    submit_class = SUBMIT_PROJECTED_RANGE_OR_MATRIX
                            classes = current_run["classes"]
                            assert isinstance(classes, set)
                            if (
                                int(current_run["triangles"]) > 0
                                and (
                                    submit_class not in classes
                                    or current_run["alpha"] != tri_alpha
                                    or current_run["ramp"] != ramp
                                )
                            ):
                                # P2-4n1 step 4: Yoster's layer-1 list interleaves
                                # in-range and out-of-range triangles inside one
                                # texture epoch. A run submits under a single
                                # class, so the epoch's run splits at the class
                                # change; the continuation carries an empty state
                                # span (only TRI ops intervene, and any other op
                                # already closed the run above). Dream Land epochs
                                # are class-uniform, so this never triggers there.
                                # Alpha split: the runtime submits one polygon
                                # alpha per run (native_owners.c run_alpha), so a
                                # run also splits when this triangle's
                                # representative alpha differs from the run's,
                                # and when it enters or leaves the alpha ramp.
                                finish_run()
                                current_run = {
                                    "first_corner": len(corners),
                                    "triangles": 0,
                                    "epoch": current_epoch,
                                    "classes": set(),
                                    "flags": 0,
                                    "alpha": None,
                                    "ramp": None,
                                    "state_span": StateSpan(
                                        pending_state_first,
                                        len(state_sequence) - pending_state_first,
                                        pending_sync_count,
                                    ),
                                }
                                pending_state_first = len(state_sequence)
                                pending_sync_count = 0
                                classes = current_run["classes"]
                            classes.add(submit_class)
                            current_run["alpha"] = tri_alpha
                            current_run["ramp"] = ramp
                            if ramp:
                                current_run["flags"] = (
                                    int(current_run["flags"])
                                    | RUN_FLAG_VERTEX_ALPHA_RAMP
                                )
                            if cross_matrix:
                                current_run["flags"] = (
                                    int(current_run["flags"])
                                    | RUN_FLAG_PROJECTED_CROSS_MATRIX
                                )
                            head_entry = head_entry_othermode_l(owner.link, head)
                            if head == 1 and (state.othermode_l == head_entry or (
                                    state.othermode_l & ~G_AC_MASK == head_entry
                                    and draws_a_light(state))):
                                current_run["flags"] = (
                                    int(current_run["flags"])
                                    | RUN_FLAG_HEAD_XLU
                                )
                            if draw_identity in cull_back_draws:
                                current_run["flags"] = (
                                    int(current_run["flags"])
                                    | RUN_FLAG_CULL_BACK
                                )
                                matched_cull_backs.add(draw_identity)
                            if not state.shading_smooth:
                                current_run["flags"] = (
                                    int(current_run["flags"])
                                    | RUN_FLAG_FLAT_SHADE
                                )
                            if state.lighting:
                                current_run["flags"] = (
                                    int(current_run["flags"])
                                    | RUN_FLAG_SOURCE_LIT
                                )
                                current_run["light"] = (
                                    state.light_diffuse, state.light_ambient)
                            corners.extend(dense_indices)
                            current_run["triangles"] = int(current_run["triangles"]) + 1
                            triangle_count += 1
            finish_run()
            tail_state_spans.append(
                StateSpan(
                    pending_state_first,
                    len(state_sequence) - pending_state_first,
                    pending_sync_count,
                )
            )

            binding_run_count = len(runs) - binding_first_run
            binding_epoch_count = len(epochs) - first_epoch
            source_commands = len(events)
            bindings.append(
                StageBinding(
                    root,
                    event_checksum(resource, events),
                    first_vertex,
                    binding_first_run,
                    first_epoch,
                    source_commands,
                    vertex_commands,
                    source_vertices,
                    triangle_commands,
                    triangle_count,
                    binding_run_count,
                    binding_epoch_count,
                    asset_index[resource.file_id],
                    material_index,
                )
            )
            source_command_total += source_commands
            vertex_command_total += vertex_commands
            triangle_command_total += triangle_commands
            modify_vertex_total += modify_vertex_commands

        dobj_first, dobj_count = segment_dobj_spans[owner.owner]
        segments.append(
            StageSegment(
                dobj_first,
                dobj_count,
                owner.owner,
                owner.link,
                first_binding,
                len(roots),
                (1 if owner.link == 6 else 0)
                | (2 if (desc.layer_entry_geometry & GEOMETRY_CULL_BACK) else 0),
                first_run,
                len(runs) - first_run,
            )
        )

    baked_world = baked_stage_world_matrices(
        resources, dobjs, repo_root, desc,
        binding_dobjs if dl_link_owner_mask else ())
    bake_source_lighting(desc, texts, resources, runs, run_lights, vertices,
                         corners, baked_world)

    if matched_omissions != omitted_draws:
        raise falsify(f"unmatched drawable omissions: {omitted_draws - matched_omissions}")
    if matched_cull_backs != cull_back_draws:
        raise falsify(f"cull_back_roots that draw nothing: {cull_back_draws - matched_cull_backs}")
    packet = Packet(
        assets,
        tuple(segments),
        tuple(dobjs),
        tuple(bindings),
        tuple(runs),
        tuple(vertices),
        tuple(corners),
        tuple(epochs),
        materials,
        tuple(policies),
        tuple(state_deltas),
        tuple(state_sequence),
        tuple(run_state_spans + tail_state_spans),
        source_command_total,
        vertex_command_total,
        triangle_command_total,
        baked_world,
        tuple(binding_dobjs) if dl_link_owner_mask else (),
        tuple(binding_heads) if dl_link_owner_mask else (),
        dl_link_owner_mask,
    )
    if modify_vertex_total != int(desc.expected_counts["modify_vertex_commands"]):
        raise falsify(
            f"MODIFYVTX commands {modify_vertex_total} != "
            f"{desc.expected_counts['modify_vertex_commands']}"
        )
    # Engagement, both treatments: a listed root that stops matching (or a
    # triangle that stops being graded) must fail here, not ship flat.
    alpha_treatments = (alpha_ramp_triangles, alpha_uniform_triangles)
    expected_alpha_treatments = (
        int(desc.expected_counts.get("alpha_ramp_triangles", 0)),
        int(desc.expected_counts.get("alpha_uniform_triangles", 0)),
    )
    if alpha_treatments != expected_alpha_treatments:
        raise falsify(
            f"alpha ramp/uniform triangles {alpha_treatments} != "
            f"{expected_alpha_treatments}"
        )
    validate_packet(packet, desc)
    return packet


def validate_packet(packet: Packet, stage: str | object = "dreamland") -> None:
    desc = _resolve_stage(stage)
    ec = desc.expected_counts
    expected_link_mask = sum(1 << owner.owner for owner in _owner_specs_from_descriptor(desc)
                             if owner.dl_links)
    if packet.dl_link_owner_mask != expected_link_mask:
        raise falsify("DLLink owner mask disagrees with the source descriptor")
    if expected_link_mask:
        if (len(packet.binding_dobjs) != len(packet.bindings) or
                len(packet.binding_heads) != len(packet.bindings)):
            raise falsify("DLLink binding metadata is incomplete")
        first_bindings = {}
        for binding, (dobj_index, head) in enumerate(zip(packet.binding_dobjs, packet.binding_heads)):
            if dobj_index >= len(packet.dobjs) or head not in (0, 1, 2, 3):
                raise falsify("DLLink DObj/head metadata is out of range")
            dobj = packet.dobjs[dobj_index]
            if head and not (expected_link_mask & (1 << dobj.owner)):
                raise falsify("direct-DL owner acquired a secondary display head")
            first_bindings.setdefault(dobj_index, binding)
        for index, dobj in enumerate(packet.dobjs):
            if dobj.binding_index != first_bindings.get(index, INVALID_U16):
                raise falsify("DObj primary binding differs from its DLLink mapping")
    elif packet.binding_dobjs or packet.binding_heads:
        raise falsify("direct-DL packet has unexpected linkage metadata")
    counts = (
        len(packet.segments),
        len(packet.dobjs),
        len(packet.bindings),
        packet.source_command_count,
        packet.vertex_command_count,
        sum(binding.source_vertex_count for binding in packet.bindings),
        packet.triangle_command_count,
        len(packet.corners) // 3,
        len(packet.runs),
        len(packet.epochs),
        len(packet.materials),
    )
    expected = (
        int(ec["callbacks"]),
        int(ec["dobjs"]),
        int(ec["bindings"]),
        int(ec["commands"]),
        int(ec["vertex_commands"]),
        int(ec["source_vertices"]),
        int(ec["triangle_commands"]),
        int(ec["triangles"]),
        int(ec["runs"]),
        int(ec["texture_epochs"]),
        int(ec["material_events"]),
    )
    if counts != expected:
        raise falsify(f"packet counts {counts} != {expected}")
    dense_vertices = (
        int(ec["source_vertices"])
        + int(ec["modify_vertex_commands"])
        + int(ec.get("alpha_clone_vertices", 0))
    )
    if len(packet.vertices) != dense_vertices:
        raise falsify(
            f"dense vertices {len(packet.vertices)} != {dense_vertices}"
        )
    if len(packet.corners) != int(ec["triangles"]) * 3:
        raise falsify("corner count is not three per triangle")
    class_counts = (
        sum(run.triangle_count for run in packet.runs if run.submit_class == 0),
        sum(run.triangle_count for run in packet.runs if run.submit_class == 3),
        sum(run.triangle_count for run in packet.runs if run.submit_class == 6),
    )
    if class_counts != tuple(ec["submit_classes"]):
        raise falsify(
            f"submit classes {class_counts} != {tuple(ec['submit_classes'])}"
        )
    expected_segments = tuple(tuple(row) for row in desc.segment_partition)
    actual_segments = tuple(
        (
            segment.owner,
            segment.link,
            segment.first_binding,
            segment.binding_count,
            segment.first_run,
            segment.run_count,
        )
        for segment in packet.segments
    )
    if actual_segments != expected_segments:
        raise falsify(f"segment partition {actual_segments} != {expected_segments}")
    if tuple(event.source_command_count for event in packet.materials) != tuple(
        desc.material_command_partition
    ):
        raise falsify("material event command partition changed")
    state_counts = (
        len(packet.state_deltas),
        len(packet.state_sequence),
        len(packet.state_spans),
        sum(span.sync_count for span in packet.state_spans),
    )
    expected_state_counts = (
        int(ec["state_deltas"]),
        int(ec["state_events"]),
        int(ec["runs"]) + int(ec["bindings"]),
        int(ec["sync_events"]),
    )
    if state_counts != expected_state_counts:
        raise falsify(
            f"state packet counts {state_counts} != {expected_state_counts}"
        )
    if packet.slab_bytes() > MAX_SLAB_BYTES:
        raise falsify(
            f"const slab {packet.slab_bytes()} exceeds {MAX_SLAB_BYTES} bytes"
        )
    cross_matrix_runs = 0
    cross_matrix_triangles = 0
    cross_matrix_foreign_corners = 0
    raw_cross_matrix_triangles = 0
    alpha_ramp_triangles = 0
    for binding_index, binding in enumerate(packet.bindings):
        if binding.first_run + binding.run_count > len(packet.runs):
            raise falsify(f"binding {binding_index}: run span is out of range")
        if binding.first_epoch + binding.texture_epoch_count > len(packet.epochs):
            raise falsify(f"binding {binding_index}: epoch span is out of range")
        for run in packet.runs[
            binding.first_run : binding.first_run + binding.run_count
        ]:
            if run.binding_index != binding_index:
                raise falsify(f"binding {binding_index}: noncontiguous run ownership")
            if run.first_corner + run.triangle_count * 3 > len(packet.corners):
                raise falsify(f"binding {binding_index}: run corner span is invalid")
            run_corners = packet.corners[
                run.first_corner : run.first_corner + run.triangle_count * 3
            ]
            run_cross_matrix_triangles = 0
            run_foreign_corners = 0
            for first_corner in range(0, len(run_corners), 3):
                triangle_crosses_matrix = False
                for dense_index in run_corners[first_corner : first_corner + 3]:
                    if dense_index >= len(packet.vertices):
                        raise falsify(
                            f"binding {binding_index}: corner is out of range"
                        )
                    matrix_binding = packet.vertices[dense_index].matrix_binding
                    if matrix_binding > binding_index:
                        raise falsify(
                            f"binding {binding_index}: vertex depends on future matrix "
                            f"binding {matrix_binding}"
                        )
                    if matrix_binding != binding_index:
                        triangle_crosses_matrix = True
                        run_foreign_corners += 1
                if triangle_crosses_matrix:
                    run_cross_matrix_triangles += 1
                    if run.submit_class == SUBMIT_RAW_CURRENT:
                        raw_cross_matrix_triangles += 1

            unknown_flags = run.flags & ~(
                RUN_FLAG_PROJECTED_CROSS_MATRIX | RUN_FLAG_VERTEX_ALPHA_RAMP
                | RUN_FLAG_HEAD_XLU | RUN_FLAG_FLAT_SHADE | RUN_FLAG_SOURCE_LIT
                | RUN_FLAG_CULL_BACK
            )
            if unknown_flags:
                raise falsify(
                    f"binding {binding_index}: run has unknown flags 0x{unknown_flags:02x}"
                )
            marked_cross_matrix = (
                run.flags & RUN_FLAG_PROJECTED_CROSS_MATRIX
            ) != 0
            if marked_cross_matrix != (run_cross_matrix_triangles != 0):
                raise falsify(
                    f"binding {binding_index}: cross-matrix run flag disagrees with vertices"
                )
            if run.flags & RUN_FLAG_VERTEX_ALPHA_RAMP:
                if marked_cross_matrix:
                    raise falsify(
                        f"binding {binding_index}: alpha ramp run is cross-matrix"
                    )
                if any(
                    packet.vertices[dense_index].s != ALPHA_RAMP_S
                    or not 0 <= packet.vertices[dense_index].t <= ALPHA_RAMP_T_PEAK
                    for dense_index in run_corners
                ):
                    raise falsify(
                        f"binding {binding_index}: alpha ramp corner is off the ramp"
                    )
                alpha_ramp_triangles += run.triangle_count
            if marked_cross_matrix:
                if run.submit_class not in (
                    SUBMIT_PROJECTED_NO_Z,
                    SUBMIT_PROJECTED_RANGE_OR_MATRIX,
                ):
                    raise falsify(
                        f"binding {binding_index}: cross-matrix run is not a projected native class"
                    )
                if run_cross_matrix_triangles != run.triangle_count:
                    raise falsify(
                        f"binding {binding_index}: cross-matrix run mixes triangle owners"
                    )
                cross_matrix_runs += 1
                cross_matrix_triangles += run_cross_matrix_triangles
                cross_matrix_foreign_corners += run_foreign_corners
    cross_matrix_counts = (
        cross_matrix_runs,
        cross_matrix_triangles,
        cross_matrix_foreign_corners,
        raw_cross_matrix_triangles,
    )
    expected_cross_matrix_counts = (
        int(ec["cross_runs"]),
        int(ec["cross_tris"]),
        int(ec["cross_corners"]),
        0,
    )
    if cross_matrix_counts != expected_cross_matrix_counts:
        raise falsify(
            f"cross-matrix counts {cross_matrix_counts} != "
            f"{expected_cross_matrix_counts}"
        )
    if alpha_ramp_triangles != int(ec.get("alpha_ramp_triangles", 0)):
        raise falsify(
            f"alpha ramp triangles {alpha_ramp_triangles} != "
            f"{int(ec.get('alpha_ramp_triangles', 0))}"
        )
    if any(epoch.policy_index >= len(packet.policies) for epoch in packet.epochs):
        raise falsify("texture epoch has no compiled state policy")
    if any(index >= len(packet.state_deltas) for index in packet.state_sequence):
        raise falsify("state sequence references an absent delta")

    valid_effects = {
        STATE_EFFECT_OTHERMODE,
        STATE_EFFECT_COMBINE,
        STATE_EFFECT_TEXTURE,
        STATE_EFFECT_GEOMETRY,
        STATE_EFFECT_IMAGE,
        STATE_EFFECT_TILE,
        STATE_EFFECT_LOAD_TLUT,
        STATE_EFFECT_LOAD_BLOCK,
        STATE_EFFECT_TILE_SIZE,
        STATE_EFFECT_PRIM,
        STATE_EFFECT_BLEND,
        STATE_EFFECT_ENVCOLOR,
        STATE_EFFECT_MTX,
        STATE_EFFECT_MOVEWORD,
        STATE_EFFECT_MOVEMEM,
        STATE_EFFECT_PRIMDEPTH,
        STATE_EFFECT_FOGCOLOR,
        STATE_EFFECT_LOADTILE,
        STATE_EFFECT_MATERIAL,
    }
    for index, delta in enumerate(packet.state_deltas):
        op = delta.w0 >> 24
        if delta.effect not in valid_effects:
            raise falsify(f"state delta {index}: unsupported effect")
        if delta.effect == STATE_EFFECT_MATERIAL:
            if delta.material_event >= len(packet.materials):
                raise falsify(f"state delta {index}: material is out of range")
            material = packet.materials[delta.material_event]
            if (
                delta.material_command >= len(material.opcodes)
                or material.opcodes[delta.material_command] != op
                or delta.asset_index != INVALID_U8
            ):
                raise falsify(f"state delta {index}: material command changed")
        else:
            if (
                delta.effect != state_effect(op)
                or delta.material_event != INVALID_U8
                or delta.material_command != INVALID_U8
            ):
                raise falsify(f"state delta {index}: static command changed")
            if delta.effect == STATE_EFFECT_IMAGE:
                if delta.asset_index >= len(packet.assets):
                    raise falsify(f"state delta {index}: image asset is out of range")
            elif delta.asset_index != INVALID_U8:
                raise falsify(f"state delta {index}: unexpected asset binding")

    state_cursor = 0
    for binding_index, binding in enumerate(packet.bindings):
        for run_index in range(
            binding.first_run, binding.first_run + binding.run_count
        ):
            span = packet.state_spans[run_index]
            if span.first_state != state_cursor:
                raise falsify(
                    f"binding {binding_index}: run state span is not contiguous"
                )
            state_cursor += span.state_count
        tail = packet.state_spans[len(packet.runs) + binding_index]
        if tail.first_state != state_cursor:
            raise falsify(
                f"binding {binding_index}: tail state span is not contiguous"
            )
        state_cursor += tail.state_count
    if state_cursor != len(packet.state_sequence):
        raise falsify("state spans do not consume the complete sequence")
    if any(
        span.state_count > 0xFF
        or span.sync_count > 0xFF
        or span.first_state + span.state_count > len(packet.state_sequence)
        for span in packet.state_spans
    ):
        raise falsify("state span exceeds its compact ABI")


def _append_records(words: list[int], tag: int, rows: Sequence[object]) -> None:
    words.extend((tag, len(rows)))
    for row in rows:
        words.extend(int(value) for value in astuple(row))


def _append_values(words: list[int], tag: int, values: Sequence[int]) -> None:
    words.extend((tag, len(values), *(int(value) for value in values)))


def build_generated_segment0_program(
    packet: Packet, stage: str | object = "dreamland"
) -> GeneratedStageProgram | None:
    desc = _resolve_stage(stage)
    if desc.generated_segment_index < 0:
        return None
    seg0 = desc.segment0
    owners = _owner_specs_from_descriptor(desc)
    segment = packet.segments[int(desc.generated_segment_index)]
    binding_indices = tuple(
        range(segment.first_binding, segment.first_binding + segment.binding_count)
    )
    if packet.binding_heads and any(packet.binding_heads[index] != 0 for index in binding_indices):
        raise falsify("straight-line segment program requires a single head-0 stream")
    run_indices = tuple(range(segment.first_run, segment.first_run + segment.run_count))
    bindings = tuple(packet.bindings[index] for index in binding_indices)
    runs = tuple(packet.runs[index] for index in run_indices)
    epochs = tuple(
        packet.epochs[index]
        for index in sorted({run.texture_epoch for run in runs})
    )
    run_spans = tuple(packet.state_spans[index] for index in run_indices)
    tail_indices = tuple(len(packet.runs) + index for index in binding_indices)
    tail_spans = tuple(packet.state_spans[index] for index in tail_indices)
    live_tail_indices = tuple(
        index
        for index, span in zip(tail_indices, tail_spans)
        if span.state_count != 0 or span.sync_count != 0
    )
    execution_spans = run_spans + tuple(
        packet.state_spans[index] for index in live_tail_indices
    )
    state_positions = tuple(
        position
        for span in execution_spans
        for position in range(span.first_state, span.first_state + span.state_count)
    )
    state_sequence = tuple(packet.state_sequence[index] for index in state_positions)
    state_delta_indices = tuple(sorted(set(state_sequence)))
    policy_indices = tuple(sorted({run.state_policy for run in runs}))
    corners = tuple(
        packet.corners[index]
        for run in runs
        for index in range(run.first_corner, run.first_corner + run.triangle_count * 3)
    )
    dense_indices = tuple(sorted(set(corners)))
    asset_indices = {
        epoch.asset_index for epoch in epochs
    }
    asset_indices.update(
        packet.state_deltas[index].asset_index
        for index in state_delta_indices
        if packet.state_deltas[index].effect == STATE_EFFECT_IMAGE
    )
    material_indices = {
        packet.state_deltas[index].material_event
        for index in state_delta_indices
        if packet.state_deltas[index].effect == STATE_EFFECT_MATERIAL
    }
    hot_rows = tuple(
        GeneratedStageRun(index, packet.runs[index].binding_index)
        for index in run_indices
    )
    prepared_dense_offsets = [0]
    prepared_dense_indices: list[int] = []
    prepared_dense_seen: set[int] = set()
    for run in runs:
        for corner_index in range(
            run.first_corner, run.first_corner + run.triangle_count * 3
        ):
            dense_index = packet.corners[corner_index]
            if dense_index not in prepared_dense_seen:
                prepared_dense_seen.add(dense_index)
                prepared_dense_indices.append(dense_index)
        prepared_dense_offsets.append(len(prepared_dense_indices))
    expected_run_bindings = tuple(
        binding_index
        for binding_index, binding in zip(binding_indices, bindings)
        for _ in range(binding.first_run, binding.first_run + binding.run_count)
    )

    if (
        (segment.owner, segment.link, segment.first_binding,
         segment.binding_count, segment.first_run, segment.run_count)
        != tuple(seg0["segment_tuple"])
    ):
        raise falsify("generated segment-0 callback partition changed")
    if any(
        run.submit_class != SUBMIT_PROJECTED_NO_Z or run.flags != 0
        for run in runs
    ):
        raise falsify("generated segment-0 run class changed")
    if tuple(run.binding_index for run in runs) != expected_run_bindings or tuple(
        row.binding_composed_index for row in hot_rows
    ) != expected_run_bindings:
        raise falsify("generated segment-0 run-owner binding changed")
    if any(binding.material_event != INVALID_U8 for binding in bindings):
        raise falsify("generated segment-0 unexpectedly owns a material event")
    if material_indices:
        raise falsify("generated segment-0 state unexpectedly consumes materials")
    if live_tail_indices != (len(packet.runs) + binding_indices[-1],):
        raise falsify("generated segment-0 binding-tail program changed")
    # P2-4n1 step 4: the state window and epoch base are per-stage numbers.
    # Dream Land's program covers segment 0 (states and epochs both start at
    # 0), so the .get defaults reproduce its literals exactly; Yoster's
    # program covers a later segment whose windows start at measured offsets.
    # Contiguity and exact counts stay enforced either way.
    state_first = int(seg0.get("state_first", 0))
    if state_positions != tuple(
        range(state_first, state_first + int(seg0["state_count"]))
    ):
        raise falsify("generated segment-0 state order changed")
    if tuple(epoch.asset_index for epoch in epochs) != (int(seg0["texture_asset"]),) * int(
        seg0["texture_epoch_count"]
    ):
        raise falsify("generated segment-0 texture asset order changed")
    epoch_first = min((run.texture_epoch for run in runs), default=0)
    if {run.texture_epoch for run in runs} != set(
        range(epoch_first, epoch_first + int(seg0["texture_epoch_count"]))
    ):
        raise falsify("generated segment-0 texture epoch bits changed")
    if sum(run.triangle_count for run in runs) != int(seg0["triangle_count"]):
        raise falsify("generated segment-0 triangle count changed")
    if len(prepared_dense_indices) != int(
        seg0["prepared_dense_count"]
    ) or len(prepared_dense_offsets) != int(seg0["prepared_dense_offset_count"]):
        raise falsify("generated segment-0 prepared-dense schedule changed")
    if (
        sum(
            stage_vertex_coordinate_shift(packet.vertices[index]) == 0
            for index in prepared_dense_indices
        ),
        sum(
            stage_vertex_coordinate_shift(packet.vertices[index]) == 1
            for index in prepared_dense_indices
        ),
    ) != tuple(seg0["shift_census"]):
        raise falsify("generated segment-0 prepared-dense shift census changed")
    if any(
        (packet.vertices[index].rgba & 0xFF) != 0xFF
        for index in prepared_dense_indices
    ):
        raise falsify("generated segment-0 prepared-dense alpha changed")

    instructions: list[tuple[str, tuple[int, ...]]] = []

    def append_state_span(span: StateSpan) -> None:
        instructions.append(("SYNC", (span.sync_count,)))
        for position in range(
            span.first_state, span.first_state + span.state_count
        ):
            delta = packet.state_deltas[packet.state_sequence[position]]
            effect = GENERATED_SEGMENT0_EFFECT_MACROS.get(delta.effect)
            if effect is None:
                raise falsify(
                    "generated segment-0 has unsupported immutable state "
                    f"effect {delta.effect}"
                )
            if delta.effect == STATE_EFFECT_IMAGE:
                operands = (delta.asset_index, delta.w0, delta.w1)
            elif delta.effect in (STATE_EFFECT_LOAD_TLUT, STATE_EFFECT_BLEND):
                operands = (delta.w1,)
            else:
                operands = (delta.w0, delta.w1)
            instructions.append((effect, operands))

    for run_index, span in zip(run_indices, run_spans):
        append_state_span(span)
        instructions.append(("RUN", (run_index,)))
    append_state_span(packet.state_spans[live_tail_indices[0]])

    asset_base_mask = sum(1 << index for index in asset_indices)
    live_operand_mask = (
        (1 << LIVE_OPERAND_ASSET_BASES)
        | (1 << LIVE_OPERAND_BINDING_COMPOSED)
        | (1 << LIVE_OPERAND_CONFIG)
    )

    source_words: list[int] = []
    _append_records(
        source_words,
        0x4D335341,
        tuple(packet.assets[index] for index in sorted(asset_indices)),
    )
    _append_records(source_words, 0x4D335342, (segment,))
    _append_records(source_words, 0x4D335343, bindings)
    owner = owners[int(desc.generated_segment_index)]
    source_checksum = fnv1a_u32(
        source_words,
        fnv1a_bytes(
            b"\0".join(
                value.encode("ascii")
                for value in (
                    owner.name,
                    owner.resource_name,
                    owner.callback,
                )
            )
        ),
    )

    table_words: list[int] = []
    _append_records(table_words, 0x4D335351, (segment,))
    _append_records(
        table_words,
        0x4D335352,
        tuple(
            packet.dobjs[index]
            for index in range(
                segment.first_dobj, segment.first_dobj + segment.dobj_count
            )
        ),
    )
    _append_records(table_words, 0x4D335353, bindings)
    _append_records(table_words, 0x4D335354, runs)
    _append_values(table_words, 0x4D335355, corners)
    _append_records(
        table_words,
        0x4D335356,
        tuple(packet.vertices[index] for index in dense_indices),
    )
    _append_records(table_words, 0x4D335357, epochs)
    _append_records(
        table_words,
        0x4D335358,
        tuple(packet.policies[index] for index in policy_indices),
    )
    _append_records(table_words, 0x4D335359, run_spans)
    _append_records(table_words, 0x4D33535A, tail_spans)
    _append_values(table_words, 0x4D33535B, state_sequence)
    _append_records(
        table_words,
        0x4D33535C,
        tuple(packet.state_deltas[index] for index in state_delta_indices),
    )
    table_checksum = fnv1a_u32(table_words)

    hot_words: list[int] = []
    _append_records(hot_words, 0x4D335348, hot_rows)
    hot_checksum = fnv1a_u32(hot_words)
    prepared_dense_words: list[int] = []
    _append_values(
        prepared_dense_words, 0x4D33535D, prepared_dense_offsets
    )
    _append_values(
        prepared_dense_words, 0x4D33535E, prepared_dense_indices
    )
    prepared_dense_checksum = fnv1a_u32(prepared_dense_words)
    certificate = GeneratedStageCertificate(
        source_checksum=source_checksum,
        table_checksum=table_checksum,
        hot_checksum=hot_checksum,
        prepared_dense_checksum=prepared_dense_checksum,
        first_state=state_positions[0],
        state_count=len(state_positions),
        sync_count=sum(span.sync_count for span in execution_spans),
        segment_index=int(desc.generated_segment_index),
        first_dobj=segment.first_dobj,
        dobj_count=segment.dobj_count,
        owner=segment.owner,
        link=segment.link,
        submit_class=SUBMIT_PROJECTED_NO_Z,
        first_binding=segment.first_binding,
        binding_count=segment.binding_count,
        first_run=segment.first_run,
        run_count=segment.run_count,
        first_texture_epoch=min(run.texture_epoch for run in runs),
        triangle_count=sum(run.triangle_count for run in runs),
        texture_epoch_count=len(epochs),
        live_operand_mask=live_operand_mask,
        asset_base_mask=asset_base_mask,
        material_count=len(material_indices),
        final_tail_span=live_tail_indices[0],
        prepared_dense_count=len(prepared_dense_indices),
        prepared_dense_offset_count=len(prepared_dense_offsets),
    )
    compact_u8 = astuple(certificate)[4:]
    if any(
        value < 0 or value > 0xFF for value in compact_u8
    ):
        raise falsify("generated segment-0 certificate exceeds compact ABI")
    if any(
        row.run_index > 0xFF or row.binding_composed_index > 0xFF
        for row in hot_rows
    ):
        raise falsify("generated segment-0 hot row exceeds compact ABI")
    program = GeneratedStageProgram(certificate, hot_rows, tuple(instructions))
    # P2-4n1 step 4: footprint is 40 cold bytes + 2 per hot row. Dream Land's
    # 26-run program is 92 bytes; a second stage measures its own run count.
    if program.footprint_bytes() != int(seg0.get("program_footprint", 92)):
        raise falsify("generated segment-0 program footprint changed")
    return program


def c_u8(value: int) -> str:
    # Range-checked since 2026-09-05: a bonus-board binding's 346 source
    # vertices went through here into a u8 initializer and the C narrowed it
    # silently (the blob packer was the first thing to refuse).
    if not 0 <= value <= 0xFF:
        raise falsify(f"u8 initializer {value} out of range")
    return f"{value}u"


def round_shift_signed(value: int, shift: int) -> int:
    if shift == 0:
        return value
    bias = 1 << (shift - 1)
    return -(((-value) + bias) >> shift) if value < 0 else (value + bias) >> shift


def stage_vertex_coordinate_shift(vertex: DenseVertex) -> int:
    for shift in range(6):
        if all(
            -2048 <= round_shift_signed(value, shift) <= 2047
            for value in (vertex.x, vertex.y, vertex.z)
        ):
            return shift
    return 6


def c_u16(value: int) -> str:
    return f"0x{value:04x}u"


def c_u32(value: int) -> str:
    return f"0x{value:08x}u"


def c_s32(value: int) -> str:
    """Signed 32-bit literal for s32 matrix cells (Task 51 baked matrices)."""
    if value < -0x80000000 or value > 0x7FFFFFFF:
        raise falsify(f"s32 value {value} out of range")
    return f"{value}"


def render_generated_segment0_program(program: GeneratedStageProgram) -> list[str]:
    lines = [
        "#define NDS_NATIVE_STAGE_SEGMENT0_GENERATED_PROGRAM \\",
        "    do { \\",
    ]
    for opcode, operands in program.instructions:
        if opcode in ("SYNC", "RUN"):
            rendered = ", ".join(c_u8(value) for value in operands)
        elif opcode == "IMAGE":
            rendered = ", ".join(
                (
                    c_u8(operands[0]),
                    c_u32(operands[1]),
                    c_u32(operands[2]),
                )
            )
        else:
            rendered = ", ".join(c_u32(value) for value in operands)
        lines.append(f"        NDS_SEG0_{opcode}({rendered}); \\")
    lines.append("    } while (0)")
    return lines


def render_rows(type_name: str, array_name: str, rows: Sequence[str]) -> list[str]:
    lines = [f"static const {type_name} {array_name}[{len(rows)}] = {{"]
    lines.extend(f"    {row}," for row in rows)
    lines.extend(("};", ""))
    return lines


#: Emitted once, by the primary (unprefixed) stage only. A second packet in the
#: same translation unit must not redefine these struct tags -- C has no
#: "identical struct redefinition" rule -- so the namespacing pass drops the
#: whole block, from the first typedef to the last sizeof() assert over it.
_SHARED_TYPEDEF_FIRST_LINE = "typedef struct NDSNativeStageAsset {"
_SHARED_TYPEDEF_LAST_PREFIX = "_Static_assert(sizeof(NDSNativeStage"

#: Suffixes (after the shared ``NDS_NATIVE_STAGE_`` stem) that a namespaced
#: include must NOT rename. The build sets this one with -D, and both packets
#: are compiled under the same setting, so a per-stage copy would silently
#: default to 0 and drop that stage's segment-program tables.
_SHARED_MACRO_SUFFIXES = ("GENERATED_SEGMENT0_ENABLE",)


def namespace_include_lines(lines: Sequence[str], desc) -> list[str]:
    """Rewrite one stage's emitted lines into its own C namespace.

    A no-op when ``desc.symbol_prefix`` is empty, which is how Dream Land's
    frozen include is proven unperturbed: the primary stage never enters the
    substitution below, so its bytes cannot move.
    """
    symbol_prefix = getattr(desc, "symbol_prefix", "")
    macro_prefix = getattr(desc, "macro_prefix", "")
    if not symbol_prefix and not macro_prefix:
        return list(lines)
    if not symbol_prefix or not macro_prefix:
        raise falsify(
            "a namespaced stage needs both symbol_prefix and macro_prefix; "
            f"got {symbol_prefix!r} / {macro_prefix!r}"
        )

    rows = list(lines)
    try:
        first = rows.index(_SHARED_TYPEDEF_FIRST_LINE)
    except ValueError as exc:
        raise falsify("shared typedef block not found in emitted include") from exc
    last = max(
        index
        for index, row in enumerate(rows)
        if row.startswith(_SHARED_TYPEDEF_LAST_PREFIX)
    )
    if last < first:
        raise falsify("shared typedef block is inverted in emitted include")
    rows = rows[:first] + rows[last + 1 :]

    keep = "|".join(re.escape(name) for name in _SHARED_MACRO_SUFFIXES)
    macro_re = re.compile(rf"\bNDS_NATIVE_STAGE_(?!(?:{keep})\b)")
    object_re = re.compile(r"\b([sg])NdsNativeStage")
    rendered = []
    for row in rows:
        row = macro_re.sub(f"NDS_NATIVE_STAGE_{macro_prefix}", row)
        row = object_re.sub(rf"\g<1>NdsNativeStage{symbol_prefix}", row)
        rendered.append(row)

    guard = [
        f"/* Namespaced packet for stage '{desc.name}'.  Shared struct "
        "typedefs come from the primary (Dream Land) include, which must be "
        "included first in the same translation unit. */",
        "#ifndef NDS_NATIVE_STAGE_ASSET_COUNT",
        '#error "include nds_native_stage_owner.generated.inc before this file"',
        "#endif",
        "",
    ]
    return rendered[:2] + guard + rendered[2:]


def render_include(packet: Packet, stage: str | object = "dreamland") -> bytes:
    desc = _resolve_stage(stage)
    ec = desc.expected_counts
    program = build_generated_segment0_program(packet, desc)
    certificate = program.certificate if program is not None else None
    program_runs = program.runs if program is not None else ()
    program_bytes = program.footprint_bytes() if program is not None else 0
    hot_bytes = len(program_runs) * GENERATED_SEGMENT_HOT_ROW_BYTES
    cold_bytes = GENERATED_SEGMENT_COLD_BYTES if program is not None else 0
    program_epoch_mask = (0 if certificate is None else
                          ((1 << certificate.texture_epoch_count) - 1) << certificate.first_texture_epoch)
    lines = [
        "/* Generated by scripts/generate_nds_native_stage.py.  Do not edit. */",
        "/* Production-linkable packet; runtime selection remains external. */",
        "",
        f"#define NDS_NATIVE_STAGE_ASSET_COUNT {len(packet.assets)}u",
        f"#define NDS_NATIVE_STAGE_SEGMENT_COUNT {len(packet.segments)}u",
        f"#define NDS_NATIVE_STAGE_DOBJ_COUNT {len(packet.dobjs)}u",
        f"#define NDS_NATIVE_STAGE_BINDING_COUNT {len(packet.bindings)}u",
        f"#define NDS_NATIVE_STAGE_SOURCE_COMMAND_COUNT {packet.source_command_count}u",
        f"#define NDS_NATIVE_STAGE_VERTEX_COMMAND_COUNT {packet.vertex_command_count}u",
        f"#define NDS_NATIVE_STAGE_SOURCE_VERTEX_COUNT "
        f"{sum(row.source_vertex_count for row in packet.bindings)}u",
        f"#define NDS_NATIVE_STAGE_CACHE_CLONE_COUNT "
        f"{len(packet.vertices) - sum(row.source_vertex_count for row in packet.bindings)}u",
        f"#define NDS_NATIVE_STAGE_DENSE_VERTEX_COUNT {len(packet.vertices)}u",
        f"#define NDS_NATIVE_STAGE_TRIANGLE_COMMAND_COUNT {packet.triangle_command_count}u",
        f"#define NDS_NATIVE_STAGE_TRIANGLE_COUNT {len(packet.corners) // 3}u",
        f"#define NDS_NATIVE_STAGE_CORNER_COUNT {len(packet.corners)}u",
        # R2-02 E5. The runtime validator re-derives these three and refuses the
        # native stage if they disagree, so they used to be hand-mirrored 5/10/15
        # literals in nds_renderer.c. De-crossing takes them to 0 and the stale
        # literals silently dropped the whole stage to the interpreter -- STG
        # 224,320 -> 5,995,008. Generate them instead of mirroring them.
        f"#define NDS_NATIVE_STAGE_CROSS_MATRIX_RUN_COUNT "
        f"{int(ec['cross_runs'])}u",
        f"#define NDS_NATIVE_STAGE_CROSS_MATRIX_TRIANGLE_COUNT "
        f"{int(ec['cross_tris'])}u",
        f"#define NDS_NATIVE_STAGE_CROSS_MATRIX_FOREIGN_CORNER_COUNT "
        f"{int(ec['cross_corners'])}u",
        f"#define NDS_NATIVE_STAGE_RUN_COUNT {len(packet.runs)}u",
        f"#define NDS_NATIVE_STAGE_TEXTURE_EPOCH_COUNT {len(packet.epochs)}u",
        f"#define NDS_NATIVE_STAGE_MATERIAL_EVENT_COUNT {len(packet.materials)}u",
        f"#define NDS_NATIVE_STAGE_STATE_POLICY_COUNT {len(packet.policies)}u",
        f"#define NDS_NATIVE_STAGE_STATE_DELTA_COUNT {len(packet.state_deltas)}u",
        f"#define NDS_NATIVE_STAGE_STATE_SEQUENCE_COUNT {len(packet.state_sequence)}u",
        f"#define NDS_NATIVE_STAGE_STATE_SPAN_COUNT {len(packet.state_spans)}u",
        f"#define NDS_NATIVE_STAGE_SLAB_BYTES {packet.slab_bytes()}u",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_PROGRAM_RUN_COUNT {len(program_runs)}u",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_PROGRAM_COLD_BYTES "
        f"{cold_bytes}u",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_PROGRAM_HOT_BYTES {hot_bytes}u",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_PROGRAM_BYTES "
        f"{program_bytes}u",
        f"#define NDS_NATIVE_STAGE_TOTAL_CONST_MAX_BYTES "
        f"{packet.slab_bytes() + program_bytes}u",
        f"#define NDS_NATIVE_STAGE_PRODUCTION_PACKET_ABI {c_u32(PRODUCTION_PACKET_ABI)}",
        "#define NDS_NATIVE_STAGE_RUN_FLAG_PROJECTED_CROSS_MATRIX (1u << 0)",
        "#define NDS_NATIVE_STAGE_COORDINATE_SHIFT 5u",
        f"#define NDS_NATIVE_STAGE_LIVE_OPERAND_ASSET_BASES "
        f"{LIVE_OPERAND_ASSET_BASES}u",
        f"#define NDS_NATIVE_STAGE_LIVE_OPERAND_BINDING_COMPOSED "
        f"{LIVE_OPERAND_BINDING_COMPOSED}u",
        f"#define NDS_NATIVE_STAGE_LIVE_OPERAND_MATERIALS "
        f"{LIVE_OPERAND_MATERIALS}u",
        f"#define NDS_NATIVE_STAGE_LIVE_OPERAND_CONFIG {LIVE_OPERAND_CONFIG}u",
        f"#define NDS_NATIVE_STAGE_LIVE_OPERAND_COUNT {LIVE_OPERAND_COUNT}u",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_SOURCE_CHECKSUM "
        f"{c_u32(getattr(certificate, 'source_checksum', 0))}",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_TABLE_CHECKSUM "
        f"{c_u32(getattr(certificate, 'table_checksum', 0))}",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_HOT_CHECKSUM "
        f"{c_u32(getattr(certificate, 'hot_checksum', 0))}",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_PREPARED_DENSE_CHECKSUM "
        f"{c_u32(getattr(certificate, 'prepared_dense_checksum', 0))}",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_PREPARED_DENSE_COUNT "
        f"{getattr(certificate, 'prepared_dense_count', 0)}u",
        f"#define NDS_NATIVE_STAGE_SEGMENT0_PREPARED_DENSE_OFFSET_COUNT "
        f"{getattr(certificate, 'prepared_dense_offset_count', 0)}u",
        # P2-4n1 step 4: the epoch mask covers the program's own texture
        # epochs. Dream Land's program owns epochs 0-21, hence the frozen
        # 22-bit literal, reproduced exactly by the computation below; a
        # later segment's program owns a later contiguous window.
        f"#define NDS_NATIVE_STAGE_SEGMENT0_TEXTURE_EPOCH_MASK "
        f"0x{program_epoch_mask:016x}ULL",
        "#ifndef NDS_NATIVE_STAGE_GENERATED_SEGMENT0_ENABLE",
        "#define NDS_NATIVE_STAGE_GENERATED_SEGMENT0_ENABLE 0",
        "#endif",
        "#if (NDS_NATIVE_STAGE_GENERATED_SEGMENT0_ENABLE != 0) && \\",
        "    (NDS_NATIVE_STAGE_GENERATED_SEGMENT0_ENABLE != 1)",
        '#error "NDS_NATIVE_STAGE_GENERATED_SEGMENT0_ENABLE must be 0 or 1"',
        "#endif",
        "#define NDS_NATIVE_STAGE_SEGMENT0_PROGRAM_LINKED_BYTES \\",
        "    (NDS_NATIVE_STAGE_GENERATED_SEGMENT0_ENABLE * \\",
        "     NDS_NATIVE_STAGE_SEGMENT0_PROGRAM_BYTES)",
        "#define NDS_NATIVE_STAGE_TOTAL_CONST_BYTES \\",
        "    (NDS_NATIVE_STAGE_SLAB_BYTES + \\",
        "     NDS_NATIVE_STAGE_SEGMENT0_PROGRAM_LINKED_BYTES)",
        "",
        "typedef struct NDSNativeStageAsset {",
        "    u32 asset_id;",
        "    u32 payload_size;",
        "    u32 payload_checksum;",
        "    u32 flags;",
        "} NDSNativeStageAsset;",
        "",
        "typedef struct NDSNativeStageSegment {",
        "    u16 first_dobj;",
        "    u8 dobj_count;",
        "    u8 owner;",
        "    u8 link;",
        "    u8 first_binding;",
        "    u8 binding_count;",
        "    u8 initial_geometry;",
        "    u16 first_run;",
        "    u8 run_count;",
        "    u8 reserved;",
        "} NDSNativeStageSegment;",
        "",
        "typedef struct NDSNativeStageDObj {",
        "    u32 source_checksum;",
        "    u16 parent_index;",
        "    u16 binding_index;",
        "    u16 transform_flags;",
        "    u8 owner;",
        "    u8 depth;",
        "} NDSNativeStageDObj;",
        "",
        "typedef struct NDSNativeStageBinding {",
        "    u32 root_offset;",
        "    u32 traversal_checksum;",
        "    u16 first_vertex;",
        "    u16 first_run;",
        "    u16 first_epoch;",
        "    u16 source_command_count;",
        "    /* u16 since 2026-09-05: a bonus-board binding holds up to 364 source",
        "     * vertices (Yoshi, Ness, Pikachu); u8 narrowed them silently. */",
        "    u16 source_vertex_count;",
        "    u16 triangle_count;",
        "    u8 vertex_command_count;",
        "    u8 triangle_command_count;",
        "    u8 run_count;",
        "    u8 texture_epoch_count;",
        "    u8 asset_index;",
        "    u8 material_event;",
        "    u16 binding_pad;",
        "} NDSNativeStageBinding;",
        "",
        "typedef struct NDSNativeStageRun {",
        "    u16 first_corner;",
        "    u8 triangle_count;",
        "    u8 binding_index;",
        "    u8 texture_epoch;",
        "    u8 submit_class;",
        "    u8 state_policy;",
        "    u8 flags;",
        "} NDSNativeStageRun;",
        "",
        "typedef struct NDSNativeStageDenseVertex {",
        "    s16 x;",
        "    s16 y;",
        "    s16 z;",
        "    s16 s;",
        "    s16 t;",
        "    u8 matrix_binding;",
        "    u8 packed_cache_shift;",
        "    u32 rgba;",
        "} NDSNativeStageDenseVertex;",
        "",
        "typedef struct NDSNativeStageTextureEpoch {",
        "    u32 source_command_offset;",
        "    u8 asset_index;",
        "    u8 policy_index;",
        "    u8 material_event;",
        "    u8 flags;",
        "} NDSNativeStageTextureEpoch;",
        "",
        "typedef struct NDSNativeStageMaterialEvent {",
        "    u32 mobj_offset;",
        "    u16 binding_index;",
        "    u8 asset_index;",
        "    u8 material_slot;",
        "    u8 segment_index;",
        "    u8 source_command_count;",
        "    u16 flags;",
        "} NDSNativeStageMaterialEvent;",
        "",
        "typedef struct NDSNativeStageStatePolicy {",
        "    u32 state_hash;",
        "    u32 texture_hash;",
        "    u32 combine_w0;",
        "    u32 combine_w1;",
        "    u32 othermode_h;",
        "    u32 othermode_l;",
        "    u32 geometry_mode;",
        "} NDSNativeStageStatePolicy;",
        "",
        "typedef struct NDSNativeStageStateDelta {",
        "    u32 w0;",
        "    u32 w1;",
        "    u8 effect;",
        "    u8 asset_index;",
        "    u8 material_event;",
        "    u8 material_command;",
        "} NDSNativeStageStateDelta;",
        "",
        "typedef struct NDSNativeStageStateSpan {",
        "    u16 first_state;",
        "    u8 state_count;",
        "    u8 sync_count;",
        "} NDSNativeStageStateSpan;",
        "",
        "typedef struct NDSNativeStageGeneratedRun {",
        "    u8 run_index;",
        "    u8 binding_composed_index;",
        "} NDSNativeStageGeneratedRun;",
        "",
        "typedef struct NDSNativeStageGeneratedCertificate {",
        "    u32 source_checksum;",
        "    u32 table_checksum;",
        "    u32 hot_checksum;",
        "    u32 prepared_dense_checksum;",
        "    u8 first_state;",
        "    u8 state_count;",
        "    u8 sync_count;",
        "    u8 segment_index;",
        "    u8 first_dobj;",
        "    u8 dobj_count;",
        "    u8 owner;",
        "    u8 link;",
        "    u8 submit_class;",
        "    u8 first_binding;",
        "    u8 binding_count;",
        "    u8 first_run;",
        "    u8 run_count;",
        "    u8 first_texture_epoch;",
        "    u8 triangle_count;",
        "    u8 texture_epoch_count;",
        "    u8 live_operand_mask;",
        "    u8 asset_base_mask;",
        "    u8 material_count;",
        "    u8 final_tail_span;",
        "    u8 prepared_dense_count;",
        "    u8 prepared_dense_offset_count;",
        "} NDSNativeStageGeneratedCertificate;",
        "",
        '_Static_assert(sizeof(NDSNativeStageAsset) == 16u, "stage asset ABI");',
        '_Static_assert(sizeof(NDSNativeStageSegment) == 12u, "stage segment ABI");',
        '_Static_assert(sizeof(NDSNativeStageDObj) == 12u, "stage DObj ABI");',
        f'_Static_assert(sizeof(NDSNativeStageBinding) == {struct.calcsize(BINDING_ROW_FORMAT)}u, "stage binding ABI");',
        '_Static_assert(sizeof(NDSNativeStageRun) == 8u, "stage run ABI");',
        '_Static_assert(sizeof(NDSNativeStageDenseVertex) == 16u, "stage vertex ABI");',
        '_Static_assert(sizeof(NDSNativeStageTextureEpoch) == 8u, "stage epoch ABI");',
        '_Static_assert(sizeof(NDSNativeStageMaterialEvent) == 12u, "stage material ABI");',
        '_Static_assert(sizeof(NDSNativeStageStatePolicy) == 28u, "stage policy ABI");',
        '_Static_assert(sizeof(NDSNativeStageStateDelta) == 12u, "stage state delta ABI");',
        '_Static_assert(sizeof(NDSNativeStageStateSpan) == 4u, "stage state span ABI");',
        '_Static_assert(sizeof(NDSNativeStageGeneratedRun) == 2u, "generated stage run ABI");',
        '_Static_assert(sizeof(NDSNativeStageGeneratedCertificate) == 40u, "generated stage certificate ABI");',
        # P2-4n1 step 5: this was the literal `26u`, i.e. Dream Land's program
        # run count baked into a per-stage assert. Yoster's program has 11
        # runs, so the emitted Yoster include asserted 11 == 26 and could not
        # compile -- invisible only because it linked nowhere. Dream Land's
        # program still has 26 runs, so this renders `26u` for Dream Land and
        # the frozen include stays byte-identical.
        f'_Static_assert(NDS_NATIVE_STAGE_SEGMENT0_PROGRAM_RUN_COUNT == '
        f'{len(program_runs)}u, "generated segment-0 run order");',
        '_Static_assert(NDS_NATIVE_STAGE_SLAB_BYTES <= 16384u, "stage slab exceeds 16 KiB");',
        '_Static_assert(NDS_NATIVE_STAGE_TOTAL_CONST_MAX_BYTES <= 16384u, "generated stage data exceeds 16 KiB");',
        "",
        "#if NDS_NATIVE_STAGE_GENERATED_SEGMENT0_ENABLE",
    ]

    if program is not None:
        lines.extend(
            (
                *render_generated_segment0_program(program),
                "",
                "static const NDSNativeStageGeneratedCertificate",
                "    sNdsNativeStageSegment0ColdCertificate = {",
                f"        {c_u32(certificate.source_checksum)},",
                f"        {c_u32(certificate.table_checksum)},",
                f"        {c_u32(certificate.hot_checksum)},",
                f"        {c_u32(certificate.prepared_dense_checksum)},",
                "        "
                + ", ".join(
                    c_u8(value) for value in astuple(certificate)[4:]
                ),
                "    };",
                "",
            )
        )
        lines.extend(
            render_rows(
                "NDSNativeStageGeneratedRun",
                "sNdsNativeStageSegment0HotRuns",
                [
                    "{ "
                    + ", ".join(
                        (c_u8(row.run_index), c_u8(row.binding_composed_index))
                    )
                    + " }"
                    for row in program.runs
                ],
            )
        )
    lines.extend(("#endif", ""))

    lines.extend(
        render_rows(
            "NDSNativeStageAsset",
            "sNdsNativeStageAssets",
            [
                "{ "
                + ", ".join(
                    (
                        c_u32(asset.asset_id),
                        c_u32(asset.payload_size),
                        c_u32(asset.payload_checksum),
                        c_u32(asset.flags),
                    )
                )
                + " }"
                for asset in packet.assets
            ],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageSegment",
            "sNdsNativeStageSegments",
            [
                "{ "
                + ", ".join(
                    (
                        c_u16(row.first_dobj),
                        c_u8(row.dobj_count),
                        c_u8(row.owner),
                        c_u8(row.link),
                        c_u8(row.first_binding),
                        c_u8(row.binding_count),
                        c_u8(row.initial_geometry),
                        c_u16(row.first_run),
                        c_u8(row.run_count),
                        "0u",
                    )
                )
                + " }"
                for row in packet.segments
            ],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageDObj",
            "sNdsNativeStageDObjs",
            [
                "{ "
                + ", ".join(
                    (
                        c_u32(row.source_checksum),
                        c_u16(row.parent_index),
                        c_u16(row.binding_index),
                        c_u16(row.transform_flags),
                        c_u8(row.owner),
                        c_u8(row.depth),
                    )
                )
                + " }"
                for row in packet.dobjs
            ],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageBinding",
            "sNdsNativeStageBindings",
            [
                "{ "
                + ", ".join(
                    (
                        c_u32(row.root_offset),
                        c_u32(row.traversal_checksum),
                        c_u16(row.first_vertex),
                        c_u16(row.first_run),
                        c_u16(row.first_epoch),
                        c_u16(row.source_command_count),
                        c_u16(row.source_vertex_count),
                        c_u16(row.triangle_count),
                        c_u8(row.vertex_command_count),
                        c_u8(row.triangle_command_count),
                        c_u8(row.run_count),
                        c_u8(row.texture_epoch_count),
                        c_u8(row.asset_index),
                        c_u8(row.material_event),
                        c_u16(0),
                    )
                )
                + " }"
                for row in packet.bindings
            ],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageRun",
            "sNdsNativeStageRuns",
            [
                "{ "
                + ", ".join(
                    (
                        c_u16(row.first_corner),
                        c_u8(row.triangle_count),
                        c_u8(row.binding_index),
                        c_u8(row.texture_epoch),
                        c_u8(row.submit_class),
                        c_u8(row.state_policy),
                        c_u8(row.flags),
                    )
                )
                + " }"
                for row in packet.runs
            ],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageDenseVertex",
            "sNdsNativeStageVertices",
            [
                "{ "
                + ", ".join(
                    (
                        str(row.x),
                        str(row.y),
                        str(row.z),
                        str(row.s),
                        str(row.t),
                        c_u8(row.matrix_binding),
                        c_u8(
                            row.cache_slot
                            | (stage_vertex_coordinate_shift(row) << 5)
                        ),
                        c_u32(row.rgba),
                    )
                )
                + " }"
                for row in packet.vertices
            ],
        )
    )
    # P2-4n1 step 5: this was the literal `[606]`, Dream Land's corner count.
    # Yoster has 492 corners, so the emitted Yoster array was declared 606 long
    # and zero-filled for 114 entries -- 228 wasted bytes and a Dream Land
    # constant in a per-stage emitter. `len(packet.corners)` is 606 for Dream
    # Land, so its frozen include is byte-identical.
    corner_lines = [
        f"static const u16 sNdsNativeStageCorners[{len(packet.corners)}] = {{"
    ]
    for start in range(0, len(packet.corners), 12):
        corner_lines.append(
            "    "
            + ", ".join(c_u16(value) for value in packet.corners[start : start + 12])
            + ","
        )
    corner_lines.extend(("};", ""))
    lines.extend(corner_lines)
    lines.extend(
        render_rows(
            "NDSNativeStageTextureEpoch",
            "sNdsNativeStageTextureEpochs",
            [
                "{ "
                + ", ".join(
                    (
                        c_u32(row.source_command_offset),
                        c_u8(row.asset_index),
                        c_u8(row.policy_index),
                        c_u8(row.material_event),
                        c_u8(row.flags),
                    )
                )
                + " }"
                for row in packet.epochs
            ],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageMaterialEvent",
            "sNdsNativeStageMaterialEvents",
            [
                "{ "
                + ", ".join(
                    (
                        c_u32(row.mobj_offset),
                        c_u16(row.binding_index),
                        c_u8(row.asset_index),
                        c_u8(row.material_slot),
                        c_u8(row.segment_index),
                        c_u8(row.source_command_count),
                        c_u16(row.flags),
                    )
                )
                + " }"
                for row in packet.materials
            ],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageStatePolicy",
            "sNdsNativeStageStatePolicies",
            [
                "{ "
                + ", ".join(
                    (
                        c_u32(row.state_hash),
                        c_u32(row.texture_hash),
                        c_u32(row.combine_w0),
                        c_u32(row.combine_w1),
                        c_u32(row.othermode_h),
                        c_u32(row.othermode_l),
                        c_u32(row.geometry_mode),
                    )
                )
                + " }"
                for row in packet.policies
            ],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageStateDelta",
            "sNdsNativeStageStateDeltas",
            [
                "{ "
                + ", ".join(
                    (
                        c_u32(row.w0),
                        c_u32(row.w1),
                        c_u8(row.effect),
                        c_u8(row.asset_index),
                        c_u8(row.material_event),
                        c_u8(row.material_command),
                    )
                )
                + " }"
                for row in packet.state_deltas
            ],
        )
    )
    lines.extend(
        render_rows(
            "u8",
            "sNdsNativeStageStateSequence",
            [c_u8(index) for index in packet.state_sequence],
        )
    )
    lines.extend(
        render_rows(
            "NDSNativeStageStateSpan",
            "sNdsNativeStageStateSpans",
            [
                "{ "
                + ", ".join(
                    (
                        c_u16(row.first_state),
                        c_u8(row.state_count),
                        c_u8(row.sync_count),
                    )
                )
                + " }"
                for row in packet.state_spans
            ],
        )
    )
    # Task 51: baked per-binding world matrices (4x4 s20.12, row-major). Emitted
    # as a flag-gated const table so the published ROM is byte-identical at the
    # default NDS_STAGE_BAKED_WORLD=0. The runtime Task 51 path reads this in
    # place of the per-frame CPU compose for the bindings it converts; the Task
    # 49 differ gates that the bake matches the runtime (Tier 1 = 0, Tier 2
    # <= 1.0 screen-px).
    baked_checksum = fnv1a_u32(
        b"".join(
            value.to_bytes(4, "little", signed=True)
            for matrix in packet.baked_world_matrices
            for value in matrix))
    lines.extend(
        (
            f"#define NDS_NATIVE_STAGE_BAKED_WORLD_COUNT "
            f"{len(packet.baked_world_matrices)}u",
            f"#define NDS_NATIVE_STAGE_BAKED_WORLD_CHECKSUM 0x{baked_checksum:08x}u",
            "#if NDS_STAGE_BAKED_WORLD",
            "static const s32 sNdsNativeStageBakedWorldMatrices"
            "[NDS_NATIVE_STAGE_BAKED_WORLD_COUNT][16] = {",
        )
    )
    for matrix in packet.baked_world_matrices:
        lines.append(
            "    { "
            + ", ".join(c_s32(value) for value in matrix)
            + " },")
    lines.extend(
        (
            "};",
            "#endif",
            "",
        )
    )
    if packet.dl_link_owner_mask:
        lines.append(f"#define NDS_NATIVE_STAGE_DL_LINK_OWNER_MASK {c_u32(packet.dl_link_owner_mask)}")
        lines.extend(render_rows("u16", "sNdsNativeStageBindingDObjs",
                                 [c_u16(index) for index in packet.binding_dobjs]))
        lines.extend(render_rows("u8", "sNdsNativeStageBindingHeads",
                                 [c_u8(head) for head in packet.binding_heads]))
    lines.extend(
        (
            "const u32 gNdsNativeStageProductionPacketABI =",
            "    NDS_NATIVE_STAGE_PRODUCTION_PACKET_ABI;",
            "",
        )
    )
    return ("\n".join(namespace_include_lines(lines, desc)) + "\n").encode("ascii")


# ---------------------------------------------------------------------------
# Relocatable NitroFS stage blob (P2-4 stage-production remaining seam).
#
# The .inc files above stay the checkers' C surface and are generated exactly
# as before (Dream Land byte-identical). The blob carries the same packet in
# a relocatable binary: a fixed header, then every table laid out exactly as
# the C structs are (same field order, sizes, alignment and padding as the
# ARM EABI gives the generated structs; struct.pack below, never pickle or
# JSON), little endian, with a FNV-1a-32 of the body stored in the header.
# Table rows are fixed-size C arrays, so each table start is 4-aligned and
# the loader can memcpy the body into a syTaskmanMalloc slab and fix up the
# NDSNativeStagePacket pointers from base plus offset.
#
# Header layout (all little endian, 160 bytes total):
#   offset  size  field
#   0       4     magic b'NSB1'
#   4       2     abi version (=1)
#   6       2     header length (=160)
#   8       4     slab byte count (packet.slab_bytes())
#   12      4     body byte count (tables after this header, padding incl.)
#   16      4     FNV-1a-32 of the body
#   20      50    25 u16 counts: asset, segment, dobj, binding, run, epoch,
#                 material, policy, delta, sequence, span, dense, corner,
#                 triangle, source_command, source_vertex, vertex_command,
#                 triangle_command, baked, raw, no_z, range, cross_runs,
#                 cross_tris, cross_corners
#   70      8     rigid binding mask (u64)
#   78      8     camera binding mask (u64)
#   86      1     has_generated_segment0
#   87      1     gkind
#   88      2     reserved (0)
#   90      4     DLLink owner mask (0 on direct-DL packets)
#   94      64    16 u32 body offsets in NDSNativeStagePacket field order
#                 (assets, segments, dobjs, bindings, runs, vertices, corners,
#                 epochs, materials, policies, state_deltas, state_sequence,
#                 state_spans, baked_world, binding_dobjs, binding_heads;
#                 0xFFFFFFFF when the table is absent/empty)
#   158     2     reserved (0)
NDS_STAGE_BLOB_MAGIC = b"NSB1"
# NDSNativeStageBinding row: u32 x2, u16 x6, u8 x6, u16 pad = 28 bytes (the C
# struct pads to 4); source_vertex_count and triangle_count are u16.
BINDING_ROW_FORMAT = "<IIHHHHHHBBBBBBH"
NDS_STAGE_BLOB_ABI = 2  # 2: 28-byte binding rows (u16 vertex and triangle counts)
NDS_STAGE_BLOB_HEADER_LEN = 160
NDS_STAGE_BLOB_ABSENT = 0xFFFFFFFF

_BLOB_TABLE_ORDER = (
    "assets",
    "segments",
    "dobjs",
    "bindings",
    "runs",
    "vertices",
    "corners",
    "epochs",
    "materials",
    "policies",
    "state_deltas",
    "state_sequence",
    "state_spans",
    "baked_world_matrices",
    "binding_dobjs",
    "binding_heads",
)

_BLOB_COUNT_KEYS = (
    "asset",
    "segment",
    "dobj",
    "binding",
    "run",
    "epoch",
    "material",
    "policy",
    "delta",
    "sequence",
    "span",
    "dense",
    "corner",
    "triangle",
    "source_command",
    "source_vertex",
    "vertex_command",
    "triangle_command",
    "baked",
    "raw",
    "no_z",
    "range",
    "cross_runs",
    "cross_tris",
    "cross_corners",
)

_BLOB_HEADER_STRUCT = "<4sHHIII25HQQBBHI16IH"

#: gkind per stage. Mirrors emit_native_stage_runtime_rows.GKIND (the checker
#: asserts the two agree); unknown stages encode 0xFF and the C loader fills
#: the kind from its own registry row instead.
_BLOB_GKIND = {
    "castle": 0, "sector": 1, "jungle": 2, "zebes": 3, "hyrule": 4,
    "yoster": 5, "dreamland": 6, "yamabuki": 7, "inishie": 8,
    "pupupusmall": 9, "yostersmall": 12, "metal": 13, "zako": 14, "last": 16,
    "bonus3": 15,
    "bonus1_mario": 17, "bonus1_fox": 18, "bonus1_donkey": 19,
    "bonus1_samus": 20, "bonus1_luigi": 21, "bonus1_link": 22,
    "bonus1_yoshi": 23, "bonus1_captain": 24, "bonus1_kirby": 25,
    "bonus1_pikachu": 26, "bonus1_purin": 27, "bonus1_ness": 28,
    "bonus2_mario": 29, "bonus2_fox": 30, "bonus2_donkey": 31,
    "bonus2_samus": 32, "bonus2_luigi": 33, "bonus2_link": 34,
    "bonus2_yoshi": 35, "bonus2_captain": 36, "bonus2_kirby": 37,
    "bonus2_pikachu": 38, "bonus2_purin": 39, "bonus2_ness": 40,
}

#: Rigid-binding masks transcribed from the select.inc packet rows (the only
#: source; the generator cannot derive joint animation). Stages without a
#: wired row yet encode 0, which only costs the replay optimisation.
_BLOB_RIGID_MASKS = {
    "dreamland": 0x00000381C00FFFFF,
    "yoster": 0x78014,
    # Race to the Finish, measured 2026-10-02 (P2-6): a probe comparing every
    # binding's composed world frame to frame saw none of the 24 move over a
    # 600-frame natural run and a 120-frame walk down the course. The six
    # billboards (bindings 14-17, 19, 20) are its camera bindings and stay
    # live; the other 18 were composed on the CPU every frame for nothing.
    "bonus3": 0x00E13FFF,
    # The other 1P-only maps, from the same probe over a 900-frame natural
    # run of each 1P battle (2026-10-02): every binding whose world never
    # moved, less the billboards. Final Destination's binding 3 (its
    # background) moves; Yoshi's Island small keeps only bindings that also
    # stay static on the VS Yoshi's Island (its clouds sink when stood on).
    "metal": 0xF,
    "zako": 0x1,
    "last": 0x17,
    "yostersmall": 0x1C014,
    # Board the Platforms, every fighter's board (2026-10-02): the same probe
    # over each board's practice run to its end (437 frames on most, 353 on
    # Fox's), seen & ~moved. The boards carry no camera binding (their blobs'
    # live mask is 0); the moving platforms are the high bindings each board
    # keeps live. A board's frame-level work was its stage bindings composed on
    # the CPU (Yoshi's: 44% of the work, 8 of its 17 bindings static).
    "bonus2_mario": 0x3F,
    "bonus2_fox": 0x6F,
    "bonus2_donkey": 0x3FF,
    "bonus2_samus": 0x7,
    "bonus2_luigi": 0x3F,
    "bonus2_link": 0xFFF,
    "bonus2_yoshi": 0xFF,
    "bonus2_captain": 0xFFF,
    "bonus2_kirby": 0x3F,
    "bonus2_pikachu": 0xFF,
    "bonus2_purin": 0x1F,
    "bonus2_ness": 0x7F,
    # The VS venues (2026-10-03, P2-2p8): the lab census
    # (NDS_LAB_STAGE_BINDING_CENSUS) over 1,900 frames of a four-CPU match on
    # each, seen & ~moved, less the billboards and less every binding a
    # cross-matrix run reads: a rigid binding's composed matrix is never
    # built (the adapter skips it), and those runs' corners read it. That
    # second rule is why Dream Land's row above stops short of its census
    # (bindings 25-27 and 33-37 feed its five cross runs), and why Mushroom
    # Kingdom keeps 16-19. Hyrule's bindings 0 and 4, six of Saffron's eight
    # static ones and Sector Z's 10 stay live though they never move: up to
    # format 10 the stage GX program held a baked world for every run of a
    # rigid binding, and theirs did not fit. Only the per-run path reads
    # these masks now (format 11 writes every world once, at the load).
    "castle": 0xC39,
    "sector": 0x60,
    "jungle": 0x2139C383,
    "zebes": 0x10088FD,
    "hyrule": 0x7FEE,
    "yamabuki": 0x10100,
    "inishie": 0xC0CF57,
}

#: DObj anim-joint tables the ground code attaches at RUNTIME, per stage:
#: (owner name, O2R resource key, file offset of the `AObjEvent32 *[]` table).
#:
#: These are the tables `gcAddAnimJointAll` binds to an owner's DObj tree, so
#: slot i addresses the i-th DObj of that owner in `gcGetTreeDObjNext` order --
#: the same owner-by-owner descriptor order `baked_stage_world_matrices` walks.
#: Their contents are NOT visible in a DObjDesc table, which is why the rigid
#: note above says the generator "cannot derive joint animation": before this
#: table it had nothing to derive it from.
#:
#: Saffron's gate: `grYamabukiGateAddAnimOpen`/`AddAnimClose`
#: (gryamabuki.c:126,132) apply `llGRYamabukiMapGateOpenAnimJoint` 0x9B0 and
#: `llGRYamabukiMapGateCloseAnimJoint` 0xA20 to the gate GObj built at
#: gryamabuki.c:246. Those `ll*` symbols are linker-absolute -- the symbol's
#: ADDRESS is the offset -- and they are offsets into StageYamabukiFile4
#: (MiscDataBank160), the file `GRYamabukiMap.map_nodes` points into at
#: +0x8A0 (264_GRYamabukiMap.c:83), not into GRYamabukiMap itself. Both tables
#: and every script they name lie inside file 160's 0xA90 payload.
_ANIMATED_JOINT_TABLES = {
    "yamabuki": (
        ("gate", "stage_actors", 0x09B0),
        ("gate", "stage_actors", 0x0A20),
    ),
}

#: Bindings whose world matrix a runtime joint animation MOVES, per stage.
#:
#: A binding in this mask must never receive the Task 51 baked constant world
#: matrix (`sNdsNativeStageBakedWorldMatrices`), because that constant is built
#: from the authored DObjDesc pose and cannot follow an AObj. The runtime
#: spends the mask through `camera_binding_mask`, whose only reader is the
#: Task 51 opt-out in nds_renderer_native_owners.c -- "compose this binding's
#: world live" is exactly what both halves of that mask mean.
#:
#: Pinned rather than computed at blob time because `build_stage_blob` has no
#: repo root to read the O2R payload from. `derive_animated_binding_mask`
#: reproduces each value from the actual payload and
#: scripts/stages/test_yamabuki_gate_animation.py fails if the two disagree,
#: so a pin cannot drift away from the source it claims to transcribe.
_ANIMATED_BINDING_MASKS = {
    "yamabuki": 0x000E0000,
}

# AObjEvent32 command word layout, identical to the runtime decoder in
# src/import/battleship_sys_objanim.c (ndsAObjEvent32PlanStream) and to
# aobjEvent32() in decomp/BattleShip-main/decomp/src/sys/objdef.h:287.
AOBJ_OPCODE_SHIFT = 25
AOBJ_OPCODE_MASK = 0x7F
AOBJ_FLAGS_SHIFT = 15
AOBJ_FLAGS_MASK = 0x03FF
AOBJ_EVENT_END = 0
AOBJ_EVENT_JUMP = 1
AOBJ_EVENT_SET_ANIM = 14
#: Opcodes whose `flags` field is a JOINT-TRACK mask (objdef.h:353-363, bits
#: RotX..ScaZ), i.e. commands that write the DObj's local transform. SetFlags
#: (15) and ANIM_CMD_16 carry a DObj flag VALUE in the same field and move
#: nothing, which is why Saffron's fourth gate joint is deliberately absent
#: from the mask above.
AOBJ_JOINT_TRACK_OPCODES = frozenset({3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 17})
#: SetValRateBlock/SetValRate carry a value AND a rate per set track bit.
AOBJ_DOUBLE_VALUE_OPCODES = frozenset({5, 6})
#: Branch opcodes consume one payload word that is the branch target pointer.
AOBJ_BRANCH_OPCODES = frozenset({AOBJ_EVENT_JUMP, AOBJ_EVENT_SET_ANIM})
AOBJ_MAX_COMMANDS = 256


def aobj_script_moves_joint(resource: "O2RResource", offset: int) -> bool:
    """Does this DObj anim-joint script write the DObj's local transform?

    Walks the command stream the way the runtime decoder does and reports
    whether any command carries a non-empty joint-track mask. A flags-only or
    wait-only script answers False: its DObj's world matrix is genuinely
    constant and may keep the baked-constant fast path.
    """
    payload = resource.payload
    cursor = int(offset)
    for _ in range(AOBJ_MAX_COMMANDS):
        if cursor < 0 or cursor + 4 > len(payload):
            raise falsify(
                f"anim-joint script at 0x{offset:X} runs past "
                f"{resource.spec.path}")
        word = struct.unpack_from(">I", payload, cursor)[0]
        opcode = (word >> AOBJ_OPCODE_SHIFT) & AOBJ_OPCODE_MASK
        flags = (word >> AOBJ_FLAGS_SHIFT) & AOBJ_FLAGS_MASK
        if opcode in AOBJ_JOINT_TRACK_OPCODES and flags != 0:
            return True
        if opcode == AOBJ_EVENT_END:
            return False
        if opcode in AOBJ_BRANCH_OPCODES:
            # A branch ends this stream; its target is a separate script the
            # caller resolves through the fixup table, and no stage joint
            # table uses one today.
            raise falsify(
                f"anim-joint script at 0x{offset:X} branches; "
                "branch following is not implemented")
        if opcode in AOBJ_JOINT_TRACK_OPCODES:
            words = bin(flags).count("1")
            if opcode in AOBJ_DOUBLE_VALUE_OPCODES:
                words *= 2
            if opcode == 13:  # SetInterp on a DObj carries one descriptor word
                words = 1
        else:
            words = 0
        cursor += 4 * (1 + words)
    raise falsify(f"anim-joint script at 0x{offset:X} has no End command")


def derive_animated_binding_mask(
    resources: dict[str, "O2RResource"],
    packet: Packet,
    stage: str | object = "dreamland",
) -> int:
    """Bindings moved by a runtime joint animation, read from the O2R payload.

    The pinned `_ANIMATED_BINDING_MASKS` entry must equal this; the host test
    is what holds the two together, because the blob builder cannot reach the
    payload. Returns 0 for a stage that declares no runtime joint tables.
    """
    desc = _resolve_stage(stage)
    tables = _ANIMATED_JOINT_TABLES.get(desc.name, ())
    if not tables:
        return 0
    owners = {owner.name: owner for owner in _owner_specs_from_descriptor(desc)}
    segments = {segment.owner: segment for segment in packet.segments}
    moved: set[int] = set()
    for owner_name, resource_name, table_offset in tables:
        owner = owners.get(owner_name)
        if owner is None:
            raise falsify(
                f"{desc.name}: animated joint table names unknown owner "
                f"{owner_name!r}")
        segment = segments.get(owner.owner)
        if segment is None:
            raise falsify(
                f"{desc.name}: owner {owner_name!r} has no packet segment")
        resource = resources[resource_name]
        # gcAddAnimJointAll walks the GObj's DObj tree and stops at its end, so
        # the table is only ever read for as many slots as the owner has live
        # DObjs -- descriptor_count minus the sentinel.
        for slot in range(owner.descriptor_count - 1):
            ref = resource.pointer_at(table_offset + slot * 4)
            if ref is None:
                continue
            if not aobj_script_moves_joint(resource, ref.offset):
                continue
            dobj_index = segment.first_dobj + slot
            if dobj_index >= len(packet.dobjs):
                raise falsify(
                    f"{desc.name}: joint slot {slot} of {owner_name!r} has no "
                    "DObj")
            moved.add(dobj_index)
    # A moved DObj drags its whole subtree: a child that carries no script of
    # its own still leaves its authored pose once an ancestor does, so its
    # binding cannot keep a baked constant either.
    mask = 0
    for index, dobj in enumerate(packet.dobjs):
        if dobj.binding_index == INVALID_U16:
            continue
        cursor = index
        for _ in range(len(packet.dobjs) + 1):
            if cursor in moved:
                mask |= 1 << dobj.binding_index
                break
            cursor = packet.dobjs[cursor].parent_index
            if cursor == INVALID_U16:
                break
    return mask


def blob_gkind(stage: str | object) -> int:
    name = stage if isinstance(stage, str) else getattr(stage, "name", "dreamland")
    return int(_BLOB_GKIND.get(name, 0xFF))


def blob_rigid_mask(stage: str | object) -> int:
    name = stage if isinstance(stage, str) else getattr(stage, "name", "dreamland")
    return int(_BLOB_RIGID_MASKS.get(name, 0))


def blob_animated_mask(stage: str | object) -> int:
    """Pinned `_ANIMATED_BINDING_MASKS` entry for this stage."""
    name = stage if isinstance(stage, str) else getattr(stage, "name", "dreamland")
    return int(_ANIMATED_BINDING_MASKS.get(name, 0))


def blob_camera_mask(packet: Packet) -> int:
    """Bindings whose DObj carries source transform flag 2, 4 or 8.

    Same derivation as check_nds_native_stage.verify_camera_binding_contract;
    the blob stores the value so the C loader needs no DObj walk.
    """
    mask = 0
    mapping = (enumerate(packet.binding_dobjs) if packet.binding_dobjs else
               ((dobj.binding_index, index)
                for index, dobj in enumerate(packet.dobjs)
                if dobj.binding_index != INVALID_U16))
    for binding_index, dobj_index in mapping:
        if packet.dobjs[dobj_index].transform_flags in (2, 4, 8):
            mask |= 1 << binding_index
    return mask


def blob_live_world_mask(packet: Packet, stage: str | object = "dreamland") -> int:
    """Bindings the runtime must compose live instead of replaying a constant.

    Two disjoint reasons, one field: a camera-relative matrix shape (flags
    2/4/8), and a DObj a runtime joint animation moves. The runtime reads this
    as `camera_binding_mask`, whose sole consumer is the Task 51 baked-world
    opt-out in nds_renderer_native_owners.c, so widening it here is exactly
    "do not substitute the authored pose for this binding".
    """
    return blob_camera_mask(packet) | blob_animated_mask(stage)


def _blob_counts(packet: Packet, stage: str | object) -> dict[str, int]:
    desc = _resolve_stage(stage)
    ec = desc.expected_counts
    census = tuple(ec["submit_classes"])
    counts = {
        "asset": len(packet.assets),
        "segment": len(packet.segments),
        "dobj": len(packet.dobjs),
        "binding": len(packet.bindings),
        "run": len(packet.runs),
        "epoch": len(packet.epochs),
        "material": len(packet.materials),
        "policy": len(packet.policies),
        "delta": len(packet.state_deltas),
        "sequence": len(packet.state_sequence),
        "span": len(packet.state_spans),
        "dense": len(packet.vertices),
        "corner": len(packet.corners),
        "triangle": len(packet.corners) // 3,
        "source_command": packet.source_command_count,
        "source_vertex": sum(row.source_vertex_count for row in packet.bindings),
        "vertex_command": packet.vertex_command_count,
        "triangle_command": packet.triangle_command_count,
        "baked": len(packet.baked_world_matrices),
        "raw": int(census[0]),
        "no_z": int(census[1]),
        "range": int(census[2]),
        "cross_runs": int(ec["cross_runs"]),
        "cross_tris": int(ec["cross_tris"]),
        "cross_corners": int(ec["cross_corners"]),
    }
    for key, value in counts.items():
        if not 0 <= value <= 0xFFFF:
            raise falsify(f"blob count {key}={value} exceeds the u16 header field")
    return counts


def _pack_blob_table(packet: Packet, key: str) -> bytes:
    if key == "assets":
        return b"".join(struct.pack("<IIII", a.asset_id, a.payload_size,
                                    a.payload_checksum, a.flags)
                        for a in packet.assets)
    if key == "segments":
        return b"".join(struct.pack("<HBBBBBBHBB", s.first_dobj, s.dobj_count,
                                    s.owner, s.link, s.first_binding,
                                    s.binding_count, s.initial_geometry,
                                    s.first_run, s.run_count, 0)
                        for s in packet.segments)
    if key == "dobjs":
        return b"".join(struct.pack("<IHHHBB", d.source_checksum,
                                    d.parent_index, d.binding_index,
                                    d.transform_flags, d.owner, d.depth)
                        for d in packet.dobjs)
    if key == "bindings":
        return b"".join(struct.pack(BINDING_ROW_FORMAT, b.root_offset,
                                    b.traversal_checksum, b.first_vertex,
                                    b.first_run, b.first_epoch,
                                    b.source_command_count,
                                    b.source_vertex_count, b.triangle_count,
                                    b.vertex_command_count,
                                    b.triangle_command_count,
                                    b.run_count, b.texture_epoch_count,
                                    b.asset_index, b.material_event, 0)
                        for b in packet.bindings)
    if key == "runs":
        return b"".join(struct.pack("<HBBBBBB", r.first_corner,
                                    r.triangle_count, r.binding_index,
                                    r.texture_epoch, r.submit_class,
                                    r.state_policy, r.flags)
                        for r in packet.runs)
    if key == "vertices":
        out = bytearray()
        for v in packet.vertices:
            packed = v.cache_slot | (stage_vertex_coordinate_shift(v) << 5)
            out += struct.pack("<hhhhhBBI", v.x, v.y, v.z, v.s, v.t,
                               v.matrix_binding, packed, v.rgba)
        return bytes(out)
    if key == "corners":
        return b"".join(struct.pack("<H", c) for c in packet.corners)
    if key == "epochs":
        return b"".join(struct.pack("<IBBBB", e.source_command_offset,
                                    e.asset_index, e.policy_index,
                                    e.material_event, e.flags)
                        for e in packet.epochs)
    if key == "materials":
        return b"".join(struct.pack("<IHBBBBH", m.mobj_offset,
                                    m.binding_index, m.asset_index,
                                    m.material_slot, m.segment_index,
                                    m.source_command_count, m.flags)
                        for m in packet.materials)
    if key == "policies":
        return b"".join(struct.pack("<7I", p.state_hash, p.texture_hash,
                                    p.combine_w0, p.combine_w1, p.othermode_h,
                                    p.othermode_l, p.geometry_mode)
                        for p in packet.policies)
    if key == "state_deltas":
        return b"".join(struct.pack("<IIBBBB", d.w0, d.w1, d.effect,
                                    d.asset_index, d.material_event,
                                    d.material_command)
                        for d in packet.state_deltas)
    if key == "state_sequence":
        return bytes(packet.state_sequence)
    if key == "state_spans":
        return b"".join(struct.pack("<HBB", s.first_state, s.state_count,
                                    s.sync_count)
                        for s in packet.state_spans)
    if key == "baked_world_matrices":
        return b"".join(struct.pack("<16i", *m)
                        for m in packet.baked_world_matrices)
    if key == "binding_dobjs":
        return b"".join(struct.pack("<H", i) for i in packet.binding_dobjs)
    if key == "binding_heads":
        return bytes(packet.binding_heads)
    raise falsify(f"unknown blob table {key}")


def _blob_table_len(packet: Packet, key: str) -> int:
    if key in ("binding_dobjs", "binding_heads"):
        return len(packet.binding_dobjs if key == "binding_dobjs"
                   else packet.binding_heads)
    if key == "state_sequence":
        return len(packet.state_sequence)
    if key == "corners":
        return len(packet.corners)
    if key == "baked_world_matrices":
        return len(packet.baked_world_matrices)
    field = {"assets": "assets", "segments": "segments", "dobjs": "dobjs",
             "bindings": "bindings", "runs": "runs", "vertices": "vertices",
             "epochs": "epochs", "materials": "materials",
             "policies": "policies",
             "state_deltas": "state_deltas",
             "state_spans": "state_spans"}[key]
    return len(getattr(packet, field))


def build_stage_blob(packet: Packet, stage: str | object = "dreamland") -> bytes:
    """Pack one relocatable stage blob from the generate() packet."""
    desc = _resolve_stage(stage)
    name = desc.name
    counts = _blob_counts(packet, desc)
    program = build_generated_segment0_program(packet, desc)
    rigid = blob_rigid_mask(name)
    camera = blob_live_world_mask(packet, desc)
    has_seg0 = 1 if program is not None else 0
    gkind = blob_gkind(name)
    dl_mask = int(packet.dl_link_owner_mask)
    body = bytearray()
    offsets: list[int] = []
    for key in _BLOB_TABLE_ORDER:
        raw = _pack_blob_table(packet, key)
        if not raw:
            offsets.append(NDS_STAGE_BLOB_ABSENT)
            continue
        while len(body) % 4:
            body.append(0)
        offsets.append(len(body))
        body += raw
    body_bytes = bytes(body)
    fnv = fnv1a_bytes(body_bytes)
    header = struct.pack(
        _BLOB_HEADER_STRUCT,
        NDS_STAGE_BLOB_MAGIC,
        NDS_STAGE_BLOB_ABI,
        NDS_STAGE_BLOB_HEADER_LEN,
        packet.slab_bytes(),
        len(body_bytes),
        fnv,
        *(counts[key] for key in _BLOB_COUNT_KEYS),
        rigid,
        camera,
        has_seg0,
        gkind,
        0,
        dl_mask,
        *offsets,
        0,
    )
    assert len(header) == NDS_STAGE_BLOB_HEADER_LEN, len(header)
    return header + body_bytes


def parse_stage_blob(data: bytes) -> tuple[dict, Packet]:
    """Parse a blob back into its header scalars and Packet.

    Raises Falsifier on any structural mismatch (magic, abi, lengths, hash).
    """
    if len(data) < NDS_STAGE_BLOB_HEADER_LEN:
        raise falsify("stage blob is shorter than its header")
    fields = struct.unpack_from(_BLOB_HEADER_STRUCT, data, 0)
    (magic, abi, header_len, slab_bytes, body_len, fnv,
     *rest) = fields
    counts = dict(zip(_BLOB_COUNT_KEYS, rest[:25]))
    rigid, camera, has_seg0, gkind, _reserved, dl_mask = rest[25:31]
    offsets = rest[31:47]
    _tail_reserved = rest[47]
    if magic != NDS_STAGE_BLOB_MAGIC:
        raise falsify("stage blob magic mismatch")
    if abi != NDS_STAGE_BLOB_ABI:
        raise falsify(f"stage blob abi {abi} != {NDS_STAGE_BLOB_ABI}")
    if header_len != NDS_STAGE_BLOB_HEADER_LEN:
        raise falsify("stage blob header length mismatch")
    if len(data) != NDS_STAGE_BLOB_HEADER_LEN + body_len:
        raise falsify("stage blob body length mismatch")
    body = data[NDS_STAGE_BLOB_HEADER_LEN:]
    if fnv1a_bytes(body) != fnv:
        raise falsify("stage blob FNV mismatch")

    def table_len(index: int) -> int:
        key = _BLOB_TABLE_ORDER[index]
        if key == "binding_dobjs":
            return counts["binding"] * 2 if dl_mask else 0
        if key == "binding_heads":
            return counts["binding"] if dl_mask else 0
        sizes = {"assets": 16, "segments": 12, "dobjs": 12,
                 "bindings": 28, "runs": 8, "vertices": 16, "corners": 2,
                 "epochs": 8, "materials": 12, "policies": 28,
                 "state_deltas": 12, "state_sequence": 1, "state_spans": 4,
                 "baked_world_matrices": 64}
        count_key = {"assets": "asset", "segments": "segment",
                     "dobjs": "dobj", "bindings": "binding", "runs": "run",
                     "vertices": "dense", "corners": "corner",
                     "epochs": "epoch", "materials": "material",
                     "policies": "policy", "state_deltas": "delta",
                     "state_sequence": "sequence", "state_spans": "span",
                     "baked_world_matrices": "baked"}[key]
        return counts[count_key] * sizes[key]

    def table(index: int) -> bytes:
        offset = offsets[index]
        want = table_len(index)
        if offset == NDS_STAGE_BLOB_ABSENT:
            if want:
                raise falsify(
                    f"stage blob table {_BLOB_TABLE_ORDER[index]} "
                    "marked absent but counted present")
            return b""
        if offset + want > len(body):
            raise falsify(
                f"stage blob table {_BLOB_TABLE_ORDER[index]} overruns")
        return body[offset:offset + want]

    def rows(index: int, fmt: str) -> list[tuple]:
        raw = table(index)
        size = struct.calcsize(fmt)
        if len(raw) % size:
            raise falsify(f"stage blob table {_BLOB_TABLE_ORDER[index]} is ragged")
        return [row for row in struct.iter_unpack(fmt, raw)]

    assets = tuple(StageAsset(*r) for r in rows(0, "<IIII"))
    segments = tuple(StageSegment(r[0], r[1], r[2], r[3], r[4], r[5], r[6],
                                  r[7], r[8])
                     for r in rows(1, "<HBBBBBBHBB"))
    dobjs = tuple(StageDObj(*r) for r in rows(2, "<IHHHBB"))
    bindings = tuple(
        StageBinding(root_offset=r[0], traversal_checksum=r[1], first_vertex=r[2],
                     first_run=r[3], first_epoch=r[4], source_command_count=r[5],
                     source_vertex_count=r[6], triangle_count=r[7],
                     vertex_command_count=r[8], triangle_command_count=r[9],
                     run_count=r[10], texture_epoch_count=r[11],
                     asset_index=r[12], material_event=r[13])
        for r in rows(3, BINDING_ROW_FORMAT))
    runs = tuple(StageRun(*r) for r in rows(4, "<HBBBBBB"))
    vertices = tuple(
        DenseVertex(r[0], r[1], r[2], r[3], r[4], r[5], r[6] & 0x1F, r[7])
        for r in rows(5, "<hhhhhBBI"))
    packed_bytes = [r[6] for r in rows(5, "<hhhhhBBI")]
    corners = tuple(r[0] for r in rows(6, "<H"))
    epochs = tuple(TextureEpoch(*r) for r in rows(7, "<IBBBB"))
    materials = tuple(MaterialEvent(*r, opcodes=()) for r in rows(8, "<IHBBBBH"))
    policies = tuple(StatePolicy(*r) for r in rows(9, "<7I"))
    state_deltas = tuple(StateDelta(*r) for r in rows(10, "<IIBBBB"))
    sequence = tuple(table(11))
    state_spans = tuple(StateSpan(*r) for r in rows(12, "<HBB"))
    baked = tuple(tuple(r) for r in rows(13, "<16i"))
    binding_dobjs = tuple(r[0] for r in rows(14, "<H"))
    binding_heads = tuple(table(15))
    header = {
        "slab_bytes": slab_bytes, "body_bytes": body_len, "fnv": fnv,
        "counts": counts, "rigid_mask": rigid, "camera_mask": camera,
        "has_generated_segment0": has_seg0, "gkind": gkind,
        "dl_link_owner_mask": dl_mask, "packed_cache_bytes": packed_bytes,
    }
    packet = Packet(
        assets, segments, dobjs, bindings, runs, vertices, corners, epochs,
        materials, policies, state_deltas, sequence, state_spans,
        counts["source_command"], counts["vertex_command"],
        counts["triangle_command"], baked,
        binding_dobjs, binding_heads, dl_mask,
    )
    return header, packet


def verify_blob_roundtrip(packet: Packet, stage: str | object = "dreamland"
                          ) -> tuple[int, int]:
    """Build the blob from generate()'s packet, parse it back, compare all.

    Returns (byte count, FNV). Raises Falsifier on any drift.
    """
    desc = _resolve_stage(stage)
    blob = build_stage_blob(packet, desc)
    header, parsed = parse_stage_blob(blob)
    require_blob = falsify
    if parsed.assets != packet.assets:
        raise require_blob("blob roundtrip: assets differ")
    if parsed.segments != packet.segments:
        raise require_blob("blob roundtrip: segments differ")
    if parsed.dobjs != packet.dobjs:
        raise require_blob("blob roundtrip: dobjs differ")
    if parsed.bindings != packet.bindings:
        raise require_blob("blob roundtrip: bindings differ")
    if parsed.runs != packet.runs:
        raise require_blob("blob roundtrip: runs differ")
    if len(parsed.vertices) != len(packet.vertices):
        raise require_blob("blob roundtrip: vertex count differs")
    for index, (have, want) in enumerate(zip(parsed.vertices, packet.vertices)):
        packed = (want.cache_slot | (stage_vertex_coordinate_shift(want) << 5))
        if (have.x, have.y, have.z, have.s, have.t, have.matrix_binding,
                have.cache_slot, have.rgba) != (
                want.x, want.y, want.z, want.s, want.t,
                want.matrix_binding, want.cache_slot, want.rgba):
            raise require_blob(f"blob roundtrip: vertex {index} differs")
        if header["packed_cache_bytes"][index] != packed:
            raise require_blob(f"blob roundtrip: vertex {index} pack differs")
    if parsed.corners != packet.corners:
        raise require_blob("blob roundtrip: corners differ")
    if parsed.epochs != packet.epochs:
        raise require_blob("blob roundtrip: epochs differ")
    if tuple((m.mobj_offset, m.binding_index, m.asset_index,
              m.material_slot, m.segment_index, m.source_command_count,
              m.flags) for m in parsed.materials) != tuple(
            (m.mobj_offset, m.binding_index, m.asset_index,
             m.material_slot, m.segment_index, m.source_command_count,
             m.flags) for m in packet.materials):
        raise require_blob("blob roundtrip: materials differ")
    if parsed.policies != packet.policies:
        raise require_blob("blob roundtrip: policies differ")
    if parsed.state_deltas != packet.state_deltas:
        raise require_blob("blob roundtrip: state deltas differ")
    if parsed.state_sequence != packet.state_sequence:
        raise require_blob("blob roundtrip: state sequence differs")
    if parsed.state_spans != packet.state_spans:
        raise require_blob("blob roundtrip: state spans differ")
    if parsed.baked_world_matrices != packet.baked_world_matrices:
        raise require_blob("blob roundtrip: baked matrices differ")
    if parsed.binding_dobjs != packet.binding_dobjs:
        raise require_blob("blob roundtrip: binding dobjs differ")
    if parsed.binding_heads != packet.binding_heads:
        raise require_blob("blob roundtrip: binding heads differ")
    if header["slab_bytes"] != packet.slab_bytes():
        raise require_blob("blob roundtrip: slab byte count differs")
    if header["camera_mask"] != blob_live_world_mask(packet, desc):
        raise require_blob("blob roundtrip: camera mask differs")
    if header["dl_link_owner_mask"] != int(packet.dl_link_owner_mask):
        raise require_blob("blob roundtrip: DLLink mask differs")
    counts = _blob_counts(packet, desc)
    if header["counts"] != counts:
        raise require_blob("blob roundtrip: header counts differ")
    return len(blob), header["fnv"]


def default_blob_output_for_stage(stage_name: str) -> Path:
    """NitroFS-staged relocatable blob path per stage."""
    return Path(f"build/stages/native_stage_{stage_name}.bin")


def blob_nitrofs_path(stage_name: str) -> str:
    return f"nitro:/stages/native_stage_{stage_name}.bin"


def strip_c_non_code(source: str) -> str:
    """Blank comments and literals while preserving source offsets."""

    result = list(source)
    index = 0
    state = "code"
    while index < len(source):
        char = source[index]
        following = source[index + 1] if index + 1 < len(source) else ""
        if state == "code":
            if char == "/" and following == "/":
                result[index] = result[index + 1] = " "
                index += 2
                state = "line"
                continue
            if char == "/" and following == "*":
                result[index] = result[index + 1] = " "
                index += 2
                state = "block"
                continue
            if char in ('"', "'"):
                result[index] = " "
                index += 1
                state = "string" if char == '"' else "character"
                continue
        elif state == "line":
            if char == "\n":
                state = "code"
            else:
                result[index] = " "
            index += 1
            continue
        elif state == "block":
            result[index] = " "
            if char == "*" and following == "/":
                result[index + 1] = " "
                index += 2
                state = "code"
                continue
            index += 1
            continue
        else:
            result[index] = " "
            if char == "\\" and index + 1 < len(source):
                result[index + 1] = " "
                index += 2
                continue
            if ((state == "string" and char == '"') or
                    (state == "character" and char == "'")):
                state = "code"
            index += 1
            continue
        index += 1
    if state in ("block", "string", "character"):
        raise falsify(f"unterminated C {state}")
    return "".join(result)


def named_c_closure(source: str, name: str) -> str:
    """Return one top-level named C function with brace-balanced bounds.

    The leading return type and attributes are OPTIONAL on the definition's
    line. A definition written as

        static sb32 __attribute__((noinline, cold, optimize("Os")))
        ndsRendererAdapterPrepareNativeOwnerHierarchy(

    puts the name at column 0 on its own line, which the original
    `^ident...name(` pattern could not match -- it demanded a word boundary
    before the name and there is none inside an identifier that starts the
    line. Six functions took that shape during the cycle-110 cold-outlining
    work and `build.ps1` then failed closed on the one the manifest names,
    so a clean checkout could not generate the fighter IR at all. A bare
    `name(` at line start is safe to admit: the loop below already rejects any
    match whose next `;` precedes its next `{`, which is every call site.
    """

    code = strip_c_non_code(source)
    pattern = re.compile(
        rf"(?m)^(?:[A-Za-z_][^\n;{{}}]*\b)?{re.escape(name)}\s*\("
    )
    for match in pattern.finditer(code):
        open_brace = code.find("{", match.end())
        semicolon = code.find(";", match.end())
        if open_brace < 0 or (semicolon >= 0 and semicolon < open_brace):
            continue
        depth = 0
        for index in range(open_brace, len(code)):
            if code[index] == "{":
                depth += 1
            elif code[index] == "}":
                depth -= 1
                if depth == 0:
                    return code[open_brace:index + 1]
        raise falsify(f"{name}: unbalanced function braces")
    raise falsify(f"named source closure is absent: {name}")


def observed_arrow_fields(closure: str, tracked_bases: Sequence[str]) -> set[str]:
    tracked = set(tracked_bases)
    observed_bases = set()
    fields = set()
    for match in re.finditer(
        r"\b([A-Za-z_]\w*)\s*->\s*"
        r"([A-Za-z_]\w*(?:\s*\.\s*[A-Za-z_]\w*)*)",
        closure,
    ):
        observed_bases.add(match.group(1))
        fields.add(
            f"{match.group(1)}."
            + re.sub(r"\s+", "", match.group(2))
        )
    missing_bases = sorted(tracked - observed_bases)
    if missing_bases:
        raise falsify(f"tracked pointer bases are no longer read {missing_bases}")
    return fields


def observed_static_fields(
    closure: str, tracked_bases: Sequence[str]
) -> set[str]:
    fields = set()
    missing_bases = []
    for base in tracked_bases:
        matches = re.findall(
            rf"\b{re.escape(base)}\s*(?:\[[^\]]+\]\s*)?\.\s*"
            r"([A-Za-z_]\w*)",
            closure,
        )
        if not matches:
            missing_bases.append(base)
        fields.update(f"{base}.{field}" for field in matches)
    if missing_bases:
        raise falsify(
            f"tracked static bases are no longer read {sorted(missing_bases)}"
        )
    return fields


def validate_observed_field_policy(
    policy: dict[str, str], observed: set[str], context: str
) -> None:
    invalid = sorted(set(policy.values()) - set(FIELD_CLASSES))
    if invalid:
        raise falsify(f"{context}: invalid field classifications {invalid}")
    unclassified = sorted(observed - set(policy))
    if unclassified:
        raise falsify(f"{context}: unclassified reads {unclassified}")
    missing = sorted(set(policy) - observed)
    if missing:
        raise falsify(f"{context}: classified fields are no longer read {missing}")


def read_source_closure_unit(repo_root: Path, path: str) -> str:
    """Read the source text that the named-closure manifest reasons about.

    Several large port translation units are intentionally assembled from local
    implementation slices.  SOURCE_CLOSURE_POLICIES keeps the compiled wrapper
    path, so expand its direct local `.c` includes in source order.  This mirrors
    the compiler's textual ownership well enough for named-closure inspection
    without pretending to be a C preprocessor.
    """
    source_path = repo_root / path
    source = source_path.read_text(encoding="utf-8")
    pieces: list[str] = []
    for line in source.splitlines():
        match = re.fullmatch(r'#include\s+"([^"]+\.c)"', line.strip())
        if match is None:
            pieces.append(line)
            continue
        include_path = source_path.parent / match.group(1)
        if not include_path.is_file():
            raise falsify(
                f"renderer implementation include is absent: {match.group(1)}"
            )
        pieces.append(include_path.read_text(encoding="utf-8"))
    return "\n".join(pieces)


def build_consumed_closure_rows(
    repo_root: Path,
    specs: Sequence[dict[str, object]],
    source_cache: dict[str, str],
) -> list[dict[str, object]]:
    closures = []
    for spec in specs:
        path = str(spec["path"])
        if path not in source_cache:
            source_cache[path] = read_source_closure_unit(repo_root, path)
        name = str(spec["closure"])
        policy = dict(spec["fields"])
        observed = observed_arrow_fields(
            named_c_closure(source_cache[path], name),
            tuple(spec["tracked_bases"]),
        )
        validate_observed_field_policy(policy, observed, f"{path}:{name}")
        static_policy = dict(spec.get("static_fields", {}))
        observed_static = observed_static_fields(
            named_c_closure(source_cache[path], name),
            tuple(spec.get("tracked_static_bases", ())),
        )
        validate_observed_field_policy(
            static_policy, observed_static, f"{path}:{name}:static"
        )
        overlap = set(policy) & set(static_policy)
        if overlap:
            raise falsify(f"{path}:{name}: duplicate field policy {sorted(overlap)}")
        policy.update(static_policy)
        observed.update(observed_static)
        closures.append(
            {
                "path": path,
                "closure": name,
                "fields": [
                    {"access": field, "classification": policy[field]}
                    for field in sorted(observed)
                ],
            }
        )
    return closures


def build_consumed_fields_manifest(
    repo_root: Path, stage: str | object = "dreamland"
) -> dict[str, object]:
    desc = _resolve_stage(stage)
    source_cache: dict[str, str] = {}
    closures = build_consumed_closure_rows(
        repo_root, SOURCE_CLOSURE_POLICIES, source_cache
    )
    segment0_closures = build_consumed_closure_rows(
        repo_root, SEGMENT0_GENERATED_CLOSURE_POLICIES, source_cache
    )
    segment0 = build_generated_segment0_program(generate(repo_root, desc), desc).certificate

    return {
        "schema": "smash64ds.m3-consumed-fields.v1",
        "generated_by": "scripts/generate_nds_native_stage.py",
        "allowed_classifications": list(FIELD_CLASSES),
        "source_closures": closures,
        "segment0_generated_closures": segment0_closures,
        "generated_runtime_fields": [
            {
                "record": record,
                "classification": FIELD_CLASS_IMMUTABLE,
                "fields": list(fields),
            }
            for record, fields in GENERATED_RUNTIME_FIELDS.items()
        ],
        "root_frame_fields": [
            {
                "fields": [
                    "asset_bases", "dobjs", "binding_display_lists",
                    "binding_world", "rigid_binding_mask",
                    "topology_generation", "topology_stamp",
                ],
                "classification": FIELD_CLASS_IMMUTABLE,
            },
            {
                "fields": [
                    "projection", "camera_modelview", "binding_composed"
                ],
                "classification": FIELD_CLASS_CAMERA,
            },
            {
                "fields": ["hidden_binding_mask", "materials", "config"],
                "classification": FIELD_CLASS_LIVE,
            },
        ],
        "transitive_inputs": [
            {
                "name": "camera_and_dobj_matrix_operands",
                "closures": [
                    "ndsRendererAdapterBuildCameraMatrices",
                    "ndsRendererAdapterBuildDObjXObjMatrix",
                    "ndsRendererAdapterBuildDObjLocalMatrix",
                    "ndsRendererAdapterMvpParentScaleX",
                    "ndsRendererAdapterMvpPerspectiveF",
                    "ndsRendererAdapterMvpMod1Q",
                    "ndsRendererAdapterApplyMvpRecalc",
                    "ndsRendererAdapterPrepareNativeStageMatrices",
                    "ndsRendererAdapterPrepareNativeStageBindingMatrix",
                ],
                "disposition": (
                    "recompute the live camera and dynamic DObj operands every "
                    "frame; retain only generation-bound rigid world matrices"
                ),
            },
            {
                "name": "material_color_alpha_texture_and_resolver_state",
                "closures": [
                    "ndsRendererAdapterMaterialFlags",
                    "ndsRendererAdapterMaterialLoadBlock",
                    "ndsRendererAdapterMaterialTextureState",
                    "ndsRendererAdapterBuildNativeMaterialSnapshot",
                    "ndsRendererNativeApplyMaterial",
                    "ndsRendererNativeStageApplyStateSpan",
                    "ndsRendererNativeStagePolicyMatches",
                    "ndsRendererNativeStagePrepareRun",
                    "ndsRendererHardwareResolveOrBindTexture",
                    "ndsRendererHardwareColorSource",
                    "ndsRendererHardwareAlphaUsesVertex",
                    "ndsRendererHardwareUseMaterialColor",
                    "ndsRendererHardwareUseVertexColor",
                    "ndsRendererHardwareAlpha",
                    "ndsRendererHardwarePolyFmt",
                    "ndsRendererHardwareUseTexture",
                    "ndsRendererHardwareTextureImplicitStateOn",
                    "ndsRendererActiveTextureTile",
                    "ndsRendererHardwareTextureFilterOffsetForSourceFrame",
                    "ndsRendererStageTextureSiteRemember",
                    "ndsRendererInitTraversalState",
                    "ndsRendererResolveDataPointer",
                ],
                "disposition": (
                    "retain the current exact state, texture resolver, color, "
                    "alpha, and configuration helpers in Task 26"
                ),
            },
            {
                "name": "visibility_phase_and_callback_restoration",
                "closures": [
                    "ndsRendererAdapterBuildNativeStageTopologyStamp",
                    "ndsRendererPrepareNativeStageOwner",
                    "ndsRendererCommitNativeStageSegment",
                    "ndsRendererAdapterCommitNativeStageMaterials",
                    "ndsRendererAdapterCommitNativeStageDisplay",
                    "ndsRendererAdapterCommitLiveStageDisplay",
                    "ndsRendererAdapterFinishNativeStageOwner",
                ],
                "disposition": (
                    "validate before GX and preserve exact segment and "
                    "texture-ID restoration order"
                ),
            },
        ],
        "segment_order": [
            "layer0", "whispy_eyes", "whispy_mouth", "flowers_back",
            "layer1", "layer2", "flowers_front", "layer3",
        ],
        "material_snapshots": [
            {"slot": 0, "binding": 20, "required_flags": 1},
            {"slot": 1, "binding": 22, "required_flags": 1},
            {"slot": 2, "binding": 31, "required_flags": 107},
            {"slot": 3, "binding": 32, "required_flags": 107},
        ],
        "segment0_live_operand_order": [
            {
                "index": 0,
                "operand": "asset_bases[4]",
                "classification": FIELD_CLASS_IMMUTABLE,
                "disposition": "generation_validated_address_binding",
            },
            {
                "index": 1,
                "operand": "binding_composed[42]",
                "classification": FIELD_CLASS_CAMERA,
                "disposition": "recompute_and_bind_each_frame",
            },
            {
                "index": 2,
                "operand": "materials[4]",
                "classification": FIELD_CLASS_LIVE,
                "disposition": "rebuild_and_bind_each_frame",
            },
            {
                "index": 3,
                "operand": "config",
                "classification": FIELD_CLASS_LIVE,
                "disposition": "bind_current_exact_callbacks_and_limits",
            },
        ],
        "generated_segment0_program": {
            "admission": (
                "execute only after the existing generation/stamp topology "
                "admission has populated sNdsNativeStageValidationCache"
            ),
            "segment": 0,
            "dobjs": {
                "first": segment0.first_dobj,
                "count": segment0.dobj_count,
            },
            "bindings": {
                "first": segment0.first_binding,
                "count": segment0.binding_count,
            },
            "runs": {
                "first": segment0.first_run,
                "count": segment0.run_count,
            },
            "triangle_count": segment0.triangle_count,
            "texture_epochs": {
                "first": segment0.first_texture_epoch,
                "count": segment0.texture_epoch_count,
                "mask": "0x00000000003fffff",
            },
            "material_count": segment0.material_count,
            "final_tail_span": segment0.final_tail_span,
            "final_tail_state_sync": [4, 2],
            "prepared_dense_cache": {
                "source": "sNdsNativeStageValidationCache",
                "offset_indices": [
                    0, segment0.prepared_dense_offset_count - 1,
                ],
                "offset_count": segment0.prepared_dense_offset_count,
                "terminal": segment0.prepared_dense_count,
                "first_visit_count": segment0.prepared_dense_count,
                "order_checksum": f"0x{segment0.prepared_dense_checksum:08x}",
                "disposition": (
                    "reuse the Task-14 prepared_dense_offsets/indices; do not "
                    "emit a second schedule"
                ),
            },
            "retained_live_seams": [
                "ndsRendererHardwareResolveOrBindTexture and mutable texture residency",
                "per-frame composed-matrix transforms and near-plane classification",
                "one shared traversal/stats/epoch-mask transaction across all eight segments",
            ],
        },
        "admission_only": [
            "dobjs[57]", "binding_display_lists[42]", "projection",
            "topology_generation", "topology_stamp",
        ],
        "callback_commit_order": [
            {
                "segment": 1,
                "slots": [0],
                "outputs": ["MObj.texture_id_curr", "MObj.texture_id_next"],
            },
            {
                "segment": 2,
                "slots": [1],
                "outputs": ["MObj.texture_id_curr", "MObj.texture_id_next"],
            },
            {
                "segment": 5,
                "slots": [2, 3],
                "outputs": ["MObj.texture_id_curr", "MObj.texture_id_next"],
            },
        ],
        "invalidation_manifest": [
            "asset owner generation, loaded-file identity, data pointer, asset ID, size, or owner generation changes",
            "segment identity, link, callback, display-link order, or visibility flags change",
            "DObj parent/child/sibling, display list, MObj, flags, XObj count/kind, owner, depth, or binding changes",
            "binding display-list identity changes",
            "camera projection or any of 42 composed matrices changes: recompute every frame; never cache near-plane results",
            "any live MObj material, texture selector, color, alpha, scale, scroll, palette, or image input changes: rebuild all four snapshots",
            "callback segment/order mismatch: fail closed; never restore texture IDs at a different seam",
        ],
        "census_dimensions": {
            "segments": 8,
            "material_snapshots": 4,
            "windows": [
                "Countdown", "early",
                "Whispy Wait-to-Open/material-animation boundary",
                "Whispy steady/post-change", "late", "KO", "rebirth",
                "Time Up/Results",
            ],
        },
        "frame_lifetime": (
            "The adapter workspace owns generation-stable topology and asset "
            "pointers, rebuilds matrices and material snapshots before each "
            "synchronous preflight, remains resident through all eight "
            "interleaved commits, and restores captured texture IDs only at "
            "segments 1, 2, and 5."
        ),
        "segment0_overlap": {
            "consume": (
                "immutable generated control fields plus the ordered live "
                "operand block above"
            ),
            "retain_current": (
                "generation/stamp admission, all per-frame matrices and "
                "near-plane computation, exact material rebuild, callback "
                "restoration, and pre-GX fail-closed validation"
            ),
            "forbid": (
                "a second topology cache, cached camera/near results, a "
                "generic runtime scanner, or post-GX fallback"
            ),
        },
    }


def render_consumed_fields_manifest(
    repo_root: Path, stage: str | object = "dreamland"
) -> bytes:
    return (
        json.dumps(
            build_consumed_fields_manifest(repo_root, stage),
            indent=2,
            sort_keys=True,
        )
        + "\n"
    ).encode("utf-8")


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=_paths.REPO_ROOT,
        help="checkout containing the pinned BattleShip/O2R inputs",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help=f"generated include; default {DEFAULT_OUTPUT.as_posix()}",
    )
    parser.add_argument(
        "--manifest-output",
        type=Path,
        default=None,
        help=(
            "generated Task 23R consumed-field certificate; default "
            f"{DEFAULT_CONSUMED_FIELDS_OUTPUT.as_posix()}"
        ),
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="compare the existing include without writing it",
    )
    parser.add_argument(
        "--stage",
        default="dreamland",
        help="stage descriptor to generate; default dreamland",
    )
    parser.add_argument(
        "--emit-blob",
        action="store_true",
        help="also write the relocatable NitroFS stage blob for --stage",
    )
    parser.add_argument(
        "--blob-output",
        type=Path,
        default=None,
        help="blob output; default build/stages/native_stage_<stage>.bin",
    )
    return parser.parse_args(argv)


def default_output_for_stage(stage_name: str) -> Path:
    """Namespaced default include path per stage.

    Dream Land keeps its frozen path. A later stage emits beside it in
    ``src/nds/`` under its own namespaced file name; the C symbols inside are
    namespaced too (see ``namespace_include_lines``), so a second packet can
    neither collide with nor clobber the regression control.
    """
    if stage_name == "dreamland":
        return DEFAULT_OUTPUT
    return Path(f"src/nds/nds_native_stage_{stage_name}.generated.inc")


def main(argv: Sequence[str] | None = None) -> int:
    args = parse_args(argv)
    repo_root = args.repo_root.resolve()
    output = args.output or (repo_root / default_output_for_stage(args.stage))
    # The consumed-field manifest is Dream Land's Task 23R certificate: its
    # census windows, commit order and live-operand names are Dream Land
    # facts, not per-stage data. Later stages skip it until their runtime
    # owner mints their own.
    manifest_output: Path | None = args.manifest_output or (
        (repo_root / DEFAULT_CONSUMED_FIELDS_OUTPUT)
        if args.stage == "dreamland"
        else None
    )
    if not output.is_absolute():
        output = repo_root / output
    if manifest_output is not None and not manifest_output.is_absolute():
        manifest_output = repo_root / manifest_output
    try:
        desc = _resolve_stage(args.stage)
        packet = generate(repo_root, desc)
        segment0_program = build_generated_segment0_program(packet, desc)
        rendered = render_include(packet, desc)
        rendered_manifest: bytes | None = None
        manifest: dict = {"source_closures": [], "segment0_generated_closures": []}
        if manifest_output is not None:
            rendered_manifest = render_consumed_fields_manifest(repo_root, desc)
            manifest = json.loads(rendered_manifest)
        rendered_hash = sha256(rendered)
        if (
            desc.include_sha != "TO_BE_FILLED"
            and rendered_hash != desc.include_sha
        ):
            raise falsify(
                f"generated include SHA256 {rendered_hash} != "
                f"{desc.include_sha}"
            )
        if args.check:
            if not output.is_file():
                raise falsify(f"generated include is absent: {output}")
            if output.read_bytes() != rendered:
                raise falsify(f"generated include is stale: {output}")
            if manifest_output is not None:
                if not manifest_output.is_file():
                    raise falsify(
                        f"consumed-field manifest is absent: {manifest_output}"
                    )
                if (
                    rendered_manifest is not None
                    and manifest_output.read_bytes() != rendered_manifest
                ):
                    raise falsify(
                        f"consumed-field manifest is stale: {manifest_output}"
                    )
        else:
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_bytes(rendered)
            if manifest_output is not None and rendered_manifest is not None:
                manifest_output.parent.mkdir(parents=True, exist_ok=True)
                manifest_output.write_bytes(rendered_manifest)
    except (Falsifier, OSError, struct.error, UnicodeError, ValueError) as exc:
        print(f"M3_NATIVE_STAGE_GENERATION_FAIL: {exc}", file=sys.stderr)
        return 1
    program_runs = len(segment0_program.runs) if segment0_program is not None else 0
    program_bytes = segment0_program.footprint_bytes() if segment0_program is not None else 0
    if args.emit_blob:
        blob = build_stage_blob(packet, desc)
        blob_output = args.blob_output or (repo_root / default_blob_output_for_stage(args.stage))
        if not blob_output.is_absolute():
            blob_output = repo_root / blob_output
        blob_output.parent.mkdir(parents=True, exist_ok=True)
        blob_output.write_bytes(blob)
        blob_fnv = fnv1a_bytes(blob[NDS_STAGE_BLOB_HEADER_LEN:])
        print(
            "M3_NATIVE_STAGE_BLOB_OK "
            f"stage={desc.name} bytes={len(blob)} "
            f"fnv=0x{blob_fnv:08x} path={blob_output}"
        )
    print(
        "M3_NATIVE_STAGE_GENERATION_OK "
        f"callbacks={len(packet.segments)} dobjs={len(packet.dobjs)} "
        f"bindings={len(packet.bindings)} commands={packet.source_command_count} "
        f"source_vertices={sum(row.source_vertex_count for row in packet.bindings)} "
        f"dense_vertices={len(packet.vertices)} runs={len(packet.runs)} "
        f"epochs={len(packet.epochs)} triangles={len(packet.corners) // 3} "
        f"policies={len(packet.policies)} state_deltas={len(packet.state_deltas)} "
        f"state_events={len(packet.state_sequence)} "
        f"state_spans={len(packet.state_spans)} slab_bytes={packet.slab_bytes()} "
        f"segment0_program_runs={program_runs} "
        f"segment0_program_bytes={program_bytes} "
        f"total_const_max_bytes={packet.slab_bytes() + program_bytes} "
        f"manifest_fields={sum(len(row['fields']) for row in manifest['source_closures'])} "
        f"segment0_manifest_fields={sum(len(row['fields']) for row in manifest['segment0_generated_closures'])} "
        f"sha256={rendered_hash}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
