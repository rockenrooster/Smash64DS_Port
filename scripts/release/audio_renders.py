#!/usr/bin/env python3
"""Release step: the BGM and FGM renders make reads from assets/audio
(docs/RELEASE/RELEASE_STATUS.md item 2), formerly step 5 of the old build.ps1.

    audio_renders.py [--repo ROOT] [--jobs N] [--force] [--check-against ROOT]

Every track the runtime table names is rendered from its S1_music_sbk
sequence: the rows of src/nds/nds_audio_bgm.c are `{ nSYAudioBGM<Name>,
NDS_AUDIO_BGM_PATH_<C>, ...`, the gmMusicID member is the sequence index
(include/gm/gmsound.h numbers every member), and NDS_AUDIO_BGM_PATH_<C> names
the file. Where include/nds/nds_audio_bgm.h also pins NDS_AUDIO_BGM_TRACK_<C>
it must agree with the enum. Then the FGM phase pack. Needs the O2R from
rom_assets.py. A render whose files exist is kept unless --force.
"""
from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]


class RenderError(SystemExit):
    pass


def bgm_tracks(repo: Path) -> list[tuple[str, int, str]]:
    """(track name, sequence index, output file) for every runtime BGM row."""
    enum_text = (repo / "include" / "gm" / "gmsound.h").read_text(encoding="utf-8")
    header = (repo / "include" / "nds" / "nds_audio_bgm.h").read_text(encoding="utf-8")
    runtime = (repo / "src" / "nds" / "nds_audio_bgm.c").read_text(encoding="utf-8")
    music_id = {m[1]: int(m[2]) for m in re.finditer(r"(nSYAudioBGM\w+)\s*=\s*(\d+)", enum_text)}
    pinned = {m[1]: int(m[2]) for m in re.finditer(r"#define NDS_AUDIO_BGM_TRACK_(\w+) (\d+)u", header)}
    # `#define NDS_AUDIO_BGM_PATH_<C> NDS_NITRO_AUDIO "bgm_<stem>_ima.bin"`
    # (earlier: the full "nitro:/audio/..." literal).
    files = {m[1]: m[2] for m in re.finditer(
        r'#define NDS_AUDIO_BGM_PATH_(\w+)\s+(?:NDS_NITRO_AUDIO\s+"|"nitro:/audio/)(bgm_\w+_ima\.bin)"',
        runtime)}
    rows = re.findall(r"\{\s*(nSYAudioBGM\w+),\s*NDS_AUDIO_BGM_PATH_(\w+),", runtime)
    if not rows:
        raise RenderError("nds_audio_bgm.c has no track row")
    out = []
    for member, track in rows:
        if member not in music_id:
            raise RenderError(f"row {track} names {member}, which gmsound.h does not define")
        if track not in files:
            raise RenderError(f"row {track} has no NDS_AUDIO_BGM_PATH_{track}")
        seq = music_id[member]
        if track in pinned and pinned[track] != seq:
            raise RenderError(f"nds_audio_bgm.h pins track {track} at {pinned[track]}, gmsound.h says {seq}")
        out.append((track, seq, files[track]))
    return out


def run(cmd: list[str], cwd: Path, log: Path) -> None:
    env = dict(os.environ, PYTHONHASHSEED="0", PYTHONDONTWRITEBYTECODE="1")
    with log.open("w", encoding="utf-8") as fh:
        proc = subprocess.run(cmd, cwd=cwd, env=env, stdout=fh, stderr=subprocess.STDOUT)
    if proc.returncode != 0:
        raise RenderError(f"{' '.join(cmd[1:3])} failed (exit {proc.returncode}); see {log}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--repo", type=Path, default=REPO)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--check-against", type=Path)
    args = ap.parse_args()
    repo = args.repo.resolve()
    if not (repo / "decomp/BattleShip-main/BattleShip_o2r/audio/S1_music_sbk").exists():
        raise RenderError("the O2R is missing: run scripts/release/rom_assets.py first")
    logs = repo / "builds" / "release-logs" / "audio"
    logs.mkdir(parents=True, exist_ok=True)
    renderer = repo / "scripts" / "sfx" / "bgm" / "render-audio-bgm.py"
    tracks = bgm_tracks(repo)
    jobs = []
    for track, seq, name in tracks:
        rel = Path("assets") / "audio" / name
        if not args.force and (repo / rel).exists() and (repo / rel.with_suffix(".json")).exists():
            continue
        jobs.append(([sys.executable, str(renderer), "--repo", str(repo), "--sequence-index", str(seq),
                      "--output", rel.as_posix()], logs / f"bgm-{seq:02d}.log"))
    fgm_bin = repo / "assets" / "audio" / "fgm_phase_pack_ima.bin"
    if args.force or not fgm_bin.exists():
        jobs.append(([sys.executable, str(repo / "scripts" / "sfx" / "render-audio-fgm-phase-pack.py"),
                      "--repo-root", str(repo)], logs / "fgm-phase-pack.log"))
    print(f"BGM: {len(tracks)} tracks in the runtime table; {len(jobs)} render(s) to run")
    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        for future in [pool.submit(run, cmd, repo, log) for cmd, log in jobs]:
            future.result()
    produced = sorted([repo / "assets" / "audio" / n for _, _, n in tracks]
                      + [repo / "assets" / "audio" / n.replace(".bin", ".json") for _, _, n in tracks]
                      + [fgm_bin, fgm_bin.with_suffix(".json")])
    missing = [p for p in produced if not p.exists()]
    if missing:
        raise RenderError(f"{len(missing)} render output(s) missing, first {missing[0]}")
    print(f"audio: {len(produced)} files")
    if args.check_against:
        other = args.check_against.resolve()
        same = [p for p in produced if (other / p.relative_to(repo)).exists()
                and (other / p.relative_to(repo)).read_bytes() == p.read_bytes()]
        differ = [p for p in produced if p not in same]
        for p in differ[:5]:
            print(f"  differs: {p.relative_to(repo).as_posix()}")
        print(f"check audio: {len(same)} identical, {len(differ)} different or absent")
        return 1 if differ else 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
