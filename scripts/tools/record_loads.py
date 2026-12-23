#!/usr/bin/env python3
"""Write scripts/loads/load_lists.txt anew: what the loads of versus matches read.

    python scripts/tools/record_loads.py BUILD [--logs DIR] [--keep]

BUILD is a gate ROM directory (build_gate_rom.ps1) with every fighter and every
stage in it. Its matches are played up to their first picture under the
debugger, 36 of them, about a minute each, and every read of a file is noted:
four fighters a match, each fighter in four matches with other company every
time, each stage in two; and Mario and Fox twice each with only one other
fighter, when more of theirs is loaded. Then it is told apart what belongs to
every match, to a stage and to a fighter, and in which order a load comes to it.

--logs  where the notes of each match are kept (default: builds/load-logs)
--keep  play only what has no notes there yet; without a missing one, only the
        text is made anew

When to run it: after a fighter or a stage was added, or when a load's own
files have changed names or places in it. Nothing breaks if it is forgotten
(scripts/nds_load_lists.py).
"""
from __future__ import annotations

import argparse
import bisect
import os
import re
import statistics
import struct
import subprocess
import sys
import time
from collections import Counter, defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path[:0] = [str(HERE), str(ROOT / "scripts")]
from nds_load_lists import LISTS, SECTOR  # noqa: E402

SCENE = 22                              # nSCKindVSBattle
KINDS = ["mario", "fox", "donkey", "samus", "luigi", "link", "yoshi", "captain",
         "kirby", "pikachu", "purin", "ness"]
STAGES = {0: "castle", 1: "sector", 2: "jungle", 3: "zebes", 4: "hyrule", 5: "yoster",
          6: "pupupu", 7: "yamabuki", 8: "inishie", 13: "metal", 14: "zako", 16: "last"}
P5_VERSUS = range(41, 45)               # the rest of P5's are bonus boards
APPEAR = 4                              # matches a fighter is in
# In a match of at most two different fighters these have motions loaded before
# it (ndsAnimCacheRosterIsPair, src/port/reloc_backend_motion_cache.c).
PAIRED = ("mario", "fox")
PORT = 7820
# A phase in which the scene changes between its fighters more often than this
# many times as it would have to takes them in turns.
RESTLESS = 3
PHASES_MOST = 32
# A file's next sector is listed right behind the one before it when the load
# comes to it so many sectors later or sooner: a card begins anew less often.
NEAR = 48
# What only fighters read: two matches on a stage may have one in common.
FIGHTERS_OWN = ("animation/", "reloc/reloc_animations/")


def registry(build: Path) -> tuple[list[tuple[str, int, int, str]], dict[int, str]]:
    """The fighters (list, its number, the kind a match is asked for, name) and the stages."""
    fighters = [("kind", i, i, name) for i, name in enumerate(KINDS)]
    kind_of = {f"nFTKind{name.capitalize()}": i for i, name in enumerate(KINDS)}
    header = build / "p4/nds_p4_contents.generated.h"
    for m in re.finditer(r"X\((\d+), \w+, \w+, (\w+), (nFTKind\w+),", header.read_text() if header.is_file() else ""):
        fighters.append(("content", int(m[1]), kind_of[m[3]], m[2]))
    stages = dict(STAGES)
    header = build / "p5/nds_p5_native_stages.generated.h"
    for m in re.finditer(r"X\((\d+), [A-Z]\w*, ([a-z]\w*),", header.read_text() if header.is_file() else ""):
        if int(m[1]) in P5_VERSUS:
            stages[int(m[1])] = m[2]
    return fighters, stages


