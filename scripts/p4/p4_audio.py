#!/usr/bin/env python3
"""P4 audio: a Remix content's sounds as a DS FGM extension pack.

Smash Remix adds each fighter's voices with FGM.asm's
``add_sound(name, sample_rate, fgm_type, reverb, fgm_length)``: a VADPCM
``.aifc`` in the donor tree, one new FGM id (bass prints "Added <name>" /
"FGM_ID: 0x..." for each), and one of three microcode templates -- voice,
chant (a crowd chant) or sleep. BattleShip's own decoders
(``decomp/BattleShip-main/decomp/tools/extract_fgm.py``) read those
templates as the same UCD and articulation programs the vanilla cues use (a
chant is PublicFox's program), so every DS parameter here comes from the
vanilla pack's own formulas (``scripts/sfx/render-audio-fgm-phase-pack.py``):
the channel rate from the articulation pitch and the note, the channel
volume from the UCD and articulation volumes, the pause bit from the UCD,
and the same IMA-ADPCM encoder.

A cue FGM.asm adds with ``add_fgm`` replays the sample of one it added before
at another note (Lanky's grunts), or runs its own program over a vanilla
sample or articulation (Roy's down-special charge, Marth's tipper): that one
is baked by the vanilla pack's program renderer, root and forks mixed.

One choice is the DS's own: Remix's automatic note length (the file size /
177) is shorter than most of its voice samples; on the N64 the voice rings
out through its envelope's release after the note ends. The DS cue plays the
whole sample (its duration is at least the sample's).

Every sound id a build can ask for that neither the vanilla pack nor these
rows carry is added too (played_sound_ids: the original's scripts, attributes
and C, each enabled content's scripts, attributes, tables and ported code, and
Kirby's scripts for its power): a Remix id from its FGM.asm row,
whatever folder declares it; a vanilla id rendered from the vanilla tables by
the vanilla pack's full-program renderer, or, when its program only forks
another cue, an alias row. A sound without a cue is silent in the game and
nothing there says so, so one that is left stops the build.

Output (ROM-derived, so under the ignored build tree only): ``fgm_p4.bin``
in the vanilla pack's layout with magic ``FGP4`` -- header, 32-byte entries,
IMA bodies on 32-byte boundaries -- and ``fgm_p4.json`` with each cue's
derivation.

    python scripts/p4/p4_audio.py --staging builds/p4-staging/remix-5e04fe7 \
        --content FALCO [--content WOLF ...] --out builds/<build>/p4/audio \
        --export-root builds/p4-staging/export
"""
from __future__ import annotations

import argparse
import subprocess
from concurrent.futures import ThreadPoolExecutor
import os
import hashlib
import importlib.util
import json
import math
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RENDERER = ROOT / "scripts" / "sfx" / "render-audio-fgm-phase-pack.py"
BGM_RENDERER = ROOT / "scripts" / "sfx" / "bgm" / "render-audio-bgm.py"
GENERATOR = ROOT / "scripts" / "p4" / "generate_p4_fighter.py"
# The DS's BGM tracks reach nSYAudioBGM ids below this; a content's victory
# id at or above it is a Remix song (MIDI.asm).
VANILLA_BGM_COUNT = 0x2F
BGM_NO_LOOP = 0xFFFFFFFF
EXTRACT_FGM = ROOT / "decomp" / "BattleShip-main" / "decomp" / "tools" / "extract_fgm.py"

PACK_MAGIC = b"FGP4"
PACK_VERSION = 1
FLAG_PAUSE_WITH_GAME = 1 << 1
# A Remix cue may exceed the vanilla pack's single-cue bound (Ganondorf's
# victory laugh is 88 KB of IMA). The runtime places any cue its 160 KiB
# arena can hold; one above two 32 KiB async reads is read synchronously
# (nds_audio_fgm.c ndsAudioFgmFillAsync's fallback).
P4_MAX_CUE_IMA_BYTES = 96 * 1024

# FGM.asm: rate bytes and template types.
SAMPLE_RATES = {0x20: "SAMPLE_RATE_16000", 0x60: "SAMPLE_RATE_32000"}
FGM_TYPES = {"FGM_TYPE_VOICE": 0, "FGM_TYPE_CHANT": 1, "FGM_TYPE_SLEEP": 2}

sys.path.insert(0, str(Path(__file__).resolve().parent))
import p4_contents  # noqa: E402

# Per Remix name: the content's directory in FGM.asm paths ("Falco/sounds/66"),
# which is its registry title, and its export directory (its registry name).
# The folder FGM.asm's add_sound rows name: the title, or EXTRA's
# ../build/extra_characters/<folder> (contents.json `sounds`).
# Keyed by token (the Remix name, or an authored content's NAME): an authored
# content (P6) has its base's sounds until its spec maps its own (A8), so its
# token names the base's folder, and a build with both packs it once.
_REGISTRY = p4_contents.load_registry()
SOURCES = {p4_contents.token(row): p4_contents.source_row(row, _REGISTRY)["remix"]
           for row in _REGISTRY}
CONTENT_DIRS = {row["remix"]: row.get("sounds", row["title"]) for row in _REGISTRY if "remix" in row}
EXPORT_DIRS = {p4_contents.token(row): row["name"] for row in _REGISTRY}


