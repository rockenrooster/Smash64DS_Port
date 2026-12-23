#!/usr/bin/env python3
"""P4 character-select preview pack: a donor fighter's FPC1 pack.

The original cast's packs (scripts/fighters/generate_preview_core_packs.py)
are compiled from decomp metadata. A donor has only its main and model
files, so this builds the same container from their bytes and relocation
chains: Main is copied whole; Model keeps every byte except geometry -- the
display lists reachable from both JointTrees, the model parts and the access
part, and the vertices they load -- because the native owner image draws the
fighter. Each pointer to a pruned display list becomes a root cell (ENDDL plus
its original offset, the identity the native owner looks up), a pointer to
another file becomes NULL (the motion file and the parent's special and
shield files: nothing on the character select reads them through Main), and
any other pointer into pruned bytes is a failure.

A donor joint whose list is only G_ENDDL (its geometry rides in a
neighbouring joint's list; Falco's joints 11 and 29) has no owner root. Its
cell keeps the source bytes, ENDDL plus 0, which is what the fighter display
contract skips for a P4 fighter (ndsFighterDisplayContractSelectDL); every
other cell carries a nonzero original offset.

The same pack loads a content's fighters in a match (S15), so it also prunes
every alternate model part (part 1 up: the native owner image draws the ones
it carries, and any other declines the native draw with or without its
source list), and writes the battle manifest
beside it (<kind>.ext, reloc_preview_pack.c's BEX1 rows): each Main pointer
left NULL as (slot, file, offset), which the match restores once those files
are loaded. No other file of the content may point into pruned model bytes.

The pack kind is NDS_P4_SEL_BASE + content (src/port/reloc_preview_pack.c),
written to fighters/preview/<kind>.fpc; the layout follows
include/nds/nds_preview_pack.h.
"""
from __future__ import annotations

import argparse
import bisect
import collections
import json
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import p4_native_owner as P  # noqa: E402  -- puts scripts/ on sys.path
import ft_layout  # noqa: E402
from nds_word_sum import word_sum, words as words_of  # noqa: E402

MAGIC = 0x31435046  # FPC1
VERSION = 3
NULL = 0xFFFFFFFF
ENDDL = 0xDF000000
ALIGN = 16
SEL_BASE = 0x40  # include/nds/nds_p4.h NDS_P4_SEL_BASE
MODELPARTS_ENTRIES = 37 - 4  # nFTPartsJointNumMax - nFTPartsJointCommonStart
FTMODELPART_DESC_PARTS = 2   # FTModelPartDesc.modelparts[1][2]
EXT_MAGIC = 0x31584542  # BEX1: reloc_preview_pack.c NDS_BATTLE_EXTERN_MAGIC
EXT_VERSION = 3
EXT_MAX = 24            # NDS_BATTLE_EXTERN_MAX
EXT_LOAD_ONLY = 0xFFFF  # NDS_BATTLE_EXTERN_LOAD_ONLY: load the file, patch nothing
HALF_MAGIC = 0x31545248  # HRT1: reloc_preview_pack.c NDS_PREVIEW_HALF_MAGIC
HALF_MAX_BYTES = 4096    # NDS_PREVIEW_HALF_MAX_BYTES: one full-size frame of scratch


class PackError(Exception):
    pass


def align_up(n: int, a: int) -> int:
    return (n + a - 1) // a * a


def merge(ranges):
    out = []
    for a, b in sorted(ranges):
        if out and a <= out[-1][1]:
            out[-1] = (out[-1][0], max(out[-1][1], b))
        else:
            out.append((a, b))
    return out


def in_ranges(x: int, ranges) -> bool:
    return any(a <= x < b for a, b in ranges)


def dl_roots(main: P.O2RFile, model: P.O2RFile, model_id: int, attr: int, trees,
             dl_pairs: bool = False) -> set[int]:
    """Model offsets of every display list the fighter's structures name.
    With `dl_pairs` (FTCommonPart.flags bit 0, Yoshi's form: Bowser) a
    JointTree entry names a `Gfx *dls[2]` pair, which stays in the pack as
    data; its two lists are the roots."""
    lay = ft_layout.layout()
    roots: set[int] = set()

    def model_target(slot_off):
        # A part drawn from another file (Fox's 0x13B parts) is NULL in the
        # pack, as the original cast's packs leave it ("other-file").
        ref = main.ptr(slot_off)
        if ref is None or ref[0] != "extern" or ref[1] != model_id:
            return None
        return ref[2]

    for base, count in trees:
        for i in range(count - 1):
            ref = model.ptr(base + i * P.DOBJ_DESC_SIZE + 4)
            if ref is not None:
                if ref[0] != "intern":
                    raise PackError(f"JointTree desc {i}: display list outside the model")
                if not dl_pairs:
                    roots.add(ref[2])
                    continue
                for k in range(2):
                    dl = model.ptr(ref[2] + 4 * k)
                    if dl is None:
                        continue
                    if dl[0] != "intern":
                        raise PackError(f"JointTree desc {i}: pair list outside the model")
                    roots.add(dl[2])
    container = main.ptr(attr + lay["FTAttributes.modelparts_container"])
    if container is not None:
        if container[0] != "intern":
            raise PackError("modelparts_container is not in Main")
        # One entry per JointTree descriptor (joint 4 up; the tree's count
        # includes its depth-18 sentinel); the array ends with the fighter's
        # joints (the next words are another table). Crash's joint 32 and
        # Banjo's joint 36 are its last.
        entries = min(MODELPARTS_ENTRIES, trees[0][1] - 1)
        for i in range(entries):
            desc = main.ptr(container[2] + 4 * i)
            if desc is None:
                continue
            if desc[0] != "intern":
                raise PackError(f"modelparts_desc[{i}] is not in Main")
            for k in range(FTMODELPART_DESC_PARTS):
                dl = model_target(desc[2] + k * lay["sizeof(FTModelPart)"] + lay["FTModelPart.dl"])
                if dl is not None:
                    roots.add(dl)
    access = main.ptr(attr + lay["FTAttributes.accesspart"])
    if access is not None:
        if access[0] != "intern":
            raise PackError("accesspart is not in Main")
        dl = model_target(access[2] + 4)  # FTAccessPart.dl
        if dl is not None:
            roots.add(dl)
    return roots


