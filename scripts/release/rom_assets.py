#!/usr/bin/env python3
"""Release step: the ROM-derived inputs make reads from outside its own rules,
written from the user's N64 ROM (docs/RELEASE/RELEASE_STATUS.md item 1).

    rom_assets.py --rom PATH [--repo ROOT] [--check-against ROOT] [--digests]

Writes, all of them ignored by git:

  builds/release-inputs/baserom.us.z64      the ROM in z64 byte order
  decomp/BattleShip-main/BattleShip_o2r/    2,159 files in Torch's layout:
      2,132 reloc files (scripts/p4/remix_rom.py, proved byte-identical to
      Torch), 26 BLOB containers of the ROM ranges BattleShip's
      yamls/us/audio.yml and particles.yml name, and `version`
  decomp/BattleShip-main/decomp/assets/us/relocData.bin, relocData/,
      relocData.csv                         the ROM's reloc segment
      (0x1AC870-0xAC7340, the decomp's splat yaml) cut directly, then
      scripts/extract-battleship-relocdata.py as before
  decomp/BattleShip-main/decomp/src/credits/<name>.credits.{encoded,metadata}
      the decomp's own tools/creditsTextConverter.py, as its Makefile runs it

This replaces Torch (CMake, MSVC, vcpkg) and splat in the release build.
--check-against compares every written file with another checkout's copy
(the owner's Torch/splat outputs); --digests prints each set's digest, which
scripts/release/expected.json records.
"""
from __future__ import annotations

import argparse
import functools
import hashlib
import importlib.util
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(REPO / "scripts" / "p4"))

import remix_rom  # noqa: E402  (scripts/p4)

ROM_BYTES = 16_777_216
ROM_SHA1 = "e2929e10fccc0aa84e5776227e798abc07cedabf"
RELOC_SEGMENT = (0x1AC870, 0xAC7340)  # smashbrothers.us.yaml: relocData, then efcommon_scb
O2R_FILE_COUNT = 2159
RELOCDATA_FILE_COUNT = 3130
BLOB_HEADER = (
    b"\x00\x00\x00\x00" + b"BLBO" + b"\x00\x00\x00\x00"
    + b"\xef\xbe\xad\xde\xef\xbe\xad\xde" + b"\x00" * 0x2C
)
assert len(BLOB_HEADER) == 0x40
# (input, converter flags): decomp Makefile, src/credits rules.
CREDITS = (
    ("staff", ["-titleFont"]),
    ("titles", ["-titleFont"]),
    ("info", ["-paragraphFont", "-multiline"]),
    ("companies", ["-paragraphFont"]),
)


class AssetError(SystemExit):
    pass


_RELOCDATA_MODULE = None


def relocdata_module():
    """scripts/extract-battleship-relocdata.py, loaded once. The O2R files
    (remix_rom, whose VPK0 decoder this is) and relocData decode the same 499
    VPK0 files, the slow part of this step: its decoder keeps what it decoded
    (a pure function of the file's bytes), and remix_rom uses that one."""
    global _RELOCDATA_MODULE
    if _RELOCDATA_MODULE is None:
        spec = importlib.util.spec_from_file_location(
            "extract_battleship_relocdata", REPO / "scripts" / "extract-battleship-relocdata.py")
        module = importlib.util.module_from_spec(spec)
        sys.modules[spec.name] = module  # its dataclasses look themselves up there
        spec.loader.exec_module(module)
        module.decode_vpk0 = functools.lru_cache(maxsize=None)(module.decode_vpk0)
        remix_rom._decode_vpk0 = module.decode_vpk0
        _RELOCDATA_MODULE = module
    return _RELOCDATA_MODULE


def z64_bytes(data: bytes) -> bytes:
    """The image in big-endian (z64) order; .v64 and .n64 dumps are converted."""
    magic = data[:4]
    if magic == b"\x80\x37\x12\x40":
        return data
    if magic == b"\x37\x80\x40\x12":  # v64: 16-bit words swapped
        out = bytearray(len(data))
        out[0::2], out[1::2] = data[1::2], data[0::2]
        return bytes(out)
    if magic == b"\x40\x12\x37\x80":  # n64: 32-bit words little-endian
        out = bytearray(len(data))
        for i in range(4):
            out[i::4] = data[3 - i::4]
        return bytes(out)
    raise AssetError(f"not an N64 ROM image (first bytes {magic.hex()})")


def load_rom(path: Path) -> bytes:
    data = z64_bytes(Path(path).read_bytes())
    if len(data) != ROM_BYTES:
        raise AssetError(f"{path}: {len(data)} bytes; the NTSC-U v1.0 ROM is {ROM_BYTES}")
    sha1 = hashlib.sha1(data).hexdigest()
    if sha1 != ROM_SHA1:
        raise AssetError(f"{path}: SHA-1 {sha1}; the build needs Super Smash Bros. (USA) v1.0, "
                         f"SHA-1 {ROM_SHA1}")
    return data


def parse_blobs(yml: Path) -> list[tuple[str, int, int]]:
    """(symbol, offset, size) of each BLOB entry in a BattleShip asset yaml."""
    out, cur = [], None
    for raw in yml.read_text(encoding="utf-8").splitlines():
        line = raw.split("#", 1)[0].rstrip()
        if not line:
            continue
        if not line.startswith((" ", "\t")):
            if cur and cur.get("type") == "BLOB":
                out.append((cur["symbol"], int(cur["offset"], 0), int(cur["size"], 0)))
            cur = None if line.startswith(":") else {}
            continue
        if cur is not None and ":" in line:
            key, value = line.strip().split(":", 1)
            cur[key.strip()] = value.strip()
    if cur and cur.get("type") == "BLOB":
        out.append((cur["symbol"], int(cur["offset"], 0), int(cur["size"], 0)))
    return out


