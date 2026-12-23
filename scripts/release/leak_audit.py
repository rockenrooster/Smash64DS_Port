#!/usr/bin/env python3
"""Leak audit of the tracked tree (docs/RELEASE/RELEASE_STATUS.md, done-means 4).

The release is the repository itself: users clone it and build from their own
dumps. This reads every file as committed at a revision (HEAD by default),
through git, so the worktree's build outputs do not count, and fails on:

- dump and archive names (ROM and cartridge images, data.arc) and the formats
  the build makes from them (.o2r, the intro stills, Ultimate's and the 3DS
  game's model, animation, sound and texture formats);
- the trees the build writes from dumps: BattleShip_o2r, the decomp's
  extracted assets, assets/audio, renderer, intro, p6-art and congra, builds/,
  artifacts/, scripts/generated/ (the Dream Land simplifier's outputs);
- inside the decomp's src/relocData, which holds its committed block sources
  as upstream publishes them, the asset kinds its own .gitignore keeps out
  (.inc.c, .bin, .png);
- N64 ROM header bytes in any byte order anywhere in a file, and at a file's
  start the signatures of 3DS images (NCSD/NCCH), Ultimate's data.arc and its
  SSBH, NUS3 and BNTX files, and the 3DS game's BCH models;
- *.generated.* files other than the documented exceptions (port data, factual
  tables, the project's own text, archived reports);
- binary files over 256 KiB other than the allowlist (each with its reason).

Reported without failing: text files naming a local folder (D:\\Stuff, the
user's profile folder).

  python scripts/release/leak_audit.py [--rev REV]
"""

from __future__ import annotations

import argparse
import fnmatch
import os
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
LARGE = 256 * 1024

FORBIDDEN_NAME = re.compile(
    r"(?i)(^|/)(baserom[^/]*|data\.arc|[^/]+\.(z64|n64|v64|nds|3ds|cci|cia|cxi|nsp|xci|nca|o2r|s1i"
    r"|nuanmb|nusktb|numshb|numdlb|numatb|nutexb|nuhlpb|nus3audio|nus3bank|bntx|eff|bch|bcres|mbn))$")
FORBIDDEN_TREE = re.compile(
    r"(^|/)BattleShip_o2r(/|$)|^decomp/BattleShip-main/decomp/assets/|^(decomp/)?alt_assets/"
    r"|^assets/(audio|renderer|intro|p6-art|congra)/|^builds/|^artifacts/|^scripts/generated/")
RELOC_SOURCES = "decomp/BattleShip-main/decomp/src/relocData/"
RELOC_ASSET = re.compile(r"(?i)\.(inc\.c|bin|png)$")
N64_MAGIC = (bytes.fromhex("80371240"), bytes.fromhex("37804012"), bytes.fromhex("40123780"))
START_SIGNATURES = {
    b"\x10\x32\x54\x76\x98\xef\xcd\xab": "Ultimate data.arc",
    b"HBSS": "Ultimate SSBH file",
    b"NUS3": "Ultimate NUS3 sound bank",
    b"BNTX": "Switch BNTX texture bank",
    b"BCH\x00": "3DS BCH model",
}

# Tracked *.generated.* files that are not ROM-derived.
GENERATED_OK = {
    "include/nds/generated/fx_effect_census.generated.h": "factual table (R2)",
    "include/nds/generated/nds_clip_successors.generated.h": "port data (R2)",
    "include/nds/generated/nds_fighter_admission.generated.h": "port data (R2)",
    "include/nds/generated/nds_fighter_production.generated.h": "port data (R2)",
    "include/nds/generated/nds_native_vs_emblem.generated.h": "factual table (R2)",
    "src/nds/nds_p7_messages.generated.inc": "the project's own unlock messages (P7)",
    "src/nds/nds_p7_unlocks.generated.inc": "the project's own unlock table (P7)",
    "docs/optimization/archive/*.generated.json": "archived reports: field names, sizes, offsets",
}

