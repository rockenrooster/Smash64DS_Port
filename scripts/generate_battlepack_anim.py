#!/usr/bin/env python3
"""Build-time DS AnimClip pack for the P1 matchup, and prove it equivalent.

NATIVE BATTLE KERNEL, slice 1 (`docs/architecture/RUNTIME2_NATIVE_BATTLE_KERNEL.md`).

WHAT THIS IS NOT. It is not slice 32's dense bank
(`scripts/generate_ftanim_dense_bank.py`, `include/nds/nds_anim_dense.h`). That
one EXPANDS each script into resolved per-track write records and measured
4.46x the source -- proven correct, dead on size, and its verdict stands. This
pack keeps the command stream exactly as the runtime consumes it and deletes
the FILE architecture around it instead: no FAT read, no O2R header, no u32
byte swap, no threaded internal-fixup chain, no derived table bound, no u16 lane
unswap, no per-command bit re-encode, no absolute pointers, no loaded-file
registration, no status-node aliasing, no token->path discovery.

THE CONSUMER DECIDES THE FORMAT, and there is exactly one:
`ndsFtAnimParseDObjFigatree` (`src/import/battleship_ftanim.c:492`) walks
`root_dobj->anim_joint.event16` -- an `AObjEvent16 *` -- one u16 at a time,
reading `command.opcode/.flags/.toggle`, `->u` and `->s`. So a clip IS a u16
array in the native bitfield order, plus one entry point per animated DObj.
Everything else in the O2R file exists only to get those bytes into RAM.

  file (O2R)                     clip (this pack)
  ------------------------------ ---------------------------------------
  0x50 header + extern ids       gone (build time)
  u32 big-endian payload         native u16 stream (swapped at build time)
  threaded fixup chain           gone; the chain only ever produced the
                                 entry-point offsets, which are now a table
  absolute pointer table         u16 word offsets, position independent
  derived table bound            explicit script_count
  MSB-first command bits         native bitfield order, applied at build time

PACKED CHANNELS STAY PACKED. Nothing here converts a value. The stream is
copied word for word after the two transforms the ROM itself applies
(`ndsRelocApplyWordByteSwap` then `ndsRelocNormalizeFighterAObj16File`), so a
channel that packs bits in an f32 slot -- `ndsBaseGcPlayMObjMatAnim`'s five
0xRRGGBBAA tracks -- is byte-identical here whatever it means. This pack cannot
repeat the blanket-fixed-point mistake because it does no arithmetic at all.

DEDUPLICATION IS EXACT, NOT LOSSY. Identical script byte runs are stored once.
Two entry points that resolve to the same bytes produce the same u16 sequence,
so the consumer cannot tell -- and the runtime never writes through
`anim_joint.event16` (proven: every write in the parser targets the AObj, the
DObj or the GObj; see the immutability inventory in the architecture doc).

Usage:
  python scripts/generate_battlepack_anim.py --bank <dir> [--out pack.bin]
      [--verify] [--json report.json] [--no-dedup]
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import pathlib
import re
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
DEFAULT_BANK = (ROOT / "decomp" / "BattleShip-main" / "BattleShip_o2r"
                / "reloc_animations")

MAGIC = b"BPA1"
VERSION = 1

# Generated fighter manifests name the entry/effect clips that carry AObjEvent32
# scripts and are therefore NOT part of an AObj16 pack. Named, never silently
# skipped.
AOBJ32_IDS = {
    0x279, 0x27A, 0x309, 0x30A,  # Mario/Fox entry effects
    0x3A4, 0x3A5,                # Donkey entry effects
    0x442, 0x443,                # Samus entry effects
    0x4DE, 0x4DF,                # Link entry effects
    0x584, 0x585,                # Kirby DK-staring effects
    0x670, 0x671, 0x672, 0x673,  # Captain entry/Falcon Flyer effects
    0x5E1, 0x5E2,                # Purin entry effects
    0x707, 0x708, 0x709, 0x70A, 0x70B,  # Ness entry (PK Fire start/loop/end)
    0x7A1, 0x7A2,                # Yoshi entry effects
    0x821, 0x822,                # Pikachu entry effects
}

# nds_reloc_assets.c:138-141.
MARIO_FIRST, MARIO_LAST = 0x1F3, 0x281
FOX_FIRST, FOX_LAST = 0x282, 0x31F
DONKEY_FIRST, DONKEY_LAST = 0x320, 0x3B8
SAMUS_FIRST, SAMUS_LAST = 0x3B9, 0x44E
LUIGI_FIRST, LUIGI_LAST = 0x44F, 0x45A
LINK_FIRST, LINK_LAST = 0x45B, 0x4EA
KIRBY_FIRST, KIRBY_LAST = 0x4EB, 0x5A4
KIRBY_COPY_FIRST, KIRBY_COPY_LAST = 0x5DE, 0x5DF
CAPTAIN_FIRST, CAPTAIN_LAST = 0x5E8, 0x67F
PURIN_FIRST, PURIN_LAST = 0x5E0, 0x5E7
NESS_FIRST, NESS_LAST = 0x680, 0x716
YOSHI_FIRST, YOSHI_LAST = 0x717, 0x7A4
PIKACHU_FIRST, PIKACHU_LAST = 0x7A5, 0x831

# The item-flavoured clips, PROVEN excludable from the linked battle ELF rather
# than guessed from names: every function that can set an item status is a
# two-byte `bx lr` stub and the ELF holds no item spawner at all
# (BATTLEPACK_ANIMATION.md section 11.2). Items are off for P1 by contract.
ITEM_IDS = ([0x24C + i for i in range(18)] + [0x281] +
            [0x2DD + i for i in range(18)] + [0x31F])
FIGHTER_RANGES = {
    "mario": range(MARIO_FIRST, MARIO_LAST + 1),
    "fox": range(FOX_FIRST, FOX_LAST + 1),
    "donkey": range(DONKEY_FIRST, DONKEY_LAST + 1),
    "samus": range(SAMUS_FIRST, SAMUS_LAST + 1),
    "luigi": range(LUIGI_FIRST, LUIGI_LAST + 1),
    "link": range(LINK_FIRST, LINK_LAST + 1),
    "kirby": tuple(range(KIRBY_FIRST, KIRBY_LAST + 1)) +
             tuple(range(KIRBY_COPY_FIRST, KIRBY_COPY_LAST + 1)),
    "captain": range(CAPTAIN_FIRST, CAPTAIN_LAST + 1),
    "purin": range(PURIN_FIRST, PURIN_LAST + 1),
    "ness": range(NESS_FIRST, NESS_LAST + 1),
    "yoshi": range(YOSHI_FIRST, YOSHI_LAST + 1),
    "pikachu": range(PIKACHU_FIRST, PIKACHU_LAST + 1),
}
FIGHTER_PREFIXES = {
    "mario": ("FTMarioAnim",),
    "fox": ("FTFoxAnim",),
    "donkey": ("FTDonkeyAnim",),
    "samus": ("FTSamusAnim",),
    "luigi": ("FTLuigiAnim",),
    "link": ("FTLinkAnim",),
    # Kirby's source motion table contains two live FTKirbyCopyAnim assets;
    # keeping both stems under one fighter key makes --fighter kirby complete.
    "kirby": ("FTKirbyAnim", "FTKirbyCopyAnim"),
    "captain": ("FTCaptainAnim",),
    "purin": ("FTPurinAnim",),
    "ness": ("FTNessAnim",),
    "yoshi": ("FTYoshiAnim",),
    "pikachu": ("FTPikachuAnim",),
}

CLIP_DIR = struct.Struct("<HHII")     # asset_id, script_count, byte_off, bytes
assert CLIP_DIR.size == 12


def _load(name):
    spec = importlib.util.spec_from_file_location(
        name, ROOT / "scripts" / ("%s.py" % name))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def asset_id_for(name: str, file_id: int) -> int:
    return file_id


def read_clip(probe, path):
    """One bank file -> (asset_id, [script byte-runs], accounting).

    Reproduces the ROM's pipeline verbatim through `ftanim_reloc_probe`, then
    cuts the normalized payload into one contiguous byte run per entry point.
    The run ends at the next entry point or the end of the payload -- the same
    bound `ndsRelocNormalizeFighterAObj16File` computes for its per-script
    walk (`reloc_backend_assets.c`). Only entry points the CONTIGUOUS TOP
    TABLE names are scripts: a spline figatree also relocates its
    SYInterpDesc's pointer fields, and those targets name f32 knot blocks,
    not commands.

    SPLINE DETECTION, and it is a source command walk, not a name filter.
    After pipeline 4c every run is decoded in native order; any
    `nGCAnimEvent16SetTranslateInterp` (op 12) command makes the clip
    spline-bearing. Its s16 names the SYInterpDesc the way the runtime's own
    parsers do (`event16 + s/2`), so the walk also validates that the desc
    lands inside the interpolation block between the table and the first
    script. BPA2 rewrites the slot table and carries command runs only, so
    `build` routes a spline clip out of it by name. BPS1 carries the block
    after the runs (`spline_block`)."""
    raw = path.read_bytes()
    f = probe.load(raw)
    if f is None:
        return None
    if f["file_id"] in AOBJ32_IDS:
        return {"asset_id": f["file_id"], "aobj32": True, "file_bytes": len(raw),
                "payload_bytes": f["size"], "runs": [], "table_bytes": 0,
                "name": path.name}
    fx = probe.fixups(f)
    if not fx:
        return None
    table_bytes, script_start = probe.normalize_full(f, fx)
    entries = probe.table_targets(fx, table_bytes)
    table_slots = [off for off in sorted(fx) if off < table_bytes]
    if len(entries) != len(table_slots):
        raise SystemExit(
            "%s has %d table slots sharing %d script targets. The ROM "
            "would normalize a shared script once per slot and pipeline 4c is "
            "not idempotent, so this file's encoding is ambiguous -- resolve "
            "it before packing." % (path.name, len(table_slots), len(entries)))
    bounds = entries[1:] + [f["size"]]
    # PIPELINE 4c, and leaving it out cost a data abort on 2026-08-15.
    # `probe.normalize` is 4a-4b only (table bound + u16 lane unswap over the
    # SCRIPT region); the ROM then re-encodes every COMMAND word from disk
    # order to the native bitfield order its parser reads. The pack path skips
    # `ndsRelocFinalizeLoadedFile` entirely, so a pack that stores 4b bytes
    # hands the parser `opcode = w & 0x1f` of an MSB-first word -- garbage
    # opcodes, an unterminated walk, and the freeze class
    # `reloc_backend_assets.c` already documents.
    # The runtime normalizes each script exactly once, with word_count running
    # to the next-higher table target; `bounds` is that same quantity.
    for start, end in zip(entries, bounds):
        probe.renormalize_script(f["data"], start, (end - start) // 2)
    runs = [bytes(f["data"][s:e]) for s, e in zip(entries, bounds)]
    # The source command walk: every run must decode as a well-formed AObj16
    # script, and any SetTranslateInterp command routes the whole clip out.
    # A file that cannot be walked here is not silently packed either -- it
    # is a naming error (AObjEvent32 files must be in AOBJ32_IDS), never a
    # best-effort byte copy.
    spline_descs = []
    for entry, run in zip(entries, runs):
        try:
            cmds = probe.decode_script(run, len(run), 0, native=True)
        except ValueError as exc:
            raise SystemExit(
                "%s script at 0x%x does not decode as AObj16 (%s). If this "
                "file is an AObjEvent32 clip, add its id to AOBJ32_IDS; the "
                "pack never carries an unwalked script."
                % (path.name, entry, exc))
        for cmd in cmds:
            if cmd["op"] != probe.OP_INTERP:
                continue
            desc = entry + cmd["jump"]
            if not (table_bytes <= desc < script_start):
                raise SystemExit(
                    "%s SetTranslateInterp at 0x%x names desc 0x%x outside "
                    "the interpolation block [0x%x, 0x%x). The desc offset "
                    "and the table bound disagree -- resolve the layout "
                    "before packing." % (path.name, entry + cmd["pc"], desc,
                                         table_bytes, script_start))
            if desc not in spline_descs:
                spline_descs.append(desc)
    # The FIGATREE table, which is what `lbCommonAddFighterPartsFigatree` walks:
    # one word per DObj slot, in tree order, NOT one word per distinct script.
    # Its length is the derived bound (`normalize` returns the first script
    # offset), slots carrying a relocation name a script, and every other slot
    # is whatever the file already held -- reported below, never assumed zero.
    slot_count = table_bytes // 4
    slot_entry, slot_stray = [], 0
    for slot in range(slot_count):
        target = fx.get(slot * 4)
        if target is None:
            word = struct.unpack_from("<I", f["data"], slot * 4)[0]
            if word != 0:
                slot_stray += 1
            slot_entry.append(None)
        else:
            slot_entry.append(entries.index(target))
    block = spline_block(f["data"], fx, spline_descs, table_bytes,
                         script_start) if spline_descs else b""
    return {"asset_id": f["file_id"], "aobj32": False, "name": path.name,
            "spline_block": block,
            "file_bytes": len(raw), "payload_bytes": f["size"],
            "table_bytes": table_bytes, "script_start": script_start,
            "entries": entries, "runs": runs,
            "n_slots": len(table_slots), "slot_entry": slot_entry,
            "slot_stray": slot_stray, "spline_descs": spline_descs,
            "spline": bool(spline_descs)}


def spline_block(data, fx, descs, start, end):
    """A spline clip's interpolation block as BPS1 carries it: the words are
    native already but for each SYInterpDesc's first (kind, points_num;
    ndsRelocSYInterpDescHeaderNative), and its three pointers are distances from
    the descriptor itself, so the block may lie anywhere
    (src/import/battleship_sys_interp.c)."""
    block = bytearray(data[start:end])
    for desc in descs:
        at = desc - start
        kind, pad, high, low = block[at:at + 4][::-1]
        block[at:at + 4] = bytes((kind, pad, low, high))
        for field in (8, 16, 20):                # points, keyframes, quartics
            target = fx.get(desc + field)
            if target is not None and not start <= target < end:
                raise SystemExit("spline pointer 0x%x leaves its block" % target)
            struct.pack_into("<i", block, at + field,
                             0 if target is None else target - desc)
    return bytes(block)


def spline_run(clip, index, run_offset, block_offset):
    """Run `index` with its SetTranslateInterp commands naming the descriptors in
    the block at `block_offset` of the clip, the run itself at `run_offset`."""
    probe = _load("ftanim_reloc_probe")
    run = bytearray(clip["runs"][index])
    for cmd in probe.decode_script(bytes(run), len(run), 0, native=True):
        if cmd["op"] == probe.OP_INTERP:
            desc = clip["entries"][index] + cmd["jump"] - clip["table_bytes"]
            struct.pack_into("<h", run, cmd["pc"] + 2, block_offset + desc -
                             (run_offset + cmd["pc"] + 2))
    return bytes(run)


def build(bank: pathlib.Path, dedup=True, exclude=(), fighter=None):
    """`exclude` is a set of asset ids to leave OUT of the resident pack.

    It exists to price a *split* resident pack (`plan.md` §K1 phase 3's third
    admissible route) without hand-arithmetic on per-clip means: dedup makes a
    subset's cost non-linear, so an exclusion must be re-packed to be priced.
    Every excluded id is reported in `skipped`, never dropped silently, and an
    id that is not in the bank is an error rather than a no-op.
    """
    exclude = frozenset(exclude)
    probe = _load("ftanim_reloc_probe")
    clips, skipped, splines, seen = [], [], [], set()
    all_prefixes = tuple(prefix for prefixes in FIGHTER_PREFIXES.values()
                         for prefix in prefixes)
    for path in sorted(bank.iterdir()):
        if not path.name.startswith(all_prefixes):
            continue
        if ((fighter is not None) and
                (not path.name.startswith(FIGHTER_PREFIXES[fighter]))):
            continue
        clip = read_clip(probe, path)
        if clip is None:
            skipped.append((path.name, "unreadable"))
            continue
        seen.add(clip["asset_id"])
        if clip["aobj32"]:
            skipped.append((clip["name"], "AObjEvent32 (0x%x)" % clip["asset_id"]))
            continue
        if clip["spline"]:
            # BPA2 carries command runs and a rewritten slot table, not the TraI
            # command's SYInterpDesc and its f32 knot blocks. BPS1 does carry
            # them (main adds these clips to its directory); the source file
            # stays staged in NitroFS all the same -- the Makefile's retention
            # list, beside the AObj32 exceptions. Never silent: the id lands in
            # `splines` and the report names it.
            splines.append({"id": clip["asset_id"], "name": clip["name"],
                            "descs": ["0x%x" % d for d in clip["spline_descs"]]})
            skipped.append((clip["name"],
                            "spline TraI: BPS1 only (0x%x)" % clip["asset_id"]))
            continue
        if clip["asset_id"] in exclude:
            skipped.append((clip["name"],
                            "excluded (0x%x)" % clip["asset_id"]))
            continue
        clips.append(clip)
    clips.sort(key=lambda c: c["asset_id"])
    missing = sorted(exclude - seen)
    if missing:
        raise SystemExit("--exclude-ids names %d id(s) absent from the bank: %s"
                         % (len(missing), ", ".join("0x%x" % i
                                                    for i in missing)))

    # Clip body = u16 script_count, u16 off[script_count] (word offsets into the
    # clip's own stream), then the streams. Word offsets keep the body
    # position-independent and 2-byte aligned; a clip is one contiguous run so a
    # playback touches one region.
    stream_pool = bytearray()
    pool_index = {}
    body = bytearray()
    directory = []
    dedup_hits = dedup_bytes = 0

    for clip in clips:
        runs = clip["runs"]
        local = bytearray()
        offs = []
        for run in runs:
            key = bytes(run)
            if dedup and key in pool_index:
                offs.append(pool_index[key])
                dedup_hits += 1
                dedup_bytes += len(run)
                continue
            off_words = len(stream_pool) // 2
            if dedup:
                pool_index[key] = off_words
            stream_pool += run
            offs.append(off_words)
        clip["offs"] = offs
        clip["local"] = local
        directory.append(clip)

    # With a shared pool the offsets are pool-global, so they need u32 word
    # offsets once the pool passes 128 KiB. Measured below and reported; the
    # table is emitted as u32 unconditionally so the format cannot silently
    # overflow when the bank grows.
    table = bytearray()
    for clip in directory:
        clip["table_off"] = len(table)
        for off in clip["offs"]:
            table += struct.pack("<I", off)

    header = struct.pack("<4sIIII", MAGIC, VERSION, len(directory),
                         len(table) // 4, len(stream_pool) // 2)
    dir_blob = b"".join(
        CLIP_DIR.pack(c["asset_id"], len(c["offs"]), c["table_off"],
                      sum(len(r) for r in c["runs"]))
        for c in directory)
    blob = header + dir_blob + bytes(table) + bytes(stream_pool)

    stats = {
        "bank": str(bank),
        "clips": len(directory),
        "skipped": skipped,
        "splines": splines,
        "scripts": sum(len(c["offs"]) for c in directory),
        "raw_file_bytes": sum(c["file_bytes"] for c in clips),
        "raw_payload_bytes": sum(c["payload_bytes"] for c in clips),
        "raw_table_bytes": sum(c["table_bytes"] for c in clips),
        "raw_script_bytes": sum(c["payload_bytes"] - c["table_bytes"]
                                for c in clips),
        "pack_header_bytes": len(header),
        "pack_directory_bytes": len(dir_blob),
        "pack_offset_table_bytes": len(table),
        "pack_stream_bytes": len(stream_pool),
        "pack_total_bytes": len(blob),
        "dedup": bool(dedup),
        "dedup_runs_shared": dedup_hits,
        "dedup_bytes_saved": dedup_bytes,
        "sha256": hashlib.sha256(blob).hexdigest(),
    }
    return blob, directory, stream_pool, table, stats


BLOB_MAGIC = b"BPA2"
BLOB_VERSION = 2
BLOB_HEADER = struct.Struct("<4sIIIIIIIII")   # 40 B, padded to 48 below
BLOB_DIR = struct.Struct("<HHI")              # asset_id, slot_count, table_off
BLOB_DIR_OFF = 48
assert BLOB_HEADER.size == 40 and BLOB_DIR.size == 8


def emit_blob(directory):
    """One fighter's clips as a single position-independent resident blob.

    THE CONSUMER IS `lbCommonAddFighterPartsFigatree`
    (`src/port/reloc_backend_source_shims.c:9044`), which walks ONE WORD PER
    DObj SLOT and hands each word to `ndsRelocResolvePointerFromFileBase`
    (`reloc_backend_assets.c:2850`). That resolver treats a word which is not
    already inside a known file as a BYTE OFFSET FROM THE CONTAINING FILE'S
    BASE, and refuses -- returns NULL, by design, after the 2026-08-02 shield
    freeze -- anything that resolves to an address that is not 4-byte aligned.

    Three consequences, and they are the whole format:
      * the table is per SLOT, not per distinct script (a clip has ~25 slots
        and ~19 distinct scripts; several DObjs share one script);
      * every stored word is a byte offset FROM THE BLOB BASE, so the blob is
        the "file" and one registration covers every clip in it;
      * every script start is padded to a 4-byte boundary, so the resolver's
        alignment refusal can never fire on a pack pointer.

    A slot with no relocation is emitted as 0, which `lbCommonAdd...` already
    treats as "this joint has no animation" (`anim_wait = AOBJ_ANIM_NULL`).
    `slot_stray` counts the slots where that discards a non-zero word; it is
    reported, not assumed.
    """
    stream = bytearray()
    pool = {}
    entry_off = []                    # per clip: [byte offset in stream region]
    for clip in directory:
        offs = []
        for run in clip["runs"]:
            key = bytes(run)
            if key in pool:
                offs.append(pool[key])
                continue
            while (len(stream) & 3) != 0:
                stream.append(0)
            pool[key] = len(stream)
            stream += run
            offs.append(pool[key])
        entry_off.append(offs)

    dir_bytes = BLOB_DIR.size * len(directory)
    table_off = BLOB_DIR_OFF + dir_bytes
    table_off = (table_off + 3) & ~3
    table_bytes = sum(len(c["slot_entry"]) * 4 for c in directory)
    stream_off = (table_off + table_bytes + 15) & ~15

    table = bytearray()
    dir_blob = bytearray()
    for clip, offs in zip(directory, entry_off):
        slot_table_off = table_off + len(table)
        dir_blob += BLOB_DIR.pack(clip["asset_id"], len(clip["slot_entry"]),
                                  slot_table_off)
        for idx in clip["slot_entry"]:
            table += struct.pack(
                "<I", 0 if idx is None else stream_off + offs[idx])
        clip["blob_slot_table_off"] = slot_table_off
        clip["blob_entry_off"] = [stream_off + o for o in offs]

    body = bytes(dir_blob) + bytes(b"\0" * (table_off - BLOB_DIR_OFF - dir_bytes))
    body += bytes(table)
    body += b"\0" * (stream_off - table_off - table_bytes)
    body += bytes(stream)
    while (len(body) & 15) != 0:
        body += b"\0"
    blob_bytes = BLOB_DIR_OFF + len(body)
    ids = sorted(c["asset_id"] for c in directory)
    checksum = 0
    for i in range(0, len(body) - 3, 4):
        checksum = (checksum + struct.unpack_from("<I", body, i)[0]) & 0xFFFFFFFF
    header = BLOB_HEADER.pack(BLOB_MAGIC, BLOB_VERSION, blob_bytes,
                              len(directory), BLOB_DIR_OFF, table_off,
                              stream_off, ids[0] if ids else 0,
                              ids[-1] if ids else 0, checksum)
    blob = header + b"\0" * (BLOB_DIR_OFF - len(header)) + body
    assert len(blob) == blob_bytes
    stats = {
        "blob_bytes": blob_bytes,
        "blob_clips": len(directory),
        "blob_dir_bytes": dir_bytes,
        "blob_slot_table_bytes": table_bytes,
        "blob_slots": table_bytes // 4,
        "blob_stream_bytes": len(stream),
        "blob_stray_slots": sum(c["slot_stray"] for c in directory),
        "blob_first_id": ids[0] if ids else 0,
        "blob_last_id": ids[-1] if ids else 0,
        "blob_checksum": checksum,
        "blob_sha256": hashlib.sha256(blob).hexdigest(),
    }
    return blob, stats


def verify_blob(bank: pathlib.Path, directory, blob):
    """Decode every SLOT out of the emitted blob and compare against the file.

    `verify()` above proves the deduped stream reproduces every distinct script.
    This proves the thing the runtime actually indexes: that slot i of clip c
    names the same script the file's relocation chain named for slot i, decoded
    from the blob's own bytes at the blob's own offsets, with the alignment the
    resolver demands.
    """
    probe = _load("ftanim_reloc_probe")
    mismatches = []
    checked = {"clips": 0, "slots": 0, "linked": 0, "null": 0, "commands": 0}
    for clip in directory:
        f = probe.load((bank / clip["name"]).read_bytes())
        fx = probe.fixups(f)
        probe.normalize(f, fx)
        checked["clips"] += 1
        table = clip["blob_slot_table_off"]
        for slot, idx in enumerate(clip["slot_entry"]):
            checked["slots"] += 1
            word = struct.unpack_from("<I", blob, table + slot * 4)[0]
            if idx is None:
                checked["null"] += 1
                if word != 0:
                    mismatches.append((clip["name"], slot, "expected NULL", word))
                continue
            checked["linked"] += 1
            if (word & 3) != 0 or word >= len(blob):
                mismatches.append((clip["name"], slot, "bad offset", word))
                continue
            try:
                cand = probe.decode_script(blob, len(blob), word, native=True)
            except ValueError as exc:
                mismatches.append((clip["name"], slot, "undecodable", str(exc)))
                continue
            oracle = probe.decode_script(f["data"], f["size"],
                                         clip["entries"][idx])
            o = [_cmd_key(c, oracle[0]["pc"]) for c in oracle]
            k = [_cmd_key(c, cand[0]["pc"]) for c in cand]
            checked["commands"] += len(o)
            if o != k:
                mismatches.append((clip["name"], slot, "command stream", ""))
    return mismatches, checked


STREAM_MAGIC = b"BPS1"
STREAM_VERSION = 2
STREAM_HEADER = struct.Struct("<4sIIIIIII")
# Absolute file offset, clip bytes | the bytes of the start image before it << 16.
STREAM_DIR = struct.Struct("<II")
assert STREAM_HEADER.size == 32 and STREAM_DIR.size == 8


def late_rule():
    """The pose engine's promise to itself: a clip of more than LATE_BYTES may
    start before its streams are read, for no stream of it ends or loops within
    LATE_TICKS of its start."""
    text = (pathlib.Path(__file__).resolve().parents[1] /
            "include/nds/nds_ft_pose_late.h").read_text(encoding="utf-8")
    return tuple(int(re.search(r"#define NDS_FT_POSE_LATE_%s (\d+)" % name,
                               text).group(1)) for name in ("BYTES", "TICKS"))


def run_ticks(run):
    """The tick at which a stream first ends or loops, from frame 0."""
    # Values a track of the mask carries, by command (ftanim.c).
    values = {2: 1, 3: 1, 4: 2, 5: 2, 6: 1, 7: 1, 8: 1, 9: 1, 10: 1}
    waits = {1, 2, 4, 7, 9, 14}
    at = ticks = 0
    while True:
        word, = struct.unpack_from("<H", run, at)
        op, at = word & 31, at + 2
        if op in (0, 13):
            return ticks
        if op == 12:                    # the spline it names
            at += 2
            continue
        payload = 0
        if word & 0x8000:
            payload, = struct.unpack_from("<H", run, at)
            at += 2
        at += 2 * values.get(op, 0) * bin((word >> 5) & 0x3FF).count("1")
        ticks += payload if op in waits else 0


# ---- the start image --------------------------------------------------------
#
# What a clip's first commands leave behind, for the pose engine to copy in
# (src/nds/nds_ft_pose.c, ndsFtPoseTake). On its first tick from frame 0 a
# fighter's clip writes some 78 tracks, most of them twice, and parsing that was
# the dearest part of a status change. The image lies right before the clip and
# outside its size: whoever copies a clip into a fighter's heap copies what he
# always did. The commands stay in the streams, for any other start and for the
# generic player; the engine's parser goes on behind them.
#
#   u32  IMAGE_MAGIC << 26 | streams << 20 | IMAGE_PLAYED | tracks << 12 |
#        words, this one included
#   for each 32 tracks, a bit a track, the first the top one (NdsFtPoseSet)
#     u32  the rotations that move, u32 the other tracks that can
#   for each slot with a stream, in slot order
#     u32  wait << 22 | halfwords of its commands << 15 |
#          words of its groups << 8 | tracks
#     for each group of tracks alike
#       u32  mask, id 0 the top bit | frames << 14 | IMAGE_ALT |
#            frames already played << 8 | IMAGE_FIXED | IMAGE_RECIPROCAL | kind
#       IMAGE_FIXED: a halfword a track, padded: its target, which it has now
#       and keeps; its base is the same, or with IMAGE_ALT 0
#       else, for a track: u32 base | target << 16, u32 rate base |
#       rate target << 16, or with IMAGE_ALT (Linear) its Q16 rate
#
# A track is as the engine's first evaluation leaves it, which for one that
# moves gives its base (at the start of a segment), so the engine need not make
# one; IMAGE_PLAYED marks a clip where a moving track is past its start.
IMAGE_MAGIC = 0x2B
IMAGE_PLAYED = 1 << 19
IMAGE_ALT = 1 << 13
IMAGE_FIXED = 1 << 7
IMAGE_RECIPROCAL = 1 << 3
IMAGE_UNIT = 128
# The cast's rows lie resident, with three bits for these.
IMAGE_MAX = 7 * IMAGE_UNIT
KIND_STEP, KIND_LINEAR, KIND_CUBIC = 5, 6, 7
# The value shifts into Q12 (sNdsFtPoseShiftVal), for a Linear track's rate.
VALUE_SHIFTS = (3, 3, 3, 0, 10, 10, 10, 0, 0, 0)


class NoImage(Exception):
    """This clip starts by the parser."""


def _s16(word):
    return word - 0x10000 if word & 0x8000 else word


def _start_tracks(run):
    """ndsFtPoseParseWhole and ndsFtPoseKeys at wait 0: -> (tracks in the order
    they are made, the wait after the last command, halfwords read)."""
    words = struct.unpack("<%dH" % (len(run) // 2), run[:len(run) & ~1])
    at = wait = 0
    tracks = {}
    while wait <= 0:
        op, mask, toggle = words[at] & 31, (words[at] >> 5) & 0x3FF, words[at] >> 15
        at += 1
        if op in (0, 12, 13) or op > 13:
            raise NoImage("ends, loops, names a spline or sets flags at once")
        payload = 0
        if toggle:
            payload = words[at]
            at += 1
        for i in range(10) if op != 1 else ():
            if not (mask >> i) & 1:
                continue
            if i == 3:
                raise NoImage("a spline track")
            t = tracks.setdefault(i, {"kind": 0, "base": 0, "target": 0,
                                      "rates": [0, 0], "line": 0, "length": (1, 1),
                                      "played": 0})
            if op == 11:
                t["played"] += payload
                continue
            if op != 6:
                value = _s16(words[at])
                at += 1
                if t["kind"] == 0 and payload:
                    raise NoImage("a first key that starts from the joint")
                t["base"], t["target"], t["played"] = t["target"], value, 0
            if op in (4, 5, 6):
                rate = _s16(words[at])
                at += 1
                if i >= 7:              # Q13 to Q12, half away from zero
                    rate = (1 if rate >= 0 else -1) * ((abs(rate) + 1) >> 1)
            if op == 6:
                t["rates"][1] = rate
            elif op in (4, 5, 7, 8):
                t["kind"] = KIND_CUBIC
                t["rates"] = [t["rates"][1], rate if op in (4, 5) else 0]
                if payload:
                    t["length"] = (1, payload)
            else:
                t["rates"] = [0, 0]
                t["kind"] = KIND_LINEAR if op in (2, 3) else KIND_STEP
                if op in (9, 10):
                    t["length"] = (0, payload)
                elif payload:
                    d = ((t["target"] - t["base"]) << VALUE_SHIFTS[i]) << 4
                    half = payload >> 1
                    t["line"] = (-((-d + half) // payload) if d < 0 else
                                 (d + half) // payload)
        if op in (1, 2, 4, 7, 9):
            wait += payload
    return tracks, wait, at


def _start_group(i, t):
    """One track -> (its group's word without the mask, its values)."""
    kind, (reciprocal, frames), played = t["kind"], t["length"], t["played"]
    if kind == 0 or (kind != KIND_LINEAR and t["line"]):
        raise NoImage("a track half written")
    third = (t["line"] & 0xFFFFFFFF if kind == KIND_LINEAR else
             (t["rates"][0] & 0xFFFF) | (t["rates"][1] & 0xFFFF) << 16)
    if frames > 255 or played > 31:
        raise NoImage("a longer segment than the image counts")
    group = (kind | (IMAGE_RECIPROCAL if reciprocal else 0) | frames << 14 |
             played << 8)
    # What the engine's first evaluation finds fixed (ndsFtPosePlay, .Lother).
    taken = kind == KIND_STEP and frames <= played
    if third or not (taken or (kind == KIND_LINEAR) or
                     (kind == KIND_CUBIC and t["base"] == t["target"])):
        return (group | (IMAGE_ALT if kind == KIND_LINEAR else 0),
                ((t["base"] & 0xFFFF) | (t["target"] & 0xFFFF) << 16, third))
    if t["base"] != t["target"]:
        if t["base"] or not taken:
            raise NoImage("a fixed track with two ends")
        group |= IMAGE_ALT
    return group | IMAGE_FIXED, (t["target"] & 0xFFFF,)


def start_image(clip, slots, most=IMAGE_MAX):
    """The start image of the clip image `clip`, padded; b"" for one without."""
    body, sets, streams, count, flags = [], [], 0, 0, 0
    late_ticks = late_rule()[1]
    try:
        for slot in range(slots):
            offset, = struct.unpack_from("<I", clip, slot * 4)
            if offset == 0:
                continue
            if run_ticks(clip[offset:]) <= late_ticks:
                raise NoImage("a stream that is soon over")
            tracks, wait, halfwords = _start_tracks(clip[offset:])
            groups = {}
            for i, t in sorted(tracks.items()):
                word, values = _start_group(i, t)
                groups.setdefault(word, []).append((i, values))
            words = []
            for word, members in groups.items():
                words.append(word | sum(1 << (31 - i) for i, _ in members))
                if word & IMAGE_FIXED:
                    halves = [v for _, (v,) in members] + [0]
                    words += [halves[k] | halves[k + 1] << 16
                              for k in range(0, len(members), 2)]
                    sets += [None] * len(members)
                    continue
                if (word >> 8) & 31:
                    flags = IMAGE_PLAYED
                for i, pair in members:
                    words += pair
                    sets.append((word & 7) != KIND_CUBIC or i > 2)
            if len(words) > 63 or halfwords > 127 or wait > 1023:
                raise NoImage("a joint past the image's fields")
            body += [wait << 22 | halfwords << 15 | len(words) << 8 |
                     len(tracks)] + words
            streams += 1
            count += len(tracks)
        if count > 127 or streams > 63:
            raise NoImage("more tracks than the image counts")
    except NoImage:
        return b""
    out = []
    for k in range(0, count, 32):
        out += [sum(1 << (31 - n) for n, other in enumerate(sets[k:k + 32])
                    if other is which) for which in (False, True)]
    out += body
    image = struct.pack("<%dI" % (len(out) + 1), IMAGE_MAGIC << 26 |
                        streams << 20 | flags | count << 12 | (len(out) + 1), *out)
    image += bytes(-len(image) % IMAGE_UNIT)
    return image if len(image) <= most else b""


def check_start_image(clip, slots, image):
    """The image against the source parser's host model (ftanim_script_model),
    which shares no code with start_image: -> [] or what differs."""
    probe, model = _load("ftanim_reloc_probe"), _load("ftanim_script_model")
    words = struct.unpack("<%dI" % (len(image) // 4), image)
    count, streams, bad = (words[0] >> 12) & 127, 0, []
    if words[0] >> 26 != IMAGE_MAGIC:
        return ["header"]
    at, track = 1 + 2 * ((count + 31) // 32), 0
    for slot in range(slots):
        offset, = struct.unpack_from("<I", clip, slot * 4)
        if offset == 0:
            continue
        streams += 1
        head, at = words[at], at + 1
        end = at + ((head >> 8) & 63)
        got = {}
        while at < end:
            group, at = words[at], at + 1
            ids = [i for i in range(10) if (group >> (31 - i)) & 1]
            for n, i in enumerate(ids):
                third = 0
                if group & IMAGE_FIXED:
                    target = (words[at + n // 2] >> (16 * (n & 1))) & 0xFFFF
                    base = 0 if group & IMAGE_ALT else target
                    in_set = (0, 0)
                else:
                    base, target, third = words[at] & 0xFFFF, words[at] >> 16, words[at + 1]
                    at += 2
                    in_set = ((1, 0) if i < 3 and (group & 7) == KIND_CUBIC else (0, 1))
                if in_set != tuple((words[1 + 2 * (track // 32) + k] >> (31 - track % 32))
                                   & 1 for k in (0, 1)):
                    bad.append((slot, i, "set"))
                track += 1
                got[i] = (group & 7, _s16(base), _s16(target), third,
                          bool(group & IMAGE_RECIPROCAL), (group >> 14) & 255,
                          (group >> 8) & 31, bool(group & IMAGE_FIXED))
            if group & IMAGE_FIXED:
                at += (len(ids) + 1) // 2
        if at != end or len(got) != head & 15:
            bad.append((slot, "words"))
        cmds = probe.decode_script(clip, len(clip), offset, native=True)
        run = model.run_commands(cmds)
        step = next((k for k, w in enumerate(run.waits) if w > 0), None)
        if step is None or run.waits[step] != head >> 22:
            bad.append((slot, "wait"))
            continue
        if cmds[step + 1]["pc"] != offset + 2 * ((head >> 15) & 127):
            bad.append((slot, "cursor"))
        for i, s in enumerate(run.states[step][2]):
            kind, base, target, rate_base, rate_target, length, invert, _ = s
            if (i in got) != (kind != model.KIND_NONE):
                bad.append((slot, i, "track"))
            if i not in got or kind == model.KIND_NONE:
                continue
            g = got[i]
            same = invert == (1.0 / g[5] if g[4] else float(g[5]))
            still = base == target and rate_base == 0 and rate_target == 0
            if kind == model.KIND_LINEAR:
                scale = 1 << (VALUE_SHIFTS[i] + 4)
                line = g[3] - (1 << 32) if g[3] >> 31 else g[3]
                same = same and abs(line - rate_base * scale) <= 0.5
            elif kind == model.KIND_CUBIC:
                k = 0.5 if i >= 7 else 1.0
                same = same and (abs(_s16(g[3] & 0xFFFF) - rate_base * k) <= 0.5 and
                                 abs(_s16(g[3] >> 16) - rate_target * k) <= 0.5)
            else:
                same = same and g[3] == 0
                still = invert <= length + 1.0
            if not same or (g[0], g[1], g[2]) != (kind, base, target) or (
                    length != -1.0 + g[6]) or g[7] != still or (
                    g[6] and not still and not words[0] & IMAGE_PLAYED):
                bad.append((slot, i, g, s))
    if track != count or streams != (words[0] >> 20) & 63 or at != words[0] & 1023:
        bad.append("counts")
    return bad


def emit_stream_pack(directory, image_max=IMAGE_MAX):
    """Every source-normalized clip as one independently readable ROM range.

    Unlike BPA2 this pack is never resident. A miss reads exactly one compact
    clip into the fighter's existing figatree heap, registers that heap as the
    loaded-file range, and returns its slot table. Each slot word is a byte
    offset from the clip base, so no byte swap, threaded relocation or AObj16
    normalization remains at runtime. Scripts deduplicate only within a clip;
    cross-clip sharing would turn one acquisition back into scattered reads.
    """
    ids = sorted(c["asset_id"] for c in directory)
    if not ids:
        raise SystemExit("stream pack has no clips")
    first_id, last_id = ids[0], ids[-1]
    dense_count = last_id - first_id + 1
    dir_off = STREAM_HEADER.size
    data_off = (dir_off + dense_count * STREAM_DIR.size + 15) & ~15
    blob = bytearray(data_off)
    dense = [(0, 0)] * dense_count
    local_dedup_runs = local_dedup_bytes = 0
    payload_bytes = 0
    max_clip_bytes = 0
    image_clips = image_bytes = 0
    late_bytes, late_ticks = late_rule()

    for clip in directory:
        table_bytes = len(clip["slot_entry"]) * 4
        stream = bytearray()
        pool = {}
        run_offsets = []
        if clip.get("spline"):
            # Where the block lands: past runs that are not shared, for two that
            # name the same descriptor do so from different places.
            at = table_bytes
            for run in clip["runs"]:
                at = ((at + 3) & ~3) + len(run)
            block_off = clip["stream_block_off"] = (at + 3) & ~3
            runs = []
            at = table_bytes
            for index, run in enumerate(clip["runs"]):
                at = (at + 3) & ~3
                runs.append(spline_run(clip, index, at, block_off))
                at += len(run)
        else:
            runs = clip["runs"]
        for run_index, run in enumerate(runs):
            key = (run_index if clip.get("spline") else 0, bytes(run))
            if key in pool:
                run_offsets.append(pool[key])
                local_dedup_runs += 1
                local_dedup_bytes += len(run)
                continue
            while (len(stream) & 3) != 0:
                stream.append(0)
            offset = table_bytes + len(stream)
            pool[key] = offset
            run_offsets.append(offset)
            stream += run

        if clip.get("spline"):
            while (len(stream) & 3) != 0:
                stream.append(0)
            if table_bytes + len(stream) != block_off:
                raise SystemExit("%s: the spline block moved" % clip["name"])
            stream += clip["spline_block"]

        table = bytearray()
        for index in clip["slot_entry"]:
            table += struct.pack("<I", 0 if index is None else
                                 run_offsets[index])
        clip_blob = table + stream
        clip_bytes = len(clip_blob)
        # The resident directory rounds a size up to 16 (the cast's pack, whose
        # payloads are whole 16 bytes).
        whole_bytes = (clip_bytes + 15) & ~15
        if clip_bytes > clip["payload_bytes"]:
            raise SystemExit(
                "%s compact stream grew beyond its source heap: %d > %d" %
                (clip["name"], clip_bytes, clip["payload_bytes"]))
        if whole_bytes > late_bytes and any(
                run_ticks(bytes(run)) <= late_ticks for run in clip["runs"]):
            raise SystemExit(
                "%s has %d bytes and a stream that is over within %d ticks: "
                "raise NDS_FT_POSE_LATE_BYTES (include/nds/nds_ft_pose_late.h)" %
                (clip["name"], clip_bytes, late_ticks))
        image = start_image(clip_blob, table_bytes // 4, image_max)
        bad = check_start_image(clip_blob, table_bytes // 4, image) if image else []
        if bad:
            raise SystemExit("%s: the start image is not what the parser leaves: %r"
                             % (clip["name"], bad[:4]))
        image_clips += bool(image)
        image_bytes += len(image)
        blob += image
        clip_off = len(blob)
        blob += clip_blob
        while (len(blob) & 15) != 0:
            blob.append(0)
        dense[clip["asset_id"] - first_id] = (clip_off,
                                              clip_bytes | len(image) << 16)
        clip["stream_clip_off"] = clip_off
        clip["stream_clip_bytes"] = clip_bytes
        payload_bytes += clip_bytes
        max_clip_bytes = max(max_clip_bytes, clip_bytes)

    blob_bytes = len(blob)
    header = STREAM_HEADER.pack(
        STREAM_MAGIC, STREAM_VERSION, blob_bytes, len(directory), first_id,
        last_id, dir_off, data_off)
    blob[:STREAM_HEADER.size] = header
    for i, row in enumerate(dense):
        STREAM_DIR.pack_into(blob, dir_off + i * STREAM_DIR.size, *row)
    stats = {
        "stream_bytes": blob_bytes,
        "stream_clips": len(directory),
        "stream_first_id": first_id,
        "stream_last_id": last_id,
        "stream_dense_entries": dense_count,
        "stream_directory_bytes": dense_count * STREAM_DIR.size,
        "stream_payload_bytes": payload_bytes,
        "stream_max_clip_bytes": max_clip_bytes,
        "stream_image_clips": image_clips,
        "stream_image_bytes": image_bytes,
        "stream_local_dedup_runs": local_dedup_runs,
        "stream_local_dedup_bytes": local_dedup_bytes,
        "stream_sha256": hashlib.sha256(blob).hexdigest(),
    }
    return bytes(blob), stats


def verify_stream_pack(bank: pathlib.Path, directory, blob):
    """Decode every emitted slot at its final file offset against BattleShip."""
    probe = _load("ftanim_reloc_probe")
    mismatches = []
    checked = {"clips": 0, "slots": 0, "linked": 0, "null": 0,
               "commands": 0}
    fields = STREAM_HEADER.unpack_from(blob, 0)
    magic, version, blob_bytes, clip_count, first_id, last_id, dir_off, _ = fields
    if ((magic != STREAM_MAGIC) or (version != STREAM_VERSION) or
            (blob_bytes != len(blob)) or (clip_count != len(directory))):
        return [("header", fields)], checked

    for clip in directory:
        row = dir_off + (clip["asset_id"] - first_id) * STREAM_DIR.size
        clip_off, clip_bytes = STREAM_DIR.unpack_from(blob, row)
        clip_bytes &= 0xFFFF
        if ((clip["asset_id"] > last_id) or
                (clip_off != clip["stream_clip_off"]) or
                (clip_bytes != clip["stream_clip_bytes"]) or
                (clip_off + clip_bytes > len(blob))):
            mismatches.append((clip["name"], "directory", clip_off,
                               clip_bytes))
            continue
        checked["clips"] += 1
        for slot, index in enumerate(clip["slot_entry"]):
            checked["slots"] += 1
            word = struct.unpack_from("<I", blob,
                                      clip_off + slot * 4)[0]
            if index is None:
                checked["null"] += 1
                if word != 0:
                    mismatches.append((clip["name"], slot,
                                       "expected NULL", word))
                continue
            checked["linked"] += 1
            if ((word & 3) != 0) or (word >= clip_bytes):
                mismatches.append((clip["name"], slot, "bad offset", word))
                continue
            try:
                cand = probe.decode_script(blob, clip_off + clip_bytes,
                                           clip_off + word, native=True)
            except ValueError as exc:
                mismatches.append((clip["name"], slot, "undecodable",
                                   str(exc)))
                continue
            source_run = clip["runs"][index]
            try:
                oracle = probe.decode_script(source_run, len(source_run), 0,
                                             native=True)
            except ValueError as exc:
                mismatches.append((clip["name"], slot,
                                   "source run undecodable", str(exc)))
                continue
            if clip.get("spline"):
                # A descriptor by its place in the block, on both sides.
                block = clip_off + clip["stream_block_off"]
                if (blob[block:block + len(clip["spline_block"])] !=
                        clip["spline_block"]):
                    mismatches.append((clip["name"], slot, "spline block", ""))
                for cmds, shift in (
                        (oracle, clip["entries"][index] - clip["table_bytes"] +
                         oracle[0]["pc"]), (cand, cand[0]["pc"] - block)):
                    for c in cmds:
                        if c["op"] == probe.OP_INTERP:
                            c["jump"] += shift
            o = [_cmd_key(c, oracle[0]["pc"]) for c in oracle]
            k = [_cmd_key(c, cand[0]["pc"]) for c in cand]
            checked["commands"] += len(o)
            if o != k:
                mismatches.append((clip["name"], slot, "command stream", ""))
    return mismatches, checked


def verify(bank: pathlib.Path, directory, stream_pool, table):
    """Phase 4. Decode every clip OUT OF THE PACK and compare against the
    existing parser semantics, driven through slice 32's proven host model.

    The comparison is not "same bytes" -- that would be a tautology. Each side
    is DECODED: the oracle from the O2R file through the ROM's own pipeline, the
    candidate from the pack's stream through the same decoder, and both are then
    RUN through `ftanim_script_model` so duration, per-track key values,
    interpolation kind, joint/channel target, event ordering and end/loop
    behaviour are all compared as executed semantics, not as storage.
    """
    probe = _load("ftanim_reloc_probe")
    model = _load("ftanim_script_model")

    mismatches = []
    checked = {"clips": 0, "scripts": 0, "commands": 0, "states": 0,
               "callbacks": 0, "payload_words": 0}
    corpus = hashlib.sha256()

    for clip in directory:
        path = bank / clip["name"]
        oracle_scripts = probe.scripts_in(path)
        checked["clips"] += 1
        if len(oracle_scripts) != len(clip["offs"]):
            mismatches.append((clip["name"], "script count",
                               len(oracle_scripts), len(clip["offs"])))
            continue
        for ordinal, oracle_cmds in enumerate(oracle_scripts):
            off_words = struct.unpack_from("<I", table,
                                           clip["table_off"] + ordinal * 4)[0]
            where = "%s script %d" % (clip["name"], ordinal)
            checked["scripts"] += 1
            # A corrupt pack must produce a COUNTED mismatch, not a traceback a
            # caller could mistake for a broken tool. Proven by the two
            # falsifiers in BATTLEPACK_ANIMATION.md: a flipped stream byte and a
            # shifted offset both land here.
            try:
                cand_cmds = probe.decode_script(stream_pool, len(stream_pool),
                                                off_words * 2, native=True)
            except ValueError as exc:
                mismatches.append((where, "undecodable", str(exc), ""))
                continue

            # 1. the command stream itself: opcode, flags, payload bits, and
            #    every per-track target word, in order.
            o_norm = [_cmd_key(c, oracle_cmds[0]["pc"]) for c in oracle_cmds]
            c_norm = [_cmd_key(c, cand_cmds[0]["pc"]) for c in cand_cmds]
            checked["commands"] += len(o_norm)
            checked["payload_words"] += sum(
                len(c["targets"]) for c in oracle_cmds)
            if o_norm != c_norm:
                mismatches.append((where, "command stream",
                                   o_norm[:4], c_norm[:4]))
                continue

            # 2. the EXECUTED semantics: per-track state after every command,
            #    the wait timeline, and the callback (event) ordering.
            o_run = model.run_commands(oracle_cmds)
            c_run = model.run_commands(cand_cmds)
            # Callback entries carry the absolute PC of the command that fired
            # them, and the two sides sit at different base addresses BY
            # CONSTRUCTION -- that is the whole point of a position-independent
            # pack. Rebasing is what makes this a test of ORDERING and TAGS
            # rather than of storage addresses; without it every script
            # "mismatches" and the run says nothing.
            o_key = _run_key(o_run, oracle_cmds[0]["pc"])
            c_key = _run_key(c_run, cand_cmds[0]["pc"])
            checked["states"] += len(o_run.states)
            checked["callbacks"] += len(o_run.callbacks)
            if o_key != c_key:
                mismatches.append((where, "executed semantics", "see run", ""))
                continue
            corpus.update(("%s|" % where).encode())
            corpus.update(repr(o_key).encode())

    return mismatches, checked, corpus.hexdigest()


def _cmd_key(cmd, base):
    """A command, made comparable across two different base addresses."""
    return (cmd["op"], cmd["flags"], cmd["payload"],
            tuple(cmd["targets"]),
            None if cmd["jump"] is None else cmd["jump"] - base,
            cmd["cyclic"])


def _bits(v):
    if v is None or isinstance(v, (str, tuple, int)):
        return v
    return struct.pack("<d", float(v))


def _run_key(run, base):
    return ([(op, tuple(tuple(_bits(f) for f in snap) for snap in tracks))
             for _pc, op, tracks in run.states],
            [(pc - base, tag) for pc, tag in run.callbacks],
            _bits(run.anim_wait), run.flags,
            [_bits(w) for w in getattr(run, "waits", [])])


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bank", type=pathlib.Path, default=DEFAULT_BANK)
    ap.add_argument("--out", type=pathlib.Path)
    ap.add_argument("--json", type=pathlib.Path)
    ap.add_argument("--verify", action="store_true")
    ap.add_argument("--no-dedup", action="store_true")
    ap.add_argument("--fighter", choices=sorted(FIGHTER_RANGES),
                    help="pack ONE fighter's clips; the resident pack is one "
                         "blob per fighter because the two RAM pools are "
                         "separate and neither holds both")
    ap.add_argument("--items-off", action="store_true",
                    help="drop the 38 item-flavoured clips proven unreachable "
                         "in the P1 battle ELF")
    ap.add_argument("--blob-out", type=pathlib.Path,
                    help="emit the resident BPA2 blob (per-slot figatree "
                         "tables, blob-relative byte offsets) to this path")
    ap.add_argument("--stream-out", type=pathlib.Path,
                    help="emit the direct-ROM BPS1 pack: one compact, "
                         "source-normalized range per clip")
    ap.add_argument("--exclude-ids", default="",
                    help="comma-separated asset ids (0x… or decimal) to leave "
                         "out of the resident pack; priced by re-packing, not "
                         "by subtracting a mean")
    args = ap.parse_args()

    exclude = set(int(tok, 0) for tok in args.exclude_ids.split(",")
                  if tok.strip())
    if args.items_off:
        exclude |= set(ITEM_IDS)
    if args.fighter:
        exclude &= set(FIGHTER_RANGES[args.fighter])
    exclude = frozenset(exclude)

    if not args.bank.is_dir():
        print("SKIP: %s absent" % args.bank)
        return 0

    blob, directory, pool, table, stats = build(args.bank,
                                                 dedup=not args.no_dedup,
                                                 exclude=exclude,
                                                 fighter=args.fighter)
    print("bank                    : %s" % stats["bank"])
    print("clips (AObj16)          : %d" % stats["clips"])
    print("scripts (entry points)  : %d" % stats["scripts"])
    print("raw file bytes          : %d" % stats["raw_file_bytes"])
    print("raw payload bytes       : %d" % stats["raw_payload_bytes"])
    print("  of which pointer table: %d" % stats["raw_table_bytes"])
    print("  of which script stream: %d" % stats["raw_script_bytes"])
    print("pack header             : %d" % stats["pack_header_bytes"])
    print("pack clip directory     : %d" % stats["pack_directory_bytes"])
    print("pack offset table       : %d" % stats["pack_offset_table_bytes"])
    print("pack stream             : %d" % stats["pack_stream_bytes"])
    print("PACK TOTAL              : %d bytes (%.1f%% of raw payload)"
          % (stats["pack_total_bytes"],
             100.0 * stats["pack_total_bytes"] / stats["raw_payload_bytes"]))
    print("identical script runs shared : %d (%d bytes saved)"
          % (stats["dedup_runs_shared"], stats["dedup_bytes_saved"]))
    print("sha256                  : %s" % stats["sha256"])
    for name, why in stats["skipped"]:
        print("   skipped %-18s %s" % (name, why))
    for row in stats.get("splines", []):
        print("   spline  %-18s id 0x%x, desc(s) %s -- keep its O2R source "
              "file staged (Makefile retention list)" %
              (row["name"], row["id"], ",".join(row["descs"])))

    if args.verify:
        mismatches, checked, corpus = verify(args.bank, directory, pool, table)
        print("\nEQUIVALENCE (Phase 4)")
        print("  clips decoded        : %d" % checked["clips"])
        print("  scripts compared     : %d" % checked["scripts"])
        print("  commands compared    : %d" % checked["commands"])
        print("  per-track states     : %d" % checked["states"])
        print("  event callbacks      : %d" % checked["callbacks"])
        print("  target words         : %d" % checked["payload_words"])
        print("  corpus hash          : %s" % corpus)
        print("  MISMATCHES           : %d" % len(mismatches))
        for row in mismatches[:8]:
            print("     %s" % (row,))
        stats["verify"] = {"mismatches": len(mismatches), "corpus": corpus,
                           **checked}
        if mismatches:
            print("FAIL: the pack is not equivalent to the file pipeline.")
            if args.json:
                args.json.parent.mkdir(parents=True, exist_ok=True)
                args.json.write_text(json.dumps(stats, indent=1))
            return 1
        print("BATTLEPACK_ANIM_EQUIVALENCE=PASS  mismatch = 0")

    if args.blob_out:
        resident, bstats = emit_blob(directory)
        stats.update(bstats)
        print("\nRESIDENT BLOB (BPA2)")
        for key in ("blob_bytes", "blob_clips", "blob_slots",
                    "blob_dir_bytes", "blob_slot_table_bytes",
                    "blob_stream_bytes", "blob_stray_slots"):
            print("  %-22s : %d" % (key, bstats[key]))
        print("  %-22s : 0x%x .. 0x%x" % ("asset id range",
                                          bstats["blob_first_id"],
                                          bstats["blob_last_id"]))
        print("  %-22s : 0x%08x" % ("checksum", bstats["blob_checksum"]))
        print("  %-22s : %s" % ("sha256", bstats["blob_sha256"]))
        bad, checked = verify_blob(args.bank, directory, resident)
        print("  slots checked          : %d (%d linked, %d null), %d commands"
              % (checked["slots"], checked["linked"], checked["null"],
                 checked["commands"]))
        print("  SLOT MISMATCHES        : %d" % len(bad))
        for row in bad[:8]:
            print("     %s" % (row,))
        stats["verify_blob"] = {"mismatches": len(bad), **checked}
        if bad:
            print("FAIL: the resident blob does not reproduce the file's "
                  "slot -> script mapping.")
            return 1
        print("BATTLEPACK_BLOB_EQUIVALENCE=PASS  slot mismatch = 0")
        args.blob_out.parent.mkdir(parents=True, exist_ok=True)
        args.blob_out.write_bytes(resident)
        print("wrote %s (%d bytes)" % (args.blob_out, len(resident)))

    if args.stream_out:
        probe = _load("ftanim_reloc_probe")
        directory = sorted(
            directory + [read_clip(probe, args.bank / row["name"])
                         for row in stats.get("splines", [])],
            key=lambda c: c["asset_id"])
        stream_blob, sstats = emit_stream_pack(directory)
        stats.update(sstats)
        print("\nDIRECT-ROM STREAM PACK (BPS1)")
        for key in ("stream_bytes", "stream_clips", "stream_dense_entries",
                    "stream_directory_bytes", "stream_payload_bytes",
                    "stream_max_clip_bytes", "stream_image_clips",
                    "stream_image_bytes", "stream_local_dedup_runs",
                    "stream_local_dedup_bytes"):
            print("  %-28s : %d" % (key, sstats[key]))
        print("  %-28s : 0x%x .. 0x%x" %
              ("asset id range", sstats["stream_first_id"],
               sstats["stream_last_id"]))
        print("  %-28s : %s" % ("sha256", sstats["stream_sha256"]))
        bad, checked = verify_stream_pack(args.bank, directory, stream_blob)
        print("  slots checked              : %d (%d linked, %d null), %d commands" %
              (checked["slots"], checked["linked"], checked["null"],
               checked["commands"]))
        print("  STREAM MISMATCHES          : %d" % len(bad))
        for row in bad[:8]:
            print("     %s" % (row,))
        stats["verify_stream"] = {"mismatches": len(bad), **checked}
        if bad:
            print("FAIL: direct-ROM stream pack differs from source clips.")
            return 1
        print("BATTLEPACK_STREAM_EQUIVALENCE=PASS  slot mismatch = 0")
        args.stream_out.parent.mkdir(parents=True, exist_ok=True)
        args.stream_out.write_bytes(stream_blob)
        print("wrote %s (%d bytes)" %
              (args.stream_out, len(stream_blob)))

    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_bytes(blob)
        print("\nwrote %s (%d bytes)" % (args.out, len(blob)))
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(stats, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