def walk_geometry(model: P.O2RFile, roots: set[int]):
    """Display-list blocks and vertex ranges reachable from `roots` (F3DEX2)."""
    blocks = []
    vtx = []
    seen: set[int] = set()

    def walk(off):
        if off in seen:
            return
        seen.add(off)
        start = off
        while True:
            if off + 8 > len(model.data):
                raise PackError(f"display list at {start:#x} runs off the model")
            w0 = model.u32(off)
            op = w0 >> 24
            ref = model.ptr(off + 4)
            if op == 0x01:  # G_VTX
                n = (w0 >> 12) & 0xFF
                if ref is None or ref[0] != "intern":
                    raise PackError(f"G_VTX at {off:#x} without an internal address")
                vtx.append((ref[2], ref[2] + n * 16))
            elif op == 0xDE:  # G_DL
                if ref is None and 0x01 <= (model.u32(off + 4) >> 24) <= 0x0F:
                    pass  # a runtime segment (material/eye lists), not a file pointer
                elif ref is None or ref[0] != "intern":
                    raise PackError(f"G_DL at {off:#x} without an internal address")
                else:
                    walk(ref[2])
                if (w0 >> 16) & 0xFF == 1:  # branch: no return
                    off += 8
                    break
            elif op == 0xDF:  # G_ENDDL
                off += 8
                break
            off += 8
        blocks.append((start, off))

    for r in sorted(roots):
        walk(r)
    return merge(blocks), merge(vtx)


def variant_roots(main: P.O2RFile, model_id: int, attr: int, trees) -> set[int]:
    """Model offsets of every alternate model-part list (part 1 up, both
    details) in the fighter's modelparts table. The native owner image draws
    the ones it carries (MODEL_PART_ROOT_VARIANTS); the others -- the
    variants its pins drop, and Banjo's parts on joints without a list of
    their own -- decline the fighter's native draw whether the slot names
    a source list or a root cell, as no ROM draws a source list here, so
    their bytes are pruned with the rest."""
    lay = ft_layout.layout()
    container = main.ptr(attr + lay["FTAttributes.modelparts_container"])
    roots: set[int] = set()
    if container is None or container[0] != "intern":
        return roots
    rows = {}
    for index in range(min(MODELPARTS_ENTRIES, trees[0][1] - 1)):
        ref = main.ptr(container[2] + 4 * index)
        if ref is not None and ref[0] == "intern":
            rows[index] = ref[2]
    starts = sorted(set(rows.values()) | {container[2]})
    size = lay["sizeof(FTModelPart)"]
    for base in rows.values():
        bound = min([s for s in starts if s > base], default=len(main.data))
        k = FTMODELPART_DESC_PARTS  # part 0's two details are dl_roots'
        while base + (k + 1) * size <= bound:
            ref = main.ptr(base + k * size + lay["FTModelPart.dl"])
            if ref is not None and ref[0] == "extern" and ref[1] == model_id:
                roots.add(ref[2])
            k += 1
    return roots