# Binary files over 256 KiB that may be tracked.
LARGE_OK = {
    "media/*": "the owner's recordings of the port (README)",
    "art/p6/*/owner_art/*": "the owner's art",
    "art/p6/palutena/look/bake_anchors.npz": "texel anchors: kit vertex indices and weights, no texel (plan D10)",
    "decomp/sm64/tools/*": "upstream sm64 decomp's toolchain binaries",
    "decomp/sm64-nds/tools/*": "upstream sm64-nds toolchain binaries",
    "decomp/BattleShip-main/assets/*": "BattleShip's own app icons",
    "decomp/sm64ds-decomp/docs/*": "upstream decomp's documentation images",
    "mk/battle_profile/*.afdo": "the compiler's record of what battles run: our functions' names and counts",
}


def matches(path: str, table: dict[str, str]) -> str | None:
    for pattern, reason in table.items():
        if fnmatch.fnmatchcase(path, pattern):
            return reason
    return None


def tracked_blobs(rev: str):
    """(path, bytes) of every file in rev's tree, read through git."""
    listing = subprocess.run(["git", "-C", str(REPO), "ls-tree", "-r", "-z", "--full-tree", rev],
                             check=True, capture_output=True).stdout
    entries = []
    for record in listing.split(b"\0"):
        if not record:
            continue
        meta, path = record.split(b"\t", 1)
        mode, kind, obj = meta.split()
        if kind == b"blob":
            entries.append((path.decode("utf-8"), obj.decode()))
    batch = subprocess.Popen(["git", "-C", str(REPO), "cat-file", "--batch"],
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    for path, obj in entries:
        batch.stdin.write(obj.encode() + b"\n")
        batch.stdin.flush()
        header = batch.stdout.readline().split()
        size = int(header[2])
        data = batch.stdout.read(size)
        batch.stdout.read(1)
        yield path, data
    batch.stdin.close()
    batch.wait()


def is_binary(data: bytes) -> bool:
    if b"\0" in data:
        return True
    try:
        data.decode("utf-8")
    except UnicodeDecodeError:
        return True
    return False


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--rev", default="HEAD", help="revision to audit (default HEAD)")
    args = parser.parse_args(argv)

    failures: dict[str, list[str]] = {}
    notes: dict[str, list[str]] = {}
    local_names = [b"D:\\Stuff", b"D:/Stuff"]
    profile = os.environ.get("USERPROFILE")
    if profile:
        local_names += [profile.encode(), profile.replace("\\", "/").encode()]
    count = total = 0
    for path, data in tracked_blobs(args.rev):
        count += 1
        total += len(data)

        def fail(kind: str, detail: str = "") -> None:
            failures.setdefault(kind, []).append(path + (f" ({detail})" if detail else ""))

        if FORBIDDEN_NAME.search(path):
            fail("dump or game-format file name")
        if FORBIDDEN_TREE.search(path):
            fail("tree the build writes from dumps")
        if "/relocData/" in "/" + path:
            if not path.startswith(RELOC_SOURCES):
                fail("relocData outside the decomp's committed sources")
            elif RELOC_ASSET.search(path):
                fail("extracted relocData asset")
        if ".generated." in path and not matches(path, GENERATED_OK):
            fail("generated file outside the exceptions")
        for magic in N64_MAGIC:
            if magic in data:
                fail("N64 ROM header bytes", magic.hex())
        if data[0x100:0x104] in (b"NCSD", b"NCCH"):
            fail("3DS image header", data[0x100:0x104].decode())
        for signature, what in START_SIGNATURES.items():
            if data.startswith(signature):
                fail("game file signature", what)
        binary = is_binary(data)
        if binary and len(data) > LARGE and not matches(path, LARGE_OK):
            fail("binary over 256 KiB outside the allowlist", f"{len(data)} bytes")
        if not binary:
            for name in local_names:
                if name in data:
                    notes.setdefault(name.decode(errors="replace"), []).append(path)

    print(f"FILES={count}")
    print(f"BYTES={total}")
    for kind, paths in sorted(failures.items()):
        print(f"FAIL {kind}: {len(paths)}")
        for p in paths[:20]:
            print(f"    {p}")
        if len(paths) > 20:
            print(f"    ... {len(paths) - 20} more")
    for name, paths in sorted(notes.items()):
        print(f"NOTE {len(paths)} text file(s) name the local folder {name!r}:")
        for p in paths[:20]:
            print(f"    {p}")
    print("LEAK_AUDIT=" + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