def matches(fighters: list, stages: dict[int, str]) -> list[tuple[int, list]]:
    """Who meets where: no two fighters twice in one match, and as few of them as can be twice at all."""
    count = max(-(-len(fighters) * APPEAR // 4), 2 * len(stages))
    met: Counter = Counter()
    seen: Counter = Counter()
    rounds = []
    for i in range(count):
        who: list = []
        while len(who) < 4:
            # The least seen; among them the one that has met these the least; else by a fixed shuffle.
            who.append(min((f for f in fighters if f not in who), key=lambda f: (
                sum(met[frozenset((f, o))] for o in who), seen[f], (f[1] * 7 + f[2] * 3 + i * 5 + (f[0] == "kind")) % 31)))
        for a in who:
            seen[a] += 1
            for b in who:
                if a is not b:
                    met[frozenset((a, b))] += 1
        rounds.append((sorted(stages)[i % len(stages)], who))
    # Two of the one and two of the other, never the same other one, nor the same stage.
    named = {f[3]: f for f in fighters if f[0] == "kind"}
    others = [f for f in named.values() if f[3] not in PAIRED]
    for i, name in enumerate(PAIRED * 2):
        rounds.append((sorted(stages)[(2 * i + 1) % len(stages)], [named[name], others[i], named[name], others[i]]))
    return rounds


def owners(stage: int, who: list) -> dict[str, str]:
    """The lists a match reads by, and whose they are."""
    names = {f"scene {SCENE}": "", f"stage {stage}": ""} | {f"{f[0]} {f[1]}": f[3] for f in who}
    if len({f[:2] for f in who}) <= 2:
        names |= {f"pair {f[1]}": f[3] for f in who if f[0] == "kind" and f[3] in PAIRED}
    return names


def files_of(rom: Path) -> list[tuple[int, int, str]]:
    """The ROM's files by their places (first byte, behind the last, path)."""
    from nds_nitrofs_names import rom_files
    data = rom.read_bytes()
    fat = struct.unpack_from("<I", data, 0x48)[0]
    return sorted((*struct.unpack_from("<II", data, fat + 8 * i), path) for path, i in rom_files(data)[0].items())


def play(build: Path, stage: int, who: list, log: Path) -> None:
    """One match up to its first picture; `log` gets its reads."""
    import bench
    rom, elf = (f"{build}/{bench.TARGET}{end}".replace("\\", "/") for end in (".nds", ".elf"))
    bench.need_rom(rom)
    script = [
        "set pagination off", "set confirm off", "set remotetimeout 60", f"target remote 127.0.0.1:{PORT}",
        "set remote X-packet off", "tbreak main", "continue",
        f"set variable gNdsLabFourCpuGkind={stage}",
        f"set variable gNdsLabFourCpuKinds={bench.word([f[2] for f in who])}",
        f"set variable gNdsLabP4Content={bench.word([f[1] if f[0] == 'content' else 0 for f in who])}",
        "set variable gNdsLabFourCpuTwo=0", "set variable gNdsLabItemRate=4",
        "tbreak ndsLoadAheadBegin", "continue", 'printf "BEGIN\\n"',
        "break *ndsAudioStorageReadCard", "commands", "silent", 'printf "R %u %u\\n",$r1,$r3', "continue", "end",
        "tbreak ndsBattlePlayableFrameCompleteMarker", "commands", "silent", 'printf "PICTURE\\n"', "kill", "quit", "end",
        "continue"]
    with bench.emulator_slot() as place:
        folder = bench.emulator(place, PORT)
        with open(folder + "loads.gdb", "w") as f:
            f.write("\n".join(script) + "\n")
        emulator = subprocess.Popen([folder + "melonDS.exe", rom], cwd=folder, startupinfo=bench.HIDE,
                                    creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(600):
                if bench.listening(PORT):
                    break
                time.sleep(0.5)
            out = subprocess.run([bench.GDB, "-q", "-batch", "-x", folder + "loads.gdb", elf], capture_output=True,
                                 text=True, errors="replace", startupinfo=bench.HIDE, timeout=1200).stdout
        finally:
            if emulator.poll() is None:
                emulator.kill()
            emulator.wait()
    if "PICTURE" not in out:
        raise SystemExit(f"{log.name}: the match did not come to a picture:\n{out[-600:]}")
    reads = out[out.index("BEGIN"):]
    log.write_text("".join(f"{a} {b}\n" for a, b in re.findall(r"^R (\d+) (\d+)", reads, re.M)))


def sectors(log: Path, files: list) -> list[tuple[str, int]]:
    """The sectors a match read, by file, in the order it first wanted them."""
    starts = [f[0] for f in files]
    order: dict[tuple[str, int], None] = {}
    for line in log.read_text().splitlines():
        at, size = map(int, line.split())
        start, end, path = files[bisect.bisect_right(starts, at) - 1]
        # The name table and the lists themselves are not files of the load's.
        if not start <= at < end or path in ("names.bin", "loads.bin"):
            continue
        for sector in range((at - start) // SECTOR, -(-(at - start + size) // SECTOR)):
            order.setdefault((path, sector))
    return list(order)


def whose(found: dict[str, list], keys: dict[str, set]) -> dict[tuple[str, int], list[str]]:
    """For each sector the lists it belongs in: the smallest set of them whose matches are the ones that read it."""
    where = defaultdict(set)
    for match, reads in found.items():
        for unit in reads:
            where[unit].add(match)
    lists: dict[tuple[str, int], list[str]] = {}
    known: dict[tuple[frozenset, bool], list[str]] = {}
    for unit, seen in where.items():
        own = unit[0].startswith(FIGHTERS_OWN)
        key = (frozenset(seen), own)
        if key not in known:
            left, chosen = set(seen), []
            fitting = [k for k, there in keys.items() if there <= seen and
                       not (own and k.startswith("stage"))]
            while left and fitting:
                best = max(fitting, key=lambda k: (len(keys[k] & left), -len(keys[k])))
                if not keys[best] & left:
                    break
                chosen.append(best)
                left -= keys[best]
            known[key] = chosen
        lists[unit] = known[key]
    return lists


def together(units: list[tuple[str, int]], rank: dict[tuple[str, int], float]) -> list[tuple[str, int]]:
    """In the order of their ranks, a file's sectors one behind the other as far as they are wanted about then."""
    left, out = set(units), []
    for unit in sorted(units, key=lambda u: (rank[u], u)):
        while unit in left:
            left.remove(unit)
            out.append(unit)
            after = (unit[0], unit[1] + 1)
            if after not in left or abs(rank[after] - rank[unit]) > NEAR:
                break
            unit = after
    return out


def arrange(found: dict[str, list], keys: dict[str, set], lists: dict, scene: str) -> tuple[dict, list[int]]:
    """Each list's sectors by phase and order, and the phases that take the fighters in turns.

    What every match reads comes in one order; the rest comes in at some place of
    it. The places where anything does divide the load into phases, and in a
    phase the lists come one after the other: every match's, the stage's, the
    fighters'."""
    rank = {match: {unit: i for i, unit in enumerate(reads)} for match, reads in found.items()}
    common = [u for u in lists if lists[u] == [scene]]
    common.sort(key=lambda u: statistics.median(rank[m][u] for m in found))
    place = {u: i for i, u in enumerate(common)}
    entry: dict[tuple[str, tuple], int] = {}        # list, sector: how many of the common ones come before
    inner: dict[tuple[str, tuple], float] = {}
    for unit, owners in lists.items():
        for owner in owners:
            if owner == scene:
                continue
            befores, ranks = [], []
            for match in keys[owner]:
                own = [u for u in found[match] if owner in lists[u]]
                before = 0
                at = rank[match][unit]
                for u in found[match][:at]:
                    if u in place:
                        before = max(before, place[u] + 1)
                befores.append(before)
                ranks.append(own.index(unit))
            entry[owner, unit] = int(statistics.median_low(befores))
            inner[owner, unit] = statistics.median(ranks)
    cuts = Counter(entry.values())
    # More places than phases: the ones with the least at them go to their neighbour.
    marks = sorted(cuts)
    while 2 * len(marks) + 1 > PHASES_MOST:
        least = min(marks[1:], key=lambda m: cuts[m])
        cuts[marks[marks.index(least) - 1]] += cuts.pop(least)
        marks.remove(least)
    rows: dict[str, dict[int, list]] = defaultdict(lambda: defaultdict(list))
    for unit, i in place.items():
        rows[scene][2 * bisect.bisect_right(marks, i)].append(unit)
    for (owner, unit), at in entry.items():
        rows[owner][2 * (bisect.bisect_right(marks, at) - 1) + 1].append(unit)
    for owner, phases in rows.items():
        for phase, units in phases.items():
            phases[phase] = together(units, {u: place[u] if owner == scene else inner[owner, u] for u in units})
    turns = []
    for phase in range(1, 2 * len(marks), 2):
        fighters = {u: o for o in rows if o.split()[0] in ("kind", "content") for u in rows[o].get(phase, ())}
        restless = []
        for reads in found.values():
            line = [fighters[u] for u in reads if u in fighters]
            if len(set(line)) > 1:
                restless.append(sum(a != b for a, b in zip(line, line[1:])) / (len(set(line)) - 1))
        if restless and statistics.median(restless) > RESTLESS:
            turns.append(phase)
    return rows, turns


def text(rows: dict, turns: list[int], sizes: dict[str, int], names: dict[str, str], how: str) -> str:
    out = ["# What the loads of versus matches read, in their order: phase, file and, where it is not",
           "# the whole file, from which byte and how many. The build makes the ROM's loads.bin of it",
           "# (scripts/nds_load_lists.py, which says more), and the ARM7 reads by that ahead of the load.",
           "# Written by a tool; to have it anew:",
           f"#     {how}", ""]
    if turns:
        out += ["turns " + " ".join(map(str, turns)), ""]
    order = {"scene": 0, "stage": 1, "kind": 2, "pair": 3, "content": 4}
    for owner in sorted(rows, key=lambda o: (order[o.split()[0]], int(o.split()[1]))):
        out.append(f"[{owner} {names[owner]}]".replace(" ]", "]"))
        for phase in sorted(rows[owner]):
            runs: list[list] = []
            for path, sector in rows[owner][phase]:
                if runs and runs[-1][0] == path and runs[-1][2] == sector:
                    runs[-1][2] += 1
                else:
                    runs.append([path, sector, sector + 1])
            for path, first, last in runs:
                size = min(last * SECTOR, sizes[path]) - first * SECTOR
                out.append(f"{phase} {path}" + ("" if first == 0 and size == sizes[path] else f" {first * SECTOR} {size}"))
        out.append("")
    return "\n".join(out)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("build")
    ap.add_argument("--logs", type=Path, default=ROOT / "builds/load-logs")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--out", type=Path, default=LISTS)
    args = ap.parse_args()
    build = Path(args.build)
    if not build.is_dir():
        build = ROOT / "builds" / args.build
    fighters, stages = registry(build)
    rom = next(build.glob("*-tickhud-hwtri.nds"))
    files = files_of(rom)
    args.logs.mkdir(parents=True, exist_ok=True)
    found: dict[str, list] = {}
    keys: dict[str, set] = defaultdict(set)
    names: dict[str, str] = {}
    plan = matches(fighters, stages)
    for i, (stage, who) in enumerate(plan):
        log = args.logs / f"{stage}-{'.'.join(f[3] for f in who)}.txt"
        if not (args.keep and log.is_file()):
            play(build, stage, who, log)
        found[log.name] = sectors(log, files)
        print(f"{i + 1} of {len(plan)}: {log.stem}, {len(found[log.name]) * SECTOR // 1024} KB", flush=True)
        for key, name in owners(stage, who).items():
            keys[key].add(log.name)
            names[key] = name
        names[f"stage {stage}"] = stages[stage]
    lists = whose(found, keys)
    rows, turns = arrange(found, keys, lists, f"scene {SCENE}")
    sizes = {path: end - start for start, end, path in files}
    args.out.write_text(text(rows, turns, sizes, names, f"python scripts/tools/record_loads.py {build.name}"),
                        encoding="utf-8", newline="\n")
    listed = {u for u in lists if lists[u]}
    for name, reads in found.items():
        missing = [u for u in reads if u not in listed]
        if missing:
            print(f"{name}: {len(missing) * SECTOR // 1024} KB in no list, of {', '.join(sorted({p for p, _ in missing})[:4])}")
    print(f"{args.out}: {len(rows)} lists")
    return 0


if __name__ == "__main__":
    sys.exit(main())