def high_only_spans(main: P.O2RFile, model: P.O2RFile, model_id: int, attr: int,
                    trees, pruned, other_targets: set[int], dead=()):
    """Kept model ranges only the high detail reads, for the battle pack a
    match of three or four fighters loads: there a content draws its
    low-detail model in the close-ups too (nds_p4.c
    ndsP4ContentLowDetailOnly). The low detail takes a joint whose low
    DObjDesc names no list from the high rows (lbCommonSetupFighterPartsDObjs,
    ftParamSetModelPartDetailAll, the hidden parts), so those joints' high
    rows stay, and both JointTrees and the per-joint arrays stay whole (they
    are indexed by joint). A region runs from its pointer target to the next
    one; it is pruned when only the other joints' high rows and the high
    model-part rows reach it. Returns the ranges and the slots (Main and
    model offsets, as ("main"|"model", slot)) that point into them, which
    the pack writes NULL. A slot in `dead` (model bytes nothing reaches,
    orphan_spans) names nothing the fighter reads: it is written NULL too."""
    import bisect

    lay = ft_layout.layout()
    D = P.DOBJ_DESC_SIZE

    def main_target(slot):
        ref = main.ptr(slot)
        return ref[2] if (ref is not None and ref[0] == "extern" and ref[1] == model_id) else None

    def model_target(slot):
        ref = model.ptr(slot)
        return ref[2] if (ref is not None and ref[0] == "intern") else None

    container = main.ptr(attr + lay["FTAttributes.commonparts_container"])[2]
    parts = [container + d * lay["sizeof(FTCommonPart)"] for d in range(2)]
    low_tree, low_count = trees[1]
    fallback = {i for i in range(low_count - 1) if model.ptr(low_tree + i * D + 4) is None}
    keep: set[int] = set()      # roots the low detail (or anything else) reads
    high: dict[int, list] = {}  # high-only candidate target -> the slots naming it
    leaves: set[int] = set()    # indexed arrays: kept, walked entry by entry

    def candidate(target, where):
        high.setdefault(target, []).append(where)

    for d in range(2):
        tree, count = trees[d]
        leaves.add(tree)
        for i in range(count - 1):
            t = model_target(tree + i * D + 4)
            if t is None:
                continue
            if d == 1 or i in fallback:
                keep.add(t)
            else:
                candidate(t, ("model", tree + i * D + 4))
        for field in ("p_mobjsubs", "p_costume_matanim_joints"):
            array = main_target(parts[d] + lay[f"FTCommonPart.{field}"])
            if array is None:
                continue
            leaves.add(array)
            for i in range(count - 1):
                t = model_target(array + 4 * i)
                if t is None:
                    continue
                if d == 1 or i in fallback:
                    keep.add(t)
                else:
                    candidate(t, ("model", array + 4 * i))
    # The high arrays may be the low ones: every entry is then the low's.
    for d in range(2):
        for field in ("p_mobjsubs", "p_costume_matanim_joints"):
            a0 = main_target(parts[0] + lay[f"FTCommonPart.{field}"])
            if (a0 is not None) and (a0 == main_target(parts[1] + lay[f"FTCommonPart.{field}"])):
                for i in range(trees[0][1] - 1):
                    t = model_target(a0 + 4 * i)
                    if t is not None:
                        keep.add(t)
    # Model-part rows: modelparts[part][detail], detail 0 the high one.
    rows_slots = set()
    mp = main.ptr(attr + lay["FTAttributes.modelparts_container"])
    size = lay["sizeof(FTModelPart)"]
    if mp is not None and mp[0] == "intern":
        rows = {}
        for index in range(min(MODELPARTS_ENTRIES, trees[0][1] - 1)):
            ref = main.ptr(mp[2] + 4 * index)
            if ref is not None and ref[0] == "intern":
                rows[index] = ref[2]
        starts = sorted(set(rows.values()) | {mp[2]})
        for base in rows.values():
            bound = min([s for s in starts if s > base], default=len(main.data))
            k = 0
            while base + (k + 1) * size <= bound:
                for field in ("mobjsubs", "costume_matanim_joints", "main_matanim_joints"):
                    slot = base + k * size + lay[f"FTModelPart.{field}"]
                    rows_slots.add(slot)
                    t = main_target(slot)
                    if t is None:
                        continue
                    if k & 1:
                        keep.add(t)
                    else:
                        candidate(t, ("main", slot))
                k += 1
    # Everything else Main or another file names in the model is kept.
    skip = {parts[d] + lay[f"FTCommonPart.{f}"] for d in range(2)
            for f in ("dobjdesc", "p_mobjsubs", "p_costume_matanim_joints")} | rows_slots
    for slot, (kind_, fid, target) in main.slots.items():
        if kind_ == "extern" and fid == model_id and slot not in skip:
            keep.add(target)
    keep |= other_targets

    targets = sorted({v[2] for v in model.slots.values() if v[0] == "intern"}
                     | keep | set(high) | leaves | {0})
    ends = dict(zip(targets, targets[1:] + [len(model.data)]))
    slots = sorted(model.slots)

    def closure(roots):
        seen: set[int] = set()
        stack = list(roots)
        while stack:
            t = stack.pop()
            if t in seen or t not in ends:
                continue
            seen.add(t)
            if t in leaves:
                continue
            i = bisect.bisect_left(slots, t)
            while i < len(slots) and slots[i] < ends[t]:
                ref = model.slots[slots[i]]
                if ref[0] == "intern":
                    stack.append(ref[2])
                i += 1
        return seen

    kept_regions = closure(keep | leaves)
    high_regions = closure(set(high)) - kept_regions
    spans = merge([(t, ends[t]) for t in high_regions])
    # Slots outside the pruned ranges that name a pruned region: only the
    # candidates' own slots may (closure keeps everything else).
    nulls = []
    for slot in slots:
        ref = model.slots[slot]
        if ref[0] != "intern" or not in_ranges(ref[2], spans):
            continue
        if in_ranges(slot, spans) or in_ranges(slot, pruned):
            continue
        if in_ranges(slot, dead):
            nulls.append(("model", slot))
            continue
        if ("model", slot) not in [w for ws in high.values() for w in ws]:
            raise PackError(f"model slot {slot:#x} names high-only bytes at {ref[2]:#x}")
        nulls.append(("model", slot))
    for t, ws in high.items():
        if t in high_regions:
            nulls.extend(w for w in ws if w[0] == "main")
    return spans, set(nulls)


