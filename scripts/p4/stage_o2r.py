#!/usr/bin/env python3
"""Stage every content's O2R containers into NitroFS beside the vanilla reloc
files (mk/rules_p4p5.mk, NDS_P4_GEN/.nitrofs-staged), in one process instead
of a copy per file:
    stage_o2r.py DEST SRC_DIR...
Each file of each SRC_DIR (a content's o2r/ folder, in the order given) is
copied to DEST under its own name. Contents share files (Marth's and Roy's):
a name two contents ship must have the same bytes, or the staging fails.
"""
from __future__ import annotations

import shutil
import sys
from pathlib import Path


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    dest = Path(argv[0])
    dest.mkdir(parents=True, exist_ok=True)
    seen: set[str] = set()
    for src_dir in argv[1:]:
        for src in sorted(Path(src_dir).iterdir()):
            target = dest / src.name
            if src.name in seen:
                if src.read_bytes() != target.read_bytes():
                    print(f"P4 file {src.name} differs between contents", file=sys.stderr)
                    return 1
                continue
            shutil.copyfile(src, target)
            seen.add(src.name)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
