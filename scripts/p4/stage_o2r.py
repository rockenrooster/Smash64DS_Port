#!/usr/bin/env python3
"""Stage every content's O2R containers into NitroFS beside the vanilla reloc
files (mk/rules_p4p5.mk, NDS_P4_GEN/.nitrofs-staged), in one process instead
of a copy per file:
    stage_o2r.py DEST SRC_DIR...
Each file of each SRC_DIR (a content's o2r/ folder, in the order given) is
copied to DEST under its own name. Contents share files (Marth's and Roy's):
a name two contents ship must have the same bytes, or the staging fails.
An event32 clip (bit 15 of the content's Anims row) goes in with its commands in
the DS's bit order (scripts/fighters/native_clips.py).
"""
from __future__ import annotations

import re
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "fighters"))
import native_clips  # noqa: E402

ANIMS_RE = re.compile(r"const u16 gNdsP4\w*?Anims\[\d*\]\s*=\s*\{([^}]*)\}")


def event32_names(src_dir: Path) -> set[str]:
    """The files of a content's o2r/ folder that are event32 clips."""
    source = src_dir.parent / f"nds_p4_{src_dir.parent.name}.generated.c"
    rows = ANIMS_RE.search(source.read_text())
    if rows is None:
        raise SystemExit(f"{source}: no Anims table")
    values = [int(v, 0) for v in re.findall(r"0x[0-9a-fA-F]+|\d+", rows.group(1))]
    return {f"{v & 0x7FFF:x}" for v in values if v & 0x8000}


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    dest = Path(argv[0])
    dest.mkdir(parents=True, exist_ok=True)
    seen: dict[str, Path] = {}
    for src_dir in argv[1:]:
        event32 = event32_names(Path(src_dir))
        for src in sorted(Path(src_dir).iterdir()):
            target = dest / src.name
            if src.name in seen:
                if src.read_bytes() != seen[src.name].read_bytes():
                    print(f"P4 file {src.name} differs between contents", file=sys.stderr)
                    return 1
                continue
            if src.name in event32:
                target.write_bytes(native_clips.Clip(src.read_bytes()).native())
            else:
                shutil.copyfile(src, target)
            seen[src.name] = src
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