def image_extents(model: P.O2RFile, dls) -> dict[int, int]:
    """The bytes each display list's texture loads read from an image, by
    image offset: G_SETTIMG then G_LOADBLOCK (lrs + 1 texels of the
    SETTIMG size), G_LOADTILE (rows through lrt at the SETTIMG width) or
    G_LOADTLUT (count + 1 16-bit entries)."""
    sizes: dict[int, int] = {}
    for a, b in dls:
        img = None
        for off in range(a, b - 7, 8):
            w0, w1 = struct.unpack_from(">II", model.data, off)
            op = w0 >> 24
            if op == 0xFD:
                ref = model.ptr(off + 4)
                img = ((ref[2], (w0 >> 19) & 3, (w0 & 0xFFF) + 1)
                       if ref is not None and ref[0] == "intern" else None)
            elif img is not None and op in (0xF3, 0xF4, 0xF0):
                t, siz, width = img
                if op == 0xF3:
                    n = ((((w1 >> 12) & 0xFFF) + 1) * (4 << siz) + 7) // 8
                elif op == 0xF4:
                    n = ((((w1 & 0xFFF) >> 2) + 1) * width * (4 << siz) + 7) // 8
                else:
                    n = (((w1 >> 14) & 0x3FF) + 1) * 2
                sizes[t] = max(sizes.get(t, 0), n)
    return sizes


def orphan_spans(main: P.O2RFile, model: P.O2RFile, model_id: int,
                 other_targets: set[int], pruned, dls):
    """Model bytes no pointer reaches: the closure of Main's and every other
    file's pointers into the model through the model's own. An authored look
    (scripts/p6) leaves its base's replaced lists and vertices behind, which
    nothing draws or reads (2026-10-18: 51 KB of Palutena's battle pack, 38 KB
    of Ike's; every Remix content has none). A run of them is dropped whole
    behind a region whose extent is known -- pruned geometry, an array of
    pointers and zero words, an image no larger than its region, or a display
    list whose G_ENDDL ends the region -- so nothing the fighter reads runs on
    into it. Behind any other region (a script whose end the player never
    reaches, say) the run's first region stays as a guard and the rest goes.
    Returns (spans, kept bytes, the runs kept: dead bytes the pack still
    carries)."""
    external = set(other_targets) | {t for k, f, t in main.slots.values()
                                     if k == "extern" and f == model_id}
    targets = sorted({v[2] for v in model.slots.values() if v[0] == "intern"}
                     | external | {0})
    ends = dict(zip(targets, targets[1:] + [len(model.data)]))

    def region(off):
        return targets[bisect.bisect_right(targets, off) - 1]

    region_slots = collections.defaultdict(list)
    for slot, ref in model.slots.items():
        region_slots[region(slot)].append(ref)
    seen: set[int] = set()
    stack = [region(t) for t in external]
    while stack:
        r = stack.pop()
        if r in seen:
            continue
        seen.add(r)
        stack.extend(region(ref[2]) for ref in region_slots[r] if ref[0] == "intern")
    images = image_extents(model, dls)

    def ends_in_enddl(a, b):
        off = a
        while off + 8 <= b:
            op = model.data[off]
            if op == 0xDF or (op == 0xDE and model.data[off + 1] == 1):
                return off + 8 == b
            off += 8
        return False

    def exact(r):
        a, b = r, ends[r]
        if sum(max(0, min(b, y) - max(a, x)) for x, y in pruned) == b - a:
            return True
        if (b - a) % 4 == 0 and all(o in model.slots or model.u32(o) == 0
                                    for o in range(a, b, 4)):
            return True
        if (b - a) % 8 == 0 and ends_in_enddl(a, b):
            return True
        return a in images and images[a] <= b - a

    spans, kept, kept_runs = [], 0, []
    i = 0
    while i < len(targets):
        if targets[i] in seen:
            i += 1
            continue
        j = i
        while j + 1 < len(targets) and targets[j + 1] not in seen:
            j += 1
        a, b = targets[i], ends[targets[j]]
        if i > 0 and exact(targets[i - 1]):
            spans.append((a, b))
        elif i > 0 and j > i:
            guard = ends[targets[i]]
            spans.append((guard, b))
            kept += guard - a
            kept_runs.append((a, guard))
        else:
            kept += b - a
            kept_runs.append((a, b))
        i = j + 1
    return spans, kept, kept_runs


