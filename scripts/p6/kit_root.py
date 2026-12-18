"""Where the P6 tools read the 3DS and Ultimate kit files.

$S64_KIT_ROOT when set: the release build's builds/release-inputs/kit, made
from the user's own dumps (scripts/release/palutena_kit.py and
scripts/release/p6_inputs.py). Otherwise the owner's local rip folder,
decomp/alt_assets/Fighters. Either way the files are kit-derived and never
committed (P6 plan D10).
"""
from __future__ import annotations

import os
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]


def root() -> Path:
    env = os.environ.get("S64_KIT_ROOT")
    return Path(env) if env else REPO / "decomp" / "alt_assets" / "Fighters"


KIT_3DS = root() / "Super Smash Bros 3DS"
KIT_ULTIMATE = root() / "Super Smash Bros Ultimate"
