#!/usr/bin/env python3
"""Version B: Ike's and Palutena's build inputs, made on the user's PC from
their own dumps (docs/RELEASE/RELEASE_STATUS.md).

    p6_inputs.py --arc DATA.ARC [--3ds CCI] [--content ike|palutena|all]
    p6_inputs.py --arc DATA.ARC --gate     Palutena's gate again, once make has made her export

Needs Python 3.13 (ssbh_data_py), the Remix/EXTRA staging
(scripts/p4/stage_extra.py) and the user's Super Smash Bros. Ultimate 1.0.0
data.arc. Writes only ignored files:

  builds/release-inputs/ultimate/<fighter>_motion/...  the motions and
      skeletons the clip recipes read (scripts/release/ultimate_files.txt,
      each checked against its recorded SHA-256), laid out as
      scripts/p6/ultimate.py reads them ($P6_ULTIMATE_ROOT)
  builds/release-inputs/ultimate-audio/...   the cue sources (ult_audio.py)
  assets/p6-art/ike/look/{1a00,1a03,...}     Ike's look: Roy's files from
      the staging, his base scene (model_scene.py), Track R's committed ops
      (look_r.py compose, no kit), Ragnell 1.25x (scale-joint), his stock
      icon (p6_stock.py) and the writer (model_writer.py)
  assets/p6-art/<name>/anims/*.o2r           each clip recipe's conversion
  assets/p6-art/<name>/audio/*.wav           each cue's render

Every file the build reads is checked against the SHA-256 its recipe
records (a recipe's "frozen" block, scripts/release/expected.json for the
look files): a dump of another version, or a tool that rounds differently,
stops the step instead of building a ROM that cannot play with others.
Palutena's skirt guides, raw floats from Windows' maths library, are checked
with their numbers rounded (palutena_skirt_guides.json, guide_digest).
Palutena (--3ds, Super Smash Bros. for Nintendo 3DS, decrypted): her kit
from the cartridge and the data.arc (palutena_kit.py, ultimate_kit.py) into
builds/release-inputs/kit ($S64_KIT_ROOT for the P6 tools); her look rebuilt
from the committed anchors (palutena_look.py) through the owner's chain into
assets/p6-art/palutena/{3ds2ds,costumes,look}; her clips and cues as Ike's;
her gate first with its wings' table on a still torso (her export, which
make builds next, copies the gate; the table poses her through it), then
again with --gate. Every file is checked against the owner's SHA-256.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
P6 = REPO / "scripts" / "p6"
STAGING = REPO / "builds" / "p4-staging" / "extra-96621af"
INPUTS = REPO / "builds" / "release-inputs"
ULT_ROOT = INPUTS / "ultimate"
ULT_AUDIO = INPUTS / "ultimate-audio"
WORK = INPUTS / "p6-work"
KIT = INPUTS / "kit"
EXPECTED = HERE / "expected.json"
GUIDES = HERE / "palutena_skirt_guides.json"
GUIDE_DECIMALS = 4
for p in (HERE, P6, REPO / "scripts" / "p4"):
    sys.path.insert(0, str(p))


class InputError(SystemExit):
    pass


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def run(*args: str, extra_env: dict | None = None) -> None:
    env = dict(os.environ, PYTHONHASHSEED="0", PYTHONDONTWRITEBYTECODE="1", P6_ULTIMATE_ROOT=str(ULT_ROOT),
               S64_KIT_ROOT=str(KIT))
    env.update(extra_env or {})
    proc = subprocess.run([sys.executable, *args], cwd=REPO, env=env, capture_output=True, text=True)
    if proc.returncode != 0:
        raise InputError(f"failed: {' '.join(Path(a).name if i == 0 else a for i, a in enumerate(args))}\n"
                         + (proc.stdout + proc.stderr)[-3000:])


def expected() -> dict:
    return json.loads(EXPECTED.read_text(encoding="utf-8")) if EXPECTED.exists() else {}


def guide_digest(guide) -> str:
    """A skirt guide's SHA-256 with every number rounded to GUIDE_DECIMALS
    places. Its points come straight from Windows' maths library (sin, acos,
    atan2 in ultimate.py), whose last digits differ between Windows versions:
    a fresh Windows Server 2022 PC moved 4 values of one guide by 5e-14
    (2026-12-19), while the clip beside it, stored rounded, was identical."""
    def rounded(v):
        if isinstance(v, float):
            r = round(v, GUIDE_DECIMALS)
            return 0.0 if r == 0 else r          # -0.0 and 0.0 alike
        if isinstance(v, list):
            return [rounded(x) for x in v]
        if isinstance(v, dict):
            return {k: rounded(x) for k, x in v.items()}
        return v
    return sha256(json.dumps(rounded(guide)).encode("utf-8"))


def check_file(path: Path, want: str | None, what: str) -> None:
    got = sha256(path.read_bytes())
    if want is not None and got != want:
        raise InputError(f"{what}: {path.relative_to(REPO).as_posix()} is not the recorded file "
                         f"(SHA-256 {got[:16]}..., recorded {want[:16]}...)")


# -- Ultimate -----------------------------------------------------------------

def ultimate_files(arc_path: Path) -> None:
    import ult_arc
    arc = ult_arc.Arc(arc_path)
    bad = []
    count = 0
    for line in (HERE / "ultimate_files.txt").read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        want, rel = line.split("  ", 1)
        data = arc.read(rel)
        if sha256(data) != want:
            bad.append(rel)
            continue
        fighter = rel.split("/")[1]
        dst = ULT_ROOT / f"{fighter}_motion" / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(data)
        count += 1
    if bad:
        raise InputError(f"{len(bad)} data.arc file(s) differ from the 1.0.0 game's (first: {bad[0]}); "
                         "Version B needs the base game's data.arc, version 1.0.0, without an update")
    print(f"ultimate: {count} files")


def ultimate_audio(arc_path: Path) -> None:
    run(str(HERE / "ult_audio.py"), "--arc", str(arc_path), "--out", str(ULT_AUDIO))


# -- Ike's look ---------------------------------------------------------------

def ike_look() -> None:
    """Ike = Roy restyled by committed ops (docs/P6/characters/ike.md)."""
    if not (STAGING / "ssb64asm.z64").exists():
        raise InputError("the Remix/EXTRA staging is missing: run scripts/p4/stage_extra.py first")
    work = WORK / "ike"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    run(str(REPO / "scripts" / "p4" / "remix_export.py"), "--staging", str(STAGING), "--fighter", "ROY",
        "--out", str(work / "roy_export"))
    run(str(P6 / "model_scene.py"), str(work / "roy_export"), "--detail", "low", "--out", str(work / "roy_low"))
    (work / "no_kit.json").write_text('{"meshes": []}\n', encoding="utf-8")
    look = REPO / "assets" / "p6-art" / "ike" / "look"
    for d in ("low_v3", "low_v4"):
        if (look / d).exists():
            shutil.rmtree(look / d)
    look.mkdir(parents=True, exist_ok=True)
    ops = REPO / "art" / "p6" / "ike" / "look"
    run(str(P6 / "look_r.py"), "compose", "--base", str(work / "roy_low" / "scene.json"),
        "--fit", str(work / "no_kit.json"), "--ops", str(ops / "ik_low.json"),
        "--anchors", str(ops / "ik_low_anchors.json"), "--role", "roy", "--out", str(look / "low_v3"))
    run(str(P6 / "look_r.py"), "scale-joint", "--scene", str(look / "low_v3" / "scene.json"),
        "--joint", "14", "--factors", "1", "1", "1.25", "--out", str(look / "low_v4"))
    costumes = REPO / "assets" / "p6-art" / "ike" / "costumes"
    costumes.mkdir(parents=True, exist_ok=True)
    run(str(P6 / "p6_stock.py"), "--name", "ike", "--base-export", str(work / "roy_export"),
        "--out", str(costumes / "stock.json"))
    scene = str(look / "low_v4" / "scene.json")
    run(str(P6 / "model_writer.py"), "--base-export", str(work / "roy_export"), "--scene", f"high={scene}",
        "--scene", f"low={scene}", "--main-id", "0x1A00", "--model-id", "0x1A03", "--out", str(look),
        "--textures", str(costumes / "stock.json"))
    want = expected().get("ike_look", {})
    for rel, digest in want.items():
        check_file(REPO / rel, digest, "Ike's look")
    print(f"ike look: 1a00, 1a03 ({len(want)} files checked)")


# -- Palutena -----------------------------------------------------------------

PAL = REPO / "assets" / "p6-art" / "palutena"


def palutena_kit(dump_3ds: Path, arc_path: Path) -> None:
    """Her 3DS kit from the cartridge, the Ultimate skeletons and effect
    textures from the data.arc (the rips the owner's tools read, remade)."""
    run(str(HERE / "palutena_kit.py"), "--3ds", str(dump_3ds), "--out", str(KIT))
    run(str(HERE / "ultimate_kit.py"), "skeleton", "--arc", str(arc_path), "--out", str(KIT))
    run(str(HERE / "ultimate_kit.py"), "effects", "--arc", str(arc_path), "--out", str(KIT))
    print("palutena kit: 3DS kit, Ultimate skeletons and effect textures")


def palutena_look() -> None:
    """Her look (docs/P6/characters/palutena.md, the 2026-10-20 chain) from
    the kit and the committed anchors: textures, costume correspondence and
    work dump (palutena_look.py), then look_reduce, look_blend --no-reaim,
    p6_costumes, look_skirt, look_parts, p6_stock and model_writer."""
    work = WORK / "palutena"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    run(str(REPO / "scripts" / "p4" / "remix_export.py"), "--staging", str(STAGING), "--fighter", "PEACH",
        "--out", str(work / "peach_export"))
    for d in ("high", "low"):
        run(str(P6 / "model_scene.py"), str(work / "peach_export"), "--detail", d, "--out", str(work / f"peach_{d}"))
    tex = work / "textures"
    look = HERE / "palutena_look.py"
    run(str(look), "textures", "--kit", str(KIT), "--out", str(tex))
    run(str(look), "corr", "--kit", str(KIT), "--out", str(PAL / "costumes" / "corr.npz"))
    run(str(look), "work-dump", "--kit", str(KIT), "--textures", str(tex), "--out", str(work / "work_dump.json"))
    run(str(P6 / "look_reduce.py"), str(work / "work_dump.json"), "--targets",
        str(REPO / "art" / "p6" / "palutena" / "look" / "low.json"), "--out", str(work / "low_dump.json"))
    kit_dae = KIT / "Super Smash Bros 3DS" / "Palutena" / "palutena_low_n_c00.dae"
    scenes = PAL / "3ds2ds"
    for d, dump in (("high", "work_dump"), ("low", "low_dump")):
        out = scenes / f"scene_{d}"
        if out.exists():
            shutil.rmtree(out)
        run(str(P6 / "look_blend.py"), "--dump", str(work / f"{dump}.json"), "--kit", str(kit_dae),
            "--base", str(work / f"peach_{d}" / "scene.json"), "--fit-base", str(work / "peach_high" / "scene.json"),
            "--detail", d, "--no-reaim", "--out", str(out))
    high, low = str(scenes / "scene_high" / "scene.json"), str(scenes / "scene_low" / "scene.json")
    run(str(P6 / "p6_costumes.py"), "--name", "palutena", "--corr", str(PAL / "costumes" / "corr.npz"),
        "--scene", high, "--scene", low)
    run(str(P6 / "look_skirt.py"), "--scene", high)
    run(str(P6 / "look_skirt.py"), "--scene", low)
    run(str(P6 / "look_parts.py"), "--recipe", str(REPO / "art" / "p6" / "palutena" / "look" / "parts.json"),
        "--scene", high, "--scene", low)
    run(str(P6 / "p6_stock.py"), "--name", "palutena", "--base-export", str(work / "peach_export"),
        "--out", str(PAL / "costumes" / "stock.json"))
    run(str(P6 / "model_writer.py"), "--base-export", str(work / "peach_export"), "--scene", f"high={high}",
        "--scene", f"low={low}", "--main-id", "0x1B00", "--model-id", "0x1B03", "--out", str(PAL / "look"),
        "--alias", "6,8,12,13,14", "--textures", str(PAL / "costumes" / "stock.json"), "--lift-palettes",
        "--ambient", "6a6a6a")
    # The scene her smash wings' torso clips convert on (the wings' 10-18 table).
    run(str(look), "reaim-scene", "--kit", str(KIT), "--base", str(work / "peach_high" / "scene.json"),
        "--scene", high, "--out", str(scenes / "scene_high_reaim" / "scene.json"))
    want = expected().get("palutena_look", {})
    for rel, digest in want.items():
        check_file(REPO / rel, digest, "Palutena's look")
    print(f"palutena look: scenes, costumes, 1b00, 1b03 ({len(want)} files checked)")


def palutena_gate(provisional: bool) -> None:
    """Her special file 2 (p6_gate.py): first with the wings' table on a
    still torso, then, once make has made her export, as the owner's."""
    out = PAL / "gate" / "1b10"
    out.parent.mkdir(parents=True, exist_ok=True)
    run(str(P6 / "p6_gate.py"), "--out", str(out),
        extra_env={"P6_WINGS_PROVISIONAL": "1"} if provisional else None)
    if provisional:
        print("palutena gate: provisional (its wings' table is baked again after her export)")
        return
    for rel, digest in expected().get("palutena_gate", {}).items():
        check_file(REPO / rel, digest, "Palutena's gate")
    print("palutena gate: 1b10")


# -- presentation -------------------------------------------------------------

CONTENT_IDS = {"ike": 19, "palutena": 20}


def presentation(name: str) -> None:
    """The owner's authored art, committed under art/p6/ (plan D10): the
    select portrait framed by portrait_art.py, and the congratulations
    still the 1P ending shows (assets/congra/c<NN>.png, read by make)."""
    run(str(P6 / "portrait_art.py"), "--name", name)   # reads art/p6/<name>/owner_art
    check_file(REPO / "assets" / "p6-art" / name / "portrait.png",
               expected().get("portraits", {}).get(name), f"{name}'s portrait")
    congra = REPO / "assets" / "congra"
    congra.mkdir(parents=True, exist_ok=True)
    still = f"c{CONTENT_IDS[name]}.png"
    shutil.copyfile(REPO / "art" / "p6" / "congra" / still, congra / still)
    print(f"{name}: portrait and congratulations still")


# -- clips and cues -----------------------------------------------------------

def clips(name: str) -> None:
    import anim
    import remix_rom
    os.environ["P6_ULTIMATE_ROOT"] = str(ULT_ROOT)
    rom = remix_rom.Rom(STAGING / "ssb64asm.z64")
    out_dir = REPO / "assets" / "p6-art" / name / "anims"
    out_dir.mkdir(parents=True, exist_ok=True)
    guides = json.loads(GUIDES.read_text(encoding="utf-8"))["guides"].get(name, {})
    count = 0
    for path in sorted((REPO / "art" / "p6" / name / "anims").glob("*.json")):
        recipe = json.loads(path.read_text(encoding="utf-8"))
        if "ultimate" not in recipe:
            continue
        frozen = recipe.get("frozen")
        if not frozen:
            raise InputError(f"{path.name}: a recipe converted from Ultimate needs its frozen digest")
        extras: dict = {}
        blob = anim.build({k: v for k, v in recipe.items() if k != "frozen"}, rom, extras)
        clip = REPO / frozen["clip"]
        clip.parent.mkdir(parents=True, exist_ok=True)
        clip.write_bytes(blob)
        check_file(clip, frozen["sha256"], f"{name} clip {path.stem}")
        if "skirt_guide" in frozen:
            # The guide as computed here feeds her dress (p6_author.py); it is
            # checked rounded (guide_digest), as its last digits are the PC's.
            guide = REPO / frozen["skirt_guide"]
            guide.write_text(json.dumps(extras["skirt_guide"]) + "\n", encoding="utf-8", newline="\n")
            if guides.get(path.stem) != guide_digest(extras["skirt_guide"]):
                raise InputError(f"{name} skirt guide {path.stem}: its points are not the recorded ones "
                                 f"(rounded to {GUIDE_DECIMALS} places, {GUIDES.name})")
        count += 1
    print(f"{name}: {count} clips")


def cues(name: str) -> None:
    import p6_audio
    spec = json.loads(p6_audio.spec_path(name).read_text(encoding="utf-8"))
    count = 0
    for cue, row in sorted(spec["cues"].items()):
        frozen = row.get("frozen")
        if not frozen:
            raise InputError(f"{name} cue {cue}: no frozen digest")
        pcm, rate = p6_audio.render_cue({k: v for k, v in row.items() if k != "frozen"}, ULT_AUDIO)
        path = REPO / frozen["pcm"]
        path.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(path), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(b"".join(int(s).to_bytes(2, "little", signed=True) for s in pcm))
        check_file(path, frozen["sha256"], f"{name} cue {cue}")
        count += 1
    print(f"{name}: {count} cues")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--arc", type=Path, required=True, help="Ultimate 1.0.0 data.arc")
    ap.add_argument("--3ds", dest="dump_3ds", type=Path, help="Super Smash Bros. for Nintendo 3DS, decrypted")
    ap.add_argument("--content", choices=("ike", "palutena", "all"), default="all")
    ap.add_argument("--gate", action="store_true", help="only Palutena's gate, once make has made her export")
    args = ap.parse_args()
    if sys.version_info[:2] != (3, 13):
        raise InputError("run this with Python 3.13 (ssbh_data_py has no wheels for later versions)")
    os.environ["S64_KIT_ROOT"] = str(KIT)
    os.environ["P6_ULTIMATE_ROOT"] = str(ULT_ROOT)
    if args.gate:
        palutena_gate(provisional=False)
        return 0
    names = ("ike", "palutena") if args.content == "all" else (args.content,)
    if "palutena" in names and args.dump_3ds is None:
        raise InputError("Palutena needs Super Smash Bros. for Nintendo 3DS (--3ds)")
    ultimate_files(args.arc)
    ultimate_audio(args.arc)
    for name in names:
        if name == "ike":
            ike_look()
        if name == "palutena":
            palutena_kit(args.dump_3ds, args.arc)
            palutena_look()
        clips(name)
        cues(name)
        presentation(name)
        if name == "palutena":
            palutena_gate(provisional=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