def load_module(path: Path, name: str):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot import {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def fgm_ids(bass_out: str) -> dict[str, list[int]]:
    """bass.out's "Added <name>" / "FGM_ID: 0x..." pairs, per name in
    declaration order: one name can be added more than once (Ganondorf's
    ten PLACEHOLDER sounds), each time with its own id."""
    ids: dict[str, list[int]] = {}
    # A name may hold spaces (Ganondorf's "Ganondorf/sounds/53 deflectsound2").
    for match in re.finditer(r"Added ([^\n]+?)[ \t]*\nFGM_ID: 0x([0-9A-Fa-f]+)", bass_out):
        ids.setdefault(match.group(1), []).append(int(match.group(2), 16))
    return ids


# Sounds a content's ported code plays that FGM.asm adds outside its folder,
# where the code names the first: Peach's Mr. Saturn (items/MrSaturn.asm plays
# 0x5FD plus 0 to 2), his voice and two add_fgm cues of it at other notes.
EXTRA_SOUNDS = {"PEACH": ("sounds/misc/mr_saturn_1", "mr_saturn_2", "mr_saturn_3")}

# FGM.asm's first new FGM id and its first new articulation.
ORIGINAL_FGM_COUNT = 0x2B7
ORIGINAL_SFX_FGM_COUNT = 0x1D0
PROGRAM_TYPE = "FGM_TYPE_PROGRAM"
SOUND_CALL_RE = re.compile(
    r"^[ \t]*(add_sound|add_sound_advanced|add_fgm|reserve_fgm)\(([^\n]*?)\)[ \t]*(?://[^\n]*)?$", re.M)


def sound_table(fgm_asm: str, ids: dict[str, list[int]]) -> dict[int, dict]:
    """FGM.asm's sounds by FGM id.

    Its calls are counted as bass counts them: each takes the next FGM id, and
    each brings an articulation of its own, the next of those -- but an
    add_fgm that names one (its sfx_id): a vanilla one, or by its number that
    of a sound added before, whose sample it then plays. `ids` (fgm_ids) is
    what bass printed: a sound that is not where it says stops the build."""
    table: dict[int, dict] = {}
    articulations: dict[int, dict] = {}
    seen: dict[str, int] = {}
    fgm_id = ORIGINAL_FGM_COUNT - 1
    for match in SOUND_CALL_RE.finditer(fgm_asm):
        call, args = match.group(1), [a.strip() for a in match.group(2).split(",")]
        fgm_id += 1
        if call == "reserve_fgm":
            continue
        named = None
        if call == "add_sound":
            name, rate, kind, reverb, length = args
            if kind not in FGM_TYPES:
                raise ValueError(f"{name}: unknown FGM type {kind}")
            rate_byte = {"SAMPLE_RATE_16000": 0x20, "SAMPLE_RATE_32000": 0x60}.get(rate)
            if rate_byte is None:
                raise ValueError(f"{name}: unknown sample rate {rate}")
            row = {"name": name, "rate_byte": rate_byte, "type": kind,
                   "reverb": int(reverb, 0), "length": int(length, 0)}
        elif call == "add_sound_advanced":
            name = args[1]
            row = {"name": name, "type": call}
        else:
            name, ucd_file, _size, sfx_id, art_file, _size, sound = args
            named = int(sfx_id, 0)
            if named == -1:
                named = None
                row = {"name": name, "type": PROGRAM_TYPE, "ucd_file": ucd_file,
                       "art_file": art_file, "sound": int(sound, 0)}
            elif named < ORIGINAL_SFX_FGM_COUNT:
                row = {"name": name, "type": PROGRAM_TYPE, "ucd_file": ucd_file, "articulation": named}
            else:
                source = articulations[named]
                row = dict(source, name=name, ucd_file=ucd_file,
                           sample=source.get("sample", source["name"]))
        if named is None:
            articulations[ORIGINAL_SFX_FGM_COUNT + len(articulations)] = row
        k = seen.get(name, 0)
        seen[name] = k + 1
        if ids.get(name, [])[k:k + 1] != [fgm_id]:
            raise ValueError(f"{name}: FGM.asm's sound {fgm_id:#x}, but bass.out has {ids.get(name)}")
        table[fgm_id] = row
    return table


VANILLA_AUDIO = ROOT / "decomp" / "BattleShip-main" / "BattleShip_o2r" / "audio"
DECODE_CTL = ROOT / "decomp" / "BattleShip-main" / "decomp" / "tools" / "decode_ctl.py"
SINE_TABLE = ROOT / "decomp" / "BattleShip-main" / "decomp" / "src" / "sys" / "sintable.c"


def vanilla_audio(renderer, extract) -> dict:
    """The vanilla FGM tables and sound bank the program renderer walks
    (build_pack's own inputs)."""
    decode_ctl = load_module(DECODE_CTL, "decode_ctl")
    raw = {name: renderer.read_o2r_payload(VANILLA_AUDIO / name)[1] for name in
           ("fgm_tbl", "fgm_ucd", "fgm_unk", "B1_sounds2_ctl", "B1_sounds2_tbl")}
    ctl = decode_ctl.walk(raw["B1_sounds2_ctl"])
    ctl_by_offset = {entry["offset"]: entry for entry in ctl}
    banks = [entry for entry in ctl if entry["kind"] == "ALBank"]
    if len(banks) != 1 or len(banks[0]["instArray_offs"]) != 1:
        raise ValueError("unexpected B1_sounds2 instrument layout")
    return {
        "ucd": extract.decode_fgm_ucd(raw["fgm_ucd"]),
        "articulations": extract.decode_fgm_tbl(raw["fgm_tbl"]),
        "modulators": extract.decode_fgm_unk(raw["fgm_unk"]),
        "ctl_by_offset": ctl_by_offset,
        "instrument": ctl_by_offset[banks[0]["instArray_offs"][0]],
        "tbl": raw["B1_sounds2_tbl"],
        "sine": renderer.source_sine_table(SINE_TABLE)[0],
    }


def program_record(row: dict, fgm_id: int, staging: Path, renderer, extract, codec,
                   vanilla: dict) -> dict:
    """One add_fgm cue that runs its own program: over a vanilla articulation,
    or over its own, whose trigger plays the row's vanilla sound (add_sfx_fgm
    patches bytes 1-2 so). Its programs join copies of the vanilla tables, and
    the composite renderer bakes the root with its forks at the 32 kHz mixer
    rate. Roy's charge (0x5C0, RoySpecial.asm) is Samus's charge shape: it
    forks vanilla program 673 (whose 90 ticks then pause with the root;
    BattleShip leaves 673 running through a pause) and climbs sample 0x12B
    through notes 10-13, then loops its last note. Its one pass, 600 ticks,
    outlasts the charge (one level per 9 frames, forced end at level 21, ~550
    ticks), so the loop never sounds."""
    ucd = extract._disassemble_ucd_entry((staging / "src" / f"{row['ucd_file']}.bin").read_bytes())
    ucd_table = dict(vanilla["ucd"], entries=list(vanilla["ucd"]["entries"]))
    art_table = dict(vanilla["articulations"], entries=list(vanilla["articulations"]["entries"]))
    program_id = len(ucd_table["entries"])
    if "articulation" in row:
        art_id = row["articulation"]
        art = art_table["entries"][art_id]["program"]
        sound = last(art, "trigger")
    else:
        art_id = len(art_table["entries"])
        sound = row["sound"]
        art = extract._disassemble_entry((staging / "src" / f"{row['art_file']}.bin").read_bytes())
        art = [["trigger", sound] + list(r[2:]) if r[0] == "trigger" else r for r in art]
        art_table["entries"].append({"idx": art_id, "program": art})
    ucd = [["set_articulation", art_id] if r[0] == "set_articulation" else r for r in ucd]
    ucd_table["entries"].append({"idx": program_id, "name": row["name"], "program": ucd})
    pcm, meta = renderer.render_fgm_composite_aot(
        program_id, ucd_table, art_table, vanilla["modulators"], vanilla["instrument"],
        vanilla["ctl_by_offset"], vanilla["tbl"], codec, vanilla["sine"],
        output_rate=renderer.FGM_OUTPUT_RATE)
    while len(pcm) > 1 and pcm[-1] == 0:
        pcm.pop()
    ima = renderer.ima_encode(pcm)
    metrics = renderer.audio_metrics(pcm, renderer.ima_decode(ima, len(pcm)))
    if metrics["ima_snr_db"] < 14.0:
        ima = renderer.ima_encode_lookahead(pcm)
        metrics = renderer.audio_metrics(pcm, renderer.ima_decode(ima, len(pcm)))
    if len(ima) > P4_MAX_CUE_IMA_BYTES:
        raise ValueError(f"{row['name']}: {len(ima)} B IMA exceeds the P4 cue bound")
    return {
        "id": fgm_id,
        "name": row["name"],
        "type": row["type"],
        "flags": FLAG_PAUSE_WITH_GAME if (last(ucd, "set_unk1F", 0) & 0x80) else 0,
        "frequency": meta["aot_output_frequency_hz"],
        # The render carries the UCD and articulation volumes, as the
        # vanilla full-program cues' do.
        "volume": 127,
        "pan": 64,
        "duration_ticks": meta["duration_ticks"],
        "note_ticks": [r[3] for r in ucd if r[0] == "note"],
        "sample_count": len(pcm),
        "ima": ima,
        "ucd_program": ucd,
        "articulation_program": art,
        "source_sound": sound,
        "voice_programs": meta["voice_program_ids"],
        "ima_snr_db": metrics["ima_snr_db"],
    }


BASE_PACK = ROOT / "assets" / "audio" / "fgm_phase_pack_ima.bin"
PORT_SRC = ROOT / "src" / "port"
# The motion-script commands (remix_export.py EVENTS / REMIX_CUSTOM) whose low
# 26 bits are a sound's id, and those of a sound's name that ask for none: the
# loop to stop, a level, and the smash voice (one of the attributes' three).
SOUND_OPS_26 = ("PlayFGM", "PlayFGMStoreInfo", "PlayVoiceStoreInfo",
                "PlayLoopSFXStoreInfo", "PlayLoopVoiceStoreInfo")
SOUND_OPS_NONE = ("StopLoopSFX", "SetAttackCollSoundLevel", "PlaySmashVoice")
NO_SOUND = 0x2B7                  # nSYAudioFGMVoiceEnd: an attribute without a sound
VANILLA_FGM_IDS = 688             # the vanilla pack's id space (nds_audio_fgm.c)


def base_pack_ids() -> set[int]:
    """The ids the vanilla pack (assets/audio, rendered by the vanilla
    renderer) carries."""
    data = BASE_PACK.read_bytes()
    magic, _version, count = struct.unpack_from("<4sHH", data, 0)
    if magic != b"FGM1":
        raise ValueError(f"{BASE_PACK}: not an FGM1 pack")
    return {struct.unpack_from("<H", data, 16 + 32 * i)[0] for i in range(count)}


def script_sound_ids(blocks, image) -> list[tuple[int, str]]:
    """(id, where) of every sound the blocks of an export (remix_export.py) ask
    for. `image` (remix_rom.Rom) holds what a command only points at."""

    def halfwords(at: str, offset: int, count: int) -> tuple[int, ...]:
        space, *where = at.split(":")
        where = [int(v, 0) for v in where]
        data = (image.read_ram(where[0] + offset, 2 * count) if space == "ram" else
                image.file_bytes(where[0])[where[1] + offset:where[1] + offset + 2 * count])
        return struct.unpack(f">{count}H", data)

    found = []
    for block in blocks:
        for cmd in block["commands"]:
            op, word = cmd["op"], cmd["words"][0]
            if op in SOUND_OPS_26:
                played = (word & 0x3FFFFFF,)
            elif op == "RemixSetHitboxFGM":
                played = (word & 0x7FFF,) if (word & 0xFFFF) != 0xFFFF else ()
            elif op == "RemixLVoiceSFX":
                # The voice, and the one while the taunt button is held.
                played = (word & 0xFFFF, *halfwords(cmd["at"], 6, 1))
            elif op == "RemixRandomSFX":
                played = halfwords(cmd["data"], 0, word & 0xFF)
            elif re.search("Play|FGM|Voice|SFX|Sound", op) and op not in SOUND_OPS_NONE:
                raise ValueError(f"{cmd['at']}: {op}: a sound command this census does not know")
            else:
                continue
            where = f"{block.get('label') or block['start']} {op}"
            found += [(fgm_id, where) for fgm_id in played]
    return found


def played_sound_ids(staging: Path, export_root: Path, contents: list[str]) -> dict[int, list[str]]:
    """Every sound id a build with the listed contents can ask for, and where, but
    for those that only the port's own C names (check-fgm-pack-coverage.py)."""
    sys.path.insert(0, str(ROOT / "scripts" / "sfx"))
    import data_sound_ids  # noqa: E402
    import ft_layout  # noqa: E402
    import p4_kirby  # noqa: E402
    import remix_rom  # noqa: E402

    played = data_sound_ids.original_sound_ids()

    def note(name: str, rows) -> None:
        for fgm_id, where in rows:
            played.setdefault(fgm_id, []).append(f"{name} {where}")

    def export(name: str, part: str) -> dict:
        return json.loads((export_root / name / f"{part}.json").read_text(encoding="utf-8"))

    image = remix_rom.Rom(staging / "ssb64asm.z64")
    layout = ft_layout.layout()
    generator = p4_kirby.G
    names = list(dict.fromkeys(EXPORT_DIRS[c] for c in contents))
    for name in names:
        resolved = export(name, "resolved")
        # An authored content (P6): its own main file, and its base's sounds
        # sent to its own cues.
        own = p4_kirby.content_rom(image, export_root / name)
        cues = {int(k): v for k, v in ((resolved.get("authored") or {}).get("fgm_map") or {}).items()}
        rows = script_sound_ids(export(name, "events")["blocks"].values(), own)
        main, at = resolved["descriptor"]["file_ids"][0], resolved["descriptor"]["o_attributes"]
        for field, count in generator.ATTRIBUTE_SOUNDS:
            values = struct.unpack_from(f">{count}H", own.file_bytes(main), at + layout[f"FTAttributes.{field}"])
            rows += [(v, f"attribute {field}") for v in values if v != NO_SOUND]
        present = generator.present_rows(image, resolved["kind_tables"])
        rows += [(present[key], key) for key in ("announce_fgm", "crowd_chant_fgm")]
        note(name, [(cues.get(fgm_id, fgm_id), where) for fgm_id, where in rows])
        code = PORT_SRC / f"nds_p4_{name}.c"
        if code.exists():
            text = code.read_text(encoding="utf-8", errors="replace")
            note(name, [(int(m.group(2), 0), m.group(1)) for m in re.finditer(
                r"^#define\s+(\w*FGM\w*)\s+(0x[0-9A-Fa-f]+|\d+)u?\s", text, re.M)])
            note(name, [(int(m.group(2), 0), m.group(1)) for m in re.finditer(
                r"\(\s*(nFTMotionEventPlay\w+)\s*,\s*(0x[0-9A-Fa-f]+|\d+)u?\s*\)", text)])
    # Kirby's scripts for the powers of these contents.
    kirby, blocks = export("kirby", "resolved"), export("kirby", "events")["blocks"]
    scripts = {m["index"]: m["script"] for m in kirby["motions"]}
    for status, _power in p4_kirby.power_statuses(kirby, names):
        script = scripts.get(status["motion_id"], generator.NO_SCRIPT)
        reached, pending = {}, [f"ram:{script:#010x}"] if script != generator.NO_SCRIPT else []
        while pending:
            key = pending.pop()
            if key not in reached:
                reached[key] = blocks[key]
                pending += [edge["to"] for edge in blocks[key]["edges"]]
        note(f"kirby {status['name']}", script_sound_ids(reached.values(), image))
    return played


def vanilla_alias(fgm_id: int, vanilla: dict) -> int | None:
    """The cue a vanilla program only forks (set_unk* rows, one fork_voice,
    stop_voice, no articulation or note), or None: 0x123 forks 287
    (DeadSlam), 630's three callers fork 630."""
    program = vanilla["ucd"]["entries"][fgm_id]["program"]
    forks = [r for r in program if r[0] == "fork_voice"]
    rest = [r for r in program if r[0] not in ("fork_voice", "stop_voice")
            and not r[0].startswith("set_unk")]
    return int(forks[0][1]) if (len(forks) == 1 and not rest) else None


def vanilla_record(fgm_id: int, renderer, codec, vanilla: dict) -> dict:
    """A vanilla cue the vanilla pack does not carry, rendered whole from
    the vanilla tables (as its full-program cues are): at the mixer's 32 kHz,
    or at half that when its body would be larger than any cue of that pack
    (the snores of dizzy fighters, whose samples play at 16 kHz). A program that
    loops is one pass long: 246, Samus's last charge, which only the sound test
    can ask for."""
    ucd = vanilla["ucd"]["entries"][fgm_id]["program"]
    for rate in (renderer.FGM_OUTPUT_RATE, renderer.FGM_OUTPUT_RATE // 2):
        pcm, meta = renderer.render_fgm_composite_aot(
            fgm_id, vanilla["ucd"], vanilla["articulations"], vanilla["modulators"],
            vanilla["instrument"], vanilla["ctl_by_offset"], vanilla["tbl"], codec,
            vanilla["sine"], output_rate=rate)
        while len(pcm) > 1 and pcm[-1] == 0:
            pcm.pop()
        if len(pcm) // 2 + 4 <= renderer.MAX_CUE_IMA_BYTES:
            break
    ima = renderer.ima_encode(pcm)
    metrics = renderer.audio_metrics(pcm, renderer.ima_decode(ima, len(pcm)))
    if metrics["ima_snr_db"] < 14.0:
        ima = renderer.ima_encode_lookahead(pcm)
        metrics = renderer.audio_metrics(pcm, renderer.ima_decode(ima, len(pcm)))
    if len(ima) > P4_MAX_CUE_IMA_BYTES:
        raise ValueError(f"vanilla FGM {fgm_id:#x}: {len(ima)} B IMA exceeds the P4 cue bound")
    return {
        "id": fgm_id,
        "name": f"vanilla_{fgm_id:#05x}",
        "type": "FGM_TYPE_VANILLA",
        "flags": FLAG_PAUSE_WITH_GAME if (last(ucd, "set_unk1F", 0) & 0x80) else 0,
        "frequency": meta["aot_output_frequency_hz"],
        "volume": 127,
        "pan": 64,
        "duration_ticks": meta["duration_ticks"],
        "note_ticks": [r[3] for r in ucd if r[0] == "note"],
        "sample_count": len(pcm),
        "ima": ima,
        "ucd_program": ucd,
        "articulation_program": [],
        "voice_programs": meta["voice_program_ids"],
        "ima_snr_db": metrics["ima_snr_db"],
    }


def read_aifc(path: Path) -> dict:
    """A VADPCM AIFC: the codebook (stoc VADPCMCODES) and the SSND frames."""
    data = path.read_bytes()
    if data[:4] != b"FORM" or data[8:12] != b"AIFC":
        raise ValueError(f"{path}: not an AIFC file")
    form_size = struct.unpack(">I", data[4:8])[0]
    book = None
    frames = None
    comm = None
    pos = 12
    while pos + 8 <= len(data):
        chunk = data[pos:pos + 4]
        size = struct.unpack(">I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if chunk == b"COMM":
            channels, sample_frames, bits = struct.unpack(">hIh", body[:8])
            comm = {"channels": channels, "frames": sample_frames, "bits": bits,
                    "compression": body[18:22].decode("latin-1")}
        elif chunk == b"APPL" and body[4:16] == b"\x0bVADPCMCODES":
            version, order, npredictors = struct.unpack(">hhh", body[16:22])
            count = order * npredictors * 8
            book = {"version": version, "order": order, "npredictors": npredictors,
                    "entries": list(struct.unpack(f">{count}h", body[22:22 + count * 2]))}
        elif chunk == b"SSND":
            offset = struct.unpack(">I", body[:4])[0]
            frames = body[8 + offset:]
        pos += 8 + size + (size & 1)
    if comm is None or book is None or frames is None:
        raise ValueError(f"{path}: missing COMM, VADPCMCODES or SSND")
    if comm["channels"] != 1 or comm["compression"] != "VAPC":
        raise ValueError(f"{path}: not mono VADPCM ({comm})")
    return {"form_size": form_size, "comm": comm, "book": book,
            "vadpcm": frames[:len(frames) - (len(frames) % 9)]}


def templates(rate_byte: int, kind: str, reverb: int, length: int,
              sound_index: int, articulation_index: int) -> tuple[bytes, bytes]:
    """FGM.asm's add_microcode (UCD) and add_sfx_fgm (articulation) bytes."""
    art = bytes([0x60]) + (0x8000 | sound_index).to_bytes(2, "big") + bytes([rate_byte])
    ref = (0x8000 | articulation_index).to_bytes(2, "big")
    note_len = (0x8000 | length).to_bytes(2, "big")
    if kind == "FGM_TYPE_VOICE":
        art += bytes([0xFB, 0x50, 0x30, min(reverb, 127)]) + bytes.fromhex("089F407F") + b"\x70"
        ucd = (bytes.fromhex("DE00") + b"\xD1" + ref + bytes.fromhex("D2FFD3D4D224D5FF") +
               b"\x6F" + note_len + b"\xD0")
    elif kind == "FGM_TYPE_CHANT":
        art += bytes.fromhex("306420FB5A0B747F") + b"\x70"
        ucd = (bytes.fromhex("DE04") + b"\xD1" + ref + bytes.fromhex("D2FFD37FD224DC26D5FF") +
               b"\x6F" + note_len + b"\xD0")
    else:
        art += bytes.fromhex("FB500A2C6470")
        ucd = (bytes.fromhex("DE00") + b"\xD1" + ref +
               bytes.fromhex("D2FFDC0AD3C8D2A4D5FF") + b"\x77" + note_len +
               bytes.fromhex("D5FF") + b"\x77" + note_len +
               bytes.fromhex("D5FF") + b"\x77" + note_len + b"\xD0")
    return ucd, art


def last(program: list[list], op: str, default=None):
    value = default
    for row in program:
        if row[0] == op:
            value = row[1]
    return value


def sample_record(row: dict, fgm_id: int, staging: Path, renderer, extract, codec) -> dict:
    """A cue of a Remix sample (add_sound), or an add_fgm cue that replays one."""
    aifc = read_aifc(staging / "src" / f"{row.get('sample', row['name'])}.aifc")
    # FGM.asm: an explicit length, else the file's FORM size / 177.
    length = row["length"] if row["length"] != -1 else aifc["form_size"] // 177
    ucd_bytes, art_bytes = templates(row["rate_byte"], row["type"], row["reverb"],
                                     length, 0x1F0, fgm_id)
    if "ucd_file" in row:
        # An add_fgm cue: its own microcode over its sample's articulation.
        ucd_bytes = (staging / "src" / f"{row['ucd_file']}.bin").read_bytes()
    ucd = extract._disassemble_ucd_entry(ucd_bytes)
    art = extract._disassemble_entry(art_bytes)
    notes = [r for r in ucd if r[0] == "note"]
    pitch = last(art, "pitch", 0)
    art_volume = last(art, "vol", 127)
    ucd_volume = last(ucd, "set_volume", 255)
    unk1f = last(ucd, "set_unk1F", 0)
    if not notes or any(n[1] != notes[0][1] for n in notes):
        raise ValueError(f"{row['name']}: notes {notes} change pitch")
    tick_us = renderer.FGM_TIMER_MICROSECONDS
    frequency = renderer.note_frequency_hz(pitch, notes[0][1])
    volume = renderer.ds_volume(ucd_volume, art_volume)
    pcm = codec.adpcm_decode(aifc["vadpcm"], aifc["book"]["entries"],
                             aifc["book"]["order"], aifc["book"]["npredictors"])
    note_samples = [round(n[3] * tick_us * frequency / 1_000_000) for n in notes]
    if len(notes) == 1:
        runtime_pcm = list(pcm)
    else:
        # Each note restarts the sample (a new voice per note): lay the
        # sample at each note's start, silence between.
        runtime_pcm = []
        for count in note_samples:
            part = list(pcm[:count])
            runtime_pcm.extend(part + [0] * (count - len(part)))
    while len(runtime_pcm) > 1 and runtime_pcm[-1] == 0:
        runtime_pcm.pop()
    sample_ticks = math.ceil(len(runtime_pcm) * 1_000_000 / (frequency * tick_us))
    duration = max(sum(n[3] for n in notes), sample_ticks)
    ima = renderer.ima_encode(runtime_pcm)
    decoded = renderer.ima_decode(ima, len(runtime_pcm))
    metrics = renderer.audio_metrics(runtime_pcm, decoded)
    if metrics["ima_snr_db"] < 14.0:
        ima = renderer.ima_encode_lookahead(runtime_pcm)
        decoded = renderer.ima_decode(ima, len(runtime_pcm))
        metrics = renderer.audio_metrics(runtime_pcm, decoded)
    if len(ima) > P4_MAX_CUE_IMA_BYTES:
        raise ValueError(f"{row['name']}: {len(ima)} B IMA exceeds the P4 cue bound")
    return {
        "id": fgm_id,
        "name": row["name"],
        "type": row["type"],
        "flags": FLAG_PAUSE_WITH_GAME if (unk1f & 0x80) else 0,
        "frequency": frequency,
        "volume": volume,
        "pan": 64,
        "duration_ticks": duration,
        "note_ticks": [n[3] for n in notes],
        "sample_count": len(runtime_pcm),
        "ima": ima,
        "ucd_program": ucd,
        "articulation_program": art,
        "source_frames": aifc["comm"]["frames"],
        "ima_snr_db": metrics["ima_snr_db"],
    }


def plan(staging: Path, contents: list[str], export_root: Path, vanilla: dict) -> dict:
    """What the pack holds, before anything is rendered: `sounds`, the FGM.asm
    row of each Remix id; `vanilla`, the vanilla ids; `aliases`, (id, the cue it
    only forks); `authored`, the contents with cues of their own (P6) and
    `authored_ids`, theirs. `played` is played_sound_ids. The contents' own
    sounds are all in it (their folder's), and every other id that is played and
    that the vanilla pack does not carry. One without any stops the build."""
    sys.path.insert(0, str(ROOT / "scripts" / "p6"))
    import p6_audio  # noqa: E402

    names = [EXPORT_DIRS[c] for c in contents]
    authored = [name for name in names if "base" in p4_contents.row_of(name, _REGISTRY)]
    authored_ids = {i for name in authored for i in p6_audio.cue_ids(name).values()}
    named = fgm_ids((staging / "bass.out").read_text(encoding="utf-8", errors="replace"))
    table = sound_table((staging / "src" / "FGM.asm").read_text(encoding="utf-8"), named)
    sounds: set[int] = set()
    sources = list(dict.fromkeys(SOURCES[c] for c in contents))
    for source in sources:
        own = {i for i, row in table.items() if row["name"].startswith(CONTENT_DIRS[source] + "/")}
        if not own:
            raise ValueError(f"{source}: no add_sound rows in FGM.asm")
        sounds |= own
        for name in EXTRA_SOUNDS.get(source, ()):
            if len(named.get(name, ())) != 1:
                raise ValueError(f"{name}: no single FGM_ID in bass.out")
            sounds |= set(named[name])
    base_ids = base_pack_ids()
    played = played_sound_ids(staging, export_root, contents)
    vanilla_ids: set[int] = set()
    aliases = []
    lost = []
    for fgm_id in sorted(played.keys() - base_ids - sounds - authored_ids):
        if fgm_id in table:
            sounds.add(fgm_id)
        elif fgm_id < VANILLA_FGM_IDS:
            target = vanilla_alias(fgm_id, vanilla)
            if target is not None:
                aliases.append((fgm_id, target))
            if target not in base_ids:
                vanilla_ids.add(fgm_id if target is None else target)
        else:
            lost.append(f"{fgm_id:#x} ({played[fgm_id][0]})")
    lost += [f"{i:#x} ({table[i]['name']}: add_sound_advanced is not ported)"
             for i in sorted(sounds) if table[i]["type"] == "add_sound_advanced"]
    if lost:
        raise ValueError("no cue for " + ", ".join(lost))
    return {"sources": sources, "authored": authored, "authored_ids": authored_ids,
            "sounds": {i: table[i] for i in sorted(sounds)}, "vanilla": sorted(vanilla_ids),
            "aliases": aliases, "played": played}


def build(staging: Path, contents: list[str], out_dir: Path, export_root: Path) -> dict:
    """One pack with the cues of `plan`, each FGM id once."""
    renderer = load_module(RENDERER, "fgm_phase_pack_renderer")
    extract = load_module(EXTRACT_FGM, "extract_fgm")
    sys.path.insert(0, str(ROOT / "scripts" / "sfx"))
    import vadpcm_decode  # noqa: E402

    vanilla = vanilla_audio(renderer, extract)
    planned = plan(staging, contents, export_root, vanilla)
    records = []
    for fgm_id, row in planned["sounds"].items():
        records.append(
            program_record(row, fgm_id, staging, renderer, extract, vadpcm_decode, vanilla)
            if row["type"] == PROGRAM_TYPE else
            sample_record(row, fgm_id, staging, renderer, extract, vadpcm_decode))
    for fgm_id in planned["vanilla"]:
        records.append(vanilla_record(fgm_id, renderer, vadpcm_decode, vanilla))
    # P6 authored contents' own cues (scripts/p6/p6_audio.py: local
    # recordings, ids in each content's window).
    import p6_audio  # noqa: E402
    for name in planned["authored"]:
        records += p6_audio.records(name, renderer)
    aliases, played = planned["aliases"], planned["played"]
    records.sort(key=lambda r: r["id"])
    if len({r["id"] for r in records}) != len(records):
        raise ValueError("two contents add the same FGM id")
    header_bytes = renderer.PACK_HEADER.size
    entry_bytes = renderer.PACK_ENTRY.size
    cursor = (header_bytes + entry_bytes * len(records) + 31) & ~31
    body = bytearray()
    for record in records:
        record["data_offset"] = cursor + len(body)
        body += record["ima"]
        body += bytes((-len(body)) & 31)
    entries = bytearray()
    for record in records:
        entries += renderer.pack_entry(
            record["id"], record["flags"], record["data_offset"], len(record["ima"]),
            record["sample_count"], record["frequency"], record["duration_ticks"],
            record["volume"], record["pan"], 0, 0, 0, 0)
    pack_size = cursor + len(body)
    pack = (renderer.PACK_HEADER.pack(PACK_MAGIC, PACK_VERSION, len(records), pack_size, 0) +
            bytes(entries))
    pack += bytes(cursor - len(pack)) + bytes(body)
    if len(pack) != pack_size:
        raise AssertionError("P4 FGM pack size accounting mismatch")
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "fgm_p4.bin").write_bytes(pack)
    # The runtime's entry table is sized by this build's pack.
    (out_dir / "nds_p4_fgm.generated.h").write_text(
        "/* Generated by scripts/p4/p4_audio.py: the P4 sound pack's entry count,\n"
        " * and the played vanilla ids whose programs only fork another cue\n"
        " * (vanilla_alias): the lookup follows them. */\n"
        f"#define NDS_P4_FGM_ENTRY_COUNT {len(records)}u\n"
        f"#define NDS_P4_FGM_ALIAS_COUNT {len(aliases)}u\n"
        "#define NDS_P4_FGM_ALIAS_ROWS(X) \\\n"
        + "".join(f"    X({a:#x}u, {t:#x}u) \\\n" for a, t in aliases) + "\n",
        encoding="utf-8", newline="\n")
    manifest = {
        "format": "FGP4", "version": PACK_VERSION, "contents": planned["sources"],
        "played_ids": {f"{r['id']:#x}": played[r["id"]][:4] for r in records if r["id"] in played},
        "aliases": {f"{a:#x}": f"{t:#x}" for a, t in aliases},
        "pack_bytes": len(pack), "pack_sha256": hashlib.sha256(pack).hexdigest(),
        "entries": [{k: v for k, v in r.items() if k != "ima"} for r in records],
    }
    (out_dir / "fgm_p4.json").write_text(json.dumps(manifest, indent=1) + "\n",
                                         encoding="utf-8", newline="\n")
    return manifest


def remix_songs(bass_out: str) -> dict[int, str]:
    """bass.out's MIDI lines: "Added MIDI_<NAME>(<path>)" and
    "MIDI_<NAME>_ID: 0x.." -> {id: path relative to the staging root}. The
    paths are relative to the donor src/: Remix's own under ../src/, EXTRA's
    appended characters' under ../build/extra_characters/."""
    paths = {m.group(1): m.group(2) for m in
             re.finditer(r"Added MIDI_(\w+)\(\.\./([^)]+)\)", bass_out)}
    songs = {}
    for m in re.finditer(r"^MIDI_(\w+)_ID: 0x([0-9A-Fa-f]+)", bass_out, re.M):
        if m.group(1) in paths:
            songs[int(m.group(2), 16)] = paths[m.group(1)]
    return songs


NO_VICTORY_BGM = 0xFFFF


def bgm_plan(staging: Path, content: str, export_dir: Path) -> tuple[int, str] | None:
    """The content's victory song, when it is a Remix one: (BGM id, its
    sequence in the staging)."""
    generator = load_module(GENERATOR, "generate_p4_fighter")
    rom = generator.R.Rom(staging / "ssb64asm.z64")
    resolved = json.loads((export_dir / "resolved.json").read_text(encoding="utf-8"))
    bgm_id = generator.present_rows(rom, resolved["kind_tables"])["victory_bgm"]
    # add_victory_bgm(-1) (Mad Piano): no victory song (ndsP4MNVSResultsPlayWinBGM).
    if (bgm_id < VANILLA_BGM_COUNT) or (bgm_id == NO_VICTORY_BGM):
        return None
    songs = remix_songs((staging / "bass.out").read_text(encoding="utf-8", errors="replace"))
    rel = songs.get(bgm_id)
    if rel is None:
        raise ValueError(f"{content}: victory BGM {bgm_id:#x} has no MIDI line in bass.out")
    return bgm_id, rel


def build_bgm(staging: Path, bgm_id: int, rel: str, out_dir: Path) -> dict:
    """A victory song rendered on the vanilla sequence bank by the vanilla BGM
    renderer, and its track row."""
    source = staging / rel
    name = f"bgm_p4_{bgm_id:02x}"
    output = out_dir / f"{name}.bin"
    subprocess.run([sys.executable, str(BGM_RENDERER), "--repo", str(ROOT),
                    "--sequence-file", str(source), "--output", str(output)],
                   check=True, capture_output=True)
    meta = json.loads(output.with_suffix(".json").read_text(encoding="utf-8"))
    looping = bool(meta["looping"])
    return {
        "id": bgm_id, "name": name, "source": rel,
        "path": f"nitro:/p4/audio/{name}.bin",
        "stream_bytes": meta["source_pcm_bytes"],
        "loop_start_bytes": meta["loop_start_byte"] if looping else 0,
        "asset_bytes": meta["bytes"],
        "packet_count": meta["packet_count"],
        "loop_packet": meta["loop_packet_index"] if looping else BGM_NO_LOOP,
        "loop_record": meta["loop_record_offset"] if looping else 0,
        "looping": looping,
        "ima_snr_db": meta.get("ima_snr_db"),
    }


def write_bgm_rows(tracks: list[dict], out_dir: Path):
    """Rows nds_audio_bgm.c appends to sNdsAudioBgmTracks in P4 builds; each
    opens with its comma, as the table's conditional rows do, and names its
    file by directory code (NDS_NITRO_P4_AUDIO, nds_reloc_assets.h)."""
    lines = ["/* Generated by scripts/p4/p4_audio.py: the P4 contents' Remix songs. */"]
    for t in tracks:
        lines += [
            f"    /* {t['source']} */",
            "    ,",
            "    {",
            f"        {t['id']:#x},",
            f"        NDS_NITRO_P4_AUDIO \"{t['path'].removeprefix('nitro:/p4/audio/')}\",",
            f"        {t['stream_bytes']}u, {t['loop_start_bytes']}u, {t['asset_bytes']}u,",
            f"        {t['packet_count']}u, {t['loop_packet']:#x}u, {t['loop_record']}u,",
            f"        {'TRUE' if t['looping'] else 'FALSE'}",
            "    }",
        ]
    (out_dir / "nds_p4_bgm.generated.inc").write_text("\n".join(lines) + "\n",
                                                        encoding="utf-8", newline="\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--staging", type=Path, required=True)
    parser.add_argument("--content", action="append", required=True,
                        choices=sorted(SOURCES))
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--export-root", type=Path, required=True,
                        help="remix_export.py output root (<content>/resolved.json)")
    args = parser.parse_args()
    manifest = build(args.staging, args.content, args.out, args.export_root)
    # Contents may share a victory song: one track a song, in content order,
    # each song its own renderer process, side by side.
    plans = {}
    for content in args.content:
        plan = bgm_plan(args.staging, content, args.export_root / EXPORT_DIRS[content])
        if plan is not None and plan[0] not in plans:
            plans[plan[0]] = plan
    # One render a core (build.ps1's SMASH64DS_CORES; else half the threads).
    jobs = max(1, min(len(plans), 8, (int(os.environ.get("SMASH64DS_CORES") or 0) or (os.cpu_count() or 2) // 2)))
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        tracks = list(pool.map(lambda plan: build_bgm(args.staging, plan[0], plan[1], args.out),
                               plans.values()))
    write_bgm_rows(tracks, args.out)
    for t in tracks:
        print(f"  bgm {t['id']:#x} {t['source']}: {t['asset_bytes']} B, "
              f"{t['packet_count']} packets, looping {t['looping']}")
    print(f"p4 audio: {' '.join(manifest['contents'])} {len(manifest['entries'])} cues, "
          f"{manifest['pack_bytes']} bytes")
    for entry in manifest["entries"]:
        print(f"  {entry['id']:#05x} {entry['name']:<26} {entry['type']:<15} "
              f"{entry['frequency']:>5} Hz vol {entry['volume']:>3} "
              f"{entry['duration_ticks']:>4} ticks {entry['sample_count']:>6} samples "
              f"{entry['ima_snr_db']:.1f} dB")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
