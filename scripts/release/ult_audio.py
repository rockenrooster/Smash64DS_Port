#!/usr/bin/env python3
"""Version B: Ike's and Palutena's sound sources, decoded from the user's
Super Smash Bros. Ultimate 1.0.0 data.arc (docs/RELEASE/RELEASE_STATUS.md).

    ult_audio.py --arc DATA.ARC [--out DIR] [--check-against DIR]

The cues in scripts/p6/<name>/audio.json name their source as
"<bank>/<track>.wav" (or "<track>.wav" for a one-track bank and the
announcer's calls). Each is decoded from the game's own bank,
sound/bank/{fighter,fighter_voice,narration}/<bank>.nus3audio, and written
as a 16-bit mono WAV at its own rate under DIR with the same relative
path; scripts/p6/p6_audio.py then renders the cues from DIR as before.

Every track is Nintendo DSP ADPCM in an IDSP header, decoded here with
integer arithmetic (identical to vgmstream's decoder), so every machine gets
the same samples. Voice banks are regional: the US English variant (the
archive's region 1) is the one the cues were made from.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(HERE))

import ult_arc  # noqa: E402

US_ENGLISH = 1
CONTENTS = ("ike", "palutena")


class AudioError(SystemExit):
    pass


def bank_path(bank: str) -> str:
    if bank.startswith("vc_narration"):
        return f"sound/bank/narration/{bank}.nus3audio"
    folder = "fighter_voice" if bank.startswith("vc_") else "fighter"
    return f"sound/bank/{folder}/{bank}.nus3audio"


def nus3audio_tracks(data: bytes) -> dict[str, bytes]:
    """A NUS3 audio container's tracks by name (AUDIINDX count, NMOF name
    offsets, ADOF data offset/size pairs; offsets from the file's start)."""
    if data[:4] != b"NUS3":
        raise AudioError("not a nus3audio file")
    p, sections = 8, {}
    while p + 8 <= len(data):
        tag = data[p:p + 4]
        if tag == b"AUDI":  # "AUDIINDX": an 8-byte tag
            size = struct.unpack_from("<I", data, p + 8)[0]
            sections["AUDIINDX"] = (p + 12, size)
            p += 12 + size
            continue
        size = struct.unpack_from("<I", data, p + 4)[0]
        sections[tag.decode("ascii", "replace")] = (p + 8, size)
        p += 8 + size
    count = struct.unpack_from("<I", data, sections["AUDIINDX"][0])[0]
    out = {}
    for i in range(count):
        name_at = struct.unpack_from("<I", data, sections["NMOF"][0] + 4 * i)[0]
        name = data[name_at:data.index(b"\0", name_at)].decode("ascii")
        off, size = struct.unpack_from("<II", data, sections["ADOF"][0] + 8 * i)
        out[name] = data[off:off + size]
    return out


def _decode_dsp(data: bytes, coefs: tuple, count: int) -> list[int]:
    """One channel of Nintendo DSP ADPCM: 8-byte frames of a predictor/scale
    byte and 14 nibbles."""
    out: list[int] = []
    hist1 = hist2 = 0
    for frame in range(0, len(data) - 7, 8):
        ps = data[frame]
        scale = 1 << (ps & 0x0F)
        c1, c2 = coefs[(ps >> 4) * 2], coefs[(ps >> 4) * 2 + 1]
        for k in range(14):
            byte = data[frame + 1 + k // 2]
            nibble = byte >> 4 if k % 2 == 0 else byte & 0x0F
            if nibble >= 8:
                nibble -= 16
            s = (((nibble * scale) << 11) + 1024 + c1 * hist1 + c2 * hist2) >> 11
            s = -32768 if s < -32768 else 32767 if s > 32767 else s
            out.append(s)
            hist2, hist1 = hist1, s
            if len(out) == count:
                return out
    raise AudioError(f"DSP channel ended at {len(out)} of {count} samples")


def decode_idsp(blob: bytes) -> tuple[list[list[int]], int]:
    """([channel samples, ...], rate) of an IDSP track: the header's channel
    count, rate and layout (0x1C interleave, 0x20 first channel header,
    0x24 header spacing, 0x28 data start), each channel a 0x60-byte DSP
    header (sample count at 0, coefficients at 0x1C), the data interleaved
    in blocks of that many bytes per channel."""
    if blob[:4] != b"IDSP":
        raise AudioError(f"not an IDSP track ({blob[:4]!r})")
    channels, rate = struct.unpack_from(">II", blob, 0x08)
    interleave, first, spacing, start = struct.unpack_from(">4I", blob, 0x1C)
    data = blob[start:]
    out = []
    for ch in range(channels):
        head = first + ch * spacing
        count = struct.unpack_from(">I", blob, head)[0]
        coefs = struct.unpack_from(">16h", blob, head + 0x1C)
        if channels == 1:
            mine = data
        else:
            blocks = [data[i + ch * interleave:i + (ch + 1) * interleave]
                      for i in range(0, len(data), interleave * channels)]
            mine = b"".join(blocks)
        out.append(_decode_dsp(mine, coefs, count))
    return out, rate


def cue_sources() -> list[tuple[str, str]]:
    """(bank, relative WAV path) of every cue source the P6 audio recipes name."""
    out = set()
    for name in CONTENTS:
        spec = json.loads((REPO / "scripts" / "p6" / name / "audio.json").read_text(encoding="utf-8"))
        for row in spec["cues"].values():
            rel = row["file"]
            bank = rel.split("/")[0] if "/" in rel else rel[:-4]
            if bank.startswith("vc_narration_characall"):
                bank = "vc_narration_characall"
            out.add((bank, rel))
    return sorted(out)


def interleaved(channels: list[list[int]]) -> list[int]:
    return [s for frame in zip(*channels) for s in frame]


def write_wav(path: Path, channels: list[list[int]], rate: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    samples = interleaved(channels)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(len(channels))
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(struct.pack(f"<{len(samples)}h", *samples))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--arc", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=REPO / "builds" / "release-inputs" / "ultimate-audio")
    ap.add_argument("--check-against", type=Path, help="a folder of the same WAVs to compare samples with")
    args = ap.parse_args()
    arc = ult_arc.Arc(args.arc)
    banks: dict[str, dict[str, bytes]] = {}
    bad = 0
    sources = cue_sources()
    for bank, rel in sources:
        if bank not in banks:
            path = bank_path(bank)
            region = US_ENGLISH if arc.is_regional(path) else 0
            banks[bank] = nus3audio_tracks(arc.read(path, region))
        track = Path(rel).stem
        if track not in banks[bank]:
            raise AudioError(f"{rel}: no track {track} in {bank}")
        channels, rate = decode_idsp(banks[bank][track])
        write_wav(args.out / rel, channels, rate)
        if args.check_against:
            with wave.open(str(args.check_against / rel), "rb") as w:
                n = w.getnframes() * w.getnchannels()
                ref = list(struct.unpack(f"<{n}h", w.readframes(w.getnframes())))
                mine = interleaved(channels)
                if ref != mine or w.getframerate() != rate or w.getnchannels() != len(channels):
                    bad += 1
                    print(f"differs: {rel} ({len(channels)} ch {len(mine)} vs "
                          f"{w.getnchannels()} ch {len(ref)} samples)")
    print(f"decoded {len(sources)} cue sources from {len(banks)} banks to {args.out}"
          + (f"; {bad} differ from {args.check_against}" if args.check_against else ""))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