def half_res_frames(main: P.O2RFile, model: P.O2RFile, model_id: int, attr: int,
                    trees, pruned, other_targets: set[int]) -> tuple[dict[int, tuple], set[int]]:
    """The material frames a battle pack stores at half resolution (owner,
    2026-10-08: half-res textures for a content in a three- or four-fighter
    battle). A frame is an MObjSub sprite -- a texture-animation image, the
    bulk of a content's kept model bytes -- whose MObjSub gives its size
    (`unk0C` x `unk0E` texels at its block size); the frame's region must hold
    exactly that image. Returns image offset -> (width, height, block siz),
    leaving out any image two MObjSubs size differently, and the slots of the
    sprite arrays."""
    lay = ft_layout.layout()
    targets = sorted({v[2] for v in model.slots.values() if v[0] == "intern"}
                     | {t for (k, f, t) in main.slots.values() if k == "extern" and f == model_id}
                     | set(other_targets) | {a for a, _ in pruned} | {b for _, b in pruned} | {0})
    ends = dict(zip(targets, targets[1:] + [len(model.data)]))

    def model_list(off, end=None):
        found = []
        for k in range(32 if end is None else min(32, (end - off) // 4)):
            ref = model.ptr(off + 4 * k)
            if ref is None or ref[0] != "intern":
                break
            found.append(ref[2])
        return found

    subs: set[int] = set()
    count = trees[0][1] - 1
    container = main.ptr(attr + lay["FTAttributes.commonparts_container"])
    for d in range(2):
        part = container[2] + d * lay["sizeof(FTCommonPart)"]
        ref = main.ptr(part + lay["FTCommonPart.p_mobjsubs"])
        if ref is None or ref[0] != "extern" or ref[1] != model_id:
            continue
        for j in range(count):
            lst = model.ptr(ref[2] + 4 * j)
            if lst is not None and lst[0] == "intern":
                subs.update(model_list(lst[2]))
    mp = main.ptr(attr + lay["FTAttributes.modelparts_container"])
    size = lay["sizeof(FTModelPart)"]
    if mp is not None and mp[0] == "intern":
        rows = {}
        for index in range(min(MODELPARTS_ENTRIES, count)):
            ref = main.ptr(mp[2] + 4 * index)
            if ref is not None and ref[0] == "intern":
                rows[index] = ref[2]
        starts = sorted(set(rows.values()) | {mp[2]})
        for base in rows.values():
            bound = min([s for s in starts if s > base], default=len(main.data))
            k = 0
            while base + (k + 1) * size <= bound:
                ref = main.ptr(base + k * size + lay["FTModelPart.mobjsubs"])
                if ref is not None and ref[0] == "extern" and ref[1] == model_id:
                    subs.update(model_list(ref[2]))
                k += 1

    frames: dict[int, tuple] = {}
    conflicts: set[int] = set()
    sprite_slots: set[int] = set()
    for sub in sorted(subs):
        if sub + 0x34 > len(model.data):
            continue
        w, h = struct.unpack_from(">HH", model.data, sub + 0x0C)
        bsiz = model.data[sub + 0x33]
        if bsiz > 2 or w < 8 or h < 8 or (w | h) & 1:
            continue
        need = (w * h * (4, 8, 16)[bsiz]) // 8
        if need > HALF_MAX_BYTES:
            continue
        sprites = model.ptr(sub + 4)
        if sprites is None or sprites[0] != "intern":
            continue
        # The array ends where the next thing named starts, the palettes as a
        # rule, which are pointers too: read on into them, a 256-colour palette
        # has the size of a 32x32 frame, and six of Lanky's were halved (a
        # yellow patch on his strap until 2026-12-22). A frame is an entry
        # whose region is exactly one image.
        entries = model_list(sprites[2], ends[sprites[2]])
        sprite_slots.update(range(sprites[2], sprites[2] + 4 * len(entries), 4))
        for t in entries:
            if t not in ends or in_ranges(t, pruned) or not need <= ends[t] - t < need + 16:
                break
            if t in frames and frames[t] != (w, h, bsiz):
                conflicts.add(t)
            frames[t] = (w, h, bsiz)
    for t in conflicts:
        frames.pop(t, None)
    return frames, sprite_slots


def check_half_frames(main: P.O2RFile, model: P.O2RFile, model_id: int, dls, pruned, others,
                      frames: dict[int, tuple], sprite_slots: set[int]) -> None:
    """Everything that names a halved frame's bytes must read them as that
    image: an MObjSub's sprite array, or a G_SETTIMG whose texels a display
    list loads. A palette, a script or a structure of an image's size is
    refused, whichever pointer led to it."""
    use = {}
    for a, b in dls:
        image = None
        for off in range(a, b - 7, 8):
            op = model.data[off]
            if op == 0xFD:              # G_SETTIMG
                image = off + 4
                use[image] = "texels"   # until it is seen to load another thing
            elif op in (0xDE, 0xDF):    # G_DL, G_ENDDL: a material sets its own image
                image = None
                use[off + 4] = "a display list"
            elif op == 0x01:            # G_VTX
                use[off + 4] = "vertices"
            elif op == 0xF0 and image is not None:  # G_LOADTLUT
                use[image] = "a palette"
    for t, (w, h, bsiz) in sorted(frames.items()):
        end = t + (w * h * (4, 8, 16)[bsiz]) // 8
        wrong = [f"file {fid:#x} slot {slot:#x}" for fid, slot, target in others if t <= target < end]
        wrong += [f"main slot {slot:#x}" for slot, (kind_, fid, target) in main.slots.items()
                  if kind_ == "extern" and fid == model_id and t <= target < end]
        for slot, (kind_, _fid, target) in model.slots.items():
            if t <= slot < end:
                wrong.append(f"a pointer inside it at {slot:#x}")
            if kind_ != "intern" or not t <= target < end or slot in sprite_slots:
                continue
            if slot in use:
                if use[slot] != "texels":
                    wrong.append(f"{use[slot]} at {slot:#x}")
            elif not in_ranges(slot, pruned):
                wrong.append(f"model slot {slot:#x}")
        if wrong:
            raise PackError(f"half-resolution frame {t:#x} ({w}x{h}) is not only an image: "
                            + ", ".join(wrong))


def half_image(data: bytes, w: int, h: int, bsiz: int) -> bytes:
    """Every other texel of every other row (the runtime repeats each)."""
    if bsiz == 0:
        nibbles = []
        for y in range(0, h, 2):
            for x in range(0, w, 2):
                i = y * w + x
                nibbles.append((data[i >> 1] >> 4) if (i & 1) == 0 else (data[i >> 1] & 0xF))
        return bytes((nibbles[i] << 4) | nibbles[i + 1] for i in range(0, len(nibbles), 2))
    bpp = (1, 2)[bsiz - 1]
    out = bytearray()
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            i = (y * w + x) * bpp
            out += data[i:i + bpp]
    return bytes(out)


def build(o2r_dir: Path, main_id: int, model_id: int, attr: int, kind: int,
          extra_roots: set[int] = frozenset(), low_only: bool = False):
    main = P.O2RFile(o2r_dir / f"{main_id:04x}")
    model = P.O2RFile(o2r_dir / f"{model_id:04x}")
    tables = P.donor_tables(o2r_dir, main_id, model_id, attr)
    roots = dl_roots(main, model, model_id, attr, tables["trees"], tables["dl_pairs"])
    variants = variant_roots(main, model_id, attr, tables["trees"])
    roots |= variants | set(extra_roots)
    dls, vtxs = walk_geometry(model, roots)
    pruned = merge(dls + vtxs)
    other_targets = set()
    others = []
    for path in sorted(o2r_dir.iterdir()):
        try:
            fid = int(path.name, 16)
        except ValueError:
            continue
        if fid in (main_id, model_id):
            continue
        for slot, (kind_, target_fid, target) in P.O2RFile(path).slots.items():
            if kind_ == "extern" and target_fid == model_id:
                other_targets.add(target)
                others.append((fid, slot, target))
    # Bytes nothing reaches go from both packs (orphan_spans).
    orphans, orphan_kept, dead = orphan_spans(main, model, model_id, other_targets, pruned, dls)
    pruned = merge(pruned + orphans)
    # The low-detail battle pack also drops what only the high detail reads;
    # the slots naming it read NULL ("drop": no manifest row restores them).
    drops = set()
    high_bytes = 0
    if low_only:
        spans, drops = high_only_spans(main, model, model_id, attr, tables["trees"],
                                       pruned, other_targets, dead)
        high_bytes = sum(b - a for a, b in spans)
        pruned = merge(pruned + spans)
    # The battle pack's material frames at half resolution: each frame keeps
    # its first quarter, the half image, and the rest of its region goes.
    model_bytes = bytearray(model.data)
    half = {}
    if low_only:
        half, sprite_slots = half_res_frames(main, model, model_id, attr, tables["trees"],
                                             pruned, other_targets)
        check_half_frames(main, model, model_id, dls, pruned, others, half, sprite_slots)
        tails = []
        for t, (w, h, bsiz) in sorted(half.items()):
            end = t + (w * h * (4, 8, 16)[bsiz]) // 8
            small = half_image(bytes(model.data[t:end]), w, h, bsiz)
            model_bytes[t:t + len(small)] = small
            tails.append((t + align_up(len(small), 4), align_up(end, 4)))
        pruned = merge(pruned + [(a, b) for a, b in tails if b > a])
    # The content's other files resolve their pointers into the model by
    # source offset through the pack's spans: none may name pruned bytes.
    for fid, slot, target in others:
        if in_ranges(target, pruned):
            raise PackError(f"file {fid:#x} slot {slot:#x} points into pruned model "
                            f"bytes at {target:#x}")
    kept = []
    cur = 0
    for a, b in pruned:
        if a > cur:
            kept.append((cur, a))
        cur = b
    if cur < len(model.data):
        kept.append((cur, len(model.data)))
    kept = [(a, b) for a, b in kept if b > a]
    for a, b in kept:
        if (a | b) & 3:
            raise PackError(f"kept span {a:#x}-{b:#x} is not word aligned")

    # Root cells: every pruned display list a retained slot names.
    def model_class(target: int, where: str):
        for a, b in kept:
            if a <= target < b:
                return ("kept", target)
        if target in roots or any(target == a for a, _ in dls):
            return ("root", target)
        raise PackError(f"{where}: pointer into pruned model bytes at {target:#x}")

    main_len = len(main.data)
    model_rel = {}
    rel = 0
    for a, b in kept:
        model_rel[(a, b)] = rel
        rel += b - a
    kept_bytes = rel

    def remap(target: int) -> int:
        for (a, b), r in model_rel.items():
            if a <= target < b:
                return r + target - a
        raise PackError(f"model offset {target:#x} outside kept spans")

    pairs = []  # (slot section, slot offset, target class, target)
    for slot, (kind_, fid, target) in sorted(main.slots.items()):
        if kind_ == "intern":
            pairs.append((0, slot, "main", target))
        elif ("main", slot) in drops:
            pairs.append((0, slot, "drop", target))
        elif fid == model_id:
            pairs.append((0, slot) + model_class(target, f"main slot {slot:#x}"))
        else:
            pairs.append((0, slot, "null", fid))
    for slot, (kind_, fid, target) in sorted(model.slots.items()):
        if in_ranges(slot, pruned):
            continue
        if kind_ != "intern":
            raise PackError(f"model slot {slot:#x} points into file {fid:#x}")
        if ("model", slot) in drops:
            pairs.append((1, slot, "drop", target))
            continue
        pairs.append((1, slot) + model_class(target, f"model slot {slot:#x}"))
    cells = sorted({t for _, _, c, t in pairs if c == "root"})
    cell_index = {t: i for i, t in enumerate(cells)}

    main_body = bytes(main.data)
    model_body = b"".join(bytes(model_bytes[a:b]) for a, b in kept)
    def cell(target: int) -> bytes:
        if struct.unpack_from(">I", model.data, target)[0] >> 24 == 0xDF:
            return struct.pack(">2I", ENDDL, 0)  # a bare G_ENDDL list
        if target == 0:
            raise PackError("a root at model offset 0 reads as an empty list")
        return struct.pack(">2I", ENDDL, target)

    roots_body = b"".join(cell(t) for t in cells)
    sec1_off = align_up(main_len, ALIGN)
    # The half-resolution table and the runtime's two frames of scratch sit
    # between the model's kept bytes and its root cells; the header's
    # reserved_tail names the table (reloc_preview_pack.c
    # ndsRelocPreviewHalfResSource).
    half_body = b""
    half_rows = []
    if half:
        half_rows = sorted((sec1_off + remap(t), w, h, bsiz) for t, (w, h, bsiz) in half.items())
        scratch = align_up(max((w * h * (4, 8, 16)[b]) // 8 for _o, w, h, b in half_rows), 4)
        table_off = sec1_off + kept_bytes
        head = 16 + 12 * len(half_rows)
        # Big-endian words, as every pack section: the loader swaps each word
        # to native order, so the table reads as u32s and the half images
        # keep the word-swapped layout every model texture has in RAM.
        half_body = (struct.pack(">4I", HALF_MAGIC, len(half_rows), table_off + head, scratch)
                     + b"".join(struct.pack(">3I", o, (w << 16) | h, b)
                                for o, w, h, b in half_rows)
                     + bytes(2 * scratch))
    roots_off = kept_bytes + len(half_body)
    data = bytearray(sec1_off + roots_off + len(roots_body))
    data[0:main_len] = main_body
    data[sec1_off:sec1_off + kept_bytes] = model_body
    data[sec1_off + kept_bytes:sec1_off + roots_off] = half_body
    data[sec1_off + roots_off:] = roots_body

    fixups = []
    nulls = {}
    for sec, slot, cls, target in pairs:
        slot_data = slot if sec == 0 else sec1_off + remap(slot)
        if cls == "main":
            if not 0 <= target < main_len:
                raise PackError(f"main slot {slot:#x} targets {target:#x} outside Main")
            fixups.append((slot_data, target))
        elif cls == "kept":
            fixups.append((slot_data, sec1_off + remap(target)))
        elif cls == "root":
            fixups.append((slot_data, sec1_off + roots_off + 8 * cell_index[target]))
        elif cls == "drop":
            fixups.append((slot_data, NULL))
        else:
            fixups.append((slot_data, NULL))
            nulls[target] = nulls.get(target, 0) + 1
    if len({s for s, _ in fixups}) != len(fixups):
        raise PackError("duplicate fixup slot")

    spans = [(0, 0, main_len)]
    for a, b in kept:
        spans.append((a, model_rel[(a, b)], b - a))
    sections = [
        (main_id, 0, main_len, main_len, 0, 1, 0, 0),
        (model_id, sec1_off, roots_off + len(roots_body), len(model.data),
         1, len(kept), roots_off, len(cells)),
    ]
    fixup_bytes = b"".join(struct.pack("<2I", s, t) for s, t in fixups)
    span_bytes = b"".join(struct.pack("<3I", *s) for s in spans)
    file_bytes = 64 + 32 * len(sections) + len(data) + len(fixup_bytes) + len(span_bytes)
    header = struct.pack(
        "<16I", MAGIC, VERSION, file_bytes, kind, len(sections), len(fixups), len(spans), 0,
        len(data), word_sum(words_of(data, big=True)), word_sum(words_of(fixup_bytes)),
        word_sum(words_of(span_bytes)),
        main_id, model_id, len(model.data), (sec1_off + kept_bytes) if half_body else 0)
    blob = (header + b"".join(struct.pack("<8I", *s) for s in sections)
            + bytes(data) + fixup_bytes + span_bytes)
    assert len(blob) == file_bytes

    # The battle manifest (reloc_preview_pack.c, BEX1): every Main pointer
    # the pack left NULL, as (Main slot, file, offset in that file), which a
    # match restores after loading those files. No foreign image bank.
    # Remix built several Main files from their parent's and retargeted the
    # header words' file ids to the donor's own files without moving their
    # offsets (Sheik's, Banjo's and Dedede's Captain words: Falcon Punch at
    # +0x760, Falcon Kick at +0xB08, into 64- and 128-byte files). On the N64
    # they relocate to pointers past their file that nothing reads. The row
    # still loads the file (it is how the content's own special file reaches
    # the status buffer the fighter's file setup reads), but its target is
    # EXT_LOAD_ONLY: the slot stays NULL.
    externs = []
    dangling = []
    for _sec, slot, cls, _fid in pairs:
        if cls != "null":
            continue
        _kind, fid, target = main.slots[slot]
        dep = o2r_dir / f"{fid:04x}"
        if dep.exists() and target >= len(P.O2RFile(dep).data):
            dangling.append(f"{slot:#x}->{fid:#x}+{target:#x}")
            externs.append((slot, fid, EXT_LOAD_ONLY))
            continue
        if max(slot, fid, target) > 0xFFFF:
            raise PackError(f"main slot {slot:#x} -> {fid:#x}+{target:#x} exceeds a manifest row")
        externs.append((slot, fid, target))
    if len(externs) > EXT_MAX:
        raise PackError(f"{len(externs)} Main externs exceed the manifest's {EXT_MAX}")
    rows = b"".join(struct.pack("<3H", *row) for row in externs)
    ext = struct.pack("<IHHIIII", EXT_MAGIC, EXT_VERSION, len(externs), 0, 0,
                      word_sum(words_of(rows)), 0) + rows
    meta = {
        "kind": kind, "main_bytes": main_len, "model_bytes": len(model.data),
        "model_kept_bytes": kept_bytes, "geometry_bytes": sum(b - a for a, b in pruned),
        "display_lists": len(dls), "roots": len(roots), "variant_roots": len(variants),
        "orphan_bytes": sum(b - a for a, b in orphans), "orphan_kept_bytes": orphan_kept,
        "root_cells": len(cells),
        "fixups": len(fixups), "null_fixups": {f"{k:#x}": v for k, v in sorted(nulls.items())},
        "file_bytes": file_bytes, "manifest_rows": len(externs), "dangling_externs": dangling,
        "low_only": low_only, "high_only_bytes": high_bytes,
        "dropped_slots": sum(1 for p in pairs if p[2] == "drop"),
        "half_frames": len(half_rows),
        "half_saved_bytes": sum((w * h * (4, 8, 16)[b]) // 8
                                - align_up(((w // 2) * (h // 2) * (4, 8, 16)[b]) // 8, 4)
                                for _o, w, h, b in half_rows) - len(half_body),
    }
    return blob, meta, ext


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--o2r", type=Path, required=True, help="the content's generated o2r/ directory")
    ap.add_argument("--content", help="the content's registry name; main, model, attributes "
                    "and kind then come from --export-root and scripts/p4/contents.json")
    ap.add_argument("--export-root", type=Path)
    ap.add_argument("--main", type=lambda v: int(v, 0))
    ap.add_argument("--model", type=lambda v: int(v, 0))
    ap.add_argument("--attributes", type=lambda v: int(v, 0))
    ap.add_argument("--kind", type=lambda v: int(v, 0), help="NDS_P4_SEL_BASE + content")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--battle-out", type=Path,
                    help="also write the low-detail battle pack (matches of three or four)")
    args = ap.parse_args()
    if args.content is not None:
        import p4_contents  # noqa: E402

        if args.export_root is None:
            ap.error("--content needs --export-root")
        row = p4_contents.enabled_rows([args.content])[0]
        facts = p4_contents.export_facts(args.export_root, args.content)
        args.main, args.model, args.attributes = facts["main"], facts["model"], facts["attributes"]
        args.kind = SEL_BASE + row["id"]
    if None in (args.main, args.model, args.attributes, args.kind):
        ap.error("give --content and --export-root, or --main/--model/--attributes/--kind")
    try:
        blob, meta, ext = build(args.o2r, args.main, args.model, args.attributes, args.kind)
        if args.battle_out is not None:
            low, low_meta, low_ext = build(args.o2r, args.main, args.model, args.attributes,
                                           args.kind, low_only=True)
            # Main is the same file: one manifest serves both packs.
            if low_ext != ext:
                raise PackError("the low-detail pack's manifest differs from the preview's")
    except PackError as error:
        print(f"p4_preview_pack: {error}", file=sys.stderr)
        return 1
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(blob)
    args.out.with_suffix(".ext").write_bytes(ext)
    args.out.with_suffix(".json").write_text(json.dumps(meta, indent=1) + "\n",
                                             encoding="utf-8", newline="\n")
    print(json.dumps(meta))
    if args.battle_out is not None:
        args.battle_out.parent.mkdir(parents=True, exist_ok=True)
        args.battle_out.write_bytes(low)
        args.battle_out.with_suffix(".json").write_text(json.dumps(low_meta, indent=1) + "\n",
                                                        encoding="utf-8", newline="\n")
        print(json.dumps(low_meta))
    return 0


if __name__ == "__main__":
    sys.exit(main())