def fresh_dir(path: Path) -> Path:
    if path.exists():
        shutil.rmtree(path)
    path.mkdir(parents=True)
    return path


def write_o2r(rom_path: Path, data: bytes, battleship: Path) -> dict[str, bytes]:
    relocdata_module()
    yamls = battleship / "yamls" / "us"
    rom = remix_rom.Rom(rom_path)
    files: dict[str, bytes] = {}
    for file_id, (group, symbol) in sorted(remix_rom.battleship_o2r_index(yamls).items()):
        files[f"{group}/{symbol}"] = rom.o2r(file_id)
    for group in ("audio", "particles"):
        for symbol, offset, size in parse_blobs(yamls / f"{group}.yml"):
            files[f"{group}/{symbol}"] = BLOB_HEADER + struct.pack("<I", size) + data[offset:offset + size]
    files["version"] = b"\x01" + data[0x10:0x14][::-1]
    if len(files) != O2R_FILE_COUNT:
        raise AssetError(f"O2R: {len(files)} files, expected {O2R_FILE_COUNT}")
    out = fresh_dir(battleship / "BattleShip_o2r")
    for rel, blob in files.items():
        path = out / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(blob)
    return files


def write_relocdata(data: bytes, decomp: Path) -> None:
    assets = decomp / "assets" / "us"
    assets.mkdir(parents=True, exist_ok=True)
    (assets / "relocData.bin").write_bytes(data[RELOC_SEGMENT[0]:RELOC_SEGMENT[1]])
    module = relocdata_module()
    if module.extract(decomp, "us", None) != 0:
        raise AssetError("relocData extraction failed")
    count = sum(1 for p in (assets / "relocData").rglob("*") if p.is_file())
    if count != RELOCDATA_FILE_COUNT:
        raise AssetError(f"relocData: {count} files, expected {RELOCDATA_FILE_COUNT}")


def write_credits(decomp: Path) -> None:
    src = decomp / "src" / "credits"
    # The converter opens its files in text mode with the locale's encoding:
    # pin UTF-8 (info.credits.us.txt spells Pokemon with a UTF-8 e-acute).
    env = dict(os.environ, PYTHONUTF8="1", PYTHONHASHSEED="0")
    for name, flags in CREDITS:
        subprocess.run([sys.executable, str(decomp / "tools" / "creditsTextConverter.py"),
                        str(src / f"{name}.credits.us.txt"), *flags, "--out-dir", str(src)],
                       check=True, cwd=decomp, env=env)


def outputs(repo: Path) -> dict[str, list[Path]]:
    battleship = repo / "decomp" / "BattleShip-main"
    decomp = battleship / "decomp"
    credit_files = [decomp / "src" / "credits" / f"{n}.credits.{k}"
                    for n, _ in CREDITS for k in ("encoded", "metadata")]
    return {
        "o2r": sorted(p for p in (battleship / "BattleShip_o2r").rglob("*") if p.is_file()),
        "relocdata": sorted([decomp / "assets" / "us" / "relocData.bin",
                             decomp / "assets" / "us" / "relocData.csv"]
                            + [p for p in (decomp / "assets" / "us" / "relocData").rglob("*")
                               if p.is_file()]),
        "credits": credit_files,
    }


def set_digest(repo: Path, paths: list[Path]) -> str:
    h = hashlib.sha256()
    for p in paths:
        h.update(p.relative_to(repo).as_posix().encode() + b"\0")
        h.update(hashlib.sha256(p.read_bytes()).digest())
    return h.hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--rom", type=Path, required=True)
    ap.add_argument("--repo", type=Path, default=REPO)
    ap.add_argument("--check-against", type=Path)
    ap.add_argument("--digests", action="store_true")
    args = ap.parse_args()
    repo = args.repo.resolve()
    battleship = repo / "decomp" / "BattleShip-main"
    decomp = battleship / "decomp"

    data = load_rom(args.rom)
    staged = repo / "builds" / "release-inputs" / "baserom.us.z64"
    staged.parent.mkdir(parents=True, exist_ok=True)
    if not staged.exists() or staged.read_bytes() != data:
        staged.write_bytes(data)
    print(f"ROM ok: {args.rom} (SHA-1 {ROM_SHA1})")
    files = write_o2r(staged, data, battleship)
    print(f"O2R: {len(files)} files")
    write_relocdata(data, decomp)
    print(f"relocData: {RELOCDATA_FILE_COUNT} files")
    write_credits(decomp)
    print("credits: 4 encoded, 4 metadata")

    sets = outputs(repo)
    if args.check_against:
        other = args.check_against.resolve()
        bad = 0
        for name, paths in sets.items():
            same = differ = absent = 0
            for p in paths:
                q = other / p.relative_to(repo)
                if not q.exists():
                    absent += 1
                elif q.read_bytes() == p.read_bytes():
                    same += 1
                else:
                    differ += 1
                    if differ <= 3:
                        print(f"  differs: {p.relative_to(repo).as_posix()}")
            print(f"check {name}: {same} identical, {differ} different, {absent} absent there")
            bad += differ + absent
        if bad:
            return 1
    if args.digests:
        for name, paths in sets.items():
            print(f"digest {name} ({len(paths)} files): {set_digest(repo, paths)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
